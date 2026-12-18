#include "app_config.h"
#include "system/includes.h"
#include "device/includes.h"
#include "device/gpio.h"
#include "device/iic.h"
#include "device/uart.h"
#include "usb/otg.h"
#include "asm/includes.h"
#include "asm/pwm.h"
#include "asm/power/power_reset.h"
#include "board.h"
#include "lcd_driver.h"
#include "sgm41542s.h"

/*
 * Early Boot Crash-Loop Guard in retained SRAM (0x0011FDF0).
 * Three consecutive resets within 6 seconds automatically drop into
 * WL83UBOOT1.00 USB download mode so broken firmware never bricks the board.
 */
#define CRASH_GUARD_ADDR   0x0011FDF0u
#define CRASH_GUARD_MAGIC  0x4D444755u /* "MDGU" */
#define CRASH_GUARD_LIMIT  3u

typedef struct {
    u32 magic;
    u32 count;
    u32 inv_count;
} crash_guard_t;

extern void go_mask_usb_updata(void);

UART0_PLATFORM_DATA_BEGIN(debug_uart)
    .disable_tx_irq = 1,
    .baudrate = 115200,
    .tx_pin   = TCFG_DEBUG_PORT,
    .rx_pin   = -1,
    .parity   = UART_PARITY_DISABLE,
    .flags    = UART_DEBUG,
UART0_PLATFORM_DATA_END();

SW_IIC_PLATFORM_DATA_BEGIN(touch_iic)
    .hd_level = GPIO_DRIVE_STRENGTH_2p5mA,
    .clk_pin = DEVKIT_TP_SCL_IO,
    .dat_pin = DEVKIT_TP_SDA_IO,
    .sw_iic_delay = 160,
    .sw_iic_byte_gap_time = 300,
SW_IIC_PLATFORM_DATA_END()

SW_IIC_PLATFORM_DATA_BEGIN(power_iic)
    .hd_level = GPIO_DRIVE_STRENGTH_2p5mA,
    .clk_pin = IO_PORTB_14,
    .dat_pin = IO_PORTB_15,
    .sw_iic_delay = 160,
    .sw_iic_byte_gap_time = 300,
SW_IIC_PLATFORM_DATA_END()

PWM_PLATFORM_DATA_BEGIN(backlight_pwm)
    .timer_pwm_port = { DEVKIT_LCD_BACKLIGHT_IO, -1, -1, -1 },
    .mcpwm_port = { -1, -1, -1, -1, -1, -1, -1, -1 },
    .pwm_config = {
        .pwm_ch = PWM_TIMER2_OPCH,
        .freq = 1000,
        .duty = 10,
        .point_bit = 1,
    },
PWM_PLATFORM_DATA_END()

LCD_PLATFORM_DATA_BEGIN(lcd_board)
    .lcd_name = DEVKIT_LCD_NAME,
    .lcd_io = {
        .lcd_reset       = DEVKIT_LCD_RESET_IO,
        .backlight       = DEVKIT_LCD_BACKLIGHT_IO,
        .backlight_value = 1,
        .lcd_cs          = -1,
        .lcd_rs          = -1,
    },
    .te_mode = {
        .gpio = -1,
    },
LCD_PLATFORM_DATA_END()

static struct lcd_platform_data lcd_platform = {
    .cfg_num = ARRAY_SIZE(lcd_board),
    .config_ptr = lcd_board,
};

static const struct otg_dev_data otg_data = {
    .usb_dev_en           = TCFG_USB_DEVICE,
    .slave_online_cnt     = 10,
    .slave_offline_cnt    = 10,
    .detect_mode          = OTG_CHARGE_MODE | OTG_SLAVE_MODE,
    .detect_time_interval = 50,
};

REGISTER_DEVICES(device_table) = {
    { "lcd",  &lcd_dev_ops, &lcd_platform },
    { "iic0", &iic_dev_ops, (void *)&touch_iic },
    { "iic1", &iic_dev_ops, (void *)&power_iic },
    { "pwm1", &pwm_dev_ops, (void *)&backlight_pwm },
    { "otg",  &usb_dev_ops, (void *)&otg_data },
};

static const power_param_t power_param = {
    .config       = LOWPOWER_CLOSE,
    .btosc_hz     = TCFG_OSC_FREQUENCY,
    .vddiom_lev   = VDDIOM_VOL_320V, /* External 3.3V DCDC present; never set 3.30V */
    .vddiow_lev   = VDDIOW_VOL_200V,
    .vdc14_lev    = DCVDD_VOL_140V,
    .osc_type     = OSC_TYPE_LRC,
    .osc_delay_us = 8000,
};

static const power_pdata_t power_pdata = {
    .power_param = &power_param,
};

#define CHARGER_IIC_WRITE (0x6b << 1)
static void *charger_iic;
static void *s_pwm_dev;
static uint8_t s_backlight_pct;

static int charger_select(u8 reg)
{
    int ret = dev_ioctl(charger_iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, CHARGER_IIC_WRITE);
    return ret ? ret : dev_ioctl(charger_iic, IOCTL_IIC_TX_BYTE, reg);
}

static int charger_read(u8 reg, u8 *value)
{
    dev_ioctl(charger_iic, IOCTL_IIC_START, 0);
    int ret = charger_select(reg);
    if (!ret) {
        ret = dev_ioctl(charger_iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, CHARGER_IIC_WRITE | 1);
    }
    if (!ret) {
        ret = dev_ioctl(charger_iic, IOCTL_IIC_RX_BYTE_WITH_NACK, (u32)value);
    }
    dev_ioctl(charger_iic, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(charger_iic, IOCTL_IIC_STOP, 0);
    return ret;
}

static int charger_write(u8 reg, u8 value)
{
    dev_ioctl(charger_iic, IOCTL_IIC_START, 0);
    int ret = charger_select(reg);
    if (!ret) {
        ret = dev_ioctl(charger_iic, IOCTL_IIC_TX_BYTE, value);
    }
    dev_ioctl(charger_iic, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(charger_iic, IOCTL_IIC_STOP, 0);
    return ret;
}

void board_prepare_display_power(void)
{
    static const sgm41542s_bus bus = { charger_read, charger_write };
    charger_iic = dev_open("iic1", NULL);
    if (!charger_iic) {
        printf("[MD_PWR] open iic1 failed\n");
        return;
    }
    int ret;
    sgm41542s_usb_prep prep;
    unsigned probes = 0;
    do {
        /* Keep IINDPM >= 1500mA before Wi-Fi PA calibration peak. */
        ret = sgm41542s_prepare_usb_input(&bus, 1500, 4100, &prep);
        if (ret || !prep.bc12_pending) {
            break;
        }
        msleep(20);
    } while (++probes < 30);

    printf("[MD_PWR] SGM41542S id=%02x ret=%d VBUS=%d IIN=%u->%u mA\n",
           prep.id, ret, prep.vbus_present, prep.before_ma, prep.after_ma);
    dev_close(charger_iic);
    charger_iic = NULL;
}

int board_set_backlight(uint8_t percent)
{
    if (percent > 100u) {
        percent = 100u;
    }
    if (!s_pwm_dev) {
        s_pwm_dev = dev_open("pwm1", NULL);
        if (!s_pwm_dev) {
            return -1;
        }
        pwm_config_t start_cfg = { .pwm_ch = PWM_TIMER2_OPCH, .point_bit = 1, .duty = 10 };
        dev_ioctl(s_pwm_dev, IOCTL_PWM_SET_RUN, (u32)&start_cfg);
    }
    if (percent == 0u) {
        pwm_config_t off_cfg = { .pwm_ch = PWM_TIMER2_OPCH, .point_bit = 1, .duty = 0 };
        dev_ioctl(s_pwm_dev, IOCTL_PWM_SET_DUTY, (u32)&off_cfg);
        s_backlight_pct = 0u;
        return 0;
    }
    pwm_config_t cfg = { .pwm_ch = PWM_TIMER2_OPCH, .point_bit = 1, .duty = percent };
    int ret = dev_ioctl(s_pwm_dev, IOCTL_PWM_SET_DUTY, (u32)&cfg);
    if (ret == 0) {
        s_backlight_pct = percent;
    }
    return ret;
}

int board_start_backlight(uint8_t initial_percent)
{
    if (initial_percent > 100u) {
        initial_percent = 100u;
    }
    if (initial_percent < 10u) {
        initial_percent = 10u;
    }
    /* Ramp duty gradually to prevent SY7200 boost inrush voltage dip */
    uint8_t steps[] = { 10u, 25u, 45u, initial_percent };
    int ret = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(steps); ++i) {
        uint8_t target = steps[i] > initial_percent ? initial_percent : steps[i];
        ret = board_set_backlight(target);
        if (ret != 0) {
            gpio_direction_output(DEVKIT_LCD_BACKLIGHT_IO, 0);
            return ret;
        }
        msleep(80);
        if (target == initial_percent) {
            break;
        }
    }
    printf("[MD_LCD] Backlight PWM active at %u%%\n", s_backlight_pct);
    return 0;
}

uint8_t board_get_backlight(void)
{
    return s_backlight_pct;
}

int board_user_key_pressed(void)
{
    return gpio_read(DEVKIT_USER_KEY_IO) == 0;
}

static void crash_guard_check(void)
{
    volatile crash_guard_t *cg = (volatile crash_guard_t *)CRASH_GUARD_ADDR;
    if (is_reset_source(P33_VDDIO_POR_RST) || is_reset_source(MSYS_DVDD_POR_RST)) {
        cg->magic = CRASH_GUARD_MAGIC;
        cg->count = 1u;
        cg->inv_count = ~1u;
        return;
    }
    if (cg->magic == CRASH_GUARD_MAGIC && cg->count == ~cg->inv_count) {
        u32 next = cg->count + 1u;
        if (next >= CRASH_GUARD_LIMIT) {
            cg->magic = 0u;
            cg->count = 0u;
            cg->inv_count = ~0u;
            printf("[MD_BOOT] Crash-loop guard triggered (%u resets), entering USB boot\n", next);
            go_mask_usb_updata();
        }
        cg->count = next;
        cg->inv_count = ~next;
    } else {
        cg->magic = CRASH_GUARD_MAGIC;
        cg->count = 1u;
        cg->inv_count = ~1u;
    }
}

void board_mark_boot_stable(void)
{
    volatile crash_guard_t *cg = (volatile crash_guard_t *)CRASH_GUARD_ADDR;
    if (cg->magic == CRASH_GUARD_MAGIC && cg->count != 0u) {
        cg->count = 0u;
        cg->inv_count = ~0u;
        printf("[MD_BOOT] Boot stable, crash-loop counter cleared\n");
    }
}

void debug_uart_init(void)
{
    uart_init(&debug_uart);
    const char *mark = "\r\n[MacDisplay] UART ready PB6/115200\r\n";
    while (*mark) {
        putbyte(*mark++);
    }
}

void power_early_flowing(void)
{
    PORT_TABLE(g);
    PORT_PROTECT(TCFG_DEBUG_PORT);
    power_early_init((u32)gpio_config);
    power_set_mode(PWR_DCDC15);
}

void board_early_init(void)
{
    power_control(PCONTROL_PD_VDDIO_KEEP, VDDIO_KEEP_TYPE_NORMAL);
    power_control(PCONTROL_SF_VDDIO_KEEP, VDDIO_KEEP_TYPE_NORMAL);
    gpio_direction_output(DEVKIT_LCD_BACKLIGHT_IO, 0);
    power_init(&power_pdata);
    mclr_reset_disable(); /* PD8 is RGB_DIN on this board */
    gpio_set_mode(DEVKIT_USER_KEY_IO, GPIO_INPUT_PULL_UP_10K);
    crash_guard_check();
    devices_init();
}

void board_init(void)
{
}
