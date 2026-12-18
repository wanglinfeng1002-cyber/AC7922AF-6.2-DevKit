#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "sdk_config.h"
#include "board_config.h"

//*********************************************************************************//
//                                   DEBUG相关配置                                 //
//*********************************************************************************//
#define CONFIG_MPU_DEBUG_ENABLE
#define CONFIG_DEBUG_ENABLE                     //打印开关
#define CONFIG_CXX_SUPPORT                      //使能C++支持
#define CONFIG_UI_ENABLE                        //🖥️ 使能LCD/DSI/DMA2D底层显示依赖
#define USE_LVGL_V9_UI_DEMO                     //🖥️ 使能LVGL V9页面任务
#define CONFIG_AC7923AF_MANUAL_TP_INIT          //🖐️ 延后初始化触摸，避免早期initcall抢在IIC设备注册前运行
#define CONFIG_AC7923AF_SKIP_EMU_CON_DUMP       //🛡️ 跳过部分调试SFR读取，避免AC7923AF早期启动阶段异常重入
// 🖐️ 触摸初始化开关：保持延后启动，避免早期IIC设备还未注册。
#define CONFIG_AC7923AF_ENABLE_TP_INIT
// 💾 固定 VM 分区地址，避免烧录后 WiFi 配网数据随固件大小漂移。
#define CONFIG_AC7923AF_FIXED_VM_AT_12M

#define LV_DISP_UI_FB_NUM                       2
#if defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
/* 横屏配置 3 提供两个物理扫描缓冲，已提交的 LVGL 缓冲在旋转完成后才能复用。 */
#define FB_LCD_BUF_NUM                          3
#else
#define FB_LCD_BUF_NUM                          2
#endif

//💾 SD 卡字体路径：参考 wifi_soundbox，从 storage/sd1/C/ 读取 TTF 文件
#if defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
#define CONFIG_LV_USE_FREETYPE                  0
#else
#define CONFIG_LV_USE_FREETYPE                  1
#endif
#define CONFIG_LV_FREETYPE_CACHE_FT_GLYPH_CNT   256

#ifdef CONFIG_DEVKIT_WORKSPACE
#define CONFIG_CHIPMOE_WEB_UPDATE 1
#define CONFIG_HL_SD_ONLY_FS_UPDATE 1
#define CONFIG_UPGRADE_PATH CONFIG_ROOT_PATH "FX62USB.UFW"
#endif
#define CONFIG_JLFAT_ENABLE
#define CONFIG_CODEX_USB_SD_TRANSFER            0

#if TCFG_SD0_ENABLE
#define CONFIG_STORAGE_PATH                     "storage/sd0"
#define SDX_DEV                                 "sd0"
#endif

#if TCFG_SD1_ENABLE && !TCFG_SD0_ENABLE
#define CONFIG_STORAGE_PATH                     "storage/sd1"
#define SDX_DEV                                 "sd1"
#endif

#ifndef CONFIG_STORAGE_PATH
#define CONFIG_STORAGE_PATH                     "storage/sdx"
#define SDX_DEV                                 "sdx"
#endif

#define CONFIG_ROOT_PATH                        CONFIG_STORAGE_PATH"/C/"
// 中文字体已直接链接到固件。

//*********************************************************************************//
//                                🔊 音频配置                                       //
//*********************************************************************************//
#define CONFIG_AUDIO_DEC_PLAY_SOURCE        "dac"
#define SYS_VOL_TYPE                        VOL_TYPE_DIGITAL

//*********************************************************************************//
//                                WS2812点灯配置                                   //
//*********************************************************************************//
#define WS2812_LED_NUM                          1
#define WS2812_BRIGHTNESS                       16

//*********************************************************************************//
//                                🖥️ LCD测试配置                                   //
//*********************************************************************************//
#define ENABLE_LCD_AXS15260D_TEST               0
#if defined(CONFIG_DEVKIT_WORKSPACE) || defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
#define CONFIG_HW_TEST_MODE                     0
#else
#define CONFIG_HW_TEST_MODE                     1   /* hw-test 分支：硬件产测与 Wi-Fi 热点扫描 */
#endif
#undef TCFG_WIFI_ENABLE
#define TCFG_WIFI_ENABLE                        1
#define CONFIG_WIFI_FULL_RF_CALIBRATION         1
#define CONFIG_NET_ENABLE

//*********************************************************************************//
//                                📡 蓝牙 BLE 配置                                 //
//*********************************************************************************//
#ifdef CONFIG_BT_ENABLE
#define TCFG_BT_MODE                            BT_NORMAL
#define TCFG_USER_BT_CLASSIC_ENABLE             0
#define TCFG_USER_BLE_ENABLE                    1
#define TCFG_POWER_ON_ENABLE_BLE                1
#define TCFG_BLE_TX_POWER_LEVEL                 10
#define TCFG_POWER_ON_ENABLE_EMITTER            0
#define TCFG_BT_DUAL_CONN_ENABLE                0
#define TCFG_USER_TWS_ENABLE                    0
#define TCFG_BT_SUPPORT_PROFILE_SPP             0
#define TCFG_BT_SUPPORT_PROFILE_HFP             0
#define TCFG_BT_SUPPORT_PROFILE_A2DP            0
#define TCFG_BT_SUPPORT_PROFILE_AVCTP           0
#define TCFG_BT_SUPPORT_PROFILE_HID             0
#define TCFG_BT_SUPPORT_PROFILE_PNP             0
#define TCFG_BT_SUPPORT_PROFILE_PBAP            0
#define TCFG_BT_SUPPORT_PROFILE_PAN             0
#endif

#ifdef CONFIG_RELEASE_ENABLE
#define LIB_DEBUG    0
#else
#define LIB_DEBUG    1
#endif
#define CONFIG_DEBUG_LIB(x)         (x & LIB_DEBUG)

#endif ///< APP_CONFIG_H
