#include "pvz.h"
#include <stdio.h>
#include <stdlib.h>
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

int main(void)
{
    lv_init();
    lv_display_t *disp = lv_display_create(PVZ_W, PVZ_H);
    CHECK(disp);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, g_lv_fb, NULL, sizeof(g_lv_fb), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp, dummy_flush);
    CHECK(pvz_create(lv_screen_active()));
    for (int i = 0; i < 2; ++i) {
        pvz_stats_t stats = {0};
        pvz_get_stats(&stats);
        CHECK(stats.art_ready && stats.bg_ready);
        for (int frame = 0; frame < 30; ++frame) {
            lv_tick_inc(33);
            pvz_step(33);
            lv_refr_now(disp);
        }
        CHECK(flushes && pvz_framebuffer());
        CHECK(pvz_reload_assets());
    }
    pvz_destroy();
    lv_display_delete(disp);
    puts("RGB565 frame and asset reload OK");
    return 0;
}
