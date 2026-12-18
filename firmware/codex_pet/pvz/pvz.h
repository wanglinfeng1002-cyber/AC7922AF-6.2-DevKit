#ifndef DEVKIT_PVZ_H
#define DEVKIT_PVZ_H

#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum {
    PVZ_W = 1280,
    PVZ_H = 452,
    PVZ_ROWS = 5,
    PVZ_COLS = 9,
    PVZ_LAWN_X0 = 246,
    PVZ_LAWN_Y0 = 70,
    PVZ_CELL_W = 95,
    PVZ_CELL_H = 74,
    PVZ_LAWN_X1 = PVZ_LAWN_X0 + PVZ_COLS * PVZ_CELL_W, /* 1101 */
    PVZ_LAWN_Y1 = PVZ_LAWN_Y0 + PVZ_ROWS * PVZ_CELL_H, /* 440 */

    /* Official top horizontal SeedBank (10 slots, aligned flush with left lawn edge) + Shovel + Stone Buttons */
    PVZ_BANK_X = PVZ_LAWN_X0, /* 246 */
    PVZ_BANK_Y = 2,
    PVZ_BANK_W = 636,
    PVZ_BANK_H = 66,
    PVZ_CARD_X0 = PVZ_BANK_X + 85,
    PVZ_CARD_Y0 = PVZ_BANK_Y + 5,
    PVZ_CARD_STEP = 54,
    PVZ_CARD_W = 48,
    PVZ_CARD_H = 56,
    PVZ_SHOVEL_X = PVZ_BANK_X + PVZ_BANK_W + 6, /* 888 */
    PVZ_SHOVEL_Y = 10,
    PVZ_SHOVEL_W = 78,
    PVZ_SHOVEL_H = 42,
    PVZ_SPEED_BTN_X = 1048,
    PVZ_SPEED_BTN_Y = 6,
    PVZ_MENU_BTN_X = 1164,
    PVZ_MENU_BTN_Y = 6,
    PVZ_STONE_BTN_W = 108,
    PVZ_STONE_BTN_H = 40
};

typedef enum {
    PVZ_STAGE_DAY_1 = 0,
    PVZ_STAGE_DAY_2,
    PVZ_STAGE_DAY_3,
    PVZ_STAGE_NIGHT_1,
    PVZ_STAGE_NIGHT_2,
    PVZ_STAGE_ENDLESS,
    PVZ_STAGE_BOWLING,
    PVZ_STAGE_COUNT
} pvz_stage_t;

typedef struct {
    int stage;
    int sun;
    int plants_alive;
    int zombies_alive;
    int zombies_killed;
    int wave_current;
    int wave_total;
    int speed_x;
    bool in_menu;
    bool paused;
    bool muted;
    bool victory;
    bool game_over;
    bool art_ready;
    bool bg_ready;
} pvz_stats_t;

void pvz_start(void);
lv_obj_t *pvz_create(lv_obj_t *parent);
void pvz_destroy(void);
void pvz_step(uint32_t dt_ms);

void pvz_tap(int x, int y);
void pvz_pointer_down(int x, int y);
void pvz_pointer_move(int x, int y);
void pvz_pointer_up(int x, int y);
void pvz_pointer_cancel(void);
void pvz_set_stage(int stage);
void pvz_show_main_menu(bool show);
void pvz_restart_stage(void);
void pvz_toggle_speed(void);
void pvz_toggle_pause(void);
void pvz_toggle_mute(void);
void pvz_toggle_deck_page(void);
bool pvz_reload_assets(void);
bool pvz_validate_art(const char *name, const uint8_t *raw, size_t available, size_t len);
void pvz_get_stats(pvz_stats_t *out);

void pvz_render_now(void);
const uint16_t *pvz_framebuffer(void);

#ifdef CONFIG_PVZ
bool pvz_recover_assets(void);
void pvz_usb_start(void);
bool pvz_usb_busy(void);
#endif

#endif
