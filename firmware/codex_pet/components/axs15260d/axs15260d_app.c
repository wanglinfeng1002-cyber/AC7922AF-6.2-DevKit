/**
 * @file axs15260d_app.c
 * @brief AXS15260D 显示组件 - 应用层接口封装
 */

#include "axs15260d.h"
#include "app_config.h"

#if TCFG_LCD_ENABLE

#include "lcd_driver.h"
#include "lcd_config.h"
#include "device/device.h"
#include "system/includes.h"
#include "gpio.h"

extern void fb_lcd_frame_buf_update(u8 id, u8 *frame_buffer);
extern void fb_lcd_frame_buf_async_flush(u8 id, u8 *frame_buffer);
extern int  fb_lcd_frame_async_wait(u8 id);

static void *s_lcd_dev;
static u8    s_opened;
static u8    s_bl_on;

int axs15260d_display_init(void)
{
    if (s_opened) {
        return 0;
    }
    printf("AXS15260D: opening LCD device...\n");
    s_lcd_dev = dev_open("lcd", NULL);
    if (!s_lcd_dev) {
        printf("AXS15260D: dev_open(lcd) failed\n");
        return -1;
    }
    s_opened = 1;
    s_bl_on  = 1;
    printf("AXS15260D: LCD opened (%dx%d, PLL=%dMHz)\n",
           AXS15260D_WIDTH, AXS15260D_HEIGHT, AXS15260D_PLL_FREQ);
    return 0;
}

void axs15260d_display_deinit(void)
{
    if (!s_opened) return;
    axs15260d_backlight(0);
    dev_close(s_lcd_dev);
    s_lcd_dev = NULL;
    s_opened  = 0;
}

void axs15260d_backlight(u8 on)
{
    if (on) {
        gpio_direction_output(TCFG_LCD_BL_IO, TCFG_LCD_BL_VALUE);
    } else {
        gpio_direction_output(TCFG_LCD_BL_IO, !TCFG_LCD_BL_VALUE);
    }
    s_bl_on = on ? 1 : 0;
}

void axs15260d_flush(u8 *buf)
{
    if (!s_opened || !buf) return;
    fb_lcd_frame_buf_update(LCD_ID, buf);
}

int axs15260d_flush_async(u8 *buf)
{
    if (!s_opened || !buf) return -1;
    fb_lcd_frame_buf_async_flush(LCD_ID, buf);
    return 0;
}

void axs15260d_flush_wait(void)
{
    if (!s_opened) return;
    fb_lcd_frame_async_wait(LCD_ID);
}

void axs15260d_fill_color(u16 color)
{
    if (!s_opened) return;
    u32 pixel_count = (u32)AXS15260D_WIDTH * AXS15260D_HEIGHT;
    u32 buf_size = pixel_count * 2;
    u16 *buf = (u16 *)malloc(buf_size);
    if (!buf) return;
    for (u32 i = 0; i < pixel_count; i++) {
        buf[i] = color;
    }
    fb_lcd_frame_buf_update(LCD_ID, (u8 *)buf);
    free(buf);
}

void axs15260d_fill_rgb(u8 r, u8 g, u8 b)
{
    u16 color = ((u16)(r >> 3) << 11) | ((u16)(g >> 2) << 5) | (b >> 3);
    axs15260d_fill_color(color);
}

u16 axs15260d_get_width(void)  { return AXS15260D_WIDTH; }
u16 axs15260d_get_height(void) { return AXS15260D_HEIGHT; }

void axs15260d_get_status(axs15260d_status_t *status)
{
    if (!status) return;
    status->width   = AXS15260D_WIDTH;
    status->height  = AXS15260D_HEIGHT;
    status->is_open = s_opened;
    status->bl_on   = s_bl_on;
}

#endif /* TCFG_LCD_ENABLE */
