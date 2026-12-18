#include "app_config.h"
#include "system/includes.h"
#include "asm/exti.h"
#include "device/gpio.h"
#include "device/iic.h"
#include "lcd_config.h"
#include "touch_axs15260.h"

#define AXS_ADDRESS 0x3b
#define AXS_VERSION_REG 0x0c

static void *bus;
static volatile u32 irq_count;

static int read_report(int reg, u8 *data, unsigned int length)
{
    dev_ioctl(bus, IOCTL_IIC_START, 0);
    int ret = 0;
    if (reg >= 0) {
        ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_START_BIT, AXS_ADDRESS << 1);
        if (!ret) {
            ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE, (u32)reg);
        }
    }
    if (!ret) {
        ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_START_BIT, (AXS_ADDRESS << 1) | 1);
    }
    for (unsigned int i = 0; !ret && i < length; ++i) {
        const int cmd = i + 1 == length ? IOCTL_IIC_RX_BYTE_WITH_NACK : IOCTL_IIC_RX_BYTE_WITH_ACK;
        ret = dev_ioctl(bus, cmd, (u32)&data[i]);
    }
    dev_ioctl(bus, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(bus, IOCTL_IIC_STOP, 0);
    return ret;
}

static void touch_irq(void *arg, unsigned int gpio)
{
    (void)arg;
    (void)gpio;
    ++irq_count;
}

int touch_axs15260_init(void)
{
    gpio_set_mode(DEVKIT_TP_INT_IO, GPIO_INPUT_PULL_UP_10K);
    gpio_direction_output(DEVKIT_TP_RESET_IO, 0);
    msleep(20);
    gpio_direction_output(DEVKIT_TP_RESET_IO, 1);
    msleep(120);
    bus = dev_open("iic0", NULL);
    if (!bus) {
        printf("[TP] 打开 iic0 失败\n");
        return -1;
    }

    u8 version[2] = {0};
    int ret = read_report(AXS_VERSION_REG, version, sizeof(version));
    if (ret) {
        printf("[TP] AXS15260 @0x3B 版本读回失败 %d，继续监听中断\n", ret);
    } else {
        printf("[TP] AXS15260 @0x3B 版本 %02x%02x\n", version[0], version[1]);
    }
    ret = exti_init(DEVKIT_TP_INT_IO, EDGE_NEGATIVE, touch_irq, NULL);
    if (ret < 0) {
        dev_close(bus);
        bus = NULL;
        return ret;
    }
    printf("[TP] PA13 下降沿监听已启动\n");
    return 0;
}

bool touch_axs15260_poll(struct touch_sample *sample)
{
    static u32 seen;
    static unsigned int read_errors;
    static u32 failed_irq, retry_at;
    const u32 received = irq_count;
    if (!bus || received == seen) {
        return false;
    }
    if (read_errors && failed_irq == received && (s32)(timer_get_ms() - retry_at) < 0) return false;

    /* 厂家报文由直接读事务取得，只有版本查询需要先写寄存器。 */
    u8 report[8];
    int ret = read_report(-1, report, sizeof(report));
    if (ret) {
        failed_irq = received;
        retry_at = timer_get_ms() + 20;
        if (read_errors++ == 0) {
            printf("[TP] 读触点失败 %d\n", ret);
        }
        return false;
    }
    seen = received;
    read_errors = 0;
    /* 实测旧 792 同屏会返回全 FF 空帧和带状态标志的帧，均不改变触点。 */
    if (report[0] != 0 || report[1] > 5) {
        return false;
    }
    const u8 event = report[2] >> 6;
    const u16 x = ((report[2] & 0x0f) << 8) | report[3];
    const u16 y = ((report[4] & 0x0f) << 8) | report[5];
    if (!report[1] || event == 1) {
        sample->pressed = false;
        return true;
    }
    if (event > 2 || x >= PANEL_W || y >= PANEL_H) {
        return false;
    }
    sample->x = y;
    sample->y = PANEL_W - 1 - x;
    sample->pressed = true;
    return true;
}
