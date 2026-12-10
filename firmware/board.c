#include "app_config.h"
#include "system/includes.h"
#include "device/includes.h"
#include "device/gpio.h"
#include "device/iic.h"
#include "device/uart.h"
#include "asm/includes.h"
#include "asm/pwm.h"
#include "asm/power/power_reset.h"
#include "board.h"
#include "lcd_driver.h"
#include "sgm41542s.h"

UART0_PLATFORM_DATA_BEGIN(debug_uart)
    .disable_tx_irq = 1,
    .baudrate = TCFG_DEBUG_BAUDRATE,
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

/* SGM41542S 与 MSA321 共用主板 PB14/PB15 总线。 */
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

REGISTER_DEVICES(device_table) = {
    { "lcd", &lcd_dev_ops, &lcd_platform },
    { "iic0", &iic_dev_ops, (void *)&touch_iic },
    { "iic1", &iic_dev_ops, (void *)&power_iic },
    { "pwm1", &pwm_dev_ops, (void *)&backlight_pwm },
};

static const power_param_t power_param = {
    .config       = LOWPOWER_CLOSE,
    .btosc_hz     = TCFG_OSC_FREQUENCY,
    .vddiom_lev   = VDDIOM_VOL_320V,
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
        printf("[POWER] 打开 SGM41542S 总线失败\n");
        return;
    }
    int ret;
    sgm41542s_usb_prep prep;
    unsigned probes = 0;
    /* 本测试无射频校准，使用 AIGallery 稳态的 1 A 供电目标。 */
    do {
        ret = sgm41542s_prepare_usb_input(&bus, 1000, 4100, &prep);
        if (ret || !prep.bc12_pending) {
            break;
        }
        msleep(20);
    } while (++probes < 30);
    printf("[POWER] SGM41542S id=%02x ret=%d VBUS=%d BC12=%d PG=%d IIN=%u->%u mA\n",
           prep.id, ret, prep.vbus_present, prep.bc12_pending, !!(prep.status & 0x04),
           prep.before_ma, prep.after_ma);
    printf("[POWER] REG01=%02x->%02x PFM_DIS=%d SYS_MIN=%u VINDPM=%u mV\n",
           prep.reg01_before, prep.reg01_after, prep.pfm_dis_after,
           prep.after_sys_min_mv, prep.after_vindpm_mv);
    dev_close(charger_iic);
    charger_iic = NULL;
}

int board_start_backlight(void)
{
    void *pwm = dev_open("pwm1", NULL);
    if (!pwm) {
        return -1;
    }
    pwm_config_t config = { .pwm_ch = PWM_TIMER2_OPCH, .point_bit = 1 };
    const unsigned levels[] = { 10, 20, 30 };
    config.duty = levels[0];
    int ret = dev_ioctl(pwm, IOCTL_PWM_SET_RUN, (u32)&config);
    for (unsigned i = 0; !ret && i < ARRAY_SIZE(levels); ++i) {
        config.duty = levels[i];
        ret = dev_ioctl(pwm, IOCTL_PWM_SET_DUTY, (u32)&config);
        if (!ret) {
            printf("[LCD] PB1 背光 PWM 1 kHz，占空比 %u%%\n", levels[i]);
            msleep(150);
        }
    }
    if (ret) {
        dev_close(pwm);
        gpio_direction_output(DEVKIT_LCD_BACKLIGHT_IO, 0);
    }
    return ret;
}

void debug_uart_init(void)
{
    uart_init(&debug_uart);
    const char *mark = "\r\n[DevKit] UART ready PB6/115200\r\n";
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
    /* PD8 在主板上作为 RGB_DIN 使用。 */
    mclr_reset_disable();
    printf("[BOOT] VDDIO_POR=%d VDDIO_LVD=%d DVDD_POR=%d P33_WDT=%d P11_WDT=%d MCLR=%d\n",
           is_reset_source(P33_VDDIO_POR_RST), is_reset_source(P33_VDDIO_LVD_RST),
           is_reset_source(MSYS_DVDD_POR_RST), is_reset_source(P33_WDT_RST),
           is_reset_source(P11_WDT_RST), is_reset_source(P33_MCLR_RST));
    devices_init();
}

void board_init(void)
{
}
