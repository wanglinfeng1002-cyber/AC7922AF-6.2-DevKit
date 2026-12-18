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

/* 与 6.2 寸动画参考工程一致：LVGL 和 LCD 输出都使用双缓冲，保持 FULL 渲染。
 * LCD 单缓冲会让旋转/合成写入与面板扫描共享一块内存，动画时可能撕裂。 */
#define LV_DISP_UI_FB_NUM                       2
#define FB_LCD_BUF_NUM                          2

//💾 SD 卡字体路径：参考 wifi_soundbox，从 storage/sd1/C/ 读取 TTF 文件
#define CONFIG_LV_USE_FREETYPE                  1
#define CONFIG_LV_FREETYPE_CACHE_FT_GLYPH_CNT   256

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

#ifdef CONFIG_RELEASE_ENABLE
#define LIB_DEBUG    0
#else
#define LIB_DEBUG    1
#endif
#define CONFIG_DEBUG_LIB(x)         (x & LIB_DEBUG)

#endif ///< APP_CONFIG_H
