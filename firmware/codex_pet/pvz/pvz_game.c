#include "pvz_game.h"
#include "pvz_sound.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const pvz_plant_def_t pvz_plant_defs[PVZ_PLANT_COUNT] = {
    { PVZ_PLANT_SUNFLOWER,  "向日葵",   50,  5500,  300, PVZ_ANIM_CARD_SUNFLOWER },
    { PVZ_PLANT_PEASHOOTER, "豌豆射手", 100, 5500,  300, PVZ_ANIM_CARD_PEASHOOTER },
    { PVZ_PLANT_WALLNUT,    "坚果墙",   50,  16000, 3200, PVZ_ANIM_CARD_WALLNUT },
    { PVZ_PLANT_SNOWPEA,    "寒冰射手", 175, 6500,  300, PVZ_ANIM_CARD_SNOWPEA },
    { PVZ_PLANT_REPEATER,   "双发射手", 200, 6500,  300, PVZ_ANIM_CARD_REPEATER },
    { PVZ_PLANT_POTATOMINE, "土豆雷",   25,  14000, 300, PVZ_ANIM_CARD_POTATO },
    { PVZ_PLANT_CHERRYBOMB, "樱桃炸弹", 150, 22000, 300, PVZ_ANIM_CARD_CHERRY },
    { PVZ_PLANT_JALAPENO,   "火爆辣椒", 125, 22000, 300, PVZ_ANIM_CARD_JALAPENO },
    { PVZ_PLANT_CHOMPER,    "大嘴花",   150, 7500,  300, PVZ_ANIM_CARD_CHOMPER },
    { PVZ_PLANT_SQUASH,     "窝瓜",     50,  16000, 300, PVZ_ANIM_CARD_SQUASH },
};

static const char *const k_stage_titles[PVZ_STAGE_COUNT] = {
    "1-1 白天草坪",
    "1-2 路障突袭",
    "1-3 铁桶攻势",
    "1-4 暗夜读报",
    "1-5 终极尸潮",
    "无尽生存"
};

const char *pvz_stage_title(int stage)
{
    if (stage < 0 || stage >= PVZ_STAGE_COUNT) return k_stage_titles[0];
    return k_stage_titles[stage];
}

static uint32_t next_rng(pvz_game_t *g)
{
    g->rng = g->rng * 1664525u + 1013904223u;
    return g->rng;
}

static int rand_range(pvz_game_t *g, int lo, int hi)
{
    if (hi <= lo) return lo;
    return lo + (int)(next_rng(g) % (uint32_t)(hi - lo + 1));
}

static float tile_center_x(int col)
{
    return (float)(PVZ_LAWN_X0 + col * PVZ_CELL_W + PVZ_CELL_W / 2);
}

static float tile_foot_y(int row)
{
    return (float)(PVZ_LAWN_Y0 + row * PVZ_CELL_H + PVZ_CELL_H - 6);
}

static void show_banner(pvz_game_t *g, const char *text, int kind, uint32_t dur_ms)
{
    snprintf(g->banner_text, sizeof(g->banner_text), "%s", text);
    g->banner_kind = kind;
    g->banner_ms = dur_ms;
}

static void spawn_fx(pvz_game_t *g, pvz_fx_kind_t kind, int row, float x, float y, uint32_t dur_ms)
{
    for (int i = 0; i < (int)(sizeof(g->fx) / sizeof(g->fx[0])); ++i) {
        if (!g->fx[i].alive) {
            g->fx[i] = (pvz_fx_t){
                .alive = true, .kind = kind, .row = row,
                .x = x, .y = y, .age_ms = 0, .duration_ms = dur_ms
            };
            return;
        }
    }
}

static void spawn_sun(pvz_game_t *g, float x, float y, float target_y, bool from_plant)
{
    for (int i = 0; i < (int)(sizeof(g->suns) / sizeof(g->suns[0])); ++i) {
        if (!g->suns[i].alive) {
            g->suns[i] = (pvz_sun_t){
                .alive = true,
                .collecting = false,
                .from_plant = from_plant,
                .x = x,
                .y = y,
                .vx = from_plant ? (float)rand_range(g, -26, 26) : 0.0f,
                .vy = from_plant ? -92.0f : 42.0f,
                .target_y = target_y,
                .value = 25,
                .age_ms = 0,
                .anim_ms = 0
            };
            return;
        }
    }
}

static void spawn_bullet(pvz_game_t *g, int row, float x, float y, bool ice)
{
    for (int i = 0; i < (int)(sizeof(g->bullets) / sizeof(g->bullets[0])); ++i) {
        if (!g->bullets[i].alive) {
            g->bullets[i] = (pvz_bullet_t){
                .alive = true, .row = row,
                .x = x, .y = y, .vx = 360.0f,
                .dmg = 20, .ice = ice
            };
            return;
        }
    }
}

static void spawn_zombie(pvz_game_t *g, pvz_zombie_kind_t kind, int row, float x_offset)
{
    for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
        if (!g->zombies[i].alive) {
            int hp = 200;
            int armor = 0;
            if (kind == PVZ_ZOMBIE_CONE) { armor = 360; }
            else if (kind == PVZ_ZOMBIE_BUCKET) { armor = 1050; }
            else if (kind == PVZ_ZOMBIE_FLAG) { hp = 240; }
            else if (kind == PVZ_ZOMBIE_NEWSPAPER) { hp = 200; armor = 150; }

            g->zombies[i] = (pvz_zombie_t){
                .alive = true,
                .kind = kind,
                .state = PVZ_ZSTATE_WALK,
                .row = row,
                .x = (float)(PVZ_W + 28) + x_offset,
                .hp = hp,
                .armor_hp = armor,
                .enraged = false,
                .anim_ms = (uint32_t)rand_range(g, 0, 500),
                .eat_ms = 0,
                .state_ms = 0,
                .chill_ms = 0,
                .flash_ms = 0
            };
            ++g->total_spawned;
            return;
        }
    }
}

static void damage_zombie(pvz_game_t *g, pvz_zombie_t *z, int dmg, bool ice, bool charred)
{
    if (!z->alive || z->state == PVZ_ZSTATE_DIE || z->state == PVZ_ZSTATE_BOOM) return;
    z->flash_ms = 110;
    if (ice) {
        z->chill_ms = 9000;
    }
    if (charred) {
        z->armor_hp = 0;
        z->hp = 0;
        z->state = PVZ_ZSTATE_BOOM;
        z->state_ms = 0;
        z->anim_ms = 0;
        ++g->total_killed;
        return;
    }
    if (z->armor_hp > 0) {
        int absorb = dmg < z->armor_hp ? dmg : z->armor_hp;
        z->armor_hp -= absorb;
        dmg -= absorb;
        if (z->armor_hp == 0 && z->kind == PVZ_ZOMBIE_NEWSPAPER && !z->enraged) {
            z->enraged = true;
            pvz_sound_play(PVZ_SFX_NEWS_MAD);
        }
    }
    if (dmg > 0) {
        z->hp -= dmg;
    }
    if (z->hp <= 0) {
        z->hp = 0;
        z->state = PVZ_ZSTATE_DIE;
        z->state_ms = 0;
        z->anim_ms = 0;
        ++g->total_killed;
        spawn_fx(g, PVZ_FX_ZOMBIE_HEAD, z->row, z->x, tile_foot_y(z->row) + 2.0f, 920u);
    }
}

static bool has_zombie_in_row_ahead(const pvz_game_t *g, int row, float min_x)
{
    for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
        const pvz_zombie_t *z = &g->zombies[i];
        if (z->alive && z->row == row &&
            z->state != PVZ_ZSTATE_DIE && z->state != PVZ_ZSTATE_BOOM &&
            z->x >= min_x && z->x <= (float)(PVZ_W - 12)) {
            return true;
        }
    }
    return false;
}

static pvz_zombie_t *find_zombie_in_range(pvz_game_t *g, int row, float x0, float x1)
{
    pvz_zombie_t *best = NULL;
    for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
        pvz_zombie_t *z = &g->zombies[i];
        if (!z->alive || z->row != row) continue;
        if (z->state == PVZ_ZSTATE_DIE || z->state == PVZ_ZSTATE_BOOM) continue;
        if (z->x >= x0 && z->x <= x1) {
            if (!best || z->x < best->x) best = z;
        }
    }
    return best;
}

static int stage_wave_total(int stage)
{
    static const int totals[PVZ_STAGE_COUNT] = { 8, 9, 10, 10, 12, 99 };
    return (stage >= 0 && stage < PVZ_STAGE_COUNT) ? totals[stage] : 8;
}

static int stage_wave_size(int stage, int wave_idx, bool *is_huge)
{
    static const uint8_t k_s0[8]  = { 1, 1, 1, 2, 2, 2, 3, 5 };
    static const uint8_t k_s1[9]  = { 1, 1, 2, 2, 4, 2, 3, 3, 6 };
    static const uint8_t k_s2[10] = { 1, 1, 2, 2, 5, 2, 3, 3, 4, 6 };
    static const uint8_t k_s3[10] = { 1, 1, 2, 2, 5, 3, 3, 4, 4, 7 };
    static const uint8_t k_s4[12] = { 1, 1, 2, 2, 3, 6, 3, 3, 4, 4, 5, 9 };

    bool huge = false;
    if (stage == PVZ_STAGE_ENDLESS) {
        huge = (wave_idx >= 3 && ((wave_idx + 1) % 4 == 0));
        *is_huge = huge;
        if (wave_idx == 0) return 1;
        if (wave_idx <= 2) return 2;
        int n = (huge ? 4 : 2) + wave_idx / 2;
        int cap = huge ? 14 : 10;
        return n > cap ? cap : n;
    }

    int total = stage_wave_total(stage);
    if (wave_idx < 0) wave_idx = 0;
    if (wave_idx >= total) wave_idx = total - 1;
    if (wave_idx == total - 1) huge = true;
    else if (stage == PVZ_STAGE_DAY_2 && wave_idx == 4) huge = true;
    else if (stage == PVZ_STAGE_DAY_3 && wave_idx == 4) huge = true;
    else if (stage == PVZ_STAGE_NIGHT_1 && wave_idx == 4) huge = true;
    else if (stage == PVZ_STAGE_NIGHT_2 && wave_idx == 5) huge = true;
    *is_huge = huge;

    switch (stage) {
    case PVZ_STAGE_DAY_1:   return k_s0[wave_idx];
    case PVZ_STAGE_DAY_2:   return k_s1[wave_idx];
    case PVZ_STAGE_DAY_3:   return k_s2[wave_idx];
    case PVZ_STAGE_NIGHT_1: return k_s3[wave_idx];
    case PVZ_STAGE_NIGHT_2: return k_s4[wave_idx];
    default:                return k_s0[wave_idx < 8 ? wave_idx : 7];
    }
}

static pvz_zombie_kind_t pick_zombie_kind(pvz_game_t *g, int wave_idx, bool first_in_huge)
{
    if (first_in_huge) return PVZ_ZOMBIE_FLAG;
    int roll = rand_range(g, 0, 99);
    switch (g->stage) {
    case PVZ_STAGE_DAY_1:
        /* Classic 1-1: pure Normal Zombies (plus final Flag) for smooth onboarding */
        return PVZ_ZOMBIE_NORMAL;
    case PVZ_STAGE_DAY_2:
        /* 1-2: Coneheads join from wave 4 onward */
        if (wave_idx >= 3 && roll < 38) return PVZ_ZOMBIE_CONE;
        return PVZ_ZOMBIE_NORMAL;
    case PVZ_STAGE_DAY_3:
        /* 1-3: Coneheads from wave 3, Bucketheads only in late waves (6+) */
        if (wave_idx >= 5 && roll < 22) return PVZ_ZOMBIE_BUCKET;
        if (wave_idx >= 2 && roll < 55) return PVZ_ZOMBIE_CONE;
        return PVZ_ZOMBIE_NORMAL;
    case PVZ_STAGE_NIGHT_1:
        /* 1-4: Newspaper from wave 3, Coneheads from wave 4, Bucketheads late (7+) */
        if (wave_idx >= 6 && roll < 18) return PVZ_ZOMBIE_BUCKET;
        if (wave_idx >= 2 && roll < 42) return PVZ_ZOMBIE_NEWSPAPER;
        if (wave_idx >= 3 && roll < 68) return PVZ_ZOMBIE_CONE;
        return PVZ_ZOMBIE_NORMAL;
    case PVZ_STAGE_NIGHT_2:
        if (wave_idx >= 5 && roll < 22) return PVZ_ZOMBIE_BUCKET;
        if (wave_idx >= 3 && roll < 46) return PVZ_ZOMBIE_NEWSPAPER;
        if (wave_idx >= 2 && roll < 74) return PVZ_ZOMBIE_CONE;
        return PVZ_ZOMBIE_NORMAL;
    case PVZ_STAGE_ENDLESS:
    default:
        if (wave_idx >= 5 && roll < 24) return PVZ_ZOMBIE_BUCKET;
        if (wave_idx >= 3 && roll < 48) return PVZ_ZOMBIE_NEWSPAPER;
        if (wave_idx >= 1 && roll < 74) return PVZ_ZOMBIE_CONE;
        return PVZ_ZOMBIE_NORMAL;
    }
}

void pvz_game_init(pvz_game_t *g, int stage)
{
    if (stage < 0 || stage >= PVZ_STAGE_COUNT) stage = 0;
    int prev_speed = (g->speed_x == 2) ? 2 : 1;
    uint32_t prev_rng = g->rng ? g->rng : 0x20261217u;
    memset(g, 0, sizeof(*g));
    g->stage = stage;
    g->is_night = (stage == PVZ_STAGE_NIGHT_1 || stage == PVZ_STAGE_NIGHT_2);
    g->sun = (stage == PVZ_STAGE_ENDLESS) ? 200 : (g->is_night ? 150 : 125);
    g->selected_card = PVZ_PLANT_NONE;
    g->speed_x = prev_speed;
    g->rng = prev_rng ^ (uint32_t)(stage * 7919 + 131);
    g->sky_sun_ms = g->is_night ? 7500u : 4500u;
    g->wave_total = stage_wave_total(stage);
    g->wave_index = 0;
    /* Official PopCap opening grace period: 18s for story stages (14s endless) to build economy. */
    g->next_spawn_ms = (stage == PVZ_STAGE_ENDLESS) ? 14000u : 18000u;

    /* Precompute total planned zombies for smooth progress bar */
    if (stage == PVZ_STAGE_ENDLESS) {
        g->total_planned = 40;
    } else {
        int planned = 0;
        for (int w = 0; w < g->wave_total; ++w) {
            bool h = false;
            planned += stage_wave_size(stage, w, &h);
        }
        g->total_planned = planned > 0 ? planned : 1;
    }

    for (int r = 0; r < PVZ_ROWS; ++r) {
        g->mowers[r] = (pvz_mower_t){ .present = true, .running = false, .row = r, .x = 212.0f };
    }
    show_banner(g, pvz_stage_title(stage), 3, 2200u);
}

pvz_plant_kind_t pvz_game_dock_plant(const pvz_game_t *g, int slot)
{
    (void)g;
    if (slot < 0 || slot >= PVZ_PLANT_COUNT) return PVZ_PLANT_NONE;
    return (pvz_plant_kind_t)slot;
}

bool pvz_game_collect_sun_at(pvz_game_t *g, int x, int y)
{
    bool picked = false;
    for (int i = 0; i < (int)(sizeof(g->suns) / sizeof(g->suns[0])); ++i) {
        pvz_sun_t *s = &g->suns[i];
        if (!s->alive || s->collecting) continue;
        float dx = (float)x - s->x;
        float dy = (float)y - s->y;
        if (dx * dx + dy * dy <= 52.0f * 52.0f) {
            s->collecting = true;
            pvz_sound_play(PVZ_SFX_SUN);
            spawn_fx(g, PVZ_FX_SUN_SPARK, 0, s->x, s->y, 320u);
            picked = true;
        }
    }
    return picked;
}

bool pvz_game_select_card(pvz_game_t *g, pvz_plant_kind_t kind)
{
    if (kind <= PVZ_PLANT_NONE || kind >= PVZ_PLANT_COUNT) return false;
    if (g->selected_card == (int)kind) {
        g->selected_card = PVZ_PLANT_NONE;
        return true;
    }
    if (g->sun < pvz_plant_defs[kind].cost || g->card_cd_ms[kind] > 0u) {
        pvz_sound_play(PVZ_SFX_BUZZER);
        return false;
    }
    g->shovel_armed = false;
    g->selected_card = (int)kind;
    return true;
}

bool pvz_game_plant_at(pvz_game_t *g, int row, int col)
{
    if (row < 0 || row >= PVZ_ROWS || col < 0 || col >= PVZ_COLS) return false;
    if (g->selected_card <= PVZ_PLANT_NONE || g->selected_card >= PVZ_PLANT_COUNT) return false;
    if (g->grid[row][col].alive) return false;

    pvz_plant_kind_t kind = (pvz_plant_kind_t)g->selected_card;
    const pvz_plant_def_t *def = &pvz_plant_defs[kind];
    if (g->sun < def->cost || g->card_cd_ms[kind] > 0u) return false;

    g->sun -= def->cost;
    g->card_cd_ms[kind] = def->cooldown_ms;
    g->selected_card = PVZ_PLANT_NONE;

    pvz_plant_t *p = &g->grid[row][col];
    memset(p, 0, sizeof(*p));
    p->alive = true;
    p->kind = kind;
    p->row = row;
    p->col = col;
    p->hp = def->max_hp;
    p->max_hp = def->max_hp;
    p->flash_ms = 140;

    if (kind == PVZ_PLANT_SUNFLOWER) {
        p->action_ms = 4800u; /* First sun comes quick! */
    } else if (kind == PVZ_PLANT_PEASHOOTER || kind == PVZ_PLANT_SNOWPEA || kind == PVZ_PLANT_REPEATER) {
        p->action_ms = 550u;
    } else if (kind == PVZ_PLANT_POTATOMINE) {
        p->state = 0;        /* Underground arming */
        p->sub_ms = 9500u;
    } else if (kind == PVZ_PLANT_CHERRYBOMB || kind == PVZ_PLANT_JALAPENO) {
        p->action_ms = 650u; /* Fuse before boom */
    }

    pvz_sound_play(PVZ_SFX_PLANT);
    spawn_fx(g, PVZ_FX_DIRT, row, tile_center_x(col), tile_foot_y(row) - 6.0f, 320u);
    return true;
}

bool pvz_game_shovel_at(pvz_game_t *g, int row, int col)
{
    if (row < 0 || row >= PVZ_ROWS || col < 0 || col >= PVZ_COLS) return false;
    if (!g->grid[row][col].alive) {
        g->shovel_armed = false;
        return false;
    }
    g->grid[row][col].alive = false;
    g->shovel_armed = false;
    pvz_sound_play(PVZ_SFX_SHOVEL);
    spawn_fx(g, PVZ_FX_DIRT, row, tile_center_x(col), tile_foot_y(row) - 8.0f, 340u);
    return true;
}

void pvz_game_cancel_tool(pvz_game_t *g)
{
    g->selected_card = PVZ_PLANT_NONE;
    g->shovel_armed = false;
}

static void step_spawner(pvz_game_t *g, uint32_t dt)
{
    if (g->victory || g->game_over) return;
    if (g->stage != PVZ_STAGE_ENDLESS && g->wave_index >= g->wave_total) {
        if (pvz_game_count_zombies(g) == 0) {
            g->victory = true;
            g->end_ms = 0;
            show_banner(g, "关卡胜利！", 0, 4000u);
            pvz_sound_play(PVZ_SFX_WIN);
        }
        return;
    }

    /* Official dynamic pacing: if all active zombies are cleared early, bring next wave sooner. */
    if (g->wave_index > 0 && pvz_game_count_zombies(g) == 0) {
        bool next_huge = false;
        (void)stage_wave_size(g->stage, g->wave_index, &next_huge);
        uint32_t early_ms = next_huge ? 4500u : 3500u;
        if (g->next_spawn_ms > early_ms) {
            g->next_spawn_ms = early_ms;
        }
    }

    if (g->next_spawn_ms > dt) {
        g->next_spawn_ms -= dt;
        return;
    }

    bool huge = false;
    int count = stage_wave_size(g->stage, g->wave_index, &huge);
    if (huge) {
        bool final_wave = (g->stage != PVZ_STAGE_ENDLESS && g->wave_index == g->wave_total - 1);
        show_banner(g, final_wave ? "最后一波攻势" : "一大波僵尸即将来袭！", final_wave ? 2 : 1, 2800u);
        pvz_sound_play(PVZ_SFX_WAVE);
    } else if (g->wave_index == 0) {
        pvz_sound_play(PVZ_SFX_GROAN);
    }

    /* Shuffle rows so multi-zombie waves distribute fairly across lanes instead of stacking one lane. */
    int lanes[PVZ_ROWS] = { 0, 1, 2, 3, 4 };
    for (int i = PVZ_ROWS - 1; i > 0; --i) {
        int j = rand_range(g, 0, i);
        int tmp = lanes[i]; lanes[i] = lanes[j]; lanes[j] = tmp;
    }
    for (int i = 0; i < count; ++i) {
        int row = lanes[i % PVZ_ROWS];
        pvz_zombie_kind_t k = pick_zombie_kind(g, g->wave_index, huge && i == 0);
        float stagger = (float)(i * (huge ? 62 : 84) + rand_range(g, 0, 28));
        spawn_zombie(g, k, row, stagger);
    }

    ++g->wave_index;
    if (g->stage == PVZ_STAGE_ENDLESS && g->total_spawned > g->total_planned) {
        g->total_planned = g->total_spawned + 10;
    }

    bool upcoming_huge = false;
    if (g->stage == PVZ_STAGE_ENDLESS || g->wave_index < g->wave_total) {
        (void)stage_wave_size(g->stage, g->wave_index, &upcoming_huge);
    }
    uint32_t base_gap;
    if (upcoming_huge) {
        base_gap = 25000u;
    } else if (g->stage == PVZ_STAGE_ENDLESS) {
        /* Clamp before subtracting so high Endless waves stay cleanly at 14s floor. */
        uint32_t ramp = g->wave_index > 3 ? (uint32_t)(g->wave_index - 3) : 0u;
        base_gap = ramp > (22000u - 14000u) / 600u ? 14000u : 22000u - ramp * 600u;
    } else {
        base_gap = (g->stage == PVZ_STAGE_DAY_1) ? 23000u :
                   (g->stage <= PVZ_STAGE_DAY_3) ? 22000u : 21000u;
    }
    g->next_spawn_ms = base_gap;
}

static void step_plants(pvz_game_t *g, uint32_t dt)
{
    for (int r = 0; r < PVZ_ROWS; ++r) {
        for (int c = 0; c < PVZ_COLS; ++c) {
            pvz_plant_t *p = &g->grid[r][c];
            if (!p->alive) continue;
            p->anim_ms += dt;
            if (p->flash_ms > dt) p->flash_ms = (uint16_t)(p->flash_ms - dt);
            else p->flash_ms = 0;

            float cx = tile_center_x(c);
            float fy = tile_foot_y(r);

            switch (p->kind) {
            case PVZ_PLANT_SUNFLOWER:
                if (p->action_ms > dt) {
                    p->action_ms -= dt;
                } else {
                    spawn_sun(g, cx + (float)rand_range(g, -12, 12), fy - 42.0f, fy - 12.0f, true);
                    p->flash_ms = 240;
                    p->action_ms = 12500u;
                }
                break;

            case PVZ_PLANT_PEASHOOTER:
            case PVZ_PLANT_SNOWPEA:
                if (p->action_ms > dt) {
                    p->action_ms -= dt;
                } else if (has_zombie_in_row_ahead(g, r, cx - 10.0f)) {
                    spawn_bullet(g, r, cx + 22.0f, fy - 44.0f, p->kind == PVZ_PLANT_SNOWPEA);
                    pvz_sound_play(PVZ_SFX_SHOOT);
                    p->action_ms = 1420u;
                }
                break;

            case PVZ_PLANT_REPEATER:
                if (p->sub_ms > 0u) {
                    if (p->sub_ms > dt) p->sub_ms -= dt;
                    else {
                        p->sub_ms = 0;
                        if (has_zombie_in_row_ahead(g, r, cx - 10.0f)) {
                            spawn_bullet(g, r, cx + 24.0f, fy - 44.0f, false);
                            pvz_sound_play(PVZ_SFX_SHOOT);
                        }
                    }
                }
                if (p->action_ms > dt) {
                    p->action_ms -= dt;
                } else if (has_zombie_in_row_ahead(g, r, cx - 10.0f)) {
                    spawn_bullet(g, r, cx + 24.0f, fy - 44.0f, false);
                    pvz_sound_play(PVZ_SFX_SHOOT);
                    p->sub_ms = 190u;
                    p->action_ms = 1480u;
                }
                break;

            case PVZ_PLANT_POTATOMINE:
                if (p->state == 0) {
                    if (p->sub_ms > dt) p->sub_ms -= dt;
                    else {
                        p->sub_ms = 0;
                        p->state = 1; /* Armed! */
                        p->flash_ms = 260;
                        spawn_fx(g, PVZ_FX_DIRT, r, cx, fy - 6.0f, 280u);
                    }
                } else if (p->state == 1) {
                    pvz_zombie_t *trig = find_zombie_in_range(g, r, cx - 34.0f, cx + 38.0f);
                    if (trig) {
                        for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
                            pvz_zombie_t *z = &g->zombies[i];
                            if (z->alive && z->row == r && fabsf(z->x - cx) <= 88.0f) {
                                damage_zombie(g, z, 1800, false, true);
                            }
                        }
                        spawn_fx(g, PVZ_FX_SPUDOW, r, cx, fy - 18.0f, 760u);
                        pvz_sound_play(PVZ_SFX_BOOM);
                        p->alive = false;
                    }
                }
                break;

            case PVZ_PLANT_CHERRYBOMB:
                if (p->action_ms > dt) {
                    p->action_ms -= dt;
                } else {
                    for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
                        pvz_zombie_t *z = &g->zombies[i];
                        if (!z->alive) continue;
                        if (abs(z->row - r) <= 1 && fabsf(z->x - cx) <= (float)(PVZ_CELL_W * 3 / 2 + 24)) {
                            damage_zombie(g, z, 1800, false, true);
                        }
                    }
                    spawn_fx(g, PVZ_FX_BOOM, r, cx, fy - 24.0f, 720u);
                    pvz_sound_play(PVZ_SFX_BOOM);
                    p->alive = false;
                }
                break;

            case PVZ_PLANT_JALAPENO:
                if (p->action_ms > dt) {
                    p->action_ms -= dt;
                } else {
                    for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
                        pvz_zombie_t *z = &g->zombies[i];
                        if (z->alive && z->row == r) {
                            damage_zombie(g, z, 1800, false, true);
                        }
                    }
                    spawn_fx(g, PVZ_FX_JALAPENO_FIRE, r, (float)((PVZ_LAWN_X0 + PVZ_LAWN_X1) / 2), fy - 34.0f, 720u);
                    pvz_sound_play(PVZ_SFX_BOOM);
                    p->alive = false;
                }
                break;

            case PVZ_PLANT_CHOMPER:
                if (p->state == 0) {
                    pvz_zombie_t *z = find_zombie_in_range(g, r, cx - 10.0f, cx + 105.0f);
                    if (z) {
                        p->state = 1;
                        p->anim_ms = 0;
                        p->action_ms = 480u;
                        pvz_sound_play(PVZ_SFX_CHOMP);
                    }
                } else if (p->state == 1) {
                    if (p->action_ms > dt) {
                        p->action_ms -= dt;
                    } else {
                        pvz_zombie_t *z = find_zombie_in_range(g, r, cx - 18.0f, cx + 115.0f);
                        if (z) {
                            z->alive = false;
                            ++g->total_killed;
                            p->state = 2;
                            p->sub_ms = 18000u; /* Digesting */
                            p->anim_ms = 0;
                        } else {
                            p->state = 0;
                        }
                    }
                } else if (p->state == 2) {
                    if (p->sub_ms > dt) p->sub_ms -= dt;
                    else {
                        p->state = 0;
                        p->anim_ms = 0;
                    }
                }
                break;

            case PVZ_PLANT_SQUASH:
                if (p->state == 0) {
                    pvz_zombie_t *z = find_zombie_in_range(g, r, cx - 64.0f, cx + 110.0f);
                    if (z) {
                        p->state = 1;
                        p->target_x = (int)z->x;
                        p->action_ms = 560u;
                        p->anim_ms = 0;
                    }
                } else if (p->state == 1) {
                    if (p->action_ms > dt) {
                        p->action_ms -= dt;
                        /* SquashAttack frames already encode the vertical leap & smash arc. */
                        p->jump_y = 0;
                    } else {
                        float hit_x = (float)p->target_x;
                        for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
                            pvz_zombie_t *z = &g->zombies[i];
                            if (z->alive && z->row == r && fabsf(z->x - hit_x) <= 74.0f) {
                                damage_zombie(g, z, 1800, false, false);
                            }
                        }
                        spawn_fx(g, PVZ_FX_DIRT, r, hit_x, fy - 6.0f, 400u);
                        pvz_sound_play(PVZ_SFX_BOOM);
                        p->alive = false;
                    }
                }
                break;

            case PVZ_PLANT_WALLNUT:
            default:
                break;
            }
        }
    }
}

static void step_bullets(pvz_game_t *g, uint32_t dt)
{
    float dt_s = (float)dt * 0.001f;
    for (int i = 0; i < (int)(sizeof(g->bullets) / sizeof(g->bullets[0])); ++i) {
        pvz_bullet_t *b = &g->bullets[i];
        if (!b->alive) continue;
        b->x += b->vx * dt_s;
        if (b->x > (float)(PVZ_W + 40)) {
            b->alive = false;
            continue;
        }
        pvz_zombie_t *hit = NULL;
        for (int j = 0; j < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++j) {
            pvz_zombie_t *z = &g->zombies[j];
            if (!z->alive || z->row != b->row) continue;
            if (z->state == PVZ_ZSTATE_DIE || z->state == PVZ_ZSTATE_BOOM) continue;
            if (b->x >= z->x - 24.0f && b->x <= z->x + 30.0f) {
                if (!hit || z->x < hit->x) hit = z;
            }
        }
        if (hit) {
            bool had_armor = (hit->armor_hp > 0);
            pvz_zombie_kind_t zkind = hit->kind;
            damage_zombie(g, hit, b->dmg, b->ice, false);
            spawn_fx(g, PVZ_FX_PEA_SPLASH, b->row, b->x, b->y, 180u);
            if (b->ice) {
                pvz_sound_play(PVZ_SFX_ICE);
            } else if (had_armor && zkind == PVZ_ZOMBIE_BUCKET) {
                pvz_sound_play(PVZ_SFX_ARMOR_METAL);
            } else if (had_armor && zkind == PVZ_ZOMBIE_CONE) {
                pvz_sound_play(PVZ_SFX_ARMOR_PLASTIC);
            } else {
                pvz_sound_play(PVZ_SFX_SPLAT);
            }
            b->alive = false;
        }
    }
}

static void step_zombies(pvz_game_t *g, uint32_t dt)
{
    float dt_s = (float)dt * 0.001f;
    for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
        pvz_zombie_t *z = &g->zombies[i];
        if (!z->alive) continue;
        if (z->flash_ms > dt) z->flash_ms = (uint16_t)(z->flash_ms - dt);
        else z->flash_ms = 0;
        if (z->chill_ms > dt) z->chill_ms = (uint16_t)(z->chill_ms - dt);
        else z->chill_ms = 0;

        uint32_t anim_dt = z->chill_ms ? (dt / 2u + 1u) : dt;
        z->anim_ms += anim_dt;

        if (z->state == PVZ_ZSTATE_DIE || z->state == PVZ_ZSTATE_BOOM) {
            z->state_ms += dt;
            uint32_t die_dur = (z->state == PVZ_ZSTATE_BOOM) ? 1550u : 1450u;
            if (z->state_ms >= die_dur) z->alive = false;
            continue;
        }

        /* Check if a plant occupies the tile directly in front of this zombie */
        pvz_plant_t *bite_target = NULL;
        for (int c = PVZ_COLS - 1; c >= 0; --c) {
            pvz_plant_t *p = &g->grid[z->row][c];
            if (!p->alive) continue;
            /* Ignore cherry/jalapeno mid-fuse and squash mid-leap */
            if (p->kind == PVZ_PLANT_SQUASH && p->state == 1) continue;
            float px = tile_center_x(c);
            if (z->x >= px - 14.0f && z->x <= px + 34.0f) {
                bite_target = p;
                break;
            }
        }

        if (bite_target) {
            if (z->state != PVZ_ZSTATE_EAT) {
                z->state = PVZ_ZSTATE_EAT;
                z->anim_ms = 0;
                z->eat_ms = 0;
            }
            z->eat_ms += anim_dt;
            uint32_t interval = (z->kind == PVZ_ZOMBIE_NEWSPAPER && z->enraged) ? 260u : 500u;
            if (z->eat_ms >= interval) {
                z->eat_ms -= interval;
                bite_target->hp -= 50;
                bite_target->flash_ms = 110;
                pvz_sound_play(PVZ_SFX_CHOMP);
                if (bite_target->hp <= 0) {
                    bite_target->alive = false;
                }
            }
        } else {
            if (z->state != PVZ_ZSTATE_WALK) {
                z->state = PVZ_ZSTATE_WALK;
                z->anim_ms = 0;
            }
            float spd = 18.5f;
            if (z->kind == PVZ_ZOMBIE_FLAG) spd = 23.0f;
            else if (z->kind == PVZ_ZOMBIE_NEWSPAPER) spd = z->enraged ? 44.0f : 19.0f;
            if (z->chill_ms) spd *= 0.50f;
            z->x -= spd * dt_s;

            /* Trigger lawnmower at porch edge */
            if (z->x < (float)(PVZ_LAWN_X0 - 4)) {
                pvz_mower_t *m = &g->mowers[z->row];
                if (m->present && !m->running) {
                    m->running = true;
                    pvz_sound_play(PVZ_SFX_MOWER);
                } else if (!m->present && z->x < 176.0f) {
                    g->game_over = true;
                    g->end_ms = 0;
                    show_banner(g, "僵尸吃掉了你的脑子！", 0, 5000u);
                    pvz_sound_play(PVZ_SFX_LOSE);
                    return;
                }
            }
        }
    }
}

static void step_mowers(pvz_game_t *g, uint32_t dt)
{
    float dt_s = (float)dt * 0.001f;
    for (int r = 0; r < PVZ_ROWS; ++r) {
        pvz_mower_t *m = &g->mowers[r];
        if (!m->present || !m->running) continue;
        m->x += 460.0f * dt_s;
        for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
            pvz_zombie_t *z = &g->zombies[i];
            if (!z->alive || z->row != r) continue;
            if (z->state == PVZ_ZSTATE_DIE || z->state == PVZ_ZSTATE_BOOM) continue;
            if (fabsf(z->x - m->x) <= 44.0f) {
                damage_zombie(g, z, 9999, false, false);
            }
        }
        if (m->x > (float)(PVZ_W + 60)) {
            m->present = false;
            m->running = false;
        }
    }
}

static void step_suns(pvz_game_t *g, uint32_t dt)
{
    float dt_s = (float)dt * 0.001f;
    if (!g->victory && !g->game_over) {
        if (g->sky_sun_ms > dt) {
            g->sky_sun_ms -= dt;
        } else {
            float sx = (float)rand_range(g, PVZ_LAWN_X0 + 40, PVZ_LAWN_X1 - 40);
            float ty = (float)rand_range(g, PVZ_LAWN_Y0 + 50, PVZ_LAWN_Y1 - 24);
            spawn_sun(g, sx, 16.0f, ty, false);
            g->sky_sun_ms = g->is_night ? 14500u : 7800u;
        }
    }

    for (int i = 0; i < (int)(sizeof(g->suns) / sizeof(g->suns[0])); ++i) {
        pvz_sun_t *s = &g->suns[i];
        if (!s->alive) continue;
        s->anim_ms += dt;
        if (s->collecting) {
            /* Fly smoothly toward the official top SeedBank Sun Orb */
            float tx = (float)(PVZ_BANK_X + 34), ty = (float)(PVZ_BANK_Y + 26);
            float dx = tx - s->x, dy = ty - s->y;
            float dist = sqrtf(dx * dx + dy * dy);
            float step = 920.0f * dt_s;
            if (dist <= step + 8.0f) {
                g->sun += s->value;
                if (g->sun > 9990) g->sun = 9990;
                s->alive = false;
            } else {
                s->x += dx / dist * step;
                s->y += dy / dist * step;
            }
        } else {
            s->age_ms += dt;
            if (s->from_plant) {
                if (s->y < s->target_y || s->vy < 0.0f) {
                    s->x += s->vx * dt_s;
                    s->y += s->vy * dt_s;
                    s->vy += 260.0f * dt_s;
                    if (s->y >= s->target_y && s->vy > 0.0f) {
                        s->y = s->target_y;
                        s->vx = 0.0f;
                        s->vy = 0.0f;
                    }
                }
            } else {
                if (s->y < s->target_y) {
                    s->y += s->vy * dt_s;
                    if (s->y > s->target_y) s->y = s->target_y;
                }
            }
            if (s->age_ms >= 10500u) {
                s->alive = false;
            }
        }
    }
}

static void step_fx(pvz_game_t *g, uint32_t dt)
{
    for (int i = 0; i < (int)(sizeof(g->fx) / sizeof(g->fx[0])); ++i) {
        if (!g->fx[i].alive) continue;
        g->fx[i].age_ms += dt;
        if (g->fx[i].age_ms >= g->fx[i].duration_ms) {
            g->fx[i].alive = false;
        }
    }
}

static void step_fixed(pvz_game_t *g, uint32_t dt_ms)
{
    uint32_t dt = dt_ms * (uint32_t)(g->speed_x == 2 ? 2 : 1);
    g->clock_ms += dt;

    if (g->banner_ms > dt_ms) g->banner_ms -= dt_ms;
    else g->banner_ms = 0;

    if (g->victory || g->game_over) {
        g->end_ms += dt_ms;
        step_fx(g, dt_ms);
        return;
    }

    for (int i = 0; i < PVZ_PLANT_COUNT; ++i) {
        if (g->card_cd_ms[i] > dt) g->card_cd_ms[i] -= dt;
        else g->card_cd_ms[i] = 0;
    }

    step_spawner(g, dt);
    step_plants(g, dt);
    step_bullets(g, dt);
    step_zombies(g, dt);
    step_mowers(g, dt);
    step_suns(g, dt);
    step_fx(g, dt);
}

void pvz_game_step(pvz_game_t *g, uint32_t dt_ms)
{
    /* Bound catch-up after stalls. Even at 2x the longest physics step is
     * 20 ms. Banners and end screens continue to use unscaled wall time. */
    if (!g || g->paused || !dt_ms) return;
    g->pending_ms += dt_ms > 80u ? 80u : dt_ms;
    while (g->pending_ms >= 10u) {
        g->pending_ms -= 10u;
        step_fixed(g, 10u);
    }
}

int pvz_game_count_plants(const pvz_game_t *g)
{
    int n = 0;
    for (int r = 0; r < PVZ_ROWS; ++r)
        for (int c = 0; c < PVZ_COLS; ++c)
            if (g->grid[r][c].alive) ++n;
    return n;
}

int pvz_game_count_zombies(const pvz_game_t *g)
{
    int n = 0;
    for (int i = 0; i < (int)(sizeof(g->zombies) / sizeof(g->zombies[0])); ++i) {
        if (g->zombies[i].alive &&
            g->zombies[i].state != PVZ_ZSTATE_DIE &&
            g->zombies[i].state != PVZ_ZSTATE_BOOM) {
            ++n;
        }
    }
    return n;
}

int pvz_game_progress_pct(const pvz_game_t *g)
{
    if (g->stage == PVZ_STAGE_ENDLESS) {
        return (g->wave_index * 25) % 101;
    }
    if (g->total_planned <= 0) return 0;
    int pct = (g->total_killed * 100) / g->total_planned;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}
