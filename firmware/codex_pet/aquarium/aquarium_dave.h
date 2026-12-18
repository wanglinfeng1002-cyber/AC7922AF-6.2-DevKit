#ifndef DEVKIT_AQUARIUM_DAVE_H
#define DEVKIT_AQUARIUM_DAVE_H

#include "aquarium_sound.h"
#include "aquarium_link.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DAVE_TOOL_HARPOON = 0,  /* Classic barbed harpoon gun + tug-of-war cable */
    DAVE_TOOL_NET     = 1,  /* Steel Net Gun: blooming mesh captures fleeing/schooling fish */
    DAVE_TOOL_TRANQ   = 2,  /* Modified Hush Dart: puts pufferfish, alerted big fish & sharks to sleep */
    DAVE_TOOL_SHOCK   = 3,  /* Shock Harpoon: electric lightning bolt paralyzes strong/evasive fish */
    DAVE_TOOL_COUNT
} dave_tool_t;

typedef enum {
    DAVE_STATE_OFF = 0,
    DAVE_STATE_DIVE_IN,
    DAVE_STATE_PATROL,
    DAVE_STATE_THINK,          /* Pondering fish behavior & visually switching tool */
    DAVE_STATE_STALK,
    DAVE_STATE_AIM,
    DAVE_STATE_HARPOON_FLY,
    DAVE_STATE_TUG,
    DAVE_STATE_NET_FLY,
    DAVE_STATE_TRANQ_FLY,
    DAVE_STATE_SHOCK_FLY,
    DAVE_STATE_COLLECT_SLEEP = 12, /* Keep 11 unused for deployed link peers. */
    DAVE_STATE_CAVE_WATCH,
    DAVE_STATE_RECOIL_PUFFER,
    DAVE_STATE_FLEE_SHARK,
    DAVE_STATE_CELEBRATE,
    DAVE_STATE_SURFACE_OUT,
    DAVE_STATE_BUBBLE,
    DAVE_STATE_DASH,
    DAVE_STATE_STEALTH
} dave_state_t;

enum {
    FISH_EVADE_NONE   = 0,
    FISH_EVADE_FLEE   = 1,
    FISH_EVADE_ZIGZAG = 2,
    FISH_EVADE_CAVE   = 3
};

typedef struct {
    int x16, y16, z16;
    int vx, vy;
    int size, kind;
    int cave_idx;
    bool eaten, blocked, bubble_blocked;
    bool sleeping;
    bool shocked;
    bool puffed;
    bool alerted;
    int evade_mode;
} dave_fish_view_t;

typedef struct {
    int cx, cy, exit_x, exit_y;
} dave_portal_view_t;

typedef struct {
    bool active, exiting;
    int x16, y16, vx, vy;
} dave_shark_view_t;

typedef struct {
    uint64_t caught_mask;       /* Bit i set if fish i was caught this tick */
    int puffer_hit_idx;         /* >=0 if harpoon/net bounced off pufferfish */
    int sleep_fish_idx;         /* >=0 if Hush Dart sedated this fish */
    uint16_t sleep_ms;
    int shock_fish_idx;         /* >=0 if Shock Harpoon paralyzed this fish */
    uint16_t shock_ms;
    int pull_fish_idx;          /* >=0 if harpoon is actively tugging/reeling this fish */
    int pull_x16, pull_y16;
    bool pull_thrash;
    int escape_fish_idx;        /* >=0 if a big fish broke free and should burst away */
    int dodge_fish_idx;         /* >=0 if a fish dodged an incoming shot */
    bool shark_tranq_hit;       /* true if Hush Dart hit shark -> sedate & exit */
    bool finished;              /* true when all fish on screen are caught and Dave surfaces out */

    /* Threat cues for fish avoidance */
    bool dave_threat_active;
    int threat_x16, threat_y16, threat_dir;
    int aim_target_idx;         /* >=0 when Dave is stalking/aiming at this fish */
    bool proj_danger;           /* true while a harpoon/dart/shock projectile is in flight */
    int proj_x16, proj_y16, proj_vx16, proj_vy16;

    int bubble_count;
    int bubble_x16[4], bubble_y16[4];
    int ripple_count;
    int ripple_x[2], ripple_y[2], ripple_scare[2];
    int sfx_id;                 /* -1 if none, else aquarium_sfx_t */
    bool has_toast;
    char toast_zh[80];
    char toast_en[80];
    unsigned toast_ms;
} dave_step_out_t;

typedef void (*dave_mark_fn)(int x0, int y0, int x1, int y1);

/* Asset loading uses aquarium_load_asset_bytes() provided by aquarium_ui.c */
bool aquarium_dave_prepare_asset(bool *sd);
void aquarium_dave_finish_asset(bool commit);
bool aquarium_dave_load_asset(bool *from_sd);
void aquarium_dave_free_asset(void);
bool aquarium_dave_art_ready(void);
unsigned aquarium_dave_pose_count(void);
unsigned aquarium_dave_frame(void);

void aquarium_dave_reset(bool active, unsigned caught_total);
void aquarium_dave_set_active(bool active);
bool aquarium_dave_is_active(void);
bool aquarium_dave_is_visible(void);
unsigned aquarium_dave_get_caught(void);
void aquarium_dave_get_stats(unsigned *caught, unsigned *misses, uint32_t *tools_used_mask);
dave_state_t aquarium_dave_get_state(void);
dave_tool_t aquarium_dave_get_tool(void);
void aquarium_dave_set_challenge(bool challenge);
bool aquarium_dave_challenge(void);
unsigned aquarium_dave_round_count(void);
unsigned aquarium_dave_search_ms(void);
enum { DAVE_BUBBLE_LIFT = 52 };
int aquarium_dave_bubble_lift(unsigned elapsed);
void aquarium_dave_moves(unsigned *cages, unsigned *lifted, unsigned *dashes, unsigned *veils);
void aquarium_dave_snapshot(aquarium_sync_diver_t *out);
void aquarium_dave_render_peer(const aquarium_sync_diver_t *s);
void aquarium_dave_cancel_target(void);
void aquarium_dave_order_fish(int fish_idx);

void aquarium_dave_step(int dt_ms, int world_w, int screen_h,
                        const dave_fish_view_t *fishes, int fish_n,
                        const dave_portal_view_t *portals, int portal_n,
                        const dave_shark_view_t *shark,
                        int puffer_kind,
                        dave_step_out_t *out);

void aquarium_dave_draw_body(uint16_t *frame, int w, int h, int view_x,
                             dave_mark_fn mark,
                             int *out_x0, int *out_y0, int *out_x1, int *out_y1);

void aquarium_dave_draw_fx(uint16_t *frame, int w, int h, int view_x,
                           dave_mark_fn mark,
                           const dave_fish_view_t *fishes, int fish_n);

#endif
