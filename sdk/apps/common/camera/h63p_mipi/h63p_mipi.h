#ifndef __H63P_MIPI_H__
#define __H63P_MIPI_H__

#include "typedef.h"

#define H63P_MIPI_OUTPUT_W     1280
#define H63P_MIPI_OUTPUT_H      720

#define DEBUG_CMOS 1

#if (DEBUG_CMOS == 1)
#define x_puts puts
#define x_printf printf
#else
#define x_puts(...)
#define x_printf(...)
#endif

s32 h63p_mipi_set_output_size(u16 *width, u16 *height, u8 *freq);
s32 h63p_mipi_power_ctl(u8 isp_dev, u8 is_work);

s32 h63p_mipi_check(u8 isp_dev, u32 _reset_gpio, u32 pwdn_gpio);
s32 h63p_mipi_init(u8 isp_dev, u16 *width, u16 *height, u8 *format, u8 *frame_freq);

void h63p_mipi_sleep();
void h63p_mipi_wakeup();
void h63p_mipi_wreg(u16 addr, u16 val);
u16 h63p_mipi_rreg(u16 addr);

#endif



