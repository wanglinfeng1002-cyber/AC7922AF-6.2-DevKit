#ifndef DEVKIT_PVZ_GAME_H
#define DEVKIT_PVZ_GAME_H

#include "pvz.h"
#include "pvz_assets_ids.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PVZ_PLANT_NONE = -1,
    PVZ_PLANT_SUNFLOWER = 0,
    PVZ_PLANT_PEASHOOTER,
    PVZ_PLANT_WALLNUT,
    PVZ_PLANT_SNOWPEA,
    PVZ_PLANT_REPEATER,
    PVZ_PLANT_POTATOMINE,
    PVZ_PLANT_CHERRYBOMB,
    PVZ_PLANT_JALAPENO,
    PVZ_PLANT_CHOMPER,
    PVZ_PLANT_SQUASH,
    PVZ_PLANT_COUNT
} pvz_plant_kind_t;

typedef enum {
    PVZ_ZOMBIE_NORMAL = 0,
    PVZ_ZOMBIE_CONE,
    PVZ_ZOMBIE_BUCKET,
    PVZ_ZOMBIE_FLAG,
    PVZ_ZOMBIE_NEWSPAPER,
    PVZ_ZOMBIE_COUNT
} pvz_zombie_kind_t;

typedef enum {
    PVZ_ZSTATE_WALK = 0,
    PVZ_ZSTATE_EAT,
    PVZ_ZSTATE_DIE,
    PVZ_ZSTATE_BOOM
} pvz_zstate_t;

typedef enum {
    PVZ_FX_PEA_SPLASH = 0,
    PVZ_FX_BOOM,
    PVZ_FX_SPUDOW,
    PVZ_FX_JALAPENO_FIRE,
    PVZ_FX_DIRT,
    PVZ_FX_SUN_SPARK,
    PVZ_FX_ZOMBIE_HEAD
} pvz_fx_kind_t;

typedef struct {
    pvz_plant_kind_t kind;
    const char *name;
    int cost;
    uint32_t cooldown_ms;
    int max_hp;
    pvz_anim_id_t card_anim;
} pvz_plant_def_t;

typedef struct {
    bool alive;
    pvz_plant_kind_t kind;
    int row, col;
    int hp, max_hp;
    uint32_t anim_ms;
    uint32_t action_ms;
    uint32_t sub_ms;      /* Repeater 2nd shot / Chomper digest / Potato arming */
    int state;            /* 0=idle/init, 1=armed/attacking, 2=digest/leaping */
    int target_x;         /* Squash leap destination */
    int jump_y;           /* Squash jump offset */
    uint16_t flash_ms;    /* Hit or sun-produce glow */
} pvz_plant_t;

typedef struct {
    bool alive;
    pvz_zombie_kind_t kind;
    pvz_zstate_t state;
    int row;
    float x;
    int hp, armor_hp;
    bool enraged;         /* NewspaperZombie lost paper */
    uint32_t anim_ms;
    uint32_t eat_ms;
    uint32_t state_ms;
    uint16_t chill_ms;
    uint16_t flash_ms;
} pvz_zombie_t;

typedef struct {
    bool alive;
    int row;
    float x, y;
    float vx;
    int dmg;
    bool ice;
} pvz_bullet_t;

typedef struct {
    bool alive;
    bool collecting;
    bool from_plant;
    float x, y;
    float vx, vy;
    float target_y;
    int value;
    uint32_t age_ms;
    uint32_t anim_ms;
} pvz_sun_t;

typedef struct {
    bool present;
    bool running;
    int row;
    float x;
} pvz_mower_t;

typedef struct {
    bool alive;
    pvz_fx_kind_t kind;
    int row;
    float x, y;
    uint32_t age_ms;
    uint32_t duration_ms;
} pvz_fx_t;

typedef struct {
    int stage;
    bool is_night;
    int sun;
    uint32_t clock_ms;
    uint32_t pending_ms; /* wall time carried to the next fixed update */
    uint32_t sky_sun_ms;

    int selected_card;       /* -1 none, 0..PVZ_PLANT_COUNT-1 */
    bool shovel_armed;
    int deck_page;           /* 0: core 8 cards, 1: swaps slots 6..7 to Chomper+Squash */
    uint32_t card_cd_ms[PVZ_PLANT_COUNT];

    int speed_x;             /* 1 or 2 */
    bool paused;
    bool victory;
    bool game_over;
    uint32_t end_ms;

    /* Wave spawner */
    int wave_index;
    int wave_total;
    int wave_zombies_left;
    int total_spawned;
    int total_killed;
    int total_planned;
    uint32_t next_spawn_ms;
    uint32_t banner_ms;
    int banner_kind;         /* 0=text, 1=LargeWave art, 2=FinalWave art, 3=PrepareGrowPlants 3-beat */
    char banner_text[64];

    pvz_plant_t grid[PVZ_ROWS][PVZ_COLS];
    pvz_zombie_t zombies[64];
    pvz_bullet_t bullets[96];
    pvz_sun_t suns[24];
    pvz_mower_t mowers[PVZ_ROWS];
    pvz_fx_t fx[48];

    uint32_t rng;
} pvz_game_t;

extern const pvz_plant_def_t pvz_plant_defs[PVZ_PLANT_COUNT];

void pvz_game_init(pvz_game_t *g, int stage);
void pvz_game_step(pvz_game_t *g, uint32_t dt_ms);
pvz_plant_kind_t pvz_game_dock_plant(const pvz_game_t *g, int slot);
const char *pvz_stage_title(int stage);

bool pvz_game_collect_sun_at(pvz_game_t *g, int x, int y);
bool pvz_game_select_card(pvz_game_t *g, pvz_plant_kind_t kind);
bool pvz_game_plant_at(pvz_game_t *g, int row, int col);
bool pvz_game_shovel_at(pvz_game_t *g, int row, int col);
void pvz_game_cancel_tool(pvz_game_t *g);

int pvz_game_count_plants(const pvz_game_t *g);
int pvz_game_count_zombies(const pvz_game_t *g);
int pvz_game_progress_pct(const pvz_game_t *g);

#endif
