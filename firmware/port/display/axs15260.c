#include "lcd_config.h"
#include "tp_driver.h"
#include "asm/exti.h"
#include "device/gpio.h"
#include "perf_counter.h"
#include "iic.h"

#if TCFG_TP_AXS15260_ENABLE

#define LOG_TAG_CONST       TP
#define LOG_TAG             "[TP]"
#define LOG_ERROR_ENABLE
#define LOG_INFO_ENABLE
#define LOG_DEBUG_ENABLE
/* #define LOG_DUMP_ENABLE */
#include "debug.h"
#undef  _LOG_TAG
#define _LOG_TAG "[TP]AXS15260>"

/* 🛡️ 必须用 INT 中断模式(=1)!真机三轮实锤:盲轮询在 IC 无数据时读到的内容
 *    是【未定义】的——有时全 FF、有时全 0、有时固定循环垃圾(每次开机不同),
 *    会被误解析成幻触/触发 ESD 复位循环。厂商 Linux 驱动同样纯读不寻址,
 *    但只在 INT(PA13,数据就绪)时才读,这才是该 IC 的正确用法。 */
#define AXS15260_READ_XY_MODE          1
#define AXS15260_POLLING_XY_TIME       30
#define AXS15260_INT_EDGE              EDGE_NEGATIVE
/* 🔍 触摸状态切换时打印原始帧(诊断幻触指纹用,确认后可关) */
#if WORKSPACE_OPTIMIZED
#define AXS15260_DEBUG_RAW_FRAME       0
#else
#define AXS15260_DEBUG_RAW_FRAME       1
#endif

#define AXS15260_IIC_ADDR              0x3B
#define AXS15260_WRCMD                 (AXS15260_IIC_ADDR << 1)
#define AXS15260_RDCMD                 ((AXS15260_IIC_ADDR << 1) | 1)
#define AXS15260_REG_VERSION           0x0C
#define AXS15260_TOUCH_BUF_SIZE        8
#define AXS15260_TOUCH_MAX_POINTS      5
/* 事件类型(厂商 AXS15260_Linux_Driver: 0=DOWN 1=UP 2=CONTACT,3 非法) */
#define AXS15260_EVT_DOWN              0
#define AXS15260_EVT_UP                1
#define AXS15260_EVT_CONTACT           2
// 🧭 触摸 IC 上报的是面板物理竖屏坐标，不能跟随 LVGL 横屏逻辑分辨率变化。
#define AXS15260_TOUCH_PHYS_W          452
#define AXS15260_TOUCH_PHYS_H          1280

static void(*tp_drdy_sem_post_func)(void);
static void *iic;
static int axs15260_int_id = -1;
static u16 axs15260_timer_id;
static const tp_platform_data_t *axs15260_pd_data;   /* 🛡️ ESD 自恢复复位用 */

/* 🛡️ ESD 自恢复:连续读到 N 帧非法数据(I2C 指针失步/IC 跑飞,真机实锤会读出
 *    随机垃圾流最后全 FF 且触摸失效)则硬复位触摸 IC(参考厂商驱动 axs_esd.c) */
#define AXS15260_ESD_INVALID_LIMIT     50    /* 连续非法帧阈值(~1.5s@30ms) */

static int axs15260_iic_read_direct(u8 *buf, u8 len)
{
    int ret = 0;

    if (!buf || !len) {
        return -EINVAL;
    }

    dev_ioctl(iic, IOCTL_IIC_START, 0);

    if (dev_ioctl(iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, AXS15260_RDCMD)) {
        log_error("❌ 触摸IIC读地址无应答");
        ret = -EIO;
        goto exit;
    }

    for (u8 i = 0; i < len; i++) {
        u32 cmd = (i == (len - 1)) ? IOCTL_IIC_RX_BYTE_WITH_STOP_BIT : IOCTL_IIC_RX_BYTE_WITH_ACK;
        if (dev_ioctl(iic, cmd, (u32)&buf[i])) {
            log_error("❌ 触摸IIC读取失败: %d", i);
            ret = -EIO;
            goto exit;
        }
    }

exit:
    dev_ioctl(iic, IOCTL_IIC_STOP, 0);
    return ret;
}

static int axs15260_iic_write_read(u8 reg, u8 *buf, u8 len)
{
    int ret = 0;

    if (!buf || !len) {
        return -EINVAL;
    }

    dev_ioctl(iic, IOCTL_IIC_START, 0);

    if (dev_ioctl(iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, AXS15260_WRCMD)) {
        log_error("❌ 触摸IIC写地址无应答");
        ret = -EIO;
        goto exit;
    }

    if (dev_ioctl(iic, IOCTL_IIC_TX_BYTE, reg)) {
        log_error("❌ 触摸IIC寄存器写入失败: 0x%x", reg);
        ret = -EIO;
        goto exit;
    }

    if (dev_ioctl(iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, AXS15260_RDCMD)) {
        log_error("❌ 触摸IIC重复起始读地址无应答");
        ret = -EIO;
        goto exit;
    }

    for (u8 i = 0; i < len; i++) {
        u32 cmd = (i == (len - 1)) ? IOCTL_IIC_RX_BYTE_WITH_STOP_BIT : IOCTL_IIC_RX_BYTE_WITH_ACK;
        if (dev_ioctl(iic, cmd, (u32)&buf[i])) {
            log_error("❌ 触摸IIC寄存器读取失败: %d", i);
            ret = -EIO;
            goto exit;
        }
    }

exit:
    dev_ioctl(iic, IOCTL_IIC_STOP, 0);
    return ret;
}

static int axs15260_get_version(u16 *version)
{
    u8 buf[2] = {0};
    int ret = axs15260_iic_write_read(AXS15260_REG_VERSION, buf, sizeof(buf));

    if (ret) {
        return ret;
    }

    *version = ((u16)buf[0] << 8) | buf[1];
    return 0;
}

static void axs15260_interrupt(void *arg, u32 parm)
{
    if (tp_drdy_sem_post_func) {
        tp_drdy_sem_post_func();
    }
}

static int axs15260_int_enable(const tp_platform_data_t *pd_data)
{
#if AXS15260_READ_XY_MODE
    if (axs15260_int_id < 0) {
        axs15260_int_id = exti_init(pd_data->int_pin, AXS15260_INT_EDGE, axs15260_interrupt, NULL);
        if (axs15260_int_id < 0) {
            axs15260_int_id = -1;
            return -EINVAL;
        }
    }
#else
    if (axs15260_timer_id == 0) {
        axs15260_timer_id = sys_s_hi_timer_add(NULL, axs15260_interrupt, AXS15260_POLLING_XY_TIME);
        if (axs15260_timer_id == 0) {
            return -EINVAL;
        }
    }
#endif

    if (pd_data->int_pin != -1) {
        gpio_set_mode(pd_data->int_pin, GPIO_INPUT_PULL_UP_10K);
    }

    return 0;
}

static int axs15260_int_disable(const tp_platform_data_t *pd_data)
{
#if AXS15260_READ_XY_MODE
    if (axs15260_int_id >= 0) {
        exti_uninit(axs15260_int_id);
        axs15260_int_id = -1;
    }
#else
    if (axs15260_timer_id > 0) {
        sys_s_hi_timer_del((u16)axs15260_timer_id);
        axs15260_timer_id = 0;
    }
#endif
    return 0;
}

static void axs15260_reset(const tp_platform_data_t *pd_data)
{
    if (pd_data->rst_pin == -1) {
        return;
    }

    log_info("🔧 AXS15260触摸复位");
    gpio_direction_output(pd_data->rst_pin, 1);
    os_time_dly(1);
    gpio_direction_output(pd_data->rst_pin, 0);
    os_time_dly(1);
    gpio_direction_output(pd_data->rst_pin, 1);
    os_time_dly(12);
}

/* 🛡️ 触摸 IC 刚复位后往往还没准备好应答 I2C，单次读版本极易失败。
 *    这里重试若干次(每次间隔 ~20ms)，给 IC 上电/复位后的启动留出余量。 */
#define AXS15260_ONLINE_RETRY          5

static int axs15260_check_online(void)
{
    u16 version = 0;
    int ret = -ENODEV;

    for (u8 i = 0; i < AXS15260_ONLINE_RETRY; i++) {
        ret = axs15260_get_version(&version);
        if (!ret) {
            /* 🖨️ 用 printf 而非 log_info：JieLi 运行时日志系统常被关闭，
             *    log_* 不出串口，printf 才能稳定打出，便于真机定位。 */
            printf("[TP]✅ AXS15260触摸在线，版本: 0x%04x (第%u次)\n", version, i + 1);
            return 0;
        }
        if (i + 1 < AXS15260_ONLINE_RETRY) {
            os_time_dly(2);   /* ~20ms 后重试，最后一次失败不再等待 */
        }
    }

    printf("[TP]❌ AXS15260触摸版本读取失败(重试%u次仍无应答，检查 I2C 接线/上拉/地址)\n",
           AXS15260_ONLINE_RETRY);
    return -ENODEV;
}

static void axs15260_get_xy(tp_info_t *data)
{
    u8 buf[AXS15260_TOUCH_BUF_SIZE] = {0xff};
    u8 gesture;
    u8 point_byte;
    u8 point_num;
    u8 esd_flag;
    u8 event;
    static tp_info_t temp = {0};
    static tp_press_status_t last_status = TP_STATUS_RELEASE;
    static u16 invalid_cnt = 0;

    if (axs15260_iic_read_direct(buf, sizeof(buf))) {
        /* 🛡️ I2C 无应答也计入异常:IC 挂死到不回 ACK 同样靠硬复位恢复 */
        if (++invalid_cnt >= AXS15260_ESD_INVALID_LIMIT && axs15260_pd_data) {
            printf("[TP]💥 连续 %u 次 I2C 异常,判定 IC 跑飞,执行硬复位恢复\n", invalid_cnt);
            axs15260_reset(axs15260_pd_data);
            invalid_cnt = 0;
            if (last_status == TP_STATUS_PRESS) {
                last_status = TP_STATUS_RELEASE;
                temp.status = TP_STATUS_RELEASE;
                data->x = temp.x;
                data->y = temp.y;
                data->status = TP_STATUS_RELEASE;
                return;
            }
        }
        data->status = TP_STATUS_NULL;
        return;
    }

    /* ✅ 全 FF 帧 = IC 空闲的正常应答(current-address 盲读无新数据),
     *    真机实锤:每次触摸报文之后紧跟全 FF,不是异常!不计入 ESD 看门狗。 */
    if (buf[0] == 0xff && buf[1] == 0xff && buf[2] == 0xff && buf[3] == 0xff &&
        buf[4] == 0xff && buf[5] == 0xff && buf[6] == 0xff && buf[7] == 0xff) {
        data->status = TP_STATUS_NULL;
        return;
    }

    gesture = buf[0];
    point_byte = buf[1];
    point_num = point_byte & 0x0f;
    esd_flag = point_byte >> 4;

    /* 🛡️ 非法帧过滤(真机指纹实锤):
     *    - IC 周期状态帧 raw=0b 43 90 fa...(gesture=0x0b,esd=0x4)曾被误解析成按压 13s
     *    - I2C 指针失步/IC 跑飞时会读出连续随机垃圾流(最后全 FF,触摸失效)
     *    正常触摸帧恒为 gesture=0 且 esd=0,其余一律丢弃;连续非法帧达阈值则硬复位 IC。 */
    {
        if (gesture != 0 || esd_flag != 0 || point_num > AXS15260_TOUCH_MAX_POINTS) {
            invalid_cnt++;
#if AXS15260_DEBUG_RAW_FRAME
            if (invalid_cnt <= 3 || (invalid_cnt % 100) == 0) {   /* 限流,防刷屏 */
                printf("[TP]丢弃非法帧#%u raw=%02x %02x %02x %02x %02x %02x %02x %02x\n",
                       invalid_cnt, buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7]);
            }
#endif
            /* 🛡️ ESD 自恢复:IC 跑飞不会自愈,拉复位脚重启触摸 IC */
            if (invalid_cnt >= AXS15260_ESD_INVALID_LIMIT && axs15260_pd_data) {
                printf("[TP]💥 连续 %u 帧非法,判定 IC 跑飞,执行硬复位恢复\n", invalid_cnt);
                axs15260_reset(axs15260_pd_data);
                invalid_cnt = 0;
                if (last_status == TP_STATUS_PRESS) {
                    last_status = TP_STATUS_RELEASE;
                    temp.status = TP_STATUS_RELEASE;
                    data->x = temp.x;
                    data->y = temp.y;
                    data->status = TP_STATUS_RELEASE;
                    return;
                }
            }
            data->status = TP_STATUS_NULL;
            return;
        }
        invalid_cnt = 0;   /* 读到合法帧(含空闲全0帧):清计数 */
    }

    if (point_num > 0) {
        u16 x = ((u16)(buf[2] & 0x0f) << 8) | buf[3];
        u16 y = ((u16)(buf[4] & 0x0f) << 8) | buf[5];
        event = buf[2] >> 6;

        if (x >= AXS15260_TOUCH_PHYS_W || y >= AXS15260_TOUCH_PHYS_H) {
            data->status = TP_STATUS_NULL;
            return;
        }

        /* 🛡️ 事件字段仅 0/1/2 合法(厂商驱动定义),3=脏数据丢弃 */
        if (event > AXS15260_EVT_CONTACT) {
#if AXS15260_DEBUG_RAW_FRAME
            printf("[TP]丢弃非法事件帧 raw=%02x %02x %02x %02x %02x %02x %02x %02x\n",
                   buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7]);
#endif
            data->status = TP_STATUS_NULL;
            return;
        }

        temp.x = x;
        temp.y = y;
        temp.status = (event == AXS15260_EVT_UP) ? TP_STATUS_RELEASE : TP_STATUS_PRESS;
#if AXS15260_DEBUG_RAW_FRAME
        if (temp.status != last_status) {
            printf("[TP]%s ev=%d x=%d y=%d raw=%02x %02x %02x %02x %02x %02x %02x %02x\n",
                   temp.status == TP_STATUS_PRESS ? "按下" : "抬起",
                   event, x, y,
                   buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7]);
        }
#endif
        last_status = temp.status;
    } else {
        if (last_status == TP_STATUS_PRESS) {
            temp.status = TP_STATUS_RELEASE;
            last_status = TP_STATUS_RELEASE;
#if AXS15260_DEBUG_RAW_FRAME
            printf("[TP]抬起(补发,point_num=0)\n");
#endif
        } else {
            data->status = TP_STATUS_NULL;
            return;
        }
    }

    data->x = temp.x;
    data->y = temp.y;
    data->status = temp.status;
}

static int axs15260_init(const tp_platform_data_t *pd_data, void(*post_func)(void))
{
    /* 🖨️ 全程用 printf 打关键节点：JieLi log_* 运行时常被关闭，出问题时串口看不到
     *    驱动内部原因，只剩 app 层一句笼统的"初始化失败"。 */
    printf("[TP]🖐️ AXS15260初始化开始 if=%s rst=%d int=%d\n",
           pd_data->interface, pd_data->rst_pin, pd_data->int_pin);

    axs15260_pd_data = pd_data;   /* 🛡️ 供 ESD 自恢复复位使用 */

    /* ⚠️ 先打开 I2C 再复位：dev_open 会完成软件 I2C 的 GPIO 配置，
     *    之前顺序是先复位后开总线，复位期间引脚状态未定义。 */
    iic = dev_open(pd_data->interface, NULL);
    if (!iic) {
        printf("[TP]❌ 打开触摸IIC失败: %s（检查 board.c 是否注册该 iic 设备）\n",
               pd_data->interface);
        return -EINVAL;
    }

    axs15260_reset(pd_data);

    if (axs15260_check_online()) {
        dev_close(iic);
        iic = NULL;
        return -ENODEV;
    }

    tp_drdy_sem_post_func = post_func;

    if (axs15260_int_enable(pd_data)) {
        printf("[TP]❌ AXS15260触摸中断(INT=%d)启动失败\n", pd_data->int_pin);
        dev_close(iic);
        iic = NULL;
        return -EINVAL;
    }

    printf("[TP]✅ AXS15260触摸初始化完成\n");
    return 0;
}

static int axs15260_deinit(const tp_platform_data_t *pd_data)
{
    log_info("🔧 AXS15260触摸反初始化");

    axs15260_int_disable(pd_data);

    if (pd_data->rst_pin != -1) {
        gpio_set_mode(pd_data->rst_pin, GPIO_DEINIT);
    }

    if (pd_data->int_pin != -1) {
        gpio_set_mode(pd_data->int_pin, GPIO_DEINIT);
    }

    if (iic) {
        dev_close(iic);
        iic = NULL;
    }

    return 0;
}

static int axs15260_sleep(const tp_platform_data_t *pd_data)
{
    return 0;
}

static int axs15260_wakeup(const tp_platform_data_t *pd_data)
{
    axs15260_reset(pd_data);
    return 0;
}

REGISTER_TP_DRIVER(axs15260_driver) = {
    .ic_name = "AXS15260",
    .init = axs15260_init,
    .get_xy_and_status = axs15260_get_xy,
    .check_online = axs15260_check_online,
    .deinit = axs15260_deinit,
    .sleep = axs15260_sleep,
    .wakeup = axs15260_wakeup,
    .reset = axs15260_reset,
};

#endif
