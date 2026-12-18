#ifndef DEVKIT_ARCADE_RUNTIME_H
#define DEVKIT_ARCADE_RUNTIME_H

#include "pvz.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ARCADE_APP_HUB = 0,
    ARCADE_APP_PVZ = 1,
    ARCADE_APP_FN  = 2,
    ARCADE_APP_AB  = 3,
    ARCADE_APP_COUNT
} arcade_app_t;

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint8_t  muted;
    uint8_t  max_stage_cleared;
    uint16_t best_endless_wave;
    uint16_t fn_best_classic;
    uint16_t fn_best_zen;
    uint16_t fn_best_arcade;
    uint8_t  fn_trials_mask;
    uint8_t  fn_blade_style;
    uint8_t  pvz_bowling_cleared;
    uint8_t  reserved;
    uint8_t  ab_stars[18];
    uint32_t ab_best_score;
    uint32_t checksum;
} arcade_persist_t;

/* App switching & persistence */
void arcade_switch_app(arcade_app_t app);
arcade_app_t arcade_current_app(void);
arcade_persist_t *arcade_persist(void);
void arcade_persist_save(void);

/* Shared RGB565 framebuffer & dirty-rect helpers (used by Hub, Fruit Ninja, Angry Birds) */
uint16_t *arcade_frame(void);
uint16_t *arcade_bg(void);
void arcade_record_dirty(int x0, int y0, int x1, int y1);
void arcade_record_flush_y(int y0, int y1);
void arcade_mark_full_redraw(void);

uint16_t arcade_rgb565(int r, int g, int b);
uint16_t arcade_blend565(uint16_t dst, uint16_t src, uint8_t alpha);
void arcade_fill_rect(int x, int y, int w, int h, uint16_t color, uint8_t alpha);
void arcade_fill_round_rect(int x, int y, int w, int h, int rad, uint16_t color, uint8_t alpha);
void arcade_draw_rect_border(int x, int y, int w, int h, int t, uint16_t color, uint8_t alpha);
void arcade_draw_round_rect_border(int x, int y, int w, int h, int rad, int t, uint16_t color, uint8_t alpha);
void arcade_fill_ellipse(int cx, int cy, int rx, int ry, uint16_t color, uint8_t alpha, bool track_dirty);
void arcade_draw_line_thick(int x0, int y0, int x1, int y1, int rad, uint16_t color, uint8_t alpha, bool track_dirty);
void arcade_draw_filled_poly4(const int xs[4], const int ys[4], uint16_t color, uint8_t alpha, bool track_dirty);

/* Blit exact frame_idx of anim_id from the currently loaded game's PVZS atlas */
bool arcade_blit_frame(int anim_id, int frame_idx, int ax, int ay, uint8_t extra_alpha, bool track_dirty);

/* Outlined MiSans text (tier: 0=sm 15px, 1=md 19px, 2=lg 26px) */
void arcade_draw_text(int tier, int x, int y, const char *text, uint16_t fg, uint16_t outline, bool center, int box_w);
void arcade_draw_text_raw(int tier, int x, int y, const char *text, uint16_t color, bool center, int box_w);

/* Common asset file loader (SD card on WL83 / local dir on PC) */
uint8_t *arcade_load_asset_bytes(const char *sd_rel, const char *pc_name, size_t max_bytes, size_t *out_len);
void arcade_toggle_mute(void);

#endif
