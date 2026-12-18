#ifndef MAC_DISPLAY_JPEG_H
#define MAC_DISPLAY_JPEG_H

#include <stdint.h>
#include "smdp_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize WL83 hardware JPEG codec and DMA2D engine once at boot. */
int mac_display_jpeg_init(void);

/*
 * Decode a Baseline JPEG (YUV420 / YUV422 / YUV444) into an RGB565 destination
 * framebuffer at physical coordinates (dst_x, dst_y) with clip size (dst_w, dst_h).
 *
 * The JPEG dimensions may be padded up to a 16-pixel MCU multiple (e.g. 464x1280
 * for the 452x1280 panel); only the top-left (dst_w x dst_h) pixels are written
 * into `dst_fb` (stride = dst_stride_px * 2 bytes).
 */
int mac_display_jpeg_decode_rect(const uint8_t *jpg, uint32_t jpg_len,
                                 uint16_t *dst_fb, uint16_t dst_stride_px,
                                 uint16_t dst_x, uint16_t dst_y,
                                 uint16_t dst_w, uint16_t dst_h);

/* Synchronize cache lines across a region; never uses DcuInvalidRegion on WL83. */
void mac_display_cache_flush(const void *ptr, uint32_t len);
void mac_display_cache_flush_inv(void *ptr, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* MAC_DISPLAY_JPEG_H */
