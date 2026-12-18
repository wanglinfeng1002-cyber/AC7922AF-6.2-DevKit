#include "mac_display_jpeg.h"

#include <stdlib.h>
#include <string.h>
#include "app_config.h"
#include "system/includes.h"
#include "asm/dcache.h"
#include "asm/jpeg_codec.h"
#include "asm/jldma2d.h"
#include "asm/dma2d_driver.h"
#include "dma2d_common_api.h"
#include "yuv_to_rgb.h"

extern int jldma2d_format(uint8_t *dest_buf, uint8_t *src_buf,
                          uint32_t dest_stride, uint32_t src_stride,
                          uint32_t in_format, uint32_t out_format,
                          uint32_t w, uint32_t h,
                          uint32_t endian, uint32_t out_rbs);

#define JPEG_ALIGN16(v) (((uint32_t)(v) + 15u) & ~15u)

/* Max padded panel size: 464 x 1280 */
#define JPEG_MAX_W 464u
#define JPEG_MAX_H 1280u
#define JPEG_MAX_PIX (JPEG_MAX_W * JPEG_MAX_H)

/* Pre-allocated 32-byte aligned DDR working buffers (avoid runtime fragmentation). */
static uint8_t s_yuv_planar[JPEG_MAX_PIX * 2u] __attribute__((aligned(32)));
static uint8_t s_yuv_packed[JPEG_MAX_PIX * 2u] __attribute__((aligned(32)));
static uint8_t s_rgb_scratch[JPEG_MAX_PIX * 2u] __attribute__((aligned(32)));

static uint8_t s_codec_ready;
static uint8_t s_dma2d_ready;

void mac_display_cache_flush(const void *ptr, uint32_t len)
{
    if (!ptr || !len) {
        return;
    }
    uintptr_t start = (uintptr_t)ptr;
    uintptr_t begin = start & ~(uintptr_t)31u;
    uint32_t span = (uint32_t)(((start - begin) + len + 31u) & ~(uintptr_t)31u);
    DcuFlushRegion((u32 *)begin, span);
}

void mac_display_cache_flush_inv(void *ptr, uint32_t len)
{
    if (!ptr || !len) {
        return;
    }
    uintptr_t start = (uintptr_t)ptr;
    uintptr_t begin = start & ~(uintptr_t)31u;
    uint32_t span = (uint32_t)(((start - begin) + len + 31u) & ~(uintptr_t)31u);
    DcuFlushinvRegion((u32 *)begin, span);
}

int mac_display_jpeg_init(void)
{
    if (!s_codec_ready) {
        jpeg_codec_init();
        s_codec_ready = 1;
    }
    if (!s_dma2d_ready) {
        if (dma2d_init() == 0) {
            s_dma2d_ready = 1;
        } else {
            printf("[MD_JPEG] dma2d_init failed, will use software fallback\n");
        }
    }
    return 0;
}

/* Pack planar YUV420 into UYVY (U Y0 V Y1) required by WL83 DMA2D YUV422_BT601. */
static void pack_yuv420_to_uyvy(const uint8_t *y, const uint8_t *u, const uint8_t *v,
                                uint8_t *out, uint16_t src_w, uint16_t copy_w, uint16_t copy_h)
{
    uint16_t cw = (uint16_t)(src_w >> 1);
    uint16_t pairs = (uint16_t)((copy_w + 1u) >> 1);
    uint16_t out_stride_u32 = pairs;

    for (uint16_t row = 0; row < copy_h; ++row) {
        const uint8_t *ry = y + (uint32_t)row * src_w;
        const uint8_t *ru = u + (uint32_t)(row >> 1) * cw;
        const uint8_t *rv = v + (uint32_t)(row >> 1) * cw;
        uint32_t *dst = ((uint32_t *)out) + (uint32_t)row * out_stride_u32;

        uint16_t p = 0;
        if ((((uintptr_t)ry) & 3u) == 0u && (((uintptr_t)ru) & 1u) == 0u && (((uintptr_t)rv) & 1u) == 0u) {
            const uint32_t *py4 = (const uint32_t *)ry;
            const uint16_t *pu2 = (const uint16_t *)ru;
            const uint16_t *pv2 = (const uint16_t *)rv;
            for (; p + 1u < pairs; p += 2u) {
                uint32_t y4 = *py4++;
                uint32_t u2 = *pu2++;
                uint32_t v2 = *pv2++;
                *dst++ = (u2 & 0xFFu) | ((y4 & 0xFFu) << 8) |
                         ((v2 & 0xFFu) << 16) | ((y4 & 0xFF00u) << 16);
                *dst++ = ((u2 >> 8) & 0xFFu) | ((y4 & 0xFF0000u) >> 8) |
                         ((v2 & 0xFF00u) << 8) | (y4 & 0xFF000000u);
            }
        }
        for (; p < pairs; ++p) {
            uint32_t y0 = ry[p * 2u];
            uint32_t y1 = ry[p * 2u + 1u];
            uint32_t cu = ru[p];
            uint32_t cv = rv[p];
            *dst++ = cu | (y0 << 8) | (cv << 16) | (y1 << 24);
        }
    }
}

static void pack_yuv_generic_to_uyvy(const uint8_t *yuv, uint8_t *out,
                                     uint16_t src_w, uint16_t src_h,
                                     uint16_t copy_w, uint16_t copy_h, uint8_t ytype)
{
    uint32_t pix = (uint32_t)src_w * src_h;
    const uint8_t *py = yuv;
    const uint8_t *pu = yuv + pix;
    const uint8_t *pv = pu + pix / ytype;

    if (ytype == 4u) {
        pack_yuv420_to_uyvy(py, pu, pv, out, src_w, copy_w, copy_h);
        return;
    }

    uint16_t cw = (ytype == 1u) ? src_w : (uint16_t)(src_w >> 1);
    uint16_t pairs = (uint16_t)((copy_w + 1u) >> 1);
    for (uint16_t row = 0; row < copy_h; ++row) {
        const uint8_t *ry = py + (uint32_t)row * src_w;
        const uint8_t *ru = pu + (uint32_t)row * cw;
        const uint8_t *rv = pv + (uint32_t)row * cw;
        uint32_t *dst = ((uint32_t *)out) + (uint32_t)row * pairs;
        for (uint16_t p = 0; p < pairs; ++p) {
            uint32_t y0 = ry[p * 2u];
            uint32_t y1 = ry[p * 2u + 1u];
            uint32_t cu = (ytype == 1u) ? ru[p * 2u] : ru[p];
            uint32_t cv = (ytype == 1u) ? rv[p * 2u] : rv[p];
            *dst++ = cu | (y0 << 8) | (cv << 16) | (y1 << 24);
        }
    }
}

int mac_display_jpeg_decode_rect(const uint8_t *jpg, uint32_t jpg_len,
                                 uint16_t *dst_fb, uint16_t dst_stride_px,
                                 uint16_t dst_x, uint16_t dst_y,
                                 uint16_t dst_w, uint16_t dst_h)
{
    if (!jpg || jpg_len < 4u || !dst_fb || dst_w == 0u || dst_h == 0u) {
        return -1;
    }
    if ((uint32_t)dst_x + dst_w > dst_stride_px ||
        (uint32_t)dst_y + dst_h > SMDP_PANEL_H) {
        return -2;
    }

    mac_display_jpeg_init();

    struct jpeg_image_info info;
    memset(&info, 0, sizeof(info));
    info.input.data.buf = (u8 *)jpg;
    info.input.data.len = jpg_len;
    if (jpeg_decode_image_info(&info) != 0) {
        return -3;
    }

    uint16_t jw = info.width;
    uint16_t jh = info.height;
    if (jw < dst_w || jh < dst_h || jw > JPEG_MAX_W || jh > JPEG_MAX_H) {
        return -4;
    }

    uint8_t ytype = 4u;
    if (info.sample_fmt == JPG_SAMP_FMT_YUV444) {
        ytype = 1u;
    } else if (info.sample_fmt == JPG_SAMP_FMT_YUV422) {
        ytype = 2u;
    } else if (info.sample_fmt == JPG_SAMP_FMT_YUV420) {
        ytype = 4u;
    } else {
        return -5;
    }

    uint32_t pix = (uint32_t)jw * jh;
    uint32_t mcu_pix = JPEG_ALIGN16(jw) * JPEG_ALIGN16(jh);
    uint32_t yuv_need = mcu_pix + (mcu_pix / ytype) * 2u;
    if (yuv_need > sizeof(s_yuv_planar)) {
        return -6;
    }

    /* Flush input bitstream and flush-invalidate YUV output buffer before DMA. */
    mac_display_cache_flush(jpg, jpg_len);
    mac_display_cache_flush_inv(s_yuv_planar, yuv_need);

    struct jpeg_decode_req req;
    memset(&req, 0, sizeof(req));
    req.input_type = JPEG_INPUT_TYPE_DATA;
    req.input.data.buf = (u8 *)jpg;
    req.input.data.len = jpg_len;
    req.buf_y = s_yuv_planar;
    req.buf_u = s_yuv_planar + pix;
    req.buf_v = req.buf_u + pix / ytype;
    req.buf_width = jw;
    req.buf_height = jh;
    req.out_width = jw;
    req.out_height = jh;
    req.output_type = JPEG_DECODE_TYPE_DEFAULT;
    req.bits_mode = BITS_MODE_UNCACHE;

    if (jpeg_decode_one_image(&req, JPEG_DEV_ID_0) != 0) {
        return -7;
    }

    /* Sync YUV output back from DDR before CPU interleaving. */
    mac_display_cache_flush_inv(s_yuv_planar, yuv_need);

    uint16_t even_w = (uint16_t)(dst_w & ~1u);
    if (s_dma2d_ready && even_w == dst_w) {
        uint16_t pairs = (uint16_t)((dst_w + 1u) >> 1);
        uint32_t packed_stride = (uint32_t)pairs * 4u;
        uint32_t packed_bytes = packed_stride * dst_h;

        pack_yuv_generic_to_uyvy(s_yuv_planar, s_yuv_packed, jw, jh, dst_w, dst_h, ytype);
        mac_display_cache_flush(s_yuv_packed, packed_bytes);

        uint8_t *dst_ptr = (uint8_t *)(dst_fb + (uint32_t)dst_y * dst_stride_px + dst_x);
        uint32_t dst_stride_bytes = (uint32_t)dst_stride_px * 2u;
        uint32_t dst_span = dst_stride_bytes * (dst_h - 1u) + dst_w * 2u;
        mac_display_cache_flush_inv(dst_ptr, dst_span);

        if (jldma2d_format(dst_ptr, s_yuv_packed,
                           dst_stride_bytes, packed_stride,
                           JLDMA2D_FORMAT_YUV422_BT601,
                           JLDMA2D_FORMAT_RGB565,
                           even_w, dst_h,
                           0, 0) == 0) {
            mac_display_cache_flush_inv(dst_ptr, dst_span);
            return 0;
        }
    }

    /* Software fallback path if DMA2D is unavailable */
    if (ytype == 4u) {
        yuv420p_quto_rgb565(s_yuv_planar, s_rgb_scratch, jw, jh, 0);
    } else if (ytype == 2u) {
        yuv422p_quto_rgb565(s_yuv_planar, s_rgb_scratch, jw, jh, 0);
    } else {
        yuv444p_quto_rgb565(s_yuv_planar, s_rgb_scratch, jw, jh, 0);
    }

    const uint16_t *src16 = (const uint16_t *)s_rgb_scratch;
    for (uint16_t row = 0; row < dst_h; ++row) {
        uint16_t *row_dst = dst_fb + (uint32_t)(dst_y + row) * dst_stride_px + dst_x;
        memcpy(row_dst, src16 + (uint32_t)row * jw, (size_t)dst_w * 2u);
    }
    return 0;
}
