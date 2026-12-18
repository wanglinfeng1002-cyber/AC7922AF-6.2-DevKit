#include "fruit_ninja.h"
#include "fn_assets_ids.h"
#include "pvz_sound.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    FN_SFX_WHOOSH = 0,
    FN_SFX_SPLAT_MELON,
    FN_SFX_SPLAT_JUICY,
    FN_SFX_COMBO,
    FN_SFX_CRITICAL,
    FN_SFX_THROW,
    FN_SFX_BOMB_FUSE,
    FN_SFX_BOMB_BOOM,
    FN_SFX_MISS,
    FN_SFX_GONG
};

typedef enum {
    FN_STATE_MENU = 0,
    FN_STATE_PLAY,
    FN_STATE_PAUSED,
    FN_STATE_OVER
} fn_state_t;

typedef enum {
    FN_SPEC_NONE = 0,
    FN_SPEC_BOMB,
    FN_SPEC_FREEZE,
    FN_SPEC_FRENZY,
    FN_SPEC_DOUBLE,
    FN_SPEC_POMEGRANATE
} fn_special_t;

typedef struct {
    bool alive;
    fn_special_t spec;
    int kind;       /* 0..7 normal fruit index */
    float x, y, vx, vy;
    float radius;
    float rot_deg, vrot;
    bool rose_above;
    uint16_t pom_hits;
    uint16_t pom_cd_ms;
    uint16_t pom_life_ms;
} fn_item_t;

typedef struct {
    bool alive;
    int anim_id;
    float x, y, vx, vy;
    float rot_deg, vrot;
} fn_half_t;

typedef struct {
    bool alive;
    float x, y, vx, vy;
    uint16_t color;
    int rad;
    uint16_t age_ms, dur_ms;
} fn_drop_t;

typedef struct {
    bool alive;
    int x, y;
    uint16_t color;
    int rad;
    uint16_t age_ms;
} fn_splat_t;

typedef struct {
    bool alive;
    int x, y;
    char text[32];
    uint16_t color;
    uint16_t age_ms;
} fn_popup_t;

typedef struct {
    int x, y;
    uint16_t age_ms;
    bool valid;
} fn_trail_pt_t;

typedef struct {
    const char *title;
    const char *goal_desc;
    int duration_s;
    int target;
    int goal_kind; /* 0=score, 1=combos_3plus, 2=sliced_total, 3=starfruits */
    int bomb_rate;
    int max_miss;  /* 0 = unlimited */
    int formation_bias; /* 0=any, 1=lineup, 2=cross, 3=frenzy/bananas */
    bool spawn_pomegranate;
} fn_trial_def_t;

static const fn_trial_def_t k_trials[FN_TRIAL_COUNT] = {
    { "试炼1·三连入门", "35秒内达成 3 次三连击",   35, 3,   1,  0, 0, 1, false },
    { "试炼2·雷区刀法", "切满 25 果 · 0 炸弹误触", 40, 25,  2, 30, 0, 0, false },
    { "试炼3·横排齐射", "整齐果阵 40 秒破 55 分",  40, 55,  0,  8, 0, 1, false },
    { "试炼4·交叉风暴", "双侧斜抛 40 秒切 35 果",  40, 35,  2, 12, 0, 2, false },
    { "试炼5·香蕉狂潮", "冰冻/狂热/双倍破 90 分",  45, 90,  0, 10, 0, 3, false },
    { "试炼6·金果狙击", "35秒切 5 颗金杨桃(漏<3)", 35, 5,   3,  8, 3, 0, false },
    { "试炼7·极限爆斩", "高速雷区 45 秒破 100 分", 45, 100, 0, 22, 0, 2, true  },
    { "试炼8·忍者宗师", "60秒狂潮+石榴破 140 分",  60, 140, 0, 16, 0, 3, true  }
};

static const char *const k_blade_names[FN_BLADE_COUNT] = {
    "青霜刃", "烈焰刃", "极光冰刃", "黄金雷刃"
};
static const uint8_t k_blade_req[FN_BLADE_COUNT] = { 0, 2, 4, 6 };

static struct {
    fn_state_t state;
    fn_mode_t mode;
    int menu_tab;   /* 0=Free Play (3 modes), 1=Dojo Trials (8 levels) */
    int trial_idx;
    bool trial_won;

    int score;
    int lives_lost;
    int max_combo;
    int combos_3plus;
    int sliced_total;
    int starfruits_sliced;
    bool new_best;
    int32_t time_left_ms;
    uint32_t spawn_cd_ms;
    uint32_t frenzy_cd_ms;
    uint32_t elapsed_ms;
    uint32_t pending_ms;
    uint32_t rng;

    /* Special power-up timers */
    uint32_t freeze_ms;
    uint32_t frenzy_ms;
    uint32_t double_ms;
    bool pom_spawned;
    int next_pom_score;

    /* Combo tracking within a 145ms swipe burst */
    int combo_cnt;
    uint32_t combo_win_ms;
    int combo_x, combo_y;

    /* Visual & SFX cooldowns */
    uint32_t flash_ms;
    uint32_t whoosh_cd_ms;

    /* Touch swipe state */
    bool touching;
    int prev_x, prev_y;
    fn_trail_pt_t trail[14];
    int trail_head;

    fn_item_t  items[24];
    fn_half_t  halves[24];
    fn_drop_t  drops[48];
    fn_splat_t splats[10];
    fn_popup_t popups[8];
} g_fn;

static const uint8_t k_fruit_radii[8] = { 44, 40, 35, 34, 33, 31, 29, 36 };

static uint16_t fruit_juice_color(int kind)
{
    switch (kind) {
    case 0: return arcade_rgb565(242, 42, 54);
    case 1: return arcade_rgb565(255, 214, 36);
    case 2: return arcade_rgb565(242, 246, 248);
    case 3: return arcade_rgb565(255, 152, 22);
    case 4: return arcade_rgb565(132, 224, 58);
    case 5: return arcade_rgb565(136, 212, 52);
    case 6: return arcade_rgb565(238, 44, 62);
    default: return arcade_rgb565(255, 232, 72);
    }
}

static uint32_t fn_rng(void)
{
    g_fn.rng = g_fn.rng * 1664525u + 1013904223u;
    return g_fn.rng;
}

static int fn_rand(int lo, int hi)
{
    if (hi <= lo) return lo;
    return lo + (int)(fn_rng() % (uint32_t)(hi - lo + 1));
}

static bool in_box(int x, int y, int rx, int ry, int rw, int rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static int count_trials_cleared(void)
{
    uint8_t m = arcade_persist()->fn_trials_mask;
    int n = 0;
    for (int i = 0; i < FN_TRIAL_COUNT; ++i)
        if (m & (1u << i)) ++n;
    return n;
}

static int active_blade(void)
{
    const arcade_persist_t *ps = arcade_persist();
    int b = ps->fn_blade_style % FN_BLADE_COUNT;
    if (count_trials_cleared() < k_blade_req[b]) return 0;
    return b;
}

static uint16_t mode_best(fn_mode_t m)
{
    const arcade_persist_t *p = arcade_persist();
    if (m == FN_MODE_ZEN) return p->fn_best_zen;
    if (m == FN_MODE_ARCADE) return p->fn_best_arcade;
    return p->fn_best_classic;
}

static void record_best_if_needed(void)
{
    arcade_persist_t *p = arcade_persist();
    if (g_fn.mode == FN_MODE_TRIAL) {
        if (g_fn.trial_won && !(p->fn_trials_mask & (1u << g_fn.trial_idx))) {
            p->fn_trials_mask |= (uint8_t)(1u << g_fn.trial_idx);
            g_fn.new_best = true;
            arcade_persist_save();
        }
        return;
    }
    uint16_t *slot = (g_fn.mode == FN_MODE_ZEN) ? &p->fn_best_zen :
                     (g_fn.mode == FN_MODE_ARCADE ? &p->fn_best_arcade : &p->fn_best_classic);
    if (g_fn.score > (int)*slot) {
        *slot = (uint16_t)g_fn.score;
        g_fn.new_best = true;
        arcade_persist_save();
    }
}

static int trial_progress(void)
{
    if (g_fn.mode != FN_MODE_TRIAL) return 0;
    const fn_trial_def_t *td = &k_trials[g_fn.trial_idx];
    if (td->goal_kind == 1) return g_fn.combos_3plus;
    if (td->goal_kind == 2) return g_fn.sliced_total;
    if (td->goal_kind == 3) return g_fn.starfruits_sliced;
    return g_fn.score;
}

static void spawn_popup(int x, int y, const char *txt, uint16_t color)
{
    for (int i = 0; i < (int)(sizeof(g_fn.popups) / sizeof(g_fn.popups[0])); ++i) {
        if (!g_fn.popups[i].alive) {
            g_fn.popups[i].alive = true;
            g_fn.popups[i].x = x < 96 ? 96 : (x > PVZ_W - 96 ? PVZ_W - 96 : x);
            g_fn.popups[i].y = y < 86 ? 86 : (y > PVZ_H - 40 ? PVZ_H - 40 : y);
            snprintf(g_fn.popups[i].text, sizeof(g_fn.popups[i].text), "%s", txt);
            g_fn.popups[i].color = color;
            g_fn.popups[i].age_ms = 0;
            return;
        }
    }
}

static void spawn_splat(int x, int y, uint16_t color, int rad)
{
    int idx = 0;
    uint16_t oldest = 0;
    for (int i = 0; i < (int)(sizeof(g_fn.splats) / sizeof(g_fn.splats[0])); ++i) {
        if (!g_fn.splats[i].alive) { idx = i; break; }
        if (g_fn.splats[i].age_ms >= oldest) { oldest = g_fn.splats[i].age_ms; idx = i; }
    }
    g_fn.splats[idx] = (fn_splat_t){ .alive = true, .x = x, .y = y, .color = color, .rad = rad, .age_ms = 0 };
}

static void spawn_drops(float x, float y, uint16_t color, int count)
{
    int spawned = 0;
    for (int i = 0; i < (int)(sizeof(g_fn.drops) / sizeof(g_fn.drops[0])) && spawned < count; ++i) {
        if (!g_fn.drops[i].alive) {
            float ang = (float)fn_rand(0, 359) * 0.01745329f;
            float spd = (float)fn_rand(110, 360);
            g_fn.drops[i] = (fn_drop_t){
                .alive = true, .x = x, .y = y,
                .vx = cosf(ang) * spd, .vy = sinf(ang) * spd - 70.0f,
                .color = color, .rad = fn_rand(4, 9),
                .age_ms = 0, .dur_ms = (uint16_t)fn_rand(340, 560)
            };
            ++spawned;
        }
    }
}

static int alloc_item_slot(void)
{
    for (int i = 0; i < (int)(sizeof(g_fn.items) / sizeof(g_fn.items[0])); ++i) {
        if (!g_fn.items[i].alive) return i;
    }
    return -1;
}

static void spawn_pomegranate(void)
{
    int slot = alloc_item_slot();
    if (slot < 0) return;
    g_fn.items[slot] = (fn_item_t){
        .alive = true, .spec = FN_SPEC_POMEGRANATE, .kind = 0,
        .x = (float)fn_rand(320, PVZ_W - 320), .y = (float)(PVZ_H + 40),
        .vx = (float)fn_rand(-90, 90), .vy = -640.0f,
        .radius = 48.0f, .rot_deg = 0.0f, .vrot = 140.0f,
        .rose_above = false, .pom_hits = 0, .pom_cd_ms = 0, .pom_life_ms = 3400u
    };
    spawn_popup(PVZ_W / 2, 128, "终极石榴! 狂划连斩!", arcade_rgb565(255, 112, 112));
    pvz_sound_play_id(FN_SFX_GONG);
}

static void spawn_frenzy_burst(void)
{
    for (int side = 0; side < 2; ++side) {
        int slot = alloc_item_slot();
        if (slot < 0) break;
        int kind = (fn_rand(0, 99) < 8) ? 7 : fn_rand(0, 6);
        float sx = side == 0 ? 18.0f : (float)(PVZ_W - 18);
        float vx = side == 0 ? (float)fn_rand(360, 540) : -(float)fn_rand(360, 540);
        g_fn.items[slot] = (fn_item_t){
            .alive = true, .spec = FN_SPEC_NONE, .kind = kind,
            .x = sx, .y = (float)fn_rand(250, 390),
            .vx = vx, .vy = -(float)fn_rand(360, 490),
            .radius = (float)k_fruit_radii[kind],
            .rot_deg = (float)fn_rand(0, 359),
            .vrot = (float)fn_rand(-240, 240),
            .rose_above = true
        };
    }
}

static void spawn_wave(void)
{
    int difficulty = (int)(g_fn.elapsed_ms / 11000u);
    if (difficulty > 5) difficulty = 5;
    int max_cnt = 2 + difficulty;
    if (max_cnt > 6) max_cnt = 6;
    if (g_fn.mode == FN_MODE_ARCADE && max_cnt < 5) max_cnt = 5;

    int bomb_chance = (g_fn.mode == FN_MODE_ZEN) ? 0 :
                      (g_fn.mode == FN_MODE_ARCADE ? 16 : 12 + difficulty * 3);
    int star_chance = 7;
    int banana_chance = (g_fn.mode == FN_MODE_ARCADE) ? 20 : (g_fn.mode == FN_MODE_CLASSIC ? 9 : 0);
    int formation = fn_rand(0, 3); /* 0=spread, 1=horizontal lineup, 2=cross-side, 3=cascade */

    if (g_fn.mode == FN_MODE_TRIAL) {
        const fn_trial_def_t *td = &k_trials[g_fn.trial_idx];
        bomb_chance = td->bomb_rate;
        if (td->goal_kind == 3) star_chance = 34;
        if (td->formation_bias == 1) formation = 1;
        else if (td->formation_bias == 2) formation = 2;
        else if (td->formation_bias == 3) { banana_chance = 34; formation = fn_rand(0, 2); }
        if (max_cnt < 4) max_cnt = 4;
    }

    int count = (formation == 1) ? fn_rand(4, 5) : fn_rand(2, max_cnt);
    int bombs_this_wave = 0;
    bool banana_this_wave = false;

    for (int n = 0; n < count; ++n) {
        int slot = alloc_item_slot();
        if (slot < 0) break;

        fn_special_t spec = FN_SPEC_NONE;
        if (!banana_this_wave && g_fn.elapsed_ms > 2000u && banana_chance > 0 && fn_rand(0, 99) < banana_chance) {
            int pick = fn_rand(0, 2);
            spec = (pick == 0) ? FN_SPEC_FREEZE : (pick == 1 ? FN_SPEC_FRENZY : FN_SPEC_DOUBLE);
            banana_this_wave = true;
        } else if (bombs_this_wave < 2 && g_fn.elapsed_ms > 2200u && fn_rand(0, 99) < bomb_chance) {
            spec = FN_SPEC_BOMB;
            ++bombs_this_wave;
        }

        int kind = (spec == FN_SPEC_NONE) ? ((fn_rand(0, 99) < star_chance) ? 7 : fn_rand(0, 6)) : 0;
        float sx, sy, vx, vy;
        if (formation == 1) {
            /* Clean horizontal lineup for ultra-satisfying 4x-5x single-swipe combos! */
            int start_x = 240 + fn_rand(0, 140);
            sx = (float)(start_x + n * 165);
            if (sx > PVZ_W - 120) sx = (float)(PVZ_W - 120);
            sy = (float)(PVZ_H + 34);
            vx = (float)fn_rand(-28, 28);
            vy = -635.0f;
        } else if (formation == 2) {
            /* Dual-side cross storm */
            bool left = (n & 1) == 0;
            sx = left ? 24.0f : (float)(PVZ_W - 24);
            sy = (float)fn_rand(250, 390);
            vx = left ? (float)fn_rand(340, 520) : -(float)fn_rand(340, 520);
            vy = -(float)fn_rand(360, 480);
        } else {
            sx = (float)fn_rand(120, PVZ_W - 120);
            sy = (float)(PVZ_H + 34 + n * (formation == 3 ? 34 : 18));
            float center_bias = ((float)(PVZ_W / 2) - sx) * 0.42f;
            vx = center_bias + (float)fn_rand(-120, 120);
            vy = -(float)fn_rand(560, 690);
        }

        float rad = (spec == FN_SPEC_BOMB) ? 36.0f :
                    (spec != FN_SPEC_NONE ? 39.0f : (float)k_fruit_radii[kind]);
        g_fn.items[slot] = (fn_item_t){
            .alive = true, .spec = spec, .kind = kind,
            .x = sx, .y = sy, .vx = vx, .vy = vy,
            .radius = rad,
            .rot_deg = (float)fn_rand(0, 359),
            .vrot = (float)fn_rand(-220, 220),
            .rose_above = (formation == 2)
        };
    }
    pvz_sound_play_id(bombs_this_wave ? FN_SFX_BOMB_FUSE : FN_SFX_THROW);
}

static void start_common(fn_mode_t mode, int trial_idx)
{
    uint32_t seed = g_fn.rng ? g_fn.rng : 0x464E2026u;
    int saved_tab = g_fn.menu_tab;
    memset(&g_fn, 0, sizeof(g_fn));
    g_fn.rng = seed ^ (uint32_t)((mode * 9973) + (trial_idx * 3571) + 53);
    g_fn.state = FN_STATE_PLAY;
    g_fn.mode = mode;
    g_fn.menu_tab = saved_tab;
    g_fn.trial_idx = trial_idx;
    if (mode == FN_MODE_TRIAL) {
        g_fn.time_left_ms = k_trials[trial_idx].duration_s * 1000;
    } else {
        g_fn.time_left_ms = (mode == FN_MODE_ZEN) ? 90000 : (mode == FN_MODE_ARCADE ? 60000 : 0);
    }
    g_fn.next_pom_score = 55;
    g_fn.spawn_cd_ms = 600u;
    pvz_sound_set_bgm(0);
    pvz_sound_set_ducked(false);
    pvz_sound_play_id(FN_SFX_GONG);
    arcade_mark_full_redraw();
}

void fn_start_mode(fn_mode_t mode)
{
    if (mode == FN_MODE_TRIAL) {
        fn_start_trial(g_fn.trial_idx);
        return;
    }
    g_fn.menu_tab = 0;
    start_common(mode, 0);
}

void fn_start_trial(int trial_idx)
{
    if (trial_idx < 0 || trial_idx >= FN_TRIAL_COUNT) trial_idx = 0;
    g_fn.menu_tab = 1;
    start_common(FN_MODE_TRIAL, trial_idx);
}

void fn_enter(void)
{
    memset(&g_fn, 0, sizeof(g_fn));
    g_fn.rng = 0x464E2026u;
    g_fn.state = FN_STATE_MENU;
    pvz_sound_set_bgm(0);
    pvz_sound_set_ducked(true);
    arcade_mark_full_redraw();
}

void fn_leave(void)
{
    memset(&g_fn, 0, sizeof(g_fn));
}

bool fn_is_static_idle(void)
{
    return g_fn.state == FN_STATE_MENU || g_fn.state == FN_STATE_PAUSED || g_fn.state == FN_STATE_OVER;
}

int fn_get_score(void) { return g_fn.score; }

int fn_get_active_count(void)
{
    int n = 0;
    for (int i = 0; i < (int)(sizeof(g_fn.items) / sizeof(g_fn.items[0])); ++i)
        if (g_fn.items[i].alive) ++n;
    return n;
}

static bool seg_circle_hit(float ax, float ay, float bx, float by, float cx, float cy, float r)
{
    float abx = bx - ax, aby = by - ay;
    float acx = cx - ax, acy = cy - ay;
    float ab2 = abx * abx + aby * aby;
    float t = ab2 > 1e-3f ? (acx * abx + acy * aby) / ab2 : 0.0f;
    if (t < 0.0f) t = 0.0f;
    else if (t > 1.0f) t = 1.0f;
    float px = ax + abx * t - cx;
    float py = ay + aby * t - cy;
    return (px * px + py * py) <= r * r;
}

static void finish_run(bool won_trial)
{
    g_fn.trial_won = won_trial;
    record_best_if_needed();
    g_fn.state = FN_STATE_OVER;
    pvz_sound_play_id(FN_SFX_GONG);
    pvz_sound_set_ducked(true);
    arcade_mark_full_redraw();
}

static void check_trial_win(void)
{
    if (g_fn.mode != FN_MODE_TRIAL) return;
    if (trial_progress() >= k_trials[g_fn.trial_idx].target) {
        finish_run(true);
    }
}

static void flush_combo(void)
{
    if (g_fn.combo_cnt >= 3) {
        int mult = g_fn.double_ms > 0u ? 2 : 1;
        int bonus = g_fn.combo_cnt * mult;
        g_fn.score += bonus;
        ++g_fn.combos_3plus;
        if (g_fn.combo_cnt > g_fn.max_combo) g_fn.max_combo = g_fn.combo_cnt;
        char txt[32];
        snprintf(txt, sizeof(txt), "%d 连击 +%d!", g_fn.combo_cnt, bonus);
        spawn_popup(g_fn.combo_x, g_fn.combo_y - 16, txt, arcade_rgb565(255, 232, 64));
        pvz_sound_play_id(FN_SFX_COMBO);
        check_trial_win();
    }
    g_fn.combo_cnt = 0;
    g_fn.combo_win_ms = 0;
}

static void slice_segment(int x0, int y0, int x1, int y1)
{
    float dx = (float)(x1 - x0), dy = (float)(y1 - y0);
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist > 28.0f && g_fn.whoosh_cd_ms == 0u) {
        pvz_sound_play_id(FN_SFX_WHOOSH);
        g_fn.whoosh_cd_ms = 170u;
    }

    int mult = g_fn.double_ms > 0u ? 2 : 1;
    for (int i = 0; i < (int)(sizeof(g_fn.items) / sizeof(g_fn.items[0])); ++i) {
        fn_item_t *it = &g_fn.items[i];
        if (!it->alive) continue;
        if (!seg_circle_hit((float)x0, (float)y0, (float)x1, (float)y1, it->x, it->y, it->radius + 11.0f)) continue;

        if (it->spec == FN_SPEC_POMEGRANATE) {
            if (it->pom_cd_ms > 0u) continue;
            it->pom_cd_ms = 65u;
            ++it->pom_hits;
            it->vy = -120.0f;
            it->vx *= 0.65f;
            g_fn.score += 2 * mult;
            ++g_fn.sliced_total;
            spawn_drops(it->x, it->y, arcade_rgb565(232, 24, 48), 9);
            spawn_splat((int)it->x + fn_rand(-20, 20), (int)it->y + fn_rand(-20, 20), arcade_rgb565(212, 24, 46), 24);
            char ptxt[32];
            snprintf(ptxt, sizeof(ptxt), "石榴连斩 ×%u!", (unsigned)it->pom_hits);
            spawn_popup((int)it->x, (int)it->y - 24, ptxt, arcade_rgb565(255, 118, 118));
            pvz_sound_play_id(FN_SFX_CRITICAL);
            check_trial_win();
            continue;
        }

        it->alive = false;
        if (it->spec == FN_SPEC_BOMB) {
            g_fn.flash_ms = 420u;
            pvz_sound_play_id(FN_SFX_BOMB_BOOM);
            spawn_drops(it->x, it->y, arcade_rgb565(255, 148, 36), 16);
            if (g_fn.mode == FN_MODE_ARCADE) {
                g_fn.score = g_fn.score > 10 ? g_fn.score - 10 : 0;
                g_fn.freeze_ms = g_fn.frenzy_ms = g_fn.double_ms = 0;
                spawn_popup((int)it->x, (int)it->y, "炸弹 -10!", arcade_rgb565(255, 86, 72));
            } else {
                finish_run(false);
                return;
            }
            continue;
        }

        if (it->spec == FN_SPEC_FREEZE) {
            g_fn.freeze_ms = 5000u;
            g_fn.score += 3 * mult;
            spawn_drops(it->x, it->y, arcade_rgb565(120, 232, 255), 14);
            spawn_popup((int)it->x, (int)it->y - 12, "寒冰减速 5s!", arcade_rgb565(124, 236, 255));
            pvz_sound_play_id(FN_SFX_CRITICAL);
            check_trial_win();
            continue;
        }
        if (it->spec == FN_SPEC_FRENZY) {
            g_fn.frenzy_ms = 5000u;
            g_fn.frenzy_cd_ms = 120u;
            g_fn.score += 3 * mult;
            spawn_drops(it->x, it->y, arcade_rgb565(255, 198, 42), 14);
            spawn_popup((int)it->x, (int)it->y - 12, "狂热果潮 5s!", arcade_rgb565(255, 192, 54));
            pvz_sound_play_id(FN_SFX_COMBO);
            check_trial_win();
            continue;
        }
        if (it->spec == FN_SPEC_DOUBLE) {
            g_fn.double_ms = 6000u;
            g_fn.score += 4 * mult;
            spawn_drops(it->x, it->y, arcade_rgb565(204, 120, 255), 14);
            spawn_popup((int)it->x, (int)it->y - 12, "双倍得分 2X!", arcade_rgb565(222, 152, 255));
            pvz_sound_play_id(FN_SFX_COMBO);
            check_trial_win();
            continue;
        }

        /* Normal fruit sliced */
        int pts = (it->kind == 7) ? 5 : 1;
        bool crit = (it->kind != 7 && fn_rand(0, 99) < 7);
        if (crit) pts += 10;
        pts *= mult;
        g_fn.score += pts;
        ++g_fn.sliced_total;
        if (it->kind == 7) ++g_fn.starfruits_sliced;

        uint16_t jcol = fruit_juice_color(it->kind);
        spawn_splat((int)it->x, (int)it->y, jcol, (int)(it->radius * 0.85f));
        spawn_drops(it->x, it->y, jcol, 10);

        int base_anim = it->kind * 3;
        for (int side = 0; side < 2; ++side) {
            for (int h = 0; h < (int)(sizeof(g_fn.halves) / sizeof(g_fn.halves[0])); ++h) {
                if (!g_fn.halves[h].alive) {
                    float sgn = side == 0 ? -1.0f : 1.0f;
                    g_fn.halves[h] = (fn_half_t){
                        .alive = true, .anim_id = base_anim + 1 + side,
                        .x = it->x + sgn * 8.0f, .y = it->y,
                        .vx = it->vx + sgn * (float)fn_rand(95, 165),
                        .vy = it->vy - (float)fn_rand(35, 95),
                        .rot_deg = it->rot_deg,
                        .vrot = sgn * (float)fn_rand(190, 310)
                    };
                    break;
                }
            }
        }

        if (crit) {
            spawn_popup((int)it->x, (int)it->y - 12, mult > 1 ? "暴击 +20!" : "暴击 +10!", arcade_rgb565(96, 232, 255));
            pvz_sound_play_id(FN_SFX_CRITICAL);
        } else if (it->kind == 7) {
            spawn_popup((int)it->x, (int)it->y - 12, mult > 1 ? "金杨桃 +10!" : "金杨桃 +5!", arcade_rgb565(255, 236, 72));
            pvz_sound_play_id(FN_SFX_CRITICAL);
        } else {
            pvz_sound_play_id(it->kind <= 2 ? FN_SFX_SPLAT_MELON : FN_SFX_SPLAT_JUICY);
        }

        ++g_fn.combo_cnt;
        g_fn.combo_win_ms = 145u;
        g_fn.combo_x = (int)it->x;
        g_fn.combo_y = (int)it->y;
        check_trial_win();
        if (g_fn.state != FN_STATE_PLAY) return;
    }
}

static void fn_step_fixed(uint32_t dt_ms)
{
    bool frozen = (g_fn.freeze_ms > 0u);
    float time_scale = frozen ? 0.42f : 1.0f;
    float dt = (float)dt_ms * 0.001f * time_scale;

    g_fn.elapsed_ms += dt_ms;
    if (g_fn.whoosh_cd_ms > dt_ms) g_fn.whoosh_cd_ms -= dt_ms; else g_fn.whoosh_cd_ms = 0;
    if (g_fn.flash_ms > dt_ms) g_fn.flash_ms -= dt_ms; else g_fn.flash_ms = 0;
    if (g_fn.freeze_ms > dt_ms) g_fn.freeze_ms -= dt_ms; else g_fn.freeze_ms = 0;
    if (g_fn.frenzy_ms > dt_ms) g_fn.frenzy_ms -= dt_ms; else g_fn.frenzy_ms = 0;
    if (g_fn.double_ms > dt_ms) g_fn.double_ms -= dt_ms; else g_fn.double_ms = 0;

    if (g_fn.combo_win_ms > 0u) {
        if (g_fn.combo_win_ms > dt_ms) g_fn.combo_win_ms -= dt_ms;
        else flush_combo();
        if (g_fn.state != FN_STATE_PLAY) return;
    }

    /* Countdown timer (paused during Freeze banana!) */
    if (g_fn.mode == FN_MODE_ZEN || g_fn.mode == FN_MODE_ARCADE || g_fn.mode == FN_MODE_TRIAL) {
        if (!frozen) g_fn.time_left_ms -= (int32_t)dt_ms;
        if (!g_fn.pom_spawned && g_fn.time_left_ms <= 5500 &&
            (g_fn.mode == FN_MODE_ARCADE || (g_fn.mode == FN_MODE_TRIAL && k_trials[g_fn.trial_idx].spawn_pomegranate))) {
            g_fn.pom_spawned = true;
            spawn_pomegranate();
        }
        if (g_fn.time_left_ms <= 0) {
            g_fn.time_left_ms = 0;
            flush_combo();
            if (g_fn.state == FN_STATE_PLAY) {
                bool won = (g_fn.mode == FN_MODE_TRIAL) && (trial_progress() >= k_trials[g_fn.trial_idx].target);
                finish_run(won);
            }
            return;
        }
    } else if (g_fn.mode == FN_MODE_CLASSIC && g_fn.score >= g_fn.next_pom_score) {
        g_fn.next_pom_score += 65;
        spawn_pomegranate();
    }

    /* Age blade trail */
    for (int i = 0; i < (int)(sizeof(g_fn.trail) / sizeof(g_fn.trail[0])); ++i) {
        if (!g_fn.trail[i].valid) continue;
        g_fn.trail[i].age_ms = (uint16_t)(g_fn.trail[i].age_ms + dt_ms);
        if (g_fn.trail[i].age_ms >= 180u) g_fn.trail[i].valid = false;
    }

    /* Frenzy side waterfalls */
    if (g_fn.frenzy_ms > 0u) {
        if (g_fn.frenzy_cd_ms > dt_ms) g_fn.frenzy_cd_ms -= dt_ms;
        else {
            spawn_frenzy_burst();
            g_fn.frenzy_cd_ms = 270u;
        }
    }

    /* Regular wave spawns */
    if (g_fn.spawn_cd_ms > dt_ms) {
        g_fn.spawn_cd_ms -= dt_ms;
    } else {
        spawn_wave();
        uint32_t base = (g_fn.mode == FN_MODE_ARCADE || g_fn.mode == FN_MODE_TRIAL) ? 1420u : 2050u;
        uint32_t speed_up = g_fn.elapsed_ms / 180u;
        if (speed_up > 720u) speed_up = 720u;
        g_fn.spawn_cd_ms = base - speed_up + (uint32_t)fn_rand(0, 380);
    }

    const float gravity = 640.0f;
    int max_miss = (g_fn.mode == FN_MODE_CLASSIC) ? 3 :
                   (g_fn.mode == FN_MODE_TRIAL ? k_trials[g_fn.trial_idx].max_miss : 0);

    for (int i = 0; i < (int)(sizeof(g_fn.items) / sizeof(g_fn.items[0])); ++i) {
        fn_item_t *it = &g_fn.items[i];
        if (!it->alive) continue;
        float idt = (it->spec == FN_SPEC_POMEGRANATE) ? ((float)dt_ms * 0.00055f) : dt;
        it->x += it->vx * idt;
        it->y += it->vy * idt;
        it->vy += gravity * idt;
        it->rot_deg += it->vrot * idt;
        if (it->spec == FN_SPEC_POMEGRANATE) {
            if (it->pom_cd_ms > dt_ms) it->pom_cd_ms -= (uint16_t)dt_ms; else it->pom_cd_ms = 0;
            if (it->pom_life_ms > dt_ms) it->pom_life_ms -= (uint16_t)dt_ms;
            else {
                it->alive = false;
                if (it->pom_hits > 0u) {
                    int bonus = (int)it->pom_hits * (g_fn.double_ms > 0u ? 4 : 2);
                    g_fn.score += bonus;
                    char btxt[32];
                    snprintf(btxt, sizeof(btxt), "石榴爆裂 +%d!", bonus);
                    spawn_popup((int)it->x, (int)it->y, btxt, arcade_rgb565(255, 224, 72));
                    spawn_drops(it->x, it->y, arcade_rgb565(242, 32, 54), 18);
                    pvz_sound_play_id(FN_SFX_BOMB_BOOM);
                    check_trial_win();
                }
                continue;
            }
        }
        if (it->y < (float)(PVZ_H - 36)) it->rose_above = true;
        if (it->x < 36.0f && it->vx < 0.0f) it->vx = -it->vx * 0.7f;
        if (it->x > (float)(PVZ_W - 36) && it->vx > 0.0f) it->vx = -it->vx * 0.7f;
        if (it->y > (float)(PVZ_H + 72) && it->vy > 0.0f) {
            it->alive = false;
            if (it->spec == FN_SPEC_NONE && it->rose_above && max_miss > 0) {
                ++g_fn.lives_lost;
                pvz_sound_play_id(FN_SFX_MISS);
                spawn_popup((int)it->x, PVZ_H - 42, "漏切 ✕", arcade_rgb565(255, 84, 72));
                if (g_fn.lives_lost >= max_miss) {
                    flush_combo();
                    if (g_fn.state == FN_STATE_PLAY) finish_run(false);
                    return;
                }
            }
        }
    }

    for (int i = 0; i < (int)(sizeof(g_fn.halves) / sizeof(g_fn.halves[0])); ++i) {
        fn_half_t *h = &g_fn.halves[i];
        if (!h->alive) continue;
        h->x += h->vx * dt;
        h->y += h->vy * dt;
        h->vy += (gravity + 160.0f) * dt;
        h->rot_deg += h->vrot * dt;
        if (h->y > (float)(PVZ_H + 80)) h->alive = false;
    }

    for (int i = 0; i < (int)(sizeof(g_fn.drops) / sizeof(g_fn.drops[0])); ++i) {
        fn_drop_t *dr = &g_fn.drops[i];
        if (!dr->alive) continue;
        dr->x += dr->vx * dt;
        dr->y += dr->vy * dt;
        dr->vy += 520.0f * dt;
        dr->age_ms = (uint16_t)(dr->age_ms + dt_ms);
        if (dr->age_ms >= dr->dur_ms) dr->alive = false;
    }

    for (int i = 0; i < (int)(sizeof(g_fn.splats) / sizeof(g_fn.splats[0])); ++i) {
        if (!g_fn.splats[i].alive) continue;
        g_fn.splats[i].age_ms = (uint16_t)(g_fn.splats[i].age_ms + dt_ms);
        if (g_fn.splats[i].age_ms >= 3600u) g_fn.splats[i].alive = false;
    }

    for (int i = 0; i < (int)(sizeof(g_fn.popups) / sizeof(g_fn.popups[0])); ++i) {
        if (!g_fn.popups[i].alive) continue;
        g_fn.popups[i].age_ms = (uint16_t)(g_fn.popups[i].age_ms + dt_ms);
        if (g_fn.popups[i].age_ms >= 820u) g_fn.popups[i].alive = false;
    }
}

void fn_step(uint32_t dt_ms)
{
    if (g_fn.state != FN_STATE_PLAY || !dt_ms) return;
    g_fn.pending_ms += dt_ms > 60u ? 60u : dt_ms;
    while (g_fn.pending_ms >= 10u) {
        g_fn.pending_ms -= 10u;
        fn_step_fixed(10u);
        if (g_fn.state != FN_STATE_PLAY) break;
    }
}

static int angle_to_idx(float deg, int n)
{
    int a = ((int)deg) % 360;
    if (a < 0) a += 360;
    return (a * n / 360) % n;
}

static void draw_pill_btn(int x, int y, int w, int h, const char *label, uint16_t bg, uint16_t border, bool track)
{
    arcade_fill_round_rect(x, y, w, h, 12, bg, 232);
    arcade_draw_round_rect_border(x, y, w, h, 12, 2, border, 225);
    arcade_draw_text(1, x, y + (h - 20) / 2, label,
                     arcade_rgb565(255, 250, 236), arcade_rgb565(24, 14, 8), true, w);
    if (track) arcade_record_dirty(x, y, x + w, y + h);
}

static void blade_colors(int style, uint16_t *outer_c, uint16_t *core_c)
{
    switch (style) {
    case 1: *outer_c = arcade_rgb565(255, 88, 28);   *core_c = arcade_rgb565(255, 246, 178); break;
    case 2: *outer_c = arcade_rgb565(142, 118, 255); *core_c = arcade_rgb565(228, 252, 255); break;
    case 3: *outer_c = arcade_rgb565(255, 206, 36);  *core_c = arcade_rgb565(255, 255, 230); break;
    default: *outer_c = arcade_rgb565(92, 224, 255); *core_c = arcade_rgb565(255, 255, 252); break;
    }
}

static void render_menu_full(void)
{
    memcpy(arcade_frame(), arcade_bg(), (size_t)PVZ_W * (size_t)PVZ_H * sizeof(uint16_t));
    arcade_fill_rect(0, 0, PVZ_W, PVZ_H, arcade_rgb565(12, 6, 4), 78);

#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
    draw_pill_btn(24, 18, 142, 42, "‹ 返回大厅", arcade_rgb565(78, 46, 28), arcade_rgb565(214, 162, 92), false);
#endif
    draw_pill_btn(1134, 18, 122, 42, pvz_sound_is_muted() ? "静音:关" : "音效:开",
                  arcade_rgb565(78, 46, 28), arcade_rgb565(214, 162, 92), false);

    arcade_blit_frame(FN_ANIM_STRAWBERRY_WHOLE, 1, 502, 31, 255, false);
    arcade_blit_frame(FN_ANIM_STRAWBERRY_WHOLE, 5, 778, 31, 255, false);
    arcade_draw_text(2, 0, 18, "水 果 忍 者", arcade_rgb565(255, 230, 118), arcade_rgb565(42, 16, 6), true, PVZ_W);

    /* Mode Tabs + Unlockable Blade Switcher */
    int cleared = count_trials_cleared();
    int bstyle = active_blade();
    uint16_t bo, bc;
    blade_colors(bstyle, &bo, &bc);

    char tab1_txt[32], blade_txt[40];
    snprintf(tab1_txt, sizeof(tab1_txt), "道场试炼 (%d/%d)", cleared, FN_TRIAL_COUNT);
    snprintf(blade_txt, sizeof(blade_txt), "刀刃: %s ›", k_blade_names[bstyle]);

    /* Tab 0: Free Play */
    arcade_fill_round_rect(318, 62, 186, 36, 11,
                           g_fn.menu_tab == 0 ? arcade_rgb565(198, 92, 26) : arcade_rgb565(68, 38, 22), 238);
    arcade_draw_round_rect_border(318, 62, 186, 36, 11, 2,
                                  g_fn.menu_tab == 0 ? arcade_rgb565(255, 232, 128) : arcade_rgb565(168, 122, 74), 230);
    arcade_draw_text(0, 318, 72, "自由模式 (3)", arcade_rgb565(255, 248, 226), arcade_rgb565(26, 12, 4), true, 186);

    /* Tab 1: Dojo Trials */
    arcade_fill_round_rect(522, 62, 206, 36, 11,
                           g_fn.menu_tab == 1 ? arcade_rgb565(198, 92, 26) : arcade_rgb565(68, 38, 22), 238);
    arcade_draw_round_rect_border(522, 62, 206, 36, 11, 2,
                                  g_fn.menu_tab == 1 ? arcade_rgb565(255, 232, 128) : arcade_rgb565(168, 122, 74), 230);
    arcade_draw_text(0, 522, 72, tab1_txt, arcade_rgb565(255, 248, 226), arcade_rgb565(26, 12, 4), true, 206);

    /* Blade Selector Pill */
    arcade_fill_round_rect(746, 62, 214, 36, 11, arcade_rgb565(46, 34, 28), 238);
    arcade_draw_round_rect_border(746, 62, 214, 36, 11, 2, bo, 235);
    arcade_draw_text(0, 746, 72, blade_txt, bc, arcade_rgb565(18, 10, 6), true, 214);

    if (g_fn.menu_tab == 0) {
        static const char *const k_names[3] = { "经典模式", "禅 模 式", "街机模式" };
        static const char *const k_desc[3]  = { "3次漏切 · 特效香蕉+石榴连斩", "90秒纯享切果 · 零炸弹", "60秒三大香蕉狂潮+终极石榴" };
        const int icon_anim[3] = { FN_ANIM_WATERMELON_WHOLE, FN_ANIM_APPLE_WHOLE, FN_ANIM_POMEGRANATE };
        const uint16_t ring_col[3] = {
            arcade_rgb565(238, 74, 62),
            arcade_rgb565(104, 212, 86),
            arcade_rgb565(255, 198, 48)
        };
        for (int i = 0; i < 3; ++i) {
            int bx = 94 + i * 380;
            int by = 122, bw = 332, bh = 286;
            arcade_fill_round_rect(bx + 4, by + 6, bw, bh, 22, arcade_rgb565(8, 4, 2), 140);
            arcade_fill_round_rect(bx, by, bw, bh, 22, arcade_rgb565(58, 32, 18), 236);
            arcade_draw_round_rect_border(bx, by, bw, bh, 22, 3, ring_col[i], 230);

            arcade_fill_ellipse(bx + bw / 2, by + 88, 58, 58, ring_col[i], 64, false);
            arcade_blit_frame(icon_anim[i], i * 2, bx + bw / 2, by + 88, 255, false);

            arcade_draw_text(2, bx, by + 158, k_names[i], arcade_rgb565(255, 246, 218), arcade_rgb565(26, 12, 4), true, bw);
            arcade_draw_text(0, bx, by + 196, k_desc[i], arcade_rgb565(222, 196, 162), arcade_rgb565(20, 10, 4), true, bw);

            char best[32];
            uint16_t b = mode_best((fn_mode_t)i);
            snprintf(best, sizeof(best), b ? "最高纪录 %u 分" : "点击开始切果", (unsigned)b);
            arcade_fill_round_rect(bx + 28, by + 234, bw - 56, 32, 10, arcade_rgb565(34, 18, 10), 220);
            arcade_draw_text_raw(0, bx + 28, by + 241, best, ring_col[i], true, bw - 56);
        }
    } else {
        uint8_t mask = arcade_persist()->fn_trials_mask;
        const int trial_icons[FN_TRIAL_COUNT] = {
            FN_ANIM_WATERMELON_WHOLE, FN_ANIM_BOMB, FN_ANIM_ORANGE_WHOLE, FN_ANIM_STRAWBERRY_WHOLE,
            FN_ANIM_BANANA_FREEZE, FN_ANIM_STARFRUIT_WHOLE, FN_ANIM_BANANA_FRENZY, FN_ANIM_POMEGRANATE
        };
        for (int i = 0; i < FN_TRIAL_COUNT; ++i) {
            int col = i % 4, row = i / 4;
            int bx = 52 + col * 298;
            int by = 114 + row * 162;
            int bw = 278, bh = 144;
            bool done = (mask & (1u << i)) != 0;
            uint16_t bdr = done ? arcade_rgb565(118, 236, 124) : arcade_rgb565(234, 178, 86);
            arcade_fill_round_rect(bx + 3, by + 5, bw, bh, 16, arcade_rgb565(8, 4, 2), 135);
            arcade_fill_round_rect(bx, by, bw, bh, 16, done ? arcade_rgb565(38, 66, 36) : arcade_rgb565(64, 36, 20), 238);
            arcade_draw_round_rect_border(bx, by, bw, bh, 16, 2, bdr, 230);

            arcade_draw_text(1, bx + 14, by + 16, k_trials[i].title,
                             arcade_rgb565(255, 246, 212), arcade_rgb565(24, 10, 4), false, 0);
            arcade_draw_text_raw(0, bx + 14, by + 48, k_trials[i].goal_desc,
                                 arcade_rgb565(228, 206, 176), false, 0);
            arcade_blit_frame(trial_icons[i], 1, bx + bw - 54, by + 84, 255, false);

            arcade_fill_round_rect(bx + 14, by + 100, 144, 28, 8, arcade_rgb565(30, 18, 10), 220);
            arcade_draw_text_raw(0, bx + 14, by + 106, done ? "★ 已通关" : "点击挑战 ›",
                                 bdr, true, 144);
        }
    }
    arcade_record_flush_y(0, PVZ_H);
}

static void render_modal_overlay(void)
{
    uint16_t *fb = arcade_frame();
    for (size_t i = 0; i < (size_t)PVZ_W * (size_t)PVZ_H; ++i) {
        uint16_t d = fb[i];
        fb[i] = (uint16_t)(((d & 0xE79Cu) >> 2) + ((d & 0xC718u) >> 3));
    }
    int cx = PVZ_W / 2, cy = PVZ_H / 2;
    int pw = 440, ph = 290;
    int px = cx - pw / 2, py = cy - ph / 2;
    arcade_fill_round_rect(px, py, pw, ph, 20, arcade_rgb565(64, 36, 20), 245);
    arcade_draw_round_rect_border(px, py, pw, ph, 20, 3, arcade_rgb565(238, 186, 86), 235);

    if (g_fn.state == FN_STATE_PAUSED) {
        arcade_draw_text(2, px, py + 20, "已 暂 停", arcade_rgb565(255, 236, 132), arcade_rgb565(24, 10, 4), true, pw);
        draw_pill_btn(cx - 120, py + 72,  240, 40, "继续切果", arcade_rgb565(56, 138, 52), arcade_rgb565(152, 246, 128), false);
        draw_pill_btn(cx - 120, py + 120, 240, 40, "重新开始", arcade_rgb565(142, 86, 34), arcade_rgb565(244, 194, 96), false);
        draw_pill_btn(cx - 120, py + 168, 240, 40, "选择模式", arcade_rgb565(88, 66, 122), arcade_rgb565(198, 174, 242), false);
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        draw_pill_btn(cx - 120, py + 216, 240, 40, "返回游戏大厅", arcade_rgb565(112, 46, 38), arcade_rgb565(232, 122, 108), false);
#endif
    } else {
        const char *title = (g_fn.mode == FN_MODE_TRIAL)
                            ? (g_fn.trial_won ? "试 炼 通 关 ！" : "挑 战 未 达 标")
                            : (g_fn.new_best ? "新 纪 录 ！" : "本 局 结 束");
        arcade_draw_text(2, px, py + 22, title,
                         g_fn.trial_won ? arcade_rgb565(132, 255, 136) : arcade_rgb565(255, 224, 92),
                         arcade_rgb565(32, 12, 4), true, pw);
        char line1[64], line2[64];
        if (g_fn.mode == FN_MODE_TRIAL) {
            snprintf(line1, sizeof(line1), "%s · 进度 %d / %d",
                     k_trials[g_fn.trial_idx].title, trial_progress(), k_trials[g_fn.trial_idx].target);
            snprintf(line2, sizeof(line2), "得分 %d · 已通 %d/%d 关试炼", g_fn.score, count_trials_cleared(), FN_TRIAL_COUNT);
        } else {
            snprintf(line1, sizeof(line1), "得分 %d  ·  最高 %u", g_fn.score, (unsigned)mode_best(g_fn.mode));
            snprintf(line2, sizeof(line2), "共切碎 %d 个水果 · 最大 %d 连击", g_fn.sliced_total, g_fn.max_combo);
        }
        arcade_draw_text(1, px, py + 76, line1, arcade_rgb565(255, 248, 224), arcade_rgb565(24, 12, 4), true, pw);
        arcade_draw_text(0, px, py + 112, line2, arcade_rgb565(228, 206, 174), arcade_rgb565(24, 12, 4), true, pw);
        const char *btn1 = (g_fn.mode == FN_MODE_TRIAL && g_fn.trial_won && g_fn.trial_idx + 1 < FN_TRIAL_COUNT)
                           ? "下一试炼" : "再来一局";
        draw_pill_btn(cx - 146, py + 164, 136, 44, btn1, arcade_rgb565(56, 138, 52), arcade_rgb565(152, 246, 128), false);
        draw_pill_btn(cx + 10,  py + 164, 136, 44, "选择模式", arcade_rgb565(142, 86, 34), arcade_rgb565(244, 194, 96), false);
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        draw_pill_btn(cx - 110, py + 220, 220, 42, "返回游戏大厅", arcade_rgb565(108, 44, 38), arcade_rgb565(232, 122, 108), false);
#endif
    }
    arcade_record_flush_y(0, PVZ_H);
}

uint32_t fn_hud_hash(void)
{
    uint32_t h = 2166136261u;
    h = (h ^ (uint32_t)g_fn.score) * 16777619u;
    h = (h ^ (uint32_t)mode_best(g_fn.mode)) * 16777619u;
    h = (h ^ (uint32_t)(g_fn.mode * 16 + g_fn.trial_idx)) * 16777619u;
    h = (h ^ (uint32_t)g_fn.lives_lost) * 16777619u;
    h = (h ^ (uint32_t)trial_progress()) * 16777619u;
    int sec = (g_fn.time_left_ms + 999) / 1000;
    h = (h ^ (uint32_t)sec) * 16777619u;
    uint32_t buffs = (g_fn.freeze_ms ? 1u : 0u) | (g_fn.frenzy_ms ? 2u : 0u) | (g_fn.double_ms ? 4u : 0u);
    h = (h ^ buffs) * 16777619u;
    return h;
}

void fn_render_hud(void)
{
    char sbuf[64];
    snprintf(sbuf, sizeof(sbuf), "%d", g_fn.score);
    arcade_draw_text(2, 24, 12, sbuf, arcade_rgb565(255, 224, 68), arcade_rgb565(34, 16, 4), false, 0);
    if (g_fn.mode == FN_MODE_TRIAL) {
        snprintf(sbuf, sizeof(sbuf), "%s · %d/%d",
                 k_trials[g_fn.trial_idx].title, trial_progress(), k_trials[g_fn.trial_idx].target);
        arcade_draw_text(0, 24, 44, sbuf, arcade_rgb565(172, 246, 152), arcade_rgb565(24, 12, 4), false, 0);
    } else {
        snprintf(sbuf, sizeof(sbuf), "最高 %u", (unsigned)mode_best(g_fn.mode));
        arcade_draw_text(0, 26, 44, sbuf, arcade_rgb565(242, 214, 152), arcade_rgb565(24, 12, 4), false, 0);
    }

    /* Active special banana badges */
    int bx = 250;
    if (g_fn.freeze_ms > 0u) {
        arcade_fill_round_rect(bx, 16, 86, 30, 9, arcade_rgb565(32, 118, 168), 232);
        arcade_draw_text_raw(0, bx, 23, "寒冰减速", arcade_rgb565(212, 248, 255), true, 86);
        bx += 94;
    }
    if (g_fn.frenzy_ms > 0u) {
        arcade_fill_round_rect(bx, 16, 86, 30, 9, arcade_rgb565(198, 72, 24), 232);
        arcade_draw_text_raw(0, bx, 23, "狂热果潮", arcade_rgb565(255, 242, 172), true, 86);
        bx += 94;
    }
    if (g_fn.double_ms > 0u) {
        arcade_fill_round_rect(bx, 16, 78, 30, 9, arcade_rgb565(126, 42, 178), 232);
        arcade_draw_text_raw(0, bx, 23, "双倍 2X", arcade_rgb565(255, 232, 255), true, 78);
    }

    if (g_fn.mode == FN_MODE_CLASSIC || (g_fn.mode == FN_MODE_TRIAL && k_trials[g_fn.trial_idx].max_miss > 0)) {
        for (int c = 0; c < 3; ++c) {
            int lx = 1018 + c * 36, ly = 32;
            uint16_t col = (c < g_fn.lives_lost) ? arcade_rgb565(255, 58, 48) : arcade_rgb565(120, 96, 74);
            arcade_draw_line_thick(lx - 10, ly - 10, lx + 10, ly + 10, 3, col, 240, false);
            arcade_draw_line_thick(lx + 10, ly - 10, lx - 10, ly + 10, 3, col, 240, false);
        }
    }
    if (g_fn.mode != FN_MODE_CLASSIC) {
        int sec = (g_fn.time_left_ms + 999) / 1000;
        snprintf(sbuf, sizeof(sbuf), "%d:%02d", sec / 60, sec % 60);
        uint16_t tcol = g_fn.freeze_ms ? arcade_rgb565(124, 236, 255) :
                        (sec <= 10 ? arcade_rgb565(255, 92, 72) : arcade_rgb565(255, 244, 196));
        arcade_draw_text(2, 560, 14, sbuf, tcol, arcade_rgb565(28, 12, 4), true, 160);
    }

    draw_pill_btn(1152, 14, 108, 38, "暂停", arcade_rgb565(78, 44, 24), arcade_rgb565(222, 168, 92), false);
}

void fn_render(bool need_full)
{
    if (g_fn.state == FN_STATE_MENU) {
        if (need_full) render_menu_full();
        return;
    }

    /* Subtle icy border indicator during Freeze banana */
    if (g_fn.freeze_ms > 0u) {
        arcade_draw_rect_border(0, 70, PVZ_W, PVZ_H - 70, 4, arcade_rgb565(118, 228, 255), 180);
        arcade_record_dirty(0, 70, PVZ_W, 75);
        arcade_record_dirty(0, PVZ_H - 5, PVZ_W, PVZ_H);
        arcade_record_dirty(0, 70, 5, PVZ_H);
        arcade_record_dirty(PVZ_W - 5, 70, PVZ_W, PVZ_H);
    }

    /* 1. Juice splats */
    for (int i = 0; i < (int)(sizeof(g_fn.splats) / sizeof(g_fn.splats[0])); ++i) {
        const fn_splat_t *sp = &g_fn.splats[i];
        if (!sp->alive) continue;
        uint8_t al = (uint8_t)(120u - (sp->age_ms * 110u) / 3600u);
        arcade_fill_ellipse(sp->x, sp->y, sp->rad, (sp->rad * 3) / 4, sp->color, al, true);
        arcade_fill_ellipse(sp->x + sp->rad / 2, sp->y - sp->rad / 3, sp->rad / 3, sp->rad / 3, sp->color, al, true);
    }

    /* 2. Sliced halves */
    for (int i = 0; i < (int)(sizeof(g_fn.halves) / sizeof(g_fn.halves[0])); ++i) {
        const fn_half_t *h = &g_fn.halves[i];
        if (!h->alive) continue;
        arcade_blit_frame(h->anim_id, angle_to_idx(h->rot_deg, 8), (int)h->x, (int)h->y, 255, true);
    }

    /* 3. Whole fruits, special bananas, pomegranate, bombs */
    for (int i = 0; i < (int)(sizeof(g_fn.items) / sizeof(g_fn.items[0])); ++i) {
        const fn_item_t *it = &g_fn.items[i];
        if (!it->alive) continue;
        if (it->spec == FN_SPEC_BOMB) {
            arcade_blit_frame(FN_ANIM_BOMB, angle_to_idx(it->rot_deg, 8), (int)it->x, (int)it->y, 255, true);
        } else if (it->spec == FN_SPEC_FREEZE) {
            arcade_blit_frame(FN_ANIM_BANANA_FREEZE, angle_to_idx(it->rot_deg, 8), (int)it->x, (int)it->y, 255, true);
        } else if (it->spec == FN_SPEC_FRENZY) {
            arcade_blit_frame(FN_ANIM_BANANA_FRENZY, angle_to_idx(it->rot_deg, 8), (int)it->x, (int)it->y, 255, true);
        } else if (it->spec == FN_SPEC_DOUBLE) {
            arcade_blit_frame(FN_ANIM_BANANA_DOUBLE, angle_to_idx(it->rot_deg, 8), (int)it->x, (int)it->y, 255, true);
        } else if (it->spec == FN_SPEC_POMEGRANATE) {
            arcade_blit_frame(FN_ANIM_POMEGRANATE, angle_to_idx(it->rot_deg, 8), (int)it->x, (int)it->y, 255, true);
        } else {
            arcade_blit_frame(it->kind * 3, angle_to_idx(it->rot_deg, 12), (int)it->x, (int)it->y, 255, true);
        }
    }

    /* 4. Juice droplets */
    for (int i = 0; i < (int)(sizeof(g_fn.drops) / sizeof(g_fn.drops[0])); ++i) {
        const fn_drop_t *dr = &g_fn.drops[i];
        if (!dr->alive) continue;
        uint8_t al = (uint8_t)(240u - (dr->age_ms * 220u) / (dr->dur_ms ? dr->dur_ms : 1u));
        arcade_fill_ellipse((int)dr->x, (int)dr->y, dr->rad, dr->rad, dr->color, al, true);
    }

    /* 5. Two-pass katana ribbon using selected unlockable blade theme */
    uint16_t b_outer, b_core;
    blade_colors(active_blade(), &b_outer, &b_core);
    int n_tr = (int)(sizeof(g_fn.trail) / sizeof(g_fn.trail[0]));
    for (int pass = 0; pass < 2; ++pass) {
        for (int k = 0; k < n_tr - 1; ++k) {
            int i0 = (g_fn.trail_head - 1 - k + n_tr * 4) % n_tr;
            int i1 = (g_fn.trail_head - 2 - k + n_tr * 4) % n_tr;
            if (!g_fn.trail[i0].valid || !g_fn.trail[i1].valid) continue;
            if (abs(g_fn.trail[i0].x - g_fn.trail[i1].x) + abs(g_fn.trail[i0].y - g_fn.trail[i1].y) > 260) continue;
            int core_r = 7 - (k * 6) / (n_tr - 1);
            if (core_r < 1) core_r = 1;
            if (pass == 0) {
                uint8_t glow_a = (uint8_t)(132 - k * 9);
                arcade_draw_line_thick(g_fn.trail[i0].x, g_fn.trail[i0].y, g_fn.trail[i1].x, g_fn.trail[i1].y,
                                       core_r + 3, b_outer, glow_a, true);
            } else {
                uint8_t core_a = (k < 6) ? 255 : (uint8_t)(255 - (k - 5) * 28);
                arcade_draw_line_thick(g_fn.trail[i0].x, g_fn.trail[i0].y, g_fn.trail[i1].x, g_fn.trail[i1].y,
                                       core_r, b_core, core_a, false);
            }
        }
    }

    /* 6. Popups */
    for (int i = 0; i < (int)(sizeof(g_fn.popups) / sizeof(g_fn.popups[0])); ++i) {
        const fn_popup_t *po = &g_fn.popups[i];
        if (!po->alive) continue;
        int py = po->y - (int)(po->age_ms / 18u);
        arcade_draw_text(2, po->x - 120, py, po->text, po->color, arcade_rgb565(28, 12, 4), true, 240);
        arcade_record_dirty(po->x - 124, py - 4, po->x + 124, py + 34);
    }

    /* 7. Bomb flash + modal overlays */
    if (g_fn.flash_ms > 0u) {
        uint8_t fal = (uint8_t)((g_fn.flash_ms * 180u) / 420u);
        arcade_fill_rect(0, 0, PVZ_W, PVZ_H, arcade_rgb565(255, 240, 210), fal);
        arcade_record_dirty(0, 0, PVZ_W, PVZ_H);
    }

    if (g_fn.state == FN_STATE_PAUSED || g_fn.state == FN_STATE_OVER) {
        fn_render_hud();
        render_modal_overlay();
    }
}

void fn_pointer_down(int x, int y)
{
    if (g_fn.state == FN_STATE_MENU) {
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        if (in_box(x, y, 18, 12, 156, 54)) {
            arcade_switch_app(ARCADE_APP_HUB);
            return;
        }
#endif
        if (in_box(x, y, 1126, 12, 138, 54)) {
            arcade_toggle_mute();
            arcade_mark_full_redraw();
            return;
        }
        if (in_box(x, y, 314, 58, 194, 44)) {
            g_fn.menu_tab = 0;
            pvz_sound_play_id(FN_SFX_WHOOSH);
            arcade_mark_full_redraw();
            return;
        }
        if (in_box(x, y, 518, 58, 214, 44)) {
            g_fn.menu_tab = 1;
            pvz_sound_play_id(FN_SFX_WHOOSH);
            arcade_mark_full_redraw();
            return;
        }
        if (in_box(x, y, 742, 58, 222, 44)) {
            int cleared = count_trials_cleared();
            arcade_persist_t *ps = arcade_persist();
            int cur = active_blade();
            for (int step = 1; step <= FN_BLADE_COUNT; ++step) {
                int cand = (cur + step) % FN_BLADE_COUNT;
                if (cleared >= k_blade_req[cand]) {
                    ps->fn_blade_style = (uint8_t)cand;
                    arcade_persist_save();
                    pvz_sound_play_id(FN_SFX_CRITICAL);
                    arcade_mark_full_redraw();
                    break;
                }
            }
            return;
        }
        if (g_fn.menu_tab == 0) {
            for (int i = 0; i < 3; ++i) {
                int bx = 94 + i * 380;
                if (in_box(x, y, bx, 122, 332, 286)) {
                    fn_start_mode((fn_mode_t)i);
                    return;
                }
            }
        } else {
            for (int i = 0; i < FN_TRIAL_COUNT; ++i) {
                int bx = 52 + (i % 4) * 298;
                int by = 114 + (i / 4) * 162;
                if (in_box(x, y, bx, by, 278, 144)) {
                    fn_start_trial(i);
                    return;
                }
            }
        }
        return;
    }

    int cx = PVZ_W / 2, py = PVZ_H / 2 - 145;
    if (g_fn.state == FN_STATE_PAUSED) {
        if (in_box(x, y, cx - 120, py + 72, 240, 40)) {
            g_fn.state = FN_STATE_PLAY;
            pvz_sound_set_ducked(false);
            arcade_mark_full_redraw();
        } else if (in_box(x, y, cx - 120, py + 120, 240, 40)) {
            if (g_fn.mode == FN_MODE_TRIAL) fn_start_trial(g_fn.trial_idx);
            else fn_start_mode(g_fn.mode);
        } else if (in_box(x, y, cx - 120, py + 168, 240, 40)) {
            g_fn.state = FN_STATE_MENU;
            arcade_mark_full_redraw();
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        } else if (in_box(x, y, cx - 120, py + 216, 240, 40)) {
            arcade_switch_app(ARCADE_APP_HUB);
#endif
        }
        return;
    }

    if (g_fn.state == FN_STATE_OVER) {
        if (in_box(x, y, cx - 146, py + 164, 136, 44)) {
            if (g_fn.mode == FN_MODE_TRIAL) {
                int next = (g_fn.trial_won && g_fn.trial_idx + 1 < FN_TRIAL_COUNT) ? g_fn.trial_idx + 1 : g_fn.trial_idx;
                fn_start_trial(next);
            } else {
                fn_start_mode(g_fn.mode);
            }
        } else if (in_box(x, y, cx + 10, py + 164, 136, 44)) {
            g_fn.state = FN_STATE_MENU;
            arcade_mark_full_redraw();
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        } else if (in_box(x, y, cx - 110, py + 220, 220, 42)) {
            arcade_switch_app(ARCADE_APP_HUB);
#endif
        }
        return;
    }

    if (in_box(x, y, 1146, 8, 122, 50)) {
        g_fn.state = FN_STATE_PAUSED;
        pvz_sound_set_ducked(true);
        arcade_mark_full_redraw();
        return;
    }

    g_fn.touching = true;
    g_fn.prev_x = x;
    g_fn.prev_y = y;
    g_fn.trail[g_fn.trail_head] = (fn_trail_pt_t){ .x = x, .y = y, .age_ms = 0, .valid = true };
    g_fn.trail_head = (g_fn.trail_head + 1) % (int)(sizeof(g_fn.trail) / sizeof(g_fn.trail[0]));
}

void fn_pointer_move(int x, int y)
{
    if (g_fn.state != FN_STATE_PLAY || !g_fn.touching) return;
    slice_segment(g_fn.prev_x, g_fn.prev_y, x, y);
    g_fn.prev_x = x;
    g_fn.prev_y = y;
    g_fn.trail[g_fn.trail_head] = (fn_trail_pt_t){ .x = x, .y = y, .age_ms = 0, .valid = true };
    g_fn.trail_head = (g_fn.trail_head + 1) % (int)(sizeof(g_fn.trail) / sizeof(g_fn.trail[0]));
}

void fn_pointer_up(int x, int y)
{
    (void)x;
    (void)y;
    g_fn.touching = false;
}

void fn_pointer_cancel(void)
{
    g_fn.touching = false;
}
