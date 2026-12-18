#include "aquarium.h"
#include "aquarium_3d.h"
#include "aquarium_sound.h"
#include "aquarium_link.h"
#include "aquarium_dave.h"
#include "src/libs/tiny_ttf/lv_tiny_ttf.h"
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#ifdef CONFIG_AQUARIUM
#include "system/includes.h"
#include "perf_counter/perf_counter.h"
#include "fs/fs.h"
#include "asm/dcache.h"
#include "os/os_api.h"
#include "system/malloc.h"
#include "syscfg/syscfg_id.h"
#include "user_cfg_id.h"
extern void devkit_backlight_set_percent(uint8_t percent);
extern int storage_device_ready(void);
extern const char *codex_sd_root_path(void);
extern uint32_t codex_sd0_generation(void);
extern bool codex_sd0_font_lock(uint32_t generation);
extern void codex_sd0_font_unlock(void);
#else
#include <stdio.h>
#endif

#define W AQUARIUM_W
#define H AQUARIUM_H
#define FRAME_BYTES (W * H * sizeof(uint16_t))
enum { FISH_N = AQUARIUM_SOLO_FISH, BUBBLE_N = 42, AMBIENT_N = 26, FOOD_N = 24, RIPPLE_N = 8 };
enum { PUFFER_ART = 6, INFLATED_ART = 7, FISH_ART_COUNT = 8, SOLE_ID = 21, SPRITE_MAX_WIDTH = 352 };
enum { FIRST_NEW_SPECIES = 7, NEW_POSES = (AQUARIUM_SPECIES_COUNT-FIRST_NEW_SPECIES)*2,
       REACTION_MS = 2200, PUFF_MS = 3600, ROTATION_MS = 3800, EXIT_X = 108 };
enum { CRAB_POSES = 7, CLAM_POSES = 6, CLAM_X = 465, CLAM_CYCLE_MS = 6500,
       CLAM_WINDOW_MS = 1450, CLAM_RISE_MS = 540, CLAM_BUBBLE_MS = 480 };
enum { DRAWER_X = 24, DRAWER_Y = 16, DRAWER_W = 356, DRAWER_H = 420,
       DRAWER_PAD = 13, CARD_GAP = 8, CARD_W = (DRAWER_W-2-2*DRAWER_PAD-2*CARD_GAP)/3,
       MENU_EDGE = 22, MENU_SWIPE = 42,
       SPECIES_X = 18, SPECIES_Y = 14, SPECIES_W = W-2*SPECIES_X, SPECIES_H = 366,
       SPECIES_ROW_H = 56, SPECIES_ROWS = 5, THUMB_W = 64, THUMB_H = 42 };
enum { DRAWER_MERMAID, DRAWER_SHARK, DRAWER_DAVE,
       DRAWER_SCENE, DRAWER_THEME, DRAWER_SOUND, DRAWER_LINK, DRAWER_LIGHT,
       DRAWER_CLOSE, DRAWER_PANEL };
enum { CAVE_NONE = 0, CAVE_APPROACH = 1, CAVE_ENTER = 2, CAVE_PEEK = 3, CAVE_EMERGE = 4 };
enum { EDGE_LEFT = 1, EDGE_TOP = 2, EDGE_DRAWER = 4 };
typedef struct { int x0, y0, x1, y1; } rect_t;
typedef struct {
    int x, y, vx, vy, speed, lane, size, kind, dir, phase, burst, satiety;
    uint16_t bond, reaction, eaten_ms, sleep_ms, shock_ms, alert_ms, evade_ms;
    uint8_t individual, touch_seq;
    uint16_t pause_ms, wander_ms, turn_ms, turn_cd_ms, breath_ms;
    int8_t draw_dir, turn_arc, evade_mode;
    int16_t z16, vz, yaw, yaw_target, pitch3d, roll3d, spin_rem;
    int16_t burst_frac_x, burst_frac_y;
    int8_t cave_idx;
    uint8_t cave_phase;
    bool entering;
    uint16_t cave_ms;
} fish_t;
enum { TURN_MS=680, WALL_TURN_MARGIN=132 };

static int clamp(int x, int lo, int hi);
static int wave(unsigned a);

static int sin256_1024(int yaw)
{
    return wave((unsigned)(((yaw + 2) >> 2) & 255));
}

static int cos256_1024(int yaw)
{
    return wave((unsigned)((((yaw + 2) >> 2) + 64) & 255));
}

static int atan2_1024(int y, int x)
{
    static const uint8_t lut[17] = {
        0, 10, 20, 30, 40, 49, 58, 67, 76, 84, 91, 98, 105, 111, 117, 123, 128
    };
    int ax = abs(x), ay = abs(y);
    if (!ax && !ay) return 0;
    int num = ax < ay ? ax : ay;
    int den = ax < ay ? ay : ax;
    int q = (num * 256) / den;
    int idx = q >> 4;
    int ang = idx >= 16 ? 128 : (lut[idx] + ((lut[idx + 1] - lut[idx]) * (q & 15)) / 16);
    if (ay > ax) ang = 256 - ang;
    if (x >= 0 && y >= 0) return ang;
    if (x < 0 && y >= 0) return 512 - ang;
    if (x < 0 && y < 0) return 512 + ang;
    return (1024 - ang) & 1023;
}

static void start_turn(fish_t *f,int next_dir)
{
    if(f->dir==next_dir) return;
    if(!f->draw_dir) f->draw_dir=f->dir ? f->dir : next_dir;
    f->dir=next_dir;
    f->yaw_target=next_dir>0 ? 0 : 512;
    /* Prefer clean front-facing 3D turn (+1) unless already close to front glass */
    if(f->z16<-48*16) f->turn_arc=-1;
    else f->turn_arc=1;
    f->turn_ms=TURN_MS;
}

static int approach_angle1024(int cur,int target,int step,int arc_dir)
{
    int cw=(target-cur)&1023;
    int ccw=(cur-target)&1023;
    if(cw==0) return target;
    if(arc_dir>0) return cw<=step ? target : ((cur+step)&1023);
    if(arc_dir<0) return ccw<=step ? target : ((cur-step)&1023);
    if(cw<=ccw) return cw<=step ? target : ((cur+step)&1023);
    return ccw<=step ? target : ((cur-step)&1023);
}

static void advance_turn(fish_t *f,int dt)
{
    if(f->turn_cd_ms) f->turn_cd_ms=(uint16_t)LV_MAX(0,(int)f->turn_cd_ms-dt);
    int prev=f->yaw;
    if(f->spin_rem>0) {
        /* Smooth full 360-deg acrobatic 3D loop (Teal Reef Fish tap reaction) */
        int arc=f->dir<0 ? 1 : -1;
        int max_step=LV_MAX(3,(dt*980)/1000);
        int step=LV_MIN(max_step,(int)f->spin_rem);
        f->yaw=(int16_t)((f->yaw+arc*step)&1023);
        f->spin_rem=(int16_t)(f->spin_rem-step);
        f->draw_dir=(f->yaw>256 && f->yaw<768) ? -1 : 1;
        if(f->spin_rem<=0) {
            f->spin_rem=0;
            f->yaw=(int16_t)(f->dir>0 ? 0 : 512);
            f->draw_dir=(int8_t)f->dir;
            f->turn_cd_ms=1200;
            f->vz=(int16_t)(f->vz/3);
        }
    } else if(f->turn_ms) {
        int target=f->dir>0 ? 0 : 512;
        /* Right->Left (dir<0, 0->512): front(256) is +1, rear(768) is -1.
         * Left->Right (dir>0, 512->0): front(256) is -1, rear(768) is +1. */
        int arc=f->dir<0 ? f->turn_arc : -f->turn_arc;
        int rem=(arc>0) ? ((target-f->yaw)&1023) : ((f->yaw-target)&1023);
        /* Smooth bell-shaped angular velocity driven by remaining angle so a turn
         * always completes monotonically without early timeout or snap-back jitter. */
        int dist_mid=abs(rem-256);
        int rate=900-(dist_mid*340)/256; /* 560..900 units/s (~680ms for 180 deg) */
        if(rate<480) rate=480;
        int max_step=LV_MAX(2,(dt*rate)/1000);
        f->yaw=(int16_t)approach_angle1024(f->yaw,target,max_step,arc);
        int rem_after=(arc>0) ? ((target-f->yaw)&1023) : ((f->yaw-target)&1023);
        f->draw_dir=(rem_after<=256) ? (int8_t)f->dir : (int8_t)(-f->dir);
        if(f->yaw==target || rem_after==0) {
            f->yaw=(int16_t)target;
            f->draw_dir=(int8_t)f->dir;
            f->turn_ms=0;
            f->turn_cd_ms=1400;
            f->vz=(int16_t)(f->vz/3);
        } else {
            f->turn_ms=(uint16_t)clamp((rem_after*1000)/680,1,1200);
        }
    } else {
        if(!f->draw_dir) f->draw_dir=(int8_t)f->dir;
        int diff=((f->yaw_target-f->yaw+1536)&1023)-512;
        if(abs(diff)>3) {
            int rate=f->reaction ? 480 : 180;
            int max_step=LV_MAX(1,(dt*rate)/1000);
            f->yaw=(int16_t)approach_angle1024(f->yaw,f->yaw_target,max_step,0);
        }
    }
    int dyaw=((f->yaw-prev+1536)&1023)-512;
    int roll_goal=clamp(dyaw*4,-110,110);
    f->roll3d=(int16_t)(f->roll3d+(roll_goal-f->roll3d)*LV_MIN(dt,40)/90);
}
enum { WAVE_TAIL, WAVE_SERPENTINE, WAVE_WING, WAVE_RIGID };

typedef struct {
    const char *name, *caption, *ascii;
    int8_t drift, lift, width, height, wag;
    uint32_t highlight;
} species_t;
#define FISH(...) {__VA_ARGS__},
#define RETIRED(id) [id] = {0},
static const species_t species[] = {
#include "aquarium_species.inc"
};
#undef RETIRED
#undef FISH
_Static_assert(sizeof(species)/sizeof(species[0])==AQUARIUM_SPECIES_ID_LIMIT,"species registry");
typedef enum {
    SWIM_CRUISE, SWIM_S_CURVE, SWIM_SCHOOL, SWIM_BURST_GLIDE, SWIM_HOVER_STOP,
    SWIM_ZIGZAG, SWIM_BOTTOM_SKITTER, SWIM_SEABED_HUG, SWIM_SWOOP_WING,
    SWIM_SURFACE_SKIM, SWIM_SERPENTINE, SWIM_SEAHORSE_BOB, SWIM_SLOW_DRIFT,
    SWIM_PECK_DIVE, SWIM_BRAKE_PATROL
} swim_style_t;
typedef struct { uint16_t lane_min,lane_max; uint8_t speed,amp,div,style; } swim_profile_t;
#define SWIM(v,lo,hi,a,d,s) {lo,hi,v,a,d,SWIM_##s}
static const swim_profile_t swim_profiles[AQUARIUM_SPECIES_ID_LIMIT]={
    SWIM(18,150,235,10,35,CRUISE), SWIM(21,125,210,23,30,S_CURVE),
    SWIM(26,105,150,10,22,SCHOOL), SWIM(29,205,305,17,27,BURST_GLIDE),
    SWIM(12,170,270,17,40,HOVER_STOP), SWIM(25,220,315,23,16,ZIGZAG),
    SWIM(11,185,275,9,51,SLOW_DRIFT), SWIM(19,195,310,28,25,SEAHORSE_BOB),
    SWIM(36,115,220,13,19,BURST_GLIDE), SWIM(10,145,255,25,43,HOVER_STOP),
    SWIM(24,95,180,15,13,BURST_GLIDE), SWIM(10,210,310,14,61,SLOW_DRIFT),
    SWIM(9,180,310,39,48,SEAHORSE_BOB), SWIM(13,175,285,13,31,HOVER_STOP),
    SWIM(22,145,255,19,20,ZIGZAG), SWIM(37,190,245,20,14,ZIGZAG),
    SWIM(14,328,366,18,23,BOTTOM_SKITTER), SWIM(14,135,235,25,48,S_CURVE),
    SWIM(34,275,350,12,25,BRAKE_PATROL), SWIM(12,165,260,8,48,HOVER_STOP),
    [AQUARIUM_RETIRED_EEL_ID]={0},
    SWIM(11,342,370,6,45,SEABED_HUG), SWIM(19,235,355,44,42,SWOOP_WING),
    SWIM(23,230,340,39,27,PECK_DIVE), SWIM(31,135,265,38,21,SWOOP_WING),
    SWIM(16,185,295,22,26,HOVER_STOP), SWIM(9,145,245,16,65,SLOW_DRIFT),
    SWIM(28,120,235,28,34,S_CURVE), SWIM(44,78,122,21,17,SURFACE_SKIM),
    SWIM(24,86,145,14,52,SERPENTINE)
};
#undef SWIM

static int species_wave_mode(int kind)
{
    switch(kind) {
    case 15: case 24: case 29: return WAVE_SERPENTINE;
    case 22: return WAVE_WING;
    case 6: case 12: case 13: case 26: return WAVE_RIGID;
    default: return WAVE_TAIL;
    }
}

static bool species_allows_pitch(int kind)
{
    return species_wave_mode(kind)!=WAVE_RIGID && kind!=16 && kind!=21;
}

enum { SHARK_DURATION_MS=18000, SHARK_DUAL_DURATION_MS=26000, SHARK_COOLDOWN_MS=2200, SHARK_RESPAWN_MS=3200,
       SHARK_SOLO_MAX_EAT=4, SHARK_DUAL_MAX_EAT=6, SHARK_SOLO_MIN_ALIVE=3, SHARK_DUAL_MIN_ALIVE=5 };
enum { HUNT_CRUISE, HUNT_TRACK, HUNT_WINDUP, HUNT_DASH, HUNT_MISS, HUNT_DODGE, HUNT_BAIT };
typedef struct {
    bool active,exiting,crossed;
    int mode, timer, target, depth, aim_x, aim_y, misses;
    int prey_owner;
    uint16_t school_caught, return_ms;
    int8_t sweep_dir,draw_dir;
    int16_t yaw;
    uint16_t turn_ms;
    int x,y,vx,vy,dir,phase,jaw,chomp_ms,stay_ms,cooldown_ms,eaten_count;
} shark_t;
static shark_t shark;
static aquarium_sync_bone_t shark_bone;
enum { SHARK_JAW_POSES=3, SHARK_BONE_POSES=3, SHARK_LARGE_WIDTH=332, BONE_DROP_DELAY=95, BONE_FADE_START=815 };
_Static_assert((int)AQUARIUM_BONE_MS<SHARK_COOLDOWN_MS,"one active bone per hunt");
static lv_obj_t *shark_label;
static void refresh_shark(void);
typedef struct { int x, y, age, speed; } particle_t;
typedef struct { int x, y, age, scare; } ripple_t;
typedef struct { uint32_t top, mid, deep, light, sand, base, plant; } palette_t;
typedef struct {
    const uint8_t *pixels;
    int width, height, anchor_x, anchor_y, tail_end;
} sprite_art_t;
static const palette_t palettes[] = {
    {0x1494b4,0x0b5e80,0x062740,0xf3f4c4,0xcca874,0x6a5032,0x348c69},
    {0xb86c66,0x385376,0x0b1a30,0xffc19d,0xc59262,0x594039,0x647d59},
    {0x164c68,0x0c2a4c,0x030d1c,0xa9dcf1,0x6d7c91,0x2d3347,0x276963},
};
static const char *const theme_labels[] = {"白天阳光", "黄昏珊瑚", "深夜蓝海"};
static const char *const theme_ascii[] = {"Daylight", "Sunset", "Night"};
static const char *const scene_labels[] = {
    "翡翠莲塘", "沉船余晖", "海藻森林", "白沙遗城",
    "赤扇珊瑚", "极地冰湾", "星砂夜海"
};
static const char *const scene_ascii[] = {
    "Jade Pond", "Sunken Ship", "Golden Kelp", "Sand Ruins",
    "Red Sea Fan", "Ice Bay", "Star Sand"
};
enum {
    ECO_PEARLING = 0, ECO_MARINE, ECO_CYBER, ECO_ARCTIC,
    ECO_LOTUS, ECO_TORII, ECO_AMAZON, ECO_RAINFOREST,
    ECO_PARTICLES = 18
};
typedef struct {
    uint8_t eco_kind;
    uint8_t speed_pct;
    int16_t air_l[2], air_r[2];
    int16_t glow_l_x, glow_l_y, glow_r_x, glow_r_y;
    uint8_t roster[9];
} scene_profile_t;
static const scene_profile_t scene_profiles[AQUARIUM_SCENE_COUNT] = {
    /* 12: 翡翠莲塘*/ { ECO_PEARLING,  100, { 260, 990 }, { 580,1195 }, 0, 0, 0, 0,       { 0, 1, 2,15,10, 9,22,29,26 } },
    /* 13: 沉船余晖*/ { ECO_PEARLING,  100, { 260, 990 }, { 580,1195 }, 0, 0, 0, 0,       { 7, 8, 2,15,14, 6,12,23,25 } },
    /* 14: 海藻森林*/ { ECO_PEARLING,  100, { 260, 990 }, { 580,1195 }, 0, 0, 0, 0,       { 3, 8,26,15, 2, 6,11,22,28 } },
    /* 15: 白沙遗城*/ { ECO_PEARLING,  100, { 260, 990 }, { 580,1195 }, 0, 0, 0, 0,       { 2, 4,10,15,17,19, 9,18,29 } },
    /* 16: 赤扇珊瑚*/ { ECO_PEARLING,  100, { 260, 990 }, { 580,1195 }, 0, 0, 0, 0,       { 7, 8, 2,25,14,15,23,24,11 } },
    /* 17: 极地冰湾*/ { ECO_PEARLING,  100, { 260, 990 }, { 580,1195 }, 0, 0, 0, 0,       {27,26, 2,15,22,21,28,12,29 } },
    /* 18: 星砂夜海*/ { ECO_PEARLING,  100, { 260, 990 }, { 580,1195 }, 0, 0, 0, 0,       { 0, 1, 9,25, 2,11,12,15,29 } },
};
typedef struct {
    int16_t x16, y16, vx, vy;
    uint8_t phase, variant;
} eco_particle_t;
static eco_particle_t eco_fx[ECO_PARTICLES];
static unsigned eco_rng = 0x51a7c3d1u;
static unsigned eco_rand_below(unsigned n)
{
    eco_rng = eco_rng * 1664525u + 1013904223u;
    return n ? (eco_rng >> 8) % n : 0u;
}
static uint16_t *bg, *frame, *pixels;
static void *frame_storage;
static lv_obj_t *root, *image, *toast, *thought, *mute_label;
static lv_obj_t *drawer, *sound_icon, *theme_value, *scene_label, *dave_label, *mermaid_label;
static lv_obj_t *species_menu, *species_list, *species_total;
static lv_obj_t *amount_label[AQUARIUM_SPECIES_ID_LIMIT];
static lv_obj_t *minus_btn[AQUARIUM_SPECIES_ID_LIMIT], *plus_btn[AQUARIUM_SPECIES_ID_LIMIT];
static int amount_cache[AQUARIUM_SPECIES_ID_LIMIT], total_cache;
static lv_image_dsc_t species_thumb[AQUARIUM_SPECIES_ID_LIMIT];
/* At most one partially visible row in addition to the five full rows. */
enum { THUMB_SLOTS=2*(SPECIES_ROWS+1), THUMB_BYTES=THUMB_W*THUMB_H*4 };
static uint8_t *thumb_pixels;
static lv_obj_t *thumb_image[AQUARIUM_SPECIES_ID_LIMIT];
static int thumb_owner[THUMB_SLOTS];
static void update_thumbnails(void);
static lv_point_t drawer_down;
static bool drawer_open;
static int start_edge, drawer_offset, species_offset;
static lv_timer_t *timer;
static lv_font_t *font, *menu_font, *menu_heading_font;
static void *font_data;
static size_t font_bytes;
static lv_image_dsc_t source;
enum { PAINTED_GLINTS = 8, PAINTED_WATER_ROWS = 71, SCENE_WATER_ROWS = 34, PAINTED_PLANT_ROWS = 340 };
typedef struct {
    int16_t left, right, tip, base;
    uint8_t sway, lag;
} plant_bed_t;
/* The moving spans stop above the roots and stone silhouettes. Coordinates
 * belong to aq_day.rgb565. Foreground ribbons respond more than distant stems. */
static const plant_bed_t plant_beds[] = {
    {   0, 157,  73, 387, 17,  0},
    { 158, 326, 207, 337, 12, 16},
    { 353, 455, 267, 370,  5, 44},
    { 476, 638, 245, 383, 13, 26},
    { 681, 782, 212, 343,  5, 66},
    { 958, 1097, 178, 379,  7, 49},
    {1098, 1279,  75, 386, 17, 31},
};
enum {
    PAINTED_PLANTS = sizeof(plant_beds)/sizeof(plant_beds[0]),
    PLANT_FRAC = 8,
    PLANT_FEATHER = 16,
    PLANT_MAX_SHIFT = PLANT_FEATHER - 1,
    PLANT_SHIFT_BIAS = PLANT_MAX_SHIFT * PLANT_FRAC
};
typedef struct {
    size_t cache_offset;
    uint8_t start, end, gain, lag;
} plant_row_t;
static int8_t plant_shift[PAINTED_PLANTS][PAINTED_PLANT_ROWS];
static plant_row_t plant_rows[PAINTED_PLANTS][PAINTED_PLANT_ROWS];
static uint16_t *plant_cache;
static uint16_t rest_x0[H], rest_x1[H];
static int rest_y0, rest_y1;
static unsigned plant_flow_prev;
enum {
    PAINTED_RAYS = 7, RAY_TOP = 24, RAY_MAX_Y = 302, RAY_ROWS = RAY_MAX_Y - RAY_TOP,
    RAY_MAX_HW = 36, RAY_LEVELS = 32,
    RAY_PROFILE_BYTES = RAY_LEVELS * (RAY_MAX_HW+1) * (RAY_MAX_HW+2) / 2,
    RAY_PIXELS_PER_ROW = PAINTED_RAYS * (2*RAY_MAX_HW+1),
    RAY_UNDO_PIXELS = RAY_ROWS * RAY_PIXELS_PER_ROW,
    SCENE_UNDO_PIXELS = (SCENE_WATER_ROWS - RAY_TOP) * RAY_PIXELS_PER_ROW
};
typedef struct {
    int16_t top_x, slope256, y_end;
    uint8_t hw_top, hw_bot, angle_sway, phase, peak_q;
    bool filament;
} tyndall_ray_t;
static const tyndall_ray_t rays[PAINTED_RAYS] = {
    {130,  84, 236, 18, 27, 15,   9, 31, false},
    {351, 112, 291, 21, 32, 22,  66, 43, false},
    {468, 115, 201,  9, 14, 23, 145, 27, true},
    {555, 112, 302, 23, 36, 24, 119, 46, false},
    {674, 119, 208,  9, 14, 20, 208, 25, true},
    {797, 134, 277, 20, 32, 22, 178, 42, false},
    {1016,123, 235, 17, 26, 16,  36, 31, false},
};
static uint16_t *ray_undo;
static size_t ray_undo_capacity;
static uint8_t *ray_profile;
static int8_t ray_foot_shift[PAINTED_RAYS], ray_foot_light[PAINTED_RAYS];
/* A surface is reused two frames later. Restore only what was drawn on it. */
typedef struct {
    uint16_t *data;
    size_t ray_undo_used;
    bool fresh;
    int8_t water_off[PAINTED_WATER_ROWS];
    unsigned water_phase_prev;
    int16_t ray_x0[PAINTED_RAYS][RAY_ROWS], ray_x1[PAINTED_RAYS][RAY_ROWS];
    uint16_t ray_tail[PAINTED_RAYS];
    rect_t dirty[4 + 6 + PAINTED_GLINTS + 2*AQUARIUM_DUAL_FISH + 4 + BUBBLE_N + FOOD_N + RIPPLE_N + ECO_PARTICLES + 48];
    unsigned dirty_count;
} frame_history_t;
static frame_history_t histories[2], *history=histories;
static void *spare_storage;
static bool painted_backdrop;
enum { SCENE_MAX_PORTALS = 4 };
enum { OCC_CELL = 8, OCC_W = (W + OCC_CELL - 1) / OCC_CELL, OCC_H = (H + OCC_CELL - 1) / OCC_CELL };
typedef struct {
    int16_t cx, cy, rx, ry, exit_x, exit_y;
    int8_t z_front, z_deep;
    uint8_t max_size, flags;
} cave_portal_t;
static cave_portal_t scene_portals[SCENE_MAX_PORTALS];
static unsigned scene_portal_count, scene;
static bool other_bank_ready, remote_poses;
/* Reuse the tile counter as the other bank's navigation grid once the
 * local composite masks have been built. No second framebuffer is needed. */
static uint8_t other_bank[OCC_H * OCC_W];
static uint8_t *scene_fg_rle;
static uint32_t scene_fg_rle_bytes;
static uint8_t scene_occ_grid[OCC_H * OCC_W];
static uint8_t scene_l2_solid[OCC_H * OCC_W]; /* 0=no L2, 1=L2 edge/partial, 2=100% solid opaque L2 */
static uint8_t scene_l1_any[OCC_H * OCC_W];   /* 1 if any L1 or L2 pixel exists in 8x8 tile */
static int16_t scene_water_x0[48], scene_water_x1[48];
static bool scene_is_3d, scene_has_mid, scene_saved_explicit, scene_right_wing;
static int8_t scene_z_mid;
static uint8_t *fish_art_data;
static sprite_art_t fish_art[FISH_ART_COUNT];
static uint8_t *species_art_data;
static sprite_art_t species_art[NEW_POSES];
static uint8_t *benthic_art_data;
static sprite_art_t benthic_art[CRAB_POSES + CLAM_POSES];
static uint8_t *mermaid_art_data;
static sprite_art_t mermaid_art[6];
static uint8_t *shark_art_data;
static sprite_art_t shark_art[SHARK_JAW_POSES + SHARK_BONE_POSES];
#ifdef CONFIG_AQUARIUM
extern int fb_lcd_present_rgb565(uint8_t id, const uint8_t *src, uint16_t w, uint16_t h,
                                     uint32_t *rotate_us_out, uint32_t *swap_us_out);
extern uint32_t fb_lcd_aquarium_confirmed(void);
extern bool lv_port_disp_has_dirty(lv_display_t *disp);
extern int fb_lcd_boot_frame_scanned(void);
extern u32 get_memory_heap_total_size(void);
static bool boot_first_frame_done, direct_active, last_frame_direct;
static bool warm_shark;
static uint32_t last_rot_us, last_swap_us;
static uint32_t water_us, actors_us, flush_us, last_confirmed;
static uint32_t motion_start, motion_frames, motion_direct, motion_windows, sys_stat_start;
static struct { uint32_t sum, max; } motion_step, motion_rot, motion_swap;
static uint16_t flush_x0[H], flush_x1[H];
static bool flush_all;
static uint32_t confirmed_at_submit;

/* Only one pending rotate. The worker owns its immutable source until done,
 * and never touches LVGL. The normal LVGL path takes back the GPU on drain. */
static struct {
    OS_SEM wake, done;
    const uint16_t *src;
    uint32_t rot, wait;
    bool started, inflight, ok;
} presenter;

static void rotate_worker(void *arg)
{
    (void)arg;
    for (;;) {
        if (os_sem_pend(&presenter.wake,0)) continue;
        presenter.rot=presenter.wait=0;
        presenter.ok=fb_lcd_present_rgb565(0,(const uint8_t *)presenter.src,W,H,
                                          &presenter.rot,&presenter.wait);
        os_sem_post(&presenter.done);
    }
}

static bool start_presenter(void)
{
    if (presenter.started) return true;
    if (os_sem_create(&presenter.wake,0)) return false;
    if (!os_sem_create(&presenter.done,0)) {
        if (!thread_fork("aq_rotate",19,2048,0,NULL,rotate_worker,NULL)) {
            presenter.started=true;
            return true;
        }
        os_sem_del(&presenter.done,0);
    }
    os_sem_del(&presenter.wake,0);
    return false;
}

static bool drain_presenter(void)
{
    if (!presenter.inflight) return true;
    while (os_sem_pend(&presenter.done,0)) {}
    presenter.inflight=false;
    last_rot_us=presenter.rot;
    last_swap_us=presenter.wait;
    return presenter.ok;
}

static bool present_frame(void)
{
    if (scene_is_3d && histories[1].data) {
        presenter.src=frame;
        if (!os_sem_post(&presenter.wake)) {
            presenter.inflight=true;
            return true;
        }
    }
    return fb_lcd_present_rgb565(0,(const uint8_t *)frame,W,H,&last_rot_us,&last_swap_us);
}
#endif
enum { CRAB_ID = AQUARIUM_DUAL_FISH };
static fish_t fish[AQUARIUM_DUAL_FISH];
/* Keep the 16-slot flash profile independent of the live panoramic tank. */
static fish_t solo_fish[AQUARIUM_MAX_FISH];
static bool catalogue_mode;
static unsigned solo_scene;
static int roster_limit(void) { return catalogue_mode ? AQUARIUM_DUAL_FISH : AQUARIUM_MAX_FISH; }
static uint16_t fish_bonds[AQUARIUM_BOND_SLOTS];
static uint8_t extra_kind[AQUARIUM_MAX_FISH], saved_roster[AQUARIUM_MAX_FISH];
static int fish_count, solo_fish_count, saved_roster_count;
static bool managing_fish;
static unsigned next_species, next_rotation;
static int departing_fish, prefetch_kind;
static aquarium_role_t role;
static bool linked, slave_sfx_seen;
static uint32_t link_state_seq, last_sync_push_ms, remote_lure_at;
static uint32_t last_applied_seq;
static bool remote_lure;
static uint8_t master_sfx_seq, master_sfx_id, slave_last_sfx_seq;
static lv_obj_t *role_label;
static lv_obj_t *light_slider,*light_value;
static uint8_t brightness;
static void refresh_brightness(void);
static void refresh_role(void);
static void refresh_quantities(void);
static void refresh_theme_value(void);
static void refresh_scene_value(void);
static void refresh_dave(void);
/* Keep the configured radio role for discovery and reconnection. Only a
 * live link owns a panorama wing, including its masks and local effects. */
static aquarium_role_t display_role(void) { return linked ? role : AQUARIUM_ROLE_SOLO; }
static int world_w(void) { return linked ? AQUARIUM_WORLD_W : W; }
static int view_x(void) { return display_role()==AQUARIUM_ROLE_RIGHT ? AQUARIUM_RIGHT_VIEW_X : 0; }
static int active_fish_n(void) { return fish_count; }
static bool following(void) { return display_role()==AQUARIUM_ROLE_RIGHT; }
static bool mirror_backdrop(void) { return following() && !scene_right_wing; }
static void play_sfx(aquarium_sfx_t id)
{
    if (linked && role==AQUARIUM_ROLE_LEFT) { master_sfx_id=(uint8_t)id; ++master_sfx_seq; }
    aquarium_sound_play(id);
}
static particle_t bubbles[BUBBLE_N], food[FOOD_N];
static ripple_t ripples[RIPPLE_N];
static unsigned theme, clock_ms, rng, fed, last_tick, toast_until;
static int crab_x, crab_dir;
static lv_point_t pressed, last_tap;
static uint32_t tap_time;
static bool dragged, tap_valid, pressing, luring, touch_luring, clam_bubbled;
static unsigned saved_fed, saved_affinity, saved_theme, saved_scene, saved_dave_caught;
static bool saved_local_valid, saved_dave_active, saved_dave_challenge;
static aquarium_sync_diver_t remote_diver;
static unsigned remote_diver_age;
static uint32_t drawer_press_ms;
static bool diver_last_school;
static bool dave_threat_active, dave_proj_danger;
static int dave_threat_x16, dave_threat_y16, dave_threat_dir, dave_aim_target = -1;
static int dave_proj_x16, dave_proj_y16, dave_proj_vx16, dave_proj_vy16;
static unsigned affinity, thought_until, lure_ms, press_time;
static int lure_x, lure_y, clam_ms;
static int growth(void) { return 1+(fed>=6)+(fed>=16)+(fed>=32)+(fed>=55); }
static void refresh_mute(void);

enum {
    ASSET_SLOT_BACKDROP = 0,
    ASSET_SLOT_FISH25D  = 1,
    ASSET_SLOT_FISH     = 2,
    ASSET_SLOT_SPECIES  = 3,
    ASSET_SLOT_BENTHIC  = 4,
    ASSET_SLOT_SHARK    = 5,
    ASSET_SLOT_DAVE     = 6,
    ASSET_SLOT_MERMAID  = 7,
    ASSET_SLOT_DANCE    = 8,
    ASSET_SLOT_COUNT    = 9
};
static bool asset_from_sd[ASSET_SLOT_COUNT];
static uint8_t asset_font_source; /* 0=none, 1=flash/local, 2=sd */

const char *aquarium_sd_short_name(const char *file)
{
    static const struct { const char *orig; const char *sd83; } k_map[] = {
        { "aq_day.rgb565",  "day.565"     },
        { "aq_fish25d.bin", "fish25d.bin" },
        { "aq_species.bin", "species.bin" },
        { "aq_benthic.bin", "benthic.bin" },
        { "aq_shark.bin",   "shark.bin"   },
        { "aq_fish.bin",    "fish.bin"    },
        { "aq_dave.bin",    "dave.bin"    },
        { "aq_mermaid.bin", "mermaid.bin" },
        { "aq_dance.bin",   "dance.bin"   },
        { "aq_misans.ttf",  "misans.ttf"  },
    };
    if (!file) return "";
    if (strncmp(file, "aq_scene", 8) == 0) return file + 3;
    for (size_t i = 0; i < sizeof(k_map) / sizeof(k_map[0]); ++i) {
        if (strcmp(file, k_map[i].orig) == 0) return k_map[i].sd83;
    }
    return file;
}

#ifdef CONFIG_AQUARIUM
static void wait_sd_ready_once(void)
{
    static bool waited = false;
    if (waited || storage_device_ready()) {
        waited = true;
        return;
    }
    for (int i = 0; i < 80; ++i) {
        if (storage_device_ready()) break;
        os_time_dly(3);
    }
    waited = true;
}
#endif

static bool read_exact_file(FILE *fp, void *dst, size_t len)
{
    uint8_t *out = (uint8_t *)dst;
    size_t total = 0;
    while (total < len) {
        size_t want = len - total;
#ifdef CONFIG_AQUARIUM
        if (want > 32768u) want = 32768u;
        int got = fread(out + total, 1, (u32)want, fp);
        if (got <= 0 || (size_t)got > want) return false;
        total += (size_t)got;
#else
        size_t got = fread(out + total, 1, want, fp);
        if (got == 0 || got > want) return false;
        total += got;
#endif
    }
    return true;
}

static FILE *open_asset_ex(const char *file, bool *from_sd, bool *sd_locked)
{
    char path[1024];
    const char *short_name = aquarium_sd_short_name(file);
    if (from_sd) *from_sd = false;
    if (sd_locked) *sd_locked = false;
#ifdef CONFIG_AQUARIUM
    wait_sd_ready_once();
    if (storage_device_ready()) {
        uint32_t gen = codex_sd0_generation();
        if (gen && codex_sd0_font_lock(gen)) {
            const char *sd_root = codex_sd_root_path();
            if (sd_root && strncmp(sd_root, "storage/sd0/", 12) == 0) {
                static uint32_t recovered_gen;
                if(recovered_gen!=gen) {
                    if(!aquarium_recover_install(sd_root)) {
                        codex_sd0_font_unlock();
                        return NULL;
                    }
                    recovered_gen=gen;
                }
                FILE *fp = NULL;
                int n1 = snprintf(path, sizeof(path), "%saquarium/%s", sd_root, short_name);
                if (n1 > 0 && (size_t)n1 < sizeof(path)) fp = fopen(path, "rb");
                if (!fp && strcmp(short_name, file) != 0) {
                    int n2 = snprintf(path, sizeof(path), "%saquarium/%s", sd_root, file);
                    if (n2 > 0 && (size_t)n2 < sizeof(path)) fp = fopen(path, "rb");
                }
                if (fp) {
                    if (from_sd) *from_sd = true;
                    if (sd_locked) *sd_locked = true;
                    return fp;
                }
            }
            codex_sd0_font_unlock();
        }
    }
    int count = snprintf(path, sizeof(path), "mnt/sdfile/res/cfg/%s", file);
    if (count < 0 || (size_t)count >= sizeof(path)) return NULL;
    return fopen(path, "rb");
#else
    const char *sd_dir = getenv("COVERDESK_SD_DIR");
    if (sd_dir && sd_dir[0]) {
        int n1 = snprintf(path, sizeof(path), "%s/aquarium/%s", sd_dir, short_name);
        if (n1 > 0 && (size_t)n1 < sizeof(path)) {
            FILE *fp = fopen(path, "rb");
            if (fp) {
                if (from_sd) *from_sd = true;
                return fp;
            }
        }
        if (strcmp(short_name, file) != 0) {
            int n2 = snprintf(path, sizeof(path), "%s/aquarium/%s", sd_dir, file);
            if (n2 > 0 && (size_t)n2 < sizeof(path)) {
                FILE *fp = fopen(path, "rb");
                if (fp) {
                    if (from_sd) *from_sd = true;
                    return fp;
                }
            }
        }
    }
    const char *dir = getenv("COVERDESK_ASSET_DIR");
    if (!dir) dir = ".";
    if (dir[0]) {
        int n1 = snprintf(path, sizeof(path), "%s/%s", dir, file);
        if (n1 > 0 && (size_t)n1 < sizeof(path)) {
            FILE *fp = fopen(path, "rb");
            if (fp) return fp;
        }
        if (strcmp(short_name, file) != 0) {
            int n2 = snprintf(path, sizeof(path), "%s/%s", dir, short_name);
            if (n2 > 0 && (size_t)n2 < sizeof(path)) {
                FILE *fp = fopen(path, "rb");
                if (fp) return fp;
            }
        }
    }
    return NULL;
#endif
}

static void close_asset_ex(FILE *fp, bool sd_locked)
{
    if (fp) fclose(fp);
#ifdef CONFIG_AQUARIUM
    if (sd_locked) codex_sd0_font_unlock();
#else
    (void)sd_locked;
#endif
}

uint8_t *aquarium_load_asset_bytes(const char *file, size_t max_bytes, size_t *out_len, bool *from_sd)
{
    bool is_sd = false, locked = false;
    FILE *fp = open_asset_ex(file, &is_sd, &locked);
    if (!fp) return NULL;
#ifdef CONFIG_AQUARIUM
    long length = (long)flen(fp);
#else
    long length = (fseek(fp, 0, SEEK_END) == 0) ? ftell(fp) : -1;
    if (length >= 0 && fseek(fp, 0, SEEK_SET) != 0) length = -1;
#endif
    uint8_t *data = NULL;
    if (length >= 4 && (size_t)length <= max_bytes) {
        data = (uint8_t *)malloc((size_t)length);
        if (data && !read_exact_file(fp, data, (size_t)length)) {
            free(data);
            data = NULL;
        }
    }
    close_asset_ex(fp, locked);
    if (!data) return NULL;
    if (out_len) *out_len = (size_t)length;
    if (from_sd) *from_sd = is_sd;
    if (strcmp(file, "aq_fish25d.bin") == 0) asset_from_sd[ASSET_SLOT_FISH25D] = is_sd;
    return data;
}

bool aquarium_read_asset_slice(const char *file, uint32_t offset, void *out, size_t len, bool *from_sd)
{
    if (!file || !out || !len) return false;
    bool is_sd = false, locked = false;
    FILE *fp = open_asset_ex(file, &is_sd, &locked);
    if (!fp) return false;
    bool ok = (fseek(fp, (long)offset, SEEK_SET) == 0) &&
              read_exact_file(fp, (uint8_t *)out, len);
    close_asset_ex(fp, locked);
    if (ok) {
        if (from_sd) *from_sd = is_sd;
        if (strcmp(file, "aq_fish25d.bin") == 0 && is_sd) asset_from_sd[ASSET_SLOT_FISH25D] = true;
    }
    return ok;
}

static uint8_t *load_sprite_art(const char *file, sprite_art_t *art, int count, long limit, int slot)
{
    size_t length = 0;
    bool is_sd = false;
    uint8_t *data = aquarium_load_asset_bytes(file, (size_t)limit, &length, &is_sd);
    if (slot >= 0 && slot < ASSET_SLOT_COUNT) asset_from_sd[slot] = false;
    if (!data || length<4) { free(data); return NULL; }
    const bool wide=memcmp(data,"AQS2",4)==0;
    if (!wide && memcmp(data,"AQS1",4)!=0) { free(data); return NULL; }

    size_t at = 4;
    for (int i = 0; i < count; ++i) {
        if (length-at < (wide ? 6u : 5u)) break;
        int w = data[at++];
        if(wide) w|=(unsigned)data[at++]<<8;
        int h = data[at], ax = data[at+1], ay = data[at+2], tail = data[at+3];
        at += 4;
        if (!w || w > (wide ? SPRITE_MAX_WIDTH-8 : 200) || !h || h > (wide ? 144 : 120) ||
            ax >= w || ay >= h || tail >= ax ||
            length-at < (size_t)w*h*3u) break;
        art[i] = (sprite_art_t){data+at,w,h,ax,ay,tail};
        at += (size_t)w*h*3u;
        if (i==count-1 && at==length) {
            if (slot >= 0 && slot < ASSET_SLOT_COUNT) asset_from_sd[slot] = is_sd;
            return data;
        }
    }
    free(data);
    return NULL;
}

bool aquarium_fish_art_ready(void) { return fish_art_data != NULL; }
bool aquarium_benthic_art_ready(void) { return benthic_art_data != NULL; }
static bool large_shark(void) { return shark_art_data && shark_art[0].width==SHARK_LARGE_WIDTH; }

/* The mirror displays the master's progress but only writes its own profile. */
static void local_profile(unsigned *out_fed,unsigned *out_affinity,unsigned *out_theme,bool *out_muted,int *out_role)
{
    *out_fed=saved_local_valid ? saved_fed : fed;
    *out_affinity=saved_local_valid ? saved_affinity : affinity;
    *out_theme=saved_local_valid ? saved_theme : theme;
    *out_muted=aquarium_sound_is_muted();
    *out_role=role;
}

#ifndef CONFIG_AQUARIUM
enum { CFG_AQUARIUM_STATE_A=32, CFG_AQUARIUM_STATE_B=33 };
extern int aquarium_test_vm_read(uint16_t key,void *data,uint16_t size);
extern int aquarium_test_vm_write(uint16_t key,const void *data,uint16_t size);
#define syscfg_read aquarium_test_vm_read
#define syscfg_write aquarium_test_vm_write
#endif
static const uint16_t state_keys[]={CFG_AQUARIUM_STATE_A,CFG_AQUARIUM_STATE_B};
enum {
    PROFILE_V4_WORDS = 8+AQUARIUM_INDIVIDUAL_COUNT/2,
    PROFILE_EXTRA = 7+AQUARIUM_BOND_SLOTS/2,
    PROFILE_ROSTER = PROFILE_EXTRA+AQUARIUM_MAX_FISH/4,
    PROFILE_COUNT = PROFILE_ROSTER+AQUARIUM_MAX_FISH/4,
    PROFILE_WORDS = PROFILE_COUNT+2, AUTO_ROSTER = 255
};
static uint32_t state_seq, state_first, state_last;
static bool state_dirty;
static int state_slot;
static uint32_t state_hash(const uint32_t *record,unsigned words)
{
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<words;++i) for(unsigned j=0;j<4;++j)
        hash=(hash^((record[i]>>(j*8))&255u))*16777619u;
    return hash;
}
static uint8_t profile_byte(const uint32_t *record,unsigned index)
{
    return record[index/4]>>((index%4)*8);
}

/* V5/V6: bits 8..11 are the original scene tag, bit 12 belongs to Dave.
 * Use spare bit 13 for tags 16..31, retaining all older records verbatim. */
static unsigned profile_scene_tag(uint32_t meta)
{
    return ((meta>>8)&15u) | ((meta>>9)&16u);
}
static bool valid_roster_record(const uint32_t *v)
{
    unsigned count=v[PROFILE_COUNT]&0xFFu;
    if(profile_scene_tag(v[PROFILE_COUNT])>AQUARIUM_SCENE_FILE_BASE+AQUARIUM_SCENE_COUNT) return false;
    if(count==AUTO_ROSTER) return true;
    if(count>AQUARIUM_MAX_FISH) return false;
    uint64_t ids=0;
    for(unsigned i=0;i<count;++i) {
        unsigned id=profile_byte(v+PROFILE_ROSTER,i);
        if(id>=AQUARIUM_BOND_SLOTS || id==AQUARIUM_RETIRED_EEL_ID || (ids&(UINT64_C(1)<<id))) return false;
        if(id>=AQUARIUM_INDIVIDUAL_COUNT) {
            unsigned kind=profile_byte(v+PROFILE_EXTRA,id-AQUARIUM_INDIVIDUAL_COUNT);
            if(kind>=AQUARIUM_SPECIES_ID_LIMIT || kind==AQUARIUM_RETIRED_EEL_ID) return false;
        }
        ids|=UINT64_C(1)<<id;
    }
    return true;
}
static bool state_read(int slot,uint32_t *v)
{
    int n=syscfg_read(state_keys[slot],v,PROFILE_WORDS*sizeof(*v));
    if (n!=7*sizeof(*v) && n!=8*sizeof(*v) && n!=PROFILE_V4_WORDS*sizeof(*v) &&
        n!=PROFILE_WORDS*sizeof(*v)) return false;
    if (v[2]>1000000u || v[3]>1000000u || v[4]>=AQUARIUM_THEME_COUNT) return false;
    /* V6 keeps the A/B record size. Word 5 holds mute in bit 0, duty in bits 8..15. */
    if(v[0]==0x41513036u) {
        if(n!=PROFILE_WORDS*sizeof(*v) || (v[5]&0xfeu) ||
           (v[5]>>8)<AQUARIUM_MIN_BRIGHTNESS || (v[5]>>8)>AQUARIUM_MAX_BRIGHTNESS) return false;
    } else if(v[5]>1) return false;
    if (n==7*sizeof(*v)) {
        if(v[0]!=0x41513032u || v[6]!=state_hash(v,6)) return false;
        v[6]=AQUARIUM_ROLE_SOLO;
        return true;
    }
    if(v[6]>=AQUARIUM_ROLE_COUNT) return false;
    if(n==8*sizeof(*v)) return v[0]==0x41513033u && v[7]==state_hash(v,7);
    if(n==PROFILE_V4_WORDS*sizeof(*v))
        return v[0]==0x41513034u && v[PROFILE_V4_WORDS-1]==state_hash(v,PROFILE_V4_WORDS-1);
    return (v[0]==0x41513035u || v[0]==0x41513036u) && v[PROFILE_WORDS-1]==state_hash(v,PROFILE_WORDS-1) && valid_roster_record(v);
}
static bool state_load(void)
{
    uint32_t a[PROFILE_WORDS],b[PROFILE_WORDS];
    bool have_a=state_read(0,a),have_b=state_read(1,b);
    state_dirty=false; state_seq=0; state_slot=-1;
    if(!have_a && !have_b) return false;
    state_slot=have_b && (!have_a || (int32_t)(b[1]-a[1])>0);
    const uint32_t *v=state_slot ? b : a;
    state_seq=v[1]; fed=v[2]; affinity=v[3]; theme=v[4]; role=(aquarium_role_t)v[6];
    bool has_roster=v[0]==0x41513035u || v[0]==0x41513036u;
    if(v[0]==0x41513036u) brightness=v[5]>>8;
    if(v[0]==0x41513034u || has_roster) {
        unsigned count=has_roster ? AQUARIUM_BOND_SLOTS : AQUARIUM_INDIVIDUAL_COUNT;
        for(unsigned i=0;i<count;++i) fish_bonds[i]=(uint16_t)(v[7+i/2]>>((i%2)*16));
    }
    if(has_roster) {
        saved_roster_count=(int)(v[PROFILE_COUNT]&0xFFu);
        unsigned stag=profile_scene_tag(v[PROFILE_COUNT]);
        if(stag>=1u) {
            scene=stag>AQUARIUM_SCENE_FILE_BASE ? stag-AQUARIUM_SCENE_FILE_BASE-1u : AQUARIUM_SCENE_JADE;
            scene_saved_explicit=true;
        }
        saved_dave_challenge=(v[PROFILE_COUNT]&(1u<<14))!=0;
        saved_dave_active=((v[PROFILE_COUNT]>>12)&1u)!=0;
        saved_dave_caught=(unsigned)(v[PROFILE_COUNT]>>16);
        for(unsigned i=0;i<AQUARIUM_MAX_FISH;++i) {
            extra_kind[i]=profile_byte(v+PROFILE_EXTRA,i);
            saved_roster[i]=profile_byte(v+PROFILE_ROSTER,i);
        }
    }
    return (v[5]&1u)!=0;
}
static void state_change(void)
{
    if(!state_dirty) state_first=clock_ms;
    state_last=clock_ms; state_dirty=true;
}
static void state_poll(void)
{
    if(!state_dirty || (clock_ms-state_last<1500 && clock_ms-state_first<6000)) return;
    int slot=state_slot==0 ? 1 : 0;
    unsigned local_fed,local_affinity,local_theme;
    bool muted;
    int local_role;
    local_profile(&local_fed,&local_affinity,&local_theme,&muted,&local_role);
    uint32_t v[PROFILE_WORDS]={0x41513036u,state_seq+1,local_fed,local_affinity,local_theme,
                               (uint32_t)muted|((uint32_t)brightness<<8),local_role};
    uint32_t check[PROFILE_WORDS];
    for(unsigned i=0;i<AQUARIUM_BOND_SLOTS;++i)
        v[7+i/2]|=(uint32_t)fish_bonds[i]<<((i%2)*16);
    for(unsigned i=0;i<AQUARIUM_MAX_FISH;++i) {
        v[PROFILE_EXTRA+i/4]|=(uint32_t)extra_kind[i]<<((i%4)*8);
        v[PROFILE_ROSTER+i/4]|=(uint32_t)saved_roster[i]<<((i%4)*8);
    }
    unsigned stag=scene_saved_explicit ? (saved_local_valid ? saved_scene : scene)+AQUARIUM_SCENE_FILE_BASE+1u : 0u;
    v[PROFILE_COUNT]=((uint32_t)saved_roster_count&0xFFu)|
                     ((stag&15u)<<8)|((stag&16u)<<9)|
                     ((aquarium_dave_is_active() ? 1u : 0u)<<12)|
                     ((aquarium_dave_challenge() ? 1u : 0u)<<14)|
                     ((uint32_t)LV_MIN(aquarium_dave_get_caught(),0xFFFFu)<<16);
    v[PROFILE_WORDS-1]=state_hash(v,PROFILE_WORDS-1);
    if(syscfg_write(state_keys[slot],v,sizeof(v))==sizeof(v) && state_read(slot,check) && !memcmp(v,check,sizeof(v))) {
        state_slot=slot; state_seq=v[1]; state_dirty=false;
    } else state_first=state_last=clock_ms;
}
#ifndef CONFIG_AQUARIUM
void aquarium_test_persisted_state(unsigned *f,unsigned *a,unsigned *t,bool *muted,int *r)
{
    local_profile(f,a,t,muted,r);
}
#endif

static void add_affinity(unsigned amount)
{
    affinity=LV_MIN(1000000u,affinity+amount);
    state_change();
}

static int clamp(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
static int wave(unsigned a)
{
    /* Parabolic sine approximation; phase is one turn per 256 units. */
    int x = (int)(a & 127u);
    int y = x * (128 - x) / 16;
    return a & 128u ? -y : y;
}
static unsigned random_below(unsigned n)
{
    rng = rng * 1664525u + 1013904223u;
    return (rng >> 8) % n;
}
static uint16_t rgb(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) | ((c >> 3) & 31));
}
static uint16_t blend(uint16_t b, uint16_t f, unsigned a)
{
    unsigned t = 32 - a;
    return (uint16_t)((((((b & 0xf81fu) * t + (f & 0xf81fu) * a) >> 5) & 0xf81fu)) |
                      ((((b & 0x7e0u) * t + (f & 0x7e0u) * a) >> 5) & 0x7e0u));
}
static void dot(int x, int y, uint16_t color, unsigned alpha)
{
    if ((unsigned)x >= W || (unsigned)y >= H) return;
    uint16_t *dst = pixels + y * W + x;
    *dst = alpha == 32 ? color : blend(*dst, color, alpha);
}
static void mark_flush(rect_t r)
{
#ifdef CONFIG_AQUARIUM
    if (flush_all) return;
    for (int y=r.y0;y<=r.y1;++y) {
        flush_x0[y]=LV_MIN(flush_x0[y],r.x0);
        flush_x1[y]=LV_MAX(flush_x1[y],r.x1);
    }
#else
    (void)r;
#endif
}

#ifdef CONFIG_AQUARIUM
static void flush_frame(void)
{
    if (flush_all) {
        DcuFlushRegion((u32 *)frame,(u32)FRAME_BYTES);
        flush_all=false;
        return;
    }
    /* RGB565 rows and frame storage are cache-line aligned. Coalesce narrow row gaps
     * to avoid ~350 separate WL83 D-Cache drain barriers per frame. */
    size_t from=0, to=0;
    for(int y=0;y<H;++y) {
        if(flush_x0[y]>flush_x1[y]) continue;
        size_t start=(size_t)y*W*2+((flush_x0[y]*2u)&~31u);
        size_t end=(size_t)y*W*2+(((flush_x1[y]+1u)*2u+31u)&~31u);
        if(to && start>to+4096u) {
            DcuFlushRegion((u32 *)((uint8_t *)frame+from),to-from);
            to=0;
        }
        if(!to) from=start;
        to=end;
    }
    if(to) DcuFlushRegion((u32 *)((uint8_t *)frame+from),to-from);
}
#endif

static void mark(int x0, int y0, int x1, int y1)
{
    if (x1 < 0 || y1 < 0 || x0 >= W || y0 >= H) return;
    if (history->dirty_count >= sizeof(history->dirty) / sizeof(*history->dirty)) return;
    rect_t r={clamp(x0,0,W-1),clamp(y0,0,H-1),clamp(x1,0,W-1),clamp(y1,0,H-1)};
    history->dirty[history->dirty_count++]=r;
    mark_flush(r);
}
static void clear_ray_spans(void)
{
    memset(history->ray_tail,0,sizeof(history->ray_tail));
    history->ray_undo_used=0;
    for(unsigned r=0;r<PAINTED_RAYS;++r)
        for(int row=0;row<RAY_ROWS;++row) {
            history->ray_x0[r][row]=W;
            history->ray_x1[r][row]=-1;
        }
}

static void restore_rays(void)
{
    /* Undo in reverse paint order to recover the moving water or plants
     * under overlapping shafts. */
    for(int r=PAINTED_RAYS-1;r>=0;--r) {
        for(int row=history->ray_tail[r]-1;row>=0;--row) {
            const int x0=history->ray_x0[r][row], x1=history->ray_x1[r][row];
            if(x0>x1) continue;
            history->ray_x0[r][row]=W;
            history->ray_x1[r][row]=-1;
            const int y=RAY_TOP+row;
            const size_t width=(size_t)(x1-x0+1);
            const int at=y*W+x0;
            mark_flush((rect_t){x0,y,x1,y});
            /* In AQSC scenes only the surface moves underneath the rays.
             * Everything below it can be restored directly from the backdrop. */
            if (scene_is_3d && y >= SCENE_WATER_ROWS) {
                memcpy(frame+at,bg+at,width*sizeof(*frame));
            } else if(ray_undo) {
                history->ray_undo_used-=width;
                memcpy(frame+at,ray_undo+(history==histories ? 0 : SCENE_UNDO_PIXELS)+history->ray_undo_used,width*sizeof(*frame));
            } else {
                rest_y0=LV_MIN(rest_y0,y);
                rest_y1=LV_MAX(rest_y1,y);
                rest_x0[y]=LV_MIN(rest_x0[y],(uint16_t)x0);
                rest_x1[y]=LV_MAX(rest_x1[y],(uint16_t)x1);
                memcpy(frame+at,bg+at,width*sizeof(*frame));
            }
        }
        history->ray_tail[r]=0;
    }
}

static void restore(void)
{
    if(painted_backdrop) restore_rays();
    for (unsigned i = 0; i < history->dirty_count; ++i) {
        const rect_t r = history->dirty[i];
        mark_flush(r);
        if (painted_backdrop) {
            rest_y0=LV_MIN(rest_y0,r.y0);
            rest_y1=LV_MAX(rest_y1,r.y1);
        }
        for (int y = r.y0; y <= r.y1; ++y) {
            if (painted_backdrop) {
                rest_x0[y]=LV_MIN(rest_x0[y],r.x0);
                rest_x1[y]=LV_MAX(rest_x1[y],r.x1);
            }
            int at = y * W + r.x0;
            memcpy(frame + at, bg + at, (size_t)(r.x1 - r.x0 + 1) * sizeof(*frame));
        }
    }
    history->dirty_count = 0;

}
static void ellipse(int x, int y, int rx, int ry, uint16_t dark, uint16_t light, unsigned alpha)
{
    if (rx < 1 || ry < 1) return;
    for (int j = -ry; j <= ry; ++j) {
        int q = j * j * 256 / (ry * ry);
        uint16_t c = blend(dark, light, (unsigned)((ry - j) * 30 / (2 * ry)));
        for (int i = -rx; i <= rx; ++i) {
            int z = q + i * i * 256 / (rx * rx);
            if (z <= 256) dot(x+i,y+j,c,z < 221 ? alpha : alpha * (272 - (unsigned)z) / 51);
        }
    }
}
static void solid(int x, int y, int rx, int ry, uint32_t c, unsigned a)
{
    ellipse(x,y,rx,ry,rgb(c),rgb(c),a);
}
static void line(int ax, int ay, int bx, int by, int width, uint32_t color, unsigned alpha)
{
    int dx = bx - ax, dy = by - ay, count = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    int stride = width > 2 ? width / 2 : 1;
    for (int i = 0; i < count; i += stride)
        solid(ax+dx*i/count,ay+dy*i/count,width,width,color,alpha);
    solid(bx,by,width,width,color,alpha);
}
static int edge(int ax,int ay,int bx,int by,int x,int y)
{
    return (bx-ax)*(y-ay)-(by-ay)*(x-ax);
}
static void triangle(int ax,int ay,int bx,int by,int cx,int cy,uint32_t color,unsigned a)
{
    int orient = edge(ax,ay,bx,by,cx,cy);
    if (!orient) return;
    int lo_x = LV_MIN(ax, LV_MIN(bx,cx)), hi_x = LV_MAX(ax,LV_MAX(bx,cx));
    int lo_y = LV_MIN(ay, LV_MIN(by,cy)), hi_y = LV_MAX(ay,LV_MAX(by,cy));
    uint16_t c = rgb(color);
    for (int y = lo_y; y <= hi_y; ++y) for (int x = lo_x; x <= hi_x; ++x) {
        int u=edge(ax,ay,bx,by,x,y), v=edge(bx,by,cx,cy,x,y), w=edge(cx,cy,ax,ay,x,y);
        if (orient > 0 ? u>=0 && v>=0 && w>=0 : u<=0 && v<=0 && w<=0) dot(x,y,c,a);
    }
}
static int seabed_local(int x) { return 398 + wave(x/8)*9/256 + wave(x/4+71)*5/256; }
static int seabed(int x)
{
    if(linked && x>=AQUARIUM_RIGHT_VIEW_X) return seabed_local(W-1-clamp(x-AQUARIUM_RIGHT_VIEW_X,0,W-1));
    return seabed_local(x);
}
static uint32_t mix24(uint32_t a,uint32_t b,unsigned t)
{
    uint32_t c=0;
    for(unsigned s=0;s<24;s+=8) c|=((((a>>s)&255)*(256-t)+((b>>s)&255)*t)>>8)<<s;
    return c;
}
static uint16_t dither(uint32_t rgb24,int x,int y)
{
    static const uint8_t bayer[4][4]={{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
    unsigned t=bayer[y&3][x&3];
    unsigned r=LV_MIN(31u,((rgb24>>16)+t/2)>>3);
    unsigned g=LV_MIN(63u,(((rgb24>>8)&255u)+t/4)>>2);
    unsigned b=LV_MIN(31u,((rgb24&255u)+t/2)>>3);
    return (uint16_t)((r<<11)|(g<<5)|b);
}
static void prepare_plant_beds(void);
static void rebuild_plant_samples(void);

/* Retain the painted texture and reduce only the highlights that stand out
 * from the water on either side. */
static void soften_painted_rays(void)
{
    const bool mirrored=mirror_backdrop();
    for(unsigned i=0;i<PAINTED_RAYS;++i) {
        const tyndall_ray_t *r=&rays[i];
        if(r->filament) continue;
        for(int y=35;y<248;++y) {
            int center=r->top_x+(y-RAY_TOP)*r->slope256/256;
            if(mirrored) center=W-1-center;
            const int radius=48+(y-RAY_TOP)/9;
            const int envelope=LV_MIN(20,LV_MIN((y-35)*2,(248-y)/2));
            uint16_t *row=bg+y*W;
            const unsigned water=blend(row[clamp(center-radius,0,W-1)],
                                       row[clamp(center+radius,0,W-1)],16);
            for(int dx=-radius+1;dx<radius;++dx) {
                const int x=center+dx;
                if((unsigned)x>=W) continue;
                const uint16_t pixel=row[x];
                const unsigned pr=pixel>>11, pg=(pixel>>5)&63u, pb=pixel&31u;
                if(2*pr>=pg && pg>2*pb+6) continue;
                const uint16_t water_floor=(uint16_t)((LV_MIN(pr,water>>11)<<11) |
                    (LV_MIN(pg,(water>>5)&63u)<<5) | LV_MIN(pb,water&31u));
                const int f=(radius-abs(dx))*32/radius;
                const int alpha=envelope*f*f*(96-2*f)/32768;
                row[x]=blend(pixel,water_floor,(unsigned)alpha);
            }
        }
    }
}

static void free_scene_fg(void)
{
    free(scene_fg_rle);
    scene_fg_rle=NULL;
    scene_fg_rle_bytes=0;
    scene_portal_count=0;
    other_bank_ready=false;
    scene_is_3d=false;
    scene_has_mid=false;
    scene_right_wing=false;
    scene_z_mid=0;
    memset(scene_occ_grid,0,sizeof(scene_occ_grid));
    memset(scene_l2_solid,0,sizeof(scene_l2_solid));
    memset(scene_l1_any,0,sizeof(scene_l1_any));
}

static uint16_t rd_u16le(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1]<<8); }
static int16_t rd_i16le(const uint8_t *p) { return (int16_t)rd_u16le(p); }
static uint32_t rd_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}

static void build_scene_occ_grid(const uint8_t *rle,unsigned bytes,bool remote)
{
    uint8_t *grid=remote ? other_bank : scene_occ_grid;
    memset(grid,0,sizeof(scene_occ_grid));
    if(!remote) {
        for(int y=0;y<48;y++) { scene_water_x0[y]=5; scene_water_x1[y]=W-6; }
        memset(scene_l2_solid,0,sizeof(scene_l2_solid));
        memset(scene_l1_any,0,sizeof(scene_l1_any));
        memset(other_bank,0,sizeof(other_bank));
    }
    const uint8_t *offs=rle;
    const uint8_t *stream=rle+H*4u;
    const uint32_t slen=bytes-H*4u;
    for(int y=0;y<H;++y) {
        uint32_t off=rd_u32le(offs+(unsigned)y*4u);
        if(off==0xFFFFFFFFu || off>=slen) continue;
        const uint8_t *p=stream+off;
        const uint8_t *end=stream+slen;
        const int cy=y/OCC_CELL;
        uint8_t *grow=grid+cy*OCC_W;
        uint8_t *l1row=scene_l1_any+cy*OCC_W;
        uint8_t *l2row=scene_l2_solid+cy*OCC_W;
        uint8_t *cntrow=other_bank+cy*OCC_W;
        uint8_t top_solid[W];
        if(y<48) memset(top_solid,0,sizeof(top_solid));
        while(p<end) {
            uint8_t cmd=*p++;
            if(cmd==0) break;
            if(p+4>end) break;
            int sx=(int)rd_u16le(p);
            int ln=(int)rd_u16le(p+2);
            p+=4;
            if(ln<=0 || sx<0 || sx+ln>W) break;
            uint8_t layer=(cmd==1 || cmd==2) ? 2u : ((cmd==3 || cmd==4) ? 1u : 0u);
            if(cmd==1 || cmd==3) {
                int c0=sx/OCC_CELL, c1=(sx+ln-1)/OCC_CELL;
                for(int c=c0;c<=c1;++c) {
                    if(layer>grow[c]) grow[c]=layer;
                    if(remote) continue;
                    l1row[c]=1u;
                    if(cmd==1) {
                        l2row[c]=1u;
                        int bx0=LV_MAX(sx,c*OCC_CELL);
                        int bx1=LV_MIN(sx+ln-1,c*OCC_CELL+OCC_CELL-1);
                        cntrow[c]=(uint8_t)(cntrow[c]+(uint8_t)(bx1-bx0+1));
                    }
                }
                if(!remote && y<48) memset(top_solid+sx,1,(size_t)ln);
            } else if(cmd==2 || cmd==4) {
                if(p+ln>end) break;
                for(int x=0;x<ln;++x) {
                    if(p[x]>0u) {
                        int c=(sx+x)/OCC_CELL;
                        if(!remote) {
                            l1row[c]=1u;
                            if(cmd==2) l2row[c]=1u;
                        }
                        if(p[x]>=10u && layer>grow[c]) grow[c]=layer;
                    }
                }
                p+=ln;
            } else break;
        }
        if(!remote && y<48) {
            int ox0=5, ox1=W-6;
            while(ox0<=ox1 && top_solid[ox0]) ++ox0;
            while(ox1>=ox0 && top_solid[ox1]) --ox1;
            scene_water_x0[y]=(int16_t)ox0;
            scene_water_x1[y]=(int16_t)ox1;
        }
    }
    if(remote) return;
    for(int cy=0;cy<OCC_H;++cy) {
        int cell_h=LV_MIN(OCC_CELL,H-cy*OCC_CELL);
        for(int cx=0;cx<OCC_W;++cx) {
            int cell_w=LV_MIN(OCC_CELL,W-cx*OCC_CELL);
            int idx=cy*OCC_W+cx;
            if((int)other_bank[idx]>=cell_w*cell_h) scene_l2_solid[idx]=2u;
        }
    }
}

static inline uint8_t scene_l2_tile_at(int screen_x, int screen_y, bool mirrored)
{
    int bx = mirrored ? (W - 1 - screen_x) : screen_x;
    return scene_l2_solid[(screen_y >> 3) * OCC_W + (bx >> 3)];
}

static inline bool rect_has_scene_fg(rect_t r, uint8_t min_layer)
{
    const bool mirrored = mirror_backdrop();
    int x0 = clamp(r.x0, 0, W - 1), x1 = clamp(r.x1, 0, W - 1);
    int y0 = clamp(r.y0, 0, H - 1), y1 = clamp(r.y1, 0, H - 1);
    if (x0 > x1 || y0 > y1) return false;
    if (mirrored) { int t0 = W - 1 - x1, t1 = W - 1 - x0; x0 = t0; x1 = t1; }
    const uint8_t *grid = (min_layer >= 2u) ? scene_l2_solid : scene_l1_any;
    int cx0 = x0 >> 3, cx1 = x1 >> 3, cy0 = y0 >> 3, cy1 = y1 >> 3;
    for (int cy = cy0; cy <= cy1; ++cy) {
        const uint8_t *row = grid + cy * OCC_W;
        for (int cx = cx0; cx <= cx1; ++cx) {
            if (row[cx]) return true;
        }
    }
    return false;
}

static uint8_t scene_occ_at_box(int sx,int sy,int hw,int hh)
{
    if(!scene_is_3d) return 0u;
    const uint8_t *grid=scene_occ_grid;
    if(catalogue_mode && !following() && sx>=AQUARIUM_RIGHT_VIEW_X) {
        if(!other_bank_ready) return 0;
        sx-=AQUARIUM_RIGHT_VIEW_X;
        grid=other_bank;
    }
    if(sx+hw<0 || sx-hw>=W) return 0;
    const bool mirrored=mirror_backdrop();
    int x0=clamp(sx-hw,0,W-1), x1=clamp(sx+hw,0,W-1);
    int y0=clamp(sy-hh,0,H-1), y1=clamp(sy+hh,0,H-1);
    if(mirrored) { int t0=W-1-x1, t1=W-1-x0; x0=t0; x1=t1; }
    int cx0=x0/OCC_CELL, cx1=x1/OCC_CELL;
    int cy0=y0/OCC_CELL, cy1=y1/OCC_CELL;
    uint8_t best=0u;
    for(int cy=cy0;cy<=cy1;++cy) {
        const uint8_t *row=grid+cy*OCC_W;
        for(int cx=cx0;cx<=cx1;++cx) {
            if(row[cx]>best) {
                best=row[cx];
                if(best>=2u) return 2u;
            }
        }
    }
    return best;
}

/* Find water beside each painted bank once on scene load. Many of the
 * original headers share a nominal portal buried in the new artwork. */
static void align_shelter(cave_portal_t *pt,const uint8_t *grid)
{
    int best=INT_MAX,bx=pt->cx,by=pt->cy;
    for(int y=356;y>=132;y-=16) {
        for(int x=100;x<W-100;x+=16) {
            int cost=abs(pt->cx-x)+abs(pt->cy-y);
            if(cost>=best) continue;
            bool blocked=false;
            for(int j=(y-42)/OCC_CELL;j<=(y+48)/OCC_CELL && !blocked;j++)
                for(int k=(x-50)/OCC_CELL;k<=(x+50)/OCC_CELL;k++)
                    if(grid[j*OCC_W+k]) { blocked=true; break; }
            if(!blocked) { best=cost; bx=x; by=y; }
        }
    }
    if(best!=INT_MAX) {
        int direction=pt->exit_x>=pt->cx ? 1 : -1;
        pt->cx=bx; pt->cy=by;
        pt->exit_x=clamp(bx+direction*148,100,W-100);
        pt->exit_y=clamp(by-60,135,280);
        /* A patch of open water among plants is not a dark tunnel. */
        pt->flags|=4u;
    }
}

typedef struct {
    cave_portal_t portals[SCENE_MAX_PORTALS];
    uint8_t *rle;
    uint32_t bytes;
    unsigned count;
    int8_t mid;
    bool sd,right;
} scene_asset_t;

static bool read_scene(scene_asset_t *out,unsigned idx,const char *suffix,uint16_t *dest)
{
    char file[24];
    bool is_sd=false, locked=false;
    snprintf(file,sizeof(file),"aq_scene%u%s.bin",idx,suffix);
    FILE *fp=open_asset_ex(file,&is_sd,&locked);
    if(!fp) return false;
    uint8_t hdr[16];
    bool ok=read_exact_file(fp,hdr,sizeof(hdr)) && memcmp(hdr,"AQSC",4)==0 &&
            rd_u16le(hdr+4)==W && rd_u16le(hdr+6)==H;
    unsigned pcount=ok ? hdr[8] : 0;
    uint8_t ver=ok ? hdr[9] : 0;
    int8_t z_mid_hdr=ok ? (int8_t)hdr[10] : 0;
    uint32_t fg_bytes=ok ? rd_u32le(hdr+12) : 0;
    if(!ok || pcount<1u || pcount>SCENE_MAX_PORTALS || fg_bytes<H*4u || fg_bytes>262144u) {
        close_asset_ex(fp,locked);
        return false;
    }
    for(unsigned i=0;i<pcount;++i) {
        uint8_t pb[16];
        if(!read_exact_file(fp,pb,sizeof(pb))) { close_asset_ex(fp,locked); return false; }
        out->portals[i]=(cave_portal_t){
            .cx=rd_i16le(pb+0), .cy=rd_i16le(pb+2),
            .rx=rd_i16le(pb+4), .ry=rd_i16le(pb+6),
            .exit_x=rd_i16le(pb+8), .exit_y=rd_i16le(pb+10),
            .z_front=(int8_t)pb[12], .z_deep=(int8_t)pb[13],
            .max_size=pb[14], .flags=pb[15]
        };
    }
    if(dest ? !read_exact_file(fp,dest,FRAME_BYTES) : fseek(fp,16+16*pcount+FRAME_BYTES,SEEK_SET)!=0) {
        close_asset_ex(fp,locked);
        return false;
    }
    uint8_t *rle=malloc(fg_bytes);
    if(!rle || !read_exact_file(fp,rle,fg_bytes)) {
        free(rle);
        close_asset_ex(fp,locked);
        return false;
    }
    close_asset_ex(fp,locked);
    out->sd=is_sd;
    out->rle=rle;
    out->bytes=fg_bytes;
    out->count=pcount;
    out->mid=ver>=2u ? z_mid_hdr : out->portals[0].z_front;
    out->right=suffix[0]=='r';
    return true;
}

static void install_scene(const scene_asset_t *asset)
{
    memcpy(scene_portals,asset->portals,asset->count*sizeof(*scene_portals));
    asset_from_sd[ASSET_SLOT_BACKDROP]=asset->sd;
    scene_fg_rle=asset->rle;
    scene_fg_rle_bytes=asset->bytes;
    scene_portal_count=asset->count;
    scene_has_mid=asset->mid>scene_portals[0].z_front;
    scene_z_mid=scene_has_mid ? asset->mid : scene_portals[0].z_front;
    scene_is_3d=true;
    scene_right_wing=asset->right;
    build_scene_occ_grid(asset->rle,asset->bytes,false);
    for(unsigned i=0;i<asset->count;i++) align_shelter(&scene_portals[i],scene_occ_grid);
}

static void install_navigation(const scene_asset_t *asset)
{
    unsigned first=scene_portal_count;
    scene_portals[first]=asset->portals[0];
    build_scene_occ_grid(asset->rle,asset->bytes,true);
    align_shelter(&scene_portals[first],other_bank);
    scene_portals[first].cx+=AQUARIUM_RIGHT_VIEW_X;
    scene_portals[first].exit_x+=AQUARIUM_RIGHT_VIEW_X;
    other_bank_ready=true;
}

static bool read_3d_scene_file(unsigned idx,const char *suffix,bool navigation)
{
    scene_asset_t asset;
    if(!read_scene(&asset,idx,suffix,navigation ? NULL : bg)) return false;
    if(!navigation) { install_scene(&asset); return true; }
    bool ok=asset.count==1 && scene_portal_count<SCENE_MAX_PORTALS && asset.mid==scene_z_mid;
    if(ok) install_navigation(&asset);
    free(asset.rle);
    return ok;
}

static bool load_3d_scene_file(unsigned idx)
{
    if(idx>=AQUARIUM_SCENE_COUNT) return false;
    idx+=AQUARIUM_SCENE_FILE_BASE;
    /* Older cards without a combined scene fall back to the left asset. */
    const aquarium_role_t view=display_role();
    if(view==AQUARIUM_ROLE_SOLO && read_3d_scene_file(idx,"s",false)) return true;
    if(view==AQUARIUM_ROLE_RIGHT && read_3d_scene_file(idx,"r",false)) return true;
    if(!read_3d_scene_file(idx,"",false)) return false;
    /* Current AQSC pairs each have one local portal. Keep foreign coordinates
     * out of the standalone scene when waiting for a peer. */
    if(view==AQUARIUM_ROLE_LEFT && scene_portal_count==1)
        other_bank_ready=read_3d_scene_file(idx,"r",true);
    return true;
}

static void composite_scene_fg(rect_t r,uint8_t min_layer)
{
    if(!scene_is_3d || !scene_fg_rle || scene_fg_rle_bytes<H*4u) return;
    if(!rect_has_scene_fg(r, min_layer)) return;
    int x0=clamp(r.x0,0,W-1), x1=clamp(r.x1,0,W-1);
    int y0=clamp(r.y0,0,H-1), y1=clamp(r.y1,0,H-1);
    if(x0>x1 || y0>y1) return;
    const uint8_t *offs=scene_fg_rle;
    const uint8_t *stream=scene_fg_rle+H*4u;
    const uint32_t slen=scene_fg_rle_bytes-H*4u;
    const bool mirrored=mirror_backdrop();
    for(int y=y0;y<=y1;++y) {
        uint32_t off=rd_u32le(offs+(unsigned)y*4u);
        if(off==0xFFFFFFFFu || off>=slen) continue;
        const uint8_t *p=stream+off;
        const uint8_t *end=stream+slen;
        uint16_t *dst=frame+y*W;
        const uint16_t *src=bg+y*W;
        while(p<end) {
            uint8_t cmd=*p++;
            if(cmd==0) break;
            if(p+4>end) break;
            int sx=(int)rd_u16le(p);
            int ln=(int)rd_u16le(p+2);
            p+=4;
            if(ln<=0 || sx<0 || sx+ln>W) break;
            uint8_t layer=(cmd==1 || cmd==2) ? 2u : ((cmd==3 || cmd==4) ? 1u : 0u);
            if(cmd==1 || cmd==3) {
                if(layer>=min_layer) {
                    int dx0=mirrored ? (W-(sx+ln)) : sx;
                    int dx1=dx0+ln-1;
                    if(dx1>=x0 && dx0<=x1) {
                        int cx0=LV_MAX(dx0,x0), cx1=LV_MIN(dx1,x1);
                        memcpy(dst+cx0,src+cx0,(size_t)(cx1-cx0+1)*sizeof(*dst));
                    }
                }
            } else if(cmd==2 || cmd==4) {
                if(p+ln>end) break;
                if(layer>=min_layer) {
                    int dx0=mirrored ? (W-(sx+ln)) : sx;
                    int dx1=dx0+ln-1;
                    if(dx1>=x0 && dx0<=x1) {
                        int cx0=LV_MAX(dx0,x0), cx1=LV_MIN(dx1,x1);
                        for(int x=cx0;x<=cx1;++x) {
                            int idx_a=mirrored ? (ln-1-(x-dx0)) : (x-dx0);
                            unsigned a=p[idx_a];
                            if(a>=32u) dst[x]=src[x];
                            else if(a>0u) dst[x]=blend(dst[x],src[x],a);
                        }
                    }
                }
                p+=ln;
            } else break;
        }
    }
}

static void tint_backdrop(void);

static bool load_painted_backdrop(void)
{
    free_scene_fg();
    asset_from_sd[ASSET_SLOT_BACKDROP]=false;
    bool loaded_3d=load_3d_scene_file(scene);
    if(!loaded_3d) {
        bool is_sd=false, locked=false;
        FILE *fp = open_asset_ex("aq_day.rgb565",&is_sd,&locked);
        if (!fp) return false;
        bool valid = read_exact_file(fp,bg,FRAME_BYTES);
        close_asset_ex(fp,locked);
        if (!valid) return false;
        asset_from_sd[ASSET_SLOT_BACKDROP]=is_sd;
    }

    if(mirror_backdrop()) {
        for(int y=0;y<H;++y) for(int x=0;x<W/2;++x) {
            uint16_t *p=bg+y*W, t=p[x]; p[x]=p[W-1-x]; p[W-1-x]=t;
        }
        for(unsigned i=0;i<scene_portal_count;++i) {
            scene_portals[i].cx=(int16_t)(W-1-scene_portals[i].cx);
            scene_portals[i].exit_x=(int16_t)(W-1-scene_portals[i].exit_x);
        }
    }
    if(!scene_is_3d) {
        prepare_plant_beds();
        soften_painted_rays();
    }
    tint_backdrop();
    return true;
}

static void tint_backdrop(void)
{
    if (theme != AQUARIUM_THEME_DAY) {
        const bool sunset = theme == AQUARIUM_THEME_SUNSET;
        for (int i = 0; i < W * H; ++i) {
            unsigned r = bg[i] >> 11;
            unsigned g = (bg[i] >> 5) & 63u;
            unsigned b = bg[i] & 31u;
            unsigned red, green, blue;
            if (sunset) {
                red = LV_MIN(31u, (15u * r + 3u * g + 3u * b) / 16u);
                green = 3u * g / 4u;
                blue = LV_MIN(31u, (13u * b + g + r) / 16u);
            } else {
                red = (5u * r + b) / 10u;
                green = (8u * g + 3u * b) / 16u;
                blue = LV_MIN(31u, (13u * b + 2u * g + r) / 16u);
            }
            bg[i] = (uint16_t)((red<<11)|(green<<5)|blue);
        }
    }
}

static void render_procedural_backdrop(void)
{
    const palette_t *p = &palettes[theme];
    pixels = bg;
    for (int x = 0; x < W; ++x) {
        int sand = seabed(x);
        for (int y = 0; y < H; ++y) {
            uint32_t c;
            if (y >= sand) {
                c = mix24(p->sand,p->base,(unsigned)((y-sand)*232/(H-sand)));
                if (y < sand+2) c = mix24(c,p->light,96);
            } else {
                c = y < 155 ? mix24(p->top,p->mid,(unsigned)y*256/155) :
                              mix24(p->mid,p->deep,(unsigned)(y-155)*256/(H-155));
                unsigned vignette = (unsigned)abs(x-610)*8/70;
                c = mix24(c,p->deep,vignette);
                int beam = clamp((x-y/3+1600)%226-113,-113,113);
                int a = (44-abs(beam))*(H-y)*8/1750;
                if (a > 0) c = mix24(c,p->light,(unsigned)a);
            }
            bg[y * W + x] = dither(c,x,y);
        }
    }
    for (int i = 0; i < 2; ++i) {
        int x = i ? 842 : 315, y = seabed(x)+3;
        ellipse(x,y+7,95,15,rgb(0x212c2b),rgb(p->base),28);
        ellipse(x-20,y-3,58,23,rgb(0x323d3a),rgb(0x6d8170),32);
        ellipse(x+32,y-10,53,29,rgb(0x263a39),rgb(0x5a7569),32);
        solid(x+21,y-25,40,5,p->plant,23);
        solid(x-37,y-16,28,4,0x6c986a,18);
    }
    for (int i = 0; i < 32; ++i) {
        int x = 22+i*40+(i*13)%23, y = seabed(x)+10+i*17%35;
        ellipse(x,y,7+i%13,3+i%6,rgb(p->base),rgb(i%3 ? p->sand : 0xa4a096),30);
    }
}

static void prepare_plant_beds(void)
{
    const bool mirrored=mirror_backdrop();
    for(unsigned i=0;i<PAINTED_PLANTS;++i) {
        const plant_bed_t *bed=&plant_beds[i];
        plant_row_t *rows=plant_rows[i];
        const int left=mirrored ? W-1-bed->right : bed->left;
        const int width=bed->right-bed->left+1;
        const int height=bed->base-bed->tip;
        const int threshold=bed->sway>=10 ? 8 : 4;
        const int peak=LV_MIN(PLANT_SHIFT_BIAS,bed->sway*23/4);
        for(int r=0;r<height;++r) {
            const uint16_t *row=bg+(bed->tip+r)*W+left;
            int first=width,last=-1;
            for(int x=0;x<width;++x) {
                unsigned color=row[x], green=(color>>5)&63u, blue=color&31u;
                if(green>=11 && green>=blue*2+threshold) { first=LV_MIN(first,x); last=x; }
            }
            rows[r].start=(uint8_t)(last<0 ? width : LV_MAX(0,first-24));
            rows[r].end=(uint8_t)(last<0 ? 0 : LV_MIN(width-1,last+24));
            const int above_root=(height-r)*256/height;
            const int tip_fade=LV_MIN(r,16);
            rows[r].gain=(uint8_t)(peak*above_root*above_root*tip_fade/(65536*16));
            rows[r].lag=(uint8_t)(above_root/7);
        }
        /* Limit how quickly the horizontal boundary can approach the leaves
         * from one row to the next, including short gaps in the color mask. */
        for(int r=1;r<height;++r) {
            rows[r].start=(uint8_t)LV_MIN(rows[r].start,rows[r-1].start+2);
            rows[r].end=(uint8_t)LV_MAX(rows[r].end,rows[r-1].end-2);
        }
        for(int r=height-2;r>=0;--r) {
            rows[r].start=(uint8_t)LV_MIN(rows[r].start,rows[r+1].start+2);
            rows[r].end=(uint8_t)LV_MAX(rows[r].end,rows[r+1].end-2);
        }
    }
}

static void prepare_light_buffers(void);

static void select_surface(frame_history_t *surface)
{
    history=surface;
    frame=pixels=history->data;
    source.data=(const uint8_t *)frame;
}

static void reset_surface(frame_history_t *surface)
{
    select_surface(surface);
    memcpy(frame,bg,FRAME_BYTES);
    memset(history->water_off,127,sizeof(history->water_off));
    memset(plant_shift,0,sizeof(plant_shift));
    clear_ray_spans();
    plant_flow_prev=history->water_phase_prev=UINT32_MAX;
    history->fresh=true;
    history->dirty_count = 0;
}

static void reset_frame(void)
{
#ifdef CONFIG_AQUARIUM
    drain_presenter();
#endif
    if (scene_is_3d && histories[1].data) reset_surface(&histories[1]);
    reset_surface(&histories[0]);
}

static void render_backdrop(void)
{
    painted_backdrop = load_painted_backdrop();
    rebuild_plant_samples();
    if(painted_backdrop) prepare_light_buffers();
    if (!painted_backdrop) render_procedural_backdrop();
    reset_frame();
}

/* Distribute the fractional horizontal shift across eight rows. Copy the
 * painted span directly and blend only where it meets the surrounding water. */
static inline int painted_row_offset(int y,int shift)
{
    static const uint8_t fractions[8]={0,4,2,6,1,5,3,7};
    int offset=(abs(shift)+fractions[y&7])/8;
    return shift<0 ? -offset : offset;
}

static void shift_painted_row(int x, int y, int width, int offset)
{
    const int feather=LV_MAX(12,abs(offset)+1);
    const uint16_t *row=bg+y*W;
    const uint16_t *base=row+x;
    uint16_t *out = frame + y * W + x;
    if (offset == 0) {
        memcpy(out,base,(size_t)width * sizeof(*out));
        return;
    }
    memcpy(out+feather,row+x+feather+offset,(size_t)(width-2*feather) * sizeof(*out));
    const unsigned fade_step=((32u<<8)+feather-1)/(unsigned)feather;
    for (int i=0;i<feather;++i) {
        unsigned alpha=(i*fade_step)>>8;
        int j = width-1-i;
        out[i] = blend(base[i],row[clamp(x+i+offset,0,W-1)],alpha);
        out[j] = blend(base[j],row[clamp(x+j+offset,0,W-1)],alpha);
    }
}

/* Interpolate all three channels together. The mask leaves room for the
 * fractional part of each channel before adding rounding and packing to RGB565. */
static inline uint16_t sample_plant_pixel(unsigned a,unsigned b,unsigned frac)
{
    const unsigned mask=0x07e0f81fu;
    a=(a|(a<<16))&mask;
    b=(b|(b<<16))&mask;
    unsigned color=((a*(32u-frac)+b*frac+0x02008010u)>>5)&mask;
    return (uint16_t)(color|(color>>16));
}

/* Cache the seven fractional views of each moving RGB565 span after tinting.
 * A full-pixel translation can still read the original background directly. */
static void rebuild_plant_samples(void)
{
    free(plant_cache);
    plant_cache=NULL;
    if(!painted_backdrop || scene_is_3d) return;

    size_t pixels_needed=0;
    for(unsigned i=0;i<PAINTED_PLANTS;++i) {
        const plant_bed_t *bed=&plant_beds[i];
        for(int r=0;r<bed->base-bed->tip;++r) {
            plant_row_t *plant=&plant_rows[i][r];
            int width=plant->end-plant->start+1;
            if(!plant->gain || width<=2*PLANT_FEATHER) continue;
            plant->cache_offset=pixels_needed;
            pixels_needed+=(size_t)width*(PLANT_FRAC-1);
        }
    }
    plant_cache=malloc(pixels_needed*sizeof(*plant_cache));
    if(!plant_cache) return;

    const bool mirrored=mirror_backdrop();
    for(unsigned i=0;i<PAINTED_PLANTS;++i) {
        const plant_bed_t *bed=&plant_beds[i];
        const int origin=mirrored ? W-1-bed->right : bed->left;
        for(int y=bed->tip;y<bed->base;++y) {
            const plant_row_t *plant=&plant_rows[i][y-bed->tip];
            int width=plant->end-plant->start+1;
            if(!plant->gain || width<=2*PLANT_FEATHER) continue;
            const uint16_t *src=bg+y*W+origin+plant->start;
            uint16_t *dst=plant_cache+plant->cache_offset;
            for(unsigned phase=1;phase<PLANT_FRAC;++phase,dst+=width) {
                for(int x=0;x<width-1;++x)
                    dst[x]=sample_plant_pixel(src[x],src[x+1],phase*4);
                dst[width-1]=src[width-1];
            }
        }
    }
}

static void warp_plant_row(int left,int y,int width,int shift,size_t cache_offset)
{
    const uint16_t *src=bg+y*W+left;
    uint16_t *dst=frame+y*W+left;
    if(!shift) {
        memcpy(dst,src,(size_t)width*sizeof(*dst));
        return;
    }
    const int whole=(shift+PLANT_SHIFT_BIAS)/PLANT_FRAC-PLANT_MAX_SHIFT;
    const unsigned phase=(unsigned)shift&(PLANT_FRAC-1);
    const uint16_t *cached=plant_cache ? plant_cache+cache_offset : NULL;
    if(!phase || cached) {
        const uint16_t *row=phase ? cached+(phase-1)*width : src;
        memcpy(dst+PLANT_FEATHER,row+PLANT_FEATHER+whole,
               (size_t)(width-2*PLANT_FEATHER)*sizeof(*dst));
    } else {
        const uint16_t *sample=src+PLANT_FEATHER+whole;
        for(int x=PLANT_FEATHER;x<width-PLANT_FEATHER;++x,++sample)
            dst[x]=sample_plant_pixel(sample[0],sample[1],phase*4);
    }
    dst[0]=src[0];
    dst[width-1]=src[width-1];
    for(int edge=1;edge<PLANT_FEATHER;++edge) {
        int fade=shift*edge/PLANT_FEATHER+PLANT_SHIFT_BIAS;
        int step=fade/PLANT_FRAC-PLANT_MAX_SHIFT;
        int x=edge+step;
        int rx=width-1-edge;
        unsigned part=(unsigned)fade&(PLANT_FRAC-1);
        if(!part || cached) {
            const uint16_t *row=part ? cached+(part-1)*width : src;
            dst[edge]=row[x];
            dst[rx]=row[rx+step];
        } else {
            dst[edge]=sample_plant_pixel(src[x],src[x+1],part*4);
            dst[rx]=sample_plant_pixel(src[rx+step],src[rx+step+1],part*4);
        }
    }
}

static void draw_plant_beds(void)
{
    const unsigned flow=clock_ms/19u;
    const bool same=plant_flow_prev==flow;
    plant_flow_prev=flow;
    const bool mirrored=mirror_backdrop();
    for(unsigned i=0;i<PAINTED_PLANTS;++i) {
        const plant_bed_t *bed=&plant_beds[i];
        const int origin=mirrored ? W-1-bed->right : bed->left;
        const unsigned phase=flow-bed->lag;
        const int first=same ? LV_MAX(bed->tip,rest_y0) : bed->tip;
        const int end=same ? LV_MIN(bed->base,rest_y1+1) : bed->base;
        for(int y=first;y<end;++y) {
            const int r=y-bed->tip;
            const plant_row_t *plant=&plant_rows[i][r];
            const int width=plant->end-plant->start+1;
            if(!plant->gain || width<=2*PLANT_FEATHER) continue;
            const int left=origin+plant->start;
            const int right=origin+plant->end;
            int shift=plant_shift[i][r];
            if(!same) {
                /* Smooth displacement along the whole leaf, with a smaller
                 * returning current and a delay that increases toward the tip. */
                int drift=wave(phase-plant->lag);
                int return_flow=wave(2*phase-plant->lag+31);
                shift=(drift*3+return_flow)*plant->gain/1024;
                if(mirrored) shift=-shift;
            }
            const bool restored=rest_x0[y]<=right && rest_x1[y]>=left;
            if((!restored || !shift) && plant_shift[i][r]==shift) continue;
            warp_plant_row(left,y,width,shift,plant->cache_offset);
            plant_shift[i][r]=(int8_t)shift;
            mark_flush((rect_t){left,y,right,y});
        }
    }
}

/* The green channel is packed above red and blue so the three products
 * share one multiply without carry between channels. */
static inline uint16_t blend_ray(unsigned background,unsigned tint_weighted,unsigned alpha)
{
    const unsigned mask=0x07e0f81fu;
    unsigned packed=(background|(background<<16))&mask;
    packed=((packed*(32u-alpha)+tint_weighted)>>5)&mask;
    return (uint16_t)(packed|(packed>>16));
}

static const uint16_t ray_inv_sq[48] = {
        0, 65535, 16384, 7282, 4096, 2621, 1820, 1337,
        1024, 809, 655, 542, 455, 388, 334, 291,
        256, 227, 202, 182, 164, 149, 135, 124,
        114, 105, 97, 90, 84, 78, 73, 68,
        64, 60, 57, 54, 51, 48, 45, 43,
        41, 39, 37, 35, 34, 32, 31, 30,
};

static size_t ray_profile_offset(int half_width,int strength)
{
    return (size_t)(half_width*(half_width+1)/2)*RAY_LEVELS+strength*(half_width+1);
}

static void build_ray_profile(uint8_t *profile,int half_width,int strength)
{
    const unsigned scale=(unsigned)strength*ray_inv_sq[half_width];
    for(int x=0;x<=half_width;++x)
        profile[x]=(uint8_t)(((unsigned)(x*x)*scale)>>16);
}

static void prepare_light_buffers(void)
{
    const size_t needed = scene_is_3d ? (histories[1].data ? 2u : 1u)*SCENE_UNDO_PIXELS : RAY_UNDO_PIXELS;
    if (!ray_undo || ray_undo_capacity != needed) {
        free(ray_undo);
        ray_undo = malloc(needed * sizeof(*ray_undo));
        ray_undo_capacity = ray_undo ? needed : 0;
    }
    if(ray_profile) return;
    ray_profile=malloc(RAY_PROFILE_BYTES);
    if(!ray_profile) return;
    for(int hw=1;hw<=RAY_MAX_HW;++hw)
        for(int level=0;level<RAY_LEVELS;++level)
            build_ray_profile(ray_profile+ray_profile_offset(hw,level),hw,level);
}

/* The waterline and the shafts sample the same moving wave. */
static int tide(unsigned phase)
{
    return (3*wave(phase)+wave(2u*phase+37u))/4;
}

static int refracted_angle(const tyndall_ray_t *ray,unsigned flow)
{
    return tide(flow-ray->phase)*ray->angle_sway/224;
}

static uint32_t scene_ray_tint24(unsigned th)
{
    if (th == AQUARIUM_THEME_DAY) return 0xfdf8ccu;
    if (th == AQUARIUM_THEME_SUNSET) return 0xffc090u;
    return 0x9ce0fau;
}

static uint32_t scene_ray_scale(unsigned th)
{
    return th == AQUARIUM_THEME_DAY ? 256u : (th == AQUARIUM_THEME_SUNSET ? 220u : 136u);
}

static uint16_t scene_caustic_tint(unsigned th)
{
    return rgb(palettes[th].light);
}

/* Composite Layer 2 foreground occluders cleanly over ONLY boundary ray spans (skip pure open-water rows!). */
static void composite_scene_fg_rays(void)
{
    if (!scene_is_3d || !scene_fg_rle || scene_fg_rle_bytes < H * 4u) return;
    const uint8_t *offs = scene_fg_rle;
    const uint8_t *stream = scene_fg_rle + H * 4u;
    const uint32_t slen = scene_fg_rle_bytes - H * 4u;
    const bool mirrored = mirror_backdrop();
    for (int dy = 0; dy < RAY_ROWS; ++dy) {
        int16_t sx0[PAINTED_RAYS], sx1[PAINTED_RAYS];
        int n = 0;
        for (unsigned r = 0; r < PAINTED_RAYS; ++r) {
            if ((int)history->ray_tail[r] <= dy) continue;
            int16_t a = history->ray_x0[r][dy], b = history->ray_x1[r][dy];
            if (a > b) continue;
            int k = n++;
            while (k > 0 && sx0[k - 1] > a) {
                sx0[k] = sx0[k - 1];
                sx1[k] = sx1[k - 1];
                --k;
            }
            sx0[k] = a;
            sx1[k] = b;
        }
        if (n == 0) continue;
        int m = 0;
        for (int i = 0; i < n; ++i) {
            if (m > 0 && sx0[i] <= sx1[m - 1] + 1) {
                if (sx1[i] > sx1[m - 1]) sx1[m - 1] = sx1[i];
            } else {
                sx0[m] = sx0[i];
                sx1[m] = sx1[i];
                ++m;
            }
        }
        const int y = RAY_TOP + dy;
        bool touches_l2_edge = false;
        const uint8_t *l2_row = scene_l2_solid + (y >> 3) * OCC_W;
        for (int k = 0; k < m && !touches_l2_edge; ++k) {
            int bx0 = mirrored ? (W - 1 - sx1[k]) : sx0[k];
            int bx1 = mirrored ? (W - 1 - sx0[k]) : sx1[k];
            int c0 = bx0 >> 3, c1 = bx1 >> 3;
            for (int c = c0; c <= c1; ++c) {
                if (l2_row[c] == 1u) { touches_l2_edge = true; break; }
            }
        }
        if (!touches_l2_edge) continue;
        uint32_t off = rd_u32le(offs + (unsigned)y * 4u);
        if (off == 0xFFFFFFFFu || off >= slen) continue;
        const uint8_t *p = stream + off;
        const uint8_t *end = stream + slen;
        uint16_t *dst = frame + y * W;
        const uint16_t *src = bg + y * W;
        while (p < end) {
            uint8_t cmd = *p++;
            if (cmd == 0) break;
            if (p + 4 > end) break;
            int sx = (int)rd_u16le(p);
            int ln = (int)rd_u16le(p + 2);
            p += 4;
            if (ln <= 0 || sx < 0 || sx + ln > W) break;
            if (cmd == 1) {
                int dx0 = mirrored ? (W - (sx + ln)) : sx;
                int dx1 = dx0 + ln - 1;
                for (int k = 0; k < m; ++k) {
                    if (dx1 < sx0[k]) break;
                    if (dx0 > sx1[k]) continue;
                    int cx0 = LV_MAX(dx0, sx0[k]), cx1 = LV_MIN(dx1, sx1[k]);
                    memcpy(dst + cx0, src + cx0, (size_t)(cx1 - cx0 + 1) * sizeof(*dst));
                }
            } else if (cmd == 2) {
                if (p + ln > end) break;
                int dx0 = mirrored ? (W - (sx + ln)) : sx;
                int dx1 = dx0 + ln - 1;
                for (int k = 0; k < m; ++k) {
                    if (dx1 < sx0[k]) break;
                    if (dx0 > sx1[k]) continue;
                    int cx0 = LV_MAX(dx0, sx0[k]), cx1 = LV_MIN(dx1, sx1[k]);
                    for (int x = cx0; x <= cx1; ++x) {
                        int idx_a = mirrored ? (ln - 1 - (x - dx0)) : (x - dx0);
                        unsigned a = p[idx_a];
                        if (a >= 32u) dst[x] = src[x];
                        else if (a > 0u) dst[x] = blend(dst[x], src[x], a);
                    }
                }
                p += ln;
            } else if (cmd == 3) {
            } else if (cmd == 4) {
                if (p + ln > end) break;
                p += ln;
            } else break;
        }
    }
}

typedef struct {
    unsigned flow;
    uint16_t tail[2][PAINTED_RAYS];
} ray_rows_t;

static void raster_ray_rows(void *job,int lane,int stride)
{
    ray_rows_t *rows=job;
    unsigned flow=rows->flow;
    /* Effective bell fraction (out of 256) where quadratic falloff yields a4 >= 1. */
    static const uint8_t keep256[32] = {
        0, 88, 104, 122, 140, 152, 162, 170,
        176, 182, 186, 190, 194, 197, 200, 203,
        205, 208, 210, 212, 214, 216, 217, 219,
        220, 222, 223, 224, 225, 226, 227, 228,
    };
    const uint32_t theme_scale = scene_ray_scale(theme);
    const bool mirrored = mirror_backdrop();

    for (unsigned i = 0; i < PAINTED_RAYS; ++i) {
        const tyndall_ray_t *r = &rays[i];
#ifdef CONFIG_AQUARIUM
        /* On 3D aquascapes, render the 3 broad principal shafts spanning left-center/center/right-center
         * (x≈240..1040) so hardware stays locked at 30 FPS while foreground edges stay uncluttered. */
        if (scene_is_3d && (r->filament || i == 0u || i == 6u)) continue;
#endif
        const uint16_t tint = rgb(scene_ray_tint24(theme));
        const unsigned packed_tint=(tint|((unsigned)tint<<16))&0x07e0f81fu;
        unsigned tint_weighted[15];
        for (unsigned a=0; a<=14u; ++a)
            tint_weighted[a]=packed_tint*a;
        const int refraction=tide(flow-r->phase);
        const int env=r->filament ? clamp(50+refraction,0,225) :
                                     clamp(145+refraction/2,26,256);
        const int drift_x=-tide(flow+12u)*6/256+refraction*3/256;
        const int angle=refracted_angle(r,flow);
        if(!lane) {
            const unsigned sand_flow=flow-13u;
            const int sand_drift=-tide(sand_flow+12u)*6/256+tide(sand_flow-r->phase)*3/256;
            ray_foot_shift[i]=(int8_t)(sand_drift+refracted_angle(r,sand_flow)*(H-RAY_TOP)/256);
            ray_foot_light[i]=(int8_t)(tide(sand_flow-r->phase)/96);
        }
        if(env<10) continue;
        const int slope=r->slope256+angle;
        const int core_shift=tide(flow-r->phase+41u);
        const unsigned shimmer_phase=flow*2u+r->phase;
        const int total_h = r->y_end - RAY_TOP;
        const int fade_span = r->y_end - (RAY_TOP + 26);
        const uint32_t inv_fade2 = (1u << 23) / (uint32_t)(fade_span * fade_span);
        const int hw_step256 = ((r->hw_bot - r->hw_top) << 8) / total_h;
        const uint32_t base_g = (((uint32_t)env * theme_scale) >> 8) * (uint32_t)r->peak_q;

        for (int y = RAY_TOP; y < r->y_end; ++y) {
            const int dy = y - RAY_TOP;
            uint32_t v_gain;
            if (dy < 26) {
                v_gain = (uint32_t)(dy * 10);
            } else {
                uint32_t rem = (uint32_t)(r->y_end - y);
                v_gain = (rem * (rem + (uint32_t)fade_span) * inv_fade2) >> 16;
            }
            const uint32_t shimmer = (uint32_t)(228 + wave(shimmer_phase - (unsigned)dy * 2u) * 28 / 256);
            const int peak_a4 = (int)((((base_g * v_gain) >> 16) * shimmer) >> 8);
            if (peak_a4 < 2) {
                if (dy >= 26) break;
                continue;
            }

            /* Keep the moving surface and its LIFO undo log on the UI
             * core. Both lanes evaluate the same fade cutoff above. */
            if(stride==2 && (y<SCENE_WATER_ROWS ? 0 : (y&1))!=lane) continue;
            const int hw = r->hw_top + ((hw_step256 * dy) >> 8);
            const int core_hw = LV_MAX(4, hw >> 1);
            int cx = r->top_x + drift_x + ((dy * slope) >> 8);
            int core_x = cx + ((core_shift * hw) >> 10);
            if (mirrored) {
                cx = W - 1 - cx;
                core_x = W - 1 - core_x;
            }

            const int cone_q=LV_MIN((peak_a4*168)>>8,RAY_LEVELS-1);
            const int core_q=LV_MIN((peak_a4*116)>>8,RAY_LEVELS-1);
            const int draw_cone=(hw*keep256[cone_q])>>8;
            const int draw_core=(core_hw*keep256[core_q])>>8;
            int lo = cx - draw_cone;
            int hi = cx + draw_cone;
            if (draw_core > 0) {
                lo = LV_MIN(lo, core_x - draw_core);
                hi = LV_MAX(hi, core_x + draw_core);
            }
            int x0 = clamp(lo, 0, W - 1);
            int x1 = clamp(hi, 0, W - 1);
            const uint8_t *l2_row = scene_l2_solid + (y >> 3) * OCC_W;
            if (scene_is_3d) {
                if (!mirrored) {
                    while (x0 <= x1 && l2_row[x0 >> 3] == 2u) x0 = (x0 | 7) + 1;
                    while (x1 >= x0 && l2_row[x1 >> 3] == 2u) x1 = (x1 & ~7) - 1;
                } else {
                    while (x0 <= x1 && l2_row[(W - 1 - x0) >> 3] == 2u) x0 = (x0 | 7) + 1;
                    while (x1 >= x0 && l2_row[(W - 1 - x1) >> 3] == 2u) x1 = (x1 & ~7) - 1;
                }
            }
            if (x0 > x1) continue;

            history->ray_x0[i][dy]=(int16_t)x0;
            history->ray_x1[i][dy]=(int16_t)x1;
            rows->tail[lane][i]=(uint16_t)(dy+1);
            mark_flush((rect_t){x0,y,x1,y});
            uint16_t *dst=frame+y*W;
            if(ray_undo && (!scene_is_3d || y < SCENE_WATER_ROWS)) {
                const size_t width=(size_t)(x1-x0+1);
                memcpy(ray_undo+(history==histories ? 0 : SCENE_UNDO_PIXELS)+history->ray_undo_used,dst+x0,width*sizeof(*ray_undo));
                history->ray_undo_used+=width;
            }

            uint8_t cone_row[RAY_MAX_HW+1], core_row[RAY_MAX_HW+1];
            const uint8_t *cone=cone_row, *core=core_row;
            if(ray_profile) {
                cone=ray_profile+ray_profile_offset(hw,cone_q);
                core=ray_profile+ray_profile_offset(core_hw,core_q);
            } else {
                build_ray_profile(cone_row,hw,cone_q);
                build_ray_profile(core_row,core_hw,core_q);
            }
            const unsigned row_d=(y&1) ? 3u : 0u;
            for(int x=x0;x<=x1;x+=2) {
                if (scene_is_3d) {
                    int bx = mirrored ? (W - 1 - x) : x;
                    if (l2_row[bx >> 3] == 2u) {
                        x = (x | 7) - 1;
                        continue;
                    }
                }
                const int a4=cone[LV_MAX(0,hw-abs(x-cx))]+core[LV_MAX(0,core_hw-abs(x-core_x))];
                if (!a4) continue;
                unsigned d0 = ((unsigned)(x & 1) << 1) ^ row_d;
                unsigned a0 = (unsigned)(a4 + (int)d0) >> 2;
                if (a0) {
                    a0=LV_MIN(a0,14u);
                    dst[x]=blend_ray(dst[x],tint_weighted[a0],a0);
                }
                if (x + 1 <= x1) {
                    unsigned a1 = (unsigned)(a4 + (int)(d0 ^ 2u)) >> 2;
                    if (a1) {
                        a1=LV_MIN(a1,14u);
                        dst[x+1]=blend_ray(dst[x+1],tint_weighted[a1],a1);
                    }
                }
            }
        }
    }
}

static void draw_tyndall_rays(unsigned flow)
{
    ray_rows_t rows={.flow=flow};
    if(scene_is_3d) aquarium_3d_run_rows(raster_ray_rows,&rows);
    else raster_ray_rows(&rows,0,1);
    for(int i=0;i<PAINTED_RAYS;++i)
        history->ray_tail[i]=LV_MAX(rows.tail[0][i],rows.tail[1][i]);
    if (scene_is_3d) composite_scene_fg_rays();
}

static void draw_painted_motion(void)
{
    static const lv_point_t glints[PAINTED_GLINTS] = {
        {168,426}, {323,361}, {440,411}, {628,436},
        {790,387}, {876,347}, {966,421}, {1176,433},
    };
    /* Pair sand caustics with the principal light shaft over each patch. */
    static const uint8_t glint_ray[PAINTED_GLINTS]={0,0,1,3,3,5,5,6};
    const unsigned water_phase = scene_is_3d ? (clock_ms / 64u) : (clock_ms / 24u);
    bool water_same = water_phase == history->water_phase_prev;
    history->water_phase_prev = water_phase;
    const int water_rows = scene_is_3d ? SCENE_WATER_ROWS : PAINTED_WATER_ROWS;
    const bool mirrored = mirror_backdrop();
    int water_first = water_same ? rest_y0 : 0;
    int water_end = water_same ? LV_MIN(rest_y1 + 1, water_rows) : water_rows;
    for (int y = water_first; y < water_end; ++y) {
        int sx0 = 5, sx1 = W - 6;
        if (scene_is_3d) {
            sx0 = mirrored ? (W - 1 - scene_water_x1[y]) : scene_water_x0[y];
            sx1 = mirrored ? (W - 1 - scene_water_x0[y]) : scene_water_x1[y];
            if (sx0 > sx1) continue;
        }
        bool restored = rest_x0[y] <= sx1 && rest_x1[y] >= sx0;
        int off = history->water_off[y];
        if (!water_same) {
            int n = tide(water_phase + y * 3u) * (water_rows - y);
            int sway = (abs(n) * (scene_is_3d ? 136 : 172) + 567) >> 16;
            off = painted_row_offset(y, n < 0 ? -sway : sway);
            if (mirrored) off = -off;
        }
        if (restored || history->water_off[y] != off) {
            shift_painted_row(sx0, y, sx1 - sx0 + 1, off);
            if (scene_is_3d) composite_scene_fg((rect_t){sx0, y, sx1, y}, 1u);
            history->water_off[y] = (int8_t)off;
            mark_flush((rect_t){sx0, y, sx1, y});
        }
    }
    if (!scene_is_3d) draw_plant_beds();
    draw_tyndall_rays(clock_ms / 24u);
    uint16_t tint = scene_caustic_tint(theme);
    for (unsigned i = 0; i < PAINTED_GLINTS; ++i) {
        int drift=ray_foot_shift[glint_ray[i]]/2;
        int ripple=tide(clock_ms/24u-13u+i*19u)*10/256;
        int x=glints[i].x+drift+ripple;
        if(mirrored) x=W-1-x;
        int y = glints[i].y;
        if (scene_is_3d &&
            scene_l2_tile_at(clamp(x, 0, W - 1), y, mirrored) == 2u &&
            scene_l2_tile_at(clamp(x - 24, 0, W - 1), y, mirrored) == 2u &&
            scene_l2_tile_at(clamp(x + 24, 0, W - 1), y, mirrored) == 2u) {
            continue;
        }
        int pulse = (scene_is_3d ? 5 : 4) + ray_foot_light[glint_ray[i]];
        if (pulse < 2) pulse = 2;
        mark(x-34,y-9,x+34,y+9);
        for (int dy = -8; dy <= 8; ++dy) {
            int radius = 34-dy*dy/3;
            int gradient = pulse*(9-abs(dy))*256/radius;
            int cx=x+dy/2;
            uint16_t *dst=frame+(y+dy)*W+cx;
            int first=LV_MAX(-radius,-cx), last=LV_MIN(radius,W-1-cx);
            for (int dx=first;dx<=last;++dx) {
                unsigned alpha=(unsigned)(gradient*(radius-abs(dx))/(9*256));
                if(alpha) dst[dx]=blend(dst[dx],tint,alpha);
            }
        }
        if (scene_is_3d) composite_scene_fg((rect_t){x-34, y-9, x+34, y+9}, 2u);
    }
}

static void water(void)
{
    uint16_t light = rgb(palettes[theme].light);
    mark(0,0,W-1,49);
    for (int x = 0; x < W; ++x) {
        int y = 31 + wave(x/4+clock_ms/22)*7/256 + wave(x/9-clock_ms/36)*5/256;
        for (int j = 0; j <= y; ++j) dot(x,j,light,(unsigned)(y-j)/4+2);
        dot(x,y,light,23);
        dot(x,y+1,light,10);
        if ((x+clock_ms/45)%107 < 50) dot(x,y-9,light,10);
    }
}

static void plants(void)
{
    static const int anchors[] = {64,152,248,560,1088,1192};
    static const int heights[] = {153,117,96,115,137,185};
    for (unsigned k = 0; k < sizeof(anchors)/sizeof(*anchors); ++k) {
        int x = anchors[k], y = seabed(x)+13, h = heights[k];
        mark(x-62,y-h-10,x+62,y+7);
        for (int b = -2; b <= 2; ++b) {
            int height = h-abs(b)*17;
            int tip = b*15+wave(clock_ms/29+k*23+b*11)*17/256;
            uint16_t dark = rgb(theme == AQUARIUM_THEME_NIGHT ? 0x143d43 : 0x155945);
            uint16_t light = rgb(palettes[theme].plant);
            for (int j = 0; j < height; ++j) {
                int dx = b*4+(tip-b*4)*j*j/(height*height);
                int w = 1 + (height-j)*(5+(b&1))/height;
                for (int v = -w; v <= w; ++v) {
                    unsigned a = (v == -w || v == w) ? 16 : 29;
                    uint16_t c = blend(dark,light,(unsigned)(w+v)*28/(2*w));
                    dot(x+dx+v,y-j,c,a);
                }
            }
        }
    }
}

static int puffer_swell(const fish_t *f)
{
    return clamp(LV_MIN((PUFF_MS-f->reaction)*2,f->reaction),0,420);
}

static int puffer_size(const fish_t *f)
{
    return f->size+growth()-1+19*puffer_swell(f)/420;
}

static void draw_sprite(const sprite_art_t *art, int cx, int cy, int dir,
                        int w,int h,int wag,int pitch,int wave_mode,unsigned phase)
{
    if(w<=0 || h<=0) return;
    w=LV_MIN(w,SPRITE_MAX_WIDTH);
    int ax=art->anchor_x*w/art->width, ay=art->anchor_y*h/art->height;
    int x=cx-(dir>0 ? ax : w-1-ax), y=cy-ay, swing=LV_MIN(22,abs(wag)+(abs(pitch)+1)/2+1);
    int first=LV_MAX(0,-x), last=LV_MIN(w,W-x);
    if(first>=last) return;
    mark(x,y-swing,x+w-1,y+h-1+swing);
    if(!wag && !pitch && w==art->width && h==art->height) {
        int start=dir>0 ? first : w-1-first, inc=dir>0 ? 3 : -3;
        for(int v=LV_MAX(0,-y);v<LV_MIN(h,H-y);++v) {
            const uint8_t *row=art->pixels+v*w*3;
            uint16_t *dst=frame+(y+v)*W+x+first;
            for(int u=first,j=start*3;u<last;++u,j+=inc,++dst) {
                const uint8_t *p=row+j;
                unsigned a=p[2];
                if(a) { uint16_t c=(uint16_t)(p[0]|(p[1]<<8)); *dst=a>=32 ? c : blend(*dst,c,a); }
            }
        }
        return;
    }
    uint16_t columns[SPRITE_MAX_WIDTH];
    int16_t offsets[SPRITE_MAX_WIDTH];
    int tail_square=LV_MAX(1,art->tail_end*art->tail_end);
    for(int u=first;u<last;++u) {
        int sx=(dir>0 ? u : w-1-u)*art->width/w;
        int bend=0;
        if(wave_mode==WAVE_TAIL) {
            int taper=LV_MAX(0,art->tail_end-sx);
            bend=wag*taper*taper/tail_square;
        } else if(wave_mode==WAVE_SERPENTINE) {
            int span=LV_MAX(1,art->width*7/10),rear=LV_MAX(0,span-sx);
            bend=wave(phase-(unsigned)sx*4u)*wag*rear/(256*span);
        } else if(wave_mode==WAVE_WING) {
            int edge=abs(sx-art->anchor_x),span=LV_MAX(1,art->width/2);
            bend=wave(phase+(unsigned)edge*3u)*wag*edge/(256*span);
        }
        columns[u]=(uint16_t)(3*sx);
        int tilt=pitch*(sx-art->anchor_x)/art->width;
        offsets[u]=(int16_t)(W*clamp(bend+tilt,-swing,swing));
    }
    /* 16.16 stepping, rounded upward to preserve floor(v * src_h / h). */
    unsigned step=(((unsigned)art->height<<16)+(unsigned)h-1)/(unsigned)h;
    unsigned fy=0;
    for(int v=0;v<h;++v,fy+=step) {
        int dy=y+v;
        if(dy < -swing || dy>=H+swing) continue;
        const uint8_t *row=art->pixels+(fy>>16)*art->width*3;
        int base=dy*W+x;
        if (dy>=swing && dy<H-swing) {
            for(int u=first;u<last;++u) {
                const uint8_t *p=row+columns[u];
                unsigned a=p[2];
                if (!a) continue;
                uint16_t *dst=frame+(base+u+offsets[u]), c=(uint16_t)(p[0]|(p[1]<<8));
                *dst=a>=32 ? c : blend(*dst,c,a);
            }
            continue;
        }
        for(int u=first;u<last;++u) {
            const uint8_t *p=row+columns[u];
            unsigned a=p[2];
            if(!a) continue;
            int index=base+u+offsets[u];
            if((unsigned)index>=W*H) continue;
            uint16_t *dst=frame+index, c=(uint16_t)(p[0]|(p[1]<<8));
            *dst=a>=32 ? c : blend(*dst,c,a);
        }
    }
}
typedef struct {
    const sprite_art_t *art;
    int x, y, w, h, wag, energy, pitch, wave_mode, draw_dir;
} fish_pose_t;

static fish_pose_t fish_pose(const fish_t *f)
{
    const species_t *reaction=&species[f->kind];
    const bool puffer=f->kind==PUFFER_ART;
    const int fade=puffer ? puffer_swell(f) : clamp(LV_MIN((REACTION_MS-f->reaction)*2,f->reaction),0,300);
    const int energy=puffer ? 0 : fade;
    const sprite_art_t *art=NULL;
    if(f->kind>=FIRST_NEW_SPECIES && species_art_data) {
        int pair=f->kind-FIRST_NEW_SPECIES-(f->kind>AQUARIUM_RETIRED_EEL_ID);
        art=&species_art[pair*2+(fade>=120)];
    }
    else if(fish_art_data)
        art=&fish_art[puffer && fade>=180 ? INFLATED_ART : f->kind%FIRST_NEW_SPECIES];
    int w=art ? art->width : f->size*3, h=art ? art->height : f->size*2;
    if(puffer && fish_art_data) {
        const sprite_art_t *normal=&fish_art[PUFFER_ART], *full=&fish_art[INFLATED_ART];
        w=normal->width+(full->width-normal->width)*fade/420;
        h=normal->height+(full->height-normal->height)*fade/420;
    }
    int delta=2*(growth()-1+(f->kind==2 ? 5 : 0));
    int bob=energy*(330+wave(f->phase))/600;
    int mode=species_wave_mode(f->kind),style=swim_profiles[f->kind].style;
    int dir=f->draw_dir ? f->draw_dir : f->dir;
    int amplitude=(mode==WAVE_SERPENTINE ? 6 : mode==WAVE_WING ? 9 : f->kind==2 ? 3 : 5)+reaction->wag*energy/300;
    if(style==SWIM_BURST_GLIDE || style==SWIM_BRAKE_PATROL)
        amplitude=abs(f->vx)<swim_profiles[f->kind].speed*3/4 ? amplitude/2 : amplitude+2;
    if(mode==WAVE_RIGID || (art && !art->tail_end && mode==WAVE_TAIL) ||
       ((f->kind==16 || f->kind==21) && abs(f->vx)<4)) amplitude=0;
    int pitch=0;
    if(!f->turn_ms && species_allows_pitch(f->kind)) {
        int limit=f->kind==22 || f->kind==28 ? 14 : 10;
        pitch=clamp(f->vy*limit/LV_MAX(22,abs(f->vx)),-limit,limit);
    }
    w+=delta+reaction->width*energy/300;
    if(!aquarium_3d_ready() && f->turn_ms)
        w=LV_MAX(10,w*(28+72*abs((int)f->turn_ms-TURN_MS/2)/(TURN_MS/2))/100);
    return (fish_pose_t){
        art,f->x/16+dir*reaction->drift*energy/300, f->y/16-reaction->lift*bob/300,
        w,h+delta+reaction->height*energy/300,
        mode==WAVE_TAIL ? wave((unsigned)f->phase)*amplitude/256 : amplitude,energy,pitch,mode,dir
    };
}

static void draw_painted_fish(const fish_t *f,const fish_pose_t *pose)
{
    draw_sprite(pose->art,pose->x,pose->y,pose->draw_dir,pose->w,pose->h,pose->wag,
                pose->pitch,pose->wave_mode,(unsigned)f->phase);
    const uint32_t color=species[f->kind].highlight;
    if(!pose->energy || !color) return;
    int x=pose->x+f->dir*pose->w/6, y=pose->y-pose->h/5;
    mark(x-20,y-12,x+20,y+12);
    for(int i=-1;i<=1;++i) {
        int radius=1+(pose->energy/100);
        int sx=x+i*10, sy=y+i*i*6;
        line(sx-radius,sy,sx+radius,sy,1,color,20);
        line(sx,sy-radius,sx,sy+radius,1,color,24);
    }
}

static void draw_puffer(const fish_t *f)
{
    int x=f->x/16,y=f->y/16,s=puffer_size(f),d=f->dir;
    int h=f->reaction ? s : s*3/4;
    mark(x-2*s-8,y-s-12,x+s+12,y+s+12);
    triangle(x-d*s/2,y,x-d*(s+13),y-9,x-d*(s+10),y+9,0xc78b44,30);
    if(f->reaction && s>f->size+7) for(int i=0;i<12;++i) {
        unsigned p=(unsigned)i*256/12;
        triangle(x+wave(p+56)*s/256,y+wave(p-8)*h/256,
                 x+wave(p+72)*s/256,y+wave(p+8)*h/256,
                 x+wave(p+64)*(s+8)/256,y+wave(p)*(h+8)/256,0xffd476,32);
    }
    ellipse(x,y,s,h,rgb(0xffedb2),rgb(0xd29a3d),32);
    for(int i=-2;i<=2;++i) solid(x+i*s/4,y-h/2+abs(i)*2,2,2,0x986530,21);
    solid(x+d*s/2,y-h/5,5,5,0xfffdf0,32);
    solid(x+d*(s/2+1),y-h/5,3,3,0x21262f,32);
    dot(x+d*s/2,y-h/5-1,rgb(0xffffff),32);
    solid(x+d*s/3,y+h/4,s/5,4,0xf78a87,27);
    solid(x+d*(s-3),y+2,2,2,0x885b40,27);
}
static int fish_cave_shade(const fish_t *f,int sx,int sy)
{
    if(!scene_is_3d || !scene_portal_count) return 0;
    int z=f->z16/16;
    if(z<=scene_portals[0].z_front) return 0;
    int best=0;
    for(unsigned i=0;i<scene_portal_count;++i) {
        const cave_portal_t *p=&scene_portals[i];
        if(p->flags&4u) continue; /* Sunlit open archway (e.g. driftwood arch) uses depth fog, not dark cave shadow */
        int z_start=(scene_has_mid && (p->flags&1u)) ? (int)scene_z_mid-14 : (int)p->z_front;
        if(z<=z_start) continue;
        int dx=abs(sx-p->cx), dy=abs(sy-p->cy);
        int rx=LV_MAX(36,(int)p->rx+52), ry=LV_MAX(36,(int)p->ry+42);
        if(dx>=rx || dy>=ry) continue;
        int prox=LV_MIN((rx-dx)*256/rx,(ry-dy)*256/ry);
        /* Gentle plateau inside the cave opening so deep fish look genuinely inside shadow */
        prox=clamp((prox*340)/256,0,256);
        int depth=clamp((z-z_start)*256/LV_MAX(14,(int)p->z_deep-z_start),0,256);
        int shade=(prox*depth*214)/65536;
        if(shade>best) best=shade;
    }
    return best;
}

static void ring(int x,int y,int r,uint32_t color,unsigned a);

static void draw_reaction_vfx(const fish_t *f,const fish_pose_t *pose,int cx,int cy,int el,int dur,int env)
{
    if (!f->reaction || env<=0) return;
    const int d=f->draw_dir ? f->draw_dir : f->dir;
    const int hw=LV_MAX(14,pose->w/2), hh=LV_MAX(10,pose->h/2);
    const int p=(el*256)/LV_MAX(1,dur); /* 0..256 normalized progress */
    const unsigned alpha=(unsigned)clamp((env*26)/300,4,26);
    switch (f->kind) {
    case 6: { /* Pufferfish: radial spike-pulse halo during inflation */
        int r0=hw+3+(p*12)/256;
        mark(cx-r0-8,cy-r0-8,cx+r0+8,cy+r0+8);
        if (el>160 && el<2600) {
            ring(cx,cy,r0,0xffe08a,(unsigned)clamp(alpha*2/3,3,18));
            for (int i=0;i<8;++i) {
                unsigned a=(unsigned)(i*32+(el/28))&255u;
                int x0=cx+(wave(a+64)*(r0-2))/256, y0=cy+(wave(a)*(r0-2))/256;
                int x1=cx+(wave(a+64)*(r0+5))/256, y1=cy+(wave(a)*(r0+5))/256;
                line(x0,y0,x1,y1,1,0xfff2b0,alpha);
            }
        }
        break;
    }
    case 2:   /* Neon Tetra: electric cyan zigzag bolts */
    case 15: { /* Zebra Danio: silver-blue lightning streak */
        uint32_t col=(f->kind==2) ? 0x7df9ff : 0xd6ecff;
        int tx=cx-d*hw, ty=cy;
        mark(cx-hw-36,cy-hh-24,cx+hw+36,cy+hh+24);
        int z1=(wave((unsigned)el*3u)*10)/256;
        int z2=(wave((unsigned)el*3u+96u)*12)/256;
        line(tx,ty,tx-d*12,ty+z1,1,col,alpha);
        line(tx-d*12,ty+z1,tx-d*22,ty-z2,1,0xffffff,alpha);
        line(tx-d*22,ty-z2,tx-d*32,ty+z1/2,1,col,(unsigned)(alpha*2/3));
        if (f->kind==2) ring(cx+d*hw/4,cy,6+(p*14)/256,col,(unsigned)(alpha/2));
        break;
    }
    case 16:  /* Mudskipper: seabed launch sand puffs */
    case 21:  /* Sole: camouflage sand dust cloud */
    case 22:  /* Blue-spotted Stingray: dual wingtip sand vortices */
    case 23: { /* Parrotfish: sand-pecking crumbs beneath mouth */
        int ox=(f->kind==23) ? cx+d*(hw/2+4) : cx-d*(hw/4);
        int oy=(f->kind==23) ? cy+hh/2+4 : cy+hh/2;
        mark(ox-46,oy-26,ox+46,oy+26);
        int spread=4+(p*24)/256;
        unsigned da=(unsigned)clamp(alpha*3/4,3,18);
        for (int i=-2;i<=2;++i) {
            int px=ox+i*(spread/2+3)+(wave((unsigned)(el/16+i*41))*4)/256;
            int py=oy-(p*14)/256+abs(i)*3;
            int r=2+(i==0)+(p<128 ? 1 : 0);
            solid(px,py,r+1,r, (i&1) ? 0xe7c894 : 0xc9a26d, da);
        }
        break;
    }
    case 11: { /* Lionfish: dramatic dual warning aura rings */
        int r1=hw+2+(p*22)/256;
        int r2=LV_MAX(6,r1-10);
        mark(cx-r1-4,cy-r1-4,cx+r1+4,cy+r1+4);
        ring(cx,cy,r1,0xffc978,(unsigned)(alpha*2/3));
        if (p>30) ring(cx,cy,r2,0xff8c5a,(unsigned)(alpha/2));
        break;
    }
    case 14: { /* Butterflyfish: bright golden false eye-spot flash at tail */
        int ex=cx-d*(hw*3/4), ey=cy-hh/5;
        int r=3+(env*11)/300;
        mark(ex-18,ey-18,ex+18,ey+18);
        ring(ex,ey,r,0xffe885,alpha);
        line(ex-r-3,ey,ex+r+3,ey,1,0xfff8cc,alpha);
        line(ex,ey-r-3,ex,ey+r+3,1,0xfff8cc,alpha);
        break;
    }
    case 25: { /* Flame Angelfish: rising orange-red flame embers */
        mark(cx-hw-12,cy-hh-28,cx+hw+12,cy+hh+8);
        for (int i=0;i<5;++i) {
            int ex=cx+(i-2)*11+(wave((unsigned)(el/12+i*53))*4)/256;
            int ey=cy-hh/3-((el/18+i*7)%24);
            solid(ex,ey,2,2,(i&1) ? 0xff7043 : 0xffd166,alpha);
        }
        break;
    }
    case 9: { /* Betta: sweeping silk veil ribbon trails behind tail */
        int tx=cx-d*(hw*3/4);
        mark(tx-38,cy-hh-18,tx+38,cy+hh+18);
        for (int k=-1;k<=1;++k) {
            int y0=cy+k*8;
            int wv=(wave((unsigned)(el/8+k*48))*7)/256;
            line(tx,y0,tx-d*16,y0+wv,1,(k==0) ? 0xff9ec7 : 0x8ad8ff,(unsigned)(alpha*3/4));
            line(tx-d*16,y0+wv,tx-d*30,y0-wv/2,1,0xd8b4ff,(unsigned)(alpha/2));
        }
        break;
    }
    case 3:   /* Yellow Tang: sharp dorsal crest glints */
    case 4: { /* Striped Angelfish: dignified golden bow crown halo */
        uint32_t col=(f->kind==3) ? 0xfff07a : 0xffe4a0;
        int gx=cx+d*(hw/6), gy=cy-hh-4;
        mark(gx-22,gy-12,gx+22,gy+12);
        for (int i=-1;i<=1;++i) {
            int sx=gx+i*11, sy=gy+abs(i)*4;
            int r=2+(env/90);
            line(sx-r,sy,sx+r,sy,1,col,alpha);
            line(sx,sy-r,sx,sy+r,1,0xffffff,alpha);
        }
        break;
    }
    case 27:  /* Silver Pomfret: bright sweeping diagonal mirror glint */
    case 29: { /* Silver Arowana: flowing silver-blue scale sheen */
        int sweep=((el*2*hw)/LV_MAX(1,dur))-hw;
        int sx=cx+d*sweep, sy=cy;
        mark(cx-hw-14,cy-hh-14,cx+hw+14,cy+hh+14);
        line(sx-7,sy-hh/2,sx+7,sy+hh/2,2,0xf4fcff,alpha);
        line(sx-3,sy-hh/2+2,sx+10,sy+hh/2-2,1,0x9be7ff,(unsigned)(alpha*2/3));
        if (f->kind==29) ring(cx-d*hw/2,cy,8+(p*16)/256,0xbceeff,(unsigned)(alpha/3));
        break;
    }
    case 19: { /* Glass Catfish: ethereal bioluminescent spine double-pulse */
        int pulse=(wave((unsigned)el*256u/520u)+256)/2;
        unsigned pa=(unsigned)clamp((alpha*pulse)/256,3,24);
        mark(cx-hw-6,cy-10,cx+hw+6,cy+10);
        for (int i=-2;i<=2;++i) solid(cx+i*(hw/3),cy,2,1,0xb8fbff,pa);
        line(cx-hw*2/3,cy,cx+hw*2/3,cy,1,0xe8ffff,(unsigned)(pa*2/3));
        break;
    }
    case 0:   /* Orange Koi: festive golden wave ribbons */
    case 8:   /* Blue Tang: electric-blue speed wake chevrons */
    case 18:  /* Redtail Black Shark: crimson-white braking spray arc */
    case 28: { /* Flying Fish: crisp wingtip glide wake streaks */
        uint32_t col=(f->kind==18) ? 0xff705c : ((f->kind==0) ? 0xffcf70 : 0xa6ecff);
        int bx=(f->kind==18) ? cx+d*(hw/2) : cx-d*(hw*3/4);
        mark(bx-36,cy-22,bx+36,cy+22);
        for (int i=0;i<3;++i) {
            int ox=bx-d*(i*9+(p*10)/256);
            int span=5+i*3;
            line(ox,cy-span,ox-d*6,cy,1,col,(unsigned)clamp(alpha-i*5,3,24));
            line(ox,cy+span,ox-d*6,cy,1,0xffffff,(unsigned)clamp(alpha-i*5,3,24));
        }
        break;
    }
    case 5:   /* Teal Reef: sparkling loop dots */
    case 24: { /* Rainbow Wrasse: swirling turquoise-gold spiral trail */
        mark(cx-32,cy-28,cx+32,cy+28);
        for (int i=0;i<5;++i) {
            unsigned a=(unsigned)(el/6+i*51)&255u;
            int px=cx+(wave(a+64)*22)/256, py=cy+(wave(a)*16)/256;
            uint32_t col=(i&1) ? 0x7ef5d8 : ((f->kind==24) ? 0xffc77a : 0xbef9ff);
            solid(px,py,2,2,col,alpha);
        }
        break;
    }
    case 10: { /* Guppy: fluttering colorful confetti dots trailing fan tail */
        int tx=cx-d*(hw*3/4);
        mark(tx-30,cy-20,tx+30,cy+20);
        static const uint32_t cols[4]={0xff8fb8,0xffe066,0x7ceeff,0xb8ff8a};
        for (int i=0;i<4;++i) {
            int px=tx-d*(6+i*6);
            int py=cy+(wave((unsigned)(el/6+i*64))*11)/256;
            solid(px,py,2,2,cols[i],alpha);
        }
        break;
    }
    case 7: { /* Clownfish: playful rising stepped greeting rings above snout */
        int gx=cx+d*(hw/2+4), gy=cy-hh/2;
        mark(gx-16,gy-32,gx+16,gy+8);
        for (int i=0;i<3;++i) {
            int ry=gy-4-i*9-((p*6)/256);
            ring(gx+d*(i*3),ry,2+i,(i==2) ? 0xffc6a8 : 0xffffff,alpha);
        }
        break;
    }
    case 1:   /* Pink Koi: soft blushing pink halo ring */
    case 12:  /* Seahorse: gentle rising pearl sparkle */
    case 13:  /* Boxfish: cute front-glass ripple ring */
    case 17:  /* Pearl Gourami: luminous bubble-chain highlight */
    case 26: { /* Ocean Sunfish: slow mellow glass ripple */
        uint32_t col=(f->kind==1) ? 0xffb4c8 : ((f->kind==12) ? 0xffe59e : 0xc6f3ff);
        int r=8+(p*18)/256;
        mark(cx-r-4,cy-r-4,cx+r+4,cy+r+4);
        ring(cx,cy,r,col,(unsigned)(alpha*2/3));
        break;
    }
    default:
        break;
    }
}

static rect_t draw_fish(const fish_t *f,bool companion)
{
    static const uint32_t body[] = {0xef5a34,0xee4960,0x216f9c,0xe2a51a,0xc1b0a0,0x23988f};
    static const uint32_t shine[] = {0xffac58,0xff9b94,0x87e7ff,0xffef61,0xfff1cc,0x87ebc4};
    rect_t out={W,H,-1,-1};
    fish_pose_t pose=fish_pose(f);
    if (aquarium_3d_ready()) {
        int scale=LV_MAX(21,pose.w/2);
        int swell=f->kind==PUFFER_ART ? puffer_swell(f) : 0;
        if (f->kind==PUFFER_ART && swell>0 && fish_art_data)
            scale=LV_MAX(26,fish_art[PUFFER_ART].width/2);
        int stx=0, sty=0, tboost=0, dx_fx=0, dy_fx=0, roll_fx=0, pitch_fx=0, yaw_fx=0;
        int dur=(f->kind==PUFFER_ART) ? PUFF_MS : REACTION_MS;
        int el=f->reaction ? (dur-(int)f->reaction) : 0;
        int env=f->reaction ? clamp(LV_MIN(el*2,(int)f->reaction),0,300) : 0;
        if (f->reaction) {
            switch (f->kind) {
            case 0: /* Orange Koi: leaping joyful surge + majestic wide tail whip */
                tboost=(215*env)/300;
                sty=(18*env)/300;
                dy_fx=-(wave((unsigned)clamp(el,0,1200)*128u/1200u)*9)/256;
                roll_fx=(wave((unsigned)el*256u/520u)*52*env)/(256*300);
                break;
            case 1: /* Pink Koi: shy compact tuck + graceful deep retreat */
                stx=-(24*env)/300;
                sty=(10*env)/300;
                roll_fx=-(f->dir*45*env)/300;
                break;
            case 2: /* Neon Tetra: crisp electric pulse dart */
                stx=(16*env)/300;
                tboost=(155*env)/300;
                roll_fx=(wave((unsigned)el*256u/240u)*48*env)/(256*300);
                break;
            case 3: /* Yellow Tang: proud tall dorsal/anal fin flare + tail-scalpel wiggle */
                stx=-(20*env)/300;
                sty=(68*env)/300;
                tboost=(95*env)/300;
                roll_fx=(wave((unsigned)el*256u/340u)*62*env)/(256*300);
                break;
            case 4: /* Striped Angelfish: regal tall fin salute + graceful deep bow */
                stx=(8*env)/300;
                sty=(50*env)/300;
                roll_fx=(f->dir*32*env)/300;
                break;
            case 5: /* Teal Reef: acrobatic vertical 360 loop thrust */
                tboost=(195*env)/300;
                pitch_fx=(wave((unsigned)el*256u/700u)*96*env)/(256*300);
                roll_fx=(wave((unsigned)el*256u/700u+64u)*92*env)/(256*300);
                break;
            case 6: /* Pufferfish: indignant micro-shiver + frantic little tail */
                tboost=(165*swell)/420;
                if (el>250 && el<2350) {
                    dy_fx=(wave(clock_ms/16)*3)/256;
                    roll_fx=(wave(clock_ms/22)*36)/256;
                }
                break;
            case 7: /* Clownfish: playful front-glass alternating head-tilt + double peek-a-boo bob */
                tboost=(145*env)/300;
                if (el>160 && el<1750) {
                    dy_fx=-(wave((unsigned)(el-160)*256u/560u)*8)/256;
                    roll_fx=(wave((unsigned)(el-160)*256u/720u)*104*env)/(256*300);
                }
                break;
            case 8: /* Blue Tang: 180ms coiled wind-up -> explosive S-curve turbo dash */
                if (el<180) {
                    stx=-(26*el)/180;
                    sty=(22*el)/180;
                } else {
                    stx=(18*env)/300;
                    tboost=(220*env)/300;
                    roll_fx=(wave((unsigned)(el-180)*256u/420u)*78*env)/(256*300);
                }
                break;
            case 9: /* Betta: dramatic side-bank silk fan showcase + graceful veil wave */
                stx=-(16*env)/300;
                sty=(68*env)/300;
                tboost=(155*env)/300;
                roll_fx=(f->dir*112*env)/300;
                break;
            case 10: /* Guppy: rapid joyful colorful tail flutter + double hop */
                tboost=(240*env)/300;
                dy_fx=-(abs(wave((unsigned)el*256u/420u))*9)/256;
                roll_fx=(wave((unsigned)el*256u/260u)*56*env)/(256*300);
                break;
            case 11: /* Lionfish: dramatic radial plume bloom + imposing slow tilt */
                stx=(48*env)/300;
                sty=(68*env)/300;
                roll_fx=(wave((unsigned)el*256u/960u)*44*env)/(256*300);
                break;
            case 12: /* Seahorse: compact curl-up vertical spiral bob */
                stx=-(20*env)/300;
                sty=-(14*env)/300;
                dy_fx=-(wave((unsigned)el*256u/520u)*7)/256;
                yaw_fx=(wave((unsigned)el*256u/620u)*96*env)/(256*300);
                roll_fx=(wave((unsigned)el*256u/620u+64u)*54*env)/(256*300);
                break;
            case 13: /* Boxfish: brisk fin flutter + cheeky tilt during triple head-nod */
                tboost=(185*env)/300;
                roll_fx=(wave((unsigned)el*256u/560u)*74*env)/(256*300);
                break;
            case 14: /* Butterflyfish: 180 tail-flash eye-spot display + proud flank bank */
                sty=(44*env)/300;
                roll_fx=-(f->dir*82*env)/300;
                break;
            case 15: /* Zebra Danio: 3-beat lightning zigzag snap */
                tboost=(230*env)/300;
                roll_fx=(((el/320)&1) ? 105 : -105)*env/300;
                break;
            case 16: /* Mudskipper: vertical hop + curious left/right head-tilt peek */
                sty=(32*env)/300;
                if (el>240 && el<1250) roll_fx=(wave((unsigned)(el-240)*256u/520u)*92*env)/(256*300);
                break;
            case 17: /* Pearl Gourami: gentle bubble-blowing upward lift + soft sway */
                sty=(24*env)/300;
                tboost=(95*env)/300;
                dy_fx=-(wave((unsigned)el*256u/680u)*5)/256;
                break;
            case 18: /* Redtail Black Shark: sharp reverse power-slide brake + tail skid */
                stx=-(26*env)/300;
                sty=(38*env)/300;
                tboost=(210*env)/300;
                roll_fx=(f->dir*118*env)/300;
                break;
            case 19: /* Glass Catfish: serene ethereal levitation + gentle ghostly roll */
                tboost=(130*env)/300;
                dy_fx=-(wave((unsigned)el*256u/840u)*6)/256;
                roll_fx=(wave((unsigned)el*256u/760u)*48*env)/(256*300);
                break;
            case 21: /* Sole: wavy sand-stirring hop -> flattened seabed camouflage hold */
                if (el<540) {
                    tboost=(220*env)/300;
                    dy_fx=(wave((unsigned)el*256u/320u)*6)/256;
                    roll_fx=(wave((unsigned)el*256u/320u)*68)/256;
                } else {
                    stx=(28*env)/300;
                    sty=-(44*env)/300;
                }
                break;
            case 22: /* Blue-spotted Stingray: rhythmic big-amplitude wing-lift takeoff */
                sty=(58*env)/300;
                stx=(18*env)/300;
                tboost=(215*env)/300;
                dy_fx=-(wave((unsigned)el*256u/460u)*8)/256;
                roll_fx=(wave((unsigned)el*256u/640u)*64*env)/(256*300);
                break;
            case 23: /* Parrotfish: steep double sand-peck bob */
                tboost=(130*env)/300;
                if (el>160 && el<1250) dy_fx=(abs(wave((unsigned)(el-160)*256u/460u))*11)/256;
                break;
            case 24: /* Rainbow Wrasse: full 360 corkscrew barrel roll dive */
                tboost=(205*env)/300;
                roll_fx=((el*512)/1200)&511;
                if (roll_fx>256) roll_fx-=512;
                roll_fx=(roll_fx*env)/300;
                break;
            case 25: /* Flame Angelfish: spiraling upward fiery dorsal flare */
                sty=(56*env)/300;
                tboost=(115*env)/300;
                yaw_fx=(wave((unsigned)el*256u/740u)*112*env)/(256*300);
                roll_fx=(wave((unsigned)el*256u/740u+64u)*68*env)/(256*300);
                break;
            case 26: /* Ocean Sunfish: comical slow roly-poly pendulum rocking */
                dy_fx=(wave((unsigned)el*256u/820u)*7)/256;
                roll_fx=(wave((unsigned)el*256u/860u)*128*env)/(256*300);
                break;
            case 27: /* Silver Pomfret: high-angle metallic silver mirror side-bank */
                stx=-(28*env)/300;
                sty=(36*env)/300;
                tboost=(140*env)/300;
                roll_fx=(f->dir*148*env)/300;
                break;
            case 28: /* Flying Fish: wide pectoral wing-spread surface-skim glide */
                stx=(52*env)/300;
                sty=(28*env)/300;
                tboost=(160*env)/300;
                roll_fx=(wave((unsigned)el*256u/640u)*56*env)/(256*300);
                break;
            case 29: /* Silver Arowana: regal serpentine dragon sweep */
                tboost=(240*env)/300;
                dy_fx=(wave((unsigned)el*256u/560u)*7)/256;
                roll_fx=(wave((unsigned)el*256u/560u+64u)*78*env)/(256*300);
                break;
            default:
                tboost=(species[f->kind].wag*14*env)/300;
                break;
            }
        }
        aquarium_3d_params_t p3d={
            .x=pose.x+dx_fx,.y=pose.y+dy_fx,.z=f->z16/16,
            .yaw=(f->yaw+yaw_fx)&1023,
            .pitch=clamp(f->pitch3d+pitch_fx,-240,240),
            .roll=clamp(f->roll3d+roll_fx,-256,256),
            .scale=scale,.kind=f->kind,.phase=(unsigned)f->phase,
            .wag_amp=pose.wag,.wave_mode=pose.wave_mode,
            .swell=swell,.energy=pose.energy,.theme=theme,
            .stretch_x=stx,.stretch_y=sty,.tail_boost=tboost,
            .cave_shade=fish_cave_shade(f,pose.x+dx_fx,pose.y+dy_fx)
        };
        aquarium_3d_bounds_t b=aquarium_3d_draw_fish(frame,W,H,&p3d);
        if (b.drawn) {
            mark(b.x0-1,b.y0-1,b.x1+1,b.y1+1);
            out=(rect_t){b.x0-1,b.y0-1,b.x1+1,b.y1+1};
        }
        if(!companion) draw_reaction_vfx(f,&pose,pose.x+dx_fx,pose.y+dy_fx,el,dur,env);
        return out;
    }
    if (pose.art) {
        draw_painted_fish(f,&pose);
        return (rect_t){pose.x-pose.w,pose.y-pose.h,pose.x+pose.w,pose.y+pose.h};
    }
    if (f->kind==PUFFER_ART) {
        draw_puffer(f);
        return (rect_t){pose.x-pose.w,pose.y-pose.h,pose.x+pose.w,pose.y+pose.h};
    }
    int x=pose.x,y=pose.y,s=f->size+growth()-1,d=f->dir,k=f->kind%6;
    int h = k == 2 ? s/3 : (k == 3 || k == 4 ? s*3/4 : s/2);
    int tail = x-d*(s+3), wag=wave((unsigned)f->phase)*s/960;
    mark(x-2*s-5,y-2*s-3,x+2*s+5,y+2*s+3);
    triangle(x-d*s/2,y,tail-d*s/2,y-h+wag,tail,y+wag,shine[k],28);
    triangle(x-d*s/2,y,tail,y+wag,tail-d*s/2,y+h+wag,body[k],31);
    line(tail,y+wag,tail-d*s/2,y-h+wag,1,shine[k],20);
    int fin = k == 4 ? s : s/2;
    triangle(x-d*s/2,y-h/2,x-d*s/3,y-h-fin,x+d*s/4,y-h/2,shine[k],23);
    triangle(x-d*s/3,y+h/2,x-d*(s/3+1),y+h+fin/2,x+d*s/3,y+h/2,body[k],26);
    ellipse(x,y,s,h,rgb(body[k]),rgb(shine[k]),32);
    if (k < 2) {
        solid(x-d*s/5,y-h/5,s/4,LV_MAX(2,h*3/4),0xffeed2,30);
        solid(x-d*s*2/3,y+h/3,s/6,h/3,0xffe0b1,27);
    } else if (k == 2) {
        solid(x,y-h/3,s*4/5,2,0x88ffff,31);
        solid(x-d*s/3,y+h/3,s/2,2,0xff4f7d,31);
    } else if (k == 4) {
        for (int i=-1;i<=1;++i) line(x+d*i*s/3,y-h+4,x+d*(i*s/3-4),y+h-3,2,0x393a48,30);
    } else {
        solid(x-d*s/6,y-h/3,s/2,LV_MAX(2,h/5),shine[k],23);
    }
    triangle(x,y+h/5,x-d*s/2,y+h/2+wag/2,x+d*s/4,y+1,shine[k],22);
    int e=x+d*s*3/5;
    solid(e,y-h/4,LV_MAX(2,s/7),LV_MAX(2,s/7),0xfff6da,32);
    solid(e+d,y-h/4,LV_MAX(1,s/10),LV_MAX(1,s/10),0x192536,32);
    dot(e,y-h/4-1,rgb(0xffffff),32);
    return (rect_t){x-2*s-5,y-2*s-3,x+2*s+5,y+2*s+3};
}

static void draw_crab(void)
{
    int x=crab_x/16-view_x(),y=seabed(crab_x/16)+1,w=wave(clock_ms/14)*4/256;
    if(x<-100 || x>W+100) return;
    if (aquarium_benthic_art_ready()) {
        int pose = ((wave(clock_ms/6)+256)*(CRAB_POSES-1)+256)/512;
        const sprite_art_t *art = &benthic_art[pose];
        mark(x-29,y+7,x+29,y+17);
        solid(x,y+12,29,5,0x452926,15);
        draw_sprite(art,x,y+12,1,art->width,art->height,0,0,WAVE_TAIL,0);
        return;
    }
    mark(x-40,y-29,x+40,y+19);
    solid(x,y+12,29,5,0x452926,15);
    for (int d=-1;d<=1;d+=2) {
        for (int i=0;i<3;++i) {
            int t=(i&1) ? -w : w;
            line(x+d*(9+i*3),y+2,x+d*(19+i*4),y+5,2,0xc64c3f,31);
            line(x+d*(19+i*4),y+5,x+d*(18+i*5),y+12+t,1,0xf9935a,31);
        }
        line(x+d*13,y-3,x+d*25,y-12+w,2,0xe26645,32);
        solid(x+d*27,y-14+w,8,5,0xf4885a,32);
        triangle(x+d*26,y-14+w,x+d*29,y-23+w,x+d*33,y-17+w,0xffad66,32);
        line(x+d*6,y-6,x+d*7,y-13,1,0xe47450,32);
        solid(x+d*7,y-14,3,3,0xffe3af,32);
        solid(x+d*7+crab_dir,y-14,1,1,0x431d23,32);
    }
    ellipse(x,y,17,10,rgb(0xa53b37),rgb(0xff9a5e),32);
}

static void ring(int x,int y,int r,uint32_t color,unsigned a)
{
    if (r < 1) return;
    int u=r,v=0,error=1-r;
    uint16_t c=rgb(color);
    while (u>=v) {
        dot(x+u,y+v,c,a); dot(x+u,y-v,c,a);
        dot(x-u,y+v,c,a); dot(x-u,y-v,c,a);
        dot(x+v,y+u,c,a); dot(x+v,y-u,c,a);
        dot(x-v,y+u,c,a); dot(x-v,y-u,c,a);
        ++v;
        if (error<0) error+=2*v+1;
        else { --u; error+=2*(v-u)+1; }
    }
}

static int clam_world_x(void)
{
    return following() ? AQUARIUM_WORLD_W-1-CLAM_X : CLAM_X;
}

static void reset_eco_fx(void)
{
    const scene_profile_t *sp = &scene_profiles[scene < AQUARIUM_SCENE_COUNT ? scene : 0u];
    const int16_t *air = following() ? sp->air_r : sp->air_l;
    for (int i = 0; i < ECO_PARTICLES; ++i) {
        int x;
        if (sp->eco_kind == ECO_PEARLING || sp->eco_kind == ECO_MARINE || sp->eco_kind == ECO_CYBER) {
            x = air[i & 1] + (int)eco_rand_below(96) - 48;
            if (i >= 12) x = 140 + (int)eco_rand_below(W - 280);
        } else {
            x = 90 + (int)eco_rand_below(W - 180);
        }
        int y = 52 + (int)eco_rand_below(H - 110);
        eco_fx[i] = (eco_particle_t){
            .x16 = (int16_t)(clamp(x, 24, W - 24) * 16),
            .y16 = (int16_t)(y * 16),
            .vx = (int16_t)((int)eco_rand_below(9) - 4),
            .vy = (int16_t)((sp->eco_kind == ECO_LOTUS || sp->eco_kind == ECO_TORII || sp->eco_kind == ECO_ARCTIC)
                            ? (3 + (int)eco_rand_below(5))
                            : -(6 + (int)eco_rand_below(9))),
            .phase = (uint8_t)eco_rand_below(256),
            .variant = (uint8_t)(i & 3)
        };
    }
}

static void step_eco_fx(int dt)
{
    if (!scene_is_3d) return;
    const scene_profile_t *sp = &scene_profiles[scene < AQUARIUM_SCENE_COUNT ? scene : 0u];
    const int16_t *air = following() ? sp->air_r : sp->air_l;
    const bool falling = (sp->eco_kind == ECO_LOTUS || sp->eco_kind == ECO_TORII || sp->eco_kind == ECO_ARCTIC);
    for (int i = 0; i < ECO_PARTICLES; ++i) {
        eco_particle_t *p = &eco_fx[i];
        int sway = wave(clock_ms / 18u + p->phase) * (falling ? 9 : 4) / 256;
        p->x16 = (int16_t)(p->x16 + (p->vx + sway) * dt / 33);
        p->y16 = (int16_t)(p->y16 + p->vy * dt / 33);
        if (falling) {
            if (p->y16 > (H - 54) * 16 || p->x16 < 18 * 16 || p->x16 > (W - 18) * 16) {
                p->x16 = (int16_t)((80 + (int)eco_rand_below(W - 160)) * 16);
                p->y16 = (int16_t)((42 + (int)eco_rand_below(30)) * 16);
            }
        } else {
            if (p->y16 < 44 * 16 || p->x16 < 18 * 16 || p->x16 > (W - 18) * 16) {
                int sx = (i < 12) ? (air[i & 1] + (int)eco_rand_below(76) - 38) : (120 + (int)eco_rand_below(W - 240));
                int sy = (sp->eco_kind == ECO_RAINFOREST && (i & 3) == 0) ? (52 + (int)eco_rand_below(65)) : (H - 46 - (int)eco_rand_below(54));
                p->x16 = (int16_t)(clamp(sx, 24, W - 24) * 16);
                p->y16 = (int16_t)(sy * 16);
            }
        }
    }
}

static void draw_eco_fx(void)
{
    if (!scene_is_3d) return;
    const scene_profile_t *sp = &scene_profiles[scene < AQUARIUM_SCENE_COUNT ? scene : 0u];
    int gx = following() ? sp->glow_r_x : sp->glow_l_x;
    int gy = following() ? sp->glow_r_y : sp->glow_l_y;
    if (gx > 0 && gy > 0) {
        int pulse = 10 + (wave(clock_ms / 16u) + 256) * 10 / 512;
        uint32_t gc = (sp->eco_kind == ECO_CYBER) ? ((clock_ms / 1800u) & 1u ? 0xff62e8u : 0x52f8ffu) : 0xffcf78u;
        int gr = (sp->eco_kind == ECO_CYBER) ? 14 : 16;
        mark(gx - gr, gy - gr, gx + gr, gy + gr);
        solid(gx, gy, gr, gr, gc, (unsigned)(pulse / 3));
        solid(gx, gy, gr / 2, gr / 2, 0xfff6d8u, (unsigned)(pulse / 2));
    }
    for (int i = 0; i < ECO_PARTICLES; ++i) {
        const eco_particle_t *p = &eco_fx[i];
        int x = p->x16 / 16, y = p->y16 / 16;
        if (x < 6 || x >= W - 6 || y < 38 || y >= H - 10) continue;
        switch (sp->eco_kind) {
        case ECO_LOTUS:
        case ECO_TORII: {
            uint32_t pc = (p->variant & 1u) ? 0xffb8d4u : 0xffd8e8u;
            int tilt = wave(clock_ms / 14u + p->phase) > 0 ? 1 : -1;
            mark(x - 3, y - 3, x + 3, y + 3);
            dot(x, y, rgb(pc), 26);
            dot(x + tilt, y, rgb(pc), 22);
            dot(x, y + 1, rgb(0xfff0f6u), 18);
            dot(x - tilt, y + 1, rgb(pc), 14);
            break;
        }
        case ECO_CYBER: {
            uint32_t cc = (p->variant & 1u) ? 0xff66e8u : 0x54f8ffu;
            mark(x - 2, y - 2, x + 2, y + 2);
            dot(x, y, rgb(0xffffffu), 24);
            dot(x + 1, y, rgb(cc), 18);
            dot(x, y + 1, rgb(cc), 18);
            break;
        }
        case ECO_ARCTIC: {
            uint32_t ic = (p->variant & 1u) ? 0xd8f8ffu : 0x98ffe2u;
            mark(x - 2, y - 2, x + 2, y + 2);
            dot(x, y, rgb(0xffffffu), 22);
            dot(x + 1, y, rgb(ic), 14);
            dot(x - 1, y, rgb(ic), 12);
            break;
        }
        case ECO_AMAZON: {
            mark(x - 2, y - 2, x + 2, y + 2);
            dot(x, y, rgb(0xffe09cu), 18);
            dot(x + 1, y + 1, rgb(0xd8a85eu), 12);
            break;
        }
        default: {
            uint32_t bc = (sp->eco_kind == ECO_PEARLING || sp->eco_kind == ECO_RAINFOREST) ? 0xd6fff2u : 0xd0f4ffu;
            mark(x - 2, y - 2, x + 2, y + 2);
            dot(x, y, rgb(0xffffffu), 24);
            dot(x + 1, y + 1, rgb(bc), 15);
            break;
        }
        }
    }
}

static void draw_clam(void)
{
    int wx=clam_world_x();
    int x=wx-view_x(),y=seabed(wx)+4;
    int opening=clamp(LV_MIN(clam_ms,CLAM_WINDOW_MS-clam_ms),0,CLAM_RISE_MS);
    if (aquarium_benthic_art_ready()) {
        int pose=(opening*(CLAM_POSES-1)+CLAM_RISE_MS/2)/CLAM_RISE_MS;
        const sprite_art_t *art = &benthic_art[CRAB_POSES+pose];
        mark(x-29,y-2,x+29,y+12);
        solid(x,y+5,29,7,0x403335,18);
        draw_sprite(art,x,y+8,1,art->width,art->height,0,0,WAVE_TAIL,0);
        return;
    }
    int gap=opening/30;
    mark(x-31,y-40,x+31,y+15);
    solid(x,y+5,29,7,0x403335,18);
    ellipse(x,y,28,10,rgb(0x8e4a60),rgb(0xe5a68a),32);
    if(gap>7) {
        solid(x,y-gap/2-3,10,10,0xffe6b7,12);
        ellipse(x,y-gap/2-3,6,6,rgb(0xd5b8a3),rgb(0xfffbd7),32);
        dot(x-2,y-gap/2-5,rgb(0xffffff),32);
    }
    ellipse(x,y-6-gap,27,8,rgb(0xac5863),rgb(0xffbf9a),32);
    for(int i=-2;i<=2;++i) line(x+i*4,y-3-gap,x+i*10,y-7-gap,1,0xffd1b3,17);
}
#ifdef CONFIG_AQUARIUM
static void on_refr_start(lv_event_t *event)
{
    lv_display_t *disp=lv_event_get_current_target(event);
    if (!direct_active || !image || !lv_port_disp_has_dirty(disp)) return;
    drain_presenter();
    /* LVGL's buffers are stale after a direct frame. Repaint them before any overlay is presented. */
    direct_active=false;
    lv_obj_invalidate(image);
}
#endif

/* Cover the portion of one pixel between two 1/16-pixel edges. */
static unsigned shark_bone_pose(int *x,int *y)
{
    if(!shark_art_data || shark_bone.age<=BONE_DROP_DELAY) return 0;
    const int duration=AQUARIUM_BONE_MS-BONE_DROP_DELAY;
    const int t=shark_bone.age-BONE_DROP_DELAY;
    *x=clamp(shark_bone.x+shark_bone.dir*(24*t/duration+wave((unsigned)t/6)*4/256),0,world_w()-1);
    int distance=LV_MAX(0,seabed(*x)-12-shark_bone.y);
    *y=shark_bone.y+distance*t*(duration+t)/(2*duration*duration);
    if(shark_bone.age<=BONE_FADE_START) return 32;
    return (unsigned)(32*(AQUARIUM_BONE_MS-shark_bone.age)/(AQUARIUM_BONE_MS-BONE_FADE_START));
}

static void draw_shark_bone(void)
{
    int x,y;
    unsigned opacity=shark_bone_pose(&x,&y);
    if(!opacity) return;
    int swing=wave((shark_bone.age-BONE_DROP_DELAY)/5u);
    int pose=swing>85 ? 2 : swing<-85 ? 0 : 1;
    const sprite_art_t *art=&shark_art[SHARK_JAW_POSES+pose];
    int dir=shark_bone.dir;
    x-=view_x()+(dir>0 ? art->anchor_x : art->width-1-art->anchor_x);
    y-=art->anchor_y;
    int first=LV_MAX(0,-x),last=LV_MIN(art->width,W-x);
    if(first>=last) return;
    mark(x,y,x+art->width-1,y+art->height-1);
    for(int v=LV_MAX(0,-y);v<LV_MIN(art->height,H-y);++v) {
        const uint8_t *row=art->pixels+v*art->width*3;
        uint16_t *dst=frame+(y+v)*W+x+first;
        for(int u=first;u<last;++u,++dst) {
            const uint8_t *p=row+(dir>0 ? u : art->width-1-u)*3;
            unsigned alpha=(p[2]*opacity+16)/32;
            if(alpha) *dst=blend(*dst,(uint16_t)(p[0]|p[1]<<8),alpha);
        }
    }
}

static inline unsigned shark_coverage(int y,int top16,int bottom16)
{
    return (LV_MIN(y*16+16,bottom16)-LV_MAX(y*16,top16))*2;
}

static void shark_span16(int x,int top16,int bottom16,uint16_t color)
{
    if((unsigned)x>=W || bottom16<=0 || top16>=H*16 || top16>=bottom16) return;
    int a=LV_MAX(0,top16)>>4,b=(LV_MIN(H*16,bottom16)-1)>>4;
    uint16_t *d=frame+a*W+x;
    if(a==b) { *d=blend(*d,color,shark_coverage(a,top16,bottom16)); return; }
    *d=blend(*d,color,shark_coverage(a,top16,bottom16));
    for(int y=a+1;y<b;++y) { d+=W; *d=color; }
    d+=W;
    *d=blend(*d,color,shark_coverage(b,top16,bottom16));
}

/* Rasterize each fin by column, visiting only pixels in its silhouette. */
static void shark_fin(int x,int y,int dir,int a,int ay,int b,int by,int c,int cy,uint16_t color)
{
    int first=LV_MIN(a,LV_MIN(b,c)),last=LV_MAX(a,LV_MAX(b,c));
    const int u[3]={a,b,c},v[3]={ay,by,cy};
    for(int k=first;k<=last;++k) {
        int top16=100*16,bottom16=-100*16;
        for(int i=0;i<3;++i) {
            int j=(i+1)%3;
            if(k<LV_MIN(u[i],u[j]) || k>LV_MAX(u[i],u[j])) continue;
            if(u[i]==u[j]) {
                top16=LV_MIN(top16,LV_MIN(v[i],v[j])*16);
                bottom16=LV_MAX(bottom16,LV_MAX(v[i],v[j])*16);
            } else {
                int q16=v[i]*16+(k-u[i])*(v[j]-v[i])*16/(u[j]-u[i]);
                top16=LV_MIN(top16,q16); bottom16=LV_MAX(bottom16,q16);
            }
        }
        shark_span16(x+dir*k,y*16+top16,y*16+bottom16,color);
    }
}

static void draw_shark(void)
{
    if(!shark.active) return;
    int x=shark.x/16-view_x(),y=shark.y/16,dir=shark.dir;
    if(x < -200 || x > W+200) return;
    if(aquarium_3d_has_shark() && (shark.jaw<8 || shark.turn_ms>0)) {
        int sw=large_shark() ? SHARK_LARGE_WIDTH : 220;
        int pitch=clamp(shark.vy*2,-72,72);
        aquarium_3d_bounds_t b=aquarium_3d_draw_shark(frame,W,H,x,y,shark.depth-12,shark.yaw,pitch,sw,
                                                      (unsigned)shark.phase,(int)theme);
        if(b.drawn) {
            mark(b.x0,b.y0,b.x1,b.y1);
            return;
        }
    }
    if(shark_art_data) {
        int pose=shark.jaw>=22 ? 2 : shark.jaw>=8 ? 1 : 0;
        const sprite_art_t *art=&shark_art[pose];
        int swing=large_shark() ? 9 : 7;
        draw_sprite(art,x,y,dir,art->width,art->height,wave((unsigned)shark.phase)*swing/256,
                    clamp(shark.vy/5,-9,9),WAVE_TAIL,(unsigned)shark.phase);
        return;
    }
    if(x<-106 || x>W+106) return;
    mark(x-108,y-52,x+108,y+52);
    int sway=wave((unsigned)shark.phase)*12/256;
    uint16_t fin=rgb(0x526f86),dark=rgb(0x38536b);
    shark_fin(x,y,dir,-69,1,-101,-28+sway,-91,3+sway,dark);
    shark_fin(x,y,dir,-69,0,-91,0+sway,-97,26+sway,fin);
    shark_fin(x,y,dir,-97,-5+sway,-72,-5,-69,5,fin);
    shark_fin(x,y,dir,-22,-14,-14,-44,18,-15,dark);
    shark_fin(x,y,dir,-18,-16,-12,-39,3,-16,fin);
    shark_fin(x,y,dir,-56,-9,-49,-20,-37,-10,dark);
    shark_fin(x,y,dir,-45,8,-27,7,-45,22,fin);
    const uint16_t back=rgb(0x2f4961),mid=rgb(0x6b8aa2),belly=rgb(0xe2ecf2);
    const uint16_t mouth=rgb(0x5a2333),teeth=rgb(0xfaf8f2);
    int opening=shark.jaw*16/31;
    for(int u=-76;u<=86;++u) {
        int cx=x+dir*u;
        if((unsigned)cx>=W) continue;
        int top16=u<0 ? -(5*16+(76+u)*16*16/76) : -(21*16-u*u*19*16/(86*86));
        int bottom16=u<0 ? 4*16+(76+u)*13*16/76 : 17*16-u*u*14*16/(86*86);
        int base16=y*16+(u<8 ? wave((unsigned)(shark.phase-u*2))*(8-u)*7*16/(84*256) : 0);
        int drop16=u<40 || u>78 ? 0 : opening*16*(u-40)/38;
        int a=base16+top16,b=base16+bottom16+drop16;
        int seam=base16+bottom16/4;
        uint16_t middle=blend(mid,belly,(unsigned)(u+76)/32);
        int first=LV_MAX(0,a)>>4,last=(LV_MIN(H*16,b)-1)>>4;
        /* Use one reciprocal per gradient segment and column, not per pixel. */
        int above=16384/(seam-a),below=16384/(b-seam);
        for(int py=first;py<=last;++py) {
            int center=py*16+8;
            uint16_t color=center<seam ? blend(back,middle,clamp((center-a)*above/512,0,32))
                                      : blend(middle,belly,clamp((center-seam)*below/512,0,32));
            uint16_t *d=frame+py*W+cx;
            *d=(py==first || py==last) ? blend(*d,color,shark_coverage(py,a,b)) : color;
        }
        if(drop16>=24) {
            int lip=base16+bottom16-4*16;
            shark_span16(cx,lip,lip+drop16,mouth);
            if(u>=44 && u<=74 && drop16>=48) {
                int phase=(u-44)%6;
                if(phase<=2) {
                    int tooth16=LV_MIN(drop16/2,phase==1 ? 56 : 28);
                    shark_span16(cx,lip,lip+tooth16,teeth);
                    shark_span16(cx,lip+drop16-tooth16,lip+drop16,teeth);
                }
            }
        } else if(!drop16 && u>=56 && u<=81) dot(cx,(base16+bottom16)/16-2,dark,24);
    }
    shark_fin(x,y,dir,0,6,26,8,-4,37,dark);
    shark_fin(x,y,dir,4,7,19,10,1,26,fin);
    for(int i=0;i<5;++i) for(int j=0;j<8;++j) dot(x+dir*(26+4*i+j*j/24),y-9+j,dark,20);
    int eye=x+dir*62;
    solid(eye,y-7,4,4,0xb5c6cf,32);
    solid(eye+dir,y-7,3,3,0x0e1d29,32);
    dot(eye+dir,y-8,rgb(0xffffff),32);
}

/* Nominal side silhouettes at neutral depth, measured from the RGB565 atlas.
 * Sprite padding is not part of the touch or reef collision envelope. */
static const uint8_t body_px[AQUARIUM_SPECIES_ID_LIMIT][2]={
    [0]={108,72}, [1]={100,58}, [2]={42,22}, [9]={80,65}, [10]={52,30},
    [12]={34,57}, [15]={46,21}, [22]={116,47}, [26]={71,94}, [29]={136,56}
};
static int fish_occ_half_w(const fish_t *f);
static int fish_occ_half_h(const fish_t *f);

/* The two schools share their leaders' identities and reactions. Reconstruct
 * companions from the same world pose on each wing, before viewport culling.
 * Stable capture slots keep the formation alive even if the leader is hidden. */
typedef struct { int8_t dx,dy,dz; } school_offset_t;
static const school_offset_t neon_school[]={
    {-58,-21,21},{53,-16,14},{-64,18,38},{60,24,29},{-118,3,48},{114,2,40}
};
static const school_offset_t zebra_school[]={
    {58,-21,18},{70,20,37},{-56,-17,21},{-67,23,44}
};
enum { SCHOOL_MAX=sizeof(neon_school)/sizeof(neon_school[0])+sizeof(zebra_school)/sizeof(zebra_school[0]),
       SWIMMER_MAX=AQUARIUM_DUAL_FISH+SCHOOL_MAX };
static fish_t schoolmates[SCHOOL_MAX];
static uint8_t school_owner[SCHOOL_MAX], school_slot[SCHOOL_MAX];
static unsigned school_clock_offset;

static int school_size(const fish_t *f)
{
    if((f->kind!=2 && f->kind!=15) || f->individual!=f->kind) return 0;
    if(catalogue_mode) return f->kind==2 ? 7 : 5;
    if(linked || saved_roster_count!=AUTO_ROSTER) return 0;
    return f->kind==2 ? 5 : 3;
}

static const fish_t *swimmer(int index)
{
    return index<fish_count ? &fish[index] : &schoolmates[index-fish_count];
}

static int swimmer_slot(int i)
{
    if(i>=fish_count) return school_slot[i-fish_count];
    if(!school_size(&fish[i])) return -1;
    return fish[i].kind==2 ? 0 : 7;
}

static bool swimmer_hidden(int i)
{
    if(swimmer(i)->eaten_ms) return true;
    if(!shark.school_caught) return false;
    int slot=swimmer_slot(i);
    return slot>=0 && (shark.school_caught & (1u<<slot));
}

static int place_schoolmates(void)
{
    unsigned now=clock_ms+(following() ? school_clock_offset : 0u);
    int n=0;
    for(int i=0;i<fish_count;++i) {
        const fish_t *leader=&fish[i];
        int size=school_size(leader);
        if(!size || leader->eaten_ms) continue;
        const school_offset_t *offsets=leader->kind==2 ? neon_school : zebra_school;
        int distance=(abs(shark.x-leader->x)+abs(shark.y-leader->y))/16;
        int scatter=shark.active ? clamp(400-distance,0,240)*(100-shark.depth)/100 : 0;
        bool peer_threat=remote_diver.state!=DAVE_STATE_OFF &&
                         remote_diver.state!=DAVE_STATE_STEALTH && remote_diver.state!=DAVE_STATE_BUBBLE &&
                         remote_diver.state!=DAVE_STATE_SURFACE_OUT;
        if(following() ? peer_threat : dave_threat_active) {
            int dx=leader->x/16-(following() ? remote_diver.x : dave_threat_x16/16);
            int dy=leader->y/16-(following() ? remote_diver.y : dave_threat_y16/16);
            scatter=LV_MAX(scatter,clamp((220-abs(dx)-abs(dy))/2,0,70));
        }
        for(int j=0;j<size-1 && n<SCHOOL_MAX;++j) {
            const school_offset_t *o=&offsets[j];
            fish_t *f=&schoolmates[n];
            school_slot[n]=(leader->kind==2 ? 1 : 8)+j;
            school_owner[n++]=i;
            *f=*leader;
            unsigned phase=leader->kind*37u+j*91u;
            /* Keep neighbours on their own side through a turn. Compress
             * only the outside of the formation near the two tank walls. */
            int room=(o->dx<0 ? leader->x/16 : world_w()-leader->x/16)-24;
            int span=size==7 ? 140 : 86;
            int spread=256+wave(now/27u+leader->kind*43u)/10;
            int dx=o->dx*spread/16+wave(now/(23u+j)+phase)/2;
            f->x+=dx*clamp(room,0,span)/span;
            f->y+=o->dy*16+wave(now/(15u+j)+phase)*5/16;
            if(scatter) {
                /* Fan away from the mouth, then close the gaps as it passes. */
                int side=o->dy<0 ? -1 : 1;
                f->x+=o->dx*scatter/24;
                f->x=clamp(f->x,18*16,(world_w()-18)*16);
                f->y=clamp(f->y+side*scatter*(3+j%3),54*16,(H-52)*16);
            }
            f->z16+=o->dz*16+wave(now/37u+phase)/2;
            f->phase=(leader->phase+phase+wave(now/21u+phase)/10)&255;
            f->pitch3d+=wave(now/17u+phase)/16;
            /* Signed bank tracks the leader's angular velocity. The outer
             * swimmers turn a fraction later, even after a dropped packet. */
            f->yaw=(leader->yaw-leader->roll3d*(j+2)/9+1024)&1023;
            f->draw_dir=(f->yaw>256 && f->yaw<768) ? -1 : 1;
        }
    }
    return fish_count+n;
}

int aquarium_school_stats(int *neon,int *zebra)
{
    int live=0;
    *neon=*zebra=0;
    if(!root) return 0;
    int count=place_schoolmates();
    for(int i=0;i<count;++i) {
        const fish_t *f=swimmer(i);
        if(swimmer_hidden(i)) continue;
        ++live;
        if(f->kind==2) ++*neon;
        if(f->kind==15) ++*zebra;
    }
    return live;
}

static bool reachable_prey(int i);
static bool behind_foreground(const fish_t *f,uint8_t layer);
static dave_fish_view_t dview[SWIMMER_MAX];

/* Both passes use the same stable member indices. Only the simulation
 * samples the two banks' visibility masks. */
static int diver_school(bool simulate)
{
    int count=place_schoolmates();
    for(int i=0;i<count;++i) {
        const fish_t *f=swimmer(i);
        dview[i]=(dave_fish_view_t){
            .x16=f->x, .y16=f->y, .z16=f->z16, .vx=f->vx, .vy=f->vy,
            .size=f->size, .kind=f->kind, .cave_idx=f->cave_idx,
            .eaten=swimmer_hidden(i), .blocked=simulate && f->cave_idx<0 && !reachable_prey(i),
            .sleeping=f->sleep_ms!=0, .shocked=f->shock_ms!=0,
            .puffed=f->kind==PUFFER_ART && f->reaction>0,
            .alerted=f->alert_ms>0, .evade_mode=f->evade_mode
        };
        /* Check the whole rise against the same bank's foreground grid.
         * The animation must not carry a fish through a leaf or cave lip. */
        if(simulate && f->size<=24 && !dview[i].eaten && !dview[i].blocked) {
            int x=f->x/16, y=f->y/16;
            dview[i].bubble_blocked=y<72+DAVE_BUBBLE_LIFT ||
                (scene_is_3d && behind_foreground(f,scene_occ_at_box(x,y-DAVE_BUBBLE_LIFT/2,
                                                                     8,DAVE_BUBBLE_LIFT/2+4)));
        }
    }
    return count;
}

#include "aquarium_mermaid.inc"

static int prepare_display_school(int count,int *lift)
{
    int rising=-1;
    *lift=0;
    /* A follower has no independent persistent fish_t. Only move its
     * render copy to the cable, never the leader and the rest of the school. */
    if(aquarium_dave_visible()) {
        aquarium_sync_diver_t pose;
        if(following()) pose=remote_diver;
        else aquarium_dave_snapshot(&pose);
        int hooked=(int)pose.target-1;
        if(pose.state==DAVE_STATE_BUBBLE && hooked>=0 && hooked<count) {
            rising=hooked;
            *lift=aquarium_dave_bubble_lift(pose.elapsed)*16;
        }
        if(pose.state==DAVE_STATE_TUG && hooked>=fish_count && hooked<count) {
            fish_t *member=&schoolmates[hooked-fish_count];
            member->x=pose.px*16;
            member->y=pose.py*16;
            member->phase=(member->phase+pose.elapsed/3)&255;
        }
    }
    return rising;
}

static void draw_live(void)
{
    if (scene_is_3d && histories[1].data)
        select_surface(history==histories ? &histories[1] : histories);
#ifdef CONFIG_AQUARIUM
    flush_all=history->fresh;
    history->fresh=false;
    uint32_t render_start=get_system_us();
    for(int y=0;y<H;++y) { flush_x0[y]=W; flush_x1[y]=0; }
#endif
    rest_y0=H; rest_y1=-1;
    if(painted_backdrop) for(int y=0;y<H;++y) { rest_x0[y]=W; rest_x1[y]=0; }
    restore();
    if (painted_backdrop) draw_painted_motion();
    else {
        water();
        plants();
    }
#ifdef CONFIG_AQUARIUM
    uint32_t actors_start=get_system_us();
#endif
    draw_clam();
    draw_crab();
    const int offset=view_x();
    if(luring) {
        int r=24+wave(clock_ms/9)*5/256,x=lure_x-offset;
        mark(x-r,lure_y-r,x+r,lure_y+r);
        ring(x,lure_y,r,0xa8fff1,23);
        ring(x,lure_y,r-6,0xe4fff5,11);
    }
    uint8_t fish_order[SWIMMER_MAX];
    uint32_t visible=shark.active ? 1u<<AQUARIUM_3D_SHARK_SLOT : 0;
    int order_n=0;
    const int count=place_schoolmates();
    int lift, rising=prepare_display_school(count,&lift);
    for (int i=0;i<count;++i) {
        const fish_t *f=swimmer(i);
        if(swimmer_hidden(i)) continue;
        int x=f->x-offset*16;
        if(x>=-160*16 && x<=(W+160)*16) {
            fish_order[order_n++]=i;
            visible|=1u<<f->kind;
        }
    }
    aquarium_3d_visible_species(visible);
    for (int a=1;a<order_n;++a) {
        int key=fish_order[a];
        int b=a-1;
        while(b>=0 && swimmer(fish_order[b])->z16<swimmer(key)->z16) {
            fish_order[b+1]=fish_order[b];
            --b;
        }
        fish_order[b+1]=key;
    }
    const int z_front_16=(scene_is_3d && scene_portal_count) ? (int)scene_portals[0].z_front*16 : 32767;
    const int z_mid_16=(scene_is_3d && scene_has_mid) ? (int)scene_z_mid*16 : z_front_16;
    static rect_t deep_rects[SWIMMER_MAX], mid_rects[SWIMMER_MAX + 1];
    int deep_n=0, mid_n=0, k=0;
    /* Draw distant approaches and retreats behind the swimmers and scenery. */
    bool distant=shark.active && shark.depth>24;
    if(distant) {
        draw_shark();
        int sx=shark.x/16-offset, sy=shark.y/16;
        if(scene_is_3d && sx>=-190 && sx<=W+190)
            composite_scene_fg((rect_t){LV_MAX(0,sx-190),LV_MAX(0,sy-100),
                                        LV_MIN(W-1,sx+190),LV_MIN(H-1,sy+100)},1u);
    }
    /* Plane 0: Deep fish (inside dark caves / behind distant midground reefs) -> L1 + L2 composite */
    for (;k<order_n && swimmer(fish_order[k])->z16>z_mid_16;++k) {
        fish_t local=*swimmer(fish_order[k]);
        if(fish_order[k]==rising) local.y-=lift;
        local.x-=offset*16;
        rect_t dr=draw_fish(&local,fish_order[k]>=fish_count);
        if(dr.x0<=dr.x1 && dr.y0<=dr.y1 && deep_n<SWIMMER_MAX) deep_rects[deep_n++]=dr;
    }
    for (int r=0;r<deep_n;++r) composite_scene_fg(deep_rects[r],1u);
    const bool show_dave=aquarium_dave_visible();
    if(show_dave && following()) aquarium_dave_render_peer(&remote_diver);
    /* Plane 1: Mid-tank fish + Diver Dave (in front of distant reefs, behind front stone arch/corals) -> L2 composite */
    if (scene_is_3d && scene_has_mid) {
        for (;k<order_n && swimmer(fish_order[k])->z16>z_front_16;++k) {
            fish_t local=*swimmer(fish_order[k]);
            if(fish_order[k]==rising) local.y-=lift;
            local.x-=offset*16;
            rect_t dr=draw_fish(&local,fish_order[k]>=fish_count);
            if(dr.x0<=dr.x1 && dr.y0<=dr.y1 && mid_n<SWIMMER_MAX) mid_rects[mid_n++]=dr;
        }
        if (show_dave) {
            int dx0=1, dy0=1, dx1=0, dy1=0;
            aquarium_dave_draw_body(frame, W, H, offset, mark, &dx0, &dy0, &dx1, &dy1);
            if (dx0<=dx1 && dy0<=dy1 && mid_n<SWIMMER_MAX+1) {
                mid_rects[mid_n++]=(rect_t){dx0,dy0,dx1,dy1};
            }
        }
        for (int r=0;r<mid_n;++r) composite_scene_fg(mid_rects[r],2u);
    } else if (show_dave) {
        int dx0=1, dy0=1, dx1=0, dy1=0;
        aquarium_dave_draw_body(frame, W, H, offset, mark, &dx0, &dy0, &dx1, &dy1);
        if (scene_is_3d && dx0<=dx1 && dy0<=dy1) {
            composite_scene_fg((rect_t){dx0,dy0,dx1,dy1}, 1u);
        }
    }
    if(mermaid.dir) draw_mermaid(offset);
    /* Plane 2: Front-glass fish (cleanly in front of entire aquascape) */
    for (;k<order_n;++k) {
        fish_t local=*swimmer(fish_order[k]);
        if(fish_order[k]==rising) local.y-=lift;
        local.x-=offset*16;
        (void)draw_fish(&local,fish_order[k]>=fish_count);
    }
    if(!distant) draw_shark();
    draw_shark_bone();
    if (show_dave) {
        int fn=diver_school(false);
        aquarium_dave_draw_fx(frame, W, H, offset, mark, dview, fn);
        if(following()) aquarium_dave_render_peer(NULL);
    }
    draw_eco_fx();
    for (int i=0;i<BUBBLE_N;++i) if (bubbles[i].age) {
        int x=bubbles[i].x/16-(i<AMBIENT_N ? 0 : offset),y=bubbles[i].y/16,r=2+i%5;
        mark(x-r,y-r,x+r,y+r);
        solid(x,y,r,r,0x9cd9e7,5);
        ring(x,y,r,0xcaf4f2,15);
        dot(x-r/2,y-r/2,rgb(0xffffff),26);
    }
    for (int i=0;i<FOOD_N;++i) if (food[i].age) {
        int x=food[i].x/16-offset,y=food[i].y/16;
        mark(x-3,y-3,x+3,y+3);
        ellipse(x,y,3,3,rgb(0xaf602d),rgb(0xffdf81),32);
    }
    for (int i=0;i<RIPPLE_N;++i) if (ripples[i].age) {
        ripple_t q=ripples[i];
        q.x-=offset;
        int r=8+(660-q.age)*(q.scare ? 152 : 70)/660;
        mark(q.x-r,q.y-r,q.x+r,q.y+r);
        ring(q.x,q.y,r,q.scare ? 0xffe7b3 : 0xc9fffa,(unsigned)q.age/27);
        if (q.scare) ring(q.x,q.y,r-5,0xffefcb,(unsigned)q.age/38);
    }
#ifdef CONFIG_AQUARIUM
    uint32_t flush_start=get_system_us();
    flush_frame();
    last_frame_direct=false;
    last_rot_us=last_swap_us=0;
    bool previous_ok=drain_presenter();
    confirmed_at_submit=fb_lcd_aquarium_confirmed();
    if (previous_ok && boot_first_frame_done && painted_backdrop && drawer_offset==0 && species_offset==0 && !drawer_open && !managing_fish &&
        !toast_until && !thought_until && !lv_port_disp_has_dirty(lv_display_get_default()) &&
        fb_lcd_boot_frame_scanned()) {
        uint32_t present_start=get_system_us();
        if (present_frame()) {
            water_us+=actors_start-render_start;
            actors_us+=flush_start-actors_start;
            flush_us+=present_start-flush_start;
            direct_active=last_frame_direct=true;
            return;
        }
    }
    direct_active=false;
#endif
    lv_obj_invalidate(image);
}

static void bubble_at(int x,int y)
{
    for (int i=AMBIENT_N;i<BUBBLE_N;++i) if (!bubbles[i].age) {
        bubbles[i]=(particle_t){x,y,1100,18+(int)random_below(15)};
        return;
    }
}

static void ripple_at(int x,int y,int scare)
{
    int slot=0;
    for (int i=1;i<RIPPLE_N;++i) if (ripples[i].age < ripples[slot].age) slot=i;
    ripples[slot]=(ripple_t){x,y,660,scare};
}

enum { PELLET_LIFETIME_MS=8500, FRESH_FOOD_MS=4000 };

static void feed_world(int x,int y)
{
    if (!root) return;
    x=clamp(x,20,world_w()-21); y=clamp(y,48,H-85);
    int added=0;
    for (int i=0;i<FOOD_N && added<6;++i) if (!food[i].age) {
        /* Spread the six pellets in a small fan, keeping one pair near the tap. */
        int offset=(added/2*2+1)*14;
        int px=clamp(x+(added%2 ? offset : -offset)+(int)random_below(13)-6,12,world_w()-13);
        int py=y+(int)random_below(15)-7;
        food[i]=(particle_t){px*16,py*16,PELLET_LIFETIME_MS,7+(int)random_below(6)};
        ++added;
    }
    if(added && shark.active && !shark.exiting && shark.mode!=HUNT_DODGE) {
        shark.mode=HUNT_BAIT;
        shark.timer=2300;
        shark.aim_x=x; shark.aim_y=y;
        shark.jaw=0;
    }
    ripple_at(x,y,0);
    play_sfx(AQUARIUM_SFX_SPLASH);
}

void aquarium_feed_at(int x,int y)
{
    if(!root) return;
    if(following()) {
        x=clamp(x,0,W-1)+view_x(); y=clamp(y,0,H-1);
        aquarium_link_send_event(AQUARIUM_EVT_FEED,0,x,y);
        ripple_at(x,y,0);
    } else feed_world(clamp(x,20,W-21),y);
}

static void scare_world(int x,int y)
{
    if (!root) return;
    x=clamp(x,0,world_w()-1); y=clamp(y,0,H-1);
    ripple_at(x,y,1);
    play_sfx(AQUARIUM_SFX_SCARE);
    for (int i=0;i<active_fish_n();++i) {
        fish_t *f=&fish[i];
        if(f->eaten_ms) continue;
        int dx=f->x/16-x,dy=f->y/16-y,dist=abs(dx)+abs(dy);
        if (dist>270) continue;
        if (!dist) { dx=f->dir; dist=1; }
        f->vx=dx*116/dist;
        f->vy=dy*76/dist;
        f->burst=660;
        bubble_at(f->x,f->y);
    }
}

void aquarium_scare_at(int x,int y)
{
    if(!root) return;
    if(following()) {
        x=clamp(x,0,W-1)+view_x(); y=clamp(y,0,H-1);
        aquarium_link_send_event(AQUARIUM_EVT_SCARE,0,x,y);
        ripple_at(x,y,1);
    } else scare_world(x,y);
}

static void toast_show(const char *text,unsigned duration)
{
    /* Keep the surface clear while the diver crosses the waterline. */
    dave_state_t motion = aquarium_dave_get_state();
    bool crossing = motion == DAVE_STATE_DIVE_IN || motion == DAVE_STATE_SURFACE_OUT;
    lv_obj_set_y(toast, crossing ? H-52 : 16);
    lv_label_set_text(toast,text);
    lv_obj_remove_flag(toast,LV_OBJ_FLAG_HIDDEN);
    toast_until=clock_ms+duration;
}

static void set_lure_world(int x,int y,bool active)
{
    if(!root) return;
    if(!active || !luring) lure_ms=0;
    luring=active;
    lure_x=clamp(x,0,world_w()-1); lure_y=clamp(y,0,H-1);
}

void aquarium_set_lure(int x,int y,bool active)
{
    if(!root) return;
    if(following()) {
        if(active || remote_lure) aquarium_link_send_event(AQUARIUM_EVT_LURE,active,
                                                           clamp(x,0,W-1)+view_x(),clamp(y,0,H-1));
        remote_lure=active;
    } else {
        remote_lure=false;
        set_lure_world(clamp(x,0,W-1),y,active);
    }
}

static void track_thought(void)
{
    if(!thought_until) return;
    if((int32_t)(clock_ms-thought_until)>=0) {
        thought_until=0;
        lv_obj_add_flag(thought,LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int x=crab_x/16, y=seabed(x), offset=aquarium_benthic_art_ready() ? 78 : 57;
    x-=view_x();
    if(linked && (x<0 || x>=W)) { lv_obj_add_flag(thought,LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(thought,LV_OBJ_FLAG_HIDDEN);
    int left=clamp(x-144,12,W-300);
    int top=clamp(y-offset,48,H-98);
    if(toast_until && left<(W+240)/2+8 && left+288>(W-240)/2-8 && top<100) top=100;
    lv_obj_set_pos(thought,left,top);
}

/* Evaluate the exact painted mask once per local tap. The occupancy grid
 * is conservative and would block taps next to an arch or a transparent edge. */
static uint8_t foreground_at(int x,int y)
{
    if(!scene_is_3d || !scene_fg_rle || (unsigned)x>=W || (unsigned)y>=H) return 0;
    if(mirror_backdrop()) x=W-1-x;
    uint32_t off=rd_u32le(scene_fg_rle+y*4);
    if(off>=scene_fg_rle_bytes-H*4u) return 0;
    const uint8_t *p=scene_fg_rle+H*4+off, *end=scene_fg_rle+scene_fg_rle_bytes;
    uint8_t layer=0;
    while(end-p>=5 && *p>=1 && *p<=4) {
        int cmd=*p++, start=rd_u16le(p), len=rd_u16le(p+2);
        p+=4;
        bool alpha=!(cmd&1);
        if(!len || start+len>W || (alpha && end-p<len)) break;
        if(x>=start && x<start+len && (!alpha || p[x-start]>=32)) {
            if(cmd<=2) return 2;
            layer=1;
        }
        if(alpha) p+=len;
    }
    return layer;
}

static bool behind_foreground(const fish_t *f,uint8_t layer)
{
    if(!layer) return false;
    int z_limit=layer==2 || !scene_has_mid ? scene_portals[0].z_front : scene_z_mid;
    return f->z16>z_limit*16;
}

static int selected_swimmer;
static int creature_at(int x,int y)
{
    selected_swimmer=-1;
    uint8_t layer=foreground_at(x-view_x(),y);
    int id=-1,best=1000;
    const int count=place_schoolmates();
    int lift, rising=prepare_display_school(count,&lift);
    for(int i=0;i<count;++i) {
        const fish_t *f=swimmer(i);
        if(swimmer_hidden(i) || behind_foreground(f,layer)) continue;
        fish_t raised;
        if(i==rising) { raised=*f; raised.y-=lift; f=&raised; }
        const fish_pose_t pose=fish_pose(f);
        int cx=pose.x, cy=pose.y;
        bool measured=aquarium_3d_ready() && body_px[f->kind][0];
        if(!measured && pose.art) {
            cx+=pose.draw_dir*(pose.w/2-pose.art->anchor_x*pose.w/pose.art->width);
            cy+=pose.h/2-pose.art->anchor_y*pose.h/pose.art->height;
        }
        int dx=abs(x-cx),dy=abs(y-cy);
        int rx=measured ? fish_occ_half_w(f)+6 : LV_MAX(pose.w,24)/2+10;
        int ry=measured ? fish_occ_half_h(f)+6 : pose.h/2+10+abs(pose.wag)+abs(pose.pitch)/2;
        rx=LV_MAX(rx,22); ry=LV_MAX(ry,22);
        if(dx>rx || dy>ry) continue;
        dx=dx*32/rx; dy=dy*32/ry;
        int d=dx*dx+dy*dy;
        if(d<best) { selected_swimmer=i; id=i<fish_count ? i : school_owner[i-fish_count]; best=d; }
    }
    int crab_cy=seabed(crab_x/16), crab_radius=36;
    if(aquarium_benthic_art_ready()) { crab_cy-=20; crab_radius=46; }
    if(id<0 && abs(x-crab_x/16)+abs(y-crab_cy)<crab_radius) id=CRAB_ID;
    return id;
}

static void show_crab_thought(void)
{
    lv_label_set_text(thought,font ? "红蟹 · 我只负责横着走" : "Crab: sideways only");
    thought_until=clock_ms+2600;
    track_thought();
}

static void hide_crab_thought(void)
{
    if(!thought_until) return;
    thought_until=0;
    lv_obj_add_flag(thought,LV_OBJ_FLAG_HIDDEN);
}

static void reaction_bubbles(int id)
{
    int x=id==CRAB_ID ? crab_x : fish[id].x;
    int y=id==CRAB_ID ? seabed(x/16)*16 : fish[id].y;
    if(id==CRAB_ID) {
        bubble_at(x-32,y); bubble_at(x+32,y-70);
        return;
    }
    const fish_t *f=&fish[id];
    switch(f->kind) {
    case 0: /* Orange Koi: joyful 5-bubble arc trail behind tail */
        for(int i=0;i<5;++i) bubble_at(x-f->dir*(18+i*16)*16,y-(i%3)*12*16);
        break;
    case 5:   /* Teal Reef: ring of sparkling loop bubbles */
    case 24:  /* Rainbow Wrasse: spiral loop bubble ring */
        for(int i=0;i<6;++i) {
            unsigned a=(unsigned)i*42u;
            bubble_at(x+wave(a+64)*30*16/256,y+wave(a)*22*16/256);
        }
        break;
    case PUFFER_ART:
    case 17: /* Pearl Gourami: stepped vertical pearl bubble chain */
        for(int i=0;i<5;++i) bubble_at(x+f->dir*(14*16)+(i-2)*45,y-i*38);
        break;
    case 7: /* Clownfish: cute 3 stepped greeting bubbles above mouth */
        bubble_at(x+f->dir*22*16,y-14*16);
        bubble_at(x+f->dir*14*16,y-28*16);
        bubble_at(x+f->dir*28*16,y-6*16);
        break;
    case 12: /* Seahorse: delicate vertical crown of 4 tiny bubbles */
        for(int i=0;i<4;++i) bubble_at(x+(i%2 ? 5*16 : -5*16),y-(10+i*10)*16);
        break;
    case 18: /* Redtail Black Shark: sharp brake spray bubbles */
        for(int i=0;i<4;++i) bubble_at(x+f->dir*(16+i*10)*16,y+(i-1)*10*16);
        break;
    case 22: /* Stingray: twin wingtip vortex bubbles */
        bubble_at(x-28*16,y+10*16); bubble_at(x+28*16,y+10*16);
        bubble_at(x-16*16,y+18*16); bubble_at(x+16*16,y+18*16);
        break;
    case 28: /* Flying Fish: surface-bound slipstream trail */
        for(int i=0;i<4;++i) bubble_at(x-f->dir*(14+i*14)*16,y+i*8*16);
        break;
    case 19: /* Glass Catfish: serene single micro-bubble */
        bubble_at(x+f->dir*10*16,y-8*16);
        break;
    default:
        bubble_at(x-32,y); bubble_at(x+32,y-70);
        break;
    }
}

static void react_school_contagion(int id,int kind,int radius_px,int react_ms)
{
    const fish_t *src=&fish[id];
    for(int j=0;j<active_fish_n();++j) if(j!=id && fish[j].kind==kind && !fish[j].eaten_ms) {
        int d=abs(fish[j].x-src->x)+abs(fish[j].y-src->y);
        if(d<radius_px*16 && !fish[j].reaction) {
            fish[j].reaction=react_ms;
            fish[j].pause_ms=0;
            if(kind==15) {
                fish[j].turn_cd_ms=0;
                start_turn(&fish[j],-fish[j].dir);
                fish[j].vx=fish[j].dir*56;
                fish[j].vy=-22;
            } else {
                fish[j].vx=fish[j].dir*LV_MAX(44,fish[j].speed+20);
                fish[j].vy=-18;
            }
        }
    }
}

static void react_intimidate_neighbors(int id,int radius_px)
{
    const fish_t *src=&fish[id];
    for(int j=0;j<active_fish_n();++j) if(j!=id && !fish[j].eaten_ms && !fish[j].reaction) {
        if(fish[j].size>=src->size+4) continue;
        int dx=fish[j].x-src->x, dy=fish[j].y-src->y;
        if(abs(dx)+abs(dy)<radius_px*16) {
            int away=(dx>=0) ? 1 : -1;
            fish[j].pause_ms=0;
            fish[j].burst=420;
            if(fish[j].dir!=away) start_turn(&fish[j],away);
            fish[j].vx=away*LV_MAX(40,fish[j].speed+16);
            fish[j].vy=(dy<0) ? -14 : 10;
            bubble_at(fish[j].x,fish[j].y);
        }
    }
}

static void lose_prey(void);
static bool hunting_fish(void)
{
    return shark.active && !shark.exiting &&
        (shark.mode==HUNT_TRACK || shark.mode==HUNT_WINDUP || shark.mode==HUNT_DASH);
}

static bool tap_creature(int id)
{
    if(id<0) return false;
    aquarium_sfx_t sound=AQUARIUM_SFX_BUBBLE;
    if(id!=CRAB_ID) {
        fish_t *f=&fish[id];
        if(hunting_fish() && f->individual==shark.prey_owner) {
            /* A tap interrupts the lock and gives the selected fish a head start. */
            lose_prey();
            shark.jaw=0;
            f->burst=550;
            f->vx=f->x>shark.x ? 100 : -100;
            f->vy=f->y>H*8 ? -76 : 76;
            f->pause_ms=0;
            ++f->touch_seq;
            reaction_bubbles(id);
            play_sfx(AQUARIUM_SFX_SPLASH);
            return true;
        }
        if(aquarium_dave_is_active()) aquarium_dave_order_fish(id);
        uint16_t *bond=&fish_bonds[f->individual];
        if(id==departing_fish) {
            start_turn(f,-f->dir);
            f->vx=f->dir*f->speed;
            departing_fish=-1;
            next_rotation=clock_ms+ROTATION_MS;
        }
        if(*bond<UINT16_MAX) ++*bond;
        f->bond=*bond;
        ++f->touch_seq;
        if(f->kind==PUFFER_ART) sound=AQUARIUM_SFX_PUFFER;
        else if(f->kind==0 || f->kind==8 || f->kind==18 || f->kind==28) sound=AQUARIUM_SFX_SPLASH;
        f->reaction=f->kind==PUFFER_ART ? PUFF_MS : REACTION_MS;
        f->pause_ms=0;
        f->spin_rem=0;
        f->phase=(f->phase+42)&255;
        switch(f->kind) {
        case 0: /* Orange Koi: leaping joyful surge + surface ripple */
            f->vx=f->dir*LV_MAX(50,f->speed*2+12);
            f->vy=-24;
            f->vz=-12;
            ripple_at(f->x/16,LV_MAX(76,f->y/16-24),0);
            break;
        case 1: /* Pink Koi: genuine 3D shy turn & retreat into deeper water */
            f->turn_cd_ms=0;
            start_turn(f,-f->dir);
            f->turn_arc=(f->z16>40*16) ? 1 : -1;
            f->vz=28;
            break;
        case 2: /* Neon Tetra: electric cyan flash + dart + school contagion */
            f->vx=f->dir*LV_MAX(56,f->speed*2+16);
            f->vy=-30;
            f->vz=-14;
            react_school_contagion(id,2,380,1500);
            break;
        case 3: /* Yellow Tang: proud halt & tall dorsal/anal fin flare + small-fish nudge */
            f->vx/=4;
            f->vy=-14;
            f->vz=-18;
            react_intimidate_neighbors(id,145);
            break;
        case 4: /* Striped Angelfish: regal stop & polite bow salute */
            f->vx/=4;
            f->vy=0;
            f->vz=-20;
            break;
        case 5: /* Teal Reef: acrobatic 360-degree 3D loop */
            f->turn_ms=0;
            f->spin_rem=1024;
            f->vy=-20;
            f->vz=-24;
            break;
        case PUFFER_ART: /* Pufferfish: puff up & stare right at viewer */
            f->vx/=4;
            f->vy=-6;
            f->vz=-28;
            break;
        case 7: /* Clownfish: swim up to front glass & playful head-tilt double nod */
            f->vx/=3;
            f->vy=-8;
            f->vz=-36;
            break;
        case 8: /* Blue Tang: brief coiled wind-up then explosive S-curve dash */
            f->vx=f->dir*6;
            f->vy=-6;
            f->vz=-16;
            break;
        case 9: /* Betta: graceful halt & dramatic side-bank silk fan showcase */
            f->vx/=4;
            f->vy=-8;
            f->vz=-28;
            break;
        case 11: /* Lionfish: dramatic plume bloom + territorial intimidate */
            f->vx/=4;
            f->vy=-6;
            f->vz=-28;
            react_intimidate_neighbors(id,190);
            break;
        case 14: /* Butterflyfish: snappy 180 tail-flash turnaround exposing eye-spot */
            f->turn_cd_ms=0;
            start_turn(f,-f->dir);
            f->vx/=3;
            f->vy=-8;
            f->vz=-22;
            break;
        case 25: /* Flame Angelfish: spiraling upward fiery flare */
            f->vx/=3;
            f->vy=-18;
            f->vz=-24;
            break;
        case 10: /* Guppy: joyful double-hop tail flutter */
            f->vx=f->dir*LV_MAX(44,f->speed*3/2+12);
            f->vy=-20;
            f->vz=-20;
            break;
        case 12: /* Seahorse: buoyant vertical spiral curl */
            f->vx/=4;
            f->vy=-22;
            f->vz=-26;
            break;
        case 17: /* Pearl Gourami: deliberate pause + upward pearl bubble stream */
            f->vx/=4;
            f->vy=-14;
            f->vz=-24;
            break;
        case 13: /* Boxfish: zoom to front glass & triple nod */
        case 26: /* Ocean Sunfish: buoyant roly-poly rocking close to glass */
            f->vx/=4;
            f->vy=-4;
            f->vz=-32;
            break;
        case 15: /* Zebra Danio: 3-beat lightning zigzag reversal + school contagion */
            f->turn_cd_ms=0;
            start_turn(f,-f->dir);
            f->vx=f->dir*64;
            f->vy=-28;
            f->vz=-14;
            react_school_contagion(id,15,340,1300);
            break;
        case 16: /* Mudskipper: springy vertical hop off sand & curious peek */
            f->vx/=4;
            f->vy=-38;
            f->vz=-30;
            break;
        case 18: /* Redtail Black Shark: dramatic reverse power-slide brake + intimidate */
            f->vx=-f->dir*26;
            f->vy=-12;
            f->vz=-20;
            ripple_at(f->x/16,f->y/16,0);
            react_intimidate_neighbors(id,175);
            break;
        case 19: /* Glass Catfish: translucent bioluminescent ethereal glide */
            f->vx/=3;
            f->vy=-6;
            f->vz=-26;
            break;
        case 21: /* Sole: stir up sand hop then flatten into seabed camouflage */
            f->vx=f->dir*LV_MAX(32,f->speed*2+6);
            f->vy=-30;
            f->vz=-16;
            break;
        case 22: /* Blue-spotted Stingray: brief coil then soaring wing-lift takeoff */
            f->vx=f->dir*LV_MAX(44,f->speed*2+4);
            f->vy=-36;
            f->vz=-28;
            break;
        case 23: /* Parrotfish: steep nose-down double sand peck */
            f->vx/=3;
            f->vy=30;
            f->vz=-22;
            break;
        case 24: /* Rainbow Wrasse: full 360 corkscrew barrel-roll dive loop */
            f->turn_ms=0;
            f->spin_rem=1024;
            f->vy=22;
            f->vz=-26;
            break;
        case 27: /* Silver Pomfret: high-angle silver bank flash + school sync */
            f->vx=f->dir*LV_MAX(50,f->speed*3/2+14);
            f->vy=-22;
            f->vz=-24;
            react_school_contagion(id,27,360,1250);
            break;
        case 28: /* Flying Fish: steep climb to surface + wide-wing skim glide */
            f->vx=f->dir*LV_MAX(68,f->speed*3/2+20);
            f->vy=-42;
            f->vz=-18;
            ripple_at(f->x/16,78,0);
            break;
        case 29: /* Silver Arowana: regal serpentine dragon sweep closer to glass */
            f->vx=f->dir*LV_MAX(50,f->speed*2);
            f->vy=-14;
            f->vz=-24;
            break;
        default:
            f->vz=-28;
            break;
        }
    }
    add_affinity(1);
    reaction_bubbles(id);
    play_sfx(sound);
    if(id==CRAB_ID) show_crab_thought();
    else hide_crab_thought();
    return true;
}

static bool divert_shark(int x,int y)
{
    if(!shark.active || shark.exiting) return false;
    int dx=x-shark.x/16, dy=y-shark.y/16;
    int width=(large_shark() ? 128 : 96)-shark.depth/3;
    if(shark.turn_ms) width=85;
    if(abs(dx)>width || abs(dy)>60 || dx*dx*3600+dy*dy*width*width>width*width*3600) return false;
    if(shark.depth>24 && (x>=AQUARIUM_RIGHT_VIEW_X && !following() ?
        scene_occ_at_box(x,y,0,0) : foreground_at(x-view_x(),y))) return false;
    if(following()) {
        aquarium_link_send_event(AQUARIUM_EVT_SHARK_TAP,0,x,y);
        return true;
    }
    shark.mode=HUNT_DODGE;
    shark.timer=1250;
    shark.aim_x=shark.dir>0 ? -1 : 1;
    shark.aim_y=shark.y/16<190 ? 305 : 105;
    shark.jaw=0;
    ripple_at(x,y,1);
    play_sfx(AQUARIUM_SFX_SPLASH);
    for(int i=0;i<4;++i) bubble_at((x+i*6-9)*16,(y+i*4)*16);
    return true;
}

bool aquarium_tap_creature(int x,int y)
{
    if(!root || (unsigned)x>=W || (unsigned)y>=H) return false;
    x+=view_x();
    if(divert_shark(x,y)) return true;
    int id=creature_at(x,y);
    bool front=selected_swimmer>=0 && (!scene_portal_count ||
        swimmer(selected_swimmer)->z16<=scene_portals[0].z_front*16);
    if(mermaid.dir && mermaid_art_data && !front && mermaid_hit(x,y) &&
       foreground_at(x-view_x(),y)<(scene_has_mid ? 2 : 1)) {
        mermaid_action(MERMAID_SING,x);
        return true;
    }
    if(mermaid.dir && mermaid_art_data && y<90) {
        mermaid_action(MERMAID_GUIDE,x);
        return true;
    }
    if(id<0) return false;
    if(following()) {
        unsigned target=AQUARIUM_TAP_CRAB;
        if(id!=CRAB_ID) {
            hide_crab_thought();
            unsigned individual=fish[id].individual;
            target=individual+1u+(individual>=AQUARIUM_INDIVIDUAL_COUNT);
        }
        aquarium_link_send_event(AQUARIUM_EVT_TAP,aquarium_link_has_species() ? target : 0,x,y);
        return true;
    }
    if(selected_swimmer>=0 && aquarium_dave_is_active() && !hunting_fish()) {
        aquarium_dave_order_fish(selected_swimmer);
        return true;
    }
    return tap_creature(id);
}

bool aquarium_is_muted(void) { return aquarium_sound_is_muted(); }
void aquarium_set_muted(bool off)
{
    if(!root || off==aquarium_is_muted()) return;
    aquarium_sound_set_muted(off); refresh_mute(); state_change();
}
void aquarium_toggle_mute(void) { aquarium_set_muted(!aquarium_is_muted()); }
void aquarium_get_v2_stats(int *level,int *bond,bool *puffed,bool *visible,const char **text)
{
    if(level) *level=growth();
    if(bond) *bond=(int)affinity;
    if(puffed) {
        *puffed=false;
        if(root) for(int i=0;i<active_fish_n();++i)
            if(fish[i].kind==PUFFER_ART && fish[i].reaction) *puffed=true;
    }
    if(visible) *visible=root && thought_until!=0;
    if(text) *text=root && thought_until ? lv_label_get_text(thought) : NULL;
}

static void poll_clam_bubbles(int previous_phase,bool initial_snapshot)
{
    /* A snapshot can rewind prediction across the emission threshold. Re-arm
     * only at a new cycle, not when jitter moves the phase back a few ms. */
    if(initial_snapshot || (previous_phase>=CLAM_WINDOW_MS && clam_ms<CLAM_WINDOW_MS)) clam_bubbled=false;
    if(clam_ms<CLAM_BUBBLE_MS) return;
    if(initial_snapshot) { clam_bubbled=true; return; }
    if(clam_ms<CLAM_WINDOW_MS && !clam_bubbled) {
        int cx=clam_world_x(), y=seabed(cx);
        clam_bubbled=true;
        for(int i=0;i<3;++i) bubble_at((cx-6+i*6)*16,(y-12-i*4)*16);
    }
}

#ifndef CONFIG_AQUARIUM
void aquarium_test_place_fish(int slot,int x,int y,int dir)
{
    fish_t *f=&fish[slot];
    f->x=x*16; f->y=y*16;
    f->dir=f->draw_dir=dir;
    f->yaw=f->yaw_target=dir>0 ? 0 : 512;
    f->z16=0; f->vz=0; f->pitch3d=0; f->roll3d=0; f->spin_rem=0;
    f->vx=dir*f->speed; f->vy=0;
    f->turn_ms=f->pause_ms=0;
}
bool aquarium_test_center_hidden(int slot)
{
    const fish_t *f=&fish[slot];
    fish_pose_t pose=fish_pose(f);
    return behind_foreground(f,foreground_at(pose.x-view_x(),pose.y));
}

void aquarium_test_pose(int slot,int *yaw,int *pitch,int *roll,int *depth)
{
    if(slot<0 || slot>=active_fish_n()) return;
    const fish_t *f=&fish[slot];
    if(yaw) *yaw=f->yaw;
    if(pitch) *pitch=f->pitch3d;
    if(roll) *roll=f->roll3d;
    if(depth) *depth=f->z16/16;
}

void aquarium_test_set_depth(int slot,int z)
{
    fish[slot].z16=z*16;
}

int aquarium_test_fish(int slot,int *x,int *y,int *id,int *bond,bool *reacting)
{
    if(!root || (unsigned)slot>=(unsigned)active_fish_n()) return -1;
    const fish_t *f=&fish[slot];
    fish_pose_t pose=fish_pose(f);
    if(x) *x=pose.x-view_x();
    if(y) *y=pose.y;
    if(id) *id=f->individual;
    if(bond) *bond=f->bond;
    if(reacting) *reacting=f->reaction!=0;
    return f->kind;
}

int aquarium_test_count_bubbles(int screen_x,int radius)
{
    int count=0;
    for(int i=AMBIENT_N;i<BUBBLE_N;++i)
        if(bubbles[i].age && abs(bubbles[i].x/16-view_x()-screen_x)<=radius) ++count;
    return count;
}
#endif

static int kind_for(int individual)
{
    if(individual>=AQUARIUM_INDIVIDUAL_COUNT) return extra_kind[individual-AQUARIUM_INDIVIDUAL_COUNT];
    return individual>=AQUARIUM_SPECIES_ID_LIMIT ? 2 : individual;
}

static bool in_tank(int individual,int count)
{
    for(int i=0;i<count;++i) if(fish[i].individual==individual) return true;
    return false;
}

static int next_individual(int kind)
{
    for(int id=0;id<AQUARIUM_BOND_SLOTS;++id)
        if(kind_for(id)==kind && !in_tank(id,fish_count)) return id;
    int free_id=-1;
    for(int id=AQUARIUM_INDIVIDUAL_COUNT;id<AQUARIUM_BOND_SLOTS;++id) {
        if(in_tank(id,fish_count)) continue;
        if(catalogue_mode && saved_roster_count!=AUTO_ROSTER &&
           memchr(saved_roster,id,(size_t)saved_roster_count)) continue;
        if(free_id<0) free_id=id;
        if(kind_for(id)==UINT8_MAX) { free_id=id; break; }
    }
    if(free_id>=0) {
        extra_kind[free_id-AQUARIUM_INDIVIDUAL_COUNT]=kind;
        fish_bonds[free_id]=0;
    }
    return free_id;
}

static fish_t make_fish(int individual,int x,int y,int dir,int size,int phase)
{
    int kind=kind_for(individual);
    const swim_profile_t *p=&swim_profiles[kind];
    int y0_yaw=dir>0 ? 0 : 512;
    int z_init=-72+((individual*37+phase*13)%168);
    return (fish_t){
        .x=x*16,.y=y*16,.vx=dir*p->speed,.speed=p->speed,.lane=clamp(y,p->lane_min,p->lane_max),.size=size,
        .kind=kind,.dir=dir,.phase=phase,
        .individual=individual,.bond=fish_bonds[individual],.draw_dir=dir,
        .turn_arc=(int8_t)((individual&1) ? 1 : -1),
        .z16=(int16_t)(z_init*16),.vz=0,.yaw=(int16_t)y0_yaw,.yaw_target=(int16_t)y0_yaw,
        .wander_ms=4500u+(unsigned)(phase*193+x*41+individual*607)%6500u,
        .breath_ms=2600u+(unsigned)(phase*109+x*73+individual*311)%5000u,
        .cave_idx=-1,.cave_phase=CAVE_NONE,
        .cave_ms=2600u+(unsigned)(phase*137+individual*733)%7200u
    };
}

#ifndef CONFIG_AQUARIUM
int aquarium_test_schoolmate(int index,int *x,int *y,int *phase)
{
    int count=place_schoolmates()-fish_count;
    if(index<0 || index>=count) return -1;
    const fish_t *f=&schoolmates[index];
    *x=f->x/16; *y=f->y/16; *phase=f->phase;
    return f->kind;
}

void aquarium_test_stock(int slot,int kind,int x,int y)
{
    fish[slot]=make_fish(kind,x,y,1,22,slot*27);
    draw_live();
}
#endif

static int fish_occ_half_w(const fish_t *f)
{
    int base=body_px[f->kind][0] ? body_px[f->kind][0]/2 : LV_MAX(22,f->size*17/10);
    int y10=f->yaw&1023;
    int t=(y10<=256) ? (256-y10) : ((y10<=768) ? (y10-256) : (1280-y10));
    int side=abs(cos256_1024(t-256)); /* 0=front/rear, 256=full broadside */
    int w=base*(128+side)/384;
    int z=f->z16/16;
    int dist=clamp(420+z,280,600);
    return clamp((w*420)/dist,14,88);
}

static int fish_occ_half_h(const fish_t *f)
{
    int h=body_px[f->kind][1] ? body_px[f->kind][1]/2 : (f->kind==4) ? (f->size*17/10) : (f->size*11/10);
    int z=f->z16/16;
    int dist=clamp(420+z,280,600);
    return clamp((h*420)/dist,12,64);
}

/* Stable depth-plane role per fish in 3D cave scenes:
 * 0 = Front Glass (in front of arch & coral), 1 = Mid Arch (behind front pillars, in front of inner tunnel/far reefs),
 * 2 = Deep Valley (behind distant midground reefs). */
static int fish_depth_role(const fish_t *f)
{
    if(!scene_is_3d || !scene_portal_count) return 0;
    if(catalogue_mode && f->x>=W*16 && !other_bank_ready) return 0;
    if(f->kind==6 || f->kind==7) return 0; /* Puffer & Clownfish love foreground interaction (unless diving into grotto) */
    int m=f->individual%5;
    if(m==0 || m==1) return 0;
    if(scene_has_mid && m==4) return 2;
    return 1;
}

static void reset_fish_caves(bool seed_immediate)
{
    const int base_x=view_x();
    for(int i=0;i<active_fish_n();++i) {
        fish_t *f=&fish[i];
        f->cave_idx=-1;
        f->cave_phase=CAVE_NONE;
        f->cave_ms=2600u+(unsigned)((i*1657+clock_ms)%7200u);
        if(scene_is_3d && scene_portal_count) {
            int drole=fish_depth_role(f);
            int zf=(int)scene_portals[0].z_front;
            int zm=scene_has_mid ? (int)scene_z_mid : (zf+24);
            /* Keep each spawn in its habitat. Start in front if the body
             * would otherwise be buried in a rock or a leaf. */
            int layer=scene_occ_at_box(f->x/16-base_x,f->y/16,fish_occ_half_w(f),fish_occ_half_h(f));
            if(catalogue_mode || drole==0 || layer==2 || (layer && drole==2))
                f->z16=(int16_t)((zf-24-((i*7)%18))*16);
            else if(drole==1)
                f->z16=(int16_t)((scene_has_mid ? (zf+zm)/2 : zf-18)*16);
            else
                f->z16=(int16_t)((zm+16+((i*5)%14))*16);
            f->vz=0;
        }
    }
    if(catalogue_mode || scene==AQUARIUM_SCENE_JADE || !seed_immediate || !scene_is_3d || !scene_portal_count || following()) return;
    /* Seed up to 2 fish cleanly inside the open dark cave mouths so volumetric 3D emergence
     * is immediately visible within ~0.8s of booting or switching scenes (zero sudden pop!). */
    unsigned seeded=0;
    const unsigned goal=LV_MIN(scene_portal_count,2u);
    for(unsigned p=0;p<scene_portal_count && seeded<goal;++p) {
        const cave_portal_t *pt=&scene_portals[p];
        int pick=-1;
        for(int i=0;i<active_fish_n();++i) {
            fish_t *f=&fish[i];
            if(f->eaten_ms || i==departing_fish || school_size(f) || f->cave_idx>=0) continue;
            if(f->size>(int)pt->max_size) continue;
            if(p==1u && (f->kind==7 || f->kind==5 || f->kind==3)) { pick=i; break; }
            if(p==0u && (f->kind==0 || f->kind==3 || f->kind==5 || f->kind==7)) { pick=i; break; }
            if(pick<0) pick=i;
        }
        if(pick<0) continue;
        fish_t *f=&fish[pick];
        int ex_dir=pt->exit_x>=pt->cx ? 1 : -1;
        bool front_grotto=(pt->flags&2u)!=0;
        f->x=(base_x+pt->cx)*16;
        f->y=(pt->cy+(front_grotto ? 6 : 0))*16;
        f->z16=(int16_t)((pt->z_deep-4)*16);
        f->vx=ex_dir*2; f->vy=0; f->vz=0;
        f->dir=ex_dir; f->draw_dir=(int8_t)ex_dir;
        f->yaw=(int16_t)(front_grotto ? (ex_dir>0 ? 184 : 328) : (ex_dir>0 ? 64 : 448));
        f->yaw_target=f->yaw;
        f->turn_ms=0; f->pause_ms=0;
        f->cave_idx=(int8_t)p;
        f->cave_phase=CAVE_PEEK;
        f->cave_ms=(uint16_t)(650u+seeded*850u);
        ++seeded;
    }
    /* Keep non-cave fish clear of seeded cave openings on initial frame so both caves have an unobstructed stage */
    for(int i=0;i<active_fish_n();++i) {
        fish_t *f=&fish[i];
        if(f->cave_idx>=0 || f->eaten_ms) continue;
        int sx=f->x/16-base_x, sy=f->y/16;
        for(unsigned p=0;p<scene_portal_count;++p) {
            if(abs(sx-scene_portals[p].cx)<110 && abs(sy-scene_portals[p].cy)<95) {
                f->x=(base_x+560+(i*67)%220)*16;
                break;
            }
        }
    }
}

static unsigned navigation_count(void)
{
    return scene_portal_count+(catalogue_mode && other_bank_ready ? 1u : 0u);
}

static bool portal_in_use(int pidx)
{
    for(int i=0;i<active_fish_n();++i)
        if(!fish[i].eaten_ms && fish[i].cave_idx==pidx) return true;
    return false;
}

static int active_cave_visitors(void)
{
    int n=0;
    for(int i=0;i<active_fish_n();++i)
        if(!fish[i].eaten_ms && fish[i].cave_idx>=0) ++n;
    return n;
}

static void add_roster_fish(int id,bool on_right)
{
    const swim_profile_t *p=&swim_profiles[kind_for(id)];
    int x=(on_right ? AQUARIUM_RIGHT_VIEW_X : 0)+150+(int)random_below(W-300);
    int y=p->lane_min+(int)random_below(p->lane_max-p->lane_min+1u);
    fish[fish_count++]=make_fish(id,x,y,random_below(2) ? 1 : -1,22,(int)random_below(256));
}

static void update_roster(int kind,bool add,bool on_right)
{
    aquarium_dave_cancel_target();
    if((unsigned)kind>=AQUARIUM_SPECIES_ID_LIMIT || kind==AQUARIUM_RETIRED_EEL_ID) return;
    if(add) {
        if(fish_count>=roster_limit()) return;
        int id=next_individual(kind);
        if(id<0) return;
        add_roster_fish(id,on_right);
    } else {
        int i=fish_count-1;
        while(i>=0 && fish[i].kind!=kind) --i;
        if(i<0) return;
        if(departing_fish==i) departing_fish=-1;
        else if(departing_fish>i) --departing_fish;
        memmove(&fish[i],&fish[i+1],(size_t)(--fish_count-i)*sizeof(fish[0]));
    }
    if(departing_fish>=0) {
        fish_t *f=&fish[departing_fish];
        start_turn(f,-f->dir);
        f->vx=f->dir*f->speed;
        departing_fish=-1;
    }
    thought_until=0;
    lv_obj_add_flag(thought,LV_OBJ_FLAG_HIDDEN);
    if(!catalogue_mode) {
        shark.school_caught=0;
        saved_roster_count=fish_count;
        for(int i=0;i<fish_count;++i) saved_roster[i]=fish[i].individual;
        state_change();
    }
    refresh_quantities();
}

static bool auto_rotation_enabled(void)
{
#ifdef CONFIG_AQUARIUM
    if (aquarium_3d_atlas_species() > 0 && aquarium_3d_atlas_species() < AQUARIUM_SPECIES_COUNT)
        return false;
#endif
    return !catalogue_mode && species_art_data && saved_roster_count == AUTO_ROSTER;
}

static int next_replacement(void)
{
    for(unsigned n=0;n<AQUARIUM_INDIVIDUAL_COUNT;++n) {
        int id=(next_species+n)%AQUARIUM_INDIVIDUAL_COUNT;
        if(id!=AQUARIUM_RETIRED_EEL_ID && (linked || id<AQUARIUM_SPECIES_ID_LIMIT) && !in_tank(id,active_fish_n())) return id;
    }
    return -1;
}

static void replace_fish(fish_t *f,int edge)
{
    int id=next_replacement();
    if(id>=0) {
        next_species=(id+1)%AQUARIUM_INDIVIDUAL_COUNT;
        const swim_profile_t *p=&swim_profiles[kind_for(id)];
        int y=p->lane_min+(int)random_below(p->lane_max-p->lane_min+1u);
        *f=make_fish(id,edge,y,edge<0 ? 1 : -1,22,(int)random_below(256));
        /* Slow arrivals can otherwise turn back behind a bank before
         * reaching open water, particularly with two permanent schools. */
        f->entering=true;
    }
    departing_fish=-1;
    next_rotation=clock_ms+ROTATION_MS;
}

static int visible_fish_count(void)
{
    int count=0;
    for(int i=0;i<active_fish_n();++i) count+=!fish[i].eaten_ms;
    return count;
}

bool aquarium_shark_active(void) { return root && shark.active; }
const char *aquarium_shark_state(void)
{
    if(!aquarium_shark_active()) return "idle";
    if(shark.exiting) return "leaving";
    if(following()) return "following";
    static const char *const modes[]={"cruise","track","windup","dash","miss","dodge","bait"};
    return modes[shark.mode];
}
void aquarium_get_shark_stats(bool *active,int *eaten_count,int *alive_fish)
{
    if(active) *active=aquarium_shark_active();
    if(eaten_count) *eaten_count=root ? shark.eaten_count : 0;
    if(alive_fish) *alive_fish=root ? visible_fish_count() : 0;
}
#ifndef CONFIG_AQUARIUM
void aquarium_test_swim_profile(int kind,int *speed,int *low,int *high)
{
    const swim_profile_t *p=&swim_profiles[kind];
    *speed=p->speed; *low=p->lane_min; *high=p->lane_max;
}
int aquarium_test_shark_jaw(void) { return shark.jaw; }
void aquarium_test_shark_position(int *x,int *y)
{
    *x=shark.x/16-view_x();
    *y=shark.y/16;
}
int aquarium_test_shark_width(void) { return shark_art_data ? shark_art[0].width : 0; }
unsigned aquarium_test_shark_bone(int *x,int *y) { return shark_bone_pose(x,y); }
#endif

static void launch_shark(bool from_right)
{
    if(shark.active) {
        if(!shark.exiting) {
            shark.exiting=true;
            toast_show(font ? "鲨鱼正在游走" : "Shark leaving",1000);
        }
        return;
    }
    if(shark.school_caught || visible_fish_count()!=active_fish_n()) {
        toast_show(font ? "等小鱼归队后再召唤" : "Wait for the fish to return",1200);
        return;
    }
    int dir=from_right ? -1 : 1;
    int entry=large_shark() ? 190 : 110;
    shark=(shark_t){.active=true,.x=(from_right ? world_w()+entry : -entry)*16,
                    .y=185*16,.dir=dir,.draw_dir=(int8_t)dir,.yaw=(int16_t)(dir>0 ? 0 : 512),
                    .vx=dir*78,.sweep_dir=dir,.depth=90,.target=-1,
                    .stay_ms=linked ? SHARK_DUAL_DURATION_MS : SHARK_DURATION_MS,.cooldown_ms=1650};
    play_sfx(AQUARIUM_SFX_SCARE);
    ripple_at(from_right ? world_w()-1 : 0,185,1);
    toast_show(font ? "大白鲨闯入鱼缸！" : "Shark entered!",1300);
    refresh_shark();
}

void aquarium_trigger_shark(void)
{
    if(!root) return;
    if(following()) aquarium_link_send_event(AQUARIUM_EVT_SHARK,0,view_x(),185);
    else launch_shark(false);
}

/* A lock follows an individual, not a changing draw order. The two shoals
 * use separate bits because only their navigation anchors occupy fish[]. */
static int prey_key(int i)
{
    int slot=swimmer_slot(i);
    return slot<0 ? swimmer(i)->individual : AQUARIUM_BOND_SLOTS+slot;
}

static bool reachable_prey(int i)
{
    const fish_t *f=swimmer(i);
    int owner=i<fish_count ? i : school_owner[i-fish_count];
    if(swimmer_hidden(i) || owner==departing_fish || f->cave_idx>=0) return false;
    int x=f->x/16, y=f->y/16;
    if(x<0 || x>=world_w() || (linked && x>=W && x<AQUARIUM_RIGHT_VIEW_X)) return false;
    if(!scene_is_3d) return true;
    if(scene_has_mid && f->z16>(scene_z_mid+12)*16) return false;
    /* The master retains a compact occlusion grid for the opposite bank. */
    if(x>=AQUARIUM_RIGHT_VIEW_X)
        return other_bank_ready && !behind_foreground(f,scene_occ_at_box(x,y,4,4));
    if(behind_foreground(f,scene_occ_at_box(x,y,3,3))) return false;
    if(f->reaction) {
        fish_pose_t pose=fish_pose(f);
        if(behind_foreground(f,foreground_at(pose.x,pose.y))) return false;
    }
    return true;
}

static int choose_prey(int count)
{
    int best=INT_MAX, target=-1;
    bool allow_school=!catalogue_mode || aquarium_link_has_hunt();
    for(int i=0;i<count;++i) {
        if(!allow_school && swimmer_slot(i)>=0) continue;
        if(!reachable_prey(i)) continue;
        const fish_t *f=swimmer(i);
        int dx=(f->x-shark.x)/16, dy=(f->y-shark.y)/16-24;
        int score=abs(dx-shark.dir*140)+abs(dy)*2;
        if(dx*shark.dir<0) score+=130;
        if(linked && dx*shark.sweep_dir>0) score-=220;
        /* Prefer the outside of a school to its crowded centre. */
        for(int j=0;j<count;++j) {
            if(i==j || swimmer_hidden(j)) continue;
            const fish_t *n=swimmer(j);
            if(abs(n->x-f->x)+abs(n->y-f->y)<90*16) score+=36;
        }
        if(score<best) { best=score; target=i; }
    }
    return target;
}

static void lose_prey(void)
{
    shark.mode=HUNT_MISS;
    shark.jaw=0;
    shark.timer=820;
    ++shark.misses;
    int x=clamp(shark.x/16+shark.dir*110,0,world_w()-1);
    for(int i=0;i<3;++i) bubble_at(x*16,shark.y+i*96);
}

static void catch_prey(int i,int mouth_x,int mouth_y)
{
    const fish_t *f=swimmer(i);
    int slot=swimmer_slot(i);
    if(slot>=0) shark.school_caught|=1u<<slot;
    else {
        fish[i].eaten_ms=SHARK_RESPAWN_MS;
        fish[i].reaction=0;
    }
    shark.mode=HUNT_CRUISE;
    /* Give the school time to regroup after a catch. Larger meals
     * and later catches stretch the interval without changing the cap. */
    shark.cooldown_ms=SHARK_COOLDOWN_MS+clamp((int)f->size-10,0,30)*45+
                      shark.eaten_count*220;
    shark.chomp_ms=260;
    shark_bone=(aquarium_sync_bone_t){
        .x=clamp(shark.x/16+shark.dir*mouth_x,0,world_w()-1),
        .y=shark.y/16+mouth_y,.age=1,.dir=shark.dir
    };
    ++shark.eaten_count;
    for(int j=0;j<3;++j) bubble_at(f->x+(j-1)*96,f->y-j*80);
    play_sfx(AQUARIUM_SFX_SCARE);
}

static void hunt_step(int dt,int *tx,int *ty,int *jaw)
{
    bool large=large_shark();
    int mouth_x=large ? 110 : 72, mouth_y=large ? 28 : 13;
    int x=shark.x/16, y=shark.y/16;
    shark.timer=LV_MAX(0,shark.timer-dt);
    *tx=linked && !shark.crossed ? shark.sweep_dir*85 :
        x<140 ? 78 : x>world_w()-140 ? -78 : shark.dir*68;
    *ty=clamp((202+wave(shark.phase/2)*36/256-y)/3,-21,21);
    if(shark.mode==HUNT_DODGE || shark.mode==HUNT_BAIT || shark.mode==HUNT_MISS) {
        if(shark.timer) {
            if(shark.mode==HUNT_DODGE) {
                *tx=shark.aim_x*112;
                *ty=clamp((shark.aim_y-y)/2,-54,54);
            } else if(shark.mode==HUNT_BAIT) {
                int dx=shark.aim_x-x;
                *tx=clamp((dx-shark.dir*mouth_x)/2,-104,104);
                if(abs(dx)<mouth_x && dx*shark.dir>=0) *tx=shark.dir*18;
                *ty=clamp((shark.aim_y-y-mouth_y)/2,-54,54);
            } else {
                *tx=shark.dir*(36+shark.timer/15);
                *ty=clamp((200-y)/4,-28,28);
            }
            return;
        }
        shark.mode=HUNT_CRUISE;
    }
    if(shark.cooldown_ms) return;
    int count=place_schoolmates(), target=-1;
    if(shark.mode==HUNT_CRUISE) {
        target=choose_prey(count);
        if(target<0) { shark.cooldown_ms=260; return; }
        shark.target=prey_key(target);
        shark.prey_owner=swimmer(target)->individual;
        shark.mode=HUNT_TRACK;
        shark.timer=3400;
    } else {
        for(int i=0;i<count;++i)
            if(prey_key(i)==shark.target) { target=i; break; }
    }
    if(target<0 || !reachable_prey(target)) {
        lose_prey();
        return;
    }
    const fish_t *f=swimmer(target);
    int dx=f->x/16-x, dy=f->y/16-y-mouth_y;
    int front=dx*shark.dir;
    if(shark.mode==HUNT_TRACK) {
        if(!shark.timer) { lose_prey(); return; }
        *tx=clamp((dx-(dx<0 ? -mouth_x : mouth_x))*2,-115,115);
        if(front>0 && front<mouth_x+32) *tx=shark.dir*22;
        *ty=clamp(dy*2,-64,64);
        if(!shark.turn_ms && shark.timer<3150 && front>=mouth_x-36 &&
           front<mouth_x+158 && abs(dy)<55) {
            shark.mode=HUNT_WINDUP;
            shark.timer=300;
        }
        return;
    }
    if(shark.mode==HUNT_WINDUP) {
        /* Coil the tail before committing so the player can read the charge. */
        shark.phase=(shark.phase+dt/4)&255;
        *tx=shark.dir*26;
        *ty=clamp(dy,-44,44);
        if(shark.timer) return;
        /* Commit to a short straight run. A sidestep can now beat the bite. */
        shark.mode=HUNT_DASH;
        shark.timer=890;
        shark.aim_x=shark.dir;
        shark.aim_y=clamp(dy+f->vy/2,-60,60);
    }
    *tx=shark.aim_x*186;
    *ty=shark.aim_y;
    if(!shark.timer || shark.turn_ms || shark.dir!=shark.aim_x || front<mouth_x-36) {
        lose_prey();
        return;
    }
    if(front<=mouth_x+118) *jaw=31;
    if(front>=mouth_x-24 && front<=mouth_x+30 && abs(dy)<33 &&
       shark.jaw>=24 && shark.depth<=12 && !shark.chomp_ms) {
        catch_prey(target,mouth_x,mouth_y);
        *jaw=0;
    }
}

static void simulate_shark(int dt)
{
    if(!shark.active) {
        if(aquarium_dave_is_visible()) return;
        if(shark.school_caught) {
            shark.return_ms=(uint16_t)LV_MAX(0,(int)shark.return_ms-dt);
            if(!shark.return_ms) {
                shark.school_caught &= shark.school_caught-1u;
                shark.return_ms=900;
            }
        }
        for(int i=0;i<active_fish_n();++i) if(fish[i].eaten_ms) {
            fish_t *f=&fish[i];
            f->eaten_ms=LV_MAX(0,(int)f->eaten_ms-dt);
            if(!f->eaten_ms) {
                int id=f->individual,y=f->lane,dir=i%2 ? -1 : 1;
                if(scene_is_3d && scene_portal_count) {
                    unsigned p=random_below(navigation_count());
                    const cave_portal_t *pt=&scene_portals[p];
                    int vx_base=view_x();
                    int out_dir=(pt->exit_x>=pt->cx) ? 1 : -1;
                    *f=make_fish(id,vx_base+pt->cx,pt->cy,out_dir,f->size,f->phase);
                    f->z16=(int16_t)((int)pt->z_deep*16);
                    f->cave_idx=(int8_t)p;
                    f->cave_phase=CAVE_EMERGE;
                    f->cave_ms=6200;
                } else {
                    *f=make_fish(id,dir>0 ? -EXIT_X : world_w()+EXIT_X,y,dir,f->size,f->phase);
                }
            }
        }
        return;
    }
    shark.stay_ms=LV_MAX(0,shark.stay_ms-dt);
    shark.cooldown_ms=LV_MAX(0,shark.cooldown_ms-dt);
    shark.chomp_ms=LV_MAX(0,shark.chomp_ms-dt);
    int tx=0,ty=0,jaw=0;
    bool large=large_shark();
    int limit=linked ? SHARK_DUAL_MAX_EAT : SHARK_SOLO_MAX_EAT;
    int min_alive=linked ? SHARK_DUAL_MIN_ALIVE : SHARK_SOLO_MIN_ALIVE;
    if(linked && !shark.crossed && (shark.sweep_dir>0 ? shark.x>=(AQUARIUM_RIGHT_VIEW_X+160)*16 : shark.x<=(W-160)*16))
        shark.crossed=true;
    bool push_across=linked && !shark.crossed &&
                     (shark.eaten_count>=SHARK_DUAL_MAX_EAT/2 || shark.stay_ms<=SHARK_DUAL_DURATION_MS-9000);
    if(!shark.stay_ms || shark.eaten_count>=limit || visible_fish_count()<=min_alive) shark.exiting=true;
    if(shark.exiting) {
        tx=linked ? shark.sweep_dir*125 : (shark.x<world_w()*8 ? -92 : 92);
        ty=clamp((185*16-shark.y)/48,-15,15);
        int exit=large ? 194 : 145;
        if(((!linked || shark.sweep_dir<0) && shark.x<=-exit*16) ||
           ((!linked || shark.sweep_dir>0) && shark.x>=(world_w()+exit)*16)) {
            shark.active=shark.exiting=false;
            int wait=1200;
            for(int i=0;i<active_fish_n();++i) if(fish[i].eaten_ms) { fish[i].eaten_ms=wait; wait+=900; }
            shark.return_ms=wait;
            refresh_shark();
            toast_show(font ? "鲨鱼游走了" : "Shark swam away",1200);
            return;
        }
    } else if(push_across && shark.mode!=HUNT_DODGE && shark.mode!=HUNT_BAIT) {
        shark.mode=HUNT_CRUISE;
        tx=shark.sweep_dir*116;
        ty=clamp(((185+wave((unsigned)shark.phase/2)*28/256)*16-shark.y)/35,-22,22);
    } else {
        hunt_step(dt,&tx,&ty,&jaw);
    }
    int far=shark.exiting ? 96 : shark.mode==HUNT_CRUISE ? 58 : shark.mode==HUNT_TRACK ? 24 : 0;
    int dz=LV_MAX(1,(dt+4)/(far>shark.depth ? 16 : 6));
    shark.depth+=clamp(far-shark.depth,-dz,dz);
    if(shark.turn_ms || shark.exiting) jaw=0;
    int jaw_delta=jaw-shark.jaw;
    int jaw_step=LV_MAX(1,abs(jaw_delta)*dt/(jaw ? 72 : 48));
    shark.jaw+=clamp(jaw_delta,-jaw_step,jaw_step);
    shark.vx+=(tx-shark.vx)*dt/100;
    shark.vy+=(ty-shark.vy)*dt/120;
    if(abs(shark.vx)>12) {
        int ndir=shark.vx>0 ? 1 : -1;
        if(ndir!=shark.dir) {
            shark.dir=ndir;
            shark.turn_ms=520;
        }
    }
    {
        int tgt_yaw=shark.dir>0 ? 0 : 512;
        if(shark.turn_ms) {
            int arc=shark.dir<0 ? 1 : -1; /* Turn gracefully via front-facing arc (256) */
            int step=LV_MAX(4,(dt*1040)/1000);
            shark.yaw=(int16_t)approach_angle1024(shark.yaw,tgt_yaw,step,arc);
            if(shark.yaw==tgt_yaw) { shark.turn_ms=0; shark.draw_dir=(int8_t)shark.dir; }
            else shark.turn_ms=(uint16_t)LV_MAX(1,(int)shark.turn_ms-dt);
        } else {
            shark.yaw=(int16_t)tgt_yaw;
            shark.draw_dir=(int8_t)shark.dir;
        }
    }
    shark.x+=shark.vx*dt/33;
    if(!shark.exiting) shark.x=clamp(shark.x,-195*16,(world_w()+195)*16);
    /* The painted shark's mouth sits below its anchor; let the fin clip
     * at the surface so prey at the fish ceiling is still reachable. */
    int min_y=large ? 54 : 72;
    shark.y=clamp(shark.y+shark.vy*dt/33,min_y*16,(H-96)*16);
    shark.phase=(shark.phase+(36+abs(shark.vx)*3/5)*dt/360)&255;
}

static bool species_schools(int kind)
{
    return kind==2 || kind==10 || kind==15 || kind==19 || kind==27;
}

static bool species_solitary(int kind)
{
    return kind==4 || kind==9 || kind==11 || kind==18;
}

static bool species_rests_on_sand(int kind) { return kind==16 || kind==21; }

static bool species_can_hover(int kind)
{
    int style=swim_profiles[kind].style;
    return style==SWIM_HOVER_STOP || style==SWIM_SEAHORSE_BOB || style==SWIM_SLOW_DRIFT || species_rests_on_sand(kind);
}

/* Read positions and velocities from the same instant for every neighbour. */
typedef struct { int16_t x,y,z,vx,vy; } neighbour_t;
static neighbour_t previous[AQUARIUM_DUAL_FISH];

static int temperament(const fish_t *f)
{
    return (f->individual*17+f->kind*7+3)%11-5;
}

static void steer_neighbours(int slot,int *tx,int *ty,bool feeding)
{
    const fish_t *f=&fish[slot];
    const neighbour_t *here=&previous[slot];
    bool school=!feeding && !school_size(f) && species_schools(f->kind), solitary=species_solitary(f->kind);
    int count=0,cx=0,cy=0,avx=0,avy=0,rx=0,ry=0;
    for(int j=0;j<active_fish_n();++j) {
        const fish_t *n=&fish[j];
        if(j==slot || j==departing_fish || n->eaten_ms) continue;
        const neighbour_t *there=&previous[j];
        int dx=there->x-here->x, dy=there->y-here->y, dz=abs(there->z-here->z);
        if(abs(dx)>260 || dz>55) continue;
        int dist=abs(dx)+abs(dy);
        bool same=n->kind==f->kind;
        /* Temporary mixed schools only among compatible, co-moving swimmers.
         * Keep bonded same-species schooling in custom rosters. */
        if(school && dist<260 && !n->reaction && !n->burst && n->cave_idx<0 &&
           (same || (!school_size(n) && species_schools(n->kind) && abs(n->speed-f->speed)<=16 &&
            abs(dy)<72 && here->vx*there->vx>0 &&
            wave(clock_ms/48+f->individual*19)>-105))) {
            ++count; cx+=dx; cy+=dy; avx+=there->vx; avy+=there->vy;
        }
        int space=f->size+n->size+(solitary?32:14);
        int gap=abs(dx)+abs(dy)*2+(feeding ? dz/2 : dz);
        if(gap>=space) continue;
        int push=space-gap;
        if(dx*f->dir>0) rx-=f->dir*push;
        /* Exact head-on encounters separate predictably instead of sticking. */
        ry+=(dy ? (dy>0?-1:1) : (n->individual>f->individual?1:-1))*push;
    }
    if(count) {
        *tx=(*tx+2*avx/count)/3+clamp(cx/(count*7),-24,24);
        *ty=(*ty+avy/count)/2+clamp(cy/(count*7),-16,16);
    }
    if(rx || count) *tx=f->dir*LV_MAX(2,(*tx+clamp(rx/4,-12,12))*f->dir);
    *ty+=clamp(ry/2,-22,22);
}

enum { SATIETY_MS=16000, BITE_PAUSE_MS=700 };

/* A pellet can attract several fish, but a recent eater yields to hungry
 * fish in range. After a short pause it can still clean up leftovers. */
static int food_cost(const fish_t *f,const particle_t *p)
{
    bool surface=f->kind==10 || f->kind==15 || f->kind==28 || f->kind==29;
    bool bottom=species_rests_on_sand(f->kind) || f->kind==22 || f->kind==23;
    if((bottom && p->y<210*16) || f->satiety>SATIETY_MS-BITE_PAUSE_MS || f->burst || f->sleep_ms ||
       f->shock_ms || f->eaten_ms) return INT_MAX;
    int d=abs(p->x-f->x)+abs(p->y-f->y);
    if(d>=(surface?520:420)*16) return INT_MAX;
    int behind=(p->x-f->x)*f->dir < -12*16 ? 42*16 : 0;
    /* Leave fresh food for hungry neighbours. Release the preference as it sinks. */
    int penalty=f->satiety/4;
    if(f->satiety && p->age>PELLET_LIFETIME_MS-FRESH_FOOD_MS) penalty+=120*16;
    return d+behind+(surface && p->y>=250*16 ? 80*16 : 0)+penalty;
}

/* Integrate a damped impulse in elapsed milliseconds, carrying fractional
 * velocity so the same tap travels equally far at 15 and 60 Hz. */
static int coast(int velocity,int16_t *fraction,int dt)
{
    int v=velocity*256+*fraction;
    v-=v*dt/(1100+dt/2);
    *fraction=(int16_t)(v%256);
    return v/256;
}

static void swim_target(const fish_t *f,int *tx,int *ty)
{
    const swim_profile_t *p=&swim_profiles[f->kind];
    unsigned t=clock_ms/p->div+f->individual*39u;
    int wv=wave(t),speed=f->speed,y=f->lane+wv*p->amp/256;
    /* Long glides vary independently of the tail beat and vertical cycle. */
    int drift=wave(clock_ms/57+f->individual*73u);
    speed+=speed*(drift+temperament(f)*36)/2048;
    switch((swim_style_t)p->style) {
    case SWIM_S_CURVE: speed+=wave(t*2u+64u)*speed/1200; break;
    case SWIM_SCHOOL: speed+=wave(t+64u)*speed/1600; break;
    case SWIM_BURST_GLIDE: speed=speed*(230+wave(t+64u)*3/8)/256; break;
    case SWIM_HOVER_STOP: speed=speed*(175+wave(t+64u)/2)/256; break;
    case SWIM_ZIGZAG: y=f->lane+wave(t*3u)*p->amp/256; break;
    case SWIM_BOTTOM_SKITTER:
        y=seabed(f->x/16)-38+wave(t*3u)*p->amp/256;
        speed=speed*(188+wave(t+64u)/2)/256; break;
    case SWIM_SEABED_HUG: y=seabed(f->x/16)-29+wv*p->amp/256; break;
    case SWIM_SWOOP_WING: speed+=wave(t+64u)*speed/900; break;
    case SWIM_SURFACE_SKIM: y=97+wv*p->amp/256; speed+=wave(t+64u)*speed/1152; break;
    case SWIM_SERPENTINE: y+=wave(t*2u+64u)*p->amp/800; break;
    case SWIM_SEAHORSE_BOB: speed+=wave(t*2u+64u)*speed/980; break;
    case SWIM_SLOW_DRIFT: speed+=wave(t+64u)*speed/2300; break;
    case SWIM_PECK_DIVE: y=f->lane+LV_MAX(0,wv)*p->amp/256; break;
    case SWIM_BRAKE_PATROL: speed=speed*(220+wave(t+64u)*3/8)/256; break;
    default: break;
    }
    if(species_rests_on_sand(f->kind)) {
        if(f->pause_ms) { speed=0; y=seabed(f->x/16)-26; }
        else if(f->wander_ms && f->wander_ms<=1200) speed=p->speed*2+6;
    } else if(species_can_hover(f->kind) && f->pause_ms) {
        speed=1; y=f->lane+wv*3/256;
    }
    if(theme==AQUARIUM_THEME_NIGHT && !f->pause_ms) speed=speed*3/4;
    *tx=f->dir*(species_can_hover(f->kind) ? LV_MAX(0,speed) : LV_MAX(8,speed));
    *ty=clamp((y*16-f->y)/40,-28,28);
}

static int approach(int cur,int target,int dt,int inertia)
{
    int delta=target-cur;
    if(!delta || !dt) return cur;
    int step=delta*dt/inertia;
    return cur+(step ? step : delta>0 ? 1 : -1);
}

static void simulate(int dt)
{
    clock_ms+=(unsigned)dt;
    step_mermaid(dt);
    int previous_clam=clam_ms;
    clam_ms+=dt;
    if(clam_ms>=CLAM_CYCLE_MS) clam_ms-=CLAM_CYCLE_MS;
    poll_clam_bubbles(previous_clam,false);
    if(luring) {
        lure_ms+=(unsigned)dt;
        if(lure_ms>=1200) { lure_ms-=1200; add_affinity(1); }
    }
    crab_x+=crab_dir*dt/4;
    if (crab_x <= (linked ? 96 : 700)*16 || crab_x >= (linked ? world_w()-96 : 1040)*16) crab_dir=-crab_dir;
    for (int i=0;i<RIPPLE_N;++i) ripples[i].age=LV_MAX(0,ripples[i].age-dt);
    for (int i=0;i<FOOD_N;++i) if (food[i].age) {
        particle_t *p=&food[i];
        p->age=LV_MAX(0,p->age-dt);
        p->y+=p->speed*dt/33;
        p->x+=wave(clock_ms/17+i*21)*dt/2800;
        if (p->y/16 >= seabed(p->x/16)-2) p->age=0;
    }
    step_eco_fx(dt);
    for (int i=0;i<BUBBLE_N;++i) if (bubbles[i].age) {
        particle_t *b=&bubbles[i];
        b->y-=b->speed*dt/33;
        b->x+=wave(clock_ms/16+i*21)*dt/2800;
        if (i>=AMBIENT_N) b->age=LV_MAX(0,b->age-dt);
        if (b->y < 46*16) {
            if (i>=AMBIENT_N) b->age=0;
            else {
                b->x=(45+(int)random_below(W-90))*16;
                b->y=seabed(b->x/16)*16;
            }
        }
    }
    simulate_shark(dt);
    int best_food[FOOD_N];
    int active_food[FOOD_N], active_count=0;
    for(int j=0;j<FOOD_N;j++) if(food[j].age) {
        active_food[active_count++]=j;
        best_food[j]=INT_MAX;
    }
    for(int i=0;i<active_fish_n();i++) {
        fish_t *f=&fish[i];
        previous[i]=(neighbour_t){f->x/16,f->y/16,f->z16/16,f->vx,f->vy};
        if(i==departing_fish || f->eaten_ms) continue;
        f->satiety=LV_MAX(0,f->satiety-dt);
        for(int n=0;n<active_count;n++) {
            int j=active_food[n];
            int cost=food_cost(f,&food[j]);
            if(cost<best_food[j]) best_food[j]=cost;
        }
    }
    /* Count the shared population once. Only nudge idle swimmers, so food,
     * pursuit and finger tracking can still bring a school across the seam. */
    const int seam=AQUARIUM_WORLD_W*8;
    int crowd=0;
    if(catalogue_mode) {
        for(int i=0;i<fish_count;++i)
            if(!fish[i].eaten_ms) crowd+=fish[i].x<seam ? -1 : 1;
    }
    /* After a prolonged chase, give stragglers a quiet interval to
     * regroup in open water, without bypassing cover or hit tests. */
    bool regroup=aquarium_dave_search_ms()>=14000;
    bool rotation_due=auto_rotation_enabled() && departing_fish<0 &&
                      (int32_t)(clock_ms-next_rotation)>=0;
    for (int i=0;i<active_fish_n();++i) {
        fish_t *f=&fish[i];
        if(f->eaten_ms) continue;
        if(f->sleep_ms) {
            f->sleep_ms=(uint16_t)LV_MAX(0,(int)f->sleep_ms-dt);
            f->alert_ms=0; f->evade_mode=FISH_EVADE_NONE;
            f->vx=approach(f->vx,f->dir*3,dt,180);
            f->vy=approach(f->vy,(wave(clock_ms/20+(unsigned)i*53)*5)/256,dt,200);
            f->x=clamp(f->x+f->vx*dt/33,64*16,(world_w()-64)*16);
            f->y=clamp(f->y+f->vy*dt/33,84*16,(H-84)*16);
            f->phase=(f->phase+50*dt/350)&255;
            continue;
        }
        if(f->shock_ms) {
            f->shock_ms=(uint16_t)LV_MAX(0,(int)f->shock_ms-dt);
            f->alert_ms=0; f->evade_mode=FISH_EVADE_NONE;
            f->vx=approach(f->vx,0,dt,100);
            f->vy=(wave(clock_ms/3+(unsigned)i*37)*12)/256;
            f->x=clamp(f->x+f->vx*dt/33,64*16,(world_w()-64)*16);
            f->y=clamp(f->y+f->vy*dt/33,84*16,(H-84)*16);
            f->phase=(f->phase+190*dt/350)&255;
            continue;
        }
        if(f->alert_ms) f->alert_ms=(uint16_t)LV_MAX(0,(int)f->alert_ms-dt);
        if(f->evade_ms) f->evade_ms=(uint16_t)LV_MAX(0,(int)f->evade_ms-dt);
        if(!f->alert_ms && (f->evade_mode!=FISH_EVADE_CAVE || f->cave_idx<0))
            f->evade_mode=FISH_EVADE_NONE;
        advance_turn(f,dt);
        f->reaction=LV_MAX(0,f->reaction-dt);
        if(i==departing_fish) {
            const int edge=f->dir<0 ? -EXIT_X : world_w()+EXIT_X;
            f->x+=f->vx*dt/33;
            f->phase=(f->phase+dt/3)&255;
            if((f->x-edge*16)*f->dir>=0) replace_fish(f,edge);
            else if(prefetch_kind>=0 && !managing_fish && !aquarium_3d_prefetch(prefetch_kind))
                prefetch_kind=-1;
            continue;
        }
        if(f->entering && f->x>=190*16 && f->x<=(world_w()-190)*16) f->entering=false;
        bool sand=species_rests_on_sand(f->kind);
        if(f->pause_ms) {
            f->pause_ms=LV_MAX(0,(int)f->pause_ms-dt);
            if(sand && !f->pause_ms) {
                f->wander_ms=700u+random_below(501u);
                for(int b=0;b<2;++b) bubble_at(f->x+(b*2-1)*48,f->y+96);
            }
        } else f->wander_ms=LV_MAX(0,(int)f->wander_ms-dt);
        if(f->breath_ms) f->breath_ms=LV_MAX(0,(int)f->breath_ms-dt);
        if(!f->breath_ms) {
            f->breath_ms=4000u+random_below(6000u);
            if(f->kind==0 || f->kind==1 || f->kind==17 ||
               (f->kind==23 && f->y/16>seabed(f->x/16)-65))
                bubble_at(f->x+f->dir*18*16,f->y);
        }
        int nearest=-1,best_score=INT_MAX;
        int ax=f->x-shark.x,ay=f->y-shark.y;
        int danger=abs(ax)+abs(ay);
        bool shy=f->kind==2 || f->kind==10 || f->kind==19;
        const bool flee=shark.active && !shark.exiting && f->cave_idx<0 &&
                        !(shark.mode==HUNT_MISS && f->burst) &&
                        danger<(shy ? 400 : 340)*16;
        int tx,ty;
        bool dave_flee=false, proj_near=false;
        /* A fish bolts once, then coasts. Continuously restarting its
         * sprint as long as the diver was nearby made pursuit endless. */
        if(dave_threat_active && !flee && !regroup && (!f->alert_ms || f->alert_ms>1750)) {
            int ddave=abs(f->x-dave_threat_x16)+abs(f->y-dave_threat_y16);
            proj_near=dave_proj_danger && (abs(f->x-dave_proj_x16)+abs(f->y-dave_proj_y16)<175*16);
            if(ddave<250*16 || (i==dave_aim_target && ddave<400*16) || proj_near) {
                dave_flee=true;
                if(!f->alert_ms) f->alert_ms=2200+(f->individual%5)*55;
                f->pause_ms=0;
                if(f->kind==PUFFER_ART) {
                    if(!f->reaction) f->reaction=PUFF_MS;
                    f->evade_mode=FISH_EVADE_FLEE;
                } else if(scene_is_3d && scene_portal_count && f->cave_idx<0 &&
                          !species_schools(f->kind) && !f->reaction && !f->spin_rem &&
                          !following() && !f->evade_ms) {
                    int best_p=-1, best_pd=440*16;
                    int vx_base=view_x();
                    for(unsigned p=0;p<navigation_count();++p) {
                        const cave_portal_t *pt=&scene_portals[p];
                        if(f->size>(int)pt->max_size || portal_in_use((int)p)) continue;
                        int pd=abs(f->x-(vx_base+pt->exit_x)*16)+abs(f->y-pt->exit_y*16);
                        if(pd<best_pd) { best_pd=pd; best_p=(int)p; }
                    }
                    if(best_p>=0) {
                        f->cave_idx=(int8_t)best_p;
                        f->cave_phase=CAVE_APPROACH;
                        f->cave_ms=5500;
                        f->evade_mode=FISH_EVADE_CAVE;
                        f->evade_ms=6500;
                    } else {
                        f->evade_mode=(f->size<=22) ? FISH_EVADE_ZIGZAG : FISH_EVADE_FLEE;
                    }
                } else if(f->cave_idx<0) {
                    f->evade_mode=(f->size<=22) ? FISH_EVADE_ZIGZAG : FISH_EVADE_FLEE;
                }
            }
        }
        if(!flee && !dave_flee && !f->burst && !swimmer_hidden(i)) {
            for(int n=0;n<active_count;n++) {
                int j=active_food[n];
                if(!food[j].age || best_food[j]==INT_MAX) continue;
                int cost=food_cost(f,&food[j]);
                int margin=(f->satiety ? 46 : 70)*16;
                if(cost<=best_food[j]+margin && cost<best_score) { best_score=cost; nearest=j; }
            }
        }
        bool quiet=nearest<0 && !luring && !flee && !f->burst && !dave_flee;
        if(abs(crowd)>=5 && quiet && !f->turn_ms && !f->spin_rem && !f->reaction &&
           f->cave_idx<0 && !f->pause_ms) {
            int toward=crowd>0 ? 1 : -1;
            int distance=(seam-f->x)*toward;
            if(!f->turn_cd_ms && f->dir==toward && distance>0 && distance<(100+f->kind%7*13)*16)
                start_turn(f,-toward);
        }
        bool keep_cave_evade=(f->cave_idx>=0 && f->evade_mode==FISH_EVADE_CAVE && !flee);
        if(!scene_is_3d || !scene_portal_count || (!quiet && !keep_cave_evade) || f->reaction || f->spin_rem || following()) {
            if(f->cave_idx>=0) {
                f->cave_idx=-1;
                f->cave_phase=CAVE_NONE;
                f->cave_ms=5500u+random_below(4500u);
            }
        } else if(f->cave_idx<0) {
            if(f->cave_ms) f->cave_ms=(uint16_t)LV_MAX(0,(int)f->cave_ms-dt);
            if(!f->entering && !f->cave_ms && !f->turn_ms && !f->pause_ms && !rotation_due &&
               !species_schools(f->kind) && active_cave_visitors()<(int)LV_MIN(navigation_count(),2u)) {
                int best_p=-1, best_d=LV_MAX(260,f->speed*12)*16;
                int vx_base=view_x();
                for(unsigned p=0;p<navigation_count();++p) {
                    const cave_portal_t *pt=&scene_portals[p];
                    if(f->size>(int)pt->max_size || portal_in_use((int)p)) continue;
                    int d=abs(f->x-(vx_base+pt->exit_x)*16)+abs(f->y-pt->exit_y*16);
                    if(pt->max_size<=26 && f->size<=24) d-=260*16;
                    if(d<best_d) { best_d=d; best_p=(int)p; }
                }
                if(best_p>=0) {
                    f->cave_idx=(int8_t)best_p;
                    f->cave_phase=CAVE_APPROACH;
                    f->cave_ms=7000;
                } else {
                    f->cave_ms=3500u+random_below(3500u);
                }
            }
        } else {
            f->cave_ms=(uint16_t)LV_MAX(0,(int)f->cave_ms-dt);
        }
        if(f->cave_idx<0 && !f->wander_ms && !f->pause_ms && !f->turn_ms && !f->turn_cd_ms &&
           quiet && f->x>180*16 && f->x<(world_w()-180)*16) {
            f->wander_ms=4500+(int)random_below(6500u)-temperament(f)*320;
            if(theme==AQUARIUM_THEME_NIGHT) f->wander_ms=f->wander_ms*3/4;
            if(species_can_hover(f->kind)) f->pause_ms=(sand ? 1800u : 1400u)+random_below(2001u);
            if(f->pause_ms && theme==AQUARIUM_THEME_NIGHT) f->pause_ms+=1200;
            if(!f->pause_ms && !rotation_due && !species_schools(f->kind) && f->kind!=28 && f->kind!=29 && random_below(10)<3)
                start_turn(f,-f->dir);
        }
        swim_target(f,&tx,&ty);
        if(quiet && f->cave_idx<0 && !f->pause_ms && !f->reaction) steer_neighbours(i,&tx,&ty,false);
        if (nearest>=0) {
            particle_t *p=&food[nearest];
            int dx=p->x-f->x,dy=p->y-f->y;
            int mouth=clamp(f->size,12,28)*cos256_1024(f->yaw)/20;
            if(!f->turn_ms && abs(dx-mouth)+abs(dy)<f->size*17) {
                p->age=0;
                const int old_level=growth();
                if(fed<1000000u) ++fed;
                f->satiety=SATIETY_MS;
                add_affinity(1);
                play_sfx(AQUARIUM_SFX_BUBBLE);
                if(growth()!=old_level) {
                    char note[64];
                    snprintf(note,sizeof(note),font ? "成长 Lv.%d · 鱼群长大啦" : "Growth Lv.%d",growth());
                    toast_show(note,2200);
                }
                bubble_at(f->x,f->y);
                bubble_at(f->x+16*7,f->y-16*5);
            } else {
                if(!f->turn_ms && !f->spin_rem && dx*f->dir < -6*16)
                    start_turn(f,-f->dir);
                int reach=LV_MAX(26*16,abs(dx-mouth)+abs(dy));
                tx=f->dir*clamp((dx-mouth)*f->dir*82/reach,2,82);
                ty=dy*59/reach;
                steer_neighbours(i,&tx,&ty,true);
            }
        } else if (luring && !f->burst) {
            unsigned p=clock_ms/15+(unsigned)i*31;
            int dx=(lure_x+wave(p+64)*45/256)*16-f->x;
            int dy=(lure_y+wave(p)*35/256)*16-f->y;
            bool curious=f->kind<=1 || f->kind==4 || f->kind==6 || f->kind==7;
            int attraction=270+temperament(f)*10+(int)LV_MIN(affinity,100u)+(curious ? 70 : 0);
            if(abs(dx)+abs(dy)<attraction*16) { tx=clamp(dx/18,-70,70); ty=clamp(dy/18,-56,56); }
        }
        if(flee) {
            int d=LV_MAX(1,danger),limit=shy ? 90 : 78;
            tx=clamp(tx/3+ax*(shy ? 76 : 62)/d,-limit,limit); ty=clamp(ty/3+ay*52/d,-52,52);
        } else if(dave_flee && f->cave_idx<0) {
            int away_x=(f->x>=dave_threat_x16) ? 1 : -1;
            if(f->x<136*16 && away_x<0) away_x=1;
            else if(f->x>(world_w()-136)*16 && away_x>0) away_x=-1;
            if(f->evade_mode==FISH_EVADE_ZIGZAG) {
                tx=away_x*74;
                ty=(wave(clock_ms/9+(unsigned)i*71)>0) ? 46 : -46;
            } else {
                tx=away_x*66;
                ty=clamp((f->y-dave_threat_y16)/16,-40,40);
                if(abs(ty)<14) ty=(f->y>H*8 ? -28 : 28);
            }
            if(proj_near) {
                ty=clamp(ty+(f->y>=dave_proj_y16 ? 54 : -54),-72,72);
                tx=clamp(tx+away_x*12,-86,86);
            }
        }
        /* Soft pre-wall 3D U-turn: start curving smoothly before touching screen edges */
        if(quiet && f->cave_idx<0 && !f->turn_ms && !f->spin_rem && !f->pause_ms && !rotation_due) {
            int margin=school_size(f)==7 ? 190 : school_size(f) ? 155 : WALL_TURN_MARGIN;
            if(f->x<margin*16 && f->dir<0) start_turn(f,1);
            else if(f->x>(world_w()-margin)*16 && f->dir>0) start_turn(f,-1);
        }
        int vz_goal=0;
        bool cave_peeking=false;
        int cave_yaw_override=-1;
        if(f->cave_idx>=0 && (unsigned)f->cave_idx<navigation_count() && !f->turn_ms) {
            const cave_portal_t *pt=&scene_portals[f->cave_idx];
            const int vx_base=view_x();
            const bool side_arch=(pt->flags&1u)!=0;
            const bool front_grotto=(pt->flags&2u)!=0;
            const int pcx=(vx_base+pt->cx)*16, pcy=(pt->cy+(front_grotto ? 6 : 0))*16;
            const int pex=(vx_base+pt->exit_x)*16, pey=pt->exit_y*16;
            const int out_dir=pex>=pcx ? 1 : -1;
            const int z_mid_lane=scene_has_mid ? ((int)pt->z_front+((int)scene_z_mid-(int)pt->z_front)/2) : ((int)pt->z_front+24);
            const int z_front_clear=(int)pt->z_front-16;
            int spd=(f->evade_mode==FISH_EVADE_CAVE && f->cave_phase==CAVE_APPROACH)
                ? LV_MAX(44,f->speed*140/100) : LV_MAX(22,f->speed*90/100);
            if(f->cave_phase==CAVE_APPROACH) {
                int gx=side_arch ? pex : pcx;
                int gy=side_arch ? pey : pcy;
                int dx=gx-f->x, dy=gy-f->y;
                int dist=abs(dx)+abs(dy);
                int want_dir=dx>=0 ? 1 : -1;
                if(abs(dx)>44*16 && want_dir!=f->dir) start_turn(f,want_dir);
                tx=clamp(dx/26,-spd,spd);
                ty=clamp(dy/26,-spd*2/3,spd*2/3);
                int z_app=side_arch ? z_mid_lane : z_front_clear;
                vz_goal=clamp((z_app*16-f->z16)/15,-22,22);
                bool z_ok=side_arch ? (f->z16>=(pt->z_front+6)*16 && (!scene_has_mid || f->z16<=(scene_z_mid-6)*16))
                                    : (f->z16<=(pt->z_front-6)*16);
                if((dist<52*16 && z_ok) || !f->cave_ms) {
                    if(!f->cave_ms && (!z_ok || dist>88*16)) {
                        f->cave_idx=-1; f->cave_phase=CAVE_NONE; f->cave_ms=6500;
                    } else {
                        f->cave_phase=CAVE_ENTER;
                        f->cave_ms=5200;
                    }
                }
            } else if(f->cave_phase==CAVE_ENTER) {
                int dx=pcx-f->x, dy=pcy-f->y;
                int dist=abs(dx)+abs(dy);
                if(front_grotto) {
                    /* Stay centered in the open grotto mouth, angle 3/4 inward, dive straight back in Z */
                    tx=clamp(dx/18,-14,14);
                    ty=clamp(dy/18,-12,12);
                    cave_yaw_override=(out_dir>0) ? 700 : 836;
                    if(dist<40*16) vz_goal=clamp(((int)pt->z_deep*16-f->z16)/15,-12,24);
                    else vz_goal=clamp((z_front_clear*16-f->z16)/16,-18,12);
                } else {
                    int want_dir=dx>=0 ? 1 : -1;
                    if(abs(dx)>28*16 && want_dir!=f->dir) start_turn(f,want_dir);
                    tx=clamp(dx/20,-spd,spd);
                    ty=clamp(dy/20,-spd*2/3,spd*2/3);
                    /* Stay in mid-lane until centered inside the open inner tunnel mouth, then dive deep */
                    int z_tgt=(dist<56*16) ? (int)pt->z_deep : z_mid_lane;
                    vz_goal=clamp((z_tgt*16-f->z16)/14,-18,24);
                }
                if((dist<36*16 && f->z16>=((int)pt->z_deep-14)*16) || !f->cave_ms) {
                    f->cave_phase=CAVE_PEEK;
                    f->cave_ms=1100u+random_below(1400u);
                    if(f->dir!=out_dir) start_turn(f,out_dir);
                }
            } else if(f->cave_phase==CAVE_PEEK) {
                cave_peeking=true;
                int bob=(wave(clock_ms/16+(unsigned)i*41)*6)/256;
                tx=clamp((pcx-f->x)/32,-6,6);
                ty=clamp((pcy+bob*16-f->y)/28,-8,8);
                vz_goal=clamp((((int)pt->z_deep-6)*16-f->z16)/18,-10,10);
                if(front_grotto) cave_yaw_override=(out_dir>0) ? 184 : 328;
                if(!f->cave_ms) {
                    f->cave_phase=CAVE_EMERGE;
                    f->cave_ms=6200;
                    if(f->dir!=out_dir) start_turn(f,out_dir);
                    bubble_at(pcx+out_dir*16*10,pcy-16*14);
                    bubble_at(pcx+out_dir*16*4,pcy-16*24);
                }
            } else if(f->cave_phase==CAVE_EMERGE) {
                if(front_grotto) {
                    /* Stage 1: Swim STRAIGHT FORWARD out of the dark grotto mouth in Z while centered
                     * inside the open hole (3/4 viewer angle -> zero coral-rim overlap, zero pop!).
                     * Stage 2: Once cleanly IN FRONT of the coral rim (z <= z_front - 8), sweep out! */
                    if(f->z16>(pt->z_front-8)*16) {
                        tx=clamp((pcx-f->x)/18,-10,10);
                        ty=clamp((pcy+4*16-f->y)/20,-10,10);
                        vz_goal=clamp(((z_front_clear-4)*16-f->z16)/16,-22,12);
                        cave_yaw_override=(out_dir>0) ? 184 : 328;
                    } else {
                        int dx=pex-f->x, dy=pey-f->y;
                        int dist=abs(dx)+abs(dy);
                        if(f->dir!=out_dir) start_turn(f,out_dir);
                        tx=clamp(dx/22,-spd,spd);
                        if(abs(tx)<16) tx=out_dir*16;
                        ty=clamp(dy/24,-spd*2/3,spd*2/3);
                        vz_goal=clamp((z_front_clear*16-f->z16)/18,-14,14);
                        if(dist<56*16) {
                            f->cave_idx=-1; f->cave_phase=CAVE_NONE;
                            f->cave_ms=7500u+random_below(7500u);
                        }
                    }
                } else {
                    /* Side-arch tunnel (e.g. Coral Arch left stone tunnel):
                     * Stage 1: Emerge forward out of dark tunnel mouth to Mid-Plane (z_mid_lane) while inside opening.
                     * Stage 2: Glide horizontally out of tunnel, duck BEHIND front stone pillar, emerge into central valley! */
                    if(scene_has_mid && f->z16>(scene_z_mid-10)*16) {
                        tx=clamp((pcx-f->x)/18,-10,10);
                        ty=clamp((pcy-f->y)/20,-10,10);
                        vz_goal=clamp((z_mid_lane*16-f->z16)/15,-22,12);
                        cave_yaw_override=(out_dir>0) ? 180 : 332;
                    } else {
                        int dx=pex-f->x, dy=pey-f->y;
                        int dist=abs(dx)+abs(dy);
                        if(f->dir!=out_dir) start_turn(f,out_dir);
                        tx=clamp(dx/22,-spd,spd);
                        if(abs(tx)<16) tx=out_dir*16;
                        ty=clamp(dy/24,-spd*2/3,spd*2/3);
                        int z_em=(dist>72*16) ? z_mid_lane : (scene_has_mid ? z_mid_lane : z_front_clear);
                        vz_goal=clamp((z_em*16-f->z16)/16,-20,16);
                        if(dist<56*16) {
                            f->cave_idx=-1; f->cave_phase=CAVE_NONE;
                            f->cave_ms=7500u+random_below(7500u);
                        }
                    }
                }
                if(f->cave_idx>=0 && !f->cave_ms) {
                    f->cave_idx=-1; f->cave_phase=CAVE_NONE;
                    f->cave_ms=7000u+random_below(6500u);
                }
            }
        }
        int react_el=0;
        bool react_active=f->reaction && !flee && nearest<0;
        if(react_active) {
            int dur=(f->kind==PUFFER_ART) ? PUFF_MS : REACTION_MS;
            react_el=dur-(int)f->reaction;
            /* Trailing bubbles during species reactions */
            if((f->kind==0 || f->kind==8 || f->kind==28) &&
               ((react_el>=200 && react_el<200+dt) || (react_el>=460 && react_el<460+dt)))
                bubble_at(f->x-f->dir*34*16,f->y);
            if(f->kind==PUFFER_ART && react_el>=2550 && react_el<2550+dt) {
                bubble_at(f->x,f->y-14*16); bubble_at(f->x+12*16,f->y-24*16);
            }
            if(f->kind==17 && react_el>=140 && react_el<1050 && ((react_el%200)<dt)) {
                /* Pearl Gourami: rising stream of mouth bubbles */
                bubble_at(f->x+f->dir*22*16,f->y-6*16);
            }
            if((f->kind==16 || f->kind==21) &&
               ((react_el>=120 && react_el<120+dt) || (react_el>=280 && react_el<280+dt) || (react_el>=440 && react_el<440+dt))) {
                /* Mudskipper & Sole: seabed sand puffs */
                bubble_at(f->x-14*16,f->y+12*16); bubble_at(f->x+14*16,f->y+14*16);
            }
            if(f->kind==23 && ((react_el>=340 && react_el<340+dt) || (react_el>=740 && react_el<740+dt))) {
                /* Parrotfish: double sand-peck bubbles */
                bubble_at(f->x+f->dir*26*16,f->y+12*16);
            }
            if((f->kind==18 || f->kind==24) && react_el>=220 && react_el<220+dt) {
                bubble_at(f->x,f->y-8*16);
            }
        }
        if(f->spin_rem>0 && !flee && nearest<0) {
            /* Teal Reef Fish: carve a compact 3D elliptical water loop during 360° spin */
            tx=(cos256_1024(f->yaw)*28)/256;
            vz_goal=(-sin256_1024(f->yaw)*24)/256;
            ty=(sin256_1024(f->yaw)*18)/256;
        } else if(f->turn_ms && !flee) {
            /* Couple (vx, vz) directly to the fish's live 3D heading during U-turns so
             * the fish always swims nose-first along a real 3D arc (zero moonwalking). */
            int turn_spd=LV_MAX(10,f->speed*68/100);
            tx=(cos256_1024(f->yaw)*turn_spd)/256;
            vz_goal=(-sin256_1024(f->yaw)*turn_spd*75)/(256*100);
            if(react_active && f->kind==1) vz_goal+=14; /* Pink Koi retreats deeper */
            ty=ty/2;
        } else if(react_active && f->kind==0 && react_el<1250) {
            /* Orange Koi: arching upward leap -> graceful festive swoop */
            tx=f->dir*LV_MAX(38,f->speed*195/100);
            ty=(react_el<480) ? -22 : 12;
            vz_goal=-10;
        } else if(react_active && f->kind==1 && react_el<1400) {
            /* Pink Koi: shyly glides into background depth fog */
            vz_goal=clamp((72*16-f->z16)/18,-12,26);
        } else if(react_active && f->kind==2 && react_el<820) {
            /* Neon Tetra: brisk electric dart */
            tx=f->dir*LV_MAX(46,f->speed*180/100);
            ty=(react_el<340) ? -22 : 8;
            vz_goal=-10;
        } else if(react_active && f->kind==3 && react_el<1400) {
            /* Yellow Tang: dignified slow hover while flaring tall fins */
            tx=f->dir*4;
            ty=-4;
            vz_goal=clamp((-40*16-f->z16)/20,-20,12);
        } else if(react_active && f->kind==4 && react_el<1650) {
            /* Striped Angelfish: graceful stationary bow salute */
            tx=f->dir*3;
            ty=0;
            vz_goal=clamp((-42*16-f->z16)/20,-20,12);
        } else if(react_active && f->kind==PUFFER_ART && react_el<2500) {
            /* Pufferfish: hovers close to glass puffed up, staring at viewer */
            tx=f->dir*2;
            ty=-2;
            vz_goal=clamp((-58*16-f->z16)/18,-26,14);
        } else if(react_active && f->kind==7 && react_el<1650) {
            /* Clownfish: zooms up to front glass and hovers to tilt-greet */
            tx=f->dir*3;
            ty=0;
            vz_goal=clamp((-68*16-f->z16)/16,-30,14);
        } else if(react_active && f->kind==8 && react_el<1200) {
            /* Blue Tang: 180ms coiled wind-up -> explosive S-curve turbo burst */
            if(react_el<180) {
                tx=f->dir*4;
                ty=0;
            } else {
                tx=f->dir*LV_MAX(64,f->speed*205/100);
                ty=(wave((unsigned)(react_el-180)*256u/420u)*28)/256;
            }
            vz_goal=-12;
        } else if(react_active && (f->kind==9 || f->kind==11) && react_el<1550) {
            /* Betta & Lionfish: stately slow front-glass showcase */
            tx=f->dir*3;
            ty=(react_el<450) ? -8 : 2;
            vz_goal=clamp((-52*16-f->z16)/18,-22,12);
        } else if(react_active && f->kind==14 && react_el<1400) {
            /* Butterflyfish: holds tail-flash pause for 650ms then glides off */
            tx=(react_el<650) ? f->dir*3 : f->dir*LV_MAX(30,f->speed*140/100);
            ty=(react_el<500) ? -6 : 4;
            vz_goal=clamp((-44*16-f->z16)/20,-18,12);
        } else if(react_active && f->kind==25 && react_el<1450) {
            /* Flame Angelfish: spiraling upward climb then settle */
            tx=f->dir*10;
            ty=(react_el<750) ? -18 : 8;
            vz_goal=clamp((-48*16-f->z16)/18,-20,12);
        } else if(react_active && f->kind==10 && react_el<1250) {
            /* Guppy: lively colorful tail-flutter double hop */
            tx=f->dir*LV_MAX(38,f->speed*155/100);
            ty=(wave((unsigned)react_el*256u/440u)*24)/256;
            vz_goal=-14;
        } else if(react_active && f->kind==12 && react_el<1450) {
            /* Seahorse: vertical spiral bob up then gentle descent */
            tx=f->dir*3;
            ty=(react_el<720) ? -18 : 10;
            vz_goal=clamp((-48*16-f->z16)/18,-20,12);
        } else if(react_active && f->kind==17 && react_el<1450) {
            /* Pearl Gourami: hovers steadily blowing pearl bubble chain */
            tx=f->dir*4;
            ty=(react_el<550) ? -10 : 2;
            vz_goal=clamp((-46*16-f->z16)/20,-18,12);
        } else if(react_active && (f->kind==13 || f->kind==26) && react_el<1600) {
            /* Boxfish triple-nod & Ocean Sunfish roly-poly rocking near glass */
            tx=f->dir*2;
            ty=0;
            vz_goal=clamp((-56*16-f->z16)/18,-24,12);
        } else if(react_active && f->kind==15 && react_el<1150) {
            /* Zebra Danio: 3-beat lightning Z-zigzag reversal */
            tx=f->dir*70;
            ty=((react_el/320)&1) ? 38 : -38;
            vz_goal=-12;
        } else if(react_active && f->kind==16 && react_el<1450) {
            /* Mudskipper: springy hop up -> hover-peek -> plop back onto sand */
            tx=f->dir*4;
            ty=(react_el<340) ? -32 : (react_el<1050 ? 0 : 28);
            vz_goal=clamp((-46*16-f->z16)/18,-20,12);
        } else if(react_active && f->kind==21 && react_el<1500) {
            /* Sole: wavy sand hop (0..520ms) -> drop flat & hold camouflage still */
            if(react_el<520) {
                tx=f->dir*30;
                ty=-26;
            } else {
                tx=0;
                ty=24;
            }
            vz_goal=clamp((-36*16-f->z16)/20,-16,12);
        } else if(react_active && f->kind==18 && react_el<1300) {
            /* Redtail Black Shark: dramatic reverse power-slide brake & hold */
            tx=(react_el<380) ? -f->dir*24 : f->dir*2;
            ty=(react_el<460) ? -10 : 4;
            vz_goal=-14;
        } else if(react_active && f->kind==19 && react_el<1450) {
            /* Glass Catfish: ethereal translucent levitating glide */
            tx=f->dir*10;
            ty=-4;
            vz_goal=clamp((-46*16-f->z16)/20,-18,12);
        } else if(react_active && f->kind==22 && react_el<1550) {
            /* Blue-spotted Stingray: brief coil -> soaring wing-lift -> smooth glide */
            tx=f->dir*LV_MAX(42,f->speed*185/100);
            ty=(react_el<180) ? 6 : (react_el<920 ? -34 : 16);
            vz_goal=clamp((-48*16-f->z16)/18,-22,12);
        } else if(react_active && f->kind==23 && react_el<1400) {
            /* Parrotfish: steep nose-down double sand peck then cheerful lift */
            tx=f->dir*8;
            ty=(react_el<850) ? 28 : -22;
            vz_goal=-14;
        } else if(react_active && f->kind==27 && react_el<1200) {
            /* Silver Pomfret: crisp diagonal silver mirror bank sweep */
            tx=f->dir*LV_MAX(48,f->speed*165/100);
            ty=(react_el<540) ? -22 : 12;
            vz_goal=-16;
        } else if(react_active && f->kind==28 && react_el<1400) {
            /* Flying Fish: climb rapidly to water surface -> skim glide -> descend */
            tx=f->dir*LV_MAX(68,f->speed*165/100);
            if(react_el<520 && f->y>88*16) ty=-40;
            else if(react_el<1050) ty=0;
            else ty=18;
            vz_goal=-14;
        } else if(react_active && f->kind==29 && react_el<1600) {
            /* Silver Arowana: regal slow serpentine dragon sweep closer to front */
            tx=f->dir*LV_MAX(46,f->speed*180/100);
            ty=(wave((unsigned)react_el*256u/560u)*24)/256;
            vz_goal=clamp((-44*16-f->z16)/20,-18,12);
        } else if(luring && !f->burst) {
            vz_goal=clamp((-56*16-f->z16)/24,-28,28);
        } else if(f->cave_idx>=0) {
            /* vz_goal already driven smoothly by cave navigation state machine */
        } else if(!f->pause_ms) {
            int z_amp=LV_MAX(3,f->speed/5);
            vz_goal=(wave(clock_ms/64+(unsigned)i*47)*z_amp)/256;
            int z_px=f->z16/16;
            if(scene_is_3d && scene_portal_count) {
                int drole=fish_depth_role(f);
                int zf=(int)scene_portals[0].z_front;
                int zm=scene_has_mid ? (int)scene_z_mid : (zf+24);
                int z_lo, z_hi;
                if(drole==0) {
                    z_lo=zf-46; z_hi=zf-14;
                } else if(drole==1 && scene_has_mid) {
                    z_lo=zf+10; z_hi=zm-10;
                } else if(drole==2 && scene_has_mid) {
                    z_lo=zm+12; z_hi=zm+30;
                } else {
                    z_lo=zf-38; z_hi=zf-12;
                }
                if(z_px>z_hi) vz_goal-=clamp((z_px-z_hi)/3,1,12);
                else if(z_px<z_lo) vz_goal+=clamp((z_lo-z_px)/3,1,12);
                /* Probe ahead of the nose, not the centre. Swim above or
                 * below a short obstruction, turn only at a solid bank. */
                if(quiet && !f->entering && z_px>zf && !f->turn_ms && !f->turn_cd_ms &&
                   !f->spin_rem && !rotation_due && !f->reaction) {
                    int x=f->x/16-view_x()+f->dir*(fish_occ_half_w(f)+36+f->speed);
                    int y=f->y/16;
                    int limit=(z_px>zm ? 1 : 2);
                    if(scene_occ_at_box(x,y,12,12)>=limit) {
                        bool up=y>130 && scene_occ_at_box(x,y-52,14,14)<limit;
                        bool down=y<322 && scene_occ_at_box(x,y+52,14,14)<limit;
                        if(up || down) {
                            ty=up && (!down || y>=f->lane) ? -24 : 24;
                            tx=tx*2/3;
                        } else start_turn(f,-f->dir);
                    }
                }
            } else {
                /* Smooth proportional Z-wall spring (no discontinuous step chatter) */
                if(z_px>48) vz_goal-=clamp((z_px-48)/4,0,10);
                else if(z_px<-36) vz_goal+=clamp((-36-z_px)/4,0,10);
            }
        }
        /* Let the remaining swimmers leave deep lanes gradually. The
         * normal rock/leaf depth barrier below still gates each crossing. */
        if(scene_has_mid && f->cave_idx<0 && !flee &&
           ((dave_threat_active && diver_last_school) || regroup)) {
            int lane=(school_size(f) ? -26 : (int)scene_z_mid-23)*16;
            if(f->z16>lane) vz_goal=clamp((lane-f->z16)/20,-18,0);
            if(!dave_flee && !f->reaction) {
                int bank=linked && f->x>seam ? AQUARIUM_RIGHT_VIEW_X : 0;
                int dx=f->x/16-bank-W/2;
                if(abs(dx)>(regroup ? 165 : 270)) {
                    int inward=dx>0 ? -1 : 1;
                    tx=inward*clamp(abs(tx),24,48);
                    if(f->dir!=inward && !f->turn_ms) start_turn(f,inward);
                }
                if(regroup) tx=clamp(tx,-19,19);
                int clear_y=H/2+wave(clock_ms/45+(unsigned)i*47)/9;
                ty=clamp((clear_y*16-f->y)/24,-28,28);
            }
        }
        if(mermaid.song_ms && quiet && !regroup && !proj_near && !f->turn_ms)
            mermaid_dance(f,i,&tx,&ty);
        if(f->entering && quiet && !f->reaction && !f->turn_ms) {
            int inward=f->x<world_w()*8 ? 1 : -1;
            tx=inward*LV_MAX(18,abs(tx));
            if(f->dir!=inward) start_turn(f,inward);
        }
        if (f->burst && !flee) {
            f->vx=coast(f->vx,&f->burst_frac_x,dt);
            f->vy=coast(f->vy,&f->burst_frac_y,dt);
            f->burst=LV_MAX(0,f->burst-dt);
        } else {
            f->burst_frac_x=f->burst_frac_y=0;
            int inertia=flee ? 80 : ((f->turn_ms || f->spin_rem) ? 90 : 160);
            f->vx=approach(f->vx,tx,dt,inertia);
            f->vy=approach(f->vy,ty,dt,inertia);
            if(flee) f->burst=LV_MAX(0,f->burst-dt);
        }
        f->vz=(int16_t)approach(f->vz,vz_goal,dt,(f->turn_ms || f->spin_rem) ? 90 : 240);
        f->x+=f->vx*dt/33; f->y+=f->vy*dt/33;
        int z_prev=f->z16;
        int z_next=clamp(f->z16+f->vz*dt/33,-88*16,108*16);
        if(scene_is_3d && scene_portal_count) {
            /* Physical non-ghosting Z-barrier: a fish CANNOT cross an occluder's Z plane
             * while any part of its body overlaps that solid rock/coral layer! Eliminates 100% of popping. */
            int fx=f->x/16-view_x(), fy=f->y/16;
            int hw=fish_occ_half_w(f), hh=fish_occ_half_h(f);
            uint8_t occ=scene_occ_at_box(fx,fy,hw,hh);
            int zf16=(int)scene_portals[0].z_front*16;
            int zm16=scene_has_mid ? (int)scene_z_mid*16 : zf16;
            if(occ>=2u) {
                if(z_prev>zf16 && z_next<=zf16) { z_next=zf16+3*16; if(f->vz<0) f->vz=0; }
                else if(z_prev<=zf16 && z_next>zf16) { z_next=zf16-3*16; if(f->vz>0) f->vz=0; }
            }
            if(scene_has_mid && occ>=1u) {
                if(z_prev>zm16 && z_next<=zm16) { z_next=zm16+3*16; if(f->vz<0) f->vz=0; }
                else if(z_prev<=zm16 && z_next>zm16) { z_next=zm16-3*16; if(f->vz>0) f->vz=0; }
            }
        }
        f->z16=(int16_t)z_next;
        int spd_xz=abs(f->vx)+abs(f->vz)*3/4;
        if(!f->turn_ms && !f->spin_rem) {
            int base_yaw=f->dir>0 ? 0 : 512;
            if(react_active && f->kind==PUFFER_ART && react_el>120 && react_el<2450) {
                /* Pufferfish turns full front face toward viewer (safely inside own mirror side) */
                f->yaw_target=(int16_t)(f->dir>0 ? 248 : 264);
            } else if(react_active && f->kind==7 && react_el>80 && react_el<1600) {
                /* Clownfish turns eager peek-a-boo 3/4-front face toward viewer */
                f->yaw_target=(int16_t)(f->dir>0 ? 204 : 308);
            } else if(react_active && f->kind==4 && react_el>80 && react_el<1600) {
                /* Angelfish angles graciously 3/4 toward viewer during bow */
                f->yaw_target=(int16_t)(f->dir>0 ? 58 : 454);
            } else if(react_active && (f->kind==13 || f->kind==16) && react_el>80 && react_el<1500) {
                /* Boxfish & Mudskipper turn curious 3/4 front face toward viewer */
                f->yaw_target=(int16_t)(f->dir>0 ? 184 : 328);
            } else if(react_active && (f->kind==9 || f->kind==11 || f->kind==12 || f->kind==27) && react_el>80 && react_el<1450) {
                /* Betta, Lionfish, Seahorse, Pomfret: showy 3/4 display toward viewer */
                f->yaw_target=(int16_t)(f->dir>0 ? 124 : 388);
            } else if(react_active && (f->kind==14 || f->kind==25) && react_el>80 && react_el<1450) {
                /* Butterflyfish & Flame Angel: bright side-3/4 flank presentation */
                f->yaw_target=(int16_t)(f->dir>0 ? 78 : 434);
            } else if(react_active && f->kind==26 && react_el>80 && react_el<1550) {
                /* Ocean Sunfish: playful buoyant 3D side-to-side rocking */
                int rock=(wave((unsigned)(react_el-80)*256u/740u)*84)/256;
                f->yaw_target=(int16_t)((base_yaw+(f->dir>0 ? abs(rock) : -abs(rock)))&1023);
            } else if(cave_yaw_override>=0) {
                f->yaw_target=(int16_t)cave_yaw_override;
            } else if(cave_peeking) {
                /* Fish peeking from dark cave/porthole angles gently 3/4 toward viewer */
                f->yaw_target=(int16_t)(f->dir>0 ? 64 : 448);
            } else if(!f->pause_ms && (f->vx*f->dir)>4 && (!quiet || f->reaction)) {
                int raw=atan2_1024(-f->vz,f->vx);
                int dev=((raw-base_yaw+1536)&1023)-512;
                /* During active Z-intent (lure, tap reaction, food, flee) allow smooth
                 * 3/4 view with hysteresis so discrete turnaround frames never chatter. */
                dev=clamp(dev,-64,64);
                int cur_dev=((f->yaw-base_yaw+1536)&1023)-512;
                int thresh=(abs(cur_dev)>=32) ? 20 : 42;
                if(abs(dev)<thresh) dev=0;
                f->yaw_target=(int16_t)((base_yaw+dev)&1023);
            } else {
                /* Quiet horizontal cruising holds crisp side profile (zero 1-frame
                 * 4<->3/5 angle flicker); depth still animates smoothly via scale & fog. */
                f->yaw_target=(int16_t)base_yaw;
            }
        }
        int pitch_goal=(species_allows_pitch(f->kind) && !f->turn_ms && !f->spin_rem)
            ? clamp(f->vy*110/LV_MAX(26,spd_xz),-96,96) : 0;
        if(react_active && !f->turn_ms && !f->spin_rem) {
            if(f->kind==0 && react_el<1250) {
                /* Orange Koi: high arching leap nose-up -> graceful swoop */
                pitch_goal=(react_el<480) ? -68 : 26;
            } else if(f->kind==3 && react_el<1400) {
                /* Yellow Tang: proud upward fin-flare tilt (negative pitch = nose up) */
                pitch_goal=-82;
            } else if(f->kind==4 && react_el<1750) {
                /* Striped Angelfish: gentle lift (-24) -> deep polite bow (+94) -> return */
                pitch_goal=(react_el<320) ? -24 : (react_el<1180 ? 94 : 0);
            } else if(f->kind==7 && react_el>=180 && react_el<1600) {
                /* Clownfish: cheerful double head-nod greeting */
                pitch_goal=(wave((unsigned)(react_el-180)*256u/580u)*80)/256;
            } else if((f->kind==9 || f->kind==25) && react_el<1500) {
                /* Betta & Flame Angel: proud nose-up showcase */
                pitch_goal=(f->kind==25) ? -58 : -44;
            } else if(f->kind==12 && react_el<1400) {
                /* Seahorse: cute forward curl-up nod */
                pitch_goal=58;
            } else if(f->kind==13 && react_el>=140 && react_el<1550) {
                /* Boxfish: adorable crisp triple head-nod */
                pitch_goal=(wave((unsigned)(react_el-140)*256u/420u)*78)/256;
            } else if(f->kind==16 && react_el<1350) {
                /* Mudskipper: springy head-up peek */
                pitch_goal=(react_el<1050) ? -72 : 24;
            } else if(f->kind==17 && react_el<1400) {
                /* Pearl Gourami: nose-up bubble-blowing tilt */
                pitch_goal=-62;
            } else if(f->kind==18 && react_el<1250) {
                /* Redtail Black Shark: sharp reverse power-slide nose-up pitch */
                pitch_goal=-88;
            } else if(f->kind==22 && react_el<1450) {
                /* Blue-spotted Stingray: soaring upward wing takeoff angle */
                pitch_goal=(react_el<880) ? -76 : 22;
            } else if(f->kind==23 && react_el<1400) {
                /* Parrotfish: steep downward double sand-pecking pitch */
                pitch_goal=(react_el<900) ? (76+(wave((unsigned)react_el*256u/400u)*32)/256) : -24;
            } else if(f->kind==26 && react_el<1600) {
                /* Ocean Sunfish: slow buoyant pitch rocking */
                pitch_goal=(wave((unsigned)react_el*256u/780u)*52)/256;
            } else if(f->kind==28 && react_el<1300) {
                /* Flying Fish: steep climb (-74) -> level surface wing-skim (0) -> glide down */
                pitch_goal=(react_el<520) ? -74 : (react_el<1050 ? 0 : 22);
            }
        }
        f->pitch3d=(int16_t)approach(f->pitch3d,pitch_goal,dt,react_active ? 105 : 150);
        if ((f->x<64*16 && f->vx<0) || (f->x>(world_w()-64)*16 && f->vx>0)) {
            if(auto_rotation_enabled() && !f->entering && !school_size(f) && !managing_fish &&
               departing_fish<0 && (int32_t)(clock_ms-next_rotation)>=0 &&
               !f->reaction && !luring && !shark.active && !aquarium_dave_is_visible()) {
                departing_fish=i;
                int next=linked ? -1 : next_replacement();
                prefetch_kind=next<0 ? -1 : kind_for(next);
                start_turn(f,f->vx<0 ? -1 : 1);
                f->vx=f->dir*LV_MAX(34,abs(f->vx));
                f->vy=0;
                continue;
            }
            f->x=clamp(f->x,64*16,(world_w()-64)*16);
            f->spin_rem=0;
            start_turn(f,f->x==64*16 ? 1 : -1);
            f->vx=0;
        } else if (abs(f->vx)>6 && !f->turn_ms && !f->spin_rem) {
            int vdir=f->vx>0 ? 1 : -1;
            if(!quiet) {
                if(vdir!=f->dir) start_turn(f,vdir);
            } else if((f->vx*f->dir)<-8 && !f->turn_cd_ms) {
                start_turn(f,vdir);
            }
        }
        f->y=clamp(f->y,74*16,(H-72)*16);
        /* Species-authentic tail-beat cadence: small/agile fish beat faster,
         * large koi & angelfish glide with longer strokes, hover still fans gently. */
        int base_beat=(f->kind==2 || f->kind==7) ? 148 :
                      (f->kind==6) ? 156 :
                      (f->kind==3 || f->kind==5) ? 122 : 96;
        int react_beat=0;
        if(react_active) {
            if(f->kind==0 || f->kind==8 || f->kind==29) react_beat=165;
            else if(f->kind==5 || f->kind==24) react_beat=155;
            else if(f->kind==PUFFER_ART || f->kind==10 || f->kind==15) react_beat=180;
            else if(f->kind==7 || f->kind==13 || f->kind==18 || f->kind==21 || f->kind==22 || f->kind==28) react_beat=135;
            else if(f->kind==2 || f->kind==9 || f->kind==27) react_beat=140;
            else react_beat=95;
        }
        int beat=base_beat+spd_xz*2+(f->turn_ms ? 46 : 0)+(f->pause_ms ? -28 : 0)+react_beat;
        if(beat<68) beat=68;
        f->phase=(f->phase+beat*dt/350)&255;
    }
    if (!following() && (aquarium_dave_is_active() || aquarium_dave_is_visible())) {
        int fn=diver_school(true);
        int remaining=0;
        for(int j=0;j<fn;++j) remaining+=!dview[j].eaten;
        diver_last_school=aquarium_dave_challenge() && remaining<=5;
        dave_portal_view_t pview[SCENE_MAX_PORTALS];
        int pn=scene_is_3d ? (int)LV_MIN(navigation_count(),SCENE_MAX_PORTALS) : 0;
        int vx_base=view_x();
        for (int p=0;p<pn;++p) {
            pview[p]=(dave_portal_view_t){
                .cx=vx_base+scene_portals[p].cx, .cy=scene_portals[p].cy,
                .exit_x=vx_base+scene_portals[p].exit_x, .exit_y=scene_portals[p].exit_y
            };
        }
        dave_shark_view_t sview={
            .active=shark.active, .exiting=shark.exiting,
            .x16=shark.x, .y16=shark.y, .vx=shark.vx, .vy=shark.vy
        };
        dave_step_out_t dout;
        aquarium_dave_step(dt, world_w(), H, dview, fn, pview, pn, &sview, PUFFER_ART, &dout);
        dave_threat_active=dout.dave_threat_active;
        dave_threat_x16=dout.threat_x16;
        dave_threat_y16=dout.threat_y16;
        dave_threat_dir=dout.threat_dir;
        dave_aim_target=dout.aim_target_idx;
        dave_proj_danger=dout.proj_danger;
        dave_proj_x16=dout.proj_x16;
        dave_proj_y16=dout.proj_y16;
        dave_proj_vx16=dout.proj_vx16;
        dave_proj_vy16=dout.proj_vy16;
        for (int b=0;b<dout.bubble_count && b<4;++b) bubble_at(dout.bubble_x16[b],dout.bubble_y16[b]);
        for (int r=0;r<dout.ripple_count && r<2;++r) ripple_at(dout.ripple_x[r],dout.ripple_y[r],dout.ripple_scare[r]);
        if (dout.sfx_id>=0) play_sfx((aquarium_sfx_t)dout.sfx_id);
        if (dout.has_toast) toast_show(font ? dout.toast_zh : dout.toast_en, dout.toast_ms);
        if (dout.puffer_hit_idx>=0 && dout.puffer_hit_idx<fish_count) {
            fish_t *pf=&fish[dout.puffer_hit_idx];
            pf->reaction=PUFF_MS; pf->pause_ms=0; pf->burst=600;
            pf->cave_idx=-1; pf->cave_phase=CAVE_NONE;
        }
        if (dout.sleep_fish_idx>=0 && dout.sleep_fish_idx<fish_count) {
            fish_t *sf=&fish[dout.sleep_fish_idx];
            sf->sleep_ms=dout.sleep_ms;
            sf->alert_ms=0; sf->evade_mode=FISH_EVADE_NONE;
            sf->cave_idx=-1; sf->cave_phase=CAVE_NONE;
            sf->vx/=3; sf->vy=0;
        }
        if (dout.shock_fish_idx>=0 && dout.shock_fish_idx<fish_count) {
            fish_t *zf=&fish[dout.shock_fish_idx];
            zf->shock_ms=dout.shock_ms;
            zf->alert_ms=0; zf->evade_mode=FISH_EVADE_NONE;
            zf->cave_idx=-1; zf->cave_phase=CAVE_NONE;
            zf->vx/=4; zf->vy=0;
        }
        if (dout.pull_fish_idx>=0 && dout.pull_fish_idx<fish_count) {
            fish_t *tf=&fish[dout.pull_fish_idx];
            tf->x=clamp(dout.pull_x16,48*16,(world_w()-48)*16);
            tf->y=clamp(dout.pull_y16,74*16,(H-72)*16);
            tf->cave_idx=-1; tf->cave_phase=CAVE_NONE; tf->pause_ms=0;
            if (dout.pull_thrash) tf->phase=(tf->phase+22)&255;
        }
        if (dout.escape_fish_idx>=0 && dout.escape_fish_idx<fish_count) {
            fish_t *ef=&fish[dout.escape_fish_idx];
            ef->burst=950;
            ef->vx=(ef->x>=world_w()*8 ? 1 : -1)*76;
            ef->vy=-18;
            ef->alert_ms=1600;
            ef->evade_mode=FISH_EVADE_FLEE;
        }
        if (dout.dodge_fish_idx>=0 && dout.dodge_fish_idx<fish_count) {
            fish_t *df=&fish[dout.dodge_fish_idx];
            df->burst=750;
            df->vx=(df->x>=dave_threat_x16 ? 1 : -1)*74;
            df->vy=(df->y>H*8 ? -64 : 64);
            df->alert_ms=1600;
            df->evade_mode=FISH_EVADE_ZIGZAG;
            bubble_at(df->x,df->y);
        }
        if (dout.shark_tranq_hit && shark.active) shark.exiting=true;
        if (dout.caught_mask) {
            int k_wait=0;
            for (int i=0;i<fn;++i) {
                if ((dout.caught_mask & (UINT64_C(1)<<i)) && !swimmer_hidden(i)) {
                    int slot=swimmer_slot(i);
                    if(slot>=0) {
                        shark.school_caught|=1u<<slot;
                        shark.return_ms=900;
                        ++k_wait;
                        continue;
                    }
                    if(i>=fish_count) continue;
                    fish[i].eaten_ms=(uint16_t)(2800+k_wait*900);
                    fish[i].sleep_ms=0;
                    fish[i].shock_ms=0;
                    fish[i].alert_ms=0;
                    fish[i].evade_mode=FISH_EVADE_NONE;
                    fish[i].cave_idx=-1;
                    fish[i].cave_phase=CAVE_NONE;
                    ++k_wait;
                }
            }
            if (k_wait) {
                refresh_dave();
                state_change();
            }
        }
        if (dout.finished) {
            int wait = 1100;
            for (int i = 0; i < fish_count; ++i) {
                if (fish[i].eaten_ms) {
                    fish[i].eaten_ms = (uint16_t)wait;
                    wait += 700;
                }
            }
            refresh_dave();
            state_change();
        }
    } else {
        dave_threat_active=dave_proj_danger=false;
        dave_aim_target=-1;
    }
}

static void spawn_right_fish(void)
{
    for(int i=FISH_N;i<AQUARIUM_LEGACY_DUAL_FISH;++i) {
        int n=i-FISH_N,x=1480+n*182,y=116+(n*67)%194;
        int dir=n%2 ? 1 : -1;
#ifdef CONFIG_AQUARIUM
        int atlas_n=aquarium_3d_atlas_species();
        if(atlas_n>0 && atlas_n<AQUARIUM_SPECIES_COUNT) {
            int kind=n%atlas_n;
            int id=next_individual(kind);
            if(id<0) id=kind;
            fish[i]=make_fish(id,x,y,dir,22+n,i*27);
            continue;
        }
#endif
        int id=FIRST_NEW_SPECIES+n;
        while(id==AQUARIUM_RETIRED_EEL_ID || in_tank(id,i)) id=(id+1)%AQUARIUM_INDIVIDUAL_COUNT;
        fish[i]=make_fish(id,x,y,dir,20+n,i*27);
    }
}

static void seed_habitat(void)
{
    const scene_profile_t *sp = &scene_profiles[scene < AQUARIUM_SCENE_COUNT ? scene : 0u];
    static const int xs[FISH_N] = { 238, 976, 621, 697, 763, 1090, 378, 850, 515 };
    static const int sizes[FISH_N] = { 30, 28, 19, 20, 24, 24, 23, 22, 22 };
    static const int pond_x[FISH_N]={337,536,590,716,919,269,746,1035,1041};
    static const int pond_y[FISH_N]={184,270,120,235,165,284,328,95,209};
    for (int i = 0; i < FISH_N; ++i) {
        int id = (int)sp->roster[i];
        const swim_profile_t *p = &swim_profiles[kind_for(id)];
        int y = p->lane_min + (int)((unsigned)(i * 37 + 19) % (unsigned)(p->lane_max - p->lane_min + 1));
        int dir = (i == 1 || i == 5 || i == 7 || id==15) ? -1 : 1;
        if(scene==AQUARIUM_SCENE_JADE) dir=(id==0 || id==2 || id==9 || id==22) ? 1 : -1;
        fish[i] = make_fish(id, scene ? xs[i] : pond_x[i], scene ? y : pond_y[i], dir, sizes[i], i * 27);
        fish[i].speed = clamp(fish[i].speed * (int)sp->speed_pct / 100, 9, 44);
    }
    fish_count = FISH_N;
}

static void apply_scene_habitat_roster(void)
{
    if (catalogue_mode || saved_roster_count != AUTO_ROSTER || following() || shark.active || aquarium_dave_is_active()) return;
    seed_habitat();
    if (linked && role == AQUARIUM_ROLE_LEFT) {
        spawn_right_fish();
        fish_count = AQUARIUM_LEGACY_DUAL_FISH;
    }
    departing_fish = -1;
    next_rotation = clock_ms + ROTATION_MS;
    refresh_quantities();
}

/* One canonical individual per live species. Stagger rows within each pane
 * so the initial population straddles the seam without hiding behind it. */
static void populate_catalogue(void)
{
    catalogue_mode=true;
    total_cache=-1;
    departing_fish=-1;
    fish_count=0;
    for(int kind=0;kind<AQUARIUM_SPECIES_ID_LIMIT;++kind) {
        if(kind==AQUARIUM_RETIRED_EEL_ID) continue;
        const int side=fish_count%2, slot=fish_count/2;
        const int col=slot%5, row=(slot/5+col+side)%3;
        const int x=side*AQUARIUM_RIGHT_VIEW_X+116+col*247+row*29;
        const swim_profile_t *p=&swim_profiles[kind];
        int y=clamp(96+row*105+(kind*17)%39,p->lane_min,p->lane_max);
        int start_x=kind==2 ? 555 : kind==15 ? AQUARIUM_RIGHT_VIEW_X+755 : x;
        int dir=kind==2 ? 1 : kind==15 ? -1 : (slot+side)%2 ? -1 : 1;
        fish[fish_count++]=make_fish(kind,start_x,y,dir,
                                     20+kind%6,(kind*67)&255);
    }
    reset_fish_caves(true);
    refresh_quantities();
}

static void change_link(bool enabled)
{
    int offset=view_x();
    last_applied_seq=0;
    reset_mermaid();
    remote_diver=(aquarium_sync_diver_t){0};
    if(aquarium_dave_is_visible()) {
        aquarium_dave_reset(false,aquarium_dave_get_caught());
        state_change();
    }
    linked=enabled;
    refresh_dave();
    shark=(shark_t){0};
    shark_bone=(aquarium_sync_bone_t){0};
    for(int i=0;i<fish_count;++i) fish[i].eaten_ms=0;
    refresh_shark();
    clam_bubbled=false;
    if(enabled) {
        memcpy(solo_fish,fish,sizeof(solo_fish));
        solo_fish_count=fish_count;
        solo_scene=scene;
    } else {
        if(catalogue_mode && role==AQUARIUM_ROLE_LEFT) {
            memcpy(fish,solo_fish,sizeof(solo_fish));
            fish_count=solo_fish_count;
            for(int i=0;i<fish_count;++i) fish[i].bond=fish_bonds[fish[i].individual];
        }
        catalogue_mode=false;
        total_cache=-1;
        if(role==AQUARIUM_ROLE_LEFT && scene!=solo_scene) apply_scene_habitat_roster();
    }
    if(enabled && role==AQUARIUM_ROLE_RIGHT) {
        saved_fed=fed; saved_affinity=affinity; saved_theme=theme; saved_scene=scene;
        saved_local_valid=true;
    } else if(!enabled && saved_local_valid) {
        fed=saved_fed; affinity=saved_affinity;
        memcpy(fish,solo_fish,sizeof(solo_fish));
        fish_count=solo_fish_count;
        offset=0;
        saved_local_valid=false;
        if(theme!=saved_theme) { theme=saved_theme; refresh_theme_value(); }
        if(scene!=saved_scene) { scene=saved_scene; refresh_scene_value(); }
    }
    /* The right tank loads its wing with the first snapshot, so a different
     * remote scene does not cause two consecutive TF reads. */
    if(!following()) { render_backdrop(); reset_eco_fx(); }
    remote_poses=false;
    slave_sfx_seen=remote_lure=luring=false;
    departing_fish=-1;
    next_rotation=clock_ms+ROTATION_MS;
    thought_until=0;
    lv_obj_add_flag(thought,LV_OBJ_FLAG_HIDDEN);
    if(enabled) {
        if(role==AQUARIUM_ROLE_LEFT) {
            if(aquarium_link_has_catalogue()) populate_catalogue();
            else if(saved_roster_count==AUTO_ROSTER) {
                spawn_right_fish();
                fish_count=AQUARIUM_LEGACY_DUAL_FISH;
            } else for(int i=1;i<fish_count;i+=2) {
                fish[i].x+=AQUARIUM_RIGHT_VIEW_X*16;
            }
        }
        if(!catalogue_mode && !following()) reset_fish_caves(false);
        last_sync_push_ms=clock_ms-33u;
        toast_show(font ? "双缸已连通" : "Dual tank linked",1800);
    } else {
        if(saved_roster_count==AUTO_ROSTER) fish_count=FISH_N;
        for(int i=0;i<fish_count;++i) {
            int x=fish[i].x-offset*16;
            /* Keep on-screen fish in place; fold off-screen fish back apart. */
            int span=(W-128)*16, relative=(x-64*16)%(2*span);
            if(relative<0) relative+=2*span;
            fish[i].x=64*16+(relative<=span ? relative : 2*span-relative);
            if(role==AQUARIUM_ROLE_RIGHT) {
                const swim_profile_t *p=&swim_profiles[fish[i].kind];
                fish[i].speed=p->speed; fish[i].lane=clamp(fish[i].y/16,p->lane_min,p->lane_max);
                fish[i].burst=fish[i].satiety=0;
            }
        }
        crab_x=clamp(crab_x-offset*16,700*16,1040*16);
        memset(food,0,sizeof(food)); memset(ripples,0,sizeof(ripples));
        memset(bubbles+AMBIENT_N,0,sizeof(bubbles[0])*(BUBBLE_N-AMBIENT_N));
        reset_fish_caves(false);
        toast_show(font ? "已回到单缸" : "Link lost - single tank",1800);
    }
    refresh_quantities();
}

static void publish_world(void)
{
    aquarium_sync_state_t s={0};
    s.seq=++link_state_seq; s.clock_ms=clock_ms; s.fed=fed; s.affinity=affinity;
    s.theme=theme; s.scene_tag=(uint8_t)(scene+1u); s.luring=luring; s.lure_x=lure_x; s.lure_y=lure_y;
    s.crab_x16=crab_x; s.crab_dir=crab_dir; s.clam_ms=clam_ms;
    s.species=s.roster=true;
    s.catalogue=catalogue_mode;
    s.sfx_seq=master_sfx_seq; s.sfx_id=master_sfx_id; s.fish_count=fish_count;
    for(int i=0;i<fish_count;++i) {
        const fish_t *f=&fish[i];
        s.fish[i]=(aquarium_sync_fish_t){
            f->x,f->y,f->vx,f->vy,f->size,f->kind,f->dir,f->phase,
            f->bond,f->reaction,f->individual,f->touch_seq,
            .yaw=f->yaw, .pitch=f->pitch3d, .roll=f->roll3d,
            /* Round toward the far plane so a fish just behind a leaf stays behind it. */
            .depth=(f->z16+(f->z16>0 ? 15 : 0))/16, .turning=f->turn_ms!=0
        };
        if(f->kind==PUFFER_ART) s.puff_ms=f->reaction;
        if(f->eaten_ms) s.eaten_mask|=1u<<i;
    }
    s.shark_flags=shark.active | (shark.exiting<<1) | ((shark.dir<0)<<2) | (shark.jaw<<3);
    s.school_caught=shark.school_caught;
    s.shark_yaw=shark.yaw;
    s.shark_depth=shark.depth;
    s.shark_phase=shark.phase;
    s.shark_eaten=shark.eaten_count;
    s.shark_x=shark.x/16; s.shark_y=shark.y/16; s.shark_vx=shark.vx; s.shark_vy=shark.vy;
    s.bone=shark_bone;
    for(int i=0;i<FOOD_N;++i) if(food[i].age) {
        const particle_t *p=&food[i];
        s.food[s.food_count++]=(aquarium_sync_food_t){p->x,p->y,p->age};
    }
    for(int i=0;i<RIPPLE_N;++i) if(ripples[i].age) {
        const ripple_t *r=&ripples[i];
        s.ripples[s.ripple_count++]=(aquarium_sync_ripple_t){r->x,r->y,r->age,r->scare};
    }
    if(catalogue_mode && aquarium_link_has_diver()) aquarium_dave_snapshot(&s.diver);
    s.mermaid=mermaid;
    aquarium_link_publish_state(&s);
}

/* Compatibility with an older master that only transmits XY. */
static int16_t panorama_right_depth(int sx,int kind)
{
    int weight=clamp(sx-150,0,440);
    int lane=kind%5;
    int z=(lane==0 || lane==3) ? -24 : (lane==1 ? 58 : 27);
    if(kind==3) z=29; /* Yellow tang swims behind the lower branch. */
    if(kind==6 || kind==7) z=-24;
    return (int16_t)(-22*16+(z+22)*16*weight/440+wave(clock_ms/48+kind*83)*weight/1400);
}

static void apply_world(const aquarium_sync_state_t *s,bool snap)
{
    last_applied_seq=s->seq;
    remote_poses=s->poses;
    bool bg_dirty=snap;
    if(theme!=s->theme) { theme=s->theme; refresh_theme_value(); bg_dirty=true; }
    if(s->scene_tag>=1u && s->scene_tag<=AQUARIUM_SCENE_COUNT && scene!=(unsigned)(s->scene_tag-1u)) {
        scene=(unsigned)(s->scene_tag-1u);
        refresh_scene_value();
        bg_dirty=true;
    }
    if(bg_dirty) { render_backdrop(); reset_eco_fx(); }
    fed=s->fed; affinity=s->affinity;
    int previous_clam=clam_ms;
    crab_x=s->crab_x16; crab_dir=s->crab_dir; clam_ms=s->clam_ms;
    poll_clam_bubbles(previous_clam,snap);
    luring=s->luring; lure_x=s->lure_x; lure_y=s->lure_y;
    if(slave_sfx_seen && slave_last_sfx_seq!=s->sfx_seq) aquarium_sound_play((aquarium_sfx_t)s->sfx_id);
    slave_sfx_seen=true; slave_last_sfx_seq=s->sfx_seq;
    bool shark_was_active=shark.active;
    shark.active=(s->shark_flags&1)!=0;
    shark.exiting=(s->shark_flags&2)!=0;
    shark.dir=s->shark_flags&4 ? -1 : 1;
    shark.jaw=s->shark_flags>>3; shark.phase=s->shark_phase; shark.eaten_count=s->shark_eaten;
    bool was_singing=mermaid.song_ms!=0, present=mermaid.dir!=0;
    if(mermaid_art_data && s->mermaid.song_ms && (!was_singing || s->mermaid.song_ms>mermaid.song_ms+500))
        aquarium_sound_play(AQUARIUM_SFX_SONG);
    receive_mermaid(s->mermaid,snap);
    if(present!=(mermaid.dir!=0)) refresh_mermaid();
    remote_diver=s->diver;
    remote_diver_age=0;
    shark.school_caught=s->hunt ? s->school_caught : 0;
    shark.depth=s->hunt ? s->shark_depth : 0;
    int yaw=shark.dir>0 ? 0 : 512;
    shark.yaw=s->hunt ? s->shark_yaw : yaw;
    shark.turn_ms=shark.yaw!=yaw;
    shark.x=s->shark_x*16; shark.y=s->shark_y*16; shark.vx=s->shark_vx; shark.vy=s->shark_vy;
    shark_bone=s->bone;
    if(shark_was_active!=shark.active) refresh_shark();
    school_clock_offset=s->clock_ms-clock_ms;
    bool changed=fish_count!=s->fish_count || catalogue_mode!=s->catalogue;
    if(catalogue_mode!=s->catalogue) total_cache=-1;
    catalogue_mode=s->catalogue;
    int previous_count=fish_count;
    fish_count=s->fish_count;
    for(int i=0;i<fish_count;++i) {
        fish_t *f=&fish[i]; const aquarium_sync_fish_t *n=&s->fish[i];
        /* Keep the remote touch identity when mirroring an older left tank. */
        int kind=n->kind==AQUARIUM_RETIRED_EEL_ID ? SOLE_ID : n->kind;
        bool fresh=i>=previous_count || f->individual!=n->individual || f->kind!=kind;
        changed|=fresh;
        bool touched=n->reaction && (fresh || f->touch_seq!=n->touch_seq);
        int dx=n->x16-f->x,dy=(int)n->y16-f->y;
        if(snap || fresh || abs(dx)+abs(dy)>48*16) { f->x=n->x16; f->y=n->y16; }
        else { f->x+=dx*3/4; f->y+=dy*3/4; }
        if(s->poses) {
            /* Receiving a full pose also recovers midway through a turn after packet loss. */
            f->dir=n->dir;
            f->yaw=f->yaw_target=n->yaw;
            f->draw_dir=(n->yaw>256 && n->yaw<768) ? -1 : 1;
            f->turn_ms=n->turning ? 1 : 0;
            f->spin_rem=0;
            f->pitch3d=n->pitch;
            f->roll3d=n->roll;
            f->z16=n->depth*16;
        } else {
            if(snap || fresh) {
                f->dir=f->draw_dir=n->dir;
                f->turn_ms=f->spin_rem=0;
                f->yaw=f->yaw_target=n->dir>0 ? 0 : 512;
                f->roll3d=f->pitch3d=0;
            } else start_turn(f,n->dir);
            if(scene_is_3d && scene_portal_count) {
                int sx=f->x/16-view_x();
                int z_clear=((int)scene_portals[0].z_front-22)*16;
                if(scene_has_mid && scene_right_wing && s->catalogue)
                    f->z16=panorama_right_depth(sx,kind);
                else if(fresh || (sx<260 && f->z16>z_clear)) f->z16=(int16_t)z_clear;
            }
        }
        f->vx=n->vx; f->vy=n->vy; f->size=n->size; f->kind=kind; f->phase=n->phase;
        f->individual=n->individual; f->bond=n->bond; f->reaction=n->reaction; f->touch_seq=n->touch_seq;
        f->eaten_ms=(s->eaten_mask>>i)&1u;
        if(s->species && !snap && touched && f->x/16>=view_x() && f->x/16<view_x()+W) {
            reaction_bubbles(i);
            hide_crab_thought();
        }
    }
    if(changed) refresh_quantities();
    memset(food,0,sizeof(food)); memset(ripples,0,sizeof(ripples));
    for(unsigned i=0;i<s->food_count;++i) food[i]=(particle_t){s->food[i].x16,s->food[i].y16,s->food[i].age,9};
    for(unsigned i=0;i<s->ripple_count;++i) ripples[i]=(ripple_t){s->ripples[i].x,s->ripples[i].y,s->ripples[i].age,s->ripples[i].scare};
}

static void predict_world(int dt)
{
    clock_ms+=(unsigned)dt;
    if(shark.active) {
        shark.x+=shark.vx*dt/33;
        shark.y+=shark.vy*dt/33;
        shark.phase=(shark.phase+(36+abs(shark.vx)*3/5)*dt/360)&255;
    }
    for(int i=0;i<fish_count;++i) {
        fish_t *f=&fish[i];
        if(f->eaten_ms) continue;
        if(!remote_poses) advance_turn(f,dt);
        f->x=clamp(f->x+f->vx*dt/33,-EXIT_X*16,(AQUARIUM_WORLD_W+EXIT_X)*16);
        f->y=clamp(f->y+f->vy*dt/33,74*16,(H-72)*16);
        bool flee=shark.active && !shark.exiting &&
                  abs(f->x-shark.x)+abs(f->y-shark.y)<340*16;
        f->phase=(f->phase+(80+abs(f->vx)*3+(flee ? 60 : 0))*dt/350)&255;
        f->reaction=LV_MAX(0,f->reaction-dt);
    }
    int previous_clam=clam_ms;
    clam_ms=(clam_ms+dt)%CLAM_CYCLE_MS;
    if(slave_sfx_seen) poll_clam_bubbles(previous_clam,false);
    for(int i=0;i<FOOD_N;++i) if(food[i].age) {
        food[i].age=LV_MAX(0,food[i].age-dt); food[i].y+=food[i].speed*dt/33;
    }
    for(int i=0;i<RIPPLE_N;++i) ripples[i].age=LV_MAX(0,ripples[i].age-dt);
    step_eco_fx(dt);
    for(int i=0;i<BUBBLE_N;++i) if(bubbles[i].age) {
        particle_t *b=&bubbles[i];
        b->y-=b->speed*dt/33;
        b->x+=wave(clock_ms/16+i*21)*dt/2800;
        if(i>=AMBIENT_N) b->age=LV_MAX(0,b->age-dt);
        if(b->y<46*16) {
            if(i>=AMBIENT_N) b->age=0;
            else b->y=seabed(view_x()+b->x/16)*16;
        }
    }
}

static void remote_tap(const aquarium_sync_event_t *e)
{
    if(!e->arg || e->arg==AQUARIUM_TAP_CRAB) {
        int id=creature_at(e->world_x,e->y);
        if(!e->arg || id==CRAB_ID) tap_creature(id);
        return;
    }
    for(int i=0;i<active_fish_n();++i) {
        const fish_t *f=&fish[i];
        if(f->eaten_ms) continue;
        int target=f->individual+1+(f->individual>=AQUARIUM_INDIVIDUAL_COUNT);
        if(target!=e->arg) continue;
        if(aquarium_dave_is_active() && !hunting_fish()) {
            int count=place_schoolmates(), best=140, pick=-1;
            for(int j=0;j<count;++j) {
                if((j<fish_count ? j : school_owner[j-fish_count])!=i || !reachable_prey(j)) continue;
                const fish_t *m=swimmer(j);
                int d=abs(m->x/16-e->world_x)+abs(m->y/16-e->y);
                if(d<best) { best=d; pick=j; }
            }
            if(pick>=0) aquarium_dave_order_fish(pick);
            return;
        }
        if(abs(f->x/16-e->world_x)<175 && abs(f->y/16-e->y)<126) tap_creature(i);
        return;
    }
}

static void set_light_target(int value)
{
    if(value==brightness) return;
    brightness=(uint8_t)value;
#ifdef CONFIG_AQUARIUM
    devkit_backlight_set_percent(brightness);
#endif
    refresh_brightness();
    state_change();
}

void aquarium_set_brightness(int percent)
{
    if(!root || percent<AQUARIUM_MIN_BRIGHTNESS || percent>AQUARIUM_MAX_BRIGHTNESS) return;
    set_light_target(percent);
    /* Only a local slider action is sent. Never echo a received setting. */
    if(linked) aquarium_link_send_event(AQUARIUM_EVT_BRIGHTNESS,percent,view_x(),0);
}

static void apply_remote_events(void)
{
    aquarium_sync_event_t e;
    if(remote_lure && (uint32_t)(clock_ms-remote_lure_at)>=450u) { remote_lure=false; set_lure_world(0,0,false); }
    for(unsigned i=0;i<12 && aquarium_link_pop_event(&e);++i) {
        switch(e.kind) {
        case AQUARIUM_EVT_FEED: feed_world(e.world_x,e.y); break;
        case AQUARIUM_EVT_SCARE: scare_world(e.world_x,e.y); break;
        case AQUARIUM_EVT_TAP: remote_tap(&e); break;
        case AQUARIUM_EVT_SHARK: launch_shark(true); break;
        case AQUARIUM_EVT_MERMAID: mermaid_action(e.arg,e.world_x); break;
        case AQUARIUM_EVT_SHARK_TAP: divert_shark(e.world_x,e.y); break;
        case AQUARIUM_EVT_QUANTITY: update_roster(e.arg&127,(e.arg&AQUARIUM_MORE_FISH)!=0,true); break;
        case AQUARIUM_EVT_LURE:
            remote_lure=e.arg!=0; remote_lure_at=clock_ms; set_lure_world(e.world_x,e.y,remote_lure); break;
        case AQUARIUM_EVT_BRIGHTNESS: set_light_target(e.arg); break;
        case AQUARIUM_EVT_THEME: aquarium_cycle_theme(); break;
        case AQUARIUM_EVT_SCENE:
            if(e.arg>=1u && e.arg<=AQUARIUM_SCENE_COUNT) aquarium_set_scene((int)e.arg-1);
            else aquarium_cycle_scene();
            break;
        default: break;
        }
    }
}

int aquarium_brightness(void) { return brightness; }

void aquarium_step(uint32_t dt_ms)
{
    if (!root) return;
    bool ready=role!=AQUARIUM_ROLE_SOLO && aquarium_link_is_connected();
    bool changed=ready!=linked;
    if(changed) change_link(ready);
    /* An older hello can arrive before the catalogue capability. */
    else if(linked && role==AQUARIUM_ROLE_LEFT && !catalogue_mode && aquarium_link_has_catalogue())
        populate_catalogue();
    const int dt=(int)LV_MIN(dt_ms,66u);
    if(shark_bone.age) {
        unsigned age=shark_bone.age+(unsigned)dt;
        shark_bone.age=age<AQUARIUM_BONE_MS ? age : 0;
    }
    if(linked) apply_remote_events();
    if(following()) {
        aquarium_sync_state_t s;
        if(remote_diver.state && (remote_diver_age+=dt)>480) remote_diver.state=0;
        predict_mermaid(dt);
        predict_world(dt);
        if(aquarium_link_take_state(&s)) apply_world(&s,changed || !slave_sfx_seen);
        else if(changed) { render_backdrop(); reset_eco_fx(); }
    } else {
        if(dt) simulate(dt);
        if(linked && clock_ms-last_sync_push_ms>=33u) { last_sync_push_ms=clock_ms; publish_world(); }
    }
    if (toast_until && (int32_t)(clock_ms-toast_until)>=0) {
        toast_until=0;
        lv_obj_add_flag(toast,LV_OBJ_FLAG_HIDDEN);
    }
    track_thought();
    if(managing_fish) update_thumbnails();
    state_poll();
    draw_live();
}

int aquarium_theme(void) { return (int)theme; }

void aquarium_set_theme(int selected)
{
    if (!root || selected<0 || selected>=AQUARIUM_THEME_COUNT || (unsigned)selected==theme) return;
    /* Daylight AQSC already holds the unmodified pixels and decoded masks. */
    bool reuse_day=scene_is_3d && theme==AQUARIUM_THEME_DAY;
    theme=(unsigned)selected;
    refresh_theme_value();
    state_change();
    if(reuse_day) {
        tint_backdrop();
        reset_frame();
    } else render_backdrop();
    toast_show(font ? theme_labels[theme] : theme_ascii[theme],1800);
    track_thought();
    draw_live();
}

void aquarium_cycle_theme(void)
{
    if(following()) { aquarium_link_send_event(AQUARIUM_EVT_THEME,0,view_x(),0); return; }
    aquarium_set_theme((aquarium_theme()+1)%AQUARIUM_THEME_COUNT);
}

int aquarium_scene(void) { return (int)scene; }

void aquarium_set_scene(int selected)
{
    if (!root || selected<0 || selected>=AQUARIUM_SCENE_COUNT || (unsigned)selected==scene) return;
    aquarium_dave_cancel_target();
    scene=(unsigned)selected;
    scene_saved_explicit=true;
    refresh_scene_value();
    state_change();
    render_backdrop();
    reset_eco_fx();
    apply_scene_habitat_roster();
    reset_fish_caves(true);
    char note[64];
    snprintf(note,sizeof(note),font ? "场景 %u/%u · %s" : "Scene %u/%u: %s",
             scene+1u,(unsigned)AQUARIUM_SCENE_COUNT,
             font ? scene_labels[scene] : scene_ascii[scene]);
    toast_show(note,1800);
    track_thought();
    draw_live();
}

void aquarium_cycle_scene(void)
{
    if(following()) { aquarium_link_send_event(AQUARIUM_EVT_SCENE,0,view_x(),0); return; }
    aquarium_set_scene((aquarium_scene()+1)%AQUARIUM_SCENE_COUNT);
}

bool aquarium_dave_enabled(void) { return aquarium_dave_is_active(); }
bool aquarium_dave_visible(void) { return following() ? remote_diver.state!=0 : aquarium_dave_is_visible(); }
unsigned aquarium_dave_caught(void) { return aquarium_dave_get_caught(); }
void aquarium_dave_stats(unsigned *caught, unsigned *misses, uint32_t *tools_used_mask)
{
    aquarium_dave_get_stats(caught, misses, tools_used_mask);
}

void aquarium_set_dave(bool enabled)
{
    if (!root || following() || enabled==aquarium_dave_is_active()) return;
    if(enabled && linked && (!catalogue_mode || !aquarium_link_has_diver())) {
        toast_show(font ? "请先更新右缸" : "Update right tank",1600);
        return;
    }
    if (enabled && !shark.active) {
        shark.school_caught=0;
        for (int i=0;i<active_fish_n();++i) {
            fish[i].eaten_ms=0;
        }
    } else if (!enabled) {
        int wait=1100;
        for (int i=0;i<active_fish_n();++i) {
            if (fish[i].eaten_ms) { fish[i].eaten_ms=(uint16_t)wait; wait+=700; }
        }
    }
    diver_last_school=false;
    aquarium_dave_set_active(enabled);
    refresh_dave();
    state_change();
    play_sfx(AQUARIUM_SFX_SPLASH);
    const char *mode=aquarium_dave_challenge() ? (font ? "清缸挑战" : "Clear the tank")
        : (font ? "休闲捕鱼 · 最多 4 条" : "Short dive · Up to 4");
    toast_show(enabled ? mode
                       : (font ? "戴夫收工上浮" : "Dave surfacing"), 1800);
    draw_live();
}

void aquarium_toggle_dave(void)
{
    aquarium_set_dave(!aquarium_dave_is_active());
}

void aquarium_get_stats(int *fish_total,int *pellet_count,int *fed_total,int *ripple_count)
{
    if (fish_total) *fish_total=root ? active_fish_n() : 0;
    if (fed_total) *fed_total=(int)fed;
    if (pellet_count) {
        *pellet_count=0;
        for (int i=0;i<FOOD_N;++i) *pellet_count+=food[i].age>0;
    }
    if (ripple_count) {
        *ripple_count=0;
        for (int i=0;i<RIPPLE_N;++i) *ripple_count+=ripples[i].age>0;
    }
}

uint32_t aquarium_species_mask(void)
{
    uint32_t kinds=0;
    for(int i=0;i<fish_count;++i) kinds|=1u<<fish[i].kind;
    return kinds;
}

/* Mean RGB of the 40x56 inner-edge patch, without fish or animated light. */
uint32_t aquarium_edge_rgb(void)
{
    if(!painted_backdrop || !bg) return 0;
    unsigned r=0,g=0,b=0;
    const int start=following() ? 0 : W-40;
    for(int y=32;y<88;++y) for(int x=start;x<start+40;++x) {
        unsigned c=bg[y*W+x];
        r+=c>>11; g+=(c>>5)&63; b+=c&31;
    }
    return (r*255/(31*40*56)<<16)|(g*255/(63*40*56)<<8)|(b*255/(31*40*56));
}
int aquarium_role(void) { return role; }
bool aquarium_is_linked(void) { return linked; }
uint32_t aquarium_link_snapshot(int *offset, bool *right_wing)
{
    *offset=view_x();
    *right_wing=scene_right_wing;
    return !linked ? 0 : following() ? last_applied_seq : link_state_seq;
}
void aquarium_set_role(int selected)
{
    static const char *const zh[]={"单缸模式","左缸 · 等待连入","右缸 · 正在寻找"};
    static const char *const en[]={"Solo mode","Left - waiting","Right - searching"};
    if(!root || (unsigned)selected>=AQUARIUM_ROLE_COUNT || (int)role==selected) return;
    if(linked) change_link(false);
    role=(aquarium_role_t)selected;
    aquarium_link_set_role(role);
    state_change(); refresh_role();
    toast_show(font ? zh[role] : en[role],1800);
}
void aquarium_cycle_role(void) { aquarium_set_role((aquarium_role()+1)%AQUARIUM_ROLE_COUNT); }

static void drawer_move(void *obj,int32_t offset)
{
    drawer_offset=(int)offset;
    /* Desk-style wipe: keep the cards fixed and let the parent clip them. */
    lv_obj_set_width(obj,offset);
    if (offset) lv_obj_remove_flag(obj,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj,LV_OBJ_FLAG_HIDDEN);
}

static void drawer_set(bool open)
{
    if (drawer_open==open) return;
    drawer_open=open;
    tap_valid=false;
    if(open) refresh_theme_value();
    lv_anim_delete(drawer,drawer_move);
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim,drawer);
    lv_anim_set_exec_cb(&anim,drawer_move);
    lv_anim_set_values(&anim,drawer_offset,open ? DRAWER_W : 0);
    lv_anim_set_duration(&anim,open ? 240 : 190);
    lv_anim_set_path_cb(&anim,lv_anim_path_ease_out);
    lv_anim_start(&anim);
}

static void create_species_menu(void);

static void species_move(void *obj,int32_t offset)
{
    species_offset=offset;
    lv_obj_set_y(obj,offset-SPECIES_H);
    if(offset) lv_obj_remove_flag(obj,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj,LV_OBJ_FLAG_HIDDEN);
}

static void species_set(bool open)
{
    if(managing_fish==open) return;
    if(!species_menu && !open) return;
    if(!species_menu) create_species_menu();
    managing_fish=open;
    tap_valid=false;
    if(open) {
        drawer_set(false);
        refresh_quantities();
        lv_obj_move_foreground(species_menu);
    }
    lv_anim_delete(species_menu,species_move);
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim,species_menu);
    lv_anim_set_exec_cb(&anim,species_move);
    lv_anim_set_values(&anim,species_offset,open ? SPECIES_H+SPECIES_Y : 0);
    lv_anim_set_duration(&anim,190);
    lv_anim_set_path_cb(&anim,lv_anim_path_ease_out);
    lv_anim_start(&anim);
}

static void touch(lv_event_t *event)
{
#ifdef CONFIG_AQUARIUM
    if (aquarium_usb_busy()) return;
#endif
    lv_event_code_t code=lv_event_get_code(event);
    if (code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING && code!=LV_EVENT_RELEASED && code!=LV_EVENT_PRESS_LOST) return;
    lv_indev_t *indev=lv_event_get_indev(event);
    if (!indev) return;
    lv_point_t point;
    lv_indev_get_point(indev,&point);
    uint32_t now=lv_tick_get();
    if(code==LV_EVENT_PRESSED) {
        pressed=point; press_time=now; dragged=touch_luring=false; pressing=true;
        start_edge=(point.x<MENU_EDGE ? EDGE_LEFT : 0) | (point.y<MENU_EDGE ? EDGE_TOP : 0);
        /* Keep a tap that starts during the wipe from feeding on release. */
        if(drawer_open || drawer_offset) start_edge|=EDGE_DRAWER;
    } else if(code==LV_EVENT_PRESS_LOST) {
        pressing=tap_valid=false; start_edge=0;
        if(touch_luring) { touch_luring=false; aquarium_set_lure(0,0,false); }
    } else if(pressing) {
        int dx=point.x-pressed.x, dy=point.y-pressed.y, distance=abs(dx)+abs(dy);
        unsigned elapsed=now-press_time;
        if(start_edge) {
            if (code==LV_EVENT_RELEASED) {
                pressing=tap_valid=false;
                int edge=start_edge;
                start_edge=0;
                if((edge&EDGE_TOP) && dy>=MENU_SWIPE && dy>abs(dx)) species_set(true);
                else if((edge&EDGE_LEFT) && dx>=MENU_SWIPE && dx>abs(dy)) {
                    species_set(false);
                    drawer_set(true);
                }
                else if(distance<=14 && managing_fish) species_set(false);
                else if((edge&EDGE_DRAWER) && (distance<=14 || (dx<=-MENU_SWIPE && -dx>abs(dy))))
                    drawer_set(false);
            }
            return;
        }
        if(managing_fish || species_offset) {
            if(code==LV_EVENT_RELEASED) {
                pressing=false;
                if(distance<=14) species_set(false);
            }
            return;
        }
        if(!dragged && !touch_luring && distance>56 && elapsed<200) {
            aquarium_scare_at(point.x,point.y);
            dragged=true; tap_valid=false;
        } else if(!dragged && (elapsed>=180 || touch_luring)) {
            touch_luring=true;
            if(code!=LV_EVENT_RELEASED) aquarium_set_lure(point.x,point.y,true);
            tap_valid=false;
        }
        if(code==LV_EVENT_RELEASED) {
            const bool gesture=dragged || touch_luring;
            pressing=false;
            if(touch_luring) { touch_luring=false; aquarium_set_lure(0,0,false); }
            if(gesture) return;
            if(aquarium_tap_creature(point.x,point.y)) { tap_valid=false; return; }
            if(tap_valid && now-tap_time<=320u && abs(point.x-last_tap.x)+abs(point.y-last_tap.y)<84) {
                aquarium_scare_at(point.x,point.y); tap_valid=false;
            } else {
                aquarium_feed_at(point.x,point.y);
                tap_valid=true; tap_time=now; last_tap=point;
            }
        }
    }
}

static void drawer_touch(lv_event_t *event)
{
#ifdef CONFIG_AQUARIUM
    if (aquarium_usb_busy()) return;
#endif
    lv_event_code_t code=lv_event_get_code(event);
    if (code!=LV_EVENT_PRESSED && code!=LV_EVENT_RELEASED) return;
    lv_indev_t *indev=lv_event_get_indev(event);
    if (!indev) return;
    lv_point_t point;
    lv_indev_get_point(indev,&point);
    if (code==LV_EVENT_PRESSED) {
        drawer_press_ms=lv_tick_get();
        drawer_down=point;
        return;
    }
    uintptr_t input=(uintptr_t)lv_event_get_user_data(event);
    int dx=point.x-drawer_down.x, dy=point.y-drawer_down.y;
    if (drawer_open && dx<=-MENU_SWIPE && -dx>abs(dy)) { drawer_set(false); return; }
    if (abs(dx)+abs(dy)>14) return;
    if (!drawer_open) return;
    if (lv_obj_has_state(lv_event_get_current_target_obj(event), LV_STATE_DISABLED)) return;
    if (input==DRAWER_CLOSE || input==DRAWER_MERMAID || input==DRAWER_SHARK || input==DRAWER_DAVE)
        drawer_set(false);
    if (input==DRAWER_SOUND) aquarium_toggle_mute();
    else if (input==DRAWER_THEME) aquarium_cycle_theme();
    else if (input==DRAWER_LINK) aquarium_cycle_role();
    else if (input==DRAWER_MERMAID) {
        bool calling=!mermaid.dir;
        aquarium_toggle_mermaid();
        if(calling && !mermaid_art_data) toast_show(font ? "请检查 TF 卡美人鱼素材" : "Check mermaid.bin on SD",2400);
        else if(calling) toast_show(font ? "点美人鱼共舞 · 点水面引路" : "Tap her to dance or tap the surface to guide",2800);
    }
    else if (input==DRAWER_SHARK) aquarium_trigger_shark();
    else if (input==DRAWER_SCENE) aquarium_cycle_scene();
    else if (input==DRAWER_DAVE) {
        if(!aquarium_dave_enabled()) aquarium_dave_set_challenge(lv_tick_elaps(drawer_press_ms)>=650);
        aquarium_toggle_dave();
    }
}

static void create_drawer(void);
static void label_style(lv_obj_t *label);

static void release_fonts(lv_font_t *base,lv_font_t *menu,lv_font_t *heading,void *data)
{
    if(base) lv_tiny_ttf_destroy(base);
    if(menu) lv_tiny_ttf_destroy(menu);
    if(heading) lv_tiny_ttf_destroy(heading);
    free(data);
}

/* The full MiSans file is larger than the spare heap. Share cached TF pages
 * across the three sizes. Never retain an open FAT handle across a remount. */
enum { FONT_PAGE=2048, FONT_SETS=64, FONT_WAYS=2 };
typedef struct {
    uint32_t size, generation;
    uint16_t tag[FONT_SETS][FONT_WAYS];
    uint8_t victim[FONT_SETS];
    uint8_t bytes[FONT_SETS][FONT_WAYS][FONT_PAGE];
} font_cache_t;
typedef struct { font_cache_t *cache; uint32_t pos; } font_cursor_t;
static lv_fs_drv_t font_drive;

static void *font_open(lv_fs_drv_t *drv,const char *path,lv_fs_mode_t mode)
{
    if(!drv->user_data || mode!=LV_FS_MODE_RD || strcmp(path,"misans.ttf")) return NULL;
    font_cursor_t *cursor=malloc(sizeof(*cursor));
    if(cursor) *cursor=(font_cursor_t){drv->user_data,0};
    return cursor;
}

static lv_fs_res_t font_close(lv_fs_drv_t *drv,void *handle)
{
    (void)drv;
    free(handle);
    return LV_FS_RES_OK;
}

static const uint8_t *font_page(font_cache_t *cache,unsigned page)
{
    unsigned set=page%FONT_SETS;
    for(unsigned slot=0;slot<FONT_WAYS;++slot) {
        if(cache->tag[set][slot]==page+1u) {
            cache->victim[set]=slot^1u;
            return cache->bytes[set][slot];
        }
    }
#ifdef CONFIG_AQUARIUM
    if(cache->generation!=codex_sd0_generation() || !storage_device_ready()) return NULL;
#endif
    unsigned slot=cache->victim[set];
    uint8_t *buf=cache->bytes[set][slot];
    const uint32_t offset=page*FONT_PAGE;
    const uint32_t len=LV_MIN(cache->size-offset,(uint32_t)FONT_PAGE);
    bool sd=false,locked=false;
    FILE *fp=open_asset_ex("aq_misans.ttf",&sd,&locked);
    if(!fp) return NULL;
    cache->tag[set][slot]=0;
#ifdef CONFIG_AQUARIUM
    sd=sd && cache->generation==codex_sd0_generation() && flen(fp)==cache->size;
#endif
    bool ok=sd && !fseek(fp,(long)offset,SEEK_SET) && read_exact_file(fp,buf,len);
    close_asset_ex(fp,locked);
    if(!ok) return NULL;
    cache->tag[set][slot]=(uint16_t)(page+1u);
    cache->victim[set]=slot^1u;
    return buf;
}

static lv_fs_res_t font_read(lv_fs_drv_t *drv,void *handle,void *out,uint32_t len,uint32_t *got)
{
    (void)drv;
    font_cursor_t *c=handle;
    *got=0;
    while(*got<len && c->pos<c->cache->size) {
        const uint8_t *p=font_page(c->cache,c->pos/FONT_PAGE);
        if(!p) break;
        unsigned off=c->pos%FONT_PAGE;
        uint32_t n=LV_MIN(len-*got,LV_MIN(FONT_PAGE-off,c->cache->size-c->pos));
        memcpy((uint8_t *)out+*got,p+off,n);
        c->pos+=n;
        *got+=n;
    }
    /* TinyTTF stream callbacks do not propagate short reads. */
    if(*got<len) {
        memset((uint8_t *)out+*got,0,len-*got);
        return LV_FS_RES_FS_ERR;
    }
    return LV_FS_RES_OK;
}

static lv_fs_res_t font_seek(lv_fs_drv_t *drv,void *handle,uint32_t pos,lv_fs_whence_t origin)
{
    (void)drv;
    font_cursor_t *c=handle;
    if(origin==LV_FS_SEEK_CUR) pos+=c->pos;
    else if(origin==LV_FS_SEEK_END) pos+=c->cache->size;
    else if(origin!=LV_FS_SEEK_SET) return LV_FS_RES_INV_PARAM;
    c->pos=LV_MIN(pos,c->cache->size);
    return pos==c->pos ? LV_FS_RES_OK : LV_FS_RES_INV_PARAM;
}

static lv_fs_res_t font_tell(lv_fs_drv_t *drv,void *handle,uint32_t *pos)
{
    (void)drv;
    *pos=((font_cursor_t *)handle)->pos;
    return LV_FS_RES_OK;
}

static font_cache_t *open_tf_font(void)
{
    bool sd=false,locked=false;
    FILE *fp=open_asset_ex("aq_misans.ttf",&sd,&locked);
    if(!fp) return NULL;
    uint32_t generation=0;
#ifdef CONFIG_AQUARIUM
    uint32_t len=flen(fp);
    generation=codex_sd0_generation();
#else
    uint32_t len=!fseek(fp,0,SEEK_END) ? (uint32_t)ftell(fp) : 0;
    rewind(fp);
#endif
    uint8_t magic[4];
    bool ok=sd && len>2u*1024*1024 && len<=AQUARIUM_FONT_MAX_BYTES &&
            read_exact_file(fp,magic,4) && !memcmp(magic,"\0\1\0\0",4);
    close_asset_ex(fp,locked);
    if(!ok) return NULL;
    if(!lv_fs_get_drv('Q')) {
        lv_fs_drv_init(&font_drive);
        font_drive.letter='Q';
        font_drive.open_cb=font_open;
        font_drive.close_cb=font_close;
        font_drive.read_cb=font_read;
        font_drive.seek_cb=font_seek;
        font_drive.tell_cb=font_tell;
        lv_fs_drv_register(&font_drive);
    }
    if(lv_fs_get_drv('Q')!=&font_drive) return NULL;
    font_cache_t *cache=malloc(sizeof(*cache));
    if(!cache) return NULL;
    memset(cache->tag,0,sizeof(cache->tag));
    memset(cache->victim,0,sizeof(cache->victim));
    cache->size=len;
    cache->generation=generation;
    return cache;
}

unsigned aquarium_font_bytes(void) { return (unsigned)font_bytes; }

/* Keep existing labels and fonts valid until the replacement is ready. */
static void release_thumbnails(void);
static void close_asset_menu(void)
{
    if (species_menu) {
        lv_anim_delete(species_menu, species_move);
        lv_obj_delete(species_menu);
        species_menu = species_list = species_total = NULL;
        memset(amount_label, 0, sizeof(amount_label));
        memset(minus_btn, 0, sizeof(minus_btn));
        memset(plus_btn, 0, sizeof(plus_btn));
    }
    release_thumbnails();
    managing_fish=pressing=tap_valid=false;
    start_edge=species_offset=0;
    if(touch_luring) { touch_luring=false; aquarium_set_lure(0,0,false); }
    toast_until=thought_until=0;
    lv_obj_add_flag(toast,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(thought,LV_OBJ_FLAG_HIDDEN);
}

static bool load_font(bool reload)
{
    font_cache_t *cache=open_tf_font();
    if(reload && !cache) return false;
    size_t len=cache ? cache->size : 0;
    bool is_sd=cache!=NULL;
    void *data=cache;
    lv_font_t *base=NULL,*menu=NULL,*heading=NULL;
    if(cache) {
        font_drive.user_data=cache;
        base=lv_tiny_ttf_create_file("Q:misans.ttf",18);
        if(base) menu=lv_tiny_ttf_create_file("Q:misans.ttf",22);
        if(menu) heading=lv_tiny_ttf_create_file("Q:misans.ttf",26);
        font_drive.user_data=NULL;
    } else {
        /* A missing TF card uses the small recovery font. Also accept legacy
         * SD subsets during an in-place upgrade, before the full file arrives. */
        data=aquarium_load_asset_bytes("aq_misans.ttf",2*1024*1024,&len,&is_sd);
        if(!data || len<64) { free(data); return false; }
        base=lv_tiny_ttf_create_data(data,len,18);
        if(base) menu=lv_tiny_ttf_create_data(data,len,22);
        if(menu) heading=lv_tiny_ttf_create_data(data,len,26);
    }
    if(!heading) {
        release_fonts(base,menu,heading,data);
        return false;
    }
    if(reload) close_asset_menu();
    lv_font_t *old_font=font, *old_menu=menu_font, *old_heading=menu_heading_font;
    void *old_data=font_data;
    font=base; menu_font=menu; menu_heading_font=heading;
    font_data=data; font_bytes=len;
    asset_font_source=is_sd ? 2u : 1u;
    if(drawer) {
        lv_anim_delete(drawer,drawer_move);
        lv_obj_delete(drawer);
        create_drawer();
        lv_obj_move_to_index(drawer,1);
        label_style(toast);
        label_style(thought);
    }
    release_fonts(old_font,old_menu,old_heading,old_data);
    return true;
}

static void hud_style(lv_obj_t *obj,int radius)
{
    lv_obj_set_style_radius(obj,radius,0);
    lv_obj_set_style_bg_color(obj,lv_color_hex(0x102d3a),0);
    lv_obj_set_style_bg_opa(obj,LV_OPA_70,0);
    lv_obj_set_style_border_width(obj,1,0);
    lv_obj_set_style_border_color(obj,lv_color_hex(0xd3eee8),0);
    lv_obj_set_style_border_opa(obj,LV_OPA_40,0);
}

static void label_style(lv_obj_t *label)
{
    lv_obj_set_style_text_font(label,font ? font : lv_font_get_default(),0);
    lv_obj_set_style_text_color(label,lv_color_hex(0xeaf7ef),0);
}

static void refresh_role(void)
{
    static const char *const zh[]={"单缸","左缸","右缸"};
    static const char *const en[]={"Solo","Left","Right"};
    if(role_label) lv_label_set_text(role_label,font ? zh[role] : en[role]);
}

static void refresh_mute(void)
{
    if(!mute_label) return;
    bool off=aquarium_is_muted();
    lv_label_set_text(mute_label,font ? (off ? "关" : "开") : (off ? "Off" : "On"));
    lv_obj_invalidate(sound_icon);
}

static void icon_path(lv_layer_t *layer,int x,int y,const lv_point_t *points,unsigned count)
{
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color=lv_color_hex(0xa5e6d8);
    line.width=2;
    line.round_start=line.round_end=true;
    for (unsigned i=1;i<count;++i) {
        line.p1=(lv_point_precise_t){x+points[i-1].x,y+points[i-1].y};
        line.p2=(lv_point_precise_t){x+points[i].x,y+points[i].y};
        lv_draw_line(layer,&line);
    }
}

static void draw_toolbar_icon(lv_event_t *event)
{
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target_obj(event),&area);
    lv_layer_t *layer=lv_event_get_layer(event);
    int x=area.x1,y=area.y1;
    switch ((uintptr_t)lv_event_get_user_data(event)) {
    case DRAWER_LIGHT: {
        lv_draw_arc_dsc_t sun;
        lv_draw_arc_dsc_init(&sun);
        sun.center=(lv_point_t){x+14,y+12};
        sun.radius=6; sun.width=2; sun.color=lv_color_hex(0xffdf8d);
        sun.start_angle=0; sun.end_angle=360;
        lv_draw_arc(layer,&sun);
        static const lv_point_t rays[][2]={
            {{14,1},{14,3}},{{14,21},{14,23}},{{3,12},{5,12}},{{23,12},{25,12}},
            {{6,4},{8,6}},{{20,18},{22,20}},{{6,20},{8,18}},{{20,6},{22,4}}
        };
        for(unsigned i=0;i<8;++i) icon_path(layer,x,y,rays[i],2);
        break;
    }
    case DRAWER_CLOSE: {
        static const lv_point_t cross[][2]={{{7,5},{21,19}},{{7,19},{21,5}}};
        for(unsigned i=0;i<2;++i) icon_path(layer,x,y,cross[i],2);
        break;
    }
    case DRAWER_PANEL: {
        static const lv_point_t star[]={{10,3},{13,10},{20,13},{13,16},{10,23},{7,16},{1,13},{7,10},{10,3}};
        static const lv_point_t glint[][2]={{{22,1},{22,7}},{{19,4},{25,4}}};
        icon_path(layer,x,y,star,sizeof(star)/sizeof(*star));
        for(unsigned i=0;i<2;++i) icon_path(layer,x,y,glint[i],2);
        break;
    }
    case DRAWER_THEME: {
        lv_draw_arc_dsc_t sun;
        lv_draw_arc_dsc_init(&sun);
        sun.center=(lv_point_t){x+14,y+15};
        sun.radius=6;
        sun.width=2;
        sun.color=lv_color_hex(0xffe5aa);
        sun.start_angle=180;
        sun.end_angle=360;
        lv_draw_arc(layer,&sun);
        static const lv_point_t wave_line[]={{2,20},{7,19},{13,21},{19,19},{26,20}};
        static const lv_point_t rays[][2]={{{14,2},{14,4}},{{5,6},{7,8}},{{21,8},{23,6}},{{3,14},{5,14}},{{23,14},{25,14}}};
        for (unsigned i=0;i<sizeof(rays)/sizeof(*rays);++i) icon_path(layer,x,y,rays[i],2);
        icon_path(layer,x,y,wave_line,sizeof(wave_line)/sizeof(*wave_line));
        break;
    }
    case DRAWER_LINK: {
        static const lv_point_t one[]={{7,5},{21,5},{21,18},{7,18},{7,5}};
        static const lv_point_t left[]={{1,7},{11,7},{11,17},{1,17},{1,7}};
        static const lv_point_t right[]={{17,7},{27,7},{27,17},{17,17},{17,7}};
        static const lv_point_t join[]={{11,12},{17,12}};
        static const lv_point_t highlight[]={{4,12},{8,12}};
        if(role==AQUARIUM_ROLE_SOLO) icon_path(layer,x,y,one,5);
        else {
            icon_path(layer,x,y,left,5); icon_path(layer,x,y,right,5); icon_path(layer,x,y,join,2);
            icon_path(layer,x+(role==AQUARIUM_ROLE_RIGHT ? 16 : 0),y,highlight,2);
        }
        break;
    }
    case DRAWER_MERMAID: {
        static const lv_point_t tail[]={{2,4},{9,5},{14,10},{18,5},{25,3},{22,10},{16,13},{16,17},{20,21},{13,20},{11,16},{11,13},{5,10},{2,4}};
        icon_path(layer,x,y,tail,sizeof(tail)/sizeof(*tail));
        break;
    }
    case DRAWER_SHARK: {
        static const lv_point_t fin[]={{3,16},{8,12},{13,6},{21,3},{19,10},{21,16}};
        static const lv_point_t wave[]={{2,18},{8,16},{14,19},{20,16},{26,18}};
        icon_path(layer,x,y,wave,sizeof(wave)/sizeof(*wave));
        icon_path(layer,x,y,fin,sizeof(fin)/sizeof(*fin));
        break;
    }
    case DRAWER_SCENE: {
        /* 3D cave archway icon: outer stone dome + inner dark tunnel arch + seabed base */
        static const lv_point_t outer[]={{3,20},{4,11},{9,5},{14,4},{19,5},{24,11},{25,20}};
        static const lv_point_t inner[]={{9,20},{9,14},{12,11},{16,11},{19,14},{19,20}};
        static const lv_point_t base[]={{2,20},{26,20}};
        icon_path(layer,x,y,outer,sizeof(outer)/sizeof(*outer));
        icon_path(layer,x,y,inner,sizeof(inner)/sizeof(*inner));
        icon_path(layer,x,y,base,sizeof(base)/sizeof(*base));
        break;
    }
    case DRAWER_DAVE: {
        /* Scuba mask + snorkel icon */
        static const lv_point_t mask[]={{3,10},{5,8},{19,8},{21,10},{21,16},{18,19},{14,17},{10,17},{6,19},{3,16},{3,10}};
        static const lv_point_t snorkel[]={{24,4},{24,18},{20,21}};
        static const lv_point_t strap[]={{1,12},{3,12}};
        icon_path(layer,x,y,mask,sizeof(mask)/sizeof(*mask));
        icon_path(layer,x,y,snorkel,sizeof(snorkel)/sizeof(*snorkel));
        icon_path(layer,x,y,strap,sizeof(strap)/sizeof(*strap));
        break;
    }
    default: {
        static const lv_point_t speaker[]={{2,9},{7,9},{13,4},{13,20},{7,15},{2,15},{2,9}};
        static const lv_point_t near[]={{17,8},{19,10},{19,14},{17,16}};
        static const lv_point_t far[]={{21,5},{24,8},{25,12},{24,16},{21,19}};
        static const lv_point_t mute[]={{18,9},{24,15},{21,12},{24,9},{18,15}};
        icon_path(layer,x,y,speaker,sizeof(speaker)/sizeof(*speaker));
        if (aquarium_is_muted()) icon_path(layer,x,y,mute,sizeof(mute)/sizeof(*mute));
        else {
            icon_path(layer,x,y,near,sizeof(near)/sizeof(*near));
            icon_path(layer,x,y,far,sizeof(far)/sizeof(*far));
        }
        break;
    }
    }
}

static void drawer_input(lv_obj_t *obj,unsigned action)
{
    lv_obj_add_flag(obj,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_remove_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(obj,drawer_touch,LV_EVENT_PRESSED,(void *)(uintptr_t)action);
    lv_obj_add_event_cb(obj,drawer_touch,LV_EVENT_RELEASED,(void *)(uintptr_t)action);
}

static void drawer_style(lv_obj_t *obj,int radius)
{
    hud_style(obj,radius);
    lv_obj_set_style_bg_color(obj,lv_color_hex(0x073037),0);
    lv_obj_set_style_bg_opa(obj,LV_OPA_90,0);
    lv_obj_set_style_border_color(obj,lv_color_hex(0x75d6ce),0);
    lv_obj_set_style_border_opa(obj,LV_OPA_80,0);
}

static lv_obj_t *menu_label(lv_obj_t *parent,const char *text)
{
    lv_obj_t *label=lv_label_create(parent);
    label_style(label);
    if(menu_font) lv_obj_set_style_text_font(label,menu_font,0);
    lv_label_set_text(label,text);
    return label;
}

static void menu_heading(lv_obj_t *parent,const char *title,int x,int y)
{
    lv_obj_t *label=menu_label(parent,title);
    if(menu_heading_font) lv_obj_set_style_text_font(label,menu_heading_font,0);
    lv_obj_set_pos(label,x,y);
}

static void refresh_theme_value(void)
{
    static const char *const names[]={"白天","黄昏","深夜"};
    if(theme_value) lv_label_set_text(theme_value,font ? names[theme] : theme_ascii[theme]);
}

static void refresh_scene_value(void)
{
    if(scene_label) lv_label_set_text_fmt(scene_label,"%s %u/%u",
                                          font ? scene_labels[scene] : scene_ascii[scene],
                                          scene+1u,(unsigned)AQUARIUM_SCENE_COUNT);
}

static void refresh_shark(void)
{
    if(shark_label) lv_label_set_text(shark_label,font ? (shark.active ? "游走" : "召唤") :
                                                   (shark.active ? "Leave" : "Call"));
}

static void refresh_dave(void)
{
    if(!dave_label) return;
    lv_obj_t *button=lv_obj_get_parent(dave_label);
    if(following()) {
        lv_obj_add_state(button,LV_STATE_DISABLED);
        lv_label_set_text(dave_label,font ? "左缸" : "Left tank");
        return;
    }
    lv_obj_remove_state(button,LV_STATE_DISABLED);
    bool on=aquarium_dave_is_active();
    if(on) {
        const char *fmt=aquarium_dave_challenge() ? (font ? "挑战 %u" : "All %u") : (font ? "休闲 %u/4" : "%u/4");
        lv_label_set_text_fmt(dave_label,fmt,aquarium_dave_round_count());
    } else lv_label_set_text(dave_label,font ? "长按挑战" : "Hold: all");
}

static void refresh_brightness(void)
{
    if(!light_slider) return;
    if(lv_slider_get_value(light_slider)!=brightness)
        lv_slider_set_value(light_slider,brightness,LV_ANIM_OFF);
    lv_label_set_text_fmt(light_value,"%u%%",(unsigned)brightness);
}

static void brightness_input(lv_event_t *event)
{
    aquarium_set_brightness(lv_slider_get_value(lv_event_get_target_obj(event)));
}

static void create_brightness_slider(lv_obj_t *row)
{
    light_value=menu_label(row,"");
    lv_obj_align(light_value,LV_ALIGN_RIGHT_MID,-12,0);
    light_slider=lv_slider_create(row);
    lv_obj_remove_style_all(light_slider);
    lv_obj_set_size(light_slider,lv_obj_get_style_width(row,0)-140,8);
    lv_obj_align(light_slider,LV_ALIGN_LEFT_MID,50,0);
    lv_obj_set_ext_click_area(light_slider,17);
    lv_obj_add_flag(light_slider,LV_OBJ_FLAG_PRESS_LOCK);
    lv_slider_set_range(light_slider,AQUARIUM_MIN_BRIGHTNESS,AQUARIUM_MAX_BRIGHTNESS);
    lv_obj_set_style_bg_color(light_slider,lv_color_hex(0x456b70),LV_PART_MAIN);
    lv_obj_set_style_bg_color(light_slider,lv_color_hex(0x80e3cc),LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(light_slider,lv_color_hex(0xffe5aa),LV_PART_KNOB);
    lv_obj_set_style_pad_all(light_slider,6,LV_PART_KNOB);
    const lv_part_t parts[]={LV_PART_MAIN,LV_PART_INDICATOR,LV_PART_KNOB};
    for(unsigned i=0;i<3;++i) {
        lv_obj_set_style_radius(light_slider,LV_RADIUS_CIRCLE,parts[i]);
        lv_obj_set_style_bg_opa(light_slider,LV_OPA_COVER,parts[i]);
    }
    refresh_brightness();
    lv_obj_add_event_cb(light_slider,brightness_input,LV_EVENT_VALUE_CHANGED,NULL);
}

static lv_obj_t *drawer_icon(lv_obj_t *parent,unsigned action)
{
    lv_obj_t *icon=lv_obj_create(parent);
    lv_obj_remove_style_all(icon);
    lv_obj_remove_flag(icon,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(icon,28,24);
    lv_obj_add_event_cb(icon,draw_toolbar_icon,LV_EVENT_DRAW_MAIN,(void *)(uintptr_t)action);
    return icon;
}

static void drawer_sweep(lv_event_t *event)
{
    if(drawer_offset<4 || drawer_offset>=DRAWER_W) return;
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(event),&a);
    lv_draw_rect_dsc_t edge;
    lv_draw_rect_dsc_init(&edge);
    edge.bg_color=lv_color_hex(0x94ffea);
    edge.bg_opa=LV_OPA_80;
    edge.radius=2;
    a.x1=a.x2-2;
    a.y1+=22;
    a.y2-=22;
    lv_draw_rect(lv_event_get_layer(event),&edge,&a);
}

static void create_drawer(void)
{
    static const char *const zh[]={"美人鱼","鲨鱼","戴夫","场景","主题","声音","双缸模式"};
    static const char *const en[]={"Mermaid","Shark","Dave","Scene","Theme","Sound","Dual tank"};
    static const unsigned card_bg[]={0x124943,0x143c56,0x42392b};
    static const unsigned accent[]={0x93f4d3,0x9bdcff,0xffd690};
    drawer=lv_obj_create(root);
    lv_obj_remove_style_all(drawer);
    lv_obj_set_size(drawer,DRAWER_W,DRAWER_H);
    lv_obj_set_pos(drawer,DRAWER_X,DRAWER_Y);
    hud_style(drawer,22);
    lv_obj_set_style_bg_color(drawer,lv_color_hex(0x051c26),0);
    lv_obj_set_style_bg_opa(drawer,242,0);
    lv_obj_set_style_border_color(drawer,lv_color_hex(0x8ce6d7),0);
    lv_obj_add_event_cb(drawer,drawer_sweep,LV_EVENT_DRAW_POST,NULL);
    drawer_input(drawer,DRAWER_PANEL);
    for(unsigned i=0;i<=DRAWER_CLOSE;++i) {
        bool summon=i<DRAWER_SCENE;
        lv_obj_t *button=lv_obj_create(drawer);
        lv_obj_remove_style_all(button);
        drawer_input(button,i);
        lv_obj_set_style_bg_color(button,lv_color_hex(0x25676d),LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(button,LV_OPA_COVER,LV_STATE_PRESSED);
        if(i==DRAWER_CLOSE) {
            lv_obj_set_size(button,44,44);
            lv_obj_set_pos(button,DRAWER_W-56,5);
            lv_obj_set_style_radius(button,LV_RADIUS_CIRCLE,0);
            lv_obj_center(drawer_icon(button,i));
            continue;
        }
        if(summon) {
            lv_obj_set_size(button,CARD_W,100);
            lv_obj_set_pos(button,DRAWER_PAD+i*(CARD_W+CARD_GAP),54);
            lv_obj_set_style_radius(button,15,0);
            lv_obj_set_style_bg_color(button,lv_color_hex(card_bg[i]),0);
            lv_obj_set_style_bg_opa(button,LV_OPA_COVER,0);
            lv_obj_set_style_border_color(button,lv_color_hex(accent[i]),0);
            lv_obj_set_style_border_width(button,1,0);
            lv_obj_set_style_border_opa(button,LV_OPA_30,0);
            lv_obj_set_style_border_opa(button,LV_OPA_COVER,LV_STATE_PRESSED);
            lv_obj_set_style_translate_y(button,2,LV_STATE_PRESSED);
            lv_obj_set_style_opa(button,LV_OPA_50,LV_STATE_DISABLED);
        } else {
            lv_obj_set_size(button,DRAWER_W-2-2*DRAWER_PAD,49);
            lv_obj_set_pos(button,DRAWER_PAD,163+(i-DRAWER_SCENE)*49);
            lv_obj_set_style_radius(button,8,LV_STATE_PRESSED);
            if(i!=DRAWER_SCENE) {
                lv_obj_set_style_border_width(button,1,0);
                lv_obj_set_style_border_side(button,LV_BORDER_SIDE_TOP,0);
                lv_obj_set_style_border_color(button,lv_color_hex(0x91c6c8),0);
                lv_obj_set_style_border_opa(button,LV_OPA_20,0);
            }
        }
        if(i!=DRAWER_LIGHT) {
            lv_obj_t *name=menu_label(button,font ? zh[i] : en[i]);
            if(summon) lv_obj_align(name,LV_ALIGN_CENTER,0,1);
            else lv_obj_align(name,LV_ALIGN_LEFT_MID,49,0);
        }
        lv_obj_t *icon=drawer_icon(button,i);
        if(summon) lv_obj_align(icon,LV_ALIGN_TOP_MID,0,9);
        else lv_obj_align(icon,LV_ALIGN_LEFT_MID,8,0);
        if(i==DRAWER_LIGHT) {
            create_brightness_slider(button);
            continue;
        }
        lv_obj_t *value=menu_label(button,"");
        if(summon) {
            label_style(value);
            lv_obj_set_style_text_color(value,lv_color_hex(accent[i]),0);
            lv_obj_align(value,LV_ALIGN_BOTTOM_MID,0,-8);
        } else {
            lv_obj_set_style_text_color(value,lv_color_hex(0x9ce7d8),0);
            lv_obj_align(value,LV_ALIGN_RIGHT_MID,-12,0);
        }
        if(i==DRAWER_THEME) theme_value=value;
        if(i==DRAWER_SOUND) { mute_label=value; sound_icon=icon; }
        if(i==DRAWER_LINK) role_label=value;
        if(i==DRAWER_MERMAID) mermaid_label=value;
        if(i==DRAWER_SHARK) shark_label=value;
        if(i==DRAWER_SCENE) scene_label=value;
        if(i==DRAWER_DAVE) dave_label=value;
    }
    lv_obj_set_pos(drawer_icon(drawer,DRAWER_PANEL),20,15);
    menu_heading(drawer,font ? "伙伴召唤" : "Summon",56,11);
    refresh_mute();
    refresh_role();
    refresh_theme_value();
    refresh_shark();
    refresh_scene_value();
    refresh_dave();
    refresh_mermaid();
    drawer_open=false;
    drawer_move(drawer,0);
}

static void refresh_quantities(void)
{
    if(!managing_fish || !species_total) return;
    int count[AQUARIUM_SPECIES_ID_LIMIT]={0};
    for(int i=0;i<fish_count;++i) ++count[fish[i].kind];
    const bool can_edit=!following() || aquarium_link_has_roster();
    if(fish_count!=total_cache) {
        lv_label_set_text_fmt(species_total,font ? "%d / %d 条" : "%d / %d",fish_count,roster_limit());
        lv_obj_align(species_total,LV_ALIGN_TOP_RIGHT,-24,16);
        total_cache=fish_count;
    }
    for(int kind=0;kind<AQUARIUM_SPECIES_ID_LIMIT;++kind) {
        if(!amount_label[kind]) continue;
        if(count[kind]!=amount_cache[kind]) {
            lv_label_set_text_fmt(amount_label[kind],"%d",count[kind]);
            amount_cache[kind]=count[kind];
        }
        if(can_edit && count[kind]) lv_obj_remove_state(minus_btn[kind],LV_STATE_DISABLED);
        else lv_obj_add_state(minus_btn[kind],LV_STATE_DISABLED);
        if(can_edit && fish_count<roster_limit()) lv_obj_remove_state(plus_btn[kind],LV_STATE_DISABLED);
        else lv_obj_add_state(plus_btn[kind],LV_STATE_DISABLED);
    }
}

static void quantity_click(lv_event_t *e)
{
    int action=(int)(uintptr_t)lv_event_get_user_data(e);
    int kind=action&127;
    if(!managing_fish) return;
    if(following()) {
        if(aquarium_link_has_roster()) aquarium_link_send_event(AQUARIUM_EVT_QUANTITY,action,view_x(),0);
    } else update_roster(kind,(action&AQUARIUM_MORE_FISH)!=0,false);
}

static lv_obj_t *quantity_box(lv_obj_t *row,int x,const char *text,int action)
{
    lv_obj_t *box=lv_obj_create(row);
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(box,action<0 ? 52 : 46,43);
    lv_obj_set_pos(box,x,6);
    hud_style(box,7);
    lv_obj_set_style_bg_color(box,lv_color_hex(action<0 ? 0x082e35 : 0x174751),0);
    lv_obj_set_style_bg_opa(box,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(box,lv_color_hex(action<0 ? 0x5e898b : 0x77e0d3),0);
    lv_obj_set_style_border_opa(box,LV_OPA_80,0);
    lv_obj_set_style_opa(box,LV_OPA_30,LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(box,lv_color_hex(0x2c6570),LV_STATE_PRESSED);
    lv_obj_t *label=menu_label(box,text);
    lv_obj_center(label);
    if(action<0) lv_obj_remove_flag(box,LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_add_event_cb(box,quantity_click,LV_EVENT_CLICKED,(void *)(uintptr_t)action);
    return action<0 ? label : box;
}

static const sprite_art_t *thumbnail_art(int kind)
{
    if(kind<FIRST_NEW_SPECIES) return fish_art_data ? &fish_art[kind] : NULL;
    if(!species_art_data) return NULL;
    int pair=kind-FIRST_NEW_SPECIES-(kind>AQUARIUM_RETIRED_EEL_ID);
    return &species_art[pair*2];
}

static void load_thumbnail(int kind,int slot)
{
    int prev=thumb_owner[slot];
    if(prev>=0) {
        lv_obj_add_flag(thumb_image[prev],LV_OBJ_FLAG_HIDDEN);
        lv_image_cache_drop(&species_thumb[prev]);
    }
    thumb_owner[slot]=kind;
    uint8_t *dest=thumb_pixels+(size_t)slot*THUMB_BYTES;
    if(!aquarium_3d_render_thumb_argb8888(kind,dest,THUMB_W,THUMB_H)) {
        const sprite_art_t *art=thumbnail_art(kind);
        if(!art) return;
        memset(dest,0,THUMB_BYTES);
        int w=THUMB_W,h=art->height*w/art->width;
        if(h>THUMB_H) { h=THUMB_H; w=art->width*h/art->height; }
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            const uint8_t *p=art->pixels+3*(y*art->height/h*art->width+x*art->width/w);
            unsigned color=p[0]|p[1]<<8;
            uint8_t *pixel=dest+4*((y+(THUMB_H-h)/2)*THUMB_W+x+(THUMB_W-w)/2);
            pixel[0]=(color&31)*255/31;
            pixel[1]=((color>>5)&63)*255/63;
            pixel[2]=(color>>11)*255/31;
            pixel[3]=LV_MIN(p[2],32)*255/32;
        }
    }
    species_thumb[kind]=(lv_image_dsc_t){
        .header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,
                 .w=THUMB_W,.h=THUMB_H,.stride=THUMB_W*4},
        .data_size=THUMB_BYTES,.data=dest
    };
    lv_image_set_src(thumb_image[kind],&species_thumb[kind]);
    lv_obj_remove_flag(thumb_image[kind],LV_OBJ_FLAG_HIDDEN);
}

static void update_thumbnails(void)
{
    if(!thumb_pixels || !species_list) return;
    int top=LV_MAX(0,lv_obj_get_scroll_y(species_list));
    int end=LV_MIN(AQUARIUM_SPECIES_COUNT,2*((top+SPECIES_ROW_H-1)/SPECIES_ROW_H+SPECIES_ROWS));
    int budget=2;
    for(int i=2*(top/SPECIES_ROW_H);i<end && budget;i++) {
        int kind=i+(i>=AQUARIUM_RETIRED_EEL_ID), slot=i%THUMB_SLOTS;
        if(thumb_owner[slot]==kind) continue;
        load_thumbnail(kind,slot);
        --budget;
    }
}

static void create_species_menu(void)
{
    species_menu=lv_obj_create(root);
    lv_obj_remove_style_all(species_menu);
    lv_obj_remove_flag(species_menu,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(species_menu,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(species_menu,SPECIES_W,SPECIES_H);
    lv_obj_set_x(species_menu,SPECIES_X);
    drawer_style(species_menu,16);
    menu_heading(species_menu,font ? "鱼种管理" : "Fish species",24,13);
    species_total=menu_label(species_menu,"");
    total_cache=-1;

    species_list=lv_obj_create(species_menu);
    lv_obj_remove_style_all(species_list);
    lv_obj_set_pos(species_list,17,58);
    lv_obj_set_size(species_list,SPECIES_W-34,SPECIES_ROW_H*SPECIES_ROWS);
    lv_obj_set_scroll_dir(species_list,LV_DIR_VER);
    lv_obj_remove_flag(species_list,LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_set_scrollbar_mode(species_list,LV_SCROLLBAR_MODE_ON);
    lv_obj_set_style_width(species_list,5,LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(species_list,lv_color_hex(0x61dccc),LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(species_list,LV_OPA_90,LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(species_list,3,LV_PART_SCROLLBAR);
    thumb_pixels=malloc(THUMB_SLOTS*THUMB_BYTES);
    for(int i=0;i<THUMB_SLOTS;++i) thumb_owner[i]=-1;
    const int width=(SPECIES_W-34-12-12)/2;
    int index=0;
    for(int kind=0;kind<AQUARIUM_SPECIES_ID_LIMIT;++kind) {
        if(kind==AQUARIUM_RETIRED_EEL_ID) continue;
        lv_obj_t *row=lv_obj_create(species_list);
        lv_obj_remove_style_all(row);
        lv_obj_remove_flag(row,LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(row,width,SPECIES_ROW_H-3);
        lv_obj_set_pos(row,index%2*(width+12),index/2*SPECIES_ROW_H);
        hud_style(row,8);
        lv_obj_set_style_bg_color(row,lv_color_hex(0x0b3840),0);
        lv_obj_set_style_border_color(row,lv_color_hex(0x669598),0);
        thumb_image[kind]=lv_image_create(row);
        lv_obj_set_pos(thumb_image[kind],12,6);
        lv_obj_add_flag(thumb_image[kind],LV_OBJ_FLAG_HIDDEN);
        char fallback[45];
        snprintf(fallback,sizeof(fallback),"%.*s",(int)strcspn(species[kind].ascii,":"),species[kind].ascii);
        lv_obj_align(menu_label(row,font ? species[kind].name : fallback),LV_ALIGN_LEFT_MID,89,0);
        minus_btn[kind]=quantity_box(row,width-168,font ? "−" : "-",kind);
        amount_label[kind]=quantity_box(row,width-114,"0",-1);
        plus_btn[kind]=quantity_box(row,width-54,"+",kind|AQUARIUM_MORE_FISH);
        amount_cache[kind]=-1;
        ++index;
    }
    species_move(species_menu,0);
}

static void tick(lv_timer_t *unused)
{
    (void)unused;
    uint32_t now=lv_tick_get();
#ifdef CONFIG_AQUARIUM
    if (aquarium_usb_busy()) {
        last_tick=now;
        return;
    }
#endif
    aquarium_step(now-last_tick);
#ifdef CONFIG_AQUARIUM
    /* Stage the first shark in 4 KiB slices instead of stalling its entry
     * on a cold TF read. Only use the ordinary atlas cache. */
    if(warm_shark && last_frame_direct && !shark.active && !linked &&
       departing_fish<0 && !(motion_frames&1u))
        warm_shark=aquarium_3d_prefetch(AQUARIUM_3D_SHARK_SLOT);
    if (painted_backdrop) {
        uint32_t step_ms=lv_tick_elaps(now);
        ++motion_frames;
        motion_step.sum+=step_ms;
        motion_step.max=LV_MAX(motion_step.max,step_ms);
        if (last_frame_direct) {
            ++motion_direct;
            motion_rot.sum+=last_rot_us;
            motion_rot.max=LV_MAX(motion_rot.max,last_rot_us);
            motion_swap.sum+=last_swap_us;
            motion_swap.max=LV_MAX(motion_swap.max,last_swap_us);
        }
        uint32_t elapsed=lv_tick_elaps(motion_start);
        if (elapsed>=5000u) {
            uint32_t direct=LV_MAX(1u,motion_direct);
            printf("[Aquarium] %s %u frames in %u ms (direct=%u step=%u/%u ms rot=%u/%u ms swap=%u/%u ms)\n",
                   motion_windows==0 ? "animation" : motion_windows==1 ? "steady" : "running",
                   (unsigned)motion_frames,(unsigned)elapsed,(unsigned)motion_direct,
                   (unsigned)(motion_step.sum/motion_frames),(unsigned)motion_step.max,
                   (unsigned)(motion_rot.sum/direct/1000u),(unsigned)(motion_rot.max/1000u),
                   (unsigned)(motion_swap.sum/direct/1000u),(unsigned)(motion_swap.max/1000u));
            uint32_t confirmed=confirmed_at_submit;
            if(motion_direct)
                printf("[Aquarium] render us restore+water=%u actors=%u flush=%u rotate=%u wait=%u confirmed=%u\n",
                       (unsigned)(water_us/direct),(unsigned)(actors_us/direct),(unsigned)(flush_us/direct),
                       (unsigned)(motion_rot.sum/direct),(unsigned)(motion_swap.sum/direct),
                       (unsigned)(confirmed-last_confirmed));
            last_confirmed=confirmed;
            water_us=actors_us=flush_us=0;
            motion_start=lv_tick_get();
            motion_frames=motion_direct=0;
            motion_step.sum=motion_step.max=motion_rot.sum=motion_rot.max=motion_swap.sum=motion_swap.max=0;
            ++motion_windows;
        }
    }
    if (lv_tick_elaps(sys_stat_start)>=5000u) {
        int cpu[4]={0};
        os_cpu_usage(NULL,cpu);
        int remain=get_malloc_remain_heap_size();
        unsigned free_kib=remain>0 ? (unsigned)remain/1024u : 0u;
        unsigned total_kib=(unsigned)(get_memory_heap_total_size()/1024u);
        unsigned sram_kib=(unsigned)(get_ram_free_heap_size()/1024u);
        size_t atlas_bytes=0;
        unsigned reads=aquarium_3d_cache_stats(&atlas_bytes);
        printf("[Aquarium] cpu=%d/%d%% heap=%u/%uKiB sram=%uKiB atlas=%uKiB reads=%u\n",
               cpu[0],cpu[1],free_kib,total_kib,sram_kib,(unsigned)(atlas_bytes/1024u),reads);
        sys_stat_start=lv_tick_get();
    }
#endif
    last_tick=now;
    aquarium_sound_poll();
}

static void cleanup(lv_event_t *event)
{
    if (lv_event_get_target(event)!=root) return;
#ifdef CONFIG_AQUARIUM
    drain_presenter();
    lv_display_t *disp=lv_obj_get_display(root);
    lv_display_remove_event_cb_with_user_data(disp,on_refr_start,NULL);
#endif
    if (timer) lv_timer_delete(timer);
    timer=NULL;
    if (drawer) lv_anim_delete(drawer,drawer_move);
    if (species_menu) lv_anim_delete(species_menu,species_move);
    aquarium_link_shutdown();
    aquarium_sound_shutdown();
    role_label=theme_value=shark_label=dave_label=mermaid_label=NULL;
    light_slider=light_value=NULL;
    drawer=sound_icon=species_menu=species_list=species_total=NULL;
    root=image=toast=thought=mute_label=NULL;
}

static void release_thumbnails(void)
{
    if(thumb_pixels) {
        for(int i=0;i<AQUARIUM_SPECIES_ID_LIMIT;++i)
            if(species_thumb[i].data) lv_image_cache_drop(&species_thumb[i]);
        free(thumb_pixels);
        thumb_pixels=NULL;
        memset(species_thumb,0,sizeof(species_thumb));
    }
    memset(thumb_image,0,sizeof(thumb_image));
}

void aquarium_destroy(void)
{
#ifdef CONFIG_AQUARIUM
    drain_presenter();
#endif
    if (root) lv_obj_delete(root);
    release_thumbnails();
    if (frame) lv_image_cache_drop(&source);
    release_fonts(font,menu_font,menu_heading_font,font_data);
    aquarium_3d_destroy();
    free(ray_undo); ray_undo=NULL; ray_undo_capacity=0;
    free(ray_profile); ray_profile=NULL;
    free(plant_cache); plant_cache=NULL;
    free_scene_fg();
    aquarium_dave_free_asset();
    scene_label=dave_label=mermaid_label=NULL;
    font_bytes=0; free(bg); free(frame_storage);
    free(spare_storage); spare_storage=NULL;
    memset(histories,0,sizeof(histories));
    history=histories;
    frame_storage=NULL; free(fish_art_data); free(species_art_data); free(benthic_art_data); free(shark_art_data);
    free(mermaid_art_data);
    free(ballet); ballet=NULL;
    fish_art_data=species_art_data=benthic_art_data=shark_art_data=mermaid_art_data=NULL;
    font=menu_font=menu_heading_font=NULL; font_data=NULL; bg=frame=pixels=NULL;
}

lv_obj_t *aquarium_create(lv_obj_t *parent)
{
    if (!parent) return NULL;
    aquarium_destroy();
    bg=malloc(FRAME_BYTES);
    frame_storage=malloc(FRAME_BYTES+31u);
    frame=frame_storage ? (uint16_t *)(((uintptr_t)frame_storage+31u)&~(uintptr_t)31u) : NULL;
    if (!bg || !frame) { aquarium_destroy(); return NULL; }
    histories[0].data=frame;
    spare_storage=malloc(FRAME_BYTES+31u);
#ifdef CONFIG_AQUARIUM
    if (spare_storage && !start_presenter()) {
        free(spare_storage);
        spare_storage=NULL;
    }
    printf("[Aquarium] rotate pipeline=%s\n",spare_storage ? "double" : "sync");
#endif
    if (spare_storage)
        histories[1].data=(uint16_t *)(((uintptr_t)spare_storage+31u)&~(uintptr_t)31u);
#ifdef CONFIG_AQUARIUM
    boot_first_frame_done=direct_active=false;
#endif
    theme=clock_ms=fed=toast_until=affinity=thought_until=lure_ms=0;
    scene=AQUARIUM_SCENE_JADE;
    scene_saved_explicit=false;
    clam_ms=0; luring=clam_bubbled=false;
    saved_fed=saved_affinity=saved_theme=saved_dave_caught=0;
    saved_local_valid=saved_dave_active=saved_dave_challenge=false;
    diver_last_school=false;
    reset_mermaid();
    remote_diver=(aquarium_sync_diver_t){0};
    dave_threat_active=dave_proj_danger=false;
    dave_aim_target=-1;
    role=AQUARIUM_ROLE_SOLO;
    catalogue_mode=false;
    linked=remote_lure=slave_sfx_seen=false;
    shark=(shark_t){0};
    shark_bone=(aquarium_sync_bone_t){0};
    last_sync_push_ms=0;
    master_sfx_seq=master_sfx_id=0;
    next_species=FIRST_NEW_SPECIES;
    next_rotation=ROTATION_MS;
    departing_fish=-1;
    fish_count=0;
    saved_roster_count=AUTO_ROSTER;
    managing_fish=false;
    start_edge=species_offset=0;
    memset(extra_kind,UINT8_MAX,sizeof(extra_kind));
    memset(saved_roster,0,sizeof(saved_roster));
    memset(amount_label,0,sizeof(amount_label));
    memset(fish_bonds,0,sizeof(fish_bonds));
    brightness=AQUARIUM_MAX_BRIGHTNESS;
    aquarium_sound_init(state_load());
    aquarium_link_init(role);
    rng=0xa73252bu;
    tap_valid=dragged=pressing=touch_luring=false;
    memset(food,0,sizeof(food)); memset(ripples,0,sizeof(ripples)); memset(bubbles,0,sizeof(bubbles));
    memset(asset_from_sd,0,sizeof(asset_from_sd));
    asset_font_source=0;
    load_font(false);
    aquarium_3d_init();
#ifdef CONFIG_AQUARIUM
    warm_shark=aquarium_3d_has_shark();
#endif
    if(saved_roster_count==AUTO_ROSTER) {
        seed_habitat();
    } else {
        for(int i=0;i<saved_roster_count;++i) add_roster_fish(saved_roster[i],false);
    }
    for (int i=0;i<AMBIENT_N;++i)
        bubbles[i]=(particle_t){(42+(int)random_below(W-84))*16,(55+(int)random_below(H-102))*16,1,9+(int)random_below(16)};
    reset_eco_fx();
    crab_x=890*16; crab_dir=1;
    fish_art_data=load_sprite_art("aq_fish.bin",fish_art,FISH_ART_COUNT,256*1024,ASSET_SLOT_FISH);
    species_art_data=load_sprite_art("aq_species.bin",species_art,NEW_POSES,768*1024,ASSET_SLOT_SPECIES);
    benthic_art_data=load_sprite_art("aq_benthic.bin",benthic_art,CRAB_POSES+CLAM_POSES,256*1024,ASSET_SLOT_BENTHIC);
    shark_art_data=load_sprite_art("aq_shark.bin",shark_art,SHARK_JAW_POSES+SHARK_BONE_POSES,448*1024,ASSET_SLOT_SHARK);
    mermaid_art_data=load_sprite_art("aq_mermaid.bin",mermaid_art,6,600*1024,ASSET_SLOT_MERMAID);
    load_ballet();
    (void)aquarium_dave_load_asset(&asset_from_sd[ASSET_SLOT_DAVE]);
    aquarium_dave_reset(saved_dave_active,saved_dave_caught);
    aquarium_dave_set_challenge(saved_dave_challenge);
    root=lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root,W,H);
    lv_obj_set_pos(root,0,0);
    lv_obj_remove_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(root,cleanup,LV_EVENT_DELETE,NULL);
    image=lv_image_create(root);
    source=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
         .w=W,.h=H,.stride=W*2},.data_size=FRAME_BYTES,.data=(const uint8_t *)frame};
    lv_image_set_src(image,&source);
    lv_obj_add_flag(image,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(image,touch,LV_EVENT_ALL,NULL);
    create_drawer();
    toast=lv_label_create(root);
    hud_style(toast,16);
    label_style(toast);
    lv_obj_set_style_text_align(toast,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_pad_top(toast,7,0);
    lv_obj_set_size(toast,420,36);
    lv_obj_set_pos(toast,(W-420)/2,16);
    lv_obj_add_flag(toast,LV_OBJ_FLAG_HIDDEN);
    thought=lv_label_create(root);
    hud_style(thought,14);
    label_style(thought);
    lv_obj_set_style_text_align(thought,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_pad_top(thought,7,0);
    lv_obj_set_size(thought,288,35);
    lv_obj_add_flag(thought,LV_OBJ_FLAG_HIDDEN);
    render_backdrop();
    if(scene_is_3d) reset_fish_caves(true);
    draw_live();
    if (!painted_backdrop && !fish_art_data && !aquarium_3d_atlas_species()) {
        toast_show(font ? "请将素材存入内存卡 aquarium/" : "Copy assets to SD aquarium/", 5000);
    }
    last_tick=lv_tick_get();
#ifdef CONFIG_AQUARIUM
    water_us=actors_us=flush_us=0;
    last_confirmed=fb_lcd_aquarium_confirmed();
    motion_start=sys_stat_start=last_tick;
    motion_frames=motion_direct=motion_windows=0;
    motion_step.sum=motion_step.max=motion_rot.sum=motion_rot.max=motion_swap.sum=motion_swap.max=0;
#endif
    timer=lv_timer_create(tick,16,NULL);
    return root;
}

void aquarium_get_asset_summary(unsigned *sd_art, unsigned *total_art, const char **font_src, unsigned *layers)
{
    unsigned loaded_sd = 0;
    for (int i = 0; i < ASSET_SLOT_COUNT; ++i) {
        if (asset_from_sd[i]) ++loaded_sd;
    }
    if (sd_art) *sd_art = loaded_sd;
    if (total_art) *total_art = ASSET_SLOT_COUNT;
    if (font_src) {
        *font_src = asset_font_source == 2u ? "sd" : (asset_font_source == 1u ? "flash" : "none");
    }
    if (layers) *layers = scene_has_mid ? 2u : (scene_is_3d ? 1u : 0u);
}

/* All fallible reads precede publication. Reuse identical sprite buffers and
 * borrow the inactive RGB565 surface so a reload fits alongside a full tank. */
typedef struct {
    const char *name;
    uint8_t **live;
    sprite_art_t *poses;
    unsigned count,limit,slot;
} sprite_source_t;

static const sprite_source_t sprites[]={
    {"aq_fish.bin",&fish_art_data,fish_art,FISH_ART_COUNT,256,ASSET_SLOT_FISH},
    {"aq_species.bin",&species_art_data,species_art,NEW_POSES,768,ASSET_SLOT_SPECIES},
    {"aq_benthic.bin",&benthic_art_data,benthic_art,CRAB_POSES+CLAM_POSES,256,ASSET_SLOT_BENTHIC},
    {"aq_shark.bin",&shark_art_data,shark_art,SHARK_JAW_POSES+SHARK_BONE_POSES,448,ASSET_SLOT_SHARK},
    {"aq_mermaid.bin",&mermaid_art_data,mermaid_art,6,600,ASSET_SLOT_MERMAID}
};
enum { SPRITE_GROUPS=sizeof(sprites)/sizeof(sprites[0]) };

static size_t sprite_bytes(const uint8_t *data,const sprite_art_t *last)
{
    return (size_t)(last->pixels-data)+(size_t)last->width*last->height*3;
}

bool aquarium_reload_assets(void)
{
    if(!root || !bg || !frame) return false;
#ifdef CONFIG_AQUARIUM
    uint32_t generation=codex_sd0_generation();
    if(!generation || !drain_presenter()) return false;
#endif
    bool original[ASSET_SLOT_COUNT];
    memcpy(original,asset_from_sd,sizeof(original));
    uint8_t *buffers[SPRITE_GROUPS]={0};
    sprite_art_t *poses[SPRITE_GROUPS]={0};
    const uint8_t *frames[BALLET_FRAMES];
    scene_asset_t next={0},nav={0};
    frame_history_t *active=history;
    frame_history_t *spare=active==histories ? &histories[1] : &histories[0];
    uint16_t *scratch=spare->data;
    bool ok=false;
    uint8_t *dance=read_ballet(frames);
    if(!dance || !asset_from_sd[ASSET_SLOT_DANCE] || !aquarium_3d_prepare_reload()) goto done;
    for(unsigned i=0;i<SPRITE_GROUPS;i++) {
        const sprite_source_t *s=&sprites[i];
        poses[i]=malloc(s->count*sizeof(sprite_art_t));
        if(!poses[i]) goto done;
        buffers[i]=load_sprite_art(s->name,poses[i],s->count,s->limit*1024,s->slot);
        if(!buffers[i] || !asset_from_sd[s->slot]) goto done;
        size_t n=sprite_bytes(buffers[i],poses[i]+s->count-1);
        if(*s->live && n==sprite_bytes(*s->live,s->poses+s->count-1) &&
           !memcmp(buffers[i],*s->live,n)) {
            free(buffers[i]); buffers[i]=NULL;
        }
    }
    if(!aquarium_dave_prepare_asset(&asset_from_sd[ASSET_SLOT_DAVE]) || !asset_from_sd[ASSET_SLOT_DAVE]) goto done;
    if(!scratch) scratch=malloc(FRAME_BYTES);
    unsigned idx=scene+AQUARIUM_SCENE_FILE_BASE;
    aquarium_role_t view=display_role();
    const char *suffix=view==AQUARIUM_ROLE_SOLO ? "s" : view==AQUARIUM_ROLE_RIGHT ? "r" : "";
    if(!scratch || !read_scene(&next,idx,suffix,scratch) || !next.sd ||
       next.mid<=next.portals[0].z_front) goto done;
    if(view==AQUARIUM_ROLE_LEFT && (!read_scene(&nav,idx,"r",NULL) || !nav.sd ||
       nav.count!=1 || nav.mid!=next.mid || next.count!=1)) goto done;
#ifdef CONFIG_AQUARIUM
    if(generation!=codex_sd0_generation()) goto done;
#endif
    if(!load_font(true)) goto done;
    ok=true;
done:
    aquarium_dave_finish_asset(ok);
    aquarium_3d_finish_reload(ok);
    for(unsigned i=0;i<SPRITE_GROUPS;i++) {
        const sprite_source_t *s=&sprites[i];
        if(ok && buffers[i]) {
            free(*s->live);
            *s->live=buffers[i];
            memcpy(s->poses,poses[i],s->count*sizeof(sprite_art_t));
        } else free(buffers[i]);
        free(poses[i]);
    }
    if(ok) {
        free(ballet); ballet=dance;
        memcpy(ballet_frames,frames,sizeof(frames));
        free_scene_fg();
        install_scene(&next);
        if(nav.rle) install_navigation(&nav);
        memcpy(bg,scratch,FRAME_BYTES);
        tint_backdrop();
        painted_backdrop=true;
        rebuild_plant_samples();
        prepare_light_buffers();
#ifdef CONFIG_AQUARIUM
        warm_shark=aquarium_3d_has_shark();
#endif
        reset_frame();
        reset_fish_caves(true);
        draw_live();
        if(image) lv_obj_invalidate(image);
    } else {
        free(dance);
        free(next.rle);
        memcpy(asset_from_sd,original,sizeof(original));
        if(spare->data) { reset_surface(spare); select_surface(active); }
    }
    if(!spare->data) free(scratch);
    free(nav.rle);
    return ok;
}

#ifdef CONFIG_AQUARIUM
/* Stop polling as soon as the first frame has enabled the backlight. */
static void start_backlight(lv_timer_t *t)
{
    extern void devkit_display_power_apply(void);
    extern uint8_t devkit_aquarium_applied_duty(void);
    devkit_display_power_apply();
    if(devkit_aquarium_applied_duty()) lv_timer_delete(t);
}

static void first_frame(lv_event_t *event)
{
    lv_display_t *disp=lv_event_get_current_target(event);
    if (!lv_display_flush_is_last(disp)) return;
    lv_display_remove_event_cb_with_user_data(disp,first_frame,NULL);
    boot_first_frame_done=true;
    printf("[Aquarium] first frame submitted\n");
}

void aquarium_start(void)
{
    extern void fb_lcd_arm_boot_frame(void);
    if (!aquarium_create(lv_screen_active())) {
        printf("[Aquarium] framebuffer allocation failed\n");
        return;
    }
    fb_lcd_arm_boot_frame();
    lv_display_add_event_cb(lv_display_get_default(),first_frame,LV_EVENT_FLUSH_FINISH,NULL);
    lv_display_add_event_cb(lv_display_get_default(),on_refr_start,LV_EVENT_REFR_START,NULL);
    devkit_backlight_set_percent(brightness);
    lv_timer_create(start_backlight,100,NULL);
    aquarium_usb_start();
    {
        unsigned sd_art=0, total_art=0, layers_n=0;
        const char *fsrc="none";
        aquarium_get_asset_summary(&sd_art,&total_art,&fsrc,&layers_n);
        printf("[Aquarium] assets sd=%u/%u font=%s bytes=%u\n",sd_art,total_art,fsrc,aquarium_font_bytes());
    }
    printf("[Aquarium] backdrop=%s scene=%u(%s) layers=%u portals=%u fg_rle=%uB\n",
           painted_backdrop ? (scene_is_3d ? "3D cave AQSC" : "animated RGB565") : "fallback",
           scene, scene_ascii[scene], scene_has_mid ? 2u : (scene_is_3d ? 1u : 0u),
           scene_portal_count, (unsigned)scene_fg_rle_bytes);
    if(painted_backdrop) {
        printf("[Aquarium] plant motion=continuous subpixel sway cache=%s\n",
               scene_is_3d ? "3d-cave" : (plant_cache ? "ready" : "fallback"));
        printf("[Aquarium] sunlight=synchronized refraction cache=%s\n",ray_undo && ray_profile ? "ready" : "fallback");
    }
    printf("[Aquarium] fish=%s\n",aquarium_fish_art_ready() ? "painted 8 poses" : "fallback");
    printf("[Aquarium3D] engine=%s atlas25d=%d shark25d=%d roster=%s count=%d kinds=",
           aquarium_3d_ready() ? "ready" : "fallback", aquarium_3d_atlas_species(),
           (int)aquarium_3d_has_shark(),
           saved_roster_count==AUTO_ROSTER ? "auto" : "saved", fish_count);
    for (int i=0; i<fish_count; ++i) printf("%s%d", i ? "," : "", fish[i].kind);
    printf("\n");
    printf("[Aquarium] catalogue=%d species painted reactions=%d\n",
           species_art_data ? AQUARIUM_SPECIES_COUNT : FIRST_NEW_SPECIES,
           species_art_data ? NEW_POSES : 0);
    printf("[Aquarium] crab and clam=%s\n",aquarium_benthic_art_ready() ? "painted 13 poses" : "fallback");
    printf("[Aquarium] shark=%s, width=%d\n",shark_art_data ? "painted jaw and sinking bone" : "fallback",
           shark_art_data ? shark_art[0].width : 0);
    printf("[Aquarium] dave=%s %u poses active=%d caught=%u\n",
           aquarium_dave_art_ready() ? "painted" : "fallback",
           aquarium_dave_pose_count(),
           (int)aquarium_dave_is_active(), aquarium_dave_get_caught());
    printf("[Aquarium] controls=left-edge drawer, top-edge fish quantities\n");
    printf("[Aquarium] ready 1280x452 painted ecological tank\n");
}
#endif
