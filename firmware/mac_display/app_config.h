#ifndef MAC_DISPLAY_APP_CONFIG_H
#define MAC_DISPLAY_APP_CONFIG_H

#define CONFIG_DEBUG_ENABLE
#define CONFIG_DEBUG_LIB(enabled)          (enabled)
#define CONFIG_MPU_DEBUG_ENABLE
#define CONFIG_AC7923AF_SKIP_EMU_CON_DUMP  1
#define CONFIG_SFC_ENABLE
#define CONFIG_UI_ENABLE
#define CONFIG_ROOT_PATH                   "storage/sdx/C/"

/* Keep partition layout aligned with AC7922AF 16 MiB DevKit products */
#define CONFIG_AC7923AF_FIXED_VM_AT_12M    1
#define __FLASH_SIZE__                     (16 * 1024 * 1024)
#define __SDRAM_SIZE__                     (16 * 1024 * 1024)

/* Clocks (verified stable on AC7922AF 6.2in DevKit) */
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

/* UART0 debug log on PB6 -> onboard CH32X035 (leave TCFG_DEBUG_BAUDRATE unset so UBoot runs at 1Mbps) */
#define TCFG_DEBUG_PORT                    IO_PORTB_06
#define TCFG_UBOOT_DEBUG_PORT              PB06

/* Display & Touch pins (AXS15260D 452x1280 4-lane MIPI DSI) */
#define TCFG_LCD_ENABLE                    1
#define TCFG_LCD_SUPPORT_MULTI_DRIVER_EN   0
#define TCFG_LCD_TE_ENABLE                 0
#define DEVKIT_LCD_NAME                    "MIPI_452x1280_AXS15260D"
#define DEVKIT_LCD_RESET_IO                IO_PORTA_12
#define DEVKIT_LCD_BACKLIGHT_IO            IO_PORTB_01
#define DEVKIT_TP_SCL_IO                   IO_PORTA_15
#define DEVKIT_TP_SDA_IO                   IO_PORTA_14
#define DEVKIT_TP_INT_IO                   IO_PORTA_13
#define DEVKIT_TP_RESET_IO                 IO_PORTB_00
#define DEVKIT_USER_KEY_IO                 IO_PORTD_00

/* Wireless 2.4GHz Wi-Fi + LwIP TCP/UDP display transport */
#ifndef TCFG_WIFI_ENABLE
#define TCFG_WIFI_ENABLE                   1
#endif
#ifndef CONFIG_NET_ENABLE
#define CONFIG_NET_ENABLE                  1
#endif
#define TCFG_LOWPOWER_FUNCTION             LOWPOWER_CLOSE

/*
 * USB 2.0 High-Speed Composite Device (IAD):
 *   - Interface 0/1: CDC ACM (EP2 Bulk 512B HS) for control, logs & auto-boot
 *   - Interface 2  : Vendor Bulk (EP1 Bulk 512B HS) for high-speed video/touch
 *
 * Separate endpoints (EP1 for Vendor Bulk, EP2 for CDC) prevent any conflict.
 */
#define CONFIG_USB_MAC_DISPLAY_ENABLE      1
#define CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE 0
#define CONFIG_USB_CODEX_PET_ENABLE        0

#define TCFG_USB_DEVICE                    3
#define TCFG_PC_ENABLE                     1
#define TCFG_UDISK_ENABLE                  0
#define TCFG_HOST_CDC_ENABLE               0
#define TCFG_HID_HOST_ENABLE               0
#define TCFG_AOA_ENABLE                    0
#define TCFG_ADB_ENABLE                    0
#define TCFG_HOST_AUDIO_ENABLE             0
#define TCFG_HOST_UVC_ENABLE               0
#define TCFG_HOST_WIRELESS_ENABLE          0
#define TCFG_HOST_RNDIS_ENABLE             0
#define TCFG_HOST_HUB_ENABLE               0
#define TCFG_USB_CDC_BACKGROUND_RUN        0
#define USB_HOST_NO_APP_MODE               0
#define USB_PC_NO_APP_MODE                 1
#define USB_MALLOC_ENABLE                  1

#define TCFG_USB_SLAVE_CDC_ENABLE          1
#define TCFG_USB_SLAVE_PRINTER_ENABLE      1
#define TCFG_USB_SLAVE_MSD_ENABLE          0
#define TCFG_USB_SLAVE_AUDIO_ENABLE        0
#define TCFG_USB_SLAVE_HID_ENABLE          0
#define TCFG_USB_SLAVE_MIDI_ENABLE         0
#define TCFG_USB_SLAVE_UVC_ENABLE          0
#define TCFG_USB_SLAVE_RNDIS_ENABLE        0
#define TCFG_USB_CUSTOM_HID_ENABLE         0
#define TCFG_USB_APPLE_DOCK_EN             0
#define TCFG_MSD_CDROM_ENABLE              0
#define TCFG_EXTFLASH_UDISK_ENABLE         0
#define TCFG_VIR_UDISK_ENABLE              0

/* Isolate Bulk Endpoints: Vendor Bulk -> EP1, CDC Data -> EP2 */
#define PTR_BULK_EP_OUT                    1
#define PTR_BULK_EP_IN                     1
#define CDC_DATA_EP_OUT                    2
#define CDC_DATA_EP_IN                     2
#define MAXP_SIZE_CDC_BULKIN_HS            512
#define MAXP_SIZE_CDC_BULKOUT_HS           512

#define USB_DEVICE_CLASS_CONFIG            (CDC_CLASS | PRINTER_CLASS)
#define USB_DEVICE_CLASS_CONFIG_2_0        (CDC_CLASS | PRINTER_CLASS)

#include "usb_std_class_def.h"
#include "usb_common_def.h"

#define TCFG_USB_DEBUG_ID                  1

#endif /* MAC_DISPLAY_APP_CONFIG_H */
