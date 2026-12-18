/**
 * @file axs15260d.h
 * @brief AXS15260D MIPI DSI 452x1280 显示驱动组件
 *
 * 🖥️ AC7923AF 硬件连接:
 *   - MIPI DSI: 4 Data Lane + 1 CLK Lane
 *   - 复位: PA12 (TCFG_LCD_RESET_IO)
 *   - 背光: PE10 (TCFG_LCD_BL_IO)，高电平有效
 */

#ifndef AXS15260D_H
#define AXS15260D_H

#include "generic/typedef.h"
#include "lcd_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========== 屏幕参数 ========== */
/* 封装宽高必须跟随板级方向，不能在横屏配置下仍报告竖屏尺寸。 */
#define AXS15260D_WIDTH     LCD_W
#define AXS15260D_HEIGHT    LCD_H
#define AXS15260D_PLL_FREQ  394    /* MIPI DSI PLL 频率 (MHz) */

/* ========== 显示状态 ========== */
typedef struct {
    u16  width;
    u16  height;
    u8   is_open;
    u8   bl_on;
} axs15260d_status_t;

int axs15260d_display_init(void);
void axs15260d_display_deinit(void);
void axs15260d_backlight(u8 on);
void axs15260d_flush(u8 *buf);
int axs15260d_flush_async(u8 *buf);
void axs15260d_flush_wait(void);
void axs15260d_fill_color(u16 color);
void axs15260d_fill_rgb(u8 r, u8 g, u8 b);
u16 axs15260d_get_width(void);
u16 axs15260d_get_height(void);
void axs15260d_get_status(axs15260d_status_t *status);

#ifdef __cplusplus
}
#endif

#endif /* AXS15260D_H */
