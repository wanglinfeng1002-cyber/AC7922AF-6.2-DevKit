#ifndef DEVKIT_FRUIT_NINJA_H
#define DEVKIT_FRUIT_NINJA_H

#include "arcade_runtime.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    FN_MODE_CLASSIC = 0,
    FN_MODE_ZEN     = 1,
    FN_MODE_ARCADE  = 2,
    FN_MODE_TRIAL   = 3
} fn_mode_t;

enum {
    FN_TRIAL_COUNT = 8,
    FN_BLADE_COUNT = 4
};

void fn_enter(void);
void fn_leave(void);
void fn_start_mode(fn_mode_t mode);
void fn_start_trial(int trial_idx);
void fn_step(uint32_t dt_ms);
uint32_t fn_hud_hash(void);
void fn_render_hud(void);
void fn_render(bool need_full);
void fn_pointer_down(int x, int y);
void fn_pointer_move(int x, int y);
void fn_pointer_up(int x, int y);
void fn_pointer_cancel(void);
bool fn_is_static_idle(void);
int  fn_get_score(void);
int  fn_get_active_count(void);

#endif
