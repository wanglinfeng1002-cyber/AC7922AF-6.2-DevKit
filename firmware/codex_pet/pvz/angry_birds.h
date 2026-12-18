#ifndef DEVKIT_ANGRY_BIRDS_H
#define DEVKIT_ANGRY_BIRDS_H

#include "arcade_runtime.h"
#include <stdbool.h>
#include <stdint.h>

void ab_enter(void);
void ab_leave(void);
void ab_start_level(int level);
void ab_step(uint32_t dt_ms);
uint32_t ab_hud_hash(void);
void ab_render_hud(void);
void ab_render(bool need_full);
void ab_pointer_down(int x, int y);
void ab_pointer_move(int x, int y);
void ab_pointer_up(int x, int y);
void ab_pointer_cancel(void);
bool ab_is_static_idle(void);
int  ab_get_score(void);
int  ab_get_pigs_alive(void);

#endif
