#ifndef __LCD_CONFIG_H__
#define __LCD_CONFIG_H__

#include "app_config.h"

#if TCFG_LCD_ENABLE

#if TCFG_LCD_SUPPORT_MULTI_DRIVER_EN

/* 副屏范例：主屏和副屏都沿用当前 AXS15260D 横屏坐标。 */
#define LCD_W   1280
#define LCD_H   452
#define LCD_ID  0

#define LCD1_W   1280
#define LCD1_H   452
#define LCD1_ID  1

#else

#if TCFG_LCD_MIPI_LV15260D_452x1280
#define LCD_W 452
#define LCD_H 1280
#endif

#if TCFG_LCD_MIPI_LV15260D_452x1280_ROTATE_90
#define LCD_W 1280
#define LCD_H 452
#endif

#define LCD_ID  0

#endif

#define LCD_YUV420_DATA_SIZE    LCD_W*LCD_H*3/2
#define LCD_YUV422_DATA_SIZE    LCD_W*LCD_H*2
#define LCD_YUV444_DATA_SIZE    LCD_W*LCD_H*3
#define LCD_RGB565_DATA_SIZE    LCD_W*LCD_H*2
#define LCD_RGB888_DATA_SIZE    LCD_W*LCD_H*3
#define LCD_ARGB888_DATA_SIZE   LCD_W*LCD_H*4

#else

#define LCD_W 0
#define LCD_H 0
#define LCD_YUV420_DATA_SIZE    LCD_W*LCD_H*3/2
#define LCD_YUV422_DATA_SIZE    LCD_W*LCD_H*2
#define LCD_YUV444_DATA_SIZE    LCD_W*LCD_H*3
#define LCD_RGB565_DATA_SIZE    LCD_W*LCD_H*2
#define LCD_RGB888_DATA_SIZE    LCD_W*LCD_H*3
#define LCD_ARGB888_DATA_SIZE   LCD_W*LCD_H*4

#endif

#endif
