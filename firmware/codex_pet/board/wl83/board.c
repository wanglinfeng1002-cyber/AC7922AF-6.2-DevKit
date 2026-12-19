#include "app_config.h"
#include "system/includes.h"
#include "device/includes.h"
#include "device/uart.h"
#include "device/iic.h"
#include "device/gpio.h"
#include "asm/includes.h"
#include "asm/pwm.h"
#include "otg.h"
#include "sgm41542s.h"
#include "cover_power_guard.h"
#include "devkit_backlight.h"
#include "syscfg/syscfg_id.h"
#include "user_cfg_id.h"

#if TCFG_LCD_ENABLE
#include "lcd_driver.h"
#include "asm/exti.h"
#include "video/fb.h"
#if TCFG_TP_DRIVER_ENABLE
#include "tp_driver.h"
#endif
#endif


// *INDENT-OFF*

#if TCFG_UART0_ENABLE
UART0_PLATFORM_DATA_BEGIN(uart0_data)
#ifdef CONFIG_DEBUG_ENABLE
    .disable_tx_irq         = 1,
#endif
    .baudrate               = TCFG_UART0_BAUDRATE,
    .tx_pin                 = TCFG_UART0_TX_IO,
    .rx_pin                 = TCFG_UART0_RX_IO,
    .max_continue_recv_cnt  = 1024,
    .idle_sys_clk_cnt       = 500000,
    .flags                  = UART_DEBUG,
    .parity                 = TCFG_UART0_PARITY,
UART0_PLATFORM_DATA_END();
#endif // TCFG_UART0_ENABLE


#if TCFG_UART2_ENABLE
UART2_PLATFORM_DATA_BEGIN(uart2_data)
    .flow_ctl_enable        = TCFG_UART2_FLOW_CTL_ENABLE,
    .rts_hw_enable          = TCFG_UART2_RTS_HW_ENABLE,
    .baudrate               = TCFG_UART2_BAUDRATE,
    .tx_pin                 = TCFG_UART2_TX_IO,
    .rx_pin                 = TCFG_UART2_RX_IO,
    .rts_pin                = TCFG_UART2_RTS_IO,
    .cts_pin                = TCFG_UART2_CTS_IO,
    .rts_idle_level         = TCFG_UART2_RTS_IDLE_LEVEL,
    .cts_idle_level         = TCFG_UART2_CTS_IDLE_LEVEL,
    .rx_thresh              = TCFG_UART2_RTS_RX_THRESH,
    .max_continue_recv_cnt  = TCFG_UART2_MAX_CONTINUE_RECV_CNT,
    .idle_sys_clk_cnt       = 500000,
    .parity                 = TCFG_UART2_PARITY,
UART2_PLATFORM_DATA_END();
#endif // TCFG_UART2_ENABLE


#if TCFG_SD0_ENABLE
SD0_PLATFORM_DATA_BEGIN(sd0_data)
    .port                   = TCFG_SD0_PORTS,
    .port_group             = TCFG_SD0_PORTS_GROUP,
    .priority               = 2,
    .data_width             = TCFG_SD0_DAT_WIDTH,
    .speed                  = TCFG_SD0_CLK,
    .detect_mode            = TCFG_SD0_DET_MODE,
#if (TCFG_SD0_DET_MODE == SD_CLK_DECT)
    .detect_func            = sdmmc_clk_detect,
#elif (TCFG_SD0_DET_MODE == SD_IO_DECT)
    .detect_func            = sdmmc_io_detect,
    .detect_io              = TCFG_SD0_DET_IO,
    .detect_io_level        = TCFG_SD0_DET_IO_LEVEL,
#else
    .detect_func            = sdmmc_cmd_detect,
#endif
    .hd_level               = TCFG_SD0_HD_LEVEL,
#if TCFG_SD0_POWER_ENABLE
    .power                  = sd_set_power,
#endif
SD0_PLATFORM_DATA_END()
#endif

#if TCFG_SD1_ENABLE
SD1_PLATFORM_DATA_BEGIN(sd1_data)
    .port                   = TCFG_SD1_PORTS,
    .port_group             = TCFG_SD1_PORTS_GROUP,
    .priority               = 2,
    .data_width             = TCFG_SD1_DAT_WIDTH,
    .speed                  = TCFG_SD1_CLK,
    .detect_mode            = TCFG_SD1_DET_MODE,
#if (TCFG_SD1_DET_MODE == SD_CLK_DECT)
    .detect_func            = sdmmc_clk_detect,
#elif (TCFG_SD1_DET_MODE == SD_IO_DECT)
    .detect_func            = sdmmc_io_detect,
    .detect_io              = TCFG_SD1_DET_IO,
    .detect_io_level        = TCFG_SD1_DET_IO_LEVEL,
#else
    .detect_func            = NULL,
#endif
    .hd_level               = TCFG_SD1_HD_LEVEL,
#if TCFG_SD1_POWER_ENABLE
    .power                  = sd_set_power,
#endif
SD1_PLATFORM_DATA_END()
#endif


#if TCFG_USB_SLAVE_ENABLE || TCFG_USB_HOST_ENABLE
static const struct otg_dev_data otg_data = {
    .usb_dev_en             = TCFG_USB_DEVICE,
#if TCFG_USB_SLAVE_ENABLE
    .slave_online_cnt       = 10,
    .slave_offline_cnt      = 10,
#endif
#if TCFG_USB_HOST_ENABLE
    .host_online_cnt        = 10,
    .host_offline_cnt       = 10,
#endif
    .detect_mode            = OTG_CHARGE_MODE
#if TCFG_USB_SLAVE_ENABLE
                            | OTG_SLAVE_MODE
#endif
#if TCFG_USB_HOST_ENABLE
                            | OTG_HOST_MODE
#endif
                              ,
    .detect_time_interval   = 50,
};
#endif


#if TCFG_CAN_ENABLE
CAN_PLATFORM_DATA_BEGIN(can_data)
    .can_mode               = TCFG_CAN_MODE,
    .rx_pin                 = TCFG_CAN_RX_IO,
    .tx_pin                 = TCFG_CAN_TX_IO,
    .stm                    = TCFG_CAN_STM_ENABLE,
    .lom                    = TCFG_CAN_LOM_ENABLE,
    .baudrate = {
       .brp                 = TCFG_CAN_BAUD_BRP,
       .sjw                 = TCFG_CAN_BAUD_SJW,
       .sam                 = TCFG_CAN_BAUD_SAM,
       .tseg2               = TCFG_CAN_BAUD_PBS2,
       .tseg1               = TCFG_CAN_BAUD_PTS_PBS1,
    },
    .filter = {
        .filter_mode        = TCFG_CAN_FILTER_MODE,
#if TCFG_CAN_MODE
        .accept_id0         = TCFG_CAN_FILTER_ACC_ID0,
        .accept_id1         = TCFG_CAN_FILTER_ACC_ID1,
        .accept_rtr0        = TCFG_CAN_FILTER_ACC_RTR0,
        .accept_rtr1        = TCFG_CAN_FILTER_ACC_RTR1,
        .mask_id0           = TCFG_CAN_FILTER_MASK_ID0,
        .mask_id1           = TCFG_CAN_FILTER_MASK_ID1,
        .mask_rtr0          = TCFG_CAN_FILTER_MASK_RTR0,
        .mask_rtr1          = TCFG_CAN_FILTER_MASK_RTR1,
#else
        .accept_id0         = TCFG_CAN_FILTER_ACC_ID0,
        .mask_id0           = TCFG_CAN_FILTER_MASK_ID0,
#endif
	},
    .priority               = 5,
    .cpu_id                 = 0,
CAN_PLATFORM_DATA_END()
#endif // TCFG_CAN_ENABLE


#if TCFG_GPCNT_ENABLE
static const struct gpcnt_platform_data gpcnt_data = {
    .gpio                   = TCFG_GPCNT_INPUT_IO,
    .gss_clk_source         = TCFG_GPCNT_GSS_CLK_SOURCE,
    .css_clk_source         = TCFG_GPCNT_CSS_CLK_SOURCE,
    .cycle                  = TCFG_GPCNT_GSS_CYCLE,
};
#endif // TCFG_GPCNT_ENABLE


#if TCFG_IIC_ENABLE
#if 0
HW_IIC0_PLATFORM_DATA_BEGIN(hw_iic0_data) ///< 硬件IIC0为增强型IIC
#if TCFG_HW_IIC0_ROLE == IIC_ROLE_MASTER
    .role                   = IIC_ROLE_MASTER,
#else
    .role                   = IIC_ROLE_SLAVE,
    .slave_addr             = TCFG_HW_IIC0_SLAVE_ADDR,
    .adv_enable             = 0,
    .stretch_disable        = TCFG_HW_IIC0_STRETCH_DISABLE,
#endif
    .hd_level               = TCFG_HW_IIC0_HD_LEVEL,
    .clk_pin                = TCFG_HW_IIC0_SCL_IO,
    .dat_pin                = TCFG_HW_IIC0_SDA_IO,
    .io_filter              = 2,
    .internal_pull_up_enable= 1,
    .fast_resp              = 0,
    .ie_enable              = TCFG_HW_IIC0_IRQ_ENABLE,
    .baudrate               = TCFG_HW_IIC0_BAUDRATE,
    .timeout_cnt            = 40,
HW_IIC0_PLATFORM_DATA_END()

HW_IIC1_PLATFORM_DATA_BEGIN(hw_iic1_data) ///< 硬件IIC1为普通型IIC
    .hd_level               = TCFG_HW_IIC1_HD_LEVEL,
    .clk_pin                = TCFG_HW_IIC1_SCL_IO,
    .dat_pin                = TCFG_HW_IIC1_SDA_IO,
    .baudrate               = TCFG_HW_IIC1_BAUDRATE,
    .internal_pull_up_enable= 1,
    .timeout_cnt            = 40,
HW_IIC1_PLATFORM_DATA_END()
#endif

SW_IIC_PLATFORM_DATA_BEGIN(sw_iic2_data)
    .clk_pin                = TCFG_SW_IIC2_SCL_IO,
    .dat_pin                = TCFG_SW_IIC2_SDA_IO,
    .sw_iic_delay           = TCFG_SW_IIC2_DELAY,
    .sw_iic_byte_gap_time   = TCFG_SW_IIC2_BYTE_GAP_TIME,
    .hd_level               = TCFG_SW_IIC2_HD_LEVEL,
SW_IIC_PLATFORM_DATA_END()

#ifdef TCFG_SW_IIC3_SCL_IO
SW_IIC_PLATFORM_DATA_BEGIN(sw_iic3_data)
    .clk_pin                = TCFG_SW_IIC3_SCL_IO,
    .dat_pin                = TCFG_SW_IIC3_SDA_IO,
    .sw_iic_delay           = TCFG_SW_IIC3_DELAY,
    .sw_iic_byte_gap_time   = TCFG_SW_IIC3_BYTE_GAP_TIME,
    .hd_level               = TCFG_SW_IIC3_HD_LEVEL,
SW_IIC_PLATFORM_DATA_END()
#endif
#endif // TCFG_IIC_ENABLE


#if TCFG_PWM1_ENABLE
PWM_PLATFORM_DATA_BEGIN(pwm_data1)
    .timer_pwm_port         = TCFG_PWM1_TIMER_PWM_REMAP_IO,
    .mcpwm_port             = TCFG_PWM1_MCPWM_REMAP_IO,
    .pwm_config = {
        .pwm_ch             = TCFG_PWM1_CH_MAPPING,
        .freq               = TCFG_PWM1_FREQUENCY,
        .duty               = TCFG_PWM1_DUTY,
        .point_bit          = TCFG_PWM1_DECIMAL_POINT,
    },
PWM_PLATFORM_DATA_END()
#endif // TCFG_PWM1_ENABLE


#if TCFG_RTC_ENABLE
static void alarm_wakeup_cb_in_irq(void)
{
    printf("alarm_wakeup_cb_in_irq\n");
}

static void pr_wakeup_cb_in_irq(int port)
{
    printf("pr_wakeup_cb_in_irq\n");
}

RTC_PLATFORM_DATA_BEGIN(rtc_data)
    .default_sys_time       = {
        .year               = 2024,
        .month              = 1,
        .day                = 1,
        .hour               = 0,
        .min                = 0,
        .sec                = 0,
    },
    .alarm_wakeup_cb_in_irq = alarm_wakeup_cb_in_irq,
    .pr_wakeup_cb_in_irq    = pr_wakeup_cb_in_irq,
    .clk_sel                = TCFG_RTC_CLK_SEL,
    .x32xs                  = TCFG_RTC_X32XS_LEVEL,
RTC_PLATFORM_DATA_END()
#endif // TCFG_RTC_ENABLE


#if TCFG_SPI1_ENABLE
SPI1_PLATFORM_DATA_BEGIN(spi1_data)
    .io = {
        .cs_pin             = TCFG_SPI1_CS_IO,
        .di_pin             = TCFG_SPI1_DI_IO,
        .do_pin             = TCFG_SPI1_DO_IO,
        .clk_pin            = TCFG_SPI1_CLK_IO,
        .d2_pin             = TCFG_SPI1_D2_IO,
        .d3_pin             = TCFG_SPI1_D3_IO,
    },
    .clk                    = TCFG_SPI1_BAUDRATE,
    .mode                   = TCFG_SPI1_MODE,
    .priority               = 6,
    .cpu_id                 = 1,
    .hd_level               = TCFG_SPI1_HD_LEVEL,
    .attr                   = TCFG_SPI1_ATTR,
    .role                   = TCFG_SPI1_ROLE,
SPI1_PLATFORM_DATA_END()
#endif // TCFG_SPI1_ENABLE


#if TCFG_SPI2_ENABLE
SPI2_PLATFORM_DATA_BEGIN(spi2_data)
    .io = {
        .cs_pin             = TCFG_SPI2_CS_IO,
        .di_pin             = TCFG_SPI2_DI_IO,
        .do_pin             = TCFG_SPI2_DO_IO,
        .clk_pin            = TCFG_SPI2_CLK_IO,
        .d2_pin             = TCFG_SPI2_D2_IO,
        .d3_pin             = TCFG_SPI2_D3_IO,
    },
    .clk                    = TCFG_SPI2_BAUDRATE,
    .mode                   = TCFG_SPI2_MODE,
    .priority               = 6,
    .cpu_id                 = 1,
    .hd_level               = TCFG_SPI2_HD_LEVEL,
    .attr                   = TCFG_SPI2_ATTR,
    .role                   = TCFG_SPI2_ROLE,
SPI2_PLATFORM_DATA_END()
#endif // TCFG_SPI2_ENABLE


#if TCFG_LEDC1_ENABLE
LEDC1_PLATFORM_DATA_BEGIN(ledc1_data)
    .port                   = TCFG_LEDC1_PORT,
    .idle_level             = TCFG_LEDC1_IDLE_LEVEL,
    .out_inv                = TCFG_LEDC1_OUT_INV,
    .bit_inv                = TCFG_LEDC1_BIT_INV,
    .time_base              = TCFG_LEDC1_TIME_BASE,
    .t1h_cnt                = TCFG_LEDC1_T1H_CNT,
    .t1l_cnt                = TCFG_LEDC1_T1L_CNT,
    .t0h_cnt                = TCFG_LEDC1_T0H_CNT,
    .t0l_cnt                = TCFG_LEDC1_T0L_CNT,
    .rst_time_cnt           = TCFG_LEDC1_RST_TIME_CNT,
LEDC1_PLATFORM_DATA_END()
#endif // TCFG_LEDC1_ENABLE

#if TCFG_ADKEY_ENABLE
#define ADC_VDDIO   (0x3FF)

#define ADKEY_V_9   ((TCFG_ADC_LEVEL_09 + ADC_VDDIO) / 2)
#define ADKEY_V_8   ((TCFG_ADC_LEVEL_08 + TCFG_ADC_LEVEL_09) / 2)
#define ADKEY_V_7   ((TCFG_ADC_LEVEL_07 + TCFG_ADC_LEVEL_08) / 2)
#define ADKEY_V_6   ((TCFG_ADC_LEVEL_06 + TCFG_ADC_LEVEL_07) / 2)
#define ADKEY_V_5   ((TCFG_ADC_LEVEL_05 + TCFG_ADC_LEVEL_06) / 2)
#define ADKEY_V_4   ((TCFG_ADC_LEVEL_04 + TCFG_ADC_LEVEL_05) / 2)
#define ADKEY_V_3   ((TCFG_ADC_LEVEL_03 + TCFG_ADC_LEVEL_04) / 2)
#define ADKEY_V_2   ((TCFG_ADC_LEVEL_02 + TCFG_ADC_LEVEL_03) / 2)
#define ADKEY_V_1   ((TCFG_ADC_LEVEL_01 + TCFG_ADC_LEVEL_02) / 2)
#define ADKEY_V_0   ((TCFG_ADC_LEVEL_00 + TCFG_ADC_LEVEL_01) / 2)

static const struct adkey_platform_data adkey_data = {
    .adkey_pin              = TCFG_ADKEY_INPUT_IO,
    .extern_up_en           = 1,
    .ad_channel             = TCFG_ADKEY_INPUT_CHANNEL,
    .ad_value               = {
                                ADKEY_V_0,
                                ADKEY_V_1,
                                ADKEY_V_2,
                                ADKEY_V_3,
                                ADKEY_V_4,
                                ADKEY_V_5,
                                ADKEY_V_6,
                                ADKEY_V_7,
                                ADKEY_V_8,
                                ADKEY_V_9,
    },
    .key_value              = {
                                TCFG_ADKEY_VALUE_0,
                                TCFG_ADKEY_VALUE_1,
                                TCFG_ADKEY_VALUE_2,
                                TCFG_ADKEY_VALUE_3,
                                TCFG_ADKEY_VALUE_4,
                                TCFG_ADKEY_VALUE_5,
                                TCFG_ADKEY_VALUE_6,
                                TCFG_ADKEY_VALUE_7,
                                TCFG_ADKEY_VALUE_8,
                                TCFG_ADKEY_VALUE_9,
    },
};

const struct adkey_platform_data *get_adkey_platform_data(void)
{
    return &adkey_data;
}
#endif

#if TCFG_IOKEY_ENABLE
static const struct iokey_port iokey_list[] = {
#if TCFG_IOKEY_INPUT0_ENABLE
    {
        .connect_way        = TCFG_IOKEY_INPUT0_CONNECT_WAY,
        .key_type.one_io.port = TCFG_IOKEY_INPUT0_IO,
        .key_value          = TCFG_IOKEY_INPUT0_VALUE,
    },
#endif
#if TCFG_IOKEY_INPUT1_ENABLE
    {
        .connect_way        = TCFG_IOKEY_INPUT1_CONNECT_WAY,
        .key_type.one_io.port = TCFG_IOKEY_INPUT1_IO,
        .key_value          = TCFG_IOKEY_INPUT1_VALUE,
    },
#endif
#if TCFG_IOKEY_INPUT2_ENABLE
    {
        .connect_way        = TCFG_IOKEY_INPUT2_CONNECT_WAY,
        .key_type.one_io.port = TCFG_IOKEY_INPUT2_IO,
        .key_value          = TCFG_IOKEY_INPUT2_VALUE,
    },
#endif
};

static const struct iokey_platform_data iokey_data = {
    .num                    = ARRAY_SIZE(iokey_list),
    .port                   = iokey_list,
};

const struct iokey_platform_data *get_iokey_platform_data(void)
{
    return &iokey_data;
}
#endif


#if TCFG_LCD_ENABLE
LCD_PLATFORM_DATA_BEGIN(lcd_bd_cfg)
    .lcd_name               = TCFG_LCD_DEVICE_NAME,
    .lcd_io                 = {
        .backlight          = TCFG_LCD_BL_IO,
        .backlight_value    = TCFG_LCD_BL_VALUE,
        .lcd_reset          = TCFG_LCD_RESET_IO,
        .lcd_cs             = TCFG_LCD_CS_IO,
        .lcd_rs             = TCFG_LCD_RS_IO,
    },
    .te_mode                = {
        .te_mode_en         = TCFG_LCD_TE_ENABLE,
        .gpio               = TCFG_LCD_TE_IO,
        .edge               = EDGE_NEGATIVE,
    },
    .spi_lcd_interface      = TCFG_LCD_SPI_INTERFACE,
#if TCFG_LCD_SUPPORT_MULTI_DRIVER_EN
LCD_PLATFORM_DATA_ADD()
    .lcd_name               = TCFG_LCD1_DEVICE_NAME,
    .lcd_io                 = {
        .backlight          = TCFG_LCD1_BL_IO,
        .backlight_value    = TCFG_LCD1_BL_VALUE,
        .lcd_reset          = TCFG_LCD1_RESET_IO,
        .lcd_cs             = TCFG_LCD1_CS_IO,
        .lcd_rs             = TCFG_LCD1_RS_IO,
    },
    .te_mode                = {
        .te_mode_en         = TCFG_LCD1_TE_ENABLE,
        .gpio               = TCFG_LCD1_TE_IO,
        .edge               = EDGE_NEGATIVE,
    },
    .spi_lcd_interface      = TCFG_LCD1_SPI_INTERFACE,
#endif
LCD_PLATFORM_DATA_END()

static const struct lcd_platform_data lcd_data = {
    .cfg_num = ARRAY_SIZE(lcd_bd_cfg),
    .config_ptr = lcd_bd_cfg,
};
#endif

#if TCFG_TP_DRIVER_ENABLE
TP_PLATFORM_DATA_BEGIN(tp_data)
    .interface              = TCFG_TP_COMMUNICATE_IF,
    .int_pin                = TCFG_TP_INT_PIN,
    .rst_pin                = TCFG_TP_RST_PIN,
    .x_mirror               = TCFG_TP_X_MIRROR,
    .y_mirror               = TCFG_TP_Y_MIRROR,
    .swap_x_y               = TCFG_TP_SWAP_X_Y,
TP_PLATFORM_DATA_END()

const tp_platform_data_t *tp_get_platform_data(void)
{
    return &tp_data;
}
#endif


REGISTER_DEVICES(device_table) = {

#if TCFG_UART0_ENABLE
    { "uart0", &uart_dev_ops, (void *)&uart0_data },
#endif

#if TCFG_UART2_ENABLE
    { "uart2", &uart_dev_ops, (void *)&uart2_data },
#endif

#if TCFG_SD0_ENABLE
    { "sd0", &sd_dev_ops, (void *)&sd0_data },
#endif

#if TCFG_SD1_ENABLE
    { "sd1", &sd_dev_ops, (void *)&sd1_data },
#endif

#if TCFG_CAN_ENABLE
    { "can", &can_dev_ops, (void *)&can_data },
#endif

#if TCFG_GPCNT_ENABLE
    { "gpcnt", &gpcnt_dev_ops, (void *)&gpcnt_data },
#endif

#if TCFG_IIC_ENABLE
    /* AC7922AF DevKit 仅使用软件 IIC2(触摸 PA14/PA15) 与 IIC3(SGM41542S PB14/PB15)。 */
    { "iic2",  &iic_dev_ops, (void *)&sw_iic2_data },
#ifdef TCFG_SW_IIC3_SCL_IO
    { "iic3",  &iic_dev_ops, (void *)&sw_iic3_data },
#endif
#endif

#if TCFG_PWM1_ENABLE
    { "pwm1",   &pwm_dev_ops,  (void *)&pwm_data1 },
#endif

#if TCFG_RTC_ENABLE
    { "rtc", &rtc_dev_ops, (void *)&rtc_data },
#endif

#if TCFG_SPI1_ENABLE
    { "spi1", &spi_dev_ops, (void *)&spi1_data },
#endif

#if TCFG_SPI2_ENABLE
    { "spi2", &spi_dev_ops, (void *)&spi2_data },
#endif

#if TCFG_LEDC1_ENABLE
    { "ledc1", &ledc_dev_ops, (void *)&ledc1_data },
#endif

#if TCFG_LCD_ENABLE
    { "lcd", &lcd_dev_ops, (void *)&lcd_data },
    { "fb0", &fb_dev_ops, NULL },
    { "fb1", &fb_dev_ops, NULL },
    { "fb2", &fb_dev_ops, NULL },
    { "fb_out", &fb_out_dev_ops, NULL },
#endif

#if TCFG_USB_SLAVE_ENABLE || TCFG_USB_HOST_ENABLE
    { "otg", &usb_dev_ops, (void *)&otg_data },
#endif
};


static const power_param_t power_param = {
    .config                 = TCFG_LOWPOWER_FUNCTION,
    .btosc_hz               = 24000000,
    .vddiom_lev             = TCFG_LOWPOWER_VDDIOM_LEVEL,
    .vddiow_lev             = TCFG_LOWPOWER_VDDIOW_LEVEL,
    .vdc14_lev              = TCFG_LOWPOWER_VDC14_LEVEL,
    .osc_type               = TCFG_LOWPOWER_OSC_TYPE,
    .osc_delay_us           = 8000,
#if TCFG_POWER_AVDD18_ENABLE
    .avdd18_enable          = 1,
#endif
#if TCFG_POWER_AVDD28_ENABLE
    .avdd28_enable          = 1,
#endif
};

static const power_pdata_t power_pdata = {
    .power_param            = &power_param,
};

#if TCFG_LOWPOWER_WAKEUP_PORT0_ENABLE
static void wakeup_port0_callback_in_irq(p33_io_wkup_edge_t edge)
{
    // 非pdown状态下关闭io wakeup，避免与按键冲突
    __p33_io_wakeup_enable(TCFG_LOWPOWER_WAKEUP_PORT0_IO, 0);
    printf("wakeup port0 callback\n");
}

static const p33_io_wakeup_config_t wakeup_port0 = {
    .pullup_down_enable     = 0,
    .filter                 = TCFG_LOWPOWER_WAKEUP_PORT0_FILTER,
    .edge                   = TCFG_LOWPOWER_WAKEUP_PORT0_EDGE,
    .gpio                   = TCFG_LOWPOWER_WAKEUP_PORT0_IO,
    .callback               = wakeup_port0_callback_in_irq,
};
#endif

#if (defined CONFIG_DEBUG_ENABLE) && ((TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DPA) || (TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DMA))
static u32 fusb_io_con = 0;
#endif
#if (defined CONFIG_DEBUG_ENABLE) && ((TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DPB) || (TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DMB))
static u32 husb_io_con = 0;
#endif

// 进入、退出低功耗函数回调状态，函数单核操作、关中断，请勿做耗时操作
void sleep_enter_callback(u8 step)
{
    /* 此函数禁止添加打印 */
    putchar('<');

    //USB IO打印引脚特殊处理
#if (defined CONFIG_DEBUG_ENABLE) && ((TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DPA) || (TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DMA))
    fusb_io_con = JL_PORTFUSB->DIR;
    gpio_close(PORTFUSB, 0xffff);
#endif
#if (defined CONFIG_DEBUG_ENABLE) && ((TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DPB) || (TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DMB))
    husb_io_con = JL_PORTHUSB->DIR;
    gpio_close(PORTHUSB, 0xffff);
#endif

#if TCFG_LOWPOWER_WAKEUP_PORT0_ENABLE
    __p33_io_wakeup_enable(TCFG_LOWPOWER_WAKEUP_PORT0_IO, 1);
#endif
}

void sleep_exit_callback(u32 usec)
{
    //USB IO打印引脚特殊处理
#if (defined CONFIG_DEBUG_ENABLE) && ((TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DPA) || (TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DMA))
    JL_PORTFUSB->DIR = fusb_io_con;
#endif
#if (defined CONFIG_DEBUG_ENABLE) && ((TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DPB) || (TCFG_DEBUG_UART_TX_PIN == IO_PORT_USB_DMB))
    JL_PORTHUSB->DIR = husb_io_con;
#endif

#if TCFG_LOWPOWER_WAKEUP_PORT0_ENABLE
    // 如果io wakeup起pending，由中断回调disable io wakeup
    if (p33_io_wakeup_get_pending(TCFG_LOWPOWER_WAKEUP_PORT0_IO) == 0) {
        // 非pdown状态下关闭io wakeup，避免与按键冲突
        __p33_io_wakeup_enable(TCFG_LOWPOWER_WAKEUP_PORT0_IO, 0);
    }
#endif
    putchar('>');
}

//maskrom 使用到的io
static void __mask_io_cfg(void)
{
    struct boot_soft_flag_t g_boot_soft_flag = {0};

    g_boot_soft_flag.flag0.boot_ctrl.wdt_dis                    = 0;
    g_boot_soft_flag.flag0.boot_ctrl.lvd_en                     = 1;
    g_boot_soft_flag.flag0.boot_ctrl.sfc_fast_boot              = 0;
    g_boot_soft_flag.flag0.boot_ctrl.flash_power_keep           = 0;
    g_boot_soft_flag.flag0.boot_ctrl.skip_flash_reset           = 0;
    g_boot_soft_flag.flag0.boot_ctrl.sfc_flash_stable_delay_sel = 0;
    g_boot_soft_flag.flag0.boot_ctrl.flash_stable_delay_sel     = 0;    //0: 0mS;   1: 4mS

    g_boot_soft_flag.flag1.boot_ctrl.fusbdp                      = 0;
    g_boot_soft_flag.flag1.boot_ctrl.fusbdm                      = 0;

    g_boot_soft_flag.flag3.boot_ctrl.husbdp                      = 0;
    g_boot_soft_flag.flag3.boot_ctrl.husbdm                      = 0;

    mask_softflag_config(&g_boot_soft_flag);
}

static void gpio_config_soft_poweroff(void)
{
    PORT_TABLE(g);

#if TCFG_LOWPOWER_WAKEUP_PORT0_ENABLE
    PORT_PROTECT(TCFG_LOWPOWER_WAKEUP_PORT0_IO);
#endif

    __port_init((u32)gpio_config);
}

u8 power_soff_callback(void)
{
    printf("++++++++%s--------", __FUNCTION__);

    /* do_platform_uninitcall(); */

#if TCFG_ADKEY_ENABLE || TCFG_RTC_ENABLE
    adc_suspend();
#endif

#if TCFG_LOWPOWER_WAKEUP_PORT0_ENABLE
    p33_io_wakeup_enable(TCFG_LOWPOWER_WAKEUP_PORT0_IO, 1);
#endif

    __mask_io_cfg();

    gpio_config_soft_poweroff();

    /* gpio_config_uninit(); */

    return 0;
}

void power_early_flowing(void)
{
    PORT_TABLE(g);

    // 默认关闭长按复位0，由key_driver配置
    gpio_longpress_pin0_reset_config(IO_PORTD_01, 0, 0, 1, 1);

#if (defined CONFIG_DEBUG_ENABLE) && (TCFG_DEBUG_PORT != -1)
    PORT_PROTECT(TCFG_DEBUG_PORT);
#endif

    power_early_init((u32)gpio_config);

    power_set_mode(TCFG_POWER_MODE);

#if TCFG_RTC_ENABLE
    set_rtc_platform_data(&rtc_data);
#endif
}

static void board_power_init(void)
{
    /* gpio_config_init(); */
#if TCFG_RTC_ENABLE
    power_control(PCONTROL_RTC_CLK, TCFG_RTC_CLK_SEL);
#endif
    power_control(PCONTROL_PD_VDDIO_KEEP, VDDIO_KEEP_TYPE_NORMAL);
    power_control(PCONTROL_SF_VDDIO_KEEP, VDDIO_KEEP_TYPE_NORMAL);

    power_init(&power_pdata);

#if TCFG_LOWPOWER_WAKEUP_PORT0_ENABLE
    p33_io_wakeup_port_init(&wakeup_port0);
#endif
}


#ifdef CONFIG_DEBUG_ENABLE
void debug_uart_init(void)
{
#if TCFG_UART0_ENABLE
    uart_init(&uart0_data);
#endif
}
#endif

#define CHARGER_IIC_WRITE (0x6b << 1)
static void *s_charger_iic;
static void *s_bl_pwm;
static u8 s_bl_is_on;

static int charger_select(u8 reg)
{
    int ret = dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, CHARGER_IIC_WRITE);
    return ret ? ret : dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE, reg);
}

static int charger_read(u8 reg, u8 *value)
{
    dev_ioctl(s_charger_iic, IOCTL_IIC_START, 0);
    int ret = charger_select(reg);
    if (!ret) {
        ret = dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, CHARGER_IIC_WRITE | 1);
    }
    if (!ret) {
        ret = dev_ioctl(s_charger_iic, IOCTL_IIC_RX_BYTE_WITH_NACK, (u32)value);
    }
    dev_ioctl(s_charger_iic, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(s_charger_iic, IOCTL_IIC_STOP, 0);
    return ret;
}

static int charger_write(u8 reg, u8 value)
{
    dev_ioctl(s_charger_iic, IOCTL_IIC_START, 0);
    int ret = charger_select(reg);
    if (!ret) {
        ret = dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE, value);
    }
    dev_ioctl(s_charger_iic, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(s_charger_iic, IOCTL_IIC_STOP, 0);
    return ret;
}

static void devkit_prepare_display_power(void)
{
    static const sgm41542s_bus bus = { charger_read, charger_write };
    s_charger_iic = dev_open("iic3", NULL);
    if (!s_charger_iic) {
        printf("[POWER] 打开 SGM41542S 总线(iic3)失败\n");
        return;
    }
    int ret;
    sgm41542s_usb_prep prep;
    unsigned probes = 0;
    do {
        /* 启动期保底 1500mA（与同板 AIGallery 一致），承载 Wi-Fi 射频校准与背光浪涌，避免冷插 USB 时拉塌 VSYS/3.3V 影响 TF 卡 */
        ret = sgm41542s_prepare_usb_input(&bus, 1500, 4100, &prep);
        if (ret || !prep.bc12_pending) {
            break;
        }
        msleep(20);
    } while (++probes < 30);
#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
    /* 暴躁猫猫桌面屏无锂电池（BAT 脚仅 10uF 电容 C24）：关闭 CHG_CONFIG(bit4)，
     * 避免 SGM41542S 对空电容反复充停振荡及瞬态误入电池补电塌陷触发 POR。 */
    if (!ret && prep.vbus_present && (prep.reg01_after & 0x10)) {
        u8 reg01_no_chg = (u8)(prep.reg01_after & ~0x10u);
        if (!charger_write(0x01, reg01_no_chg) && !charger_read(0x01, &prep.reg01_after)) {
            prep.reg01_updated = 1;
        }
    }
#endif
    printf("[POWER] SGM41542S id=%02x ret=%d VBUS=%d BC12=%d PG=%d IIN=%u->%u mA\n",
           prep.id, ret, prep.vbus_present, prep.bc12_pending, !!(prep.status & 0x04),
           prep.before_ma, prep.after_ma);
    printf("[POWER] REG01=%02x->%02x PFM_DIS=%d SYS_MIN=%u VINDPM=%u mV\n",
           prep.reg01_before, prep.reg01_after, prep.pfm_dis_after,
           prep.after_sys_min_mv, prep.after_vindpm_mv);
    printf("[BOOT] VDDIO_POR=%d VDDIO_LVD=%d DVDD_POR=%d P33_WDT=%d P11_WDT=%d MCLR=%d\n",
           is_reset_source(P33_VDDIO_POR_RST), is_reset_source(P33_VDDIO_LVD_RST),
           is_reset_source(MSYS_DVDD_POR_RST), is_reset_source(P33_WDT_RST),
           is_reset_source(P11_WDT_RST), is_reset_source(P33_MCLR_RST));
    dev_close(s_charger_iic);
    s_charger_iic = NULL;
}

#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
static cover_power_guard_t s_cat_guard = {.duty_limit = COVER_POWER_SAFE_DUTY};
static volatile u8 s_cat_backlight_limit = COVER_POWER_SAFE_DUTY;
static u8 s_bl_applied;

static void cat_supply_monitor(void *unused)
{
    (void)unused;
    s_charger_iic = dev_open("iic3", NULL);
    if (!s_charger_iic) {
        printf("[POWER] runtime iic3 unavailable\n");
        return;
    }
    u8 id;
    if (charger_read(0x0b, &id) || (id & 0x7c) != 0x54) {
        printf("[POWER] runtime SGM41542S unavailable\n");
        dev_close(s_charger_iic);
        s_charger_iic = NULL;
        return;
    }

    uint32_t last_report = timer_get_ms() - 10000u;
    uint32_t last_watchdog = timer_get_ms() - 10000u;
    uint32_t adc_started = timer_get_ms();
    bool adc_active = false, adc_owned = false;
    for (;;) {
        uint32_t now = timer_get_ms();
        u8 status, status2, adc_ctl;
        if (charger_read(0x08, &status) || charger_read(0x0a, &status2) ||
            charger_read(0x11, &adc_ctl)) {
            cover_power_guard_update(&s_cat_guard, now, false, false);
            msleep(250);
            continue;
        }

        const bool vbus = !!(status2 & 0x80) && (status >> 5) != 7;
        if (vbus && !(adc_ctl & 0x10)) {
            adc_owned = !charger_write(0x11, (adc_ctl & ~0x20u) | 0x10u);
            adc_active = adc_owned;
            if (adc_active) adc_started = now;
        } else if (!vbus && adc_owned && (adc_ctl & 0x10)) {
            if (!charger_write(0x11, adc_ctl & ~0x30u)) adc_owned = false;
            adc_active = false;
        } else if (vbus && !adc_active) {
            adc_active = true;
            adc_started = now;
        } else if (!vbus) {
            adc_active = false;
        }

        u8 sys_raw = 0, vbus_raw = 0, ibus_raw = 0;
        bool sampled = adc_active && now - adc_started >= 1200u &&
                       !charger_read(0x14, &sys_raw) && !charger_read(0x16, &vbus_raw) &&
                       !charger_read(0x18, &ibus_raw) && sys_raw && vbus_raw &&
                       sys_raw <= 232 && ibus_raw <= 132;
        unsigned sys_mv = sampled ? 2304 + (sys_raw * 1098u + 50) / 100 : 0;
        unsigned vbus_mv = sampled ? 2600 + vbus_raw * 50u : 0;
        unsigned ibus_ma = sampled ? (ibus_raw * 251u + 5) / 10 : 0;
        /* 冷启动默认以 30% 安全占空比点亮，仅在 VBUS >= 4.65V 持续稳定 20 秒后逐步升亮，
         * 4.50~4.60V 区间保持当前占空比不再上探。 */
        bool weak = vbus && (!(status & 4) || (status2 & 0x40) ||
                             (sampled && (vbus_mv < 4500 || sys_mv < 3500)));
        bool healthy = vbus && sampled && (status & 4) && !(status2 & 0x40) &&
                       vbus_mv >= 4650 && sys_mv >= 3600;
        u8 previous = s_cat_guard.duty_limit;
        cover_power_guard_update(&s_cat_guard, now, weak, healthy);
        s_cat_backlight_limit = s_cat_guard.duty_limit;

        if (vbus && now - last_watchdog >= 10000u) {
            u8 reg01, reg05, fault;
            last_watchdog = now;
            if (!charger_read(0x09, &fault) && fault) {
                printf("[POWER] SGM41542S fault=%02x\n", fault);
            }
            if (!charger_read(0x01, &reg01) && !charger_read(0x05, &reg05) &&
                (reg05 & 0x30) && charger_write(0x01, (u8)((reg01 & 0x21u) | 0xce))) {
                printf("[POWER] SGM41542S watchdog service failed\n");
            }
        }

        if (previous != s_cat_guard.duty_limit || now - last_report >= 10000u) {
            u8 reg00 = 0;
            int limit_ok = !charger_read(0x00, &reg00);
            printf("[POWER] USB type=%u PG=%u DPM=%u/%u VBUS=%umV SYS=%umV IUSB=%umA IIN_CODE=%d BL_LIMIT=%u%%\n",
                   status >> 5, !!(status & 4), !!(status2 & 0x40), !!(status2 & 0x20),
                   vbus_mv, sys_mv, ibus_ma, limit_ok ? reg00 & 0x3f : -1, s_cat_guard.duty_limit);
            last_report = now;
        }
        msleep(250);
    }
}

static void cat_supply_start(void)
{
    if (is_reset_source(P33_VDDIO_LVD_RST)) {
        s_cat_guard.duty_limit = COVER_POWER_SAFE_DUTY;
        s_cat_backlight_limit = COVER_POWER_SAFE_DUTY;
        printf("[POWER] VDDIO LVD recovery, backlight limit=%u%%\n", s_cat_backlight_limit);
    }
    if (thread_fork("cat_power", 10, 2048, 0, NULL, cat_supply_monitor, NULL)) {
        printf("[POWER] runtime monitor failed to start\n");
    }
}
#endif

#if CONFIG_HW_TEST_MODE
#define BACKLIGHT_DEFAULT_PERCENT 80
#else
#define BACKLIGHT_DEFAULT_PERCENT 65
#endif

static uint8_t s_bl_duty = BACKLIGHT_DEFAULT_PERCENT;
static uint8_t s_bl_saved_duty = BACKLIGHT_DEFAULT_PERCENT;
static bool s_bl_config_loaded;

uint8_t devkit_backlight_get_percent(void)
{
    if (!s_bl_config_loaded) {
        uint8_t stored;
        if (syscfg_read(CFG_CODEX_BRIGHTNESS, &stored, sizeof(stored)) == (int)sizeof(stored) &&
            stored >= DEVKIT_BACKLIGHT_MIN_PERCENT && stored <= 100) {
            s_bl_saved_duty = s_bl_duty = stored;
        }
        s_bl_config_loaded = true;
    }
    return s_bl_duty;
}

void devkit_backlight_save_percent(void)
{
    uint8_t percent = s_bl_duty;
    if (percent == s_bl_saved_duty) return;
    int ret = syscfg_write(CFG_CODEX_BRIGHTNESS, &percent, sizeof(percent));
    if (ret == (int)sizeof(percent)) {
        s_bl_saved_duty = percent;
        printf("[亮度] 已保存 %u%%\n", (unsigned)percent);
    } else {
        printf("[亮度] 保存失败 (%d)\n", ret);
    }
}

static void devkit_backlight_apply(u8 pct)
{
#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
    pct = pct < s_cat_backlight_limit ? pct : s_cat_backlight_limit;
    s_bl_applied = pct;
#endif
    if (pct == 0) {
        if (s_bl_pwm) {
            dev_close(s_bl_pwm);
            s_bl_pwm = NULL;
        }
        s_bl_is_on = 0;
        gpio_direction_output(TCFG_LCD_BL_IO, 0);
        return;
    }
    if (!s_bl_pwm) {
        s_bl_pwm = dev_open("pwm1", NULL);
    }
    if (!s_bl_pwm) {
        gpio_direction_output(TCFG_LCD_BL_IO, 1);
        s_bl_is_on = 1;
        return;
    }
    pwm_config_t config = {
        .pwm_ch = TCFG_PWM1_CH_MAPPING,
        .duty = pct,
        .point_bit = TCFG_PWM1_DECIMAL_POINT,
    };
    if (!s_bl_is_on) {
        dev_ioctl(s_bl_pwm, IOCTL_PWM_SET_RUN, (u32)&config);
    }
    dev_ioctl(s_bl_pwm, IOCTL_PWM_SET_DUTY, (u32)&config);
    s_bl_is_on = 1;
}

void devkit_backlight_set_percent(u8 pct)
{
    if (pct > 100) {
        pct = 100;
    }
    if (pct) {
        s_bl_duty = pct;
    }
    devkit_backlight_apply(pct);
}

#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
void devkit_cat_power_apply(void)
{
    u8 desired = s_bl_duty < s_cat_backlight_limit ? s_bl_duty : s_cat_backlight_limit;
    if (s_bl_is_on && s_bl_applied != desired) {
        devkit_backlight_apply(s_bl_duty);
    }
}
#endif

void devkit_backlight_pwm_set(u8 on)
{
    if (!on) {
        devkit_backlight_set_percent(0);
        return;
    }
    if (s_bl_is_on) {
        return;
    }
    const u8 target = devkit_backlight_get_percent();
    const u8 steps[] = { 15, 40, target };
    for (unsigned i = 0; i < ARRAY_SIZE(steps); ++i) {
        u8 d = steps[i] > target ? target : steps[i];
        devkit_backlight_apply(d);
        if (d < target) {
            msleep(50);
        }
    }
#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
    printf("[LCD] PB1 背光 PWM 1 kHz 软启完成 (%u%%)\n", s_bl_applied);
#else
    printf("[LCD] PB1 背光 PWM 1 kHz 软启完成 (%u%%)\n", target);
#endif
}

#if TCFG_SD0_ENABLE
/* 本板 TF 卡无独立电源 MOS，软复位/欠压复位/瞬断后卡可能滞留在旧传输态（如 CMD18 连续读）；
 * 在 SD0 控制器接管前，全程保持 D3/CS(PA10)=高（严防误入 SPI），按 SD 物理层规范：
 * 1) 80 个 ~100 kHz 空闲时钟同步总线；
 * 2) 软发送 CMD12 (STOP_TRANSMISSION) 中止未完成的数据传输并等待 D0 释放回高；
 * 3) 软发送 CMD0 (GO_IDLE_STATE) 强制回到原生 SD IDLE 态，再交由 sdmmc_port_init 接管。 */
static void sd0_bitbang_clocks(int count)
{
    for (int i = 0; i < count; ++i) {
        gpio_direction_output(IO_PORTA_07, 0);
        delay_us(5);
        gpio_direction_output(IO_PORTA_07, 1);
        delay_us(5);
    }
}

static void sd0_bitbang_send_cmd(const u8 cmd[6])
{
    gpio_direction_output(IO_PORTA_06, 1);
    sd0_bitbang_clocks(8);
    for (int i = 0; i < 6; ++i) {
        u8 b = cmd[i];
        for (int bit = 7; bit >= 0; --bit) {
            gpio_direction_output(IO_PORTA_07, 0);
            gpio_direction_output(IO_PORTA_06, (b >> bit) & 1);
            delay_us(5);
            gpio_direction_output(IO_PORTA_07, 1);
            delay_us(5);
        }
    }
    gpio_set_mode(IO_PORTA_06, GPIO_INPUT_PULL_UP_10K);
    sd0_bitbang_clocks(16);
}

static void devkit_sd0_bus_recover(void)
{
    static const u8 k_cmd12[6] = { 0x4C, 0x00, 0x00, 0x00, 0x00, 0x61 };
    static const u8 k_cmd0[6]  = { 0x40, 0x00, 0x00, 0x00, 0x00, 0x95 };

    gpio_set_mode(IO_PORTA_10, GPIO_INPUT_PULL_UP_10K); /* SD_D3/CS 保持高电平 */
    gpio_set_mode(IO_PORTA_06, GPIO_INPUT_PULL_UP_10K); /* SD_CMD 保持高电平 */
    gpio_set_mode(IO_PORTA_05, GPIO_INPUT_PULL_UP_10K); /* SD_D0 保持高电平 */
    gpio_direction_output(IO_PORTA_07, 1);
    delay_us(50);

    sd0_bitbang_clocks(80);
    sd0_bitbang_send_cmd(k_cmd12);

    /* 若卡此前正处于读块/忙态把 D0 拉低，补时钟直至 D0 释放回高 */
    for (int i = 0; i < 256 && gpio_read(IO_PORTA_05) == 0; ++i) {
        sd0_bitbang_clocks(1);
    }

    sd0_bitbang_send_cmd(k_cmd0);
    gpio_set_mode(IO_PORTA_06, GPIO_INPUT_PULL_UP_10K);
    gpio_set_mode(IO_PORTA_07, GPIO_INPUT_PULL_UP_10K);
}
#endif

void board_early_init(void)
{
    gpio_direction_output(TCFG_LCD_BL_IO, 0);
    board_power_init();
    /* PD8 在 DevKit 主板上作为 RGB_DIN 使用。 */
    mclr_reset_disable();
#if TCFG_SD0_ENABLE
    devkit_sd0_bus_recover();
#endif

    devices_init();
}

void board_init(void)
{
    devkit_prepare_display_power();
#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
    cat_supply_start();
#endif
#if TCFG_ADKEY_ENABLE || TCFG_RTC_ENABLE
    adc_init();
#endif

#if TCFG_RTC_ENABLE
    rtc_early_init();
#endif

#if (TCFG_IOKEY_ENABLE || TCFG_ADKEY_ENABLE)
    key_driver_init();
#endif
}
