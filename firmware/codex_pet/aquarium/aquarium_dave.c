#include "aquarium_dave.h"
#include "aquarium.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* AQDV v1 is retained for cards already deployed in the field. */
enum {
    DAVE_POSE_SWIM_A      = 0,
    DAVE_POSE_SWIM_B      = 1,
    DAVE_POSE_AIM_HARPOON = 2,
    DAVE_POSE_TUG_ROPE    = 3,
    DAVE_POSE_SHOOT_NET   = 4,
    DAVE_POSE_SHOOT_TRANQ = 5,
    DAVE_POSE_SHOOT_SHOCK = 6,
    DAVE_POSE_THINK       = 8,
    DAVE_POSE_SCOOP_NET   = 9,
    DAVE_POSE_CELEBRATE   = 10,
    DAVE_POSE_PANIC       = 11,
    DAVE_POSE_MAX         = 12
};

/* AQDV v2, in tools/aquarium_diver.py clip order. Each frame has its
 * own crop about a common origin, so the body stays put during a kick. */
enum {
    SWIM = 0, SPRINT = 8, DIVE = 14, RISE = 20, TURN = 26, HOVER = 31,
    THINK = 37, NET = 41, CHEER = 47, FLEE = 51, REACH = 55, PULL = 57,
    SCOOP = 59, SIGNAL = 63, DIVER_FRAMES = 65
};

typedef struct {
    const uint8_t *pixels;
    int8_t x, y;
    uint8_t w, h;
} diver_crop_t;

enum {
    ICON_NONE   = 0,
    ICON_ALERT  = 1, /* !  */
    ICON_QUEST  = 2, /* ?  */
    ICON_SHOCK  = 3, /* ?! */
    ICON_STAR   = 4, /* *  */
    ICON_MISS   = 5  /* X  */
};

typedef struct {
    int16_t muzzle_x, muzzle_y;
    int16_t mouth_x, mouth_y;
    int16_t head_top_y;
    uint16_t reserved;
} dave_pose_meta_t;

typedef struct {
    uint8_t *raw;
    int w, h, count;
    const uint16_t *palette;
    diver_crop_t crops[DIVER_FRAMES];
    dave_pose_meta_t meta[DIVER_FRAMES];
    const uint16_t *rgb[DAVE_POSE_MAX];
    const uint8_t *a32[DAVE_POSE_MAX];
} dave_atlas_t;

typedef struct {
    bool enabled, challenge;
    unsigned round_count, round_ms, last_catch_ms;
    unsigned move_ready, bubble_ready, dash_ready, stealth_ready;
    unsigned cages, cage_catches, dashes, veils;
    int dash_x16, dash_y16;
    int impact_ms, impact_x, impact_y, impact_kind, counter_ms, order_ms;
    unsigned peer_pose;
    dave_state_t state;
    dave_tool_t tool;
    uint32_t tools_used_mask;
    int x16, y16, vx, vy;
    int dir;              /* +1 facing right, -1 facing left */
    int target_fish;      /* fish index or -1 */
    int ordered_fish;     /* user-tapped fish ("order dish") or -1 */
    int watch_portal;     /* 3D portal index when cave-watching, or -1 */
    int state_ms;
    uint32_t swim_ms, pose_ms;
    int turn_ms;  /* Signed yaw. Positive faces right. */
    int rise_y16, rise_ms;
    int breath_ms;
    int patrol_x16, patrol_y16;

    /* Projectile / rope / net / shock state */
    int proj_x16, proj_y16, proj_vx16, proj_vy16;
    int net_radius;
    int tug_progress;     /* 0..1000 */
    int tug_strength;     /* fish resistance */
    bool tug_will_escape;
    bool tug_shocked;     /* shock harpoon prevents escape & draws lightning along cable */

    /* Tactical memory & feedback */
    bool learned_puffer;
    int puffer_lesson_ms;
    int consecutive_misses;
    int last_miss_fish;
    int shock_prompt_fish;
    int icon_kind;
    int icon_ms;
    int badge_ms;         /* >0 shows overhead weapon-switch badge pill */
    int badge_flash_ms;   /* highlight flash ring when freshly switched */
    int miss_x, miss_y, miss_fx_ms;

    /* Counters & PRNG */
    unsigned caught_total;
    unsigned misses_total;
    unsigned celebrate_pose_alt;
    uint32_t rng;
    uint32_t clock_ms;
} dave_t;

static dave_atlas_t g_art;
static dave_t local, peer;
static dave_t *actor = &local;
#define g_dave (*actor)

static uint32_t dave_rand(void)
{
    uint32_t x = g_dave.rng ? g_dave.rng : 0x5A17DAFEu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_dave.rng = x;
    return x;
}

static int dave_rand_range(int lo, int hi)
{
    if (hi <= lo) return lo;
    return lo + (int)(dave_rand() % (uint32_t)(hi - lo + 1));
}

static int dave_clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int dave_sin256(unsigned a)
{
    static const uint8_t q[65] = {
        0,6,13,19,25,31,38,44,50,56,62,68,74,80,86,92,98,104,109,115,121,126,132,137,142,147,152,157,162,167,172,177,
        181,185,190,194,198,202,206,209,213,216,220,223,226,229,231,234,237,239,241,243,245,247,248,250,251,252,253,254,255,255,255,255,255
    };
    a &= 255u;
    if (a < 64u) return (int)q[a];
    if (a < 128u) return (int)q[128u - a];
    if (a < 192u) return -(int)q[a - 128u];
    return -(int)q[256u - a];
}

static uint16_t dave_rgb565(uint32_t hex)
{
    uint32_t r = (hex >> 16) & 0xFFu;
    uint32_t g = (hex >> 8) & 0xFFu;
    uint32_t b = hex & 0xFFu;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static uint16_t blend565(uint16_t dst, uint16_t src, unsigned a32)
{
    if (a32 == 0u) return dst;
    if (a32 >= 32u) return src;
    unsigned inv = 32u - a32;
    unsigned r = ((dst >> 11) * inv + (src >> 11) * a32) >> 5;
    unsigned g = (((dst >> 5) & 63u) * inv + ((src >> 5) & 63u) * a32) >> 5;
    unsigned b = ((dst & 31u) * inv + (src & 31u) * a32) >> 5;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void put_px(uint16_t *frame, int w, int h, int x, int y, uint16_t col, unsigned a32)
{
    if ((unsigned)x >= (unsigned)w || (unsigned)y >= (unsigned)h) return;
    frame[y * w + x] = blend565(frame[y * w + x], col, a32);
}

static void draw_disc(uint16_t *frame, int w, int h, int cx, int cy, int r, uint16_t col, unsigned a32)
{
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int py = cy + dy;
        if ((unsigned)py >= (unsigned)h) continue;
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= r2) {
                put_px(frame, w, h, cx + dx, py, col, a32);
            }
        }
    }
}

static void draw_ring(uint16_t *frame, int w, int h, int cx, int cy, int r, uint16_t col, unsigned a32)
{
    int r_in = r > 1 ? (r - 1) * (r - 1) : 0;
    int r_out = (r + 1) * (r + 1);
    for (int dy = -r - 1; dy <= r + 1; ++dy) {
        int py = cy + dy;
        if ((unsigned)py >= (unsigned)h) continue;
        for (int dx = -r - 1; dx <= r + 1; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= r_in && d2 <= r_out) {
                put_px(frame, w, h, cx + dx, py, col, a32);
            }
        }
    }
}

static void draw_line(uint16_t *frame, int w, int h, int x0, int y0, int x1, int y1,
                      uint16_t col, unsigned a32, int thick)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int guard = 0;
    while (guard++ < 1800) {
        if (thick <= 1) {
            put_px(frame, w, h, x0, y0, col, a32);
        } else {
            for (int oy = -thick / 2; oy <= thick / 2; ++oy)
                for (int ox = -thick / 2; ox <= thick / 2; ++ox)
                    put_px(frame, w, h, x0 + ox, y0 + oy, col, a32);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_dashed_line(uint16_t *frame, int w, int h, int x0, int y0, int x1, int y1,
                             uint16_t col, unsigned a32)
{
    int dx = x1 - x0, dy = y1 - y0;
    int steps = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    if (steps <= 0) return;
    for (int i = 0; i <= steps; ++i) {
        if (((i / 5) & 1) == 0) {
            int px = x0 + dx * i / steps;
            int py = y0 + dy * i / steps;
            put_px(frame, w, h, px, py, col, a32);
            put_px(frame, w, h, px, py + 1, col, a32 / 2u);
        }
    }
}

static void draw_round_box(uint16_t *frame, int w, int h, int x0, int y0, int x1, int y1,
                           uint16_t fill_col, unsigned fill_a, uint16_t border_col, unsigned border_a)
{
    for (int y = y0; y <= y1; ++y) {
        if ((unsigned)y >= (unsigned)h) continue;
        for (int x = x0; x <= x1; ++x) {
            if ((unsigned)x >= (unsigned)w) continue;
            bool corner = ((x == x0 || x == x1) && (y == y0 || y == y1)) ||
                          ((x == x0 + 1 || x == x1 - 1) && (y == y0 || y == y1) && (x1 - x0) > 8) ||
                          ((x == x0 || x == x1) && (y == y0 + 1 || y == y1 - 1) && (y1 - y0) > 8);
            if (corner) continue;
            bool is_edge = (x == x0 || x == x1 || y == y0 || y == y1 ||
                            ((x == x0 + 1 || x == x1 - 1) && (y == y0 + 1 || y == y1 - 1)));
            if (is_edge) put_px(frame, w, h, x, y, border_col, border_a);
            else put_px(frame, w, h, x, y, fill_col, fill_a);
        }
    }
}

static void draw_lightning(uint16_t *frame, int w, int h, int x0, int y0, int x1, int y1,
                           uint32_t seed, uint16_t outer_col, uint16_t core_col)
{
    int segs = 6;
    int px = x0, py = y0;
    for (int s = 1; s <= segs; ++s) {
        int nx = x0 + (x1 - x0) * s / segs;
        int ny = y0 + (y1 - y0) * s / segs;
        if (s < segs) {
            uint32_t hval = (seed * 2654435761u) ^ (uint32_t)(s * 9187);
            int jitter = (int)(hval % 19u) - 9;
            ny += jitter;
            nx += (int)((hval >> 8) % 9u) - 4;
        }
        draw_line(frame, w, h, px, py, nx, ny, outer_col, 24u, 3);
        draw_line(frame, w, h, px, py, nx, ny, core_col, 32u, 1);
        px = nx;
        py = ny;
    }
}

/* ==================== AQDV Asset Loader ==================== */

static uint16_t rd_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static int16_t rd_s16(const uint8_t *p)  { return (int16_t)rd_u16(p); }
static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void aquarium_dave_free_asset(void)
{
    free(g_art.raw);
    memset(&g_art, 0, sizeof(g_art));
}

static bool load_crops(dave_atlas_t *art,uint8_t *buf, size_t len)
{
    const size_t data = 20 + 512 + 12 * DIVER_FRAMES;
    if (len < data || buf[8] != DIVER_FRAMES || rd_u16(buf+4) != 144 ||
        rd_u16(buf+6) != 144 || rd_u32(buf+16) != len-20) return false;
    size_t at = data;
    for (int i=0; i<DIVER_FRAMES; ++i) {
        const uint8_t *m = buf + 20 + 512 + 12*i;
        int x=(int8_t)m[0], y=(int8_t)m[1], w=m[2], h=m[3];
        if (!w || !h || x < -72 || y < -72 || x+w > 72 || y+h > 72 ||
            (size_t)(w*h) > len-at) return false;
        for (int k=4; k<=8; ++k)
            if ((int8_t)m[k] < -72 || (int8_t)m[k] >= 72) return false;
        art->crops[i] = (diver_crop_t){buf+at,x,y,w,h};
        art->meta[i] = (dave_pose_meta_t){
            (int8_t)m[4],(int8_t)m[5],(int8_t)m[6],(int8_t)m[7],(int8_t)m[8],0
        };
        at += (size_t)w*h;
    }
    if (at != len) return false;
    art->count = DIVER_FRAMES;
    art->w = art->h = 144;
    art->palette = (const uint16_t *)(buf+20);
    art->raw = buf;
    return true;
}

static bool read_diver(dave_atlas_t *art,bool *from_sd)
{
    if (from_sd) *from_sd = false;
    size_t len = 0;
    bool is_sd = false;
    uint8_t *buf = aquarium_load_asset_bytes("aq_dave.bin", 640 * 1024, &len, &is_sd);
    if (!buf || len < 20) {
        free(buf);
        return false;
    }
    if (memcmp(buf, "AQDV", 4) != 0) {
        free(buf);
        return false;
    }
    int w = rd_u16(buf + 4);
    int h = rd_u16(buf + 6);
    int count = buf[8];
    int ver = buf[9];
    uint32_t payload = rd_u32(buf + 16);
    if (ver == 2) {
        if (!load_crops(art,buf, len)) {
            free(buf);
            return false;
        }
        if (from_sd) *from_sd = is_sd;
        return true;
    }
    if (ver != 1 || w < 32 || w > 256 || h < 32 || h > 256 || count < 6 || count > DAVE_POSE_MAX) {
        free(buf);
        return false;
    }
    size_t meta_sz = (size_t)count * 12u;
    size_t frame_sz = (size_t)w * (size_t)h * 3u;
    size_t need = 20u + meta_sz + (size_t)count * frame_sz;
    if (len < need || payload < meta_sz + (size_t)count * frame_sz) {
        free(buf);
        return false;
    }

    art->raw = buf;
    art->w = w;
    art->h = h;
    art->count = count;
    const uint8_t *mp = buf + 20;
    const uint8_t *pp = mp + meta_sz;
    for (int i = 0; i < count; ++i) {
        art->meta[i].muzzle_x   = rd_s16(mp + i * 12 + 0);
        art->meta[i].muzzle_y   = rd_s16(mp + i * 12 + 2);
        art->meta[i].mouth_x    = rd_s16(mp + i * 12 + 4);
        art->meta[i].mouth_y    = rd_s16(mp + i * 12 + 6);
        art->meta[i].head_top_y = rd_s16(mp + i * 12 + 8);
        art->rgb[i] = (const uint16_t *)(pp + (size_t)i * frame_sz);
        art->a32[i] = pp + (size_t)i * frame_sz + (size_t)w * (size_t)h * 2u;
    }
    if (from_sd) *from_sd = is_sd;
    return true;
}

static dave_atlas_t pending_art;

bool aquarium_dave_prepare_asset(bool *sd)
{
    memset(&pending_art,0,sizeof(pending_art));
    return read_diver(&pending_art,sd);
}

void aquarium_dave_finish_asset(bool commit)
{
    if(commit) {
        free(g_art.raw);
        g_art=pending_art;
    } else free(pending_art.raw);
    memset(&pending_art,0,sizeof(pending_art));
}

bool aquarium_dave_load_asset(bool *from_sd)
{
    bool ok=aquarium_dave_prepare_asset(from_sd);
    aquarium_dave_finish_asset(ok);
    return ok;
}

bool aquarium_dave_art_ready(void) { return g_art.raw != NULL && g_art.count >= 6; }
unsigned aquarium_dave_pose_count(void) { return (unsigned)g_art.count; }

/* ==================== Pose Selection & Anchors ==================== */

enum { TURN_HALF_MS = 150 };

static int clip_frame(int first, int count, unsigned duration)
{
    unsigned n = g_dave.pose_ms * count / duration;
    return first + (int)(n >= (unsigned)count ? (unsigned)count-1 : n);
}

static bool can_turn(void)
{
    return g_dave.state == DAVE_STATE_PATROL || g_dave.state == DAVE_STATE_STALK ||
           g_dave.state == DAVE_STATE_CAVE_WATCH || g_dave.state == DAVE_STATE_THINK ||
           g_dave.state == DAVE_STATE_AIM || g_dave.state == DAVE_STATE_FLEE_SHARK;
}

static int motion_frame(void)
{
    unsigned ms = g_dave.pose_ms;
    if (can_turn() && abs(g_dave.turn_ms) < TURN_HALF_MS-20)
        return TURN + dave_clamp((TURN_HALF_MS-g_dave.turn_ms)*5/(2*TURN_HALF_MS),0,4);
    switch (g_dave.state) {
    case DAVE_STATE_DIVE_IN: return clip_frame(DIVE,6,1300);
    case DAVE_STATE_SURFACE_OUT: return clip_frame(RISE,6,dave_clamp(g_dave.rise_ms,480,1050));
    case DAVE_STATE_BUBBLE: return ms<320 ? SIGNAL : SCOOP+(ms/210)%2;
    case DAVE_STATE_DASH: return SPRINT+(ms/52)%6;
    case DAVE_STATE_STEALTH: return SWIM+(ms/137)%8;
    case DAVE_STATE_THINK: return THINK+(ms/170)%4;
    case DAVE_STATE_CAVE_WATCH: return HOVER+(ms/145)%6;
    case DAVE_STATE_AIM:
        if (g_dave.tool == DAVE_TOOL_NET) return clip_frame(NET,2,350);
        if (g_dave.tool == DAVE_TOOL_TRANQ || g_dave.tool == DAVE_TOOL_SHOCK) return SIGNAL;
        return REACH;
    case DAVE_STATE_NET_FLY: return clip_frame(NET+2,4,420);
    case DAVE_STATE_HARPOON_FLY: return REACH+1;
    case DAVE_STATE_TRANQ_FLY:
    case DAVE_STATE_SHOCK_FLY: return SIGNAL+1;
    case DAVE_STATE_TUG: return PULL+(ms/150)%2;
    case DAVE_STATE_COLLECT_SLEEP: return SCOOP+(ms/180)%2;
    case DAVE_STATE_CELEBRATE: return CHEER+(ms/125)%4;
    case DAVE_STATE_RECOIL_PUFFER:
    case DAVE_STATE_FLEE_SHARK: return FLEE+(ms/82)%4;
    default:
        if (abs(g_dave.vx)+abs(g_dave.vy) >= 46) return SPRINT+(g_dave.swim_ms/75)%6;
        if (abs(g_dave.vx)+abs(g_dave.vy) <= 9) return HOVER+(g_dave.swim_ms/145)%6;
        return SWIM+(g_dave.swim_ms/96)%8;
    }
}

static int legacy_pose(void)
{
    int have12 = g_art.count >= 12;
    switch (g_dave.state) {
    case DAVE_STATE_THINK:
        return have12 ? DAVE_POSE_THINK : DAVE_POSE_SWIM_A;
    case DAVE_STATE_AIM:
        if (have12) {
            if (g_dave.tool == DAVE_TOOL_NET)   return DAVE_POSE_SHOOT_NET;
            if (g_dave.tool == DAVE_TOOL_TRANQ) return DAVE_POSE_SHOOT_TRANQ;
            if (g_dave.tool == DAVE_TOOL_SHOCK) return DAVE_POSE_SHOOT_SHOCK;
        }
        return DAVE_POSE_AIM_HARPOON;
    case DAVE_STATE_HARPOON_FLY:
        return DAVE_POSE_AIM_HARPOON;
    case DAVE_STATE_NET_FLY:
        return have12 ? DAVE_POSE_SHOOT_NET : DAVE_POSE_AIM_HARPOON;
    case DAVE_STATE_TRANQ_FLY:
        return have12 ? DAVE_POSE_SHOOT_TRANQ : DAVE_POSE_AIM_HARPOON;
    case DAVE_STATE_SHOCK_FLY:
        return have12 ? DAVE_POSE_SHOOT_SHOCK : DAVE_POSE_AIM_HARPOON;
    case DAVE_STATE_TUG:
        return DAVE_POSE_TUG_ROPE;
    case DAVE_STATE_COLLECT_SLEEP:
        return have12 ? (((g_dave.swim_ms / 240) & 1) ? DAVE_POSE_SCOOP_NET : DAVE_POSE_SWIM_A)
                      : (((g_dave.swim_ms / 220) & 1) ? DAVE_POSE_SWIM_B : DAVE_POSE_SWIM_A);
    case DAVE_STATE_CELEBRATE:
        if (have12) return (g_dave.celebrate_pose_alt & 1u) ? DAVE_POSE_SCOOP_NET : DAVE_POSE_CELEBRATE;
        return g_art.count > 4 ? 4 : DAVE_POSE_SWIM_A;
    case DAVE_STATE_RECOIL_PUFFER:
    case DAVE_STATE_FLEE_SHARK:
        return have12 ? DAVE_POSE_PANIC : (g_art.count > 5 ? 5 : DAVE_POSE_SWIM_A);
    default:
        return ((g_dave.swim_ms / 280) & 1) ? DAVE_POSE_SWIM_B : DAVE_POSE_SWIM_A;
    }
}

static int current_pose(void)
{
    if (actor == &peer && g_art.palette && peer.peer_pose < (unsigned)g_art.count) return peer.peer_pose;
    return g_art.palette ? motion_frame() : legacy_pose();
}

unsigned aquarium_dave_frame(void) { return (unsigned)current_pose(); }

/* Turn frames already have both directions baked in. */
static int frame_direction(int pose)
{
    return g_art.palette && pose >= TURN && pose < HOVER ? 1 : g_dave.dir;
}

static void get_muzzle_xy16(int *mx16, int *my16)
{
    int p = current_pose();
    int ox = 46, oy = 0;
    if (g_art.raw && p < g_art.count) {
        ox = g_art.meta[p].muzzle_x;
        oy = g_art.meta[p].muzzle_y;
    }
    *mx16 = g_dave.x16 + frame_direction(p) * ox * 16;
    *my16 = g_dave.y16 + oy * 16;
}

/* Keep simulation geometry independent of animation phase. The same
 * save and tick sequence should play identically on v1 and v2 cards. */
static void action_origin(int *x, int *y)
{
    static const int8_t offsets[DAVE_POSE_MAX][2] = {
        {34,20},{32,15},{55,8},{49,-5},{54,4},{42,-5},
        {36,-2},{54,-4},{18,-5},{-15,-19},{22,-26},{41,4}
    };
    if (!g_art.palette) {
        get_muzzle_xy16(x,y);
        return;
    }
    int p = legacy_pose();
    *x = g_dave.x16 + g_dave.dir * offsets[p][0] * 16;
    *y = g_dave.y16 + offsets[p][1] * 16;
}

static void get_mouth_xy16(int *bx16, int *by16)
{
    int p = current_pose();
    int ox = 24, oy = -6;
    if (g_art.raw && p < g_art.count) {
        ox = g_art.meta[p].mouth_x;
        oy = g_art.meta[p].mouth_y;
    }
    *bx16 = g_dave.x16 + frame_direction(p) * ox * 16;
    *by16 = g_dave.y16 + oy * 16;
}

static int get_head_top_y(void)
{
    int p = current_pose();
    int oy = -32;
    if (g_art.raw && p < g_art.count) oy = g_art.meta[p].head_top_y;
    return g_dave.y16 / 16 + oy;
}

/* ==================== Helpers & AI Lifecycle ==================== */

static void set_icon(int kind, int ms)
{
    g_dave.icon_kind = kind;
    g_dave.icon_ms = ms;
}

static void emit_bubble(dave_step_out_t *out, int x16, int y16)
{
    if (out->bubble_count < 4) {
        out->bubble_x16[out->bubble_count] = x16;
        out->bubble_y16[out->bubble_count] = y16;
        ++out->bubble_count;
    }
}

static void emit_ripple(dave_step_out_t *out, int x, int y, int scare)
{
    if (out->ripple_count < 2) {
        out->ripple_x[out->ripple_count] = x;
        out->ripple_y[out->ripple_count] = y;
        out->ripple_scare[out->ripple_count] = scare;
        ++out->ripple_count;
    }
}

static void equip_tool(dave_tool_t t, bool show_flash)
{
    bool changed = (g_dave.tool != t);
    g_dave.tool = t;
    g_dave.tools_used_mask |= (1u << (unsigned)t);
    g_dave.badge_ms = 2200;
    if (changed || show_flash) g_dave.badge_flash_ms = 650;
}

static void start_think_switch(dave_tool_t next_tool)
{
    g_dave.state = DAVE_STATE_THINK;
    g_dave.state_ms = 820;
    g_dave.vx /= 3;
    g_dave.vy /= 3;
    equip_tool(next_tool, true);
    set_icon(ICON_QUEST, 820);
}

void aquarium_dave_reset(bool active, unsigned caught_total)
{
    memset(&g_dave, 0, sizeof(g_dave));
    g_dave.enabled = active;
    g_dave.caught_total = caught_total;
    g_dave.dir = 1;
    g_dave.target_fish = -1;
    g_dave.ordered_fish = -1;
    g_dave.watch_portal = -1;
    g_dave.last_miss_fish = -1;
    g_dave.shock_prompt_fish = -1;
    g_dave.turn_ms = TURN_HALF_MS;
    g_dave.rng = 0xD47E1234u ^ (caught_total * 2654435761u);
    g_dave.breath_ms = 900;
    if (active) {
        g_dave.state = DAVE_STATE_DIVE_IN;
        g_dave.x16 = 340 * 16;
        g_dave.y16 = -48 * 16;
        g_dave.state_ms = 1400;
        g_dave.patrol_x16 = 480 * 16;
        g_dave.patrol_y16 = 190 * 16;
        equip_tool(DAVE_TOOL_HARPOON, true);
    } else {
        g_dave.state = DAVE_STATE_OFF;
    }
}

static void start_ascent(void)
{
    g_dave.state = DAVE_STATE_SURFACE_OUT;
    g_dave.pose_ms = 0;
    g_dave.rise_y16 = g_dave.y16;
    int distance = g_dave.y16/16 + (g_art.h ? g_art.h/2+2 : 40);
    g_dave.rise_ms = dave_clamp(distance*6, 480, 3000);
    g_dave.state_ms = g_dave.rise_ms;
}

void aquarium_dave_set_active(bool active)
{
    if (active == g_dave.enabled) return;
    g_dave.enabled = active;
    if (active) {
        g_dave.round_count = g_dave.last_catch_ms = g_dave.round_ms = 0;
        g_dave.move_ready=g_dave.bubble_ready=g_dave.dash_ready=g_dave.stealth_ready=0;
        g_dave.cages=g_dave.cage_catches=g_dave.dashes=g_dave.veils=0;
        g_dave.impact_ms = g_dave.counter_ms = g_dave.order_ms = 0;
        g_dave.target_fish = -1;
        g_dave.ordered_fish = -1;
        g_dave.watch_portal = -1;
        g_dave.consecutive_misses = 0;
        if (g_dave.state == DAVE_STATE_OFF || g_dave.state == DAVE_STATE_SURFACE_OUT) {
            g_dave.state = DAVE_STATE_DIVE_IN;
            g_dave.x16 = dave_rand_range(260, 960) * 16;
            g_dave.y16 = -44 * 16;
            g_dave.vx = 0;
            g_dave.vy = 48;
            g_dave.dir = g_dave.x16 < 640 * 16 ? 1 : -1;
            g_dave.pose_ms = g_dave.swim_ms = 0;
            g_dave.turn_ms = TURN_HALF_MS*g_dave.dir;
            g_dave.state_ms = 1350;
            g_dave.patrol_x16 = dave_clamp(g_dave.x16 / 16 + g_dave.dir * 160, 220, 1060) * 16;
            g_dave.patrol_y16 = 185 * 16;
            equip_tool(DAVE_TOOL_HARPOON, true);
        }
    } else {
        g_dave.target_fish = -1;
        g_dave.ordered_fish = -1;
        if (g_dave.state != DAVE_STATE_OFF) {
            start_ascent();
            set_icon(ICON_NONE, 0);
            g_dave.badge_ms = 0;
        }
    }
}

bool aquarium_dave_is_active(void) { return g_dave.enabled; }
bool aquarium_dave_is_visible(void) { return g_dave.state != DAVE_STATE_OFF; }
unsigned aquarium_dave_get_caught(void) { return g_dave.caught_total; }
dave_state_t aquarium_dave_get_state(void) { return g_dave.state; }
dave_tool_t aquarium_dave_get_tool(void) { return g_dave.tool; }

void aquarium_dave_get_stats(unsigned *caught, unsigned *misses, uint32_t *tools_used_mask)
{
    if (caught) *caught = g_dave.caught_total;
    if (misses) *misses = g_dave.misses_total;
    if (tools_used_mask) *tools_used_mask = g_dave.tools_used_mask;
}

void aquarium_dave_set_challenge(bool challenge) { local.challenge = challenge; }
bool aquarium_dave_challenge(void) { return local.challenge; }
/* A quiet approach suppresses flight, but does not restart the search. */
unsigned aquarium_dave_search_ms(void)
{
    return local.enabled ? local.round_ms-local.last_catch_ms : 0;
}
unsigned aquarium_dave_round_count(void) { return local.round_count; }

void aquarium_dave_cancel_target(void)
{
    local.ordered_fish = local.target_fish = local.shock_prompt_fish = -1;
    local.watch_portal = -1;
    local.order_ms = local.impact_ms = 0;
    if (local.enabled && local.state != DAVE_STATE_DIVE_IN) {
        local.state = DAVE_STATE_PATROL;
        local.state_ms = 350;
        local.pose_ms = 0;
    }
}

void aquarium_dave_moves(unsigned *cages, unsigned *lifted, unsigned *dashes, unsigned *veils)
{
    *cages=local.cages;
    *lifted=local.cage_catches;
    *dashes=local.dashes;
    *veils=local.veils;
}

void aquarium_dave_snapshot(aquarium_sync_diver_t *d)
{
    if (local.state == DAVE_STATE_OFF) { *d=(aquarium_sync_diver_t){0}; return; }
    bool ordered = local.ordered_fish>=0 && local.order_ms>0 && local.state!=DAVE_STATE_TUG && local.state<DAVE_STATE_BUBBLE;
    *d = (aquarium_sync_diver_t){
        .x=local.x16/16, .y=local.y16/16,
        .px=dave_clamp(local.proj_x16/16,-256,AQUARIUM_WORLD_W+256),
        .py=dave_clamp(local.proj_y16/16,-256,AQUARIUM_H+256),
        .ix=local.impact_x, .iy=local.impact_y, .impact_ms=local.impact_ms,
        .effect=local.impact_kind, .elapsed=local.pose_ms, .phase=local.clock_ms,
        .captured=local.round_count, .state=local.state, .tool=local.tool, .frame=current_pose(),
        .flags=(local.dir<0) | local.tug_shocked<<2 |
               local.challenge<<3 | ordered<<4,
        .radius=local.net_radius, .target=1+(ordered ? local.ordered_fish : local.target_fish),
        .badge=(local.badge_ms>0 ? 128 : 0) | local.icon_kind
    };
}

/* The UI thread selects this read-only pose just for the two draw calls.
 * No peer AI step, local profile write or random number consumption. */
void aquarium_dave_render_peer(const aquarium_sync_diver_t *d)
{
    actor = &local;
    if (!d || !d->state) return;
    peer = (dave_t){
        .state=d->state,.tool=d->tool,.peer_pose=d->frame,.dir=(d->flags&1)?-1:1,
        .pose_ms=d->elapsed,.clock_ms=d->phase,.swim_ms=d->phase,
        .x16=d->x*16,.y16=d->y*16,.proj_x16=d->px*16,.proj_y16=d->py*16,
        .tug_shocked=(d->flags&4)!=0,.net_radius=d->radius,.target_fish=(int)d->target-1,
        .impact_ms=d->impact_ms,.impact_kind=d->effect,.impact_x=d->ix,.impact_y=d->iy,
        .ordered_fish=(d->flags&16) ? (int)d->target-1 : -1,.order_ms=(d->flags&16)?1:0,
        .badge_ms=d->badge&128,.icon_kind=d->badge&7,.icon_ms=1
    };
    actor=&peer;
}

void aquarium_dave_order_fish(int fish_idx)
{
    if (!g_dave.enabled || fish_idx < 0) return;
    g_dave.ordered_fish = fish_idx;
    g_dave.order_ms = 1400;
    if (g_dave.state == DAVE_STATE_PATROL || g_dave.state == DAVE_STATE_CAVE_WATCH ||
        g_dave.state == DAVE_STATE_STALK || g_dave.state == DAVE_STATE_AIM) {
        g_dave.target_fish = fish_idx;
        g_dave.state = DAVE_STATE_STALK;
        g_dave.state_ms = 4200;
        set_icon(ICON_ALERT, 900);
    }
}

static void steer_dave(int tx16, int ty16, int max_spd, int dt_ms, int world_w, int screen_h)
{
    int dx = tx16 - g_dave.x16;
    int dy = ty16 - g_dave.y16;
    int gx = dave_clamp(dx / 24, -max_spd, max_spd);
    int gy = dave_clamp(dy / 24, -max_spd * 3 / 4, max_spd * 3 / 4);
    int step = dave_clamp(dt_ms, 10, 50);
    g_dave.vx += (gx - g_dave.vx) * step / 130;
    g_dave.vy += (gy - g_dave.vy) * step / 130;
    g_dave.x16 += g_dave.vx * dt_ms / 33;
    g_dave.y16 += g_dave.vy * dt_ms / 33;
    g_dave.x16 = dave_clamp(g_dave.x16, 84 * 16, (world_w - 84) * 16);
    g_dave.y16 = dave_clamp(g_dave.y16, 82 * 16, (screen_h - 102) * 16);
    if (abs(g_dave.vx) > 6) g_dave.dir = g_dave.vx > 0 ? 1 : -1;
}

static int count_cluster_near(const dave_fish_view_t *fishes, int fish_n, int cx16, int cy16, int rad_px)
{
    int cnt = 0;
    for (int i = 0; i < fish_n; ++i) {
        if (fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx >= 0) continue;
        int d = abs(fishes[i].x16 - cx16) + abs(fishes[i].y16 - cy16);
        if (d < rad_px * 16) ++cnt;
    }
    return cnt;
}

static int count_alive_fish(const dave_fish_view_t *fishes, int fish_n)
{
    int cnt = 0;
    for (int i = 0; i < fish_n; ++i) {
        if (!fishes[i].eaten) ++cnt;
    }
    return cnt;
}

static void finish_dive(dave_step_out_t *out)
{
    g_dave.enabled = false;
    g_dave.target_fish = -1;
    g_dave.ordered_fish = -1;
    g_dave.watch_portal = -1;
    g_dave.badge_ms = 0;
    start_ascent();
    set_icon(ICON_STAR, 1400);
    out->finished = true;
    out->sfx_id = AQUARIUM_SFX_SPLASH;
    out->has_toast=true;
    out->toast_ms=1700;
    snprintf(out->toast_zh,sizeof(out->toast_zh),"%s · 本次捕获 %u 条",g_dave.challenge ? "挑战完成" : "收工上浮",g_dave.round_count);
    snprintf(out->toast_en,sizeof(out->toast_en),"Dive complete · %u caught",g_dave.round_count);
}

/* Watch an occupied opening instead of guessing a cave. A hidden fish
 * can only become a target once it is visible outside the opening. */
static void watch_cave(int portal)
{
    g_dave.watch_portal = portal;
    g_dave.target_fish = -1;
    g_dave.state = DAVE_STATE_CAVE_WATCH;
    g_dave.state_ms = 2600;
    set_icon(ICON_QUEST, 1100);
}

static int pick_target_fish(const dave_fish_view_t *fishes, int fish_n, int world_w,
                            int puffer_kind, dave_tool_t *out_tool,
                            bool *pause)
{
    *pause = false;

    /* 1. Sleeping fish -> scoop right away! */
    for (int i = 0; i < fish_n; ++i) {
        if (!fishes[i].eaten && !fishes[i].blocked && fishes[i].sleeping) {
            *out_tool = DAVE_TOOL_TRANQ;
            return i;
        }
    }
    /* 2. Shocked fish -> finish reeling with Shock Harpoon! */
    for (int i = 0; i < fish_n; ++i) {
        if (!fishes[i].eaten && !fishes[i].blocked && fishes[i].shocked) {
            *out_tool = DAVE_TOOL_SHOCK;
            return i;
        }
    }
    /* 3. Prefer the fish selected by touch. */
    if (g_dave.ordered_fish >= 0 && g_dave.ordered_fish < fish_n && !fishes[g_dave.ordered_fish].eaten && !fishes[g_dave.ordered_fish].blocked) {
        int idx = g_dave.ordered_fish;
        if (fishes[idx].kind == puffer_kind) *out_tool = DAVE_TOOL_TRANQ;
        else if (fishes[idx].size >= 27) *out_tool = DAVE_TOOL_SHOCK;
        else *out_tool = DAVE_TOOL_HARPOON;
        return idx;
    }
    g_dave.ordered_fish = -1;

    /* 4. Score visible fish and select a skill. */
    int best = -1, best_score = 1 << 29;
    dave_tool_t best_tool = DAVE_TOOL_HARPOON;

    for (int i = 0; i < fish_n; ++i) {
        const dave_fish_view_t *f = &fishes[i];
        if (f->eaten || f->blocked || f->cave_idx >= 0) continue;
        if (f->x16 < 24 * 16 || f->x16 > (world_w - 24) * 16) continue;
        int dist = abs(f->x16 - g_dave.x16) / 16 + abs(f->y16 - g_dave.y16) / 16;
        int cluster = count_cluster_near(fishes, fish_n, f->x16, f->y16, 130);
        int score = dist - f->size * 2;
        dave_tool_t t = DAVE_TOOL_HARPOON;

        if (f->kind == puffer_kind && (g_dave.learned_puffer || f->puffed)) {
            t = DAVE_TOOL_TRANQ;
            score -= 80;
        } else if (i == g_dave.shock_prompt_fish) {
            t = DAVE_TOOL_SHOCK;
            score -= 140;
        } else if (cluster >= 2 && f->size <= 24) {
            t = DAVE_TOOL_NET;
            score -= 110;
        } else if (f->evade_mode == FISH_EVADE_ZIGZAG || g_dave.consecutive_misses >= 1) {
            t = (dave_rand() & 1u) ? DAVE_TOOL_NET : DAVE_TOOL_SHOCK;
            score -= 90;
        } else if (f->size >= 25 && (dave_rand() % 10u) < 6u) {
            t = ((dave_rand() % 3u) != 0u) ? DAVE_TOOL_SHOCK : DAVE_TOOL_TRANQ;
            if (t == DAVE_TOOL_SHOCK) {
                score -= 75;
            } else {
                score -= 60;
            }
        }
        if (score < best_score) {
            best_score = score;
            best = i;
            best_tool = t;
        }
    }
    *out_tool = best_tool;
    *pause = best_tool != DAVE_TOOL_HARPOON;
    return best;
}

static void record_catch(int fish_idx, const dave_fish_view_t *fishes, int fish_n,
                         dave_tool_t tool, dave_step_out_t *out)
{
    if (fish_idx < 0 || fish_idx >= fish_n || fish_idx >= 64) return;
    uint64_t bit = UINT64_C(1) << fish_idx;
    if ((out->caught_mask & bit) || fishes[fish_idx].eaten || fishes[fish_idx].blocked) return;
    out->caught_mask |= bit;
    ++g_dave.round_count;
    g_dave.last_catch_ms=g_dave.round_ms;
    g_dave.impact_x = (tool==DAVE_TOOL_NET ? g_dave.proj_x16 : fishes[fish_idx].x16) / 16;
    g_dave.impact_y = (tool==DAVE_TOOL_NET ? g_dave.proj_y16 : fishes[fish_idx].y16) / 16;
    /* The bubble has its own release animation. */
    g_dave.impact_kind = tool==DAVE_TOOL_COUNT ? 0 : tool+1;
    g_dave.impact_ms = g_dave.impact_kind ? 500 : 0;
    ++g_dave.caught_total;
    g_dave.consecutive_misses = 0;
    if (fish_idx == g_dave.ordered_fish) g_dave.ordered_fish = -1;
    if (fish_idx == g_dave.shock_prompt_fish) g_dave.shock_prompt_fish = -1;
}

static void enter_celebrate(dave_step_out_t *out)
{
    g_dave.state = DAVE_STATE_CELEBRATE;
    g_dave.state_ms = 1150;
    g_dave.target_fish = -1;
    g_dave.vx /= 4;
    g_dave.vy = -10;
    ++g_dave.celebrate_pose_alt;
    set_icon(ICON_STAR, 1100);
    out->sfx_id = AQUARIUM_SFX_CATCH;
}

/* Special moves temporarily replace pursuit, leaving the selected gear intact.
 * Deadlines use round time, not the number of animation frames. */
enum { BUBBLE_MS=1480, DASH_MS=560, STEALTH_MS=1650 };

static void begin_move(dave_state_t state, unsigned duration, unsigned recovery)
{
    g_dave.state=state;
    g_dave.state_ms=duration;
    g_dave.move_ready=g_dave.round_ms+duration+recovery;
    g_dave.badge_ms=g_dave.icon_ms=0;
    g_dave.icon_kind=ICON_NONE;
    g_dave.vx=g_dave.vy=0;
}

static bool try_move(const dave_fish_view_t *f, int world_w, int screen_h,
                     int puffer_kind, dave_step_out_t *out)
{
    unsigned now=g_dave.round_ms;
    if (aquarium_dave_search_ms()>=14000) return false;
    if (now<g_dave.move_ready || f->sleeping || f->shocked || f->puffed) return false;
    int dx=(f->x16-g_dave.x16)/16, dy=(f->y16-g_dave.y16)/16;
    int distance=abs(dx)+abs(dy);
    if (now>=g_dave.dash_ready && abs(dx)>285 && abs(dy)<230) {
        int dir=dx>0 ? 1 : -1;
        int travel=dave_clamp(abs(dx)-168,100,245);
        int x=dave_clamp(g_dave.x16/16+dir*travel,84,world_w-84);
        if (world_w>AQUARIUM_W && x>=AQUARIUM_W-24 && x<AQUARIUM_RIGHT_VIEW_X+24)
            x=dir>0 ? AQUARIUM_RIGHT_VIEW_X+24 : AQUARIUM_W-24;
        g_dave.dir=dir;
        g_dave.proj_x16=g_dave.x16;
        g_dave.proj_y16=g_dave.y16;
        g_dave.dash_x16=x*16;
        g_dave.dash_y16=dave_clamp(g_dave.y16/16+dave_clamp(dy,-64,64),84,screen_h-102)*16;
        begin_move(DAVE_STATE_DASH,DASH_MS,150);
        g_dave.dash_ready=now+5700;
        ++g_dave.dashes;
        out->sfx_id=AQUARIUM_SFX_BUBBLE;
        return true;
    }
    if (now>=g_dave.bubble_ready && f->size<=24 && f->kind!=puffer_kind &&
        !f->bubble_blocked && distance<=280 && abs(dy)<110) {
        g_dave.dir=dx>=0 ? 1 : -1;
        begin_move(DAVE_STATE_BUBBLE,BUBBLE_MS,800);
        g_dave.bubble_ready=now+10900;
        ++g_dave.cages;
        out->sfx_id=AQUARIUM_SFX_BUBBLE;
        return true;
    }
    if (now>=g_dave.stealth_ready && distance<=415 &&
        (f->alerted || f->size<=24 || g_dave.consecutive_misses)) {
        g_dave.dir=dx>=0 ? 1 : -1;
        begin_move(DAVE_STATE_STEALTH,STEALTH_MS,330);
        g_dave.stealth_ready=now+8500;
        ++g_dave.veils;
        return true;
    }
    return false;
}

int aquarium_dave_bubble_lift(unsigned elapsed)
{
    int t=dave_clamp((int)elapsed-310,0,1050);
    return DAVE_BUBBLE_LIFT*t*(2100-t)/(1050*1050);
}

static void step_move(const dave_fish_view_t *fishes, int fish_n, int dt,
                      int world_w, int screen_h, dave_step_out_t *out)
{
    int i=g_dave.target_fish;
    if (i<0 || i>=fish_n || fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx>=0) {
        aquarium_dave_cancel_target();
        return;
    }
    const dave_fish_view_t *f=&fishes[i];
    if (g_dave.state==DAVE_STATE_BUBBLE) {
        if (f->bubble_blocked || f->puffed) {
            aquarium_dave_cancel_target();
            return;
        }
        g_dave.dir=f->x16>=g_dave.x16 ? 1 : -1;
        if (g_dave.state_ms<=0) {
            int y=f->y16-DAVE_BUBBLE_LIFT*16;
            for (int k=-1;k<=1;k++) emit_bubble(out,f->x16+k*17*16,y+abs(k)*6*16);
            record_catch(i,fishes,fish_n,DAVE_TOOL_COUNT,out);
            ++g_dave.cage_catches;
            enter_celebrate(out);
        }
        return;
    }
    if (g_dave.state==DAVE_STATE_DASH) {
        int t=dave_clamp((int)g_dave.pose_ms*256/DASH_MS,0,256);
        int ease=t*t*(768-2*t)/65536;
        g_dave.x16=g_dave.proj_x16+(g_dave.dash_x16-g_dave.proj_x16)*ease/256;
        g_dave.y16=g_dave.proj_y16+(g_dave.dash_y16-g_dave.proj_y16)*ease/256;
        if (g_dave.pose_ms/95!=(g_dave.pose_ms-dt)/95)
            emit_bubble(out,g_dave.x16-g_dave.dir*42*16,g_dave.y16);
    } else {
        int side=f->x16>=g_dave.x16 ? -1 : 1;
        int x=dave_clamp(f->x16/16+side*158,95,world_w-95);
        steer_dave(x*16,f->y16,43,dt,world_w,screen_h);
        g_dave.dir=-side;
    }
    if (g_dave.state_ms<=0) {
        g_dave.state=DAVE_STATE_STALK;
        g_dave.state_ms=3800;
    }
}


/* ==================== Autonomous Step Machine ==================== */

void aquarium_dave_step(int dt_ms, int world_w, int screen_h,
                        const dave_fish_view_t *fishes, int fish_n,
                        const dave_portal_view_t *portals, int portal_n,
                        const dave_shark_view_t *shark,
                        int puffer_kind,
                        dave_step_out_t *out)
{
    memset(out, 0, sizeof(*out));
    out->puffer_hit_idx = -1;
    out->sleep_fish_idx = -1;
    out->shock_fish_idx = -1;
    out->pull_fish_idx  = -1;
    out->escape_fish_idx = -1;
    out->dodge_fish_idx = -1;
    out->aim_target_idx = -1;
    out->sfx_id         = -1;

    if (g_dave.state == DAVE_STATE_OFF) return;
    if (dt_ms <= 0) dt_ms = 16;
    if (dt_ms > 66) dt_ms = 66;

    g_dave.clock_ms += (uint32_t)dt_ms;
    g_dave.counter_ms = dave_clamp(g_dave.counter_ms-dt_ms,0,5000);
    g_dave.impact_ms = dave_clamp(g_dave.impact_ms-dt_ms,0,500);
    g_dave.order_ms = dave_clamp(g_dave.order_ms-dt_ms,0,1400);
    if (g_dave.enabled) {
        g_dave.round_ms += dt_ms;
        if (!g_dave.challenge && (g_dave.round_ms >= 55000 ||
            (g_dave.round_count >= 4 && !g_dave.impact_ms))) {
            finish_dive(out);
            return;
        }
    }
    dave_state_t previous = g_dave.state;
    g_dave.pose_ms += dt_ms;
    g_dave.swim_ms += dt_ms;
    if (g_dave.icon_ms > 0) {
        g_dave.icon_ms -= dt_ms;
        if (g_dave.icon_ms <= 0) { g_dave.icon_ms = 0; g_dave.icon_kind = ICON_NONE; }
    }
    if (g_dave.badge_ms > 0) g_dave.badge_ms = g_dave.badge_ms > dt_ms ? g_dave.badge_ms - dt_ms : 0;
    if (g_dave.badge_flash_ms > 0) g_dave.badge_flash_ms = g_dave.badge_flash_ms > dt_ms ? g_dave.badge_flash_ms - dt_ms : 0;
    if (g_dave.miss_fx_ms > 0) g_dave.miss_fx_ms = g_dave.miss_fx_ms > dt_ms ? g_dave.miss_fx_ms - dt_ms : 0;
    if (g_dave.puffer_lesson_ms > 0) {
        g_dave.puffer_lesson_ms -= dt_ms;
        if (g_dave.puffer_lesson_ms <= 0) g_dave.learned_puffer = false;
    }

    /* Periodic regulator breathing bubbles */
    g_dave.breath_ms -= dt_ms;
    if (g_dave.breath_ms <= 0 && g_dave.y16 > 56 * 16 && g_dave.state!=DAVE_STATE_STEALTH) {
        g_dave.breath_ms = dave_rand_range(850, 1550);
        int bx, by;
        get_mouth_xy16(&bx, &by);
        emit_bubble(out, bx, by);
        if ((dave_rand() & 3u) == 0u) emit_bubble(out, bx + g_dave.dir * 8 * 16, by - 10 * 16);
    }

    /* Shark hazard check: flee & counter-fire Modified Hush Dart! */
    if (shark && shark->active && !shark->exiting &&
        g_dave.state != DAVE_STATE_DIVE_IN && g_dave.state != DAVE_STATE_SURFACE_OUT &&
        !g_dave.counter_ms && g_dave.state != DAVE_STATE_TRANQ_FLY &&
        g_dave.state != DAVE_STATE_FLEE_SHARK) {
        int sdist = abs(shark->x16 - g_dave.x16) / 16 + abs(shark->y16 - g_dave.y16) / 16;
        if (sdist < 330) {
            g_dave.state = DAVE_STATE_FLEE_SHARK;
            g_dave.state_ms = 2300;
            g_dave.counter_ms = 4200;
            g_dave.target_fish = -1;
            equip_tool(DAVE_TOOL_TRANQ, true);
            set_icon(ICON_SHOCK, 1800);
        }
    }

    g_dave.state_ms -= dt_ms;

    switch (g_dave.state) {
    case DAVE_STATE_DIVE_IN: {
        int target_y = 185 * 16;
        g_dave.vy = dave_clamp((target_y - g_dave.y16) / 16, 18, 66);
        g_dave.y16 += g_dave.vy * dt_ms / 33;
        g_dave.x16 += g_dave.dir * 12 * dt_ms / 33;
        if (g_dave.y16 >= 48 * 16 && g_dave.y16 <= 72 * 16) {
            emit_ripple(out, g_dave.x16 / 16, 56, 0);
            emit_bubble(out, g_dave.x16 - 14 * 16, g_dave.y16);
            emit_bubble(out, g_dave.x16 + 14 * 16, g_dave.y16 + 8 * 16);
        }
        if (g_dave.y16 >= target_y - 16 * 16 || g_dave.state_ms <= 0) {
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 750;
            g_dave.patrol_x16 = dave_rand_range(220, world_w - 220) * 16;
            g_dave.patrol_y16 = dave_rand_range(130, screen_h - 140) * 16;
        }
        break;
    }

    case DAVE_STATE_SURFACE_OUT: {
        /* Ease into the ascent, then keep moving until the entire sprite
         * clears the surface. A fixed timeout used to cut deep dives short. */
        int last_y = g_dave.y16;
        int top = -(g_art.h ? g_art.h/2+2 : 40) * 16;
        int elapsed = g_dave.rise_ms - dave_clamp(g_dave.state_ms,0,g_dave.rise_ms);
        int t = 1024*elapsed / g_dave.rise_ms;
        int progress = t*(512+t/2)/1024;
        g_dave.y16 = g_dave.rise_y16 - (g_dave.rise_y16-top)*progress/1024;
        if (g_dave.y16 <= 56 * 16 && last_y > 56 * 16) {
            emit_ripple(out, g_dave.x16 / 16, 54, 0);
            emit_bubble(out, g_dave.x16, 60 * 16);
        }
        if (g_dave.y16 <= top) {
            g_dave.state = DAVE_STATE_OFF;
        }
        break;
    }

    case DAVE_STATE_PATROL: {
        int alive_n = count_alive_fish(fishes, fish_n);
        if (alive_n == 0) {
            finish_dive(out);
            break;
        }
        int bob = dave_sin256(g_dave.clock_ms / 24u) * 12;
        steer_dave(g_dave.patrol_x16, g_dave.patrol_y16 + bob, 32, dt_ms, world_w, screen_h);

        /* Priority 1: Scoop up any sleeping fish */
        for (int i = 0; i < fish_n; ++i) {
            if (!fishes[i].eaten && !fishes[i].blocked && fishes[i].sleeping) {
                g_dave.target_fish = i;
                g_dave.state = DAVE_STATE_COLLECT_SLEEP;
                g_dave.state_ms = 4200;
                set_icon(ICON_STAR, 900);
                goto finish_telemetry;
            }
        }

        if (g_dave.state_ms <= 0) {
            dave_tool_t chosen = DAVE_TOOL_HARPOON;
            bool pause;
            int tid = pick_target_fish(fishes, fish_n, world_w, puffer_kind, &chosen, &pause);
            if (tid >= 0) {
                g_dave.target_fish = tid;
                if (chosen != g_dave.tool && pause) {
                    /* Visibly pause in THINK pose & flash overhead gear-swap badge! */
                    start_think_switch(chosen);
                } else {
                    equip_tool(chosen, chosen != g_dave.tool);
                    g_dave.state = DAVE_STATE_STALK;
                    g_dave.state_ms = 3800;
                    set_icon(ICON_ALERT, 750);
                }
            } else {
                for (int i=0; i<fish_n; ++i) {
                    int p=fishes[i].cave_idx;
                    if (!fishes[i].eaten && p>=0 && p<portal_n) {
                        watch_cave(p);
                        goto finish_telemetry;
                    }
                }
                g_dave.patrol_x16 = dave_rand_range(200, world_w - 200) * 16;
                g_dave.patrol_y16 = dave_rand_range(120, screen_h - 130) * 16;
                g_dave.state_ms = 1100;
            }
        }
        break;
    }

    case DAVE_STATE_THINK: {
        if (count_alive_fish(fishes, fish_n) == 0) {
            finish_dive(out);
            break;
        }
        /* Hover calmly stroking beard while showing overhead gear-swap badge */
        g_dave.vx = g_dave.vx * 88 / 100;
        g_dave.vy = dave_sin256(g_dave.clock_ms / 18u) * 4 / 256;
        g_dave.y16 = dave_clamp(g_dave.y16 + g_dave.vy * dt_ms / 33, 86 * 16, (screen_h - 106) * 16);
        if (g_dave.target_fish >= 0 && g_dave.target_fish < fish_n) {
            g_dave.dir = (fishes[g_dave.target_fish].x16 >= g_dave.x16) ? 1 : -1;
        }
        if (g_dave.state_ms <= 0) {
            g_dave.state = DAVE_STATE_STALK;
            g_dave.state_ms = 3800;
        }
        break;
    }

    case DAVE_STATE_CAVE_WATCH: {
        if (count_alive_fish(fishes, fish_n) == 0) {
            finish_dive(out);
            break;
        }
        if (g_dave.watch_portal < 0 || g_dave.watch_portal >= portal_n) {
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 800;
            break;
        }
        const dave_portal_view_t *pt = &portals[g_dave.watch_portal];
        int side = (pt->exit_x >= pt->cx) ? 1 : -1;
        int hover_x = dave_clamp(pt->exit_x + side * 140, 120, world_w - 120) * 16;
        int hover_y = dave_clamp(pt->exit_y - 10, 110, screen_h - 125) * 16;
        steer_dave(hover_x, hover_y, 34, dt_ms, world_w, screen_h);
        g_dave.dir = (pt->cx * 16 >= g_dave.x16) ? 1 : -1;

        for (int i = 0; i < fish_n; ++i) {
            if (fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx >= 0) continue;
            int d = abs(fishes[i].x16 - pt->exit_x * 16) + abs(fishes[i].y16 - pt->exit_y * 16);
            if (d < 135 * 16) {
                g_dave.target_fish = i;
                equip_tool((fishes[i].kind == puffer_kind) ? DAVE_TOOL_TRANQ : DAVE_TOOL_NET, true);
                g_dave.state = DAVE_STATE_AIM;
                g_dave.state_ms = 500;
                set_icon(ICON_ALERT, 750);
                goto finish_telemetry;
            }
        }
        if (g_dave.state_ms <= 0) {
            g_dave.watch_portal = -1;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 650;
        }
        break;
    }

    case DAVE_STATE_BUBBLE:
    case DAVE_STATE_DASH:
    case DAVE_STATE_STEALTH:
        step_move(fishes,fish_n,dt_ms,world_w,screen_h,out);
        break;

    case DAVE_STATE_STALK: {
        if (g_dave.target_fish < 0 || g_dave.target_fish >= fish_n || fishes[g_dave.target_fish].eaten || fishes[g_dave.target_fish].blocked) {
            g_dave.target_fish = -1;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 500;
            break;
        }
        const dave_fish_view_t *f = &fishes[g_dave.target_fish];

        if (f->cave_idx >= 0) {
            if (f->cave_idx < portal_n) watch_cave(f->cave_idx);
            else aquarium_dave_cancel_target();
            break;
        }

        /* Did a pufferfish puff up preemptively? Switch to Hush Dart! */
        if (f->kind == puffer_kind && f->puffed && g_dave.tool != DAVE_TOOL_TRANQ) {
            g_dave.learned_puffer = true;
            g_dave.puffer_lesson_ms = 26000;
            start_think_switch(DAVE_TOOL_TRANQ);
            break;
        }

        if (f->sleeping) {
            g_dave.state = DAVE_STATE_COLLECT_SLEEP;
            g_dave.state_ms = 4000;
            break;
        }

        if (try_move(f,world_w,screen_h,puffer_kind,out)) break;

        int desired_dist = (g_dave.tool == DAVE_TOOL_NET) ? 185 :
                           (g_dave.tool == DAVE_TOOL_TRANQ) ? 235 :
                           (g_dave.tool == DAVE_TOOL_SHOCK) ? 210 : 205;
        int side = (g_dave.x16 < f->x16) ? -1 : 1;
        int goal_x = dave_clamp(f->x16 / 16 + side * desired_dist, 100, world_w - 100) * 16;
        int goal_y = dave_clamp(f->y16 / 16, 98, screen_h - 115) * 16;
        steer_dave(goal_x, goal_y, 50, dt_ms, world_w, screen_h);

        int dx_px = abs(f->x16 - g_dave.x16) / 16;
        int dy_px = abs(f->y16 - g_dave.y16) / 16;
        if (dx_px >= 90 && dx_px <= 295 && dy_px <= 100) {
            g_dave.dir = (f->x16 >= g_dave.x16) ? 1 : -1;
            g_dave.state = DAVE_STATE_AIM;
            g_dave.state_ms = (g_dave.tool == DAVE_TOOL_NET) ? 460 :
                              (g_dave.tool == DAVE_TOOL_SHOCK) ? 540 : 620;
            g_dave.vx /= 3;
            g_dave.vy /= 3;
            g_dave.badge_ms = 1400;
        } else if (g_dave.state_ms <= 0) {
            /* Reassess after a long chase; do not cycle tools on the same fish. */
            ++g_dave.consecutive_misses;
            g_dave.target_fish = -1;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 350;
        }
        break;
    }

    case DAVE_STATE_AIM: {
        if (g_dave.target_fish < 0 || g_dave.target_fish >= fish_n ||
            fishes[g_dave.target_fish].eaten || fishes[g_dave.target_fish].blocked || fishes[g_dave.target_fish].cave_idx >= 0) {
            g_dave.target_fish = -1;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 600;
            break;
        }
        const dave_fish_view_t *f = &fishes[g_dave.target_fish];
        g_dave.dir = (f->x16 >= g_dave.x16) ? 1 : -1;
        g_dave.vx = g_dave.vx * 85 / 100;
        g_dave.vy += dave_clamp((f->y16 - g_dave.y16) / 36, -12, 12) * dt_ms / 110;
        g_dave.y16 = dave_clamp(g_dave.y16 + g_dave.vy * dt_ms / 33, 86 * 16, (screen_h - 106) * 16);

        if (g_dave.state_ms <= 0) {
            int mx, my;
            action_origin(&mx, &my);
            g_dave.proj_x16 = mx;
            g_dave.proj_y16 = my;
            /* Lead moving target slightly so shots look smart, while still dodgeable! */
            int lead_x = f->x16 + f->vx * 3;
            int lead_y = f->y16 + f->vy * 2;
            int dx = lead_x - mx, dy = lead_y - my;
            int dist = abs(dx) + abs(dy);
            if (dist < 16) dist = 16;

            if (g_dave.tool == DAVE_TOOL_NET) {
                g_dave.proj_vx16 = dx * 205 / dist;
                g_dave.proj_vy16 = dy * 205 / dist;
                g_dave.net_radius = 12;
                g_dave.state = DAVE_STATE_NET_FLY;
                g_dave.state_ms = 980;
                out->sfx_id = AQUARIUM_SFX_NET;
            } else if (g_dave.tool == DAVE_TOOL_TRANQ) {
                g_dave.proj_vx16 = dx * 240 / dist;
                g_dave.proj_vy16 = dy * 240 / dist;
                g_dave.state = DAVE_STATE_TRANQ_FLY;
                g_dave.state_ms = 860;
                out->sfx_id = AQUARIUM_SFX_TRANQ;
            } else if (g_dave.tool == DAVE_TOOL_SHOCK) {
                g_dave.proj_vx16 = dx * 260 / dist;
                g_dave.proj_vy16 = dy * 260 / dist;
                g_dave.state = DAVE_STATE_SHOCK_FLY;
                g_dave.state_ms = 820;
                out->sfx_id = AQUARIUM_SFX_HARPOON;
            } else {
                g_dave.proj_vx16 = dx * 235 / dist;
                g_dave.proj_vy16 = dy * 235 / dist;
                g_dave.state = DAVE_STATE_HARPOON_FLY;
                g_dave.state_ms = 820;
                out->sfx_id = AQUARIUM_SFX_HARPOON;
            }
            emit_bubble(out, mx, my);
            emit_bubble(out, mx + g_dave.dir * 10 * 16, my - 6 * 16);
        }
        break;
    }

    case DAVE_STATE_HARPOON_FLY: {
        g_dave.proj_x16 += g_dave.proj_vx16 * dt_ms / 33;
        g_dave.proj_y16 += g_dave.proj_vy16 * dt_ms / 33;
        int hit = -1;
        for (int i = 0; i < fish_n; ++i) {
            if (fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx >= 0) continue;
            /* Tighter hitbox for dodging/alerted fish so real evasive misses happen naturally! */
            int rad = fishes[i].size + (fishes[i].alerted ? 12 : 18);
            int d = abs(fishes[i].x16 - g_dave.proj_x16) / 16 + abs(fishes[i].y16 - g_dave.proj_y16) / 16;
            if (d < rad) { hit = i; break; }
        }
        if (hit >= 0) {
            /* Agile/alerted fish gets a last-split-second dodge reflex against plain harpoon! */
            bool can_dodge = !fishes[hit].sleeping && !fishes[hit].shocked &&
                             fishes[hit].kind != puffer_kind &&
                             (fishes[hit].alerted || fishes[hit].size <= 22) &&
                             (dave_rand() % 100u) < (uint32_t)(fishes[hit].size <= 22 ? 58 : 38);
            if (can_dodge) {
                out->dodge_fish_idx = hit;
                ++g_dave.misses_total;
                ++g_dave.consecutive_misses;
                g_dave.last_miss_fish = hit;
                g_dave.miss_x = fishes[hit].x16 / 16;
                g_dave.miss_y = fishes[hit].y16 / 16 - 24;
                g_dave.miss_fx_ms = 900;
                emit_ripple(out, fishes[hit].x16 / 16, fishes[hit].y16 / 16, 0);
                set_icon(ICON_MISS, 850);
                /* Adapt! Think & switch to Net Gun or Shock Harpoon */
                dave_tool_t next_t = (fishes[hit].size <= 23) ? DAVE_TOOL_NET : DAVE_TOOL_SHOCK;
                start_think_switch(next_t);
                break;
            }
            if (fishes[hit].kind == puffer_kind) {
                out->puffer_hit_idx = hit;
                out->sfx_id = AQUARIUM_SFX_PUFFER;
                emit_ripple(out, fishes[hit].x16 / 16, fishes[hit].y16 / 16, 1);
                g_dave.learned_puffer = true;
                g_dave.puffer_lesson_ms = 26000;
                g_dave.state = DAVE_STATE_RECOIL_PUFFER;
                g_dave.state_ms = 1200;
                g_dave.vx = -g_dave.dir * 58;
                g_dave.vy = -16;
                g_dave.target_fish = hit;
                set_icon(ICON_SHOCK, 1200);
                break;
            }
            /* Hooked! Enter physical tug-of-war */
            g_dave.target_fish = hit;
            g_dave.state = DAVE_STATE_TUG;
            g_dave.tug_progress = 0;
            g_dave.tug_shocked = fishes[hit].shocked;
            g_dave.tug_strength = fishes[hit].size >= 26 ? 3 : (fishes[hit].size >= 21 ? 2 : 1);
            /* Large non-shocked fish have a genuine ~40% chance to snap loose! */
            g_dave.tug_will_escape = !g_dave.tug_shocked &&
                                     (g_dave.tug_strength >= 2) &&
                                     ((dave_rand() % 100u) < (uint32_t)(g_dave.tug_strength >= 3 ? 45 : 22));
            g_dave.state_ms = 1400 + g_dave.tug_strength * 550;
            emit_ripple(out, fishes[hit].x16 / 16, fishes[hit].y16 / 16, 0);
            set_icon(ICON_ALERT, 1100);
        } else if (g_dave.state_ms <= 0 ||
                   g_dave.proj_x16 < 16 * 16 || g_dave.proj_x16 > (world_w - 16) * 16 ||
                   g_dave.proj_y16 < 52 * 16 || g_dave.proj_y16 > (screen_h - 40) * 16) {
            /* Clean miss! */
            ++g_dave.misses_total;
            ++g_dave.consecutive_misses;
            g_dave.miss_x = dave_clamp(g_dave.proj_x16 / 16, 40, world_w - 40);
            g_dave.miss_y = dave_clamp(g_dave.proj_y16 / 16, 70, screen_h - 70);
            g_dave.miss_fx_ms = 850;
            start_think_switch(DAVE_TOOL_NET);
        }
        break;
    }

    case DAVE_STATE_SHOCK_FLY: {
        g_dave.proj_x16 += g_dave.proj_vx16 * dt_ms / 33;
        g_dave.proj_y16 += g_dave.proj_vy16 * dt_ms / 33;
        int hit = -1;
        for (int i = 0; i < fish_n; ++i) {
            if (fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx >= 0) continue;
            int rad = fishes[i].size + 22;
            int d = abs(fishes[i].x16 - g_dave.proj_x16) / 16 + abs(fishes[i].y16 - g_dave.proj_y16) / 16;
            if (d < rad) { hit = i; break; }
        }
        if (hit >= 0) {
            if (fishes[hit].kind == puffer_kind && fishes[hit].puffed) {
                out->puffer_hit_idx = hit;
                out->sfx_id = AQUARIUM_SFX_PUFFER;
                g_dave.learned_puffer = true;
                g_dave.puffer_lesson_ms = 26000;
                start_think_switch(DAVE_TOOL_TRANQ);
                break;
            }
            /* Zap! Paralyze fish & enter fast guaranteed electric-cable reel-in */
            out->shock_fish_idx = hit;
            out->shock_ms = 2600;
            emit_ripple(out, fishes[hit].x16 / 16, fishes[hit].y16 / 16, 1);
            g_dave.target_fish = hit;
            g_dave.state = DAVE_STATE_TUG;
            g_dave.tug_progress = 260;
            g_dave.tug_strength = 1;
            g_dave.tug_shocked = true;
            g_dave.tug_will_escape = false;
            g_dave.state_ms = 1150;
            set_icon(ICON_STAR, 1000);
        } else if (g_dave.state_ms <= 0 ||
                   g_dave.proj_x16 < 16 * 16 || g_dave.proj_x16 > (world_w - 16) * 16 ||
                   g_dave.proj_y16 < 52 * 16 || g_dave.proj_y16 > (screen_h - 40) * 16) {
            ++g_dave.misses_total;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 750;
            set_icon(ICON_MISS, 700);
        }
        break;
    }

    case DAVE_STATE_TUG: {
        if (g_dave.target_fish < 0 || g_dave.target_fish >= fish_n || fishes[g_dave.target_fish].eaten || fishes[g_dave.target_fish].blocked) {
            g_dave.target_fish = -1;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 600;
            break;
        }
        int fi = g_dave.target_fish;
        const dave_fish_view_t *f = &fishes[fi];
        g_dave.dir = (f->x16 >= g_dave.x16) ? 1 : -1;
        int mx, my;
        action_origin(&mx, &my);

        /* Physical tug-of-war: strong fish pulls Dave slightly forward during resistance pulses! */
        int pulse = dave_sin256(g_dave.clock_ms / 8u);
        if (!g_dave.tug_shocked && g_dave.tug_strength >= 2 && pulse > 120) {
            g_dave.x16 = dave_clamp(g_dave.x16 + g_dave.dir * 12, 84 * 16, (world_w - 84) * 16);
        } else {
            g_dave.x16 = dave_clamp(g_dave.x16 - g_dave.dir * (pulse / 28), 84 * 16, (world_w - 84) * 16);
        }

        int rate = g_dave.tug_shocked ? 820 : (g_dave.tug_strength >= 3 ? 420 : (g_dave.tug_strength == 2 ? 560 : 760));
        g_dave.tug_progress += rate * dt_ms / 1000;

        /* Pull fish toward Dave's muzzle with realistic thrashing jitter */
        int jitter = (g_dave.tug_shocked ? 3 : (5 + g_dave.tug_strength * 3)) * 16;
        int pull_tx = mx + g_dave.dir * 26 * 16;
        int pull_ty = my;
        int nx = f->x16 + (pull_tx - f->x16) * dave_clamp(dt_ms * (g_dave.tug_shocked ? 5 : 3), 24, 150) / 420;
        int ny = f->y16 + (pull_ty - f->y16) * dave_clamp(dt_ms * (g_dave.tug_shocked ? 5 : 3), 24, 150) / 420;
        ny += (dave_sin256(g_dave.clock_ms / 4u) * jitter) / 256;

        out->pull_fish_idx = fi;
        out->pull_x16 = nx;
        out->pull_y16 = ny;
        out->pull_thrash = true;
        g_dave.proj_x16 = nx;
        g_dave.proj_y16 = ny;

        if ((dave_rand() & 7u) == 0u) emit_bubble(out, nx, ny);

        /* Dramatic big-fish break-free! */
        if (g_dave.tug_will_escape && g_dave.tug_progress >= 540) {
            out->escape_fish_idx = fi;
            out->pull_fish_idx = -1;
            ++g_dave.misses_total;
            ++g_dave.consecutive_misses;
            g_dave.shock_prompt_fish = fi;
            emit_ripple(out, f->x16 / 16, f->y16 / 16, 1);
            g_dave.vx = -g_dave.dir * 42;
            /* Immediately think & switch to Shock Harpoon to counter the strong fish! */
            start_think_switch(DAVE_TOOL_SHOCK);
            break;
        }

        int d_rem = abs(nx - mx) / 16 + abs(ny - my) / 16;
        if (g_dave.tug_progress >= 1000 || d_rem < 42 || g_dave.state_ms <= 0) {
            dave_tool_t used = g_dave.tug_shocked ? DAVE_TOOL_SHOCK : DAVE_TOOL_HARPOON;
            record_catch(fi, fishes, fish_n, used, out);
            out->pull_fish_idx = -1;
            enter_celebrate(out);
        }
        break;
    }

    case DAVE_STATE_NET_FLY: {
        g_dave.proj_x16 += g_dave.proj_vx16 * dt_ms / 33;
        g_dave.proj_y16 += g_dave.proj_vy16 * dt_ms / 33;
        /* Water drag follows elapsed time, independent of refresh rate. */
        int drag=3300-4*dt_ms;
        g_dave.proj_vx16 = g_dave.proj_vx16 * drag / 3300;
        g_dave.proj_vy16 = g_dave.proj_vy16 * drag / 3300;
        g_dave.net_radius = 12 + dave_clamp((int)g_dave.pose_ms * 62 / 365, 0, 62);

        int caught_n = 0;
        bool hit_puffer = false;
        int puffer_idx = -1;

        if (g_dave.net_radius >= 48) {
            for (int i = 0; i < fish_n && caught_n < 3; ++i) {
                if (!g_dave.challenge && g_dave.round_count >= 4) break;
                if (fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx >= 0) continue;
                int d = abs(fishes[i].x16 - g_dave.proj_x16) / 16 + abs(fishes[i].y16 - g_dave.proj_y16) / 16;
                if (d < g_dave.net_radius + 10) {
                    if (fishes[i].kind == puffer_kind && !fishes[i].sleeping) {
                        hit_puffer = true;
                        puffer_idx = i;
                        continue;
                    }
                    record_catch(i, fishes, fish_n, DAVE_TOOL_NET, out);
                    ++caught_n;
                }
            }
        }
        if (caught_n > 0) {
            emit_ripple(out, g_dave.proj_x16 / 16, g_dave.proj_y16 / 16, 0);
            emit_bubble(out, g_dave.proj_x16, g_dave.proj_y16);
            emit_bubble(out, g_dave.proj_x16 + 18 * 16, g_dave.proj_y16 - 12 * 16);
            enter_celebrate(out);
        } else if (hit_puffer && puffer_idx >= 0) {
            out->puffer_hit_idx = puffer_idx;
            out->sfx_id = AQUARIUM_SFX_PUFFER;
            g_dave.learned_puffer = true;
            g_dave.puffer_lesson_ms = 26000;
            start_think_switch(DAVE_TOOL_TRANQ);
        } else if (g_dave.state_ms <= 0 ||
                   g_dave.proj_x16 < 20 * 16 || g_dave.proj_x16 > (world_w - 20) * 16) {
            ++g_dave.misses_total;
            g_dave.miss_x = dave_clamp(g_dave.proj_x16 / 16, 40, world_w - 40);
            g_dave.miss_y = dave_clamp(g_dave.proj_y16 / 16, 70, screen_h - 70);
            g_dave.miss_fx_ms = 800;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 850;
            set_icon(ICON_QUEST, 800);
        }
        break;
    }

    case DAVE_STATE_TRANQ_FLY: {
        g_dave.proj_x16 += g_dave.proj_vx16 * dt_ms / 33;
        g_dave.proj_y16 += g_dave.proj_vy16 * dt_ms / 33;

        /* Check shark sedate first */
        if (shark && shark->active && !shark->exiting) {
            int sd = abs(shark->x16 - g_dave.proj_x16) / 16 + abs(shark->y16 - g_dave.proj_y16) / 16;
            if (sd < 125) {
                out->shark_tranq_hit = true;
                out->sfx_id = AQUARIUM_SFX_CATCH;
                emit_ripple(out, shark->x16 / 16, shark->y16 / 16, 1);
                g_dave.state = DAVE_STATE_CELEBRATE;
                g_dave.state_ms = 1200;
                set_icon(ICON_STAR, 1200);
                break;
            }
        }

        int hit = -1;
        for (int i = 0; i < fish_n; ++i) {
            if (fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx >= 0) continue;
            int rad = fishes[i].size + 22;
            int d = abs(fishes[i].x16 - g_dave.proj_x16) / 16 + abs(fishes[i].y16 - g_dave.proj_y16) / 16;
            if (d < rad) { hit = i; break; }
        }
        if (hit >= 0) {
            out->sleep_fish_idx = hit;
            out->sleep_ms = 6500;
            emit_ripple(out, fishes[hit].x16 / 16, fishes[hit].y16 / 16, 0);
            g_dave.target_fish = hit;
            g_dave.state = DAVE_STATE_COLLECT_SLEEP;
            g_dave.state_ms = 4200;
            set_icon(ICON_STAR, 900);
        } else if (g_dave.state_ms <= 0 ||
                   g_dave.proj_x16 < 16 * 16 || g_dave.proj_x16 > (world_w - 16) * 16 ||
                   g_dave.proj_y16 < 52 * 16 || g_dave.proj_y16 > (screen_h - 40) * 16) {
            ++g_dave.misses_total;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 750;
            set_icon(ICON_MISS, 750);
        }
        break;
    }

    case DAVE_STATE_COLLECT_SLEEP: {
        if (g_dave.target_fish < 0 || g_dave.target_fish >= fish_n || fishes[g_dave.target_fish].eaten || fishes[g_dave.target_fish].blocked) {
            g_dave.target_fish = -1;
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 650;
            break;
        }
        const dave_fish_view_t *f = &fishes[g_dave.target_fish];
        steer_dave(f->x16, f->y16, 54, dt_ms, world_w, screen_h);
        int d = abs(f->x16 - g_dave.x16) / 16 + abs(f->y16 - g_dave.y16) / 16;
        if (d < 56) {
            record_catch(g_dave.target_fish, fishes, fish_n, DAVE_TOOL_TRANQ, out);
            emit_bubble(out, f->x16, f->y16);
            enter_celebrate(out);
        } else if (g_dave.state_ms <= 0) {
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 650;
        }
        break;
    }

    case DAVE_STATE_RECOIL_PUFFER: {
        g_dave.x16 = dave_clamp(g_dave.x16 + g_dave.vx * dt_ms / 33, 84 * 16, (world_w - 84) * 16);
        g_dave.y16 = dave_clamp(g_dave.y16 + g_dave.vy * dt_ms / 33, 84 * 16, (screen_h - 104) * 16);
        g_dave.vx = g_dave.vx * 92 / 100;
        g_dave.vy = g_dave.vy * 92 / 100;
        if (g_dave.state_ms <= 0) {
            start_think_switch(DAVE_TOOL_TRANQ);
        }
        break;
    }

    case DAVE_STATE_FLEE_SHARK: {
        if (!shark || !shark->active || shark->exiting) {
            g_dave.state = DAVE_STATE_PATROL;
            g_dave.state_ms = 850;
            break;
        }
        int away_x = (g_dave.x16 >= shark->x16) ? (world_w - 130) * 16 : 130 * 16;
        int away_y = (shark->y16 > screen_h * 8) ? 105 * 16 : (screen_h - 125) * 16;
        steer_dave(away_x, away_y, 62, dt_ms, world_w, screen_h);
        if (g_dave.state_ms <= 1200) {
            g_dave.dir = (shark->x16 >= g_dave.x16) ? 1 : -1;
            int mx, my;
            action_origin(&mx, &my);
            g_dave.proj_x16 = mx;
            g_dave.proj_y16 = my;
            int dx = shark->x16 - mx, dy = shark->y16 - my;
            int dist = abs(dx) + abs(dy);
            if (dist < 16) dist = 16;
            g_dave.proj_vx16 = dx * 255 / dist;
            g_dave.proj_vy16 = dy * 255 / dist;
            equip_tool(DAVE_TOOL_TRANQ, false);
            g_dave.state = DAVE_STATE_TRANQ_FLY;
            g_dave.state_ms = 900;
            out->sfx_id = AQUARIUM_SFX_TRANQ;
        }
        break;
    }

    case DAVE_STATE_CELEBRATE: {
        g_dave.vx = g_dave.vx * 90 / 100;
        g_dave.vy = (dave_sin256(g_dave.clock_ms / 12u) * 8) / 256;
        g_dave.y16 = dave_clamp(g_dave.y16 + g_dave.vy * dt_ms / 33, 84 * 16, (screen_h - 104) * 16);
        if ((dave_rand() & 15u) == 0u) emit_bubble(out, g_dave.x16, g_dave.y16 - 24 * 16);
        if (g_dave.state_ms <= 0) {
            if (count_alive_fish(fishes, fish_n) == 0) {
                finish_dive(out);
            } else {
                g_dave.state = DAVE_STATE_PATROL;
                g_dave.state_ms = dave_rand_range(950, 1750);
                g_dave.patrol_x16 = dave_rand_range(200, world_w - 200) * 16;
                g_dave.patrol_y16 = dave_rand_range(120, screen_h - 130) * 16;
            }
        }
        break;
    }

    case DAVE_STATE_OFF:
    default:
        break;
    }

finish_telemetry:
    if (previous != g_dave.state) g_dave.pose_ms = 0;
    int affected = out->sleep_fish_idx >= 0 ? out->sleep_fish_idx : out->shock_fish_idx;
    if (affected >= 0 && affected < fish_n) {
        g_dave.impact_x = fishes[affected].x16/16;
        g_dave.impact_y = fishes[affected].y16/16;
        g_dave.impact_kind = out->sleep_fish_idx >= 0 ? DAVE_TOOL_TRANQ+1 : DAVE_TOOL_SHOCK+1;
        g_dave.impact_ms = 500;
    }
    if (can_turn()) {
        g_dave.turn_ms = dave_clamp(g_dave.turn_ms + dt_ms*g_dave.dir,
                                     -TURN_HALF_MS, TURN_HALF_MS);
    } else {
        g_dave.turn_ms = TURN_HALF_MS*g_dave.dir;
    }
    /* Export movement cues to the fish simulation. */
    if (g_dave.state != DAVE_STATE_OFF && g_dave.state != DAVE_STATE_SURFACE_OUT) {
        out->dave_threat_active = g_dave.state!=DAVE_STATE_STEALTH && g_dave.state!=DAVE_STATE_BUBBLE;
        out->threat_x16 = g_dave.x16;
        out->threat_y16 = g_dave.y16;
        out->threat_dir = g_dave.dir;
        if (g_dave.state == DAVE_STATE_STALK || g_dave.state == DAVE_STATE_AIM) {
            out->aim_target_idx = g_dave.target_fish;
        }
    }
    if (g_dave.state == DAVE_STATE_HARPOON_FLY || g_dave.state == DAVE_STATE_TRANQ_FLY ||
        g_dave.state == DAVE_STATE_SHOCK_FLY || g_dave.state == DAVE_STATE_NET_FLY) {
        out->proj_danger = true;
        out->proj_x16 = g_dave.proj_x16;
        out->proj_y16 = g_dave.proj_y16;
        out->proj_vx16 = g_dave.proj_vx16;
        out->proj_vy16 = g_dave.proj_vy16;
    }
}

/* ==================== Body Renderer (Mid-Plane 3D Occluded) ==================== */

void aquarium_dave_draw_body(uint16_t *frame, int w, int h, int view_x,
                             dave_mark_fn mark,
                             int *out_x0, int *out_y0, int *out_x1, int *out_y1)
{
    if (out_x0) *out_x0 = 1;
    if (out_y0) *out_y0 = 1;
    if (out_x1) *out_x1 = 0;
    if (out_y1) *out_y1 = 0;
    if (g_dave.state == DAVE_STATE_OFF) return;

    int cx = g_dave.x16 / 16 - view_x;
    int cy = g_dave.y16 / 16;
    if (g_dave.state == DAVE_STATE_PATROL || g_dave.state == DAVE_STATE_CAVE_WATCH || g_dave.state == DAVE_STATE_THINK) {
        cy += (dave_sin256(g_dave.clock_ms / 18u) * 3) / 256;
    }

    unsigned opacity=32;
    if (g_dave.state==DAVE_STATE_STEALTH) {
        int t=g_dave.pose_ms;
        int fade=dave_clamp(t<STEALTH_MS/2 ? t : STEALTH_MS-t,0,280);
        opacity-=fade*22/280;
    }
    if (g_art.raw) {
        int pose = current_pose();
        if (pose >= g_art.count) pose = 0;
        const diver_crop_t *crop = g_art.palette ? &g_art.crops[pose] : NULL;
        int sw = crop ? crop->w : g_art.w, sh = crop ? crop->h : g_art.h;
        bool flip = frame_direction(pose) < 0;
        int x0 = cx + (crop ? (flip ? 1-crop->x-sw : crop->x) : -sw/2);
        int y0 = cy + (crop ? crop->y : -sh/2);
        int x1 = x0 + sw - 1, y1 = y0 + sh - 1;
        if (x1 < 0 || x0 >= w || y1 < 0 || y0 >= h) return;

        int cx0 = x0 < 0 ? 0 : x0;
        int cy0 = y0 < 0 ? 0 : y0;
        int cx1 = x1 >= w ? w - 1 : x1;
        int cy1 = y1 >= h ? h - 1 : y1;

        for (int dy = cy0; dy <= cy1; ++dy) {
            int sy = dy - y0;
            uint16_t *dst_row = frame + dy * w;
            if (crop) {
                const uint8_t *row = crop->pixels + sy*sw;
                int sx = flip ? x1-cx0 : cx0-x0;
                int step = flip ? -1 : 1;
                for (int dx=cx0; dx<=cx1; ++dx, sx+=step) {
                    uint8_t color = row[sx];
                    if (!color) continue;
                    uint16_t ink=g_art.palette[color];
                    if (opacity<32) {
                        int wave=dave_sin256((dx+dy*2)*3+g_dave.pose_ms/3);
                        unsigned shine=wave>210 ? 18 : 6;
                        ink=blend565(ink,dave_rgb565(0x92fff3),shine*(32-opacity)/22);
                        ink=blend565(dst_row[dx],ink,opacity);
                    }
                    dst_row[dx]=ink;
                }
                continue;
            }
            const uint16_t *src_row = g_art.rgb[pose] + sy * sw;
            const uint8_t *a_row = g_art.a32[pose] + sy * sw;
            for (int dx = cx0; dx <= cx1; ++dx) {
                int sx = flip ? (sw - 1 - (dx - x0)) : (dx - x0);
                unsigned a = a_row[sx]*opacity/32;
                if (a == 0u) continue;
                if (a >= 32u) dst_row[dx] = src_row[sx];
                else dst_row[dx] = blend565(dst_row[dx], src_row[sx], a);
            }
        }
        if (mark) mark(cx0, cy0, cx1, cy1);
        if (out_x0) *out_x0 = cx0;
        if (out_y0) *out_y0 = cy0;
        if (out_x1) *out_x1 = cx1;
        if (out_y1) *out_y1 = cy1;
    } else {
        /* Vector fallback if SD card is absent */
        int x0 = cx - 44, y0 = cy - 28, x1 = cx + 44, y1 = cy + 28;
        if (x1 < 0 || x0 >= w || y1 < 0 || y0 >= h) return;
        uint16_t suit = dave_rgb565(0x1f2836);
        uint16_t yellow = dave_rgb565(0xf5c83c);
        uint16_t mask = dave_rgb565(0x52e5f5);
        draw_disc(frame, w, h, cx - g_dave.dir * 8, cy - 10, 10, yellow, opacity);
        draw_disc(frame, w, h, cx, cy, 18, suit, opacity);
        draw_disc(frame, w, h, cx + g_dave.dir * 16, cy - 6, 11, dave_rgb565(0xd99b72), opacity);
        draw_disc(frame, w, h, cx + g_dave.dir * 20, cy - 8, 6, mask, opacity);
        draw_line(frame, w, h, cx + g_dave.dir * 8, cy + 4, cx + g_dave.dir * 38, cy + 4, dave_rgb565(0xccd6de), opacity, 3);
        if (mark) mark(x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0, x1 >= w ? w - 1 : x1, y1 >= h ? h - 1 : y1);
        if (out_x0) *out_x0 = x0 < 0 ? 0 : x0;
        if (out_y0) *out_y0 = y0 < 0 ? 0 : y0;
        if (out_x1) *out_x1 = x1 >= w ? w - 1 : x1;
        if (out_y1) *out_y1 = y1 >= h ? h - 1 : y1;
    }
}

/* ==================== Overhead Weapon-Switch Badge & Comic Icons ==================== */

static void draw_tool_badge(uint16_t *frame, int w, int h, int bx, int by, dave_tool_t tool,
                            bool flash, dave_mark_fn mark)
{
    int hw = 15, hh = 12;
    if (by < 68) by = 68;
    if (bx < hw + 2 || bx >= w - hw - 2 || by < hh + 2 || by >= h - hh - 2) return;

    uint16_t border = dave_rgb565(0x7be8df);
    if (tool == DAVE_TOOL_HARPOON)     border = dave_rgb565(0xffb454);
    else if (tool == DAVE_TOOL_NET)    border = dave_rgb565(0x70f5ff);
    else if (tool == DAVE_TOOL_TRANQ)  border = dave_rgb565(0x63ffc5);
    else if (tool == DAVE_TOOL_SHOCK)  border = dave_rgb565(0xffe952);

    if (flash) {
        draw_ring(frame, w, h, bx, by, 18, border, 18u);
        if (mark) mark(bx - 20, by - 20, bx + 20, by + 20);
    }
    draw_round_box(frame, w, h, bx - hw, by - hh, bx + hw, by + hh,
                   dave_rgb565(0x0b2c38), 26u, border, 32u);

    /* Crisp vector weapon icon inside the badge */
    switch (tool) {
    case DAVE_TOOL_HARPOON: {
        uint16_t steel = dave_rgb565(0xf2f7ff);
        draw_line(frame, w, h, bx - 9, by + 4, bx + 8, by - 4, steel, 32u, 2);
        draw_line(frame, w, h, bx + 8, by - 4, bx + 2, by - 6, border, 32u, 2);
        draw_line(frame, w, h, bx + 8, by - 4, bx + 6, by + 2, border, 32u, 2);
        break;
    }
    case DAVE_TOOL_NET: {
        uint16_t netc = dave_rgb565(0xc2ffff);
        draw_ring(frame, w, h, bx, by, 7, netc, 30u);
        draw_line(frame, w, h, bx - 5, by - 5, bx + 5, by + 5, netc, 26u, 1);
        draw_line(frame, w, h, bx - 5, by + 5, bx + 5, by - 5, netc, 26u, 1);
        draw_line(frame, w, h, bx - 7, by, bx + 7, by, netc, 20u, 1);
        break;
    }
    case DAVE_TOOL_TRANQ: {
        uint16_t mint = dave_rgb565(0x89ffd6);
        uint16_t cyan = dave_rgb565(0x70f8ff);
        draw_line(frame, w, h, bx - 8, by + 4, bx + 4, by - 2, mint, 32u, 3);
        draw_line(frame, w, h, bx + 4, by - 2, bx + 10, by - 5, cyan, 32u, 1);
        draw_disc(frame, w, h, bx - 8, by + 4, 2, dave_rgb565(0xffffff), 32u);
        break;
    }
    case DAVE_TOOL_SHOCK: {
        uint16_t bolt = dave_rgb565(0xfff060);
        uint16_t arc = dave_rgb565(0x60f0ff);
        draw_line(frame, w, h, bx + 3, by - 8, bx - 4, by, arc, 28u, 3);
        draw_line(frame, w, h, bx - 4, by, bx + 2, by, arc, 28u, 3);
        draw_line(frame, w, h, bx + 2, by, bx - 3, by + 8, arc, 28u, 3);
        draw_line(frame, w, h, bx + 3, by - 8, bx - 4, by, bolt, 32u, 1);
        draw_line(frame, w, h, bx - 4, by, bx + 2, by, bolt, 32u, 1);
        draw_line(frame, w, h, bx + 2, by, bx - 3, by + 8, bolt, 32u, 1);
        break;
    }
    default: break;
    }
    if (mark) mark(bx - hw - 1, by - hh - 1, bx + hw + 1, by + hh + 1);
}

static void draw_comic_icon(uint16_t *frame, int w, int h, int ix, int iy, int kind, dave_mark_fn mark)
{
    if (kind == ICON_NONE) return;
    uint16_t gold = dave_rgb565(0xffe65c);
    uint16_t red  = dave_rgb565(0xff5e4d);
    uint16_t cyan = dave_rgb565(0x7ef7ff);
    if (kind == ICON_ALERT) {
        draw_line(frame, w, h, ix, iy - 12, ix, iy - 2, gold, 32u, 3);
        draw_disc(frame, w, h, ix, iy + 4, 2, gold, 32u);
    } else if (kind == ICON_QUEST) {
        draw_line(frame, w, h, ix - 4, iy - 10, ix + 2, iy - 12, cyan, 32u, 2);
        draw_line(frame, w, h, ix + 2, iy - 12, ix + 4, iy - 7, cyan, 32u, 2);
        draw_line(frame, w, h, ix + 4, iy - 7, ix, iy - 3, cyan, 32u, 2);
        draw_disc(frame, w, h, ix, iy + 3, 2, cyan, 32u);
    } else if (kind == ICON_SHOCK) {
        draw_line(frame, w, h, ix - 5, iy - 12, ix - 5, iy - 2, red, 32u, 3);
        draw_disc(frame, w, h, ix - 5, iy + 4, 2, red, 32u);
        draw_line(frame, w, h, ix + 2, iy - 11, ix + 7, iy - 11, gold, 32u, 2);
        draw_line(frame, w, h, ix + 7, iy - 11, ix + 4, iy - 4, gold, 32u, 2);
        draw_disc(frame, w, h, ix + 4, iy + 4, 2, gold, 32u);
    } else if (kind == ICON_STAR) {
        draw_line(frame, w, h, ix - 7, iy, ix + 7, iy, gold, 32u, 2);
        draw_line(frame, w, h, ix, iy - 7, ix, iy + 7, gold, 32u, 2);
        draw_line(frame, w, h, ix - 5, iy - 5, ix + 5, iy + 5, dave_rgb565(0xffffff), 26u, 1);
        draw_line(frame, w, h, ix - 5, iy + 5, ix + 5, iy - 5, dave_rgb565(0xffffff), 26u, 1);
    } else if (kind == ICON_MISS) {
        draw_line(frame, w, h, ix - 6, iy - 6, ix + 6, iy + 6, red, 32u, 2);
        draw_line(frame, w, h, ix - 6, iy + 6, ix + 6, iy - 6, red, 32u, 2);
    }
    if (mark) mark(ix - 12, iy - 16, ix + 12, iy + 10);
}

static void draw_zzz(uint16_t *frame, int w, int h, int fx, int fy, uint32_t t_ms, dave_mark_fn mark)
{
    uint16_t col = dave_rgb565(0xaeffde);
    int drift = (int)((t_ms / 120u) % 14u);
    for (int k = 0; k < 2; ++k) {
        int zx = fx + 8 + k * 10;
        int zy = fy - 18 - k * 9 - drift / 2;
        int sz = 5 + k * 2;
        draw_line(frame, w, h, zx, zy, zx + sz, zy, col, 28u, 1);
        draw_line(frame, w, h, zx + sz, zy, zx, zy + sz, col, 28u, 1);
        draw_line(frame, w, h, zx, zy + sz, zx + sz, zy + sz, col, 28u, 1);
    }
    if (mark) mark(fx + 4, fy - 42, fx + 34, fy - 8);
}

/* ==================== Foreground FX Renderer ==================== */

static uint16_t skill_color(int tool)
{
    static const uint32_t palette[DAVE_TOOL_COUNT] = {
        0xffc665, 0x6deeff, 0x7affc5, 0x40ccff
    };
    return dave_rgb565(palette[dave_clamp(tool,0,DAVE_TOOL_COUNT-1)]);
}

/* Join the perimeter nodes instead of scanning a square for every ring.
 * The two families of chords fold in towards the centre on retrieval. */
static void draw_mesh(uint16_t *frame, int w, int h, int x, int y, int r, int phase,
                      unsigned alpha, dave_mark_fn mark)
{
    if (r < 3 || x+r+4 < 0 || x-r-4 >= w) return;
    int u[24], v[24];
    uint16_t ice=skill_color(DAVE_TOOL_NET), pearl=dave_rgb565(0xeeffff);
    for (int i=0; i<24; ++i) {
        int a=i*256/24+phase;
        u[i]=x+r*dave_sin256(a+64)/256;
        v[i]=y+r*dave_sin256(a)/256;
    }
    for (int i=0; i<24; ++i) {
        int j=(i+1)%24;
        draw_line(frame,w,h,u[i],v[i],u[j],v[j],ice,alpha/2,2);
        draw_line(frame,w,h,u[i],v[i],u[j],v[j],pearl,alpha,1);
        if (!(i%3)) draw_disc(frame,w,h,u[i],v[i],2,dave_rgb565(0xffd474),alpha);
        if (i<12) {
            int a=(i+3)%24, b=(26-i)%24;
            draw_line(frame,w,h,u[a],v[a],u[b],v[b],pearl,alpha/2,1);
            a=(a+6)%24; b=(b+6)%24;
            draw_line(frame,w,h,u[a],v[a],u[b],v[b],ice,alpha*2/3,1);
        }
    }
    if (mark) mark(x-r-4,y-r-4,x+r+4,y+r+4);
}

static void draw_impact(uint16_t *frame, int w, int h, int view_x, dave_mark_fn mark)
{
    int t=500-g_dave.impact_ms, tool=g_dave.impact_kind-1;
    int x=g_dave.impact_x-view_x, y=g_dave.impact_y;
    if (t>=500 || tool<0 || x < -88 || x > w+88) return;
    unsigned fade=(500-t)*32/500;
    uint16_t tint=skill_color(tool);
    if (tool==DAVE_TOOL_NET && t<300)
        draw_mesh(frame,w,h,x,y,g_dave.net_radius*(300-t)/300,t/10,fade,mark);
    int radius=8+t*(1000-t)/5800;
    draw_ring(frame,w,h,x,y,radius,tint,fade/2);
    if (t<120) draw_disc(frame,w,h,x,y,14-t/10,dave_rgb565(0xfffbe3),fade/2);
    for (int i=0; i<9; ++i) {
        int a=i*256/9+t/26;
        int r=radius+(i%3)*5;
        int dx=dave_sin256(a)*r/256, dy=dave_sin256(a+64)*r/256;
        int sx=x+dx, sy=y+dy-t/32;
        if (tool==DAVE_TOOL_TRANQ) {
            draw_ring(frame,w,h,sx,sy,2+i%4,tint,fade);
        } else {
            draw_line(frame,w,h,sx-dx/4,sy-dy/4,sx,sy,tint,fade,1);
            draw_disc(frame,w,h,sx,sy,1+i%2,dave_rgb565(0xfff9d7),fade);
        }
    }
    if (mark) mark(x-68,y-84,x+68,y+68);
}

static void mark_span(dave_mark_fn mark, int x, int y, int tx, int ty, int margin)
{
    if (mark) mark((x<tx?x:tx)-margin,(y<ty?y:ty)-margin,
                   (x>tx?x:tx)+margin,(y>ty?y:ty)+margin);
}

static void draw_cage(uint16_t *frame,int w,int h,int view_x,dave_mark_fn mark,
                      const dave_fish_view_t *f,int mx,int my,int t)
{
    int x=f->x16/16-view_x, y=f->y16/16-aquarium_dave_bubble_lift(t);
    int r=dave_clamp(f->size*2,32,48);
    uint16_t white=dave_rgb565(0xf5ffff), aqua=dave_rgb565(0x61ecff);
    if(t<310) {
        x=mx+(x-mx)*t/310;
        y=my+(y-my)*t/310-dave_sin256(t*128/310)*12/256;
        r=6+(r-6)*t*t/(310*310);
    }
    if(x < -90 || x >= w+90 || y < -90 || y >= h+90) return;
    int burst=dave_clamp(t-(BUBBLE_MS-140),0,140);
    int a=32-burst*32/140;
    r+=burst/10;
    /* Keep the middle clear. Brighten the grazing edge and two arcs of
     * reflected surface light without a texture or a second frame buffer. */
    for(int dy=-r-1;dy<=r+1;++dy) {
        for(int dx=-r-1;dx<=r+1;++dx) {
            int edge=r*r-dx*dx-dy*dy;
            if(edge < -2*r || edge > 14*r) continue;
            bool gloss=(dx<0 && dy<0 && abs(dx-dy)<r*2/3);
            bool bounce=(dx>0 && dy>0 && abs(dx-dy)<r/2);
            bool rim=edge<2*r;
            int light=rim ? 22 : 10-edge*10/(14*r);
            if(gloss && edge>=6*r && edge<11*r) light=25;
            if(bounce && edge>=5*r && edge<8*r) light=17;
            put_px(frame,w,h,x+dx,y+dy,(gloss || bounce) ? white : aqua,light*a/32);
        }
    }
    draw_disc(frame,w,h,x-r/3,y-r*3/4,r/12,white,a);
    for(int k=0;k<6;k++) {
        int angle=k*43+t/19, rad=r+5+(k%3)*4+burst/14;
        int bx=x+rad*dave_sin256(angle)/256, by=y+rad*dave_sin256(angle+64)/256;
        draw_ring(frame,w,h,bx,by,1+k%3,white,14+burst/10);
    }
    if(mark) mark(x-r-28,y-r-28,x+r+28,y+r+28);
}

static void draw_wake(uint16_t *frame,int w,int h,int view_x,dave_mark_fn mark,int t)
{
    int x=g_dave.x16/16-view_x-g_dave.dir*40, y=g_dave.y16/16;
    int dx=(g_dave.x16-g_dave.proj_x16)/16, dy=(g_dave.y16-g_dave.proj_y16)/16;
    if(abs(dx)>142) {
        dy=dy*142/abs(dx);
        dx=142*g_dave.dir;
    }
    if(abs(dx)<4 || x < -165 || x>w+165) return;
    int a=dave_clamp((DASH_MS-t)/5,0,28);
    uint16_t white=dave_rgb565(0xdfffff), mint=dave_rgb565(0x62fbe6);
    for(int lane=-1;lane<=1;lane++) {
        int px=x, py=y+lane*11;
        for(int i=1;i<=12;i++) {
            int bx=x-dx*i/12;
            int by=y-dy*i/12+lane*(11+i)+dave_sin256(t/2+i*15+lane*32)*i/480;
            draw_line(frame,w,h,px,py,bx,by,mint,a*(13-i)/60,3);
            draw_line(frame,w,h,px,py,bx,by,white,a*(13-i)/15,1);
            if((i+lane*2)%4==0) draw_ring(frame,w,h,bx,by-i/2,1+i%3,white,a/2);
            px=bx;
            py=by;
        }
    }
    mark_span(mark,x,y,x-dx,y-dy,42);
}

void aquarium_dave_draw_fx(uint16_t *frame, int w, int h, int view_x,
                           dave_mark_fn mark,
                           const dave_fish_view_t *fishes, int fish_n)
{
    if (g_dave.state == DAVE_STATE_OFF) return;

    int mx16, my16;
    get_muzzle_xy16(&mx16, &my16);
    int mx = mx16 / 16 - view_x;
    int my = my16 / 16;

    if(g_dave.state>=DAVE_STATE_BUBBLE) {
        int i=g_dave.target_fish;
        if(g_dave.state==DAVE_STATE_BUBBLE && i>=0 && i<fish_n && !fishes[i].eaten)
            draw_cage(frame,w,h,view_x,mark,&fishes[i],mx,my,g_dave.pose_ms);
        if(g_dave.state==DAVE_STATE_DASH)
            draw_wake(frame,w,h,view_x,mark,g_dave.pose_ms);
        return;
    }
    unsigned tick=g_dave.clock_ms;
    int px=g_dave.proj_x16/16-view_x, py=g_dave.proj_y16/16;
    uint16_t tint=skill_color(g_dave.tool), white=dave_rgb565(0xf5ffff);

    bool ordered=g_dave.order_ms && g_dave.ordered_fish>=0 && g_dave.state!=DAVE_STATE_TUG && g_dave.state<DAVE_STATE_BUBBLE;
    int id=ordered ? g_dave.ordered_fish : g_dave.target_fish;
    if ((ordered || g_dave.state==DAVE_STATE_AIM) && id>=0 && id<fish_n &&
        !fishes[id].eaten && !fishes[id].blocked && fishes[id].cave_idx<0) {
        int x=fishes[id].x16/16-view_x, y=fishes[id].y16/16;
        int r=ordered ? 25+dave_sin256(tick/4)/60 : 28-dave_clamp(g_dave.pose_ms/30,0,14);
        uint16_t c=ordered ? dave_rgb565(0xffdb75) : tint;
        if (!ordered) draw_dashed_line(frame,w,h,mx,my,x,y,c,12);
        for (int i=0; i<4; ++i) {
            int dx=(i&1) ? r : -r, dy=(i&2) ? r : -r;
            draw_line(frame,w,h,x+dx,y+dy,x+dx*2/3,y+dy,c,28,1);
            draw_line(frame,w,h,x+dx,y+dy,x+dx,y+dy*2/3,c,28,1);
        }
        mark_span(mark,ordered?x:mx,ordered?y:my,x,y,r+3);
    }

    switch (g_dave.state) {
    case DAVE_STATE_NET_FLY:
        draw_line(frame,w,h,mx,my,px,py,tint,14,1);
        mark_span(mark,mx,my,px,py,3);
        draw_mesh(frame,w,h,px,py,g_dave.net_radius,g_dave.pose_ms/22,29,mark);
        break;
    case DAVE_STATE_HARPOON_FLY:
    case DAVE_STATE_TUG:
    case DAVE_STATE_SHOCK_FLY: {
        bool reel=g_dave.state==DAVE_STATE_TUG;
        if (g_dave.state==DAVE_STATE_SHOCK_FLY || (reel && g_dave.tug_shocked)) {
            draw_lightning(frame,w,h,mx,my,px,py,tick/54,tint,white);
            for (int i=0; i<3; ++i) {
                int a=tick/3+i*85;
                draw_lightning(frame,w,h,px,py,px+dave_sin256(a)/14,
                               py+dave_sin256(a+64)/14,tick/68+i,tint,white);
            }
        } else {
            int x=mx,y=my;
            int bow=reel ? 5+dave_sin256(tick/2)/64 : 16;
            for (int i=1; i<=12; ++i) {
                int tx=mx+(px-mx)*i/12;
                int ty=my+(py-my)*i/12+bow*i*(12-i)/36;
                draw_line(frame,w,h,x,y+1,tx,ty+1,dave_rgb565(0x153849),22,1);
                draw_line(frame,w,h,x,y,tx,ty,white,26,1);
                if ((i+(reel ? tick/32 : 12-(tick/32)%6))%6==0)
                    draw_disc(frame,w,h,tx,ty,2,tint,30);
                x=tx; y=ty;
            }
        }
        draw_disc(frame,w,h,px,py,8,tint,10);
        draw_disc(frame,w,h,px,py,3,white,30);
        mark_span(mark,mx,my,px,py,32);
        break;
    }
    case DAVE_STATE_TRANQ_FLY: {
        for (int i=1; i<=8; ++i) {
            int x=px+(mx-px)*i/12;
            int y=py+(my-py)*i/12;
            y+=dave_sin256(tick/3+i*22)/42;
            draw_ring(frame,w,h,x,y,2+i/2,tint,28-i*3);
        }
        draw_disc(frame,w,h,px,py,10,tint,9);
        draw_disc(frame,w,h,px,py,6,tint,30);
        draw_disc(frame,w,h,px-2,py-2,2,white,32);
        mark_span(mark,mx,my,px,py,24);
        break;
    }
    default: break;
    }
    draw_impact(frame,w,h,view_x,mark);

    /* Miss / Dodge Splash X indicator */
    if (g_dave.miss_fx_ms > 0) {
        int mxp = g_dave.miss_x - view_x;
        int myp = g_dave.miss_y;
        draw_comic_icon(frame, w, h, mxp, myp, ICON_MISS, mark);
    }

    /* Overhead Fish Status Icons (Zzz sleeping, Electric shock arcs, ! fleeing) */
    for (int i = 0; i < fish_n; ++i) {
        if (fishes[i].eaten || fishes[i].blocked || fishes[i].cave_idx >= 0) continue;
        int fx = fishes[i].x16 / 16 - view_x;
        int fy = fishes[i].y16 / 16;
        if (fx < -20 || fx >= w + 20) continue;

        /* Only the focus fish needs a reaction marker. Schoolmates
         * inherit their leader's status and would duplicate every icon. */
        if (i!=id) continue;
        if (fishes[i].sleeping || g_dave.state==DAVE_STATE_COLLECT_SLEEP) {
            draw_zzz(frame, w, h, fx, fy, g_dave.clock_ms, mark);
        } else if (fishes[i].shocked || (g_dave.state==DAVE_STATE_TUG && g_dave.tug_shocked)) {
            /* Crackling cyan-yellow lightning sparks around paralyzed fish */
            draw_lightning(frame, w, h, fx - 18, fy - 10, fx + 18, fy + 10,
                           (g_dave.clock_ms / 40u) + (uint32_t)i * 13u,
                           dave_rgb565(0x45eeff), dave_rgb565(0xfff580));
            if (mark) mark(fx - 24, fy - 22, fx + 24, fy + 22);
        } else if (fishes[i].alerted && (fishes[i].evade_mode == FISH_EVADE_FLEE ||
                                         fishes[i].evade_mode == FISH_EVADE_ZIGZAG ||
                                         fishes[i].evade_mode == FISH_EVADE_CAVE)) {
            /* Bright ! above fish fleeing / dodging / sprinting into cave */
            int iy = fy - fishes[i].size - 8;
            draw_comic_icon(frame, w, h, fx, iy, ICON_ALERT, mark);
        }
    }

    /* Overhead Gear-Switch Badge + Comic Icon above Dave's head */
    if (g_dave.state == DAVE_STATE_DIVE_IN || g_dave.state >= DAVE_STATE_SURFACE_OUT) return;
    int head_x = g_dave.x16 / 16 - view_x;
    int head_y = get_head_top_y();
    if (g_dave.badge_ms > 0 || g_dave.state == DAVE_STATE_THINK || g_dave.state == DAVE_STATE_AIM) {
        int bx = head_x + g_dave.dir * 2;
        int by = head_y - 16;
        if (by < 18) by = 18;
        draw_tool_badge(frame, w, h, bx, by, g_dave.tool, g_dave.badge_flash_ms > 0, mark);
        if (g_dave.icon_kind != ICON_NONE && g_dave.icon_ms > 0) {
            draw_comic_icon(frame, w, h, bx + g_dave.dir * 26, by, g_dave.icon_kind, mark);
        }
    } else if (g_dave.icon_kind != ICON_NONE && g_dave.icon_ms > 0) {
        int iy = head_y - 10;
        if (iy < 16) iy = 16;
        draw_comic_icon(frame, w, h, head_x, iy, g_dave.icon_kind, mark);
    }
}
