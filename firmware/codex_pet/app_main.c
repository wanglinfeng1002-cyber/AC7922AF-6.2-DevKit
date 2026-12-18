#include "app_config.h"
#include "system/includes.h"
#include "event/key_event.h"
#if defined(CONFIG_BT_ENABLE) && !defined(CONFIG_AQUARIUM) && !defined(CONFIG_PVZ)
#include "bt_common.h"
#include "event/bt_event.h"
#include "btstack/avctp_user.h"
#include "btstack/le/ble_api.h"
#include "btstack/le/le_common_define.h"
#endif
#include "asm/power_interface.h"
#ifdef CONFIG_DEVKIT_WORKSPACE
#include "asm/power/power_reset.h"
#endif
#if ENABLE_LCD_AXS15260D_TEST
#include "asm/cache.h"
#endif
#include "device/device.h"
#if ENABLE_LCD_AXS15260D_TEST
#include "lcd_driver.h"
#include "lcd_config.h"
#endif
#if TCFG_TP_DRIVER_ENABLE && defined(CONFIG_AC7923AF_MANUAL_TP_INIT) && defined(CONFIG_AC7923AF_ENABLE_TP_INIT)
#include "tp_driver.h"
#endif

/*中断列表 */
const struct irq_info irq_info_table[] = {
    //中断号   //优先级0-7   //注册的cpu(0或1)
#if defined(CONFIG_BT_ENABLE) && !defined(CONFIG_AQUARIUM) && !defined(CONFIG_PVZ)
    { IRQ_BT_TIMEBASE_IDX,  5,   0    },
#endif
#if CPU_CORE_NUM == 1
    { IRQ_SOFT5_IDX,      6,   0    }, //此中断强制注册到cpu0
    { IRQ_SOFT4_IDX,      6,   1    }, //此中断强制注册到cpu1
    { -2,                -2,  -2    }, //如果加入了该行, 那么只有该行之前的中断注册到对应核, 其他所有中断强制注册到CPU0
#endif

    { -1,     -1,   -1    },
};

/*任务列表 */
const struct task_info task_info_table[] = {
    {"app_core",            15,     2048,     1024 },
    {"sys_event",           29,     512,       0 },
    /* 💽 USB MSD (驱动 U 盘) 的 SCSI 处理任务, task_pc.c 按端口名创建;
     * 优先级放在 app_core 与 LVGL 之间, 常驻额度动效不会把 U 盘读取饿死。 */
    {"usb_msd0",            16,     1024,      128 },
    {"usb_msd1",            16,     1024,      128 },
    {"systimer",            14,     256,       0 },
    {"sys_timer",            9,     512,      128 },
#ifdef CONFIG_MEDIA_ENABLE
    /* 🎵 音频解码流水线: jlstream_/jlstream 负责 PCM 推送，file_dec 解码 MP3，file_cache 预读 */
    {"jlstream_",          25,     768,        0 },
    {"jlstream",           23,     768,      128 },
    {"file_dec",           24,     768,        0 },
    {"file_cache",         26,     512,        0 },
    {"dac",                22,     256,      128 },
    {"key_tone",           25,     256,       32 },
#endif

#if TCFG_WIFI_ENABLE
    {"tcpip_thread",        16,     800,       0 },
    {"tasklet",             10,    1400,       0 },
    {"RtmpMlmeTask",        17,     900,       0 },
    {"RtmpCmdQTask",        17,     300,       0 },
    {"wl_rx_irq_thread",     5,     256,       0 },
#endif
#if defined(CONFIG_BT_ENABLE) && !defined(CONFIG_AQUARIUM) && !defined(CONFIG_PVZ)
    {"btencry",             14,     512,      128 },
    {"btctrler",            19,     512,      384 },
    {"btstack",             18,     768,      384 },
#endif

    {0, 0, 0, 0, 0},
};

static int key_long(struct key_event *key)
{
    switch (key->value) {
    case KEY_POWER:
        printf("KEY_POWER LONG\n");
        power_set_soft_poweroff(0);
        break;
    default:
        break;
    }
    return false;
}

static int key_click(struct key_event *key)
{
    switch (key->value) {
    case KEY_POWER:
        printf("KEY_POWER\n");
#if defined(CONFIG_HW_TEST_MODE) && CONFIG_HW_TEST_MODE
        {
            extern void codex_hw_test_on_key_click(void);
            codex_hw_test_on_key_click();
        }
#endif
        break;
    default:
        break;
    }
    return false;
}

static int key_event_handler(struct key_event *key)
{
    switch (key->action) {
    case KEY_EVENT_CLICK:
        key_click(key);
        break;
    case KEY_EVENT_LONG:
        key_long(key);
        break;
    default:
        break;
    }

    return TRUE;
}

#if defined(CONFIG_BT_ENABLE) && !defined(CONFIG_AQUARIUM) && !defined(CONFIG_PVZ)
static void hw_ble_start_advertising(void)
{
    /* Flags 和完整设备名，使用 100 ms 间隔在三个广播信道发送。 */
    static const struct {
        u8 flags[3];
        u8 name_length;
        u8 name_type;
        char name[sizeof("AC7922AF DevKit") - 1];
    } data = {{2, 0x01, 0x06}, sizeof("AC7922AF DevKit"), 0x09, "AC7922AF DevKit"};
    u8 level = bt_apply_rf_power_config();
    int rc = ble_op_set_adv_param(160, ADV_NONCONN_IND, ADV_CHANNEL_ALL);
    if (!rc) {
        rc = ble_op_set_adv_data(sizeof(data), &data);
    }
    if (!rc) {
        rc = ble_op_adv_enable(1);
    }
    printf("[HW_TEST] BLE advertising P%u rc=%d\n", level, rc);
}
#endif

/*
 * 默认的系统事件处理函数
 * 当所有活动的app的事件处理函数都返回false时此函数会被调用
 */
void app_default_event_handler(struct sys_event *event)
{
    switch (event->type) {
    case SYS_KEY_EVENT:
        key_event_handler((struct key_event *)event->payload);
        break;
    case SYS_TOUCH_EVENT:
    case SYS_DEVICE_EVENT:
    case SYS_NET_EVENT:
        break;
    case SYS_BT_EVENT:
#if defined(CONFIG_BT_ENABLE) && !defined(CONFIG_AQUARIUM) && !defined(CONFIG_PVZ)
        if (event->from == BT_EVENT_FROM_CON &&
            ((struct bt_event *)event->payload)->event == BT_STATUS_INIT_OK) {
            hw_ble_start_advertising();
        }
#endif
        break;
    default:
        ASSERT(0, "unknow event type: %s\n", __func__);
        break;
    }
}

#if ENABLE_LCD_AXS15260D_TEST
static u32 *lcd_test_fb;

static void *lcd_axs15260d_frame_end_hook(void)
{
    return lcd_test_fb;
}

static void lcd_axs15260d_draw_test_pattern(u32 *fb)
{
    for (u32 y = 0; y < LCD_H; y++) {
        for (u32 x = 0; x < LCD_W; x++) {
            u32 r = (x * 255) / (LCD_W - 1);
            u32 g = (y * 255) / (LCD_H - 1);
            u32 b = 0x40;

            // 🎨 添加边框和中心线，便于肉眼判断旋转和扫描方向
            if ((x < 8) || (x >= LCD_W - 8) || (y < 8) || (y >= LCD_H - 8)) {
                fb[y * LCD_W + x] = 0x00ffffff;
            } else if ((x > (LCD_W / 2 - 4)) && (x < (LCD_W / 2 + 4))) {
                fb[y * LCD_W + x] = 0x00ff0000;
            } else if ((y > (LCD_H / 2 - 4)) && (y < (LCD_H / 2 + 4))) {
                fb[y * LCD_W + x] = 0x0000ff00;
            } else {
                fb[y * LCD_W + x] = (r << 16) | (g << 8) | b;
            }
        }
    }
}

static void lcd_axs15260d_test_task(void *p)
{
#if TCFG_LCD_ENABLE
    void *lcd_hdl;
    u8 *lcd_test_fb_raw;
    u32 buf_size = LCD_W * LCD_H * sizeof(u32);

    os_time_dly(20);
    printf("🖥️ AXS15260D 452x1280 MIPI LCD初始化开始\n");

    lcd_hdl = dev_open("lcd", NULL);
    if (!lcd_hdl) {
        printf("❌ AXS15260D LCD打开失败\n");
        while (1) {
            os_time_dly(100);
        }
    }

    printf("✅ AXS15260D LCD打开成功\n");

    lcd_test_fb_raw = zalloc(buf_size + 31);
    if (!lcd_test_fb_raw) {
        printf("❌ LCD测试帧缓存申请失败\n");
        while (1) {
            os_time_dly(100);
        }
    }

    // 🖥️ 按452x1280物理扫描方向直接绘制测试图，先排除旋转路径
    lcd_test_fb = (u32 *)(((u32)lcd_test_fb_raw + 31) & ~31);
    lcd_axs15260d_draw_test_pattern(lcd_test_fb);

    DcuFlushRegion(lcd_test_fb, buf_size);
    dev_ioctl(lcd_hdl, IOCTL_LCD_RGB_SET_ISR_CB, (u32)lcd_axs15260d_frame_end_hook);
    dev_ioctl(lcd_hdl, IOCTL_LCD_RGB_START_DISPLAY, (u32)lcd_test_fb);
    printf("✅ LCD物理方向测试画面已开始推送\n");

    //⏳ LCD硬件会持续读取这块显存，测试任务必须常驻，避免任务返回后进入异常路径
    while (1) {
        os_time_dly(100);
    }
#endif
}
#endif

#if TCFG_TP_DRIVER_ENABLE && defined(CONFIG_AC7923AF_MANUAL_TP_INIT) && defined(CONFIG_AC7923AF_ENABLE_TP_INIT)
static void tp_delayed_init_task(void *p)
{
    os_time_dly(150);

    printf("🖐️ AXS15260触摸延后初始化开始\n");
    if (tp_init() == 0) {
        tp_enable();
        tp_post_xy_ui_enable();
        printf("✅ AXS15260触摸初始化完成\n");
    } else {
        printf("⚠️ AXS15260触摸初始化失败，继续显示LVGL页面\n");
    }

    os_task_del("tp_delay_init");
}
#endif

/*
 * 应用程序主函数
 */
void app_main(void)
{
#ifdef CONFIG_DEVKIT_WORKSPACE
    extern const char *chipmoe_web_build(void);
    printf("[DevKit workspace] %s\n", chipmoe_web_build());
    printf("[workspace] reset mclr=%d sw=%d wdt=%d/%d lvd=%d por=%d exception=%d assert=%d\n",
           is_reset_source(P33_MCLR_RST), is_reset_source(P33_SOFT_RST),
           is_reset_source(P33_WDT_RST), is_reset_source(P11_WDT_RST),
           is_reset_source(P33_VDDIO_LVD_RST), is_reset_source(P33_VDDIO_POR_RST),
           is_system_reset(EXCEPTION_FLAG), is_system_reset(ASSERT_FLAG));
#endif
#if defined(CONFIG_BT_ENABLE) && !defined(CONFIG_AQUARIUM) && !defined(CONFIG_PVZ)
    u8 ble_addr[6];
    bt_make_ble_address(ble_addr, (u8 *)bt_get_mac_addr());
    le_controller_set_mac(ble_addr);
    bt_apply_rf_power_config();
    int bt_rc = btstack_init();
    if (bt_rc) {
        printf("[HW_TEST] BLE init rc=%d\n", bt_rc);
    }
#endif
    /* usb_subscreen_init() 已删除: Codex Pet 用 CDC_CLASS, 不需要 xfz1986 副屏 RX 任务 */
#if ENABLE_LCD_AXS15260D_TEST
    os_task_create(lcd_axs15260d_test_task, NULL, 10, 1000, 0, "lcd_axs15260d_task");
#endif
#ifdef USE_LVGL_V9_UI_DEMO
    int lvgl_v9_main_task_init(void);
    lvgl_v9_main_task_init();
#endif
#if TCFG_TP_DRIVER_ENABLE && defined(CONFIG_AC7923AF_MANUAL_TP_INIT) && defined(CONFIG_AC7923AF_ENABLE_TP_INIT)
    os_task_create(tp_delayed_init_task, NULL, 10, 768, 0, "tp_delay_init");
#endif
    /* 参考工程的 WS2812 循环变色测试任务不再随产品启动; 组件保留在
     * components/ws2812, 需要指示灯时按需调用 ws2812_init()/ws2812_set_color()。 */
}
