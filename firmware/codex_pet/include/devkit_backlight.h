#ifndef DEVKIT_BACKLIGHT_H
#define DEVKIT_BACKLIGHT_H

#include <stdint.h>

#define DEVKIT_BACKLIGHT_MIN_PERCENT 10

uint8_t devkit_backlight_get_percent(void);
void devkit_backlight_set_percent(uint8_t percent);
void devkit_backlight_save_percent(void);

#endif
