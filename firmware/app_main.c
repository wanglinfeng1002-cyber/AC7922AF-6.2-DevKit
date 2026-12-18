#include <stdlib.h>
#include "app_config.h"
#include "system/includes.h"
#include "device/device.h"
#include "device/gpio.h"
#include "asm/dcache.h"
#include "asm/irq.h"
#include "asm/sfc_norflash_api.h"
#include "asm/dsi_api.h"
#include "board.h"
#include "lcd_config.h"
#include "lcd_driver.h"
#include "touch_axs15260.h"

const struct irq_info irq_info_table[] = {
    { -1, -1, -1 },
};

const struct task_info task_info_table[] = {
    { "app_core",  15, 2048, 1024 },
    { "sys_event", 29,  512,    0 },
    { "systimer",  14,  256,    0 },
    { "sys_timer",  9,  512,  128 },
    { 0, 0, 0, 0 },
};

static u16 framebuffer[2][PANEL_H][PANEL_W] __attribute__((aligned(32)));
static void *volatile pending_frame;
static volatile u32 scanned_frames;
static OS_SEM frame_swapped;

static void *on_frame_end(void)
{
    ++scanned_frames;
    void *next = pending_frame;
    if (next) {
        pending_frame = NULL;
        os_sem_post(&frame_swapped);
    }
    return next;
}

static inline void put_landscape_pixel(u16 frame[PANEL_H][PANEL_W], int lx, int ly, u16 color)
{
    frame[lx][PANEL_W - 1 - ly] = color;
}

static void draw_pattern(u16 frame[PANEL_H][PANEL_W], const struct touch_sample *touch)
{
    static const u16 bars[] = { 0xffff, 0xffe0, 0x07ff, 0x07e0, 0xf81f, 0xf800, 0x001f, 0x1082 };
    for (int lx = 0; lx < LCD_W; ++lx) {
        const u16 bar = bars[lx / (LCD_W / ARRAY_SIZE(bars))];
        const int border_x = (lx < 2 || lx >= LCD_W - 2);
        for (int ly = 0; ly < LCD_H; ++ly) {
            const int border_y = (ly < 2 || ly >= LCD_H - 2);
            put_landscape_pixel(frame, lx, ly, (border_x || border_y) ? 0xffff : bar);
        }
    }
    if (!touch) {
        return;
    }
    /* 十字中心就是当前触点，边界处裁剪笔划。 */
    for (int dy = -14; dy <= 14; ++dy) {
        const int ly = touch->y + dy;
        if (ly < 0 || ly >= LCD_H) {
            continue;
        }
        for (int dx = -14; dx <= 14; ++dx) {
            const int lx = touch->x + dx;
            if (lx < 0 || lx >= LCD_W || (abs(dx) > 3 && abs(dy) > 3)) {
                continue;
            }
            const u16 c = (abs(dx) < 2 || abs(dy) < 2)
                ? (touch->pressed ? 0xfd20 : 0xffff)
                : 0x1082;
            put_landscape_pixel(frame, lx, ly, c);
        }
    }
}

static void log_panel_status(void)
{
    u8 power = 0;
    u8 format = 0;
    /* 在 MIPI_START_DISPLAY 之前的 LP 命令态读取，不打断 Video Mode 与 DMM。 */
    dcs_set_max_packet_size(1);
    const u8 power_bta = dcs_read_parm(0x0a, &power, 1);
    const u8 format_bta = dcs_read_parm(0x0c, &format, 1);
    printf("[LCD] DCS 0A=%02x BTA=%02x 0C=%02x BTA=%02x\n",
           power, power_bta, format, format_bta);
}

static void test_screen(void *arg)
{
    (void)arg;
    board_prepare_display_power();
    msleep(200);
    draw_pattern(framebuffer[0], NULL);
    DcuFlushRegion((u32 *)framebuffer[0], sizeof(framebuffer[0]));

    void *lcd = dev_open("lcd", NULL);
    if (!lcd) {
        printf("[LCD] 打开屏失败\n");
        return;
    }
    log_panel_status();
    int ret = os_sem_create(&frame_swapped, 0);
    if (ret) {
        printf("[LCD] 创建换帧信号量失败 %d\n", ret);
        dev_close(lcd);
        return;
    }
    ret = dev_ioctl(lcd, IOCTL_LCD_RGB_SET_ISR_CB, (u32)on_frame_end);
    if (!ret) {
        ret = dev_ioctl(lcd, IOCTL_LCD_RGB_START_DISPLAY, (u32)framebuffer[0]);
    }
    for (unsigned int i = 0; !ret && i < 20 && !scanned_frames; ++i) {
        msleep(10);
    }
    if (ret || !scanned_frames) {
        printf("[LCD] 未收到扫描帧，启动结果 %d\n", ret);
        dev_close(lcd);
        os_sem_del(&frame_swapped, 0);
        return;
    }

    printf("[LCD] 首帧已扫描\n");
    ret = touch_axs15260_init();
    if (ret) {
        printf("[TP] 初始化失败 %d\n", ret);
    }
    msleep(350);
    ret = board_start_backlight();
    if (ret) {
        printf("[LCD] 背光启动失败 %d\n", ret);
    }

    struct touch_sample previous = {0};
    struct touch_sample sample = {0};
    unsigned int back = 1;
    u32 last_time = timer_get_ms();
    u32 last_count = scanned_frames;
    while (1) {
        if (touch_axs15260_poll(&sample) &&
            (sample.pressed != previous.pressed || sample.x != previous.x || sample.y != previous.y)) {
            if (sample.pressed != previous.pressed) {
                printf("[TP] %s x=%u y=%u\n", sample.pressed ? "按下" : "抬起", sample.x, sample.y);
            }
            draw_pattern(framebuffer[back], &sample);
            DcuFlushRegion((u32 *)framebuffer[back], sizeof(framebuffer[back]));
            pending_frame = framebuffer[back];
            if (os_sem_pend(&frame_swapped, 12)) {
                unsigned long flags;
                local_irq_save(flags);
                bool still_pending = (pending_frame != NULL);
                pending_frame = NULL;
                local_irq_restore(flags);
                if (!still_pending) {
                    os_sem_pend(&frame_swapped, 0);
                    back ^= 1;
                    previous = sample;
                } else {
                    printf("[LCD] 等待帧切换超时，撤回本次提交\n");
                }
            } else {
                back ^= 1;
                previous = sample;
            }
        }

        const u32 now = timer_get_ms();
        if (now - last_time >= 5000) {
            const u32 count = scanned_frames;
            const u32 fps = (count - last_count) * 10000 / (now - last_time);
            printf("[LCD] 扫描帧=%u 帧率=%u.%u Hz\n", count, fps / 10, fps % 10);
            last_time = now;
            last_count = count;
        }
        msleep(5);
    }
}

void app_main(void)
{
    const u8 *uid = get_norflash_uuid(0);
    if (uid) {
        printf("DevKit UID=%02X%02X%02X%02X%02X%02X%02X%02X\n",
               uid[0], uid[1], uid[2], uid[3], uid[4], uid[5], uid[6], uid[7]);
    }
    printf("[DevKit v0.2] AXS15260D 6.2in 452x1280; 4-Lane RGB888; test 1280x452\n");
    int ret = thread_fork("lcd_test", 18, 4096, 0, NULL, test_screen, NULL);
    if (ret) {
        printf("[LCD] 创建测试线程失败 %d\n", ret);
    }
}
