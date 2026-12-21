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

#include "devkit_power.inc"

void board_prepare_display_power(void)
{
    devkit_power_start("iic1");
}

int board_start_backlight(void)
{
    const u8 steps[] = { 10, 30, 60, DEVKIT_MAX_DUTY };
    for (unsigned i = 0; i < sizeof(steps); ++i) {
        int ret = lamp_update(steps[i], -1);
        if (ret) return ret;
        printf("[LCD] PB1 背光 PWM 1 kHz，占空比 %u%%\n", lamp_applied);
        msleep(150);
    }
    return 0;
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
