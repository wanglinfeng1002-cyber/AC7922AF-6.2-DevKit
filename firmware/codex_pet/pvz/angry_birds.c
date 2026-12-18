#include "angry_birds.h"
#include "ab_assets_ids.h"
#include "pvz_sound.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    AB_LEVEL_COUNT = 18,
    AB_CHAPTER_COUNT = 3,
    AB_CHAPTER_LEVELS = 6,
    AB_GROUND_Y = 364,
    AB_SLING_X = 196,
    AB_SLING_Y = 276,
    AB_MAX_PULL = 86,
    AB_MAX_BLOCKS = 48,
    AB_MAX_PIGS = 10,
    AB_MAX_PROJS = 6,
    AB_MAX_DEBRIS = 48,
    AB_MAX_POOFS = 14,
    AB_MAX_TRAIL = 26
};

enum {
    AB_SFX_STRETCH = 0,
    AB_SFX_LAUNCH,
    AB_SFX_CHIRP,
    AB_SFX_SKILL,
    AB_SFX_WOOD_HIT,
    AB_SFX_WOOD_BREAK,
    AB_SFX_ICE_BREAK,
    AB_SFX_STONE_HIT,
    AB_SFX_PIG_OINK,
    AB_SFX_PIG_POP,
    AB_SFX_WIN,
    AB_SFX_LOSE
};

typedef enum {
    AB_STATE_MENU = 0,
    AB_STATE_PLAY,
    AB_STATE_PAUSED,
    AB_STATE_WIN,
    AB_STATE_LOSE
} ab_state_t;

typedef enum { AB_MAT_WOOD = 0, AB_MAT_ICE = 1, AB_MAT_STONE = 2, AB_MAT_TNT = 3, AB_MAT_BEDROCK = 4 } ab_mat_t;
typedef enum { AB_BIRD_RED = 0, AB_BIRD_YELLOW, AB_BIRD_BLUE, AB_BIRD_BLACK, AB_BIRD_WHITE, AB_BIRD_EGG } ab_bird_kind_t;
typedef enum { AB_PIG_SMALL = 0, AB_PIG_HELMET = 1, AB_PIG_KING = 2 } ab_pig_kind_t;

typedef struct {
    bool alive;
    ab_mat_t mat;
    float x, y;     /* center */
    float w, h;
    float vx, vy;
    float angle, omega;
    int hp, max_hp;
    bool awake;
} ab_block_t;

typedef struct {
    bool alive;
    ab_pig_kind_t kind;
    float x, y, r;
    float vx, vy;
    int hp, max_hp;
    bool awake;
} ab_pig_t;

typedef struct {
    bool alive;
    ab_bird_kind_t kind;
    float x, y, r;
    float vx, vy;
    bool skill_used;
    bool impacted;
    uint32_t age_ms;
    uint32_t impact_ms;
} ab_proj_t;

typedef struct {
    bool alive;
    float x, y, vx, vy;
    uint16_t color;
    int sz;
    uint16_t age_ms, dur_ms;
} ab_debris_t;

typedef struct {
    bool alive;
    bool warm;
    int x, y;
    uint16_t age_ms, dur_ms;
} ab_poof_t;

typedef struct {
    bool alive;
    int x, y;
    char text[24];
    uint16_t color;
    uint16_t age_ms;
} ab_pop_t;

static struct {
    ab_state_t state;
    int chapter;
    int level;
    int score;
    int stars_earned;
    int unused_bonus;

    ab_bird_kind_t queue[6];
    int queue_total;
    int queue_idx;      /* index of bird currently on slingshot */
    bool loaded;        /* bird sitting on slingshot ready to pull */
    bool pulling;
    float pull_x, pull_y;
    uint32_t settle_ms;
    uint32_t trail_tick_ms;
    uint32_t pending_ms;
    uint32_t rng;

    ab_block_t  blocks[AB_MAX_BLOCKS];
    ab_pig_t    pigs[AB_MAX_PIGS];
    ab_proj_t   projs[AB_MAX_PROJS];
    ab_debris_t debris[AB_MAX_DEBRIS];
    ab_poof_t   poofs[AB_MAX_POOFS];
    ab_pop_t    pops[8];

    int trail_x[AB_MAX_TRAIL];
    int trail_y[AB_MAX_TRAIL];
    int trail_cnt;
} g_ab;

static const char *const k_ab_chapters[AB_CHAPTER_COUNT] = {
    "1 绿野初袭",
    "2 爆破工坊",
    "3 猪王要塞"
};

static const char *const k_ab_titles[AB_LEVEL_COUNT] = {
    "1-1 初试弹弓",
    "1-2 冰霜玻璃屋",
    "1-3 双层木堡",
    "1-4 巨石要塞",
    "1-5 猪王行宫",
    "1-6 终极双塔",
    "2-1 TNT 初体验",
    "2-2 连环炸药阵",
    "2-3 冰库引爆点",
    "2-4 悬桥塌方",
    "2-5 双翼弹药库",
    "2-6 爆破大本营",
    "3-1 岩台狙击",
    "3-2 地堡空投",
    "3-3 悬崖双堡",
    "3-4 穿甲破壁",
    "3-5 天空栈道",
    "3-6 猪王终极堡"
};

static const char *bird_skill_hint(ab_bird_kind_t k)
{
    switch (k) {
    case AB_BIRD_YELLOW: return "黄鸟·点击加速";
    case AB_BIRD_BLUE:   return "蓝鸟·点击三分身";
    case AB_BIRD_BLACK:  return "黑鸟·点击引爆";
    case AB_BIRD_WHITE:  return "白鸟·点击空投蛋";
    default:             return "红鸟·强力撞击";
    }
}

static uint32_t ab_rng(void)
{
    g_ab.rng = g_ab.rng * 1664525u + 1013904223u;
    return g_ab.rng;
}

static int ab_rand(int lo, int hi)
{
    if (hi <= lo) return lo;
    return lo + (int)(ab_rng() % (uint32_t)(hi - lo + 1));
}

static bool in_box(int x, int y, int rx, int ry, int rw, int rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static float bird_radius(ab_bird_kind_t k)
{
    if (k == AB_BIRD_BLUE) return 13.0f;
    if (k == AB_BIRD_EGG) return 13.0f;
    if (k == AB_BIRD_BLACK) return 20.0f;
    return 17.0f;
}

static int bird_anim(ab_bird_kind_t k)
{
    switch (k) {
    case AB_BIRD_RED:    return AB_ANIM_BIRD_RED;
    case AB_BIRD_YELLOW: return AB_ANIM_BIRD_YELLOW;
    case AB_BIRD_BLUE:   return AB_ANIM_BIRD_BLUE;
    case AB_BIRD_BLACK:  return AB_ANIM_BIRD_BLACK;
    case AB_BIRD_WHITE:  return AB_ANIM_BIRD_WHITE;
    default:             return AB_ANIM_EGG;
    }
}

static uint16_t mat_color(ab_mat_t m, bool damaged)
{
    if (m == AB_MAT_ICE)     return damaged ? arcade_rgb565(132, 212, 246) : arcade_rgb565(166, 232, 255);
    if (m == AB_MAT_STONE)   return damaged ? arcade_rgb565(108, 114, 124) : arcade_rgb565(142, 148, 158);
    if (m == AB_MAT_TNT)     return arcade_rgb565(220, 44, 34);
    if (m == AB_MAT_BEDROCK) return arcade_rgb565(74, 80, 90);
    return damaged ? arcade_rgb565(162, 102, 46) : arcade_rgb565(198, 132, 62);
}

static uint16_t mat_border(ab_mat_t m)
{
    if (m == AB_MAT_ICE)     return arcade_rgb565(74, 162, 212);
    if (m == AB_MAT_STONE)   return arcade_rgb565(64, 68, 76);
    if (m == AB_MAT_TNT)     return arcade_rgb565(104, 18, 12);
    if (m == AB_MAT_BEDROCK) return arcade_rgb565(38, 42, 48);
    return arcade_rgb565(102, 58, 22);
}

static void spawn_poof(int x, int y, bool warm, uint16_t dur_ms)
{
    for (int i = 0; i < AB_MAX_POOFS; ++i) {
        if (!g_ab.poofs[i].alive) {
            g_ab.poofs[i] = (ab_poof_t){ .alive = true, .warm = warm, .x = x, .y = y, .age_ms = 0, .dur_ms = dur_ms };
            return;
        }
    }
}

static void spawn_pop(int x, int y, const char *txt, uint16_t col)
{
    for (int i = 0; i < (int)(sizeof(g_ab.pops) / sizeof(g_ab.pops[0])); ++i) {
        if (!g_ab.pops[i].alive) {
            g_ab.pops[i].alive = true;
            g_ab.pops[i].x = x < 80 ? 80 : (x > PVZ_W - 80 ? PVZ_W - 80 : x);
            g_ab.pops[i].y = y < 60 ? 60 : (y > AB_GROUND_Y - 20 ? AB_GROUND_Y - 20 : y);
            snprintf(g_ab.pops[i].text, sizeof(g_ab.pops[i].text), "%s", txt);
            g_ab.pops[i].color = col;
            g_ab.pops[i].age_ms = 0;
            return;
        }
    }
}

static void spawn_debris(float x, float y, uint16_t col, int count)
{
    int n = 0;
    for (int i = 0; i < AB_MAX_DEBRIS && n < count; ++i) {
        if (!g_ab.debris[i].alive) {
            float ang = (float)ab_rand(0, 359) * 0.01745329f;
            float spd = (float)ab_rand(80, 290);
            g_ab.debris[i] = (ab_debris_t){
                .alive = true, .x = x, .y = y,
                .vx = cosf(ang) * spd, .vy = sinf(ang) * spd - 90.0f,
                .color = col, .sz = ab_rand(4, 8),
                .age_ms = 0, .dur_ms = (uint16_t)ab_rand(360, 620)
            };
            ++n;
        }
    }
}

static void add_block(ab_mat_t mat, float cx, float bottom_y, float w, float h)
{
    for (int i = 0; i < AB_MAX_BLOCKS; ++i) {
        if (!g_ab.blocks[i].alive) {
            int hp = (mat == AB_MAT_TNT) ? 22 :
                     (mat == AB_MAT_ICE ? 48 :
                     (mat == AB_MAT_WOOD ? 96 :
                     (mat == AB_MAT_BEDROCK ? 99999 : 195)));
            g_ab.blocks[i] = (ab_block_t){
                .alive = true, .mat = mat,
                .x = cx, .y = bottom_y - h * 0.5f, .w = w, .h = h,
                .hp = hp, .max_hp = hp, .awake = false
            };
            return;
        }
    }
}

static void add_tnt(float cx, float bottom_y)
{
    add_block(AB_MAT_TNT, cx, bottom_y, 34, 34);
}

static void add_pig(ab_pig_kind_t kind, float cx, float bottom_y)
{
    for (int i = 0; i < AB_MAX_PIGS; ++i) {
        if (!g_ab.pigs[i].alive) {
            float r = (kind == AB_PIG_KING) ? 24.0f : (kind == AB_PIG_HELMET ? 19.0f : 16.0f);
            int hp = (kind == AB_PIG_KING) ? 140 : (kind == AB_PIG_HELMET ? 92 : 46);
            g_ab.pigs[i] = (ab_pig_t){
                .alive = true, .kind = kind,
                .x = cx, .y = bottom_y - r, .r = r,
                .hp = hp, .max_hp = hp, .awake = false
            };
            return;
        }
    }
}

static void build_level(int lvl)
{
    float g = (float)AB_GROUND_Y;
    if (lvl == 0) {
        /* 1-1: Classic twin wooden huts */
        g_ab.queue[0] = AB_BIRD_RED; g_ab.queue[1] = AB_BIRD_YELLOW; g_ab.queue[2] = AB_BIRD_RED;
        g_ab.queue_total = 3;
        add_block(AB_MAT_WOOD, 810, g, 18, 86);
        add_block(AB_MAT_WOOD, 920, g, 18, 86);
        add_block(AB_MAT_WOOD, 865, g - 86, 136, 16);
        add_pig(AB_PIG_SMALL, 865, g);
        add_block(AB_MAT_WOOD, 825, g - 102, 16, 68);
        add_block(AB_MAT_WOOD, 905, g - 102, 16, 68);
        add_block(AB_MAT_WOOD, 865, g - 170, 108, 16);
        add_pig(AB_PIG_SMALL, 865, g - 102);
        add_block(AB_MAT_ICE,  1020, g, 18, 72);
        add_block(AB_MAT_ICE,  1100, g, 18, 72);
        add_block(AB_MAT_WOOD, 1060, g - 72, 108, 16);
        add_pig(AB_PIG_SMALL,  1060, g);
    } else if (lvl == 1) {
        /* 1-2: Ice-glass house (Blue bird shines!) */
        g_ab.queue[0] = AB_BIRD_BLUE; g_ab.queue[1] = AB_BIRD_YELLOW; g_ab.queue[2] = AB_BIRD_RED;
        g_ab.queue_total = 3;
        add_block(AB_MAT_ICE, 790, g, 16, 84);
        add_block(AB_MAT_ICE, 880, g, 16, 84);
        add_block(AB_MAT_ICE, 970, g, 16, 84);
        add_block(AB_MAT_ICE, 1060, g, 16, 84);
        add_block(AB_MAT_ICE, 835, g - 84, 114, 15);
        add_block(AB_MAT_ICE, 1015, g - 84, 114, 15);
        add_block(AB_MAT_WOOD, 925, g - 99, 130, 16);
        add_pig(AB_PIG_SMALL, 835, g);
        add_pig(AB_PIG_SMALL, 1015, g);
        add_block(AB_MAT_ICE, 885, g - 115, 15, 72);
        add_block(AB_MAT_ICE, 965, g - 115, 15, 72);
        add_block(AB_MAT_ICE, 925, g - 187, 106, 15);
        add_pig(AB_PIG_HELMET, 925, g - 115);
    } else if (lvl == 2) {
        /* 1-3: Double-decker wood + stone foundation */
        g_ab.queue[0] = AB_BIRD_YELLOW; g_ab.queue[1] = AB_BIRD_BLUE; g_ab.queue[2] = AB_BIRD_BLACK; g_ab.queue[3] = AB_BIRD_RED;
        g_ab.queue_total = 4;
        add_block(AB_MAT_STONE, 780, g, 24, 88);
        add_block(AB_MAT_WOOD,  890, g, 18, 88);
        add_block(AB_MAT_WOOD,  1000, g, 18, 88);
        add_block(AB_MAT_STONE, 1110, g, 24, 88);
        add_block(AB_MAT_WOOD,  835, g - 88, 136, 16);
        add_block(AB_MAT_WOOD,  945, g - 88, 132, 16);
        add_block(AB_MAT_WOOD,  1055, g - 88, 136, 16);
        add_pig(AB_PIG_SMALL, 835, g);
        add_pig(AB_PIG_HELMET, 945, g);
        add_pig(AB_PIG_SMALL, 1055, g);
        add_block(AB_MAT_ICE,  860, g - 104, 16, 76);
        add_block(AB_MAT_ICE,  1030, g - 104, 16, 76);
        add_block(AB_MAT_WOOD, 945, g - 180, 196, 16);
        add_pig(AB_PIG_HELMET, 945, g - 104);
    } else if (lvl == 3) {
        /* 1-4: Stone fortress (Black & White birds!) */
        g_ab.queue[0] = AB_BIRD_BLACK; g_ab.queue[1] = AB_BIRD_WHITE; g_ab.queue[2] = AB_BIRD_YELLOW; g_ab.queue[3] = AB_BIRD_RED;
        g_ab.queue_total = 4;
        add_block(AB_MAT_STONE, 790, g, 26, 94);
        add_block(AB_MAT_STONE, 900, g, 26, 94);
        add_block(AB_MAT_STONE, 845, g - 94, 144, 18);
        add_pig(AB_PIG_HELMET, 845, g);
        add_block(AB_MAT_STONE, 990, g, 26, 94);
        add_block(AB_MAT_STONE, 1110, g, 26, 94);
        add_block(AB_MAT_STONE, 1050, g - 94, 154, 18);
        add_pig(AB_PIG_HELMET, 1050, g);
        add_block(AB_MAT_WOOD, 920, g - 112, 18, 76);
        add_block(AB_MAT_WOOD, 1020, g - 112, 18, 76);
        add_block(AB_MAT_ICE,  970, g - 188, 130, 16);
        add_pig(AB_PIG_SMALL, 970, g - 112);
    } else if (lvl == 4) {
        /* 1-5: King Pig Citadel */
        g_ab.queue[0] = AB_BIRD_BLUE; g_ab.queue[1] = AB_BIRD_YELLOW; g_ab.queue[2] = AB_BIRD_WHITE;
        g_ab.queue[3] = AB_BIRD_BLACK; g_ab.queue[4] = AB_BIRD_RED;
        g_ab.queue_total = 5;
        add_block(AB_MAT_STONE, 780, g, 24, 96);
        add_block(AB_MAT_WOOD,  880, g, 18, 96);
        add_block(AB_MAT_WOOD,  1020, g, 18, 96);
        add_block(AB_MAT_STONE, 1120, g, 24, 96);
        add_block(AB_MAT_WOOD,  830, g - 96, 128, 16);
        add_block(AB_MAT_STONE, 950, g - 96, 164, 18);
        add_block(AB_MAT_WOOD,  1070, g - 96, 128, 16);
        add_pig(AB_PIG_SMALL, 830, g);
        add_pig(AB_PIG_KING,  950, g);
        add_pig(AB_PIG_SMALL, 1070, g);
        add_block(AB_MAT_ICE,  890, g - 114, 16, 78);
        add_block(AB_MAT_ICE,  1010, g - 114, 16, 78);
        add_block(AB_MAT_WOOD, 950, g - 192, 148, 16);
        add_pig(AB_PIG_HELMET, 950, g - 114);
    } else if (lvl == 5) {
        /* 1-6: Twin Towers Ultimate */
        g_ab.queue[0] = AB_BIRD_WHITE; g_ab.queue[1] = AB_BIRD_BLACK; g_ab.queue[2] = AB_BIRD_BLUE;
        g_ab.queue[3] = AB_BIRD_YELLOW; g_ab.queue[4] = AB_BIRD_BLACK;
        g_ab.queue_total = 5;
        /* Left tower */
        add_block(AB_MAT_STONE, 740, g, 22, 90);
        add_block(AB_MAT_WOOD,  840, g, 18, 90);
        add_block(AB_MAT_WOOD,  790, g - 90, 128, 16);
        add_pig(AB_PIG_HELMET, 790, g);
        add_block(AB_MAT_ICE,  755, g - 106, 16, 72);
        add_block(AB_MAT_ICE,  825, g - 106, 16, 72);
        add_block(AB_MAT_WOOD, 790, g - 178, 98, 16);
        add_pig(AB_PIG_SMALL, 790, g - 106);
        /* Right King tower */
        add_block(AB_MAT_STONE, 960, g, 24, 96);
        add_block(AB_MAT_STONE, 1110, g, 24, 96);
        add_block(AB_MAT_STONE, 1035, g - 96, 180, 18);
        add_pig(AB_PIG_KING, 1035, g);
        add_block(AB_MAT_WOOD, 980, g - 114, 18, 78);
        add_block(AB_MAT_WOOD, 1090, g - 114, 18, 78);
        add_block(AB_MAT_ICE,  1035, g - 192, 138, 16);
        add_pig(AB_PIG_HELMET, 1035, g - 114);
        add_pig(AB_PIG_SMALL, 900, g);
    } else if (lvl == 6) {
        /* 2-1: TNT Intro — one smart shot blows the whole hut! */
        g_ab.queue[0] = AB_BIRD_RED; g_ab.queue[1] = AB_BIRD_YELLOW; g_ab.queue[2] = AB_BIRD_BLUE;
        g_ab.queue_total = 3;
        add_block(AB_MAT_WOOD, 810, g, 18, 86);
        add_block(AB_MAT_WOOD, 960, g, 18, 86);
        add_block(AB_MAT_WOOD, 885, g - 86, 178, 16);
        add_tnt(885, g);
        add_pig(AB_PIG_SMALL, 845, g);
        add_pig(AB_PIG_SMALL, 925, g);
        add_block(AB_MAT_ICE, 835, g - 102, 16, 70);
        add_block(AB_MAT_ICE, 935, g - 102, 16, 70);
        add_block(AB_MAT_WOOD, 885, g - 172, 126, 16);
        add_pig(AB_PIG_HELMET, 885, g - 102);
        add_block(AB_MAT_WOOD, 1055, g, 18, 74);
        add_block(AB_MAT_WOOD, 1135, g, 18, 74);
        add_block(AB_MAT_WOOD, 1095, g - 74, 104, 16);
        add_pig(AB_PIG_SMALL, 1095, g);
    } else if (lvl == 7) {
        /* 2-2: Chain Reaction TNT Array */
        g_ab.queue[0] = AB_BIRD_YELLOW; g_ab.queue[1] = AB_BIRD_BLUE; g_ab.queue[2] = AB_BIRD_RED;
        g_ab.queue_total = 3;
        add_block(AB_MAT_WOOD, 740, g, 18, 80);
        add_block(AB_MAT_WOOD, 830, g, 18, 80);
        add_block(AB_MAT_WOOD, 785, g - 80, 112, 15);
        add_tnt(785, g);
        add_pig(AB_PIG_SMALL, 785, g - 95);
        add_block(AB_MAT_STONE, 895, g, 20, 86);
        add_block(AB_MAT_STONE, 985, g, 20, 86);
        add_block(AB_MAT_WOOD,  940, g - 86, 118, 16);
        add_tnt(940, g);
        add_pig(AB_PIG_HELMET, 940, g - 102);
        add_block(AB_MAT_WOOD, 1045, g, 18, 80);
        add_block(AB_MAT_WOOD, 1135, g, 18, 80);
        add_block(AB_MAT_WOOD, 1090, g - 80, 112, 15);
        add_tnt(1090, g);
        add_pig(AB_PIG_HELMET, 1090, g - 95);
        add_pig(AB_PIG_SMALL, 862, g);
        add_pig(AB_PIG_SMALL, 1015, g);
    } else if (lvl == 8) {
        /* 2-3: Frozen TNT Vault (Blue bird splits right into glass + TNT!) */
        g_ab.queue[0] = AB_BIRD_BLUE; g_ab.queue[1] = AB_BIRD_BLUE; g_ab.queue[2] = AB_BIRD_YELLOW; g_ab.queue[3] = AB_BIRD_BLACK;
        g_ab.queue_total = 4;
        add_block(AB_MAT_ICE, 760, g, 16, 92);
        add_block(AB_MAT_ICE, 870, g, 16, 92);
        add_block(AB_MAT_ICE, 980, g, 16, 92);
        add_block(AB_MAT_ICE, 1090, g, 16, 92);
        add_block(AB_MAT_ICE, 815, g - 92, 132, 15);
        add_block(AB_MAT_ICE, 925, g - 92, 128, 15);
        add_block(AB_MAT_ICE, 1035, g - 92, 132, 15);
        add_tnt(815, g);
        add_pig(AB_PIG_HELMET, 925, g);
        add_tnt(1035, g);
        add_block(AB_MAT_ICE, 830, g - 107, 16, 74);
        add_block(AB_MAT_ICE, 1020, g - 107, 16, 74);
        add_block(AB_MAT_WOOD, 925, g - 181, 214, 16);
        add_pig(AB_PIG_SMALL, 870, g - 107);
        add_pig(AB_PIG_SMALL, 980, g - 107);
        add_pig(AB_PIG_HELMET, 925, g - 197);
    } else if (lvl == 9) {
        /* 2-4: Collapsing Bridge over TNT Pit */
        g_ab.queue[0] = AB_BIRD_WHITE; g_ab.queue[1] = AB_BIRD_YELLOW; g_ab.queue[2] = AB_BIRD_BLACK; g_ab.queue[3] = AB_BIRD_RED;
        g_ab.queue_total = 4;
        add_block(AB_MAT_BEDROCK, 745, g, 64, 72);
        add_block(AB_MAT_BEDROCK, 1115, g, 64, 72);
        add_block(AB_MAT_WOOD, 840, g - 72, 154, 16);
        add_block(AB_MAT_WOOD, 1020, g - 72, 154, 16);
        add_block(AB_MAT_WOOD, 930, g, 18, 72);
        add_tnt(850, g);
        add_tnt(1010, g);
        add_pig(AB_PIG_SMALL, 895, g);
        add_pig(AB_PIG_SMALL, 965, g);
        add_block(AB_MAT_WOOD, 815, g - 88, 16, 70);
        add_block(AB_MAT_WOOD, 915, g - 88, 16, 70);
        add_block(AB_MAT_WOOD, 865, g - 158, 124, 15);
        add_pig(AB_PIG_HELMET, 865, g - 88);
        add_block(AB_MAT_ICE, 955, g - 88, 16, 70);
        add_block(AB_MAT_ICE, 1055, g - 88, 16, 70);
        add_block(AB_MAT_WOOD, 1005, g - 158, 124, 15);
        add_pig(AB_PIG_HELMET, 1005, g - 88);
    } else if (lvl == 10) {
        /* 2-5: Twin Munitions Depot */
        g_ab.queue[0] = AB_BIRD_BLACK; g_ab.queue[1] = AB_BIRD_WHITE; g_ab.queue[2] = AB_BIRD_YELLOW; g_ab.queue[3] = AB_BIRD_BLUE;
        g_ab.queue_total = 4;
        add_block(AB_MAT_STONE, 750, g, 24, 96);
        add_block(AB_MAT_STONE, 880, g, 24, 96);
        add_block(AB_MAT_STONE, 815, g - 96, 158, 18);
        add_tnt(785, g);
        add_pig(AB_PIG_HELMET, 840, g);
        add_block(AB_MAT_WOOD, 775, g - 114, 16, 68);
        add_block(AB_MAT_WOOD, 855, g - 114, 16, 68);
        add_block(AB_MAT_ICE,  815, g - 182, 104, 15);
        add_pig(AB_PIG_SMALL, 815, g - 114);
        add_block(AB_MAT_STONE, 980, g, 24, 96);
        add_block(AB_MAT_STONE, 1130, g, 24, 96);
        add_block(AB_MAT_STONE, 1055, g - 96, 180, 18);
        add_tnt(1020, g);
        add_pig(AB_PIG_KING, 1078, g);
        add_block(AB_MAT_WOOD, 1005, g - 114, 18, 74);
        add_block(AB_MAT_WOOD, 1105, g - 114, 18, 74);
        add_block(AB_MAT_WOOD, 1055, g - 188, 126, 16);
        add_tnt(1055, g - 114);
    } else if (lvl == 11) {
        /* 2-6: Demolition HQ (3-tier TNT pyramid) */
        g_ab.queue[0] = AB_BIRD_WHITE; g_ab.queue[1] = AB_BIRD_BLACK; g_ab.queue[2] = AB_BIRD_YELLOW;
        g_ab.queue[3] = AB_BIRD_BLUE; g_ab.queue[4] = AB_BIRD_BLACK;
        g_ab.queue_total = 5;
        add_block(AB_MAT_STONE, 750, g, 24, 88);
        add_block(AB_MAT_WOOD,  865, g, 18, 88);
        add_block(AB_MAT_WOOD,  1015, g, 18, 88);
        add_block(AB_MAT_STONE, 1130, g, 24, 88);
        add_block(AB_MAT_WOOD,  808, g - 88, 140, 16);
        add_block(AB_MAT_STONE, 940, g - 88, 172, 18);
        add_block(AB_MAT_WOOD,  1072, g - 88, 140, 16);
        add_tnt(808, g);
        add_pig(AB_PIG_KING, 940, g);
        add_tnt(1072, g);
        add_block(AB_MAT_WOOD, 835, g - 106, 18, 72);
        add_block(AB_MAT_WOOD, 1045, g - 106, 18, 72);
        add_block(AB_MAT_WOOD, 940, g - 178, 232, 16);
        add_pig(AB_PIG_HELMET, 890, g - 106);
        add_tnt(940, g - 106);
        add_pig(AB_PIG_HELMET, 990, g - 106);
        add_block(AB_MAT_ICE, 895, g - 194, 16, 62);
        add_block(AB_MAT_ICE, 985, g - 194, 16, 62);
        add_block(AB_MAT_ICE, 940, g - 256, 112, 14);
        add_pig(AB_PIG_SMALL, 940, g - 194);
    } else if (lvl == 12) {
        /* 3-1: Elevated Bedrock Sniper Ridge */
        g_ab.queue[0] = AB_BIRD_YELLOW; g_ab.queue[1] = AB_BIRD_BLUE; g_ab.queue[2] = AB_BIRD_WHITE; g_ab.queue[3] = AB_BIRD_RED;
        g_ab.queue_total = 4;
        add_block(AB_MAT_BEDROCK, 640, g, 42, 104); /* Front rock shield! */
        add_block(AB_MAT_BEDROCK, 980, g, 240, 56); /* High plateau */
        float pg = g - 56;
        add_block(AB_MAT_WOOD, 770, g, 18, 84);
        add_block(AB_MAT_WOOD, 850, g, 18, 84);
        add_block(AB_MAT_WOOD, 810, g - 84, 106, 15);
        add_pig(AB_PIG_SMALL, 810, g);
        add_block(AB_MAT_ICE, 910, pg, 16, 78);
        add_block(AB_MAT_ICE, 1050, pg, 16, 78);
        add_block(AB_MAT_WOOD, 980, pg - 78, 164, 16);
        add_pig(AB_PIG_HELMET, 955, pg);
        add_tnt(1010, pg);
        add_pig(AB_PIG_SMALL, 980, pg - 94);
    } else if (lvl == 13) {
        /* 3-2: Bunker Airdrop (White egg-drop shines!) */
        g_ab.queue[0] = AB_BIRD_WHITE; g_ab.queue[1] = AB_BIRD_WHITE; g_ab.queue[2] = AB_BIRD_BLACK; g_ab.queue[3] = AB_BIRD_YELLOW;
        g_ab.queue_total = 4;
        add_block(AB_MAT_BEDROCK, 700, g, 48, 148); /* Tall front bunker wall */
        add_block(AB_MAT_BEDROCK, 1130, g, 48, 148); /* Rear bunker wall */
        add_block(AB_MAT_WOOD, 795, g, 18, 86);
        add_block(AB_MAT_WOOD, 915, g, 18, 86);
        add_block(AB_MAT_WOOD, 1035, g, 18, 86);
        add_block(AB_MAT_ICE,  855, g - 86, 142, 15);
        add_block(AB_MAT_ICE,  975, g - 86, 142, 15);
        add_pig(AB_PIG_HELMET, 855, g);
        add_tnt(915, g - 101);
        add_pig(AB_PIG_HELMET, 975, g);
        add_pig(AB_PIG_SMALL, 825, g - 101);
        add_pig(AB_PIG_SMALL, 1005, g - 101);
    } else if (lvl == 14) {
        /* 3-3: Cliffside Twin Forts */
        g_ab.queue[0] = AB_BIRD_BLUE; g_ab.queue[1] = AB_BIRD_BLACK; g_ab.queue[2] = AB_BIRD_WHITE;
        g_ab.queue[3] = AB_BIRD_YELLOW; g_ab.queue[4] = AB_BIRD_RED;
        g_ab.queue_total = 5;
        add_block(AB_MAT_BEDROCK, 770, g, 150, 74);
        add_block(AB_MAT_BEDROCK, 1065, g, 170, 44);
        float lg = g - 74, rg = g - 44;
        add_block(AB_MAT_ICE, 725, lg, 16, 76);
        add_block(AB_MAT_ICE, 815, lg, 16, 76);
        add_block(AB_MAT_WOOD, 770, lg - 76, 114, 15);
        add_pig(AB_PIG_HELMET, 770, lg);
        add_pig(AB_PIG_SMALL, 770, lg - 91);
        add_tnt(915, g);
        add_pig(AB_PIG_SMALL, 915, g - 34);
        add_block(AB_MAT_STONE, 1005, rg, 22, 86);
        add_block(AB_MAT_STONE, 1125, rg, 22, 86);
        add_block(AB_MAT_STONE, 1065, rg - 86, 148, 16);
        add_pig(AB_PIG_KING, 1065, rg);
        add_block(AB_MAT_WOOD, 1025, rg - 102, 16, 66);
        add_block(AB_MAT_WOOD, 1105, rg - 102, 16, 66);
        add_block(AB_MAT_ICE,  1065, rg - 168, 106, 15);
        add_pig(AB_PIG_HELMET, 1065, rg - 102);
    } else if (lvl == 15) {
        /* 3-4: Armor Piercer — thick stone shell hiding soft TNT core */
        g_ab.queue[0] = AB_BIRD_BLACK; g_ab.queue[1] = AB_BIRD_BLACK; g_ab.queue[2] = AB_BIRD_YELLOW;
        g_ab.queue[3] = AB_BIRD_WHITE; g_ab.queue[4] = AB_BIRD_RED;
        g_ab.queue_total = 5;
        add_block(AB_MAT_STONE, 750, g, 28, 104);
        add_block(AB_MAT_STONE, 860, g, 24, 104);
        add_block(AB_MAT_STONE, 1010, g, 24, 104);
        add_block(AB_MAT_STONE, 1120, g, 28, 104);
        add_block(AB_MAT_STONE, 805, g - 104, 138, 18);
        add_block(AB_MAT_STONE, 935, g - 104, 174, 18);
        add_block(AB_MAT_STONE, 1065, g - 104, 138, 18);
        add_pig(AB_PIG_HELMET, 805, g);
        add_tnt(935, g);
        add_pig(AB_PIG_HELMET, 1065, g);
        add_block(AB_MAT_WOOD, 845, g - 122, 18, 78);
        add_block(AB_MAT_WOOD, 1025, g - 122, 18, 78);
        add_block(AB_MAT_STONE, 935, g - 200, 206, 18);
        add_pig(AB_PIG_KING, 935, g - 122);
        add_tnt(885, g - 122);
        add_tnt(985, g - 122);
    } else if (lvl == 16) {
        /* 3-5: Skywalk Pillars */
        g_ab.queue[0] = AB_BIRD_BLUE; g_ab.queue[1] = AB_BIRD_WHITE; g_ab.queue[2] = AB_BIRD_YELLOW;
        g_ab.queue[3] = AB_BIRD_BLACK; g_ab.queue[4] = AB_BIRD_WHITE;
        g_ab.queue_total = 5;
        add_block(AB_MAT_BEDROCK, 690, g, 42, 86);
        add_block(AB_MAT_BEDROCK, 880, g, 42, 118);
        add_block(AB_MAT_BEDROCK, 1070, g, 42, 86);
        add_block(AB_MAT_WOOD, 785, g - 118, 198, 16);
        add_block(AB_MAT_WOOD, 975, g - 118, 198, 16);
        add_tnt(785, g);
        add_pig(AB_PIG_SMALL, 785, g - 34);
        add_tnt(975, g);
        add_pig(AB_PIG_SMALL, 975, g - 34);
        add_block(AB_MAT_ICE, 745, g - 134, 16, 68);
        add_block(AB_MAT_ICE, 825, g - 134, 16, 68);
        add_block(AB_MAT_ICE, 785, g - 202, 104, 14);
        add_pig(AB_PIG_HELMET, 785, g - 134);
        add_block(AB_MAT_WOOD, 935, g - 134, 16, 68);
        add_block(AB_MAT_WOOD, 1015, g - 134, 16, 68);
        add_block(AB_MAT_WOOD, 975, g - 202, 104, 14);
        add_pig(AB_PIG_HELMET, 975, g - 134);
        add_pig(AB_PIG_KING, 880, g - 134);
    } else {
        /* 3-6: Grand Citadel of King Pig (Final 3-tower Boss!) */
        g_ab.queue[0] = AB_BIRD_WHITE; g_ab.queue[1] = AB_BIRD_BLACK; g_ab.queue[2] = AB_BIRD_BLUE;
        g_ab.queue[3] = AB_BIRD_YELLOW; g_ab.queue[4] = AB_BIRD_BLACK; g_ab.queue[5] = AB_BIRD_WHITE;
        g_ab.queue_total = 6;
        add_block(AB_MAT_BEDROCK, 650, g, 38, 72); /* Outer parapet */
        /* Left Guard Tower */
        add_block(AB_MAT_STONE, 725, g, 22, 88);
        add_block(AB_MAT_WOOD,  815, g, 18, 88);
        add_block(AB_MAT_WOOD,  770, g - 88, 114, 16);
        add_pig(AB_PIG_HELMET, 770, g);
        add_tnt(770, g - 104);
        /* Central Royal Keep */
        add_block(AB_MAT_STONE, 875, g, 24, 104);
        add_block(AB_MAT_STONE, 1015, g, 24, 104);
        add_block(AB_MAT_STONE, 945, g - 104, 168, 18);
        add_pig(AB_PIG_KING, 945, g);
        add_block(AB_MAT_WOOD, 895, g - 122, 18, 78);
        add_block(AB_MAT_WOOD, 995, g - 122, 18, 78);
        add_block(AB_MAT_STONE, 945, g - 200, 130, 16);
        add_pig(AB_PIG_HELMET, 945, g - 122);
        add_pig(AB_PIG_SMALL, 945, g - 216);
        /* Right Ice Watchtower */
        add_block(AB_MAT_ICE, 1075, g, 18, 88);
        add_block(AB_MAT_STONE, 1165, g, 22, 88);
        add_block(AB_MAT_WOOD, 1120, g - 88, 114, 16);
        add_pig(AB_PIG_HELMET, 1120, g);
        add_tnt(1120, g - 104);
        add_pig(AB_PIG_SMALL, 845, g);
        add_pig(AB_PIG_SMALL, 1045, g);
    }
}

void ab_start_level(int level)
{
    if (level < 0 || level >= AB_LEVEL_COUNT) level = 0;
    uint32_t seed = g_ab.rng ? g_ab.rng : 0x41422026u;
    memset(&g_ab, 0, sizeof(g_ab));
    g_ab.rng = seed ^ (uint32_t)(level * 7919 + 17);
    g_ab.state = AB_STATE_PLAY;
    g_ab.level = level;
    g_ab.chapter = level / AB_CHAPTER_LEVELS;
    build_level(level);
    g_ab.queue_idx = 0;
    g_ab.loaded = true;
    g_ab.pull_x = (float)AB_SLING_X;
    g_ab.pull_y = (float)AB_SLING_Y;
    pvz_sound_set_bgm(0);
    pvz_sound_set_ducked(false);
    pvz_sound_play_id(AB_SFX_PIG_OINK);
    arcade_mark_full_redraw();
}

void ab_enter(void)
{
    memset(&g_ab, 0, sizeof(g_ab));
    g_ab.rng = 0x41422026u;
    g_ab.state = AB_STATE_MENU;
    pvz_sound_set_bgm(0);
    pvz_sound_set_ducked(true);
    arcade_mark_full_redraw();
}

void ab_leave(void)
{
    memset(&g_ab, 0, sizeof(g_ab));
}

bool ab_is_static_idle(void)
{
    return g_ab.state == AB_STATE_MENU || g_ab.state == AB_STATE_PAUSED ||
           g_ab.state == AB_STATE_WIN || g_ab.state == AB_STATE_LOSE;
}

int ab_get_score(void) { return g_ab.score; }

int ab_get_pigs_alive(void)
{
    int n = 0;
    for (int i = 0; i < AB_MAX_PIGS; ++i)
        if (g_ab.pigs[i].alive) ++n;
    return n;
}

static void trigger_blast(float cx, float cy, float rad, float power);

static void wake_nearby(float cx, float cy, float rad)
{
    float r2 = rad * rad;
    for (int i = 0; i < AB_MAX_BLOCKS; ++i) {
        ab_block_t *b = &g_ab.blocks[i];
        if (!b->alive || b->mat == AB_MAT_BEDROCK) continue;
        float dx = b->x - cx, dy = b->y - cy;
        if (dx * dx + dy * dy <= r2) b->awake = true;
    }
    for (int i = 0; i < AB_MAX_PIGS; ++i) {
        ab_pig_t *p = &g_ab.pigs[i];
        if (!p->alive) continue;
        float dx = p->x - cx, dy = p->y - cy;
        if (dx * dx + dy * dy <= r2) p->awake = true;
    }
}

static void damage_block(ab_block_t *b, int dmg)
{
    if (!b->alive || dmg <= 0 || b->mat == AB_MAT_BEDROCK) return;
    b->awake = true;
    b->hp -= dmg;
    if (b->hp <= 0) {
        bool was_tnt = (b->mat == AB_MAT_TNT);
        float bx = b->x, by = b->y;
        b->alive = false;
        g_ab.score += was_tnt ? 1200 : (b->mat == AB_MAT_STONE ? 800 : 500);
        if (was_tnt) {
            spawn_pop((int)bx, (int)by - 18, "TNT 爆破!", arcade_rgb565(255, 212, 64));
            trigger_blast(bx, by, 178.0f, 540.0f);
            return;
        }
        spawn_debris(bx, by, mat_color(b->mat, false), 7);
        spawn_poof((int)bx, (int)by, false, 320u);
        pvz_sound_play_id(b->mat == AB_MAT_ICE ? AB_SFX_ICE_BREAK : AB_SFX_WOOD_BREAK);
        wake_nearby(bx, by, 170.0f);
    } else if (dmg >= 14) {
        pvz_sound_play_id(b->mat == AB_MAT_STONE ? AB_SFX_STONE_HIT : AB_SFX_WOOD_HIT);
    }
}

static void damage_pig(ab_pig_t *p, int dmg)
{
    if (!p->alive || dmg <= 0) return;
    p->awake = true;
    p->hp -= dmg;
    if (p->hp <= 0) {
        p->alive = false;
        int pts = (p->kind == AB_PIG_KING) ? 10000 : 5000;
        g_ab.score += pts;
        char txt[24];
        snprintf(txt, sizeof(txt), "+%d", pts);
        spawn_pop((int)p->x, (int)p->y - 14, txt, arcade_rgb565(156, 255, 108));
        spawn_poof((int)p->x, (int)p->y, false, 420u);
        spawn_debris(p->x, p->y, arcade_rgb565(132, 218, 66), 6);
        pvz_sound_play_id(AB_SFX_PIG_POP);
        wake_nearby(p->x, p->y, 140.0f);
    }
}

static void trigger_blast(float cx, float cy, float rad, float power)
{
    spawn_poof((int)cx, (int)cy, true, 520u);
    spawn_debris(cx, cy, arcade_rgb565(255, 168, 42), 14);
    pvz_sound_play_id(AB_SFX_WOOD_BREAK);
    for (int i = 0; i < AB_MAX_BLOCKS; ++i) {
        ab_block_t *b = &g_ab.blocks[i];
        if (!b->alive || b->mat == AB_MAT_BEDROCK) continue;
        float dx = b->x - cx, dy = b->y - cy;
        float dist = sqrtf(dx * dx + dy * dy);
        if (dist < rad) {
            float f = 1.0f - dist / rad;
            float inv = dist > 1.0f ? 1.0f / dist : 0.0f;
            b->awake = true;
            b->vx += dx * inv * power * f;
            b->vy += (dy * inv * power - 180.0f) * f;
            b->omega += (dx >= 0 ? 1.0f : -1.0f) * 3.2f * f;
            damage_block(b, (int)(220.0f * f));
        }
    }
    for (int i = 0; i < AB_MAX_PIGS; ++i) {
        ab_pig_t *p = &g_ab.pigs[i];
        if (!p->alive) continue;
        float dx = p->x - cx, dy = p->y - cy;
        float dist = sqrtf(dx * dx + dy * dy);
        if (dist < rad) {
            float f = 1.0f - dist / rad;
            float inv = dist > 1.0f ? 1.0f / dist : 0.0f;
            p->awake = true;
            p->vx += dx * inv * power * f;
            p->vy += (dy * inv * power - 160.0f) * f;
            damage_pig(p, (int)(190.0f * f));
        }
    }
}

static void activate_midair_skill(void)
{
    for (int i = 0; i < AB_MAX_PROJS; ++i) {
        ab_proj_t *pr = &g_ab.projs[i];
        if (!pr->alive || pr->skill_used || pr->impacted || pr->kind == AB_BIRD_EGG) continue;
        pr->skill_used = true;
        if (pr->kind == AB_BIRD_YELLOW) {
            pr->vx *= 2.05f;
            pr->vy *= 1.45f;
            spawn_poof((int)pr->x, (int)pr->y, true, 260u);
            pvz_sound_play_id(AB_SFX_SKILL);
        } else if (pr->kind == AB_BIRD_BLUE) {
            float spd = sqrtf(pr->vx * pr->vx + pr->vy * pr->vy);
            float ang = atan2f(pr->vy, pr->vx);
            const float offs[2] = { -0.22f, 0.22f };
            for (int k = 0; k < 2; ++k) {
                for (int j = 0; j < AB_MAX_PROJS; ++j) {
                    if (!g_ab.projs[j].alive) {
                        g_ab.projs[j] = *pr;
                        g_ab.projs[j].vx = cosf(ang + offs[k]) * spd;
                        g_ab.projs[j].vy = sinf(ang + offs[k]) * spd;
                        break;
                    }
                }
            }
            spawn_poof((int)pr->x, (int)pr->y, false, 240u);
            pvz_sound_play_id(AB_SFX_SKILL);
        } else if (pr->kind == AB_BIRD_BLACK) {
            trigger_blast(pr->x, pr->y, 165.0f, 520.0f);
            pr->alive = false;
        } else if (pr->kind == AB_BIRD_WHITE) {
            /* Drop egg bomb straight down, bird zooms up-right */
            for (int j = 0; j < AB_MAX_PROJS; ++j) {
                if (!g_ab.projs[j].alive) {
                    g_ab.projs[j] = (ab_proj_t){
                        .alive = true, .kind = AB_BIRD_EGG,
                        .x = pr->x, .y = pr->y + 12.0f, .r = 13.0f,
                        .vx = pr->vx * 0.15f, .vy = 320.0f, .skill_used = true
                    };
                    break;
                }
            }
            pr->vx += 160.0f;
            pr->vy = -340.0f;
            spawn_poof((int)pr->x, (int)pr->y, false, 280u);
            pvz_sound_play_id(AB_SFX_SKILL);
        } else {
            pvz_sound_play_id(AB_SFX_CHIRP);
        }
        return;
    }
}

static bool any_proj_alive(void)
{
    for (int i = 0; i < AB_MAX_PROJS; ++i)
        if (g_ab.projs[i].alive) return true;
    return false;
}

static void step_physics(float dt)
{
    const float grav = 540.0f;

    /* 1. Step bird projectiles & egg bombs */
    for (int i = 0; i < AB_MAX_PROJS; ++i) {
        ab_proj_t *pr = &g_ab.projs[i];
        if (!pr->alive) continue;
        pr->age_ms += (uint32_t)(dt * 1000.0f + 0.5f);
        pr->x += pr->vx * dt;
        pr->y += pr->vy * dt;
        pr->vy += grav * dt;

        /* Ground bounce */
        if (pr->y + pr->r >= (float)AB_GROUND_Y) {
            pr->y = (float)AB_GROUND_Y - pr->r;
            if (pr->kind == AB_BIRD_EGG) {
                trigger_blast(pr->x, pr->y, 150.0f, 480.0f);
                pr->alive = false;
                continue;
            }
            pr->vy = -pr->vy * 0.36f;
            pr->vx *= 0.72f;
            if (!pr->impacted) { pr->impacted = true; pr->impact_ms = 0; }
        }
        if (pr->x > (float)(PVZ_W + 70) || pr->x < -60.0f) {
            pr->alive = false;
            continue;
        }

        /* Collide projectile vs blocks */
        for (int j = 0; j < AB_MAX_BLOCKS; ++j) {
            ab_block_t *b = &g_ab.blocks[j];
            if (!b->alive) continue;
            float hw = b->w * 0.5f, hh = b->h * 0.5f;
            float clx = pr->x < b->x - hw ? b->x - hw : (pr->x > b->x + hw ? b->x + hw : pr->x);
            float cly = pr->y < b->y - hh ? b->y - hh : (pr->y > b->y + hh ? b->y + hh : pr->y);
            float dx = pr->x - clx, dy = pr->y - cly;
            float d2 = dx * dx + dy * dy;
            if (d2 < pr->r * pr->r) {
                if (pr->kind == AB_BIRD_EGG) {
                    trigger_blast(pr->x, pr->y, 155.0f, 500.0f);
                    pr->alive = false;
                    break;
                }
                float spd = sqrtf(pr->vx * pr->vx + pr->vy * pr->vy);
                float mult = 1.0f;
                if (pr->kind == AB_BIRD_BLUE && b->mat == AB_MAT_ICE) mult = 2.8f;
                else if (pr->kind == AB_BIRD_YELLOW && b->mat == AB_MAT_WOOD) mult = 2.4f;
                else if (pr->kind == AB_BIRD_BLACK) mult = 1.8f;
                int dmg = (int)(spd * 0.24f * mult);

                if (b->mat != AB_MAT_BEDROCK) {
                    b->awake = true;
                    b->vx += pr->vx * 0.42f;
                    b->vy += pr->vy * 0.25f;
                    b->omega += ((pr->y - b->y) * pr->vx) * 0.00018f;
                    wake_nearby(b->x, b->y, 160.0f);
                    damage_block(b, dmg);
                } else {
                    pvz_sound_play_id(AB_SFX_STONE_HIT);
                }

                if (b->alive) {
                    /* Deflect off surviving block */
                    float dist = sqrtf(d2);
                    float nx = dist > 0.5f ? dx / dist : -1.0f;
                    float ny = dist > 0.5f ? dy / dist : 0.0f;
                    pr->x += nx * (pr->r - dist);
                    pr->y += ny * (pr->r - dist);
                    float vn = pr->vx * nx + pr->vy * ny;
                    if (vn < 0.0f) {
                        pr->vx -= 1.35f * vn * nx;
                        pr->vy -= 1.35f * vn * ny;
                        pr->vx *= 0.62f;
                        pr->vy *= 0.62f;
                    }
                } else {
                    /* Smashed straight through! */
                    pr->vx *= 0.78f;
                    pr->vy *= 0.82f;
                }
                if (!pr->impacted) { pr->impacted = true; pr->impact_ms = 0; }
            }
        }
        if (!pr->alive) continue;

        /* Collide projectile vs pigs */
        for (int j = 0; j < AB_MAX_PIGS; ++j) {
            ab_pig_t *p = &g_ab.pigs[j];
            if (!p->alive) continue;
            float dx = p->x - pr->x, dy = p->y - pr->y;
            float min_d = p->r + pr->r;
            if (dx * dx + dy * dy < min_d * min_d) {
                if (pr->kind == AB_BIRD_EGG) {
                    trigger_blast(pr->x, pr->y, 155.0f, 500.0f);
                    pr->alive = false;
                    break;
                }
                float spd = sqrtf(pr->vx * pr->vx + pr->vy * pr->vy);
                p->awake = true;
                p->vx += pr->vx * 0.55f;
                p->vy += pr->vy * 0.45f;
                damage_pig(p, (int)(spd * 0.34f) + 28);
                pr->vx *= 0.55f;
                pr->vy *= 0.55f;
                if (!pr->impacted) { pr->impacted = true; pr->impact_ms = 0; }
            }
        }
        if (!pr->alive) continue;

        if (pr->impacted) {
            pr->impact_ms += (uint32_t)(dt * 1000.0f + 0.5f);
            if (pr->kind == AB_BIRD_BLACK && !pr->skill_used && pr->impact_ms >= 550u) {
                pr->skill_used = true;
                trigger_blast(pr->x, pr->y, 165.0f, 520.0f);
                pr->alive = false;
                continue;
            }
            float spd2 = pr->vx * pr->vx + pr->vy * pr->vy;
            if (pr->impact_ms >= 2200u || (pr->impact_ms >= 750u && spd2 < 240.0f)) {
                spawn_poof((int)pr->x, (int)pr->y, false, 300u);
                pr->alive = false;
            }
        }
    }

    /* 2. Step awakened blocks (gravity + ground + block stacking + crushing pigs) */
    for (int i = 0; i < AB_MAX_BLOCKS; ++i) {
        ab_block_t *b = &g_ab.blocks[i];
        if (!b->alive || !b->awake || b->mat == AB_MAT_BEDROCK) continue;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        b->vy += grav * dt;
        b->angle += b->omega * dt;
        b->vx *= 0.992f;
        b->omega *= 0.96f;

        float eff_hh = (fabsf(sinf(b->angle)) * b->w + fabsf(cosf(b->angle)) * b->h) * 0.5f;
        if (b->y + eff_hh >= (float)AB_GROUND_Y) {
            b->y = (float)AB_GROUND_Y - eff_hh;
            if (b->vy > 165.0f) damage_block(b, (int)((b->vy - 120.0f) * 0.22f));
            b->vy = -b->vy * 0.16f;
            b->vx *= 0.78f;
            b->omega *= 0.72f;
        }
        if (b->x > (float)(PVZ_W + 90) || b->x < -90.0f) b->alive = false;
    }

    /* Block-vs-block AABB pushout & momentum transfer */
    for (int i = 0; i < AB_MAX_BLOCKS; ++i) {
        ab_block_t *a = &g_ab.blocks[i];
        if (!a->alive) continue;
        for (int j = i + 1; j < AB_MAX_BLOCKS; ++j) {
            ab_block_t *b = &g_ab.blocks[j];
            if (!b->alive || (!a->awake && !b->awake)) continue;
            float dx = b->x - a->x, dy = b->y - a->y;
            float ox = (a->w + b->w) * 0.5f - fabsf(dx);
            float oy = (a->h + b->h) * 0.5f - fabsf(dy);
            if (ox > 0.0f && oy > 0.0f) {
                bool a_static = (a->mat == AB_MAT_BEDROCK);
                bool b_static = (b->mat == AB_MAT_BEDROCK);
                if (a_static && b_static) continue;
                if (!a_static) a->awake = true;
                if (!b_static) b->awake = true;
                float wa = a_static ? 0.0f : (b_static ? 1.0f : 0.5f);
                float wb = b_static ? 0.0f : (a_static ? 1.0f : 0.5f);
                if (ox < oy) {
                    float sgn = dx >= 0.0f ? 1.0f : -1.0f;
                    a->x -= sgn * ox * wa;
                    b->x += sgn * ox * wb;
                    float rv = (b->vx - a->vx) * sgn;
                    if (rv < 0.0f) {
                        float imp = -rv * 0.55f;
                        if (!a_static) a->vx -= sgn * imp * (b_static ? 1.4f : 1.0f);
                        if (!b_static) b->vx += sgn * imp * (a_static ? 1.4f : 1.0f);
                        if (-rv > 130.0f) {
                            damage_block(a, (int)((-rv - 90.0f) * 0.18f));
                            damage_block(b, (int)((-rv - 90.0f) * 0.18f));
                        }
                    }
                } else {
                    float sgn = dy >= 0.0f ? 1.0f : -1.0f;
                    a->y -= sgn * oy * wa;
                    b->y += sgn * oy * wb;
                    float rv = (b->vy - a->vy) * sgn;
                    if (rv < 0.0f) {
                        float imp = -rv * 0.52f;
                        if (!a_static) { a->vy -= sgn * imp * (b_static ? 1.3f : 1.0f); a->vx *= 0.88f; }
                        if (!b_static) { b->vy += sgn * imp * (a_static ? 1.3f : 1.0f); b->vx *= 0.88f; }
                        if (-rv > 150.0f) {
                            damage_block(a, (int)((-rv - 100.0f) * 0.20f));
                            damage_block(b, (int)((-rv - 100.0f) * 0.20f));
                        }
                    }
                }
            }
        }
    }

    /* 3. Step pigs & block-vs-pig crush damage */
    for (int i = 0; i < AB_MAX_PIGS; ++i) {
        ab_pig_t *p = &g_ab.pigs[i];
        if (!p->alive || !p->awake) continue;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->vy += grav * dt;
        p->vx *= 0.985f;
        if (p->y + p->r >= (float)AB_GROUND_Y) {
            p->y = (float)AB_GROUND_Y - p->r;
            if (p->vy > 140.0f) damage_pig(p, (int)((p->vy - 95.0f) * 0.35f));
            p->vy = -p->vy * 0.24f;
            p->vx *= 0.78f;
        }
        if (p->x > (float)(PVZ_W + 60) || p->x < -60.0f) damage_pig(p, 999);
        if (!p->alive) continue;

        for (int j = 0; j < AB_MAX_BLOCKS; ++j) {
            ab_block_t *b = &g_ab.blocks[j];
            if (!b->alive) continue;
            float hw = b->w * 0.5f, hh = b->h * 0.5f;
            float clx = p->x < b->x - hw ? b->x - hw : (p->x > b->x + hw ? b->x + hw : p->x);
            float cly = p->y < b->y - hh ? b->y - hh : (p->y > b->y + hh ? b->y + hh : p->y);
            float dx = p->x - clx, dy = p->y - cly;
            float d2 = dx * dx + dy * dy;
            if (d2 < p->r * p->r) {
                float rvx = b->vx - p->vx, rvy = b->vy - p->vy;
                float rspd = sqrtf(rvx * rvx + rvy * rvy);
                if (rspd > 68.0f) damage_pig(p, (int)((rspd - 48.0f) * 0.42f));
                float dist = sqrtf(d2);
                float nx = dist > 0.5f ? dx / dist : 0.0f;
                float ny = dist > 0.5f ? dy / dist : -1.0f;
                p->x += nx * (p->r - dist);
                p->y += ny * (p->r - dist);
                p->vx += rvx * 0.35f;
                p->vy += rvy * 0.25f;
            }
        }
    }
}

static void finish_victory(void)
{
    /* Unused birds bonus: +10,000 each (classic Angry Birds rule!) */
    int unused = g_ab.queue_total - g_ab.queue_idx;
    if (!g_ab.loaded && unused > 0) --unused;
    g_ab.unused_bonus = unused > 0 ? unused * 10000 : 0;
    g_ab.score += g_ab.unused_bonus;
    int s3 = 28000 + (g_ab.level / AB_CHAPTER_LEVELS) * 6000;
    int s2 = 16000 + (g_ab.level / AB_CHAPTER_LEVELS) * 3500;
    g_ab.stars_earned = (g_ab.score >= s3) ? 3 : (g_ab.score >= s2 ? 2 : 1);
    arcade_persist_t *ps = arcade_persist();
    bool dirty = false;
    if (g_ab.stars_earned > (int)ps->ab_stars[g_ab.level]) {
        ps->ab_stars[g_ab.level] = (uint8_t)g_ab.stars_earned;
        dirty = true;
    }
    if ((uint32_t)g_ab.score > ps->ab_best_score) {
        ps->ab_best_score = (uint32_t)g_ab.score;
        dirty = true;
    }
    if (dirty) arcade_persist_save();
    g_ab.state = AB_STATE_WIN;
    pvz_sound_play_id(AB_SFX_WIN);
    pvz_sound_set_ducked(true);
    arcade_mark_full_redraw();
}

void ab_step(uint32_t dt_ms)
{
    if (g_ab.state != AB_STATE_PLAY || !dt_ms) return;
    g_ab.pending_ms += dt_ms > 60u ? 60u : dt_ms;
    while (g_ab.pending_ms >= 8u) {
        g_ab.pending_ms -= 8u;
        step_physics(0.008f);

        /* Record flight trail breadcrumbs for primary projectile */
        g_ab.trail_tick_ms += 8u;
        if (g_ab.trail_tick_ms >= 42u && g_ab.projs[0].alive && !g_ab.projs[0].impacted) {
            g_ab.trail_tick_ms = 0;
            if (g_ab.trail_cnt < AB_MAX_TRAIL) {
                g_ab.trail_x[g_ab.trail_cnt] = (int)g_ab.projs[0].x;
                g_ab.trail_y[g_ab.trail_cnt] = (int)g_ab.projs[0].y;
                ++g_ab.trail_cnt;
            }
        }

        for (int i = 0; i < AB_MAX_DEBRIS; ++i) {
            ab_debris_t *dr = &g_ab.debris[i];
            if (!dr->alive) continue;
            dr->x += dr->vx * 0.008f;
            dr->y += dr->vy * 0.008f;
            dr->vy += 540.0f * 0.008f;
            dr->age_ms += 8u;
            if (dr->age_ms >= dr->dur_ms || dr->y > (float)AB_GROUND_Y) dr->alive = false;
        }
        for (int i = 0; i < AB_MAX_POOFS; ++i) {
            if (!g_ab.poofs[i].alive) continue;
            g_ab.poofs[i].age_ms += 8u;
            if (g_ab.poofs[i].age_ms >= g_ab.poofs[i].dur_ms) g_ab.poofs[i].alive = false;
        }
        for (int i = 0; i < (int)(sizeof(g_ab.pops) / sizeof(g_ab.pops[0])); ++i) {
            if (!g_ab.pops[i].alive) continue;
            g_ab.pops[i].age_ms += 8u;
            if (g_ab.pops[i].age_ms >= 900u) g_ab.pops[i].alive = false;
        }

        /* Reload next bird or check win/lose after projectile settles */
        if (!g_ab.loaded && !any_proj_alive()) {
            g_ab.settle_ms += 8u;
            if (ab_get_pigs_alive() == 0 && g_ab.settle_ms >= 700u) {
                finish_victory();
                return;
            }
            if (g_ab.settle_ms >= 950u) {
                g_ab.settle_ms = 0;
                if (g_ab.queue_idx + 1 < g_ab.queue_total) {
                    ++g_ab.queue_idx;
                    g_ab.loaded = true;
                    g_ab.pull_x = (float)AB_SLING_X;
                    g_ab.pull_y = (float)AB_SLING_Y;
                    pvz_sound_play_id(AB_SFX_CHIRP);
                } else {
                    g_ab.state = AB_STATE_LOSE;
                    pvz_sound_play_id(AB_SFX_LOSE);
                    pvz_sound_set_ducked(true);
                    arcade_mark_full_redraw();
                    return;
                }
            }
        } else if (ab_get_pigs_alive() == 0) {
            g_ab.settle_ms += 8u;
            if (g_ab.settle_ms >= 1000u) {
                finish_victory();
                return;
            }
        }
    }
}

static void draw_ab_btn(int x, int y, int w, int h, const char *label, uint16_t bg, uint16_t border, bool track)
{
    arcade_fill_round_rect(x, y, w, h, 12, bg, 236);
    arcade_draw_round_rect_border(x, y, w, h, 12, 2, border, 230);
    arcade_draw_text(1, x, y + (h - 20) / 2, label,
                     arcade_rgb565(255, 252, 242), arcade_rgb565(24, 18, 12), true, w);
    if (track) arcade_record_dirty(x, y, x + w, y + h);
}

static void draw_block(const ab_block_t *b)
{
    bool dmg = (b->hp * 5 < b->max_hp * 3);
    uint16_t fill = mat_color(b->mat, dmg);
    uint16_t bd = mat_border(b->mat);
    uint8_t alpha = (b->mat == AB_MAT_ICE) ? 215 : 255;

    /* Fast axis-aligned path for resting/upright fortress blocks (5x faster than general poly4!) */
    if (fabsf(b->angle) < 0.02f) {
        int x0 = (int)(b->x - b->w * 0.5f);
        int y0 = (int)(b->y - b->h * 0.5f);
        int bw = (int)b->w, bh = (int)b->h;
        arcade_record_dirty(x0 - 1, y0 - 1, x0 + bw + 2, y0 + bh + 2);
        arcade_fill_rect(x0, y0, bw, bh, fill, alpha);
        arcade_draw_rect_border(x0, y0, bw, bh, 2, bd, 245);
        if (b->mat == AB_MAT_TNT) {
            int by = y0 + bh / 2 - 7;
            arcade_fill_rect(x0 + 3, by, bw - 6, 14, arcade_rgb565(255, 224, 82), 255);
            /* Fast zero-TTF crisp "TNT" stripes */
            uint16_t ink = arcade_rgb565(132, 16, 10);
            int tx = x0 + (bw - 21) / 2, ty = by + 3;
            /* T */ arcade_fill_rect(tx, ty, 5, 2, ink, 255); arcade_fill_rect(tx + 2, ty, 2, 8, ink, 255);
            /* N */ arcade_fill_rect(tx + 7, ty, 2, 8, ink, 255); arcade_fill_rect(tx + 12, ty, 2, 8, ink, 255);
                    arcade_fill_rect(tx + 9, ty + 2, 2, 2, ink, 255); arcade_fill_rect(tx + 10, ty + 4, 2, 2, ink, 255);
            /* T */ arcade_fill_rect(tx + 16, ty, 5, 2, ink, 255); arcade_fill_rect(tx + 18, ty, 2, 8, ink, 255);
        } else if (b->mat == AB_MAT_BEDROCK) {
            arcade_fill_rect(x0 + 2, y0 + 2, bw - 4, 6, arcade_rgb565(88, 162, 62), 255);
            arcade_fill_rect(x0 + 4, y0 + 10, bw - 8, 4, arcade_rgb565(104, 112, 124), 210);
        } else if (dmg) {
            arcade_draw_line_thick(x0 + 2, y0 + 2, x0 + bw - 3, y0 + bh - 3, 1, arcade_rgb565(32, 24, 18), 210, false);
        }
        return;
    }

    float c = cosf(b->angle), s = sinf(b->angle);
    float hw = b->w * 0.5f, hh = b->h * 0.5f;
    int xs[4], ys[4];
    const float sx[4] = { -hw, hw, hw, -hw };
    const float sy[4] = { -hh, -hh, hh, hh };
    for (int k = 0; k < 4; ++k) {
        xs[k] = (int)(b->x + sx[k] * c - sy[k] * s);
        ys[k] = (int)(b->y + sx[k] * s + sy[k] * c);
    }
    int minx = xs[0], maxx = xs[0], miny = ys[0], maxy = ys[0];
    for (int k = 1; k < 4; ++k) {
        if (xs[k] < minx) minx = xs[k];
        if (xs[k] > maxx) maxx = xs[k];
        if (ys[k] < miny) miny = ys[k];
        if (ys[k] > maxy) maxy = ys[k];
    }
    arcade_record_dirty(minx - 3, miny - 3, maxx + 4, maxy + 4);
    arcade_draw_filled_poly4(xs, ys, fill, alpha, false);
    for (int k = 0; k < 4; ++k) {
        arcade_draw_line_thick(xs[k], ys[k], xs[(k + 1) & 3], ys[(k + 1) & 3], 1, bd, 245, false);
    }
    if (dmg) {
        arcade_draw_line_thick(xs[0], ys[0], xs[2], ys[2], 1, arcade_rgb565(32, 24, 18), 210, false);
    }
}

static void render_menu_full(void)
{
    memcpy(arcade_frame(), arcade_bg(), (size_t)PVZ_W * (size_t)PVZ_H * sizeof(uint16_t));
    arcade_fill_rect(0, 0, PVZ_W, PVZ_H, arcade_rgb565(18, 42, 68), 64);

#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
    draw_ab_btn(24, 18, 146, 44, "‹ 返回大厅", arcade_rgb565(46, 98, 146), arcade_rgb565(192, 232, 255), false);
#endif
    draw_ab_btn(1134, 18, 122, 44, pvz_sound_is_muted() ? "静音:关" : "音效:开",
                arcade_rgb565(46, 98, 146), arcade_rgb565(192, 232, 255), false);

    arcade_blit_frame(AB_ANIM_BIRD_RED, 1, 514, 42, 255, false);
    arcade_blit_frame(AB_ANIM_PIG_KING, 0, 766, 40, 255, false);
    arcade_draw_text(2, 0, 28, "愤 怒 的 小 鸟", arcade_rgb565(255, 244, 152), arcade_rgb565(132, 24, 18), true, PVZ_W);
    /* 3 Chapter Tabs in Header */
    const arcade_persist_t *ps = arcade_persist();
    for (int ch = 0; ch < AB_CHAPTER_COUNT; ++ch) {
        int tx = 310 + ch * 224, ty = 64, tw = 208, th = 36;
        bool active = (g_ab.chapter == ch);
        int ch_stars = 0;
        for (int k = 0; k < AB_CHAPTER_LEVELS; ++k) ch_stars += ps->ab_stars[ch * AB_CHAPTER_LEVELS + k];
        char tab_txt[40];
        snprintf(tab_txt, sizeof(tab_txt), "%s (%d★)", k_ab_chapters[ch], ch_stars);
        arcade_fill_round_rect(tx, ty, tw, th, 11,
                               active ? arcade_rgb565(228, 126, 28) : arcade_rgb565(38, 86, 128), 238);
        arcade_draw_round_rect_border(tx, ty, tw, th, 11, 2,
                                      active ? arcade_rgb565(255, 240, 146) : arcade_rgb565(138, 194, 232), 230);
        arcade_draw_text(0, tx, ty + 10, tab_txt,
                         active ? arcade_rgb565(255, 252, 236) : arcade_rgb565(212, 234, 250),
                         arcade_rgb565(20, 34, 52), true, tw);
    }

    int base_lvl = g_ab.chapter * AB_CHAPTER_LEVELS;
    for (int i = 0; i < AB_CHAPTER_LEVELS; ++i) {
        int lvl = base_lvl + i;
        int col = i % 3, row = i / 3;
        int bx = 116 + col * 364;
        int by = 114 + row * 154;
        int bw = 320, bh = 132;
        arcade_fill_round_rect(bx + 4, by + 6, bw, bh, 18, arcade_rgb565(12, 26, 42), 130);
        uint16_t card_bg = g_ab.chapter == 1 ? arcade_rgb565(126, 62, 46) :
                           (g_ab.chapter == 2 ? arcade_rgb565(64, 72, 108) : arcade_rgb565(46, 134, 188));
        arcade_fill_round_rect(bx, by, bw, bh, 18, card_bg, 238);
        arcade_draw_round_rect_border(bx, by, bw, bh, 18, 3, arcade_rgb565(255, 234, 136), 235);

        arcade_draw_text(2, bx + 18, by + 18, k_ab_titles[lvl], arcade_rgb565(255, 252, 232), arcade_rgb565(18, 46, 74), false, 0);

        int stars = ps->ab_stars[lvl];
        char sline[32];
        snprintf(sline, sizeof(sline), "%s%s%s",
                 stars >= 1 ? "★ " : "☆ ", stars >= 2 ? "★ " : "☆ ", stars >= 3 ? "★" : "☆");
        arcade_draw_text(2, bx + 18, by + 58, sline,
                         stars > 0 ? arcade_rgb565(255, 224, 56) : arcade_rgb565(182, 214, 238),
                         arcade_rgb565(24, 42, 62), false, 0);

        int preview_anim = (i == 0) ? AB_ANIM_BIRD_RED : (i == 1 ? AB_ANIM_BIRD_BLUE :
                           (i == 2 ? AB_ANIM_BIRD_YELLOW : (i == 3 ? AB_ANIM_BIRD_BLACK :
                           (i == 4 ? AB_ANIM_BIRD_WHITE : AB_ANIM_PIG_KING))));
        arcade_blit_frame(preview_anim, 0, bx + bw - 52, by + 66, 255, false);
    }
    arcade_record_flush_y(0, PVZ_H);
}

static void render_modal(void)
{
    uint16_t *fb = arcade_frame();
    for (size_t i = 0; i < (size_t)PVZ_W * (size_t)PVZ_H; ++i) {
        uint16_t d = fb[i];
        fb[i] = (uint16_t)(((d & 0xE79Cu) >> 2) + ((d & 0xC718u) >> 3));
    }
    int cx = PVZ_W / 2, cy = PVZ_H / 2;
    int pw = 420, ph = 286, px = cx - pw / 2, py = cy - ph / 2;
    arcade_fill_round_rect(px, py, pw, ph, 20, arcade_rgb565(36, 78, 118), 246);
    arcade_draw_round_rect_border(px, py, pw, ph, 20, 3, arcade_rgb565(255, 224, 96), 235);

    if (g_ab.state == AB_STATE_PAUSED) {
        arcade_draw_text(2, px, py + 18, "已 暂 停", arcade_rgb565(255, 240, 128), arcade_rgb565(16, 32, 52), true, pw);
        draw_ab_btn(cx - 120, py + 70,  240, 40, "继续游戏", arcade_rgb565(56, 152, 64), arcade_rgb565(164, 248, 136), false);
        draw_ab_btn(cx - 120, py + 118, 240, 40, "重玩本关", arcade_rgb565(186, 118, 36), arcade_rgb565(255, 214, 118), false);
        draw_ab_btn(cx - 120, py + 166, 240, 40, "选关菜单", arcade_rgb565(64, 112, 168), arcade_rgb565(184, 224, 255), false);
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        draw_ab_btn(cx - 120, py + 214, 240, 40, "返回游戏大厅", arcade_rgb565(156, 54, 48), arcade_rgb565(246, 146, 132), false);
#endif
    } else if (g_ab.state == AB_STATE_WIN) {
        arcade_draw_text(2, px, py + 18, "关 卡 胜 利 ！", arcade_rgb565(255, 232, 74), arcade_rgb565(24, 42, 68), true, pw);
        char sline[32], sc[48];
        snprintf(sline, sizeof(sline), "%s%s%s",
                 g_ab.stars_earned >= 1 ? "★ " : "☆ ", g_ab.stars_earned >= 2 ? "★ " : "☆ ",
                 g_ab.stars_earned >= 3 ? "★" : "☆");
        if (g_ab.unused_bonus > 0) snprintf(sc, sizeof(sc), "总分 %d (余鸟+%d)", g_ab.score, g_ab.unused_bonus);
        else snprintf(sc, sizeof(sc), "总分 %d", g_ab.score);
        arcade_draw_text(2, px, py + 62, sline, arcade_rgb565(255, 218, 42), arcade_rgb565(32, 22, 8), true, pw);
        arcade_draw_text(1, px, py + 106, sc, arcade_rgb565(255, 252, 236), arcade_rgb565(18, 32, 48), true, pw);
        draw_ab_btn(cx - 148, py + 158, 138, 44, g_ab.level + 1 < AB_LEVEL_COUNT ? "下一关" : "重玩本关",
                    arcade_rgb565(56, 152, 64), arcade_rgb565(164, 248, 136), false);
        draw_ab_btn(cx + 10,  py + 158, 138, 44, "选关菜单", arcade_rgb565(186, 118, 36), arcade_rgb565(255, 214, 118), false);
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        draw_ab_btn(cx - 110, py + 216, 220, 42, "返回游戏大厅", arcade_rgb565(156, 54, 48), arcade_rgb565(246, 146, 132), false);
#endif
    } else {
        arcade_draw_text(2, px, py + 24, "差 一 点 点 ！", arcade_rgb565(255, 166, 112), arcade_rgb565(36, 18, 12), true, pw);
        char sc[48];
        snprintf(sc, sizeof(sc), "还剩 %d 只绿猪 · 得分 %d", ab_get_pigs_alive(), g_ab.score);
        arcade_draw_text(1, px, py + 84, sc, arcade_rgb565(246, 248, 255), arcade_rgb565(18, 32, 48), true, pw);
        draw_ab_btn(cx - 148, py + 152, 138, 44, "再来一次", arcade_rgb565(56, 152, 64), arcade_rgb565(164, 248, 136), false);
        draw_ab_btn(cx + 10,  py + 152, 138, 44, "选关菜单", arcade_rgb565(186, 118, 36), arcade_rgb565(255, 214, 118), false);
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        draw_ab_btn(cx - 110, py + 212, 220, 42, "返回游戏大厅", arcade_rgb565(156, 54, 48), arcade_rgb565(246, 146, 132), false);
#endif
    }
    arcade_record_flush_y(0, PVZ_H);
}

uint32_t ab_hud_hash(void)
{
    uint32_t h = 2166136261u;
    h = (h ^ (uint32_t)g_ab.level) * 16777619u;
    h = (h ^ (uint32_t)g_ab.score) * 16777619u;
    h = (h ^ (uint32_t)(g_ab.queue_idx * 2 + (g_ab.loaded ? 1 : 0))) * 16777619u;
    return h;
}

void ab_render_hud(void)
{
    char hud[80];
    ab_bird_kind_t cur = g_ab.queue_idx < g_ab.queue_total ? g_ab.queue[g_ab.queue_idx] : AB_BIRD_RED;
    snprintf(hud, sizeof(hud), "%s · 得分 %d   [%s]", k_ab_titles[g_ab.level], g_ab.score, bird_skill_hint(cur));
    arcade_draw_text(1, 20, 14, hud, arcade_rgb565(255, 250, 210), arcade_rgb565(20, 44, 72), false, 0);
    draw_ab_btn(1038, 12, 104, 38, "重玩", arcade_rgb565(184, 114, 32), arcade_rgb565(255, 218, 118), false);
    draw_ab_btn(1152, 12, 108, 38, "暂停", arcade_rgb565(46, 98, 146), arcade_rgb565(192, 232, 255), false);
}

void ab_render(bool need_full)
{
    if (g_ab.state == AB_STATE_MENU) {
        if (need_full) render_menu_full();
        return;
    }

    /* 1. Flight trail breadcrumbs */
    for (int i = 0; i < g_ab.trail_cnt; ++i) {
        int rad = (i & 1) ? 4 : 3;
        arcade_fill_ellipse(g_ab.trail_x[i], g_ab.trail_y[i], rad, rad, arcade_rgb565(255, 255, 255), 215, true);
    }

    /* 2. Waiting birds on left grass */
    for (int i = g_ab.queue_idx + 1; i < g_ab.queue_total; ++i) {
        int slot = i - (g_ab.queue_idx + 1);
        int wx = 116 - slot * 36;
        if (wx < 22) wx = 22;
        arcade_blit_frame(bird_anim(g_ab.queue[i]), 0, wx, AB_GROUND_Y - (int)bird_radius(g_ab.queue[i]), 255, true);
    }

    /* 3. Slingshot back prong -> back elastic band -> aiming arc -> bird -> pouch + front band -> front prong */
    arcade_blit_frame(AB_ANIM_SLING_BACK, 0, AB_SLING_X, AB_GROUND_Y + 4, 255, true);
    if (g_ab.loaded) {
        int bx = (int)g_ab.pull_x, by = (int)g_ab.pull_y;
        float pdx = g_ab.pull_x - (float)AB_SLING_X;
        float pdy = g_ab.pull_y - (float)AB_SLING_Y;
        float plen = sqrtf(pdx * pdx + pdy * pdy);
        int pouch_x = bx, pouch_y = by;
        if (plen > 4.0f) {
            pouch_x = bx + (int)(pdx * 13.0f / plen);
            pouch_y = by + (int)(pdy * 13.0f / plen);
        }
        arcade_draw_line_thick(AB_SLING_X + 14, AB_SLING_Y - 12, pouch_x, pouch_y, 3, arcade_rgb565(58, 30, 16), 255, true);
        arcade_draw_line_thick(AB_SLING_X - 16, AB_SLING_Y - 10, pouch_x, pouch_y, 3, arcade_rgb565(82, 44, 24), 255, true);

        /* Aiming trajectory dots when pulling */
        if (g_ab.pulling) {
            float vx = ((float)AB_SLING_X - g_ab.pull_x) * 8.6f;
            float vy = ((float)AB_SLING_Y - g_ab.pull_y) * 8.6f;
            for (int k = 1; k <= 14; ++k) {
                float t = (float)k * 0.085f;
                int px = (int)(g_ab.pull_x + vx * t);
                int py = (int)(g_ab.pull_y + vy * t + 0.5f * 540.0f * t * t);
                if (px > PVZ_W || py > AB_GROUND_Y) break;
                int rad = k < 5 ? 5 : (k < 10 ? 4 : 3);
                arcade_fill_ellipse(px, py, rad, rad, arcade_rgb565(255, 255, 255), 230, true);
            }
        }
        arcade_fill_ellipse(pouch_x, pouch_y, 7, 7, arcade_rgb565(64, 34, 18), 255, true);
        arcade_blit_frame(bird_anim(g_ab.queue[g_ab.queue_idx]), g_ab.pulling ? 1 : 0, bx, by, 255, true);
    }
    arcade_blit_frame(AB_ANIM_SLING_FRONT, 0, AB_SLING_X, AB_GROUND_Y + 4, 255, true);

    /* 4. Fortress blocks */
    for (int i = 0; i < AB_MAX_BLOCKS; ++i) {
        if (g_ab.blocks[i].alive) draw_block(&g_ab.blocks[i]);
    }

    /* 5. Green pigs */
    for (int i = 0; i < AB_MAX_PIGS; ++i) {
        const ab_pig_t *p = &g_ab.pigs[i];
        if (!p->alive) continue;
        int aid = (p->kind == AB_PIG_KING) ? AB_ANIM_PIG_KING :
                  (p->kind == AB_PIG_HELMET ? AB_ANIM_PIG_HELMET : AB_ANIM_PIG_SMALL);
        int bruised = (p->hp * 5 < p->max_hp * 3) ? 1 : 0;
        arcade_blit_frame(aid, bruised, (int)p->x, (int)p->y, 255, true);
    }

    /* 6. Flying projectiles */
    for (int i = 0; i < AB_MAX_PROJS; ++i) {
        const ab_proj_t *pr = &g_ab.projs[i];
        if (!pr->alive) continue;
        arcade_blit_frame(bird_anim(pr->kind), pr->kind == AB_BIRD_EGG ? 0 : 1, (int)pr->x, (int)pr->y, 255, true);
    }

    /* 7. Debris, poofs, score popups */
    for (int i = 0; i < AB_MAX_DEBRIS; ++i) {
        const ab_debris_t *dr = &g_ab.debris[i];
        if (!dr->alive) continue;
        arcade_fill_rect((int)dr->x - dr->sz / 2, (int)dr->y - dr->sz / 2, dr->sz, dr->sz, dr->color, 240);
        arcade_record_dirty((int)dr->x - dr->sz, (int)dr->y - dr->sz, (int)dr->x + dr->sz, (int)dr->y + dr->sz);
    }
    for (int i = 0; i < AB_MAX_POOFS; ++i) {
        const ab_poof_t *pf = &g_ab.poofs[i];
        if (!pf->alive) continue;
        uint8_t al = (uint8_t)(240u - (pf->age_ms * 220u) / (pf->dur_ms ? pf->dur_ms : 1u));
        arcade_blit_frame(pf->warm ? AB_ANIM_POOF_BOOM : AB_ANIM_POOF_WHITE, 0, pf->x, pf->y, al, true);
    }
    for (int i = 0; i < (int)(sizeof(g_ab.pops) / sizeof(g_ab.pops[0])); ++i) {
        const ab_pop_t *po = &g_ab.pops[i];
        if (!po->alive) continue;
        int py = po->y - (int)(po->age_ms / 18u);
        arcade_draw_text(1, po->x - 60, py, po->text, po->color, arcade_rgb565(20, 28, 12), true, 120);
        arcade_record_dirty(po->x - 64, py - 4, po->x + 64, py + 26);
    }

    /* 8. Modal overlays (live HUD cached in top 70px strip for 58.6 FPS!) */
    if (g_ab.state == AB_STATE_PAUSED || g_ab.state == AB_STATE_WIN || g_ab.state == AB_STATE_LOSE) {
        ab_render_hud();
        render_modal();
    }
}

void ab_pointer_down(int x, int y)
{
    if (g_ab.state == AB_STATE_MENU) {
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        if (in_box(x, y, 18, 12, 160, 56)) {
            arcade_switch_app(ARCADE_APP_HUB);
            return;
        }
#endif
        if (in_box(x, y, 1126, 12, 138, 56)) {
            arcade_toggle_mute();
            arcade_mark_full_redraw();
            return;
        }
        for (int ch = 0; ch < AB_CHAPTER_COUNT; ++ch) {
            int tx = 310 + ch * 224;
            if (in_box(x, y, tx, 60, 208, 44)) {
                g_ab.chapter = ch;
                pvz_sound_play_id(AB_SFX_CHIRP);
                arcade_mark_full_redraw();
                return;
            }
        }
        int base_lvl = g_ab.chapter * AB_CHAPTER_LEVELS;
        for (int i = 0; i < AB_CHAPTER_LEVELS; ++i) {
            int bx = 116 + (i % 3) * 364;
            int by = 114 + (i / 3) * 154;
            if (in_box(x, y, bx, by, 320, 132)) {
                ab_start_level(base_lvl + i);
                return;
            }
        }
        return;
    }

    int cx = PVZ_W / 2, py = PVZ_H / 2 - 143;
    if (g_ab.state == AB_STATE_PAUSED) {
        if (in_box(x, y, cx - 120, py + 70, 240, 40)) {
            g_ab.state = AB_STATE_PLAY;
            pvz_sound_set_ducked(false);
            arcade_mark_full_redraw();
        } else if (in_box(x, y, cx - 120, py + 118, 240, 40)) {
            ab_start_level(g_ab.level);
        } else if (in_box(x, y, cx - 120, py + 166, 240, 40)) {
            g_ab.state = AB_STATE_MENU;
            arcade_mark_full_redraw();
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        } else if (in_box(x, y, cx - 120, py + 214, 240, 40)) {
            arcade_switch_app(ARCADE_APP_HUB);
#endif
        }
        return;
    }

    if (g_ab.state == AB_STATE_WIN) {
        if (in_box(x, y, cx - 148, py + 158, 138, 44)) {
            ab_start_level(g_ab.level + 1 < AB_LEVEL_COUNT ? g_ab.level + 1 : g_ab.level);
        } else if (in_box(x, y, cx + 10, py + 158, 138, 44)) {
            g_ab.state = AB_STATE_MENU;
            arcade_mark_full_redraw();
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        } else if (in_box(x, y, cx - 110, py + 216, 220, 42)) {
            arcade_switch_app(ARCADE_APP_HUB);
#endif
        }
        return;
    }

    if (g_ab.state == AB_STATE_LOSE) {
        if (in_box(x, y, cx - 148, py + 152, 138, 44)) {
            ab_start_level(g_ab.level);
        } else if (in_box(x, y, cx + 10, py + 152, 138, 44)) {
            g_ab.state = AB_STATE_MENU;
            arcade_mark_full_redraw();
#if !defined(PVZ_BOOT_APP) || (PVZ_BOOT_APP == 0)
        } else if (in_box(x, y, cx - 110, py + 212, 220, 42)) {
            arcade_switch_app(ARCADE_APP_HUB);
#endif
        }
        return;
    }

    /* HUD buttons */
    if (in_box(x, y, 1034, 8, 112, 48)) { ab_start_level(g_ab.level); return; }
    if (in_box(x, y, 1148, 8, 118, 48)) {
        g_ab.state = AB_STATE_PAUSED;
        pvz_sound_set_ducked(true);
        arcade_mark_full_redraw();
        return;
    }

    /* Start pulling slingshot if bird is loaded and touch is near slingshot */
    if (g_ab.loaded) {
        int dx = x - AB_SLING_X, dy = y - AB_SLING_Y;
        if (dx * dx + dy * dy <= 110 * 110) {
            g_ab.pulling = true;
            ab_pointer_move(x, y);
            pvz_sound_play_id(AB_SFX_STRETCH);
            return;
        }
    }

    /* Otherwise, mid-air tap activates current flying bird's skill! */
    if (any_proj_alive()) {
        activate_midair_skill();
    }
}

void ab_pointer_move(int x, int y)
{
    if (g_ab.state != AB_STATE_PLAY || !g_ab.pulling) return;
    float dx = (float)(x - AB_SLING_X);
    float dy = (float)(y - AB_SLING_Y);
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist > (float)AB_MAX_PULL) {
        dx = dx * (float)AB_MAX_PULL / dist;
        dy = dy * (float)AB_MAX_PULL / dist;
    }
    g_ab.pull_x = (float)AB_SLING_X + dx;
    g_ab.pull_y = (float)AB_SLING_Y + dy;
    if (g_ab.pull_y > (float)(AB_GROUND_Y - 18)) g_ab.pull_y = (float)(AB_GROUND_Y - 18);
}

void ab_pointer_up(int x, int y)
{
    (void)x; (void)y;
    if (g_ab.state != AB_STATE_PLAY || !g_ab.pulling) return;
    g_ab.pulling = false;
    float dx = (float)AB_SLING_X - g_ab.pull_x;
    float dy = (float)AB_SLING_Y - g_ab.pull_y;
    float pull = sqrtf(dx * dx + dy * dy);
    if (pull < 16.0f) {
        g_ab.pull_x = (float)AB_SLING_X;
        g_ab.pull_y = (float)AB_SLING_Y;
        return;
    }
    g_ab.loaded = false;
    g_ab.settle_ms = 0;
    g_ab.trail_cnt = 0;
    g_ab.trail_tick_ms = 0;
    ab_bird_kind_t k = g_ab.queue[g_ab.queue_idx];
    g_ab.projs[0] = (ab_proj_t){
        .alive = true, .kind = k,
        .x = g_ab.pull_x, .y = g_ab.pull_y, .r = bird_radius(k),
        .vx = dx * 8.6f, .vy = dy * 8.6f,
        .skill_used = false, .impacted = false, .age_ms = 0, .impact_ms = 0
    };
    pvz_sound_play_id(AB_SFX_LAUNCH);
}

void ab_pointer_cancel(void)
{
    g_ab.pulling = false;
    g_ab.pull_x = (float)AB_SLING_X;
    g_ab.pull_y = (float)AB_SLING_Y;
}
