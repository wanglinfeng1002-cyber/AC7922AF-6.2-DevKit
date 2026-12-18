/*
 * WS2812 RGB LED 组件
 *
 * 适配工程：AC7923AF_Board
 * 数据引脚：PD8，使用板级配置中的 LEDC1
 * 数据格式：每颗 LED 3 字节，顺序为 G-R-B，高位先发
 */

#include "app_config.h"
#include "device/device.h"
#include "system/includes.h"
#include "generic/includes.h"
#include "asm/ledc.h"
#include "ws2812.h"

#ifndef WS2812_LEDC_NAME
#define WS2812_LEDC_NAME        "ledc1"
#endif

#ifndef WS2812_LED_NUM
#define WS2812_LED_NUM          1
#endif

#ifndef WS2812_BRIGHTNESS
#define WS2812_BRIGHTNESS       16
#endif

#define WS2812_BYTES_PER_LED    3
#define WS2812_BUF_SIZE         (WS2812_BYTES_PER_LED * WS2812_LED_NUM)

static u8 ws2812_buf[WS2812_BUF_SIZE] __attribute__((aligned(4)));
static void *ws2812_hdl;
static volatile u8 ws2812_paused;

void ws2812_pause(void)
{
    ws2812_paused = 1;
}

void ws2812_resume(void)
{
    ws2812_paused = 0;
}

int ws2812_init(void)
{
    if (ws2812_hdl) {
        return 0;
    }

    ws2812_hdl = dev_open(WS2812_LEDC_NAME, NULL);
    if (!ws2812_hdl) {
        printf("[WS2812] dev_open(%s) failed\n", WS2812_LEDC_NAME);
        return -1;
    }

    dev_ioctl(ws2812_hdl, IOCTL_LEDC_SET_LOOP_TIMES, 0);
    printf("[WS2812] init ok, AC7923AF PD8, %d LED(s), brightness %d\n",
           WS2812_LED_NUM, WS2812_BRIGHTNESS);

    return 0;
}

void ws2812_set_color(int idx, u8 r, u8 g, u8 b)
{
    u8 *p;

    if (idx < 0 || idx >= WS2812_LED_NUM) {
        return;
    }

    p = ws2812_buf + idx * WS2812_BYTES_PER_LED;
    p[0] = (u8)((u32)g * WS2812_BRIGHTNESS / 255);
    p[1] = (u8)((u32)r * WS2812_BRIGHTNESS / 255);
    p[2] = (u8)((u32)b * WS2812_BRIGHTNESS / 255);
}

void ws2812_show(void)
{
    if (!ws2812_hdl || ws2812_paused) {
        return;
    }

    dev_write(ws2812_hdl, ws2812_buf, WS2812_BUF_SIZE);
    dev_ioctl(ws2812_hdl, IOCTL_LEDC_WAIT_TX_END, 0);
}

void ws2812_clear(void)
{
    memset(ws2812_buf, 0, WS2812_BUF_SIZE);
    ws2812_show();
}

static void ws2812_set_all(u8 r, u8 g, u8 b)
{
    for (int i = 0; i < WS2812_LED_NUM; i++) {
        ws2812_set_color(i, r, g, b);
    }
    ws2812_show();
}

static void ws2812_test_task(void *p)
{
    const u8 color_table[][3] = {
        {255, 0, 0},
        {0, 255, 0},
        {0, 0, 255},
        {255, 255, 255},
        {0, 0, 0},
    };
    int color_idx = 0;

    printf("\n\n\n ------------AC7923AF WS2812 component test run %s-------------\n\n\n", __TIME__);

    if (ws2812_init() != 0) {
        while (1) {
            os_time_dly(100);
        }
    }

    ws2812_clear();

    while (1) {
        if (ws2812_paused) {
            memset(ws2812_buf, 0, WS2812_BUF_SIZE);
            while (ws2812_paused) {
                os_time_dly(10);
            }
        }

        ws2812_set_all(color_table[color_idx][0],
                       color_table[color_idx][1],
                       color_table[color_idx][2]);

        color_idx++;
        if (color_idx >= (sizeof(color_table) / sizeof(color_table[0]))) {
            color_idx = 0;
        }

        os_time_dly(100);
    }
}

int ws2812_start_test_task(void)
{
    return os_task_create(ws2812_test_task, NULL, 10, 1000, 0, "ws2812_test_task");
}

int c_main_ws2812(void)
{
    return ws2812_start_test_task();
}
