#include "pvz.h"
#include "pvz_game.h"
#include "pvz_sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d check failed: %s\n", __FILE__, __LINE__, #expr); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static uint16_t g_lv_fb[PVZ_W * PVZ_H];

static unsigned flushes;

static void dummy_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    (void)area;
    (void)px_map;
    ++flushes;
    lv_display_flush_ready(disp);
}

static void save_ppm(const char *path, const uint16_t *fb)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return;
    fprintf(fp, "P6\n%d %d\n255\n", PVZ_W, PVZ_H);
    uint8_t row[PVZ_W * 3];
    for (int y = 0; y < PVZ_H; ++y) {
        const uint16_t *src = fb + y * PVZ_W;
        for (int x = 0; x < PVZ_W; ++x) {
            uint16_t c = src[x];
            row[x * 3 + 0] = (uint8_t)(((c >> 11) & 31u) * 255u / 31u);
            row[x * 3 + 1] = (uint8_t)(((c >> 5) & 63u) * 255u / 63u);
            row[x * 3 + 2] = (uint8_t)((c & 31u) * 255u / 31u);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
}

static void tap_card(int slot)
{
    pvz_tap(PVZ_CARD_X0 + slot * PVZ_CARD_STEP + PVZ_CARD_W / 2, PVZ_CARD_Y0 + PVZ_CARD_H / 2);
}

static void tap_tile(int row, int col)
{
    pvz_tap(PVZ_LAWN_X0 + col * PVZ_CELL_W + PVZ_CELL_W / 2,
            PVZ_LAWN_Y0 + row * PVZ_CELL_H + PVZ_CELL_H / 2);
}

static void advance_ms(uint32_t total_ms)
{
    for (uint32_t t = 0; t < total_ms; t += 40u) {
        lv_tick_inc(40u);
        pvz_step(40u);
    }
    lv_refr_now(NULL);
}

static void snap(const char *dir, const char *name)
{
    if (!dir) return;
    char path[256];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    lv_refr_now(NULL);
    save_ppm(path, g_lv_fb);
    printf("[PvZTest] saved %s\n", path);
}

static void check_idle(void)
{
    lv_refr_now(NULL);
    unsigned before = flushes;
    advance_ms(200);
    CHECK(flushes == before);
}

static void check_guide_cache(void)
{
    /* Compare the incremental frame with a forced repaint at the same tick. */
    static uint16_t incremental[PVZ_W * PVZ_H];
    pvz_step(0);
    memcpy(incremental, pvz_framebuffer(), sizeof(incremental));
    pvz_toggle_pause();
    pvz_toggle_pause();
    pvz_render_now();
    int n = 0;
    for (int i = 0; i < PVZ_W * PVZ_H; ++i) {
        if (incremental[i] == pvz_framebuffer()[i]) continue;
        if (!n) fprintf(stderr, "Incremental mismatch at (%d,%d): %04x vs %04x\n",
                        i % PVZ_W, i / PVZ_W, incremental[i], pvz_framebuffer()[i]);
        ++n;
    }
    CHECK(n == 0);
}

static void check_timing(void)
{
    pvz_game_t g = {0};
    pvz_game_init(&g, PVZ_STAGE_ENDLESS);
    for (int wave = 1; wave <= 100; ++wave) {
        g.next_spawn_ms = 1;
        pvz_game_step(&g, 10);
        CHECK(g.wave_index == wave);
        if (wave >= 20 && ((wave + 1) % 4 != 0)) CHECK(g.next_spawn_ms == 14000);
        memset(g.zombies, 0, sizeof(g.zombies));
    }

    /* Official Stage 1-1 pacing: 18s grace period, single-zombie opening, early-clear speedup. */
    pvz_game_init(&g, PVZ_STAGE_DAY_1);
    CHECK(g.banner_kind == 3 && g.banner_ms == 2200u);
    CHECK(g.total_planned == 17 && g.next_spawn_ms == 18000);
    for (int i = 0; i < 150; ++i) pvz_game_step(&g, 80); /* 12s */
    CHECK(g.wave_index == 0 && pvz_game_count_zombies(&g) == 0);
    for (int i = 0; i < 80; ++i) pvz_game_step(&g, 80);  /* +6.4s => 18.4s */
    CHECK(g.wave_index == 1 && pvz_game_count_zombies(&g) == 1 && g.next_spawn_ms > 20000);
    memset(g.zombies, 0, sizeof(g.zombies));
    pvz_game_step(&g, 10);
    CHECK(g.next_spawn_ms <= 3500);

    /* Offscreen zombie non-shooting + SnowPea 9000ms chill */
    pvz_game_init(&g, PVZ_STAGE_DAY_1);
    g.sun = 500;
    CHECK(pvz_game_select_card(&g, PVZ_PLANT_SNOWPEA));
    CHECK(pvz_game_plant_at(&g, 0, 0));
    g.grid[0][0].action_ms = 0;
    g.zombies[0] = (pvz_zombie_t){.alive=true, .kind=PVZ_ZOMBIE_NORMAL, .row=0, .hp=200, .x=(float)(PVZ_W + 20)};
    pvz_game_step(&g, 20);
    CHECK(!g.bullets[0].alive); /* Must NOT shoot offscreen zombie */
    g.zombies[0].x = (float)(PVZ_W - 24);
    pvz_game_step(&g, 20);
    CHECK(g.bullets[0].alive && g.bullets[0].ice);
    g.bullets[0].x = g.zombies[0].x - 4.0f;
    pvz_game_step(&g, 10);
    CHECK(!g.bullets[0].alive && g.zombies[0].chill_ms >= 8900u);

    /* Same 80 ms, different frame schedules. A single long frame used to
     * skip both the projectile collision and the first mower contact. */
    const int slices[] = {1, 2, 4, 8, 16};
    for (size_t i = 0; i < sizeof(slices) / sizeof(slices[0]); ++i) {
        pvz_game_init(&g, 0);
        g.speed_x = 2;
        g.zombies[0] = (pvz_zombie_t){.alive=true, .hp=200, .x=500};
        g.bullets[0] = (pvz_bullet_t){.alive=true, .x=474, .vx=360, .dmg=20};
        g.zombies[1] = (pvz_zombie_t){.alive=true, .row=1, .hp=200, .x=242.6f};
        for (int j = 0; j < slices[i]; ++j) pvz_game_step(&g, 80 / slices[i]);
        CHECK(g.clock_ms == 160 && g.banner_ms == 2120);
        CHECK(!g.bullets[0].alive && g.zombies[0].hp == 180);
        CHECK(g.mowers[1].running && !g.zombies[1].hp);
    }
}

int main(int argc, char **argv)
{
    const char *shot_dir = (argc > 1) ? argv[1] : NULL;

    /* USB preflight only has the first 32 KiB, not the full sprite file. */
    uint8_t prefix[32768];
    FILE *atlas = fopen("pvz_sprites.bin", "rb");
    CHECK(atlas && fread(prefix, 1, sizeof(prefix), atlas) == sizeof(prefix));
    CHECK(fseek(atlas, 0, SEEK_END) == 0);
    long size = ftell(atlas);
    fclose(atlas);
    CHECK(size > 0 && pvz_validate_art("sprites.bin", prefix, sizeof(prefix), (size_t)size));
    CHECK(!pvz_validate_art("sprites.bin", prefix, 16, (size_t)size));
    memset(prefix + 16 + PVZ_ANIM_COUNT * 8, 0xff, 8);
    CHECK(!pvz_validate_art("sprites.bin", prefix, sizeof(prefix), (size_t)size));

    FILE *bgm_f = fopen("pvz_bgm.bin", "rb");
    CHECK(bgm_f && fread(prefix, 1, sizeof(prefix), bgm_f) == sizeof(prefix));
    CHECK(fseek(bgm_f, 0, SEEK_END) == 0);
    long bgm_sz = ftell(bgm_f);
    fclose(bgm_f);
    CHECK(bgm_sz > 0 && pvz_validate_art("bgm.bin", prefix, sizeof(prefix), (size_t)bgm_sz));
    prefix[4] = 99; /* corrupt version */
    CHECK(!pvz_validate_art("bgm.bin", prefix, sizeof(prefix), (size_t)bgm_sz));
    check_timing();
    lv_init();
    lv_display_t *disp = lv_display_create(PVZ_W, PVZ_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, g_lv_fb, NULL, sizeof(g_lv_fb), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp, dummy_flush);

    lv_obj_t *root = pvz_create(lv_screen_active());
    CHECK(root != NULL);

    pvz_stats_t st;
    pvz_get_stats(&st);
    CHECK(st.art_ready && st.bg_ready && st.in_menu);

    /* 1. Capture Official Tombstone Main Menu */
    pvz_render_now();
    snap(shot_dir, "official_main_menu");
    check_idle();

    /* Tap Adventure Mode on the tombstone -> enters 1-1 Day Lawn */
    pvz_tap(1030, 148);
    pvz_get_stats(&st);
    CHECK(!st.in_menu && st.stage == PVZ_STAGE_DAY_1 && st.sun == 125);

    /* Plant SunFlower (0,0) + WallNut (2,4), then shovel WallNut */
    tap_card(0); tap_tile(0, 0);
    tap_card(2); tap_tile(2, 4);
    pvz_get_stats(&st);
    CHECK(st.plants_alive == 2 && st.sun == 25);

    pvz_tap(PVZ_SHOVEL_X + 35, PVZ_SHOVEL_Y + 20);
    tap_tile(2, 4);
    pvz_get_stats(&st);
    CHECK(st.plants_alive == 1);

    /* Advance, collect suns, plant Peashooter & WallNut, capture Day Battle */
    advance_ms(14000u);
    for (int y = PVZ_LAWN_Y0 + 20; y < PVZ_LAWN_Y1; y += 34) {
        for (int x = PVZ_LAWN_X0 + 20; x < PVZ_LAWN_X1; x += 46) pvz_tap(x, y);
    }
    advance_ms(1200u);
    tap_card(1); tap_tile(1, 1);
    tap_card(2); tap_tile(1, 4);
    tap_card(5); tap_tile(3, 3);
    advance_ms(8500u);
    pvz_get_stats(&st);
    CHECK(st.zombies_alive >= 1);
    snap(shot_dir, "official_day_battle");

    /* 3. Tap top-right carved stone "菜单" button -> Official Tombstone Pause Menu */
    pvz_tap(PVZ_MENU_BTN_X + 40, PVZ_MENU_BTN_Y + 20);
    pvz_get_stats(&st);
    CHECK(st.paused);
    pvz_render_now();
    snap(shot_dir, "official_tombstone_pause");
    check_idle();

    /* Resume from bottom base of tombstone */
    pvz_tap(PVZ_W / 2, 358);
    pvz_get_stats(&st);
    CHECK(!st.paused);

    /* 4. Night stage with Squash (slot 9 directly in top SeedBank!) */
    pvz_set_stage(PVZ_STAGE_NIGHT_1);
    tap_card(0); tap_tile(0, 0);
    tap_card(9); tap_tile(2, 3);
    advance_ms(19500u);
    pvz_get_stats(&st);
    CHECK(st.stage == PVZ_STAGE_NIGHT_1 && st.zombies_alive >= 1);
    snap(shot_dir, "official_night_battle");

    /* 5. Drag-to-Plant, Drag-to-Shovel, Tap-to-Select, and Swipe-Sun checks */
    pvz_set_stage(PVZ_STAGE_DAY_1);
    {
        int card0_x = PVZ_CARD_X0 + PVZ_CARD_W / 2, card0_y = PVZ_CARD_Y0 + PVZ_CARD_H / 2;
        int tile_x = PVZ_LAWN_X0 + 2 * PVZ_CELL_W + PVZ_CELL_W / 2;
        int tile_y = PVZ_LAWN_Y0 + 1 * PVZ_CELL_H + PVZ_CELL_H / 2;
        /* Drag Sunflower from card slot 0 -> tile (1,2) */
        pvz_pointer_down(card0_x, card0_y);
        pvz_pointer_move(tile_x, tile_y);
        advance_ms(40);
        snap(shot_dir, "drag_preview");
        pvz_pointer_up(tile_x, tile_y);
        pvz_get_stats(&st);
        CHECK(st.plants_alive == 1 && st.sun == 75);

        /* Forgiving Row-4 bottom-edge drag drop (y=448 > PVZ_LAWN_Y1=440 snaps to Row 4) */
        int card5_x = PVZ_CARD_X0 + 5 * PVZ_CARD_STEP + PVZ_CARD_W / 2; /* PotatoMine (25 sun) */
        pvz_pointer_down(card5_x, card0_y);
        pvz_pointer_move(tile_x, PVZ_H - 4);
        advance_ms(40);
        pvz_pointer_up(tile_x, PVZ_H - 4);
        pvz_get_stats(&st);
        CHECK(st.plants_alive == 2 && st.sun == 50);

        /* Drag Shovel -> tile (1,2) to dig it up */
        pvz_pointer_down(PVZ_SHOVEL_X + 35, PVZ_SHOVEL_Y + 20);
        pvz_pointer_move(tile_x, tile_y);
        advance_ms(40);
        pvz_pointer_up(tile_x, tile_y);
        pvz_get_stats(&st);
        CHECK(st.plants_alive == 1);

        /* Quick tap card 2 (WallNut) without dragging -> stays selected -> tap tile plants it */
        int card2_x = PVZ_CARD_X0 + 2 * PVZ_CARD_STEP + PVZ_CARD_W / 2;
        pvz_pointer_down(card2_x, card0_y);
        pvz_pointer_up(card2_x, card0_y);
        pvz_pointer_down(tile_x, tile_y);
        pvz_pointer_up(tile_x, tile_y);
        pvz_get_stats(&st);
        CHECK(st.plants_alive == 2 && st.sun == 0);

        /* Clicking unaffordable card triggers PVZ_SFX_BUZZER */
        uint32_t c_before[PVZ_SFX_COUNT], c_after[PVZ_SFX_COUNT];
        pvz_sound_get_counts(c_before);
        int card4_x = PVZ_CARD_X0 + 4 * PVZ_CARD_STEP + PVZ_CARD_W / 2; /* Repeater (200 sun) */
        pvz_pointer_down(card4_x, card0_y);
        pvz_pointer_up(card4_x, card0_y);
        pvz_sound_get_counts(c_after);
        CHECK(c_after[PVZ_SFX_BUZZER] == c_before[PVZ_SFX_BUZZER] + 1u);

        /* Swipe across lawn to sweep falling sky sun */
        advance_ms(6000);
        pvz_pointer_down(PVZ_LAWN_X0 + 20, PVZ_LAWN_Y0 + 20);
        for (int y = PVZ_LAWN_Y0 + 20; y < PVZ_LAWN_Y1; y += 36) {
            for (int x = PVZ_LAWN_X0 + 20; x < PVZ_LAWN_X1; x += 48) {
                pvz_pointer_move(x, y);
            }
        }
        pvz_pointer_up(PVZ_LAWN_X1 - 20, PVZ_LAWN_Y1 - 20);
        advance_ms(1200);
        pvz_get_stats(&st);
        CHECK(st.sun >= 25);
    }

    /* 6. Verify 3-beat Ready-Set-Plant banner & hot reload */
    pvz_set_stage(PVZ_STAGE_DAY_1);
    advance_ms(200);
    advance_ms(700);
    advance_ms(700);
    advance_ms(800);
    CHECK(pvz_reload_assets());
    CHECK(pvz_sound_bgm_ready());

    pvz_set_stage(PVZ_STAGE_DAY_1);
    tap_card(0);
    tap_tile(2, 3);
    tap_card(2);
    advance_ms(9000);
    check_guide_cache();
    pvz_tap(PVZ_SHOVEL_X + 35, PVZ_SHOVEL_Y + 20);
    advance_ms(100);
    check_guide_cache();
    tap_tile(2, 3);
    advance_ms(100);
    check_guide_cache();

    int16_t pcm[256];
    CHECK(pvz_sound_bgm_ready());
    /* Verify BGM produces real non-zero audio even with zero SFX triggered */
    pvz_sound_set_bgm(PVZ_BGM_DAY);
    int bgm_peak = 0;
    for (int blk = 0; blk < 20; ++blk) {
        pvz_sound_mix_pcm(pcm, 256);
        for (int i = 0; i < 256; ++i) if (abs(pcm[i]) > bgm_peak) bgm_peak = abs(pcm[i]);
    }
    CHECK(bgm_peak > 400);

    pvz_sound_play(PVZ_SFX_BOOM);
    pvz_sound_play(PVZ_SFX_ARMOR_METAL);
    pvz_sound_play(PVZ_SFX_READY_SET);
    int peak = 0;
    for (int blk = 0; blk < 12; ++blk) {
        pvz_sound_mix_pcm(pcm, 256);
        for (int i = 0; i < 256; ++i) if (abs(pcm[i]) > peak) peak = abs(pcm[i]);
    }
    CHECK(peak > 1500);

    /* Verify armor-hit & newspaper-mad SFX routing */
    {
        uint32_t cb[PVZ_SFX_COUNT], ca[PVZ_SFX_COUNT];
        pvz_game_t g = {0};
        pvz_game_init(&g, PVZ_STAGE_DAY_3);
        pvz_sound_get_counts(cb);
        g.zombies[0] = (pvz_zombie_t){.alive=true, .kind=PVZ_ZOMBIE_BUCKET, .row=0, .hp=200, .armor_hp=1050, .x=500};
        g.bullets[0] = (pvz_bullet_t){.alive=true, .row=0, .x=496, .vx=360, .dmg=20};
        g.zombies[1] = (pvz_zombie_t){.alive=true, .kind=PVZ_ZOMBIE_CONE, .row=1, .hp=200, .armor_hp=360, .x=500};
        g.bullets[1] = (pvz_bullet_t){.alive=true, .row=1, .x=496, .vx=360, .dmg=20};
        g.zombies[2] = (pvz_zombie_t){.alive=true, .kind=PVZ_ZOMBIE_NEWSPAPER, .row=2, .hp=200, .armor_hp=15, .x=500};
        g.bullets[2] = (pvz_bullet_t){.alive=true, .row=2, .x=496, .vx=360, .dmg=20};
        pvz_game_step(&g, 10);
        pvz_sound_get_counts(ca);
        CHECK(ca[PVZ_SFX_ARMOR_METAL] == cb[PVZ_SFX_ARMOR_METAL] + 1u);
        CHECK(ca[PVZ_SFX_ARMOR_PLASTIC] == cb[PVZ_SFX_ARMOR_PLASTIC] + 1u);
        CHECK(ca[PVZ_SFX_NEWS_MAD] == cb[PVZ_SFX_NEWS_MAD] + 1u && g.zombies[2].enraged);
    }

    pvz_destroy();
    lv_display_delete(disp);
    printf("[PvZTest] ALL OFFICIAL-UI CHECKS PASSED (audio peak=%d)\n", peak);
    return 0;
}
