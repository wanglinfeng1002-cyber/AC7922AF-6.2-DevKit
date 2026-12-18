[返回首页](../README.md)　/　硬件与引脚　·　[Windows 编译](windows-build.md)　·　[macOS 烧录](macos-build-and-deploy.md)

# 硬件与引脚

**AC7922AF · WL83 系列 · 16 MiB SPI NOR Flash**

![6.2 英寸开发板 360° 外观展示，屏中为应用演示](devkit-360.gif)

*动图用于展示外观。仓库随附的两个目标分别显示硬件测试页和触摸彩条，动图中的桌面应用不随 BSP 提供。*

## 屏幕与触摸

| 项目 | 参数 |
| --- | --- |
| 面板 | 6.2 英寸 AXS15260D，原生 452 × 1280，横屏 1280 × 452 |
| 显示接口 | 4-Lane MIPI DSI，物理通道依序为 D0、D1、CLK、D2、D3 |
| 像素与时钟 | RGB565 输入，RGB888 输出，`COLMOD 0x3A = 0x77`，PLL 394 MHz |
| 产测方向 | `TCFG_AXS15260D_REVERSE_LANDSCAPE = 1`，触摸 X/Y 镜像跟随方向配置 |
| 背光 | SY7200，PB1 输出 1 kHz PWM，高电平有效 |
| 触摸 | AXS15260，I²C 地址 `0x3B`，PA13 下降沿中断 |

调试方向时，先用彩条示例分别点击屏幕四角，观察十字中心和串口坐标。切换到 LVGL 工程后，再检查 [方向和镜像宏](../firmware/codex_pet/board/wl83/board_ac7923af.h)。两套示例的坐标转换在不同文件中。

## I²C 总线对照

两个目标使用相同的物理引脚，软件注册的总线名称不同。下表均为 **7 位地址**。

| 外设 | SCL / SDA | `hw_test` | `test` |
| --- | --- | --- | --- |
| AXS15260 触摸 `0x3B` | PA15 / PA14 | `iic2` | `iic0` |
| SGM41542S 电源管理 `0x6B` | PB14 / PB15 | `iic3` | `iic1` |
| MSA321 加速度计 `0x62` 或 `0x26` | PB14 / PB15 | `iic3` | 无姿态测试 |

MSA321 与电源管理芯片共用总线。产测代码还可识别 QMI8658（`0x6A`）和 SC7A20（`0x18` 或 `0x19`）。更换传感器时先核对地址，保留驱动中的写地址检查。

## GPIO 速查

| 引脚 | 功能 | 说明 |
| --- | --- | --- |
| PA5–PA10 | TF 卡 `sd0` | 4-bit、24 MHz，命令检测。CLK / CMD 为 PA7 / PA6，DAT0–DAT3 为 PA5 / PA8 / PA9 / PA10 |
| PA12 / PB1 | LCD 复位 / 背光 | 复位低有效，背光 PWM |
| PA13 / PB0 | 触摸中断 / 复位 | 下降沿中断，复位低有效 |
| PA14 / PA15 | 触摸总线 | SDA / SCL |
| PB6 | UART TX | 115200 8N1，接板载 CH32X035 的 PB11 |
| PB14 / PB15 | 电源及传感器总线 | SCL / SDA |
| PC6 | NS4150B 功放 | 低电平静音 |
| PC10 / PC11 / PC12 | 差分麦克风 | MIC_BIAS / MIC1P / MIC1N |
| PD0 | 用户按键 | 低电平有效，产测页显示按键计数 |
| PD8 | WS2812 RGB 灯 | 提供驱动，默认不启动循环变色任务 |

## 从功能找到代码

| 要修改的功能 | 源文件 |
| --- | --- |
| 硬件测试启动与板级配置 | [启动入口](../firmware/codex_pet/app_main.c) · [板级初始化](../firmware/codex_pet/board/wl83/board.c) · [引脚与宏](../firmware/codex_pet/board/wl83/board_ac7923af.h) |
| LCD 时序、触摸、LVGL 坐标 | [面板驱动](../firmware/codex_pet/components/axs15260d/axs15260d_driver.c) · [触摸驱动](../firmware/port/display/axs15260.c) · [输入适配](../firmware/port/display/lv_port_indev.c) |
| 电源与灯光 | [SGM41542S](../firmware/codex_pet/board/wl83/sgm41542s.c) · [WS2812](../firmware/codex_pet/components/ws2812/ws2812.c) |
| 提示音、麦克风与频谱 | [音量与播放](../firmware/codex_pet/components/codex_pet/src/codex_sound_jieli.c) · [音频采集](../firmware/codex_pet/components/codex_pet/src/codex_usb_mic.c) · [24 段 FFT](../firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) |
| TF 卡检测 | [挂载与扇区读取](../firmware/port/system/device_mount.c) · [产测交互](../firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) |
| 无线测试 | [Wi-Fi 热点扫描](../firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) · [BLE 不可连接广播](../firmware/codex_pet/app_main.c)，广播名为 `AC7922AF DevKit` |
| 最小彩条工程 | [主循环](../firmware/app_main.c) · [总线注册](../firmware/board.c) · [LCD](../firmware/lcd_axs15260d.c) · [触摸](../firmware/touch_axs15260.c) |

修改前先确认构建目标。[硬件测试 Makefile](../firmware/codex_pet/board/wl83/Makefile) 与 [彩条示例 Makefile](../firmware/Makefile) 分别决定各自编入的源文件。
