#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#define CONFIG_DEBUG_ENABLE
#define CONFIG_DEBUG_LIB(enabled)          (enabled)
#define CONFIG_MPU_DEBUG_ENABLE
#define CONFIG_SFC_ENABLE
#define CONFIG_UI_ENABLE
#define CONFIG_ROOT_PATH                   "storage/sdx/C/"

#define __FLASH_SIZE__                     (16 * 1024 * 1024)
#define __SDRAM_SIZE__                     (16 * 1024 * 1024)

#define TCFG_OSC_FREQUENCY                 24000000
#define TCFG_SYS_CLK                       320000000
#define TCFG_LSB_CLK                       48000000
#define TCFG_HSB_CLK_DIV                   2
#define TCFG_SFCTZ_CLK                     96000000
#define TCFG_SDRAM_CLK                     200000000
#define TCFG_SDRAM_MODE                    1
#define TCFG_VIDEO_CLK                     TCFG_SYS_CLK
#define TCFG_GPU_CLK                       TCFG_SYS_CLK
#define TCFG_FREE_DCACHE_WAY               0

#define TCFG_SPITZ_WIDTH_CLKDIV_MODE_PORT  4_5_0_0
#define TCFG_FLASH_QE_POS                  0
#define TCFG_FLASH_SPEC_QE_ID              C220XX_9D70XX_1C7019

/* PB6 经 DBG_RX、R34 接到板载 CH32 的 USART1_RX。 */
#define TCFG_DEBUG_PORT                    IO_PORTB_06
#define TCFG_UBOOT_DEBUG_PORT              PB06
#define TCFG_DEBUG_BAUDRATE                115200

#define TCFG_LCD_ENABLE                    1
#define TCFG_LCD_SUPPORT_MULTI_DRIVER_EN   0
#define TCFG_LCD_TE_ENABLE                 0
#define DEVKIT_LCD_NAME                       "MIPI_452x1280_AXS15260D"
#define DEVKIT_LCD_RESET_IO                   IO_PORTA_12
#define DEVKIT_LCD_BACKLIGHT_IO               IO_PORTB_01
#define DEVKIT_TP_SCL_IO                      IO_PORTA_15
#define DEVKIT_TP_SDA_IO                      IO_PORTA_14
#define DEVKIT_TP_INT_IO                      IO_PORTA_13
#define DEVKIT_TP_RESET_IO                    IO_PORTB_00

#endif
