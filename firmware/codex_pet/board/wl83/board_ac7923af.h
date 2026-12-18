#ifdef CONFIG_BOARD_AC7923AF

//*********************************************************************************//
//                                功能模块配置                                     //
//*********************************************************************************//
#define CONFIG_SFC_ENABLE
#define CONFIG_MEDIA_ENABLE                 /* 🔊 启用音频子系统 (tone_player / mp3) */

//*********************************************************************************//
//                          🔊 音频 DAC 配置 (Codex 提示音 mp3)                    //
//*********************************************************************************//
/* AC7922AF_DevKit 原理图 (2026-11-19): NS4150B PA_CTRL 接 PC6，低电平静音。 */
#undef TCFG_AUDIO_DAC_PA_MUTE_EN
#define TCFG_AUDIO_DAC_PA_MUTE_EN           1
#undef TCFG_AUDIO_DAC_PA_MUTE_PORT
#define TCFG_AUDIO_DAC_PA_MUTE_PORT         IO_PORTC_06
#define TCFG_AUDIO_DAC_PA_MUTE_LEVEL        0
#define TCFG_AUDIO_DAC_PA_MUTE_DELAY_MS     2000
#define TCFG_AUDIO_DAC_CONNECT_MODE         DAC_OUTPUT_MONO_L
#define TCFG_AUDIO_DAC_MODE                 DAC_MODE_DIFF
#define TCFG_DAC_PERFORMANCE_MODE           DAC_MODE_HIGH_PERFORMANCE
#define TCFG_AUDIO_DAC_LIGHT_CLOSE_ENABLE   0
#define TCFG_AUDIO_VCM_CAP_EN               1
#define TCFG_AUDIO_DAC_BUFFER_TIME_MS       50
#define TCFG_DAC_POWER_LEVEL                0x3
#define TCFG_AUDIO_DAC_IO_ENABLE            0
#define TCFG_AUDIO_DIGITAL_GAIN             0
/* 🎤 AC7922AF_DevKit 板载差分模拟麦: PC10=MIC_BIAS, PC11=MIC1P, PC12=MIC1N */
#undef TCFG_AUDIO_ADC_ENABLE
#if defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
#define DEVKIT_BOARD_MIC_ENABLE               0
#else
#define DEVKIT_BOARD_MIC_ENABLE               1
#endif
#define TCFG_AUDIO_ADC_ENABLE               DEVKIT_BOARD_MIC_ENABLE
#undef TCFG_MIC_IO_PORT
#define TCFG_MIC_IO_PORT                    {-1, -1, IO_PORTC_11, IO_PORTC_12}
#undef TCFG_MIC_CHANNEL_NUM
#define TCFG_MIC_CHANNEL_NUM                1
#undef TCFG_AUDIO_ADC_ALL_CHANNEL_OPEN
#define TCFG_AUDIO_ADC_ALL_CHANNEL_OPEN     DEVKIT_BOARD_MIC_ENABLE
#undef TCFG_ADC0_ENABLE
#define TCFG_ADC0_ENABLE                    DEVKIT_BOARD_MIC_ENABLE
#undef TCFG_ADC0_MODE
#define TCFG_ADC0_MODE                      1
#undef TCFG_ADC0_AIN_SEL
#define TCFG_ADC0_AIN_SEL                   1
#undef TCFG_ADC0_BIAS_SEL
#define TCFG_ADC0_BIAS_SEL                  1
#undef TCFG_ADC0_INSIDE_BIAS_RESISTOR_ENABLE
#define TCFG_ADC0_INSIDE_BIAS_RESISTOR_ENABLE 0
#undef TCFG_ADC0_BIAS_RSEL
#define TCFG_ADC0_BIAS_RSEL                 3
#undef TCFG_ADC0_DCC_LEVEL
#define TCFG_ADC0_DCC_LEVEL                 14
#undef TCFG_ADC0_POWER_IO
#define TCFG_ADC0_POWER_IO                  0
#undef TCFG_ADC1_ENABLE
#define TCFG_ADC1_ENABLE                    DEVKIT_BOARD_MIC_ENABLE
#undef TCFG_ADC1_MODE
#define TCFG_ADC1_MODE                      AUDIO_MIC_CAP_DIFF_MODE
#undef TCFG_ADC1_AIN_SEL
#define TCFG_ADC1_AIN_SEL                   AUDIO_MIC1_CH0
#undef TCFG_ADC1_BIAS_SEL
#define TCFG_ADC1_BIAS_SEL                  2
#undef TCFG_ADC1_INSIDE_BIAS_RESISTOR_ENABLE
#define TCFG_ADC1_INSIDE_BIAS_RESISTOR_ENABLE 0
#undef TCFG_ADC1_BIAS_RSEL
#define TCFG_ADC1_BIAS_RSEL                 3
#undef TCFG_ADC1_DCC_LEVEL
#define TCFG_ADC1_DCC_LEVEL                 14
#undef TCFG_ADC1_POWER_IO
#define TCFG_ADC1_POWER_IO                  0
#undef TCFG_DMIC_ENABLE
#define TCFG_DMIC_ENABLE                    0
#undef TCFG_DMIC_SCLK_FREQUENCY
#define TCFG_DMIC_SCLK_FREQUENCY            2000000
#undef TCFG_DMIC_IO_SCLK
#define TCFG_DMIC_IO_SCLK                   -1
#undef TCFG_DMIC_IO_IDAT0
#define TCFG_DMIC_IO_IDAT0                  -1
#undef TCFG_DMIC_IO_IDAT1
#define TCFG_DMIC_IO_IDAT1                  -1
#undef TCFG_DMIC_CH0_MODE
#define TCFG_DMIC_CH0_MODE                  4
#undef TCFG_DMIC_CH1_MODE
#define TCFG_DMIC_CH1_MODE                  5
#define TCFG_AUDIO_GLOBAL_SAMPLE_RATE       48000
#define TCFG_DAC_NODE_ENABLE                1
#define TCFG_TONE_NODE_ENABLE               1
#define TCFG_KEY_TONE_NODE_ENABLE           0
#define TCFG_FILE_PACKAGE_NODE_ENABLE       1
#define TCFG_MIXER_NODE_ENABLE              1
#define TCFG_VOLUME_NODE_ENABLE             1


//*********************************************************************************//
//                                  SD 卡配置                                        //
//   AC7922AF_DevKit 原理图 (PA5..PA10): Micro-SD 接在 SD0 固定组 B，24MHz (PVZ: 4-bit)。   //
//   用于播放 TF 卡根目录 chipmoe/gpt/*.mjpg 角色动画 (360x360 @ 12fps)。           //
//*********************************************************************************//
#undef TCFG_SD0_ENABLE
#undef TCFG_SD_ALWAY_ONLINE_ENABLE
#undef TCFG_KEEP_CARD_AT_ACTIVE_STATUS
#undef TCFG_SD0_DAT_WIDTH
#undef TCFG_SD0_DET_MODE
#undef TCFG_SD0_CLK
#undef TCFG_SD0_DET_IO
#undef TCFG_SD0_DET_IO_LEVEL
#undef TCFG_SD0_HD_LEVEL
#undef TCFG_SD0_POWER_ENABLE
#undef TCFG_SD0_PORTS_GROUP
#undef TCFG_SD0_PORTS
#define TCFG_SD0_ENABLE                     1
#define TCFG_SD_ALWAY_ONLINE_ENABLE         1
#define TCFG_KEEP_CARD_AT_ACTIVE_STATUS     1
#ifdef CONFIG_PVZ
#define TCFG_SD0_DAT_WIDTH                  4
#else
#define TCFG_SD0_DAT_WIDTH                  1
#endif
#define TCFG_SD0_DET_MODE                   SD_CMD_DECT
#define TCFG_SD0_CLK                        24000000
#define TCFG_SD0_DET_IO                     -1
#define TCFG_SD0_DET_IO_LEVEL               0
#define TCFG_SD0_HD_LEVEL                   3
#define TCFG_SD0_POWER_ENABLE               0
#define TCFG_SD0_PORTS_GROUP                'B'
#define TCFG_SD0_PORTS                      {IO_PORTA_07,IO_PORTA_06,IO_PORTA_05,IO_PORTA_08,IO_PORTA_09,IO_PORTA_10,}

#undef TCFG_SD1_ENABLE
#define TCFG_SD1_ENABLE                     0
#if TCFG_SD1_ENABLE
#define TCFG_SD_ALWAY_ONLINE_ENABLE         1
#define TCFG_SD1_DAT_WIDTH                  4
#define TCFG_SD1_DET_MODE                   SD_CMD_DECT
#define TCFG_SD1_CLK                        24000000
#define TCFG_SD1_DET_IO                     -1
#define TCFG_SD1_DET_IO_LEVEL               0
#define TCFG_SD1_HD_LEVEL                   0
#define TCFG_SD1_POWER_ENABLE               0
#define TCFG_SD1_PORTS_GROUP                'B'
#define TCFG_SD1_PORTS                      {IO_PORTE_00,IO_PORTD_15,IO_PORTD_14,IO_PORTD_13,IO_PORTD_12,IO_PORTD_11,}
#endif


//*********************************************************************************//
//                                   时钟配置                                      //
//*********************************************************************************//
#define TCFG_OSC_FREQUENCY                  24000000
#define TCFG_SYS_CLK                        320000000         //AC7922AF DevKit 实测稳定 320MHz
#define TCFG_LSB_CLK                        48000000          //96M,80M,60M,48M,40M,24M,20M,12M
#define TCFG_HSB_CLK_DIV                    2                 //HSB_CLK = SYS_CLK / HSB_CLK_DIV
#define TCFG_SFCTZ_CLK                      96000000          //SFC时钟，加速 Flash 代码与动态形象加载
#define TCFG_SDRAM_CLK                      200000000         //SDRAM/DDR时钟
#define TCFG_VIDEO_CLK                      TCFG_SYS_CLK      //🖥️ EVA/PUB显示时钟
#define TCFG_GPU_CLK                        TCFG_SYS_CLK      //🖥️ GPU显示时钟


//*********************************************************************************//
//                                  flash配置                                      //
//*********************************************************************************//
/*
#data_width[1 2 3 4] 3的时候uboot自动识别2或者4线
#clkdiv [1-255] SPITZ_CLK=SYS_CLK/HSB_CLK_DIV/clkdiv
#mode:
#	  0 RD_OUTPUT,		 1 cmd 		 1 addr
#	  1 RD_I/O,   		 1 cmd 		 x addr
#	  2 RD_I/O_CONTINUE] no_send_cmd x add
#port:固定0
*/
#define TCFG_SPITZ_WIDTH_CLKDIV_MODE_PORT   4_5_0_0

/*
#FLASH_QE_POS和FLASH_SPEC_QE_ID为'或'关系, 有一项条件符合，开机会按特殊QE位flash配置
#TCFG_FLASH_QE_POS     —— QE位置, 0-常规(SR2-BIT1), 1-特殊(SR1-BIT6)
#TCFG_FLASH_SPEC_QE_ID —— QE在SR1_BIT6的FlashID列表(最长128个字符, 'X'为通配符)
*/
#define TCFG_FLASH_QE_POS                   0
#define TCFG_FLASH_SPEC_QE_ID               C220XX_9D70XX_1C7019

//*********************************************************************************//
//                                  sdram配置                                      //
//*********************************************************************************//
#define TCFG_FREE_DCACHE_WAY                0
#define TCFG_SDRAM_MODE                     1              //0-sdram    1-ddr1


//*********************************************************************************//
//                                  UART配置                                       //
//*********************************************************************************//
#define TCFG_DEBUG_PORT                     IO_PORTB_06
#define TCFG_UBOOT_DEBUG_PORT               PB06

#define TCFG_UART0_ENABLE                   1              //UART0默认用来打印口
#define TCFG_UART0_TX_IO                    TCFG_DEBUG_PORT
#define TCFG_UART0_RX_IO                    -1             //DevKit PB6 接板载 CH32 115200 采集
#define TCFG_UART0_BAUDRATE                 115200
#define TCFG_UART0_PARITY                   UART_PARITY_DISABLE

//*********************************************************************************//
//                                WS2812 LEDC配置                                  //
//*********************************************************************************//
#define TCFG_LEDC1_ENABLE                   1
#define TCFG_LEDC1_PORT                     IO_PORTD_08
#define TCFG_LEDC1_IDLE_LEVEL               LEDC_IDLE_LEVEL_L
#define TCFG_LEDC1_OUT_INV                  LEDC_OUT_INV_NREV
#define TCFG_LEDC1_BIT_INV                  LEDC_BIT_INV_8BIT
#define TCFG_LEDC1_TIME_BASE                LEDC_TIME_BASE_42NS
#define TCFG_LEDC1_T1H_CNT                  24
#define TCFG_LEDC1_T1L_CNT                  7
#define TCFG_LEDC1_T0H_CNT                  7
#define TCFG_LEDC1_T0L_CNT                  24
#define TCFG_LEDC1_RST_TIME_CNT             20000


//*********************************************************************************//
//                                  🔗 IIC配置                                       //
//*********************************************************************************//
#define TCFG_IIC_ENABLE                     1

/* 触摸参考工程保留硬件IIC0/IIC1设备，这里同步补齐默认配置。 */
#define TCFG_HW_IIC0_ROLE                   IIC_ROLE_MASTER
#define TCFG_HW_IIC0_HD_LEVEL               GPIO_DRIVE_STRENGTH_2p5mA
#define TCFG_HW_IIC0_SCL_IO                 IO_PORTA_01
#define TCFG_HW_IIC0_SDA_IO                 IO_PORTA_02
#define TCFG_HW_IIC0_IRQ_ENABLE             0
#define TCFG_HW_IIC0_BAUDRATE               400000
#define TCFG_HW_IIC0_SLAVE_ADDR             0x86
#define TCFG_HW_IIC0_STRETCH_DISABLE        0

#define TCFG_HW_IIC1_HD_LEVEL               GPIO_DRIVE_STRENGTH_2p5mA
#define TCFG_HW_IIC1_SCL_IO                 IO_PORTE_08
#define TCFG_HW_IIC1_SDA_IO                 IO_PORTE_07
#define TCFG_HW_IIC1_IRQ_ENABLE             0
#define TCFG_HW_IIC1_BAUDRATE               400000

/* 🖐️ AXS15260触摸使用独立软件IIC，总线设备名为iic2，按原理图连接到PA14/PA15。 */
#define TCFG_SW_IIC2_HD_LEVEL               GPIO_DRIVE_STRENGTH_2p5mA
#define TCFG_SW_IIC2_SCL_IO                 IO_PORTA_15
#define TCFG_SW_IIC2_SDA_IO                 IO_PORTA_14
#define TCFG_SW_IIC2_DELAY                  10
#define TCFG_SW_IIC2_BYTE_GAP_TIME          300

/* 🔋 AC7922AF_DevKit 主板 SGM41542S 供电管理走软件 IIC (iic3)，PB14/PB15。 */
#define TCFG_SW_IIC3_HD_LEVEL               GPIO_DRIVE_STRENGTH_2p5mA
#define TCFG_SW_IIC3_SCL_IO                 IO_PORTB_14
#define TCFG_SW_IIC3_SDA_IO                 IO_PORTB_15
#define TCFG_SW_IIC3_DELAY                  160
#define TCFG_SW_IIC3_BYTE_GAP_TIME          300

/* 💡 AC7922AF_DevKit 背光 PB1 (SY7200) 走 Timer2 PWM 1kHz 软启调光，防止浪涌复位。 */
#define TCFG_PWM1_ENABLE                    1
#define TCFG_PWM1_TIMER_PWM_REMAP_IO        { IO_PORTB_01, -1, -1, -1 }
#define TCFG_PWM1_MCPWM_REMAP_IO            { -1, -1, -1, -1, -1, -1, -1, -1 }
#define TCFG_PWM1_CH_MAPPING                PWM_TIMER2_OPCH
#define TCFG_PWM1_FREQUENCY                 1000
#define TCFG_PWM1_DUTY                      10
#define TCFG_PWM1_DECIMAL_POINT             1


//*********************************************************************************//
//                                  AD按键配置                                     //
//*********************************************************************************//
#define TCFG_ADKEY_ENABLE                   0              //DevKit 无 PD00 AD按键
#define TCFG_ADKEY_INPUT_IO                 IO_PORTD_00
#define TCFG_ADKEY_INPUT_CHANNEL            ADC_IO_CH_PD00

#define ADKEY_UPLOAD_R                      22             //上拉电阻值
#define TCFG_ADC_LEVEL_09                   0x3FF
#define TCFG_ADC_LEVEL_08                   0x3FF
#define TCFG_ADC_LEVEL_07                   0x3FF
#define TCFG_ADC_LEVEL_06                   0x3FF
#define TCFG_ADC_LEVEL_05                   0x3FF
#define TCFG_ADC_LEVEL_04                   (ADC_VDDIO * 100 / (100 + ADKEY_UPLOAD_R))
#define TCFG_ADC_LEVEL_03                   (ADC_VDDIO * 33  / (33  + ADKEY_UPLOAD_R))
#define TCFG_ADC_LEVEL_02                   (ADC_VDDIO * 15  / (15  + ADKEY_UPLOAD_R))
#define TCFG_ADC_LEVEL_01                   (ADC_VDDIO * 51  / (51  + ADKEY_UPLOAD_R * 10))
#define TCFG_ADC_LEVEL_00                   (0)

#define TCFG_ADKEY_VALUE_0                  KEY_POWER
#define TCFG_ADKEY_VALUE_1                  KEY_MODE
#define TCFG_ADKEY_VALUE_2                  KEY_UP
#define TCFG_ADKEY_VALUE_3                  KEY_DOWN
#define TCFG_ADKEY_VALUE_4                  KEY_OK
#define TCFG_ADKEY_VALUE_5                  KEY_CANCLE
#define TCFG_ADKEY_VALUE_6                  KEY_ENC
#define TCFG_ADKEY_VALUE_7                  KEY_PHOTO
#define TCFG_ADKEY_VALUE_8                  KEY_F1
#define TCFG_ADKEY_VALUE_9                  NO_KEY


//*********************************************************************************//
//                                  🖥️ LCD配置                                     //
//*********************************************************************************//
#define TCFG_LCD_ENABLE                     1
#define TCFG_LCD_INPUT_FORMAT               LCD_IN_RGB565
#define TCFG_LCD_SUPPORT_MULTI_DRIVER_EN    0

// 🔧 移植自 AXS15260D 工程：AXS15260D 452x1280 MIPI 屏
#include "lcd_board_cfg_template.h"
#undef TCFG_LCD_MIPI_LV15260D_452x1280
#undef TCFG_LCD_MIPI_LV15260D_452x1280_ROTATE_90
#define TCFG_LCD_MIPI_LV15260D_452x1280     0
#define TCFG_LCD_MIPI_LV15260D_452x1280_ROTATE_90 1

#if TCFG_LCD_MIPI_LV15260D_452x1280 || TCFG_LCD_MIPI_LV15260D_452x1280_ROTATE_90
#define TCFG_LCD_DEVICE_NAME                "MIPI_452x1280_AXS15260D"
#define TCFG_LCD1_DEVICE_NAME               "MIPI_452x1280_AXS15260D_SUB"
#define TCFG_LCD_BL_VALUE                   1
#define TCFG_LCD1_BL_VALUE                  1
#define TCFG_LCD_RESET_IO                   IO_PORTA_12
#define TCFG_LCD_BL_IO                      IO_PORTB_01
#define TCFG_LCD1_RESET_IO                  IO_PORTA_12
#define TCFG_LCD1_BL_IO                     IO_PORTB_01
#define TCFG_LCD_RS_IO                      -1
#define TCFG_LCD_CS_IO                      -1
#define TCFG_LCD1_RS_IO                     -1
#define TCFG_LCD1_CS_IO                     -1
#define TCFG_LCD_TE_ENABLE                  0
#define TCFG_LCD_TE_IO                      -1
#define TCFG_LCD1_TE_ENABLE                 0
#define TCFG_LCD1_TE_IO                     -1
#define TCFG_LCD_SPI_INTERFACE              NULL
#define TCFG_LCD1_SPI_INTERFACE             NULL
#endif

//*********************************************************************************//
//                                  🖐️ 触摸配置                                    //
//*********************************************************************************//
#define TCFG_TP_DRIVER_ENABLE               1
#define TCFG_TP_GT1151_ENABLE               0
#define TCFG_TP_FT6236_ENABLE               0
#define TCFG_TP_GT911_ENABLE                0
#define TCFG_TP_CST3240_ENABLE              0
#define TCFG_TP_GT9271_ENABLE               0
#define TCFG_TP_CST816D_ENABLE              0
#define TCFG_TP_AXS15260_ENABLE             1

/* 工作台相对原横屏翻转 180°，触摸的两个镜像标志同时取反。 */
#ifdef CONFIG_DEVKIT_WORKSPACE
#define TCFG_AXS15260D_REVERSE_LANDSCAPE    1
#else
#define TCFG_AXS15260D_REVERSE_LANDSCAPE    0
#endif
#define TCFG_TP_SWAP_X_Y                    1
#define TCFG_TP_X_MIRROR                    TCFG_AXS15260D_REVERSE_LANDSCAPE
#define TCFG_TP_Y_MIRROR                    (!TCFG_AXS15260D_REVERSE_LANDSCAPE)
#define TCFG_TP_RST_PIN                     IO_PORTB_00
#define TCFG_TP_INT_PIN                     IO_PORTA_13
#define TCFG_TP_COMMUNICATE_IF              "iic2"


//*********************************************************************************//
//                                  IO按键配置                                     //
//*********************************************************************************//
#define TCFG_IOKEY_ENABLE                   0
#define TCFG_IOKEY_INPUT0_ENABLE            1
#define TCFG_IOKEY_INPUT0_CONNECT_WAY       ONE_PORT_TO_LOW
#define TCFG_IOKEY_INPUT0_IO                IO_PORTD_00
#define TCFG_IOKEY_INPUT0_VALUE             KEY_POWER
#define TCFG_IOKEY_INPUT1_ENABLE            0
#define TCFG_IOKEY_INPUT1_CONNECT_WAY       ONE_PORT_TO_LOW
#define TCFG_IOKEY_INPUT1_IO                IO_PORTC_01
#define TCFG_IOKEY_INPUT1_VALUE             KEY_VOLUME_INC
#define TCFG_IOKEY_INPUT2_ENABLE            0
#define TCFG_IOKEY_INPUT2_CONNECT_WAY       ONE_PORT_TO_LOW
#define TCFG_IOKEY_INPUT2_IO                IO_PORTC_02
#define TCFG_IOKEY_INPUT2_VALUE             KEY_VOLUME_DEC


//*********************************************************************************//
//              USB CDC + MSD 复合设备 (Codex Pet, Windows 识别为 COM + U 盘)        //
//                                                                                  //
//  ⚠️ 关键: 必须 CDC_CLASS, 不要 PRINTER_CLASS                                    //
//     - PRINTER_CLASS = SubScreen 的 xfz1986 副屏方案, Windows 会把桌面投屏过来   //
//     - CDC_CLASS = USB 串口, Windows 识别为 COM, codex_tail.py 用 pyserial 推 JSON //
//     - MASSSTORAGE_CLASS = 与 ESP32 原版一致的只读驱动 U 盘 (codex_udisk_jieli.c), //
//       唯一 LUN 是资源区里的 FAT 镜像, 不暴露 SD 卡                                //
//*********************************************************************************//
#define TCFG_USB_DEVICE                     3
#define TCFG_PC_ENABLE                      1
#define TCFG_UDISK_ENABLE                   0
#define TCFG_HOST_CDC_ENABLE                0
#define TCFG_HID_HOST_ENABLE                0
#define TCFG_AOA_ENABLE                     0
#define TCFG_ADB_ENABLE                     0
#define TCFG_HOST_AUDIO_ENABLE              0
#define TCFG_HOST_UVC_ENABLE                0
#define TCFG_HOST_WIRELESS_ENABLE           0
#define TCFG_HOST_RNDIS_ENABLE              0
#define TCFG_HOST_HUB_ENABLE                0
#define TCFG_USB_CDC_BACKGROUND_RUN         0
#define USB_HOST_NO_APP_MODE                0
#define USB_PC_NO_APP_MODE                  1
#define USB_MALLOC_ENABLE                   1
#define TCFG_MSD_CDROM_ENABLE               0
#define TCFG_EXTFLASH_UDISK_ENABLE          0
#define TCFG_VIR_UDISK_ENABLE               0

/* 同时编译 CDC 和 PRINTER (printer.c 提供 SDK 库引用的 printer_write_data,
 * usb_subscreen.c 也用到), 但 USB_DEVICE_CLASS_CONFIG 只选 CDC,
 * 所以 PRINTER class 实际不会被 register, Windows 只看到 CDC ACM. */
#define TCFG_USB_SLAVE_CDC_ENABLE           1
#define TCFG_USB_SLAVE_PRINTER_ENABLE       1
#define TCFG_USB_SLAVE_MSD_ENABLE           1
/* 驱动 U 盘只读: MSD 在 MODE SENSE 里置 WP 位, WRITE(10) 以 DATA PROTECT 拒绝。 */
#define USB_MSD_WRITE_PROTECT_ENABLE        1
#define TCFG_USB_SLAVE_AUDIO_ENABLE         1
/* 桌面屏的媒体控制走 CDC，不需要向电脑注册键盘。 */
#if defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
#define CONFIG_CODEX_HID_KEYBOARD           0
#define USB_DEVICE_CLASS_CONFIG             (CDC_CLASS | MASSSTORAGE_CLASS | MIC_CLASS)
#else
#define CONFIG_CODEX_HID_KEYBOARD           1
#define USB_DEVICE_CLASS_CONFIG             (CDC_CLASS | MASSSTORAGE_CLASS | MIC_CLASS | HID_CLASS)
#endif
/* 避开 MSD(EP1)、CDC(EP2)、MIC(EP3)，HID 键盘独立使用 EP4 */
#define HID_EP_IN                           4
#define HID_EP_OUT                          4
#define TCFG_USB_SLAVE_MIDI_ENABLE          0
#define TCFG_USB_SLAVE_UVC_ENABLE           0
#define TCFG_USB_SLAVE_RNDIS_ENABLE         0
#define USB_DEVICE_CLASS_CONFIG_2_0         USB_DEVICE_CLASS_CONFIG

/* 关掉 xfz1986 副屏伪装 (VID:PID=303A:2987), 启用 Codex Pet 伪装 (VID:PID=303A:4001) */
#undef CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE
#define CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE 0
#define CONFIG_USB_CODEX_PET_ENABLE         1

/* USB 2.0 规定高速 bulk 端点 wMaxPacketSize 必须为 512。SDK 默认 CDC 高速 256：
 * Windows 按描述符分 256 字节包，macOS 高速链路按 512 发包，超过 256 字节的行
 * (如带 project 字段的 token_count) 会让 OUT 端点失效，之后板子不再应答。 */
#define MAXP_SIZE_CDC_BULKIN_HS             512
#define MAXP_SIZE_CDC_BULKOUT_HS            512

#include "usb_std_class_def.h"
#include "usb_common_def.h"

#define TCFG_USB_SLAVE_AUDIO_SPK_ENABLE     0
#define TCFG_USB_SLAVE_AUDIO_MIC_ENABLE     1
#define TCFG_EXTFLASH_ENABLE                TCFG_EXTFLASH_UDISK_ENABLE
#define TCFG_USB_DEBUG_ID                   1


//*********************************************************************************//
//                              电源低功耗配置                                     //
//*********************************************************************************//
#define TCFG_POWER_MODE                     PWR_DCDC15
#define TCFG_POWER_AVDD18_ENABLE            1
#define TCFG_POWER_AVDD28_ENABLE            1

/* 外置 TLV62569 提供 3.3V，强 VDDIO 须设为 3.20V 避免与外部 3.3V 轨顶牛（同板 AIGallery 实测结论） */
#define TCFG_LOWPOWER_VDDIOM_LEVEL          VDDIOM_VOL_320V//强VDDIO电压档位
#define TCFG_LOWPOWER_VDDIOW_LEVEL          VDDIOW_VOL_200V //弱VDDIO电压档位
#define TCFG_LOWPOWER_VDC14_LEVEL           DCVDD_VOL_140V
#define TCFG_LOWPOWER_FUNCTION              LOWPOWER_CLOSE
#define TCFG_LOWPOWER_OSC_TYPE              OSC_TYPE_LRC

#define TCFG_LOWPOWER_WAKEUP_PORT0_ENABLE   0
#define TCFG_LOWPOWER_WAKEUP_PORT0_IO       IO_PORTD_00
#define TCFG_LOWPOWER_WAKEUP_PORT0_EDGE     FALLING_EDGE
#define TCFG_LOWPOWER_WAKEUP_PORT0_FILTER   PORT_FLT_DISABLE

#endif
