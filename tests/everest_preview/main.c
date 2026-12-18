#include "everest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void save_ppm(const char *path, const uint16_t *fb)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "failed to open %s\n", path);
        return;
    }
    fprintf(fp, "P6\n%d %d\n255\n", EVEREST_W, EVEREST_H);
    uint8_t row[EVEREST_W * 3];
    for (int y = 0; y < EVEREST_H; ++y) {
        const uint16_t *src = fb + y * EVEREST_W;
        for (int x = 0; x < EVEREST_W; ++x) {
            uint16_t c = src[x];
            uint8_t r = (uint8_t)((c >> 8) & 0xF8);
            uint8_t g = (uint8_t)((c >> 3) & 0xFC);
            uint8_t b = (uint8_t)((c << 3) & 0xF8);
            row[x * 3 + 0] = (uint8_t)(r | (r >> 5));
            row[x * 3 + 1] = (uint8_t)(g | (g >> 6));
            row[x * 3 + 2] = (uint8_t)(b | (b >> 5));
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
}

static void write_rgb24_frame(FILE *fp, const uint16_t *fb, uint8_t *row)
{
    for (int y = 0; y < EVEREST_H; ++y) {
        const uint16_t *src = fb + y * EVEREST_W;
        for (int x = 0; x < EVEREST_W; ++x) {
            uint16_t c = src[x];
            uint8_t r = (uint8_t)((c >> 8) & 0xF8);
            uint8_t g = (uint8_t)((c >> 3) & 0xFC);
            uint8_t b = (uint8_t)((c << 3) & 0xF8);
            row[x * 3 + 0] = (uint8_t)(r | (r >> 5));
            row[x * 3 + 1] = (uint8_t)(g | (g >> 6));
            row[x * 3 + 2] = (uint8_t)(b | (b >> 5));
        }
        fwrite(row, 1, (size_t)EVEREST_W * 3u, fp);
    }
}

static int render_video_raw(everest_state_t *st, uint16_t *fb, const char *path)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "failed to open %s\n", path);
        return 1;
    }
    uint8_t *row = (uint8_t *)malloc((size_t)EVEREST_W * 3u);
    if (!row) { fclose(fp); return 1; }

    everest_weather_t w;
    memset(&w, 0, sizeof(w));
    w.valid = true;
    w.wifi_online = true;
    w.temp_c = -50.2f;
    w.pressure_hpa = 304.7f;
    w.wind_ms = 3.6f;
    w.cloud_pct = 36;
    snprintf(w.updated_hm, sizeof(w.updated_hm), "11:10");
    w.clock_valid = true;
    w.year = 2026; w.month = 12; w.day = 15;
    w.hour = 11; w.minute = 10; w.second = 0;

    everest_engine_set_auto_parallax(st, true);
    everest_engine_set_hud(st, false);

    /* 360 frames @ 30 FPS = 12.0 seconds showcase:
     *   0..119  (0.0s..4.0s): Pure Naked-Eye 3D Alpenglow + drifting sea of clouds & wind plume
     * 120..224  (4.0s..7.5s): Tap -> smooth fade-in of Real-Time Everest Weather HUD (live ticking clock)
     * 225..294  (7.5s..9.8s): Touch drag 3D orbit (left -> right) showing deep parallax & shadowbox walls
     * 295..359 (9.8s..12.0s): Swipe open Settings Drawer -> toggle parallax and reset
     */
    const int total_frames = 360;
    for (int f = 0; f < total_frames; ++f) {
        w.second = f / 30;
        everest_engine_set_weather(st, &w);

        if (f == 120) {
            /* Light tap toggles HUD on */
            everest_engine_touch(st, 640, 226, EVEREST_TOUCH_DOWN);
            everest_engine_touch(st, 640, 226, EVEREST_TOUCH_UP);
        } else if (f == 225) {
            /* Hide HUD cleanly before dramatic 3D touch orbit */
            everest_engine_touch(st, 640, 226, EVEREST_TOUCH_DOWN);
            everest_engine_touch(st, 640, 226, EVEREST_TOUCH_UP);
        } else if (f == 235) {
            everest_engine_touch(st, 640, 220, EVEREST_TOUCH_DOWN);
        } else if (f > 235 && f <= 265) {
            int tx = 640 + (f - 235) * 9;
            int ty = 220 + (f - 235) * 2;
            everest_engine_touch(st, tx, ty, EVEREST_TOUCH_MOVE);
        } else if (f > 265 && f <= 292) {
            int tx = 910 - (f - 265) * 16;
            int ty = 280 - (f - 265) * 3;
            everest_engine_touch(st, tx, ty, EVEREST_TOUCH_MOVE);
        } else if (f == 293) {
            everest_engine_touch(st, 478, 199, EVEREST_TOUCH_UP);
        } else if (f == 302) {
            /* Swipe open Settings Drawer */
            everest_engine_touch(st, 12, 220, EVEREST_TOUCH_DOWN);
            everest_engine_touch(st, 140, 220, EVEREST_TOUCH_MOVE);
            everest_engine_touch(st, 140, 220, EVEREST_TOUCH_UP);
        } else if (f == 322) {
            /* Toggle auto parallax and reset the view */
            everest_engine_touch(st, 90, 184, EVEREST_TOUCH_DOWN);
            everest_engine_touch(st, 90, 184, EVEREST_TOUCH_UP);
        } else if (f == 342) {
            everest_engine_touch(st, 230, 184, EVEREST_TOUCH_DOWN);
            everest_engine_touch(st, 230, 184, EVEREST_TOUCH_UP);
        }

        everest_engine_step(st, 33);
        everest_engine_render(st, fb);
        write_rgb24_frame(fp, fb, row);
    }

    free(row);
    fclose(fp);
    printf("[PC Preview] Rendered %d frames (1280x452 @ 30fps) to %s\n", total_frames, path);
    return 0;
}

int main(int argc, char **argv)
{
    everest_state_t *st = everest_engine_create();
    if (!st) {
        fprintf(stderr, "everest_engine_create failed\n");
        return 1;
    }

    uint16_t *fb = (uint16_t *)malloc((size_t)EVEREST_W * EVEREST_H * sizeof(uint16_t));
    if (!fb) return 1;

    if (argc >= 3 && strcmp(argv[1], "--video") == 0) {
        int rc = render_video_raw(st, fb, argv[2]);
        free(fb);
        everest_engine_destroy(st);
        return rc;
    }

    everest_weather_t w;
    memset(&w, 0, sizeof(w));
    w.valid = true;
    w.wifi_online = true;
    w.temp_c = -43.4f;
    w.pressure_hpa = 313.9f;
    w.wind_ms = 3.1f;
    w.cloud_pct = 38;
    snprintf(w.updated_hm, sizeof(w.updated_hm), "20:15");
    w.clock_valid = true;
    w.year = 2026; w.month = 12; w.day = 15;
    w.hour = 20; w.minute = 15; w.second = 9;
    everest_engine_set_weather(st, &w);

    /* Benchmark 20 frames */
    clock_t t0 = clock();
    for (int i = 0; i < 20; ++i) {
        everest_engine_step(st, 33);
        everest_engine_render(st, fb);
    }
    double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC / 20.0;
    printf("[PC Preview] avg render: %.2f ms/frame\n", ms);

    /* 1. Pure Alpenglow (HUD hidden, center angle) */
    everest_engine_set_hud(st, false);
    everest_engine_set_camera(st, 0.0f, 0.0f, 0.0f, 0.0f);
    for (int i = 0; i < 12; ++i) everest_engine_step(st, 50);
    everest_engine_render(st, fb);
    save_ppm("everest_pure.ppm", fb);

    /* 2. Alpenglow + Live Weather HUD (matches Xiaohongshu 00:18 frame) */
    everest_engine_set_hud(st, true);
    for (int i = 0; i < 12; ++i) everest_engine_step(st, 50);
    everest_engine_render(st, fb);
    save_ppm("everest_hud.ppm", fb);

    /* 3. Strong 3D Parallax Left-Orbit angle (pure view) */
    everest_engine_set_hud(st, false);
    everest_engine_set_camera(st, -13.5f, 3.5f, 0.18f, -0.02f);
    for (int i = 0; i < 12; ++i) everest_engine_step(st, 50);
    everest_engine_render(st, fb);
    save_ppm("everest_orbit_left.ppm", fb);

    /* 4. Settings Drawer open */
    everest_engine_set_camera(st, 6.0f, -1.5f, -0.08f, 0.0f);
    everest_engine_touch(st, 12, 220, EVEREST_TOUCH_DOWN);
    everest_engine_touch(st, 140, 220, EVEREST_TOUCH_MOVE);
    everest_engine_touch(st, 140, 220, EVEREST_TOUCH_UP);
    for (int i = 0; i < 12; ++i) everest_engine_step(st, 50);
    everest_engine_render(st, fb);
    save_ppm("everest_drawer.ppm", fb);

    printf("[PC Preview] Saved 4 preview PPMs successfully.\n");
    free(fb);
    everest_engine_destroy(st);
    return 0;
}
