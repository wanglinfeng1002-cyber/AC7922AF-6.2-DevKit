#ifndef MAC_DISPLAY_BOARD_H
#define MAC_DISPLAY_BOARD_H

#include <stdint.h>

void board_prepare_display_power(void);
int  board_start_backlight(uint8_t initial_percent);
int  board_set_backlight(uint8_t percent);
uint8_t board_get_backlight(void);
void board_mark_boot_stable(void);
int  board_user_key_pressed(void);

#endif /* MAC_DISPLAY_BOARD_H */
