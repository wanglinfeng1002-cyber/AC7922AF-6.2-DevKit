#ifndef MAC_DISPLAY_STANDBY_H
#define MAC_DISPLAY_STANDBY_H

#include <stdint.h>
#include <stdbool.h>
#include "smdp_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Draw clean minimal standby screen directly into the 452x1280 RGB565 framebuffer. */
void mac_display_draw_standby(uint16_t *fb, uint8_t orientation,
                              bool usb_online, uint32_t tick,
                              const char *wifi_line);

#ifdef __cplusplus
}
#endif

#endif /* MAC_DISPLAY_STANDBY_H */
