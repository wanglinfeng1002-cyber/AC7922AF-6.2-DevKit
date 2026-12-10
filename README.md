# AC7922AF 6.2 寸触摸屏开发板（BSP 与硬件测试工程）

本仓库为 **AC7922AF 6.2 寸 MIPI DSI 触摸屏开发板**的板级支持包（BSP）与硬件全功能测试工程，基于杰理官方 **WL83 SDK V3.2.0**（`39b494862`，位于 `sdk/`，构建前后自动执行完整性校验），集成屏幕/触摸驱动、板载外设示例、PI32 编译工具链及 **macOS 免按键自动烧录工具**。

![AC7922AF 6.2 寸开发板 360° 外观展示](docs/devkit-360.gif)

---

## 硬件规格一览

- **主控芯片**：杰理 WL83 系列 `AC7922AF`，内置 16 MiB SPI NOR Flash
- **显示屏**：6.2 寸 `AXS15260D` 4-Lane MIPI DSI 长条触摸屏（原生 `452×1280`，LVGL 横屏 `1280×452` 180° 旋转输出，`COLMOD 0x3A=0x77`；`SY7200` 背光 `PB1` 1 kHz PWM）
- **电容触摸**：`AXS15260`（软件 `iic2` `PA14`/`PA15`，7 位地址 `0x3B`，中断 `PA13`，复位 `PB0`）
- **供电管理**：`SGM41542S` 电源管理芯片（软件 `iic3` `PB14`/`PB15`，7 位地址 `0x6B`，支持 USB/锂电池供电控制）
- **姿态传感器**：`MSA321` 三轴加速度计（共享 `iic3` `PB14`/`PB15`，7 位地址 `0x62`/`0x26`，兼容 `QMI8658`/`SC7A20`）
- **音频输入/输出**：板载差分模拟麦克风（`PC10` `MIC_BIAS`、`PC11` `MIC1P`、`PC12` `MIC1N`）+ `NS4150B` 功放（静音控制 `PC6`）
- **存储扩展**：MicroSD / TF 卡槽（`sd0`，1-bit 模式 `24 MHz`）
- **无线与外设**：2.4 GHz Wi-Fi、BLE、`WS2812` RGB 灯（`PD8`）、用户按键（`PD0`）
- **调试与自动烧录**：板载 `CH32X035` AutoFlash 助手与 USB Hub，单根 Type-C 数据线即可实现免按键进下载模式、固件烧录、自动复位及 `PB6`（`115200 8N1`）串口日志采集

---

## 引脚定义

| 引脚 | 功能 |
| --- | --- |
| `PA12`、`PB1` | LCD 复位（低有效）、`SY7200` 背光 PWM 使能（高有效，1 kHz） |
| `PA13` | `AXS15260` 触摸中断（下降沿触发） |
| `PA14`、`PA15` | 触摸 `iic2` SDA、SCL（7 位地址 `0x3B`） |
| `PB0` | 触摸芯片复位（低有效） |
| `PB6` | 调试串口 TX（`115200 8N1`，接板载 CH32 `PB11`） |
| `PB14`、`PB15` | `SGM41542S` 供电管理（`0x6B`）与 `MSA321` 姿态传感器（`0x62`/`0x26`）共用 `iic3` SCL、SDA |
| `PC6` | `NS4150B` 功放静音控制（低电平静音） |
| `PC10`、`PC11`、`PC12` | 板载差分模拟麦克风偏置与正负输入（`MIC_BIAS` / `MIC1P` / `MIC1N`） |
| `PD0` | 用户按键（低有效） |
| `PD8` | `WS2812` RGB LED 数据口（已禁用 MCLR 复位复用） |
| `PA5`–`PA10` | TF 卡 `sd0`（1-bit 模式，24 MHz） |
| MIPI DSI D0–D4 | 屏幕 4-Lane MIPI 数据 0/1、时钟、数据 2/3 |

---

## 仓库目录结构

```text
├── build.py / build.bat        # 固件构建与 SDK 完整性校验入口
├── firmware/                   # 板级 BSP、屏幕/触摸驱动及测试应用源码
├── sdk/                        # 杰理官方 WL83 SDK V3.2.0（构建前后自动校验 SHA-256）
├── tools/
│   ├── pi32/                   # Windows PI32 编译工具链
│   ├── macos/                  # macOS Universal（arm64 + x86_64）免按键自动烧录工具
│   └── sdk_integrity.py        # SDK 完整性校验脚本
└── tests/                      # 离线回归测试（python3 -X utf8 -m unittest discover -s tests -v）
```

---

## 构建目标与固件编译

默认构建不执行烧录；编译输出位于 `output/`，中间文件位于 `.build/<目标>/`。

| 用途 | 构建命令 | 输出完整镜像（`output/`） |
| --- | --- | --- |
| **硬件全功能产测固件**（默认） | `python build.py`（或直接运行 `build.bat`） | `AC7922AF_DevKit_HWTest_full.bin` |
| **最小彩条与触摸点亮示例** | `python build.py --target test` | `AC7922AF_DevKit_AXS15260D_v0.2_full.bin` |
| **仅校验官方 SDK 完整性** | `python build.py --check-sdk` | 校验 `sdk/` 共 10,622 个文件 |

### 默认硬件测试固件功能
- **屏幕与触控**：`1280×452` 横屏（180° 统一方向）、背光 PWM 亮度调节、扬声器音量与提示音播放
- **板载麦克风**：16 kHz 实时收音、24 段定点 FFT 频谱图、峰值保持与 VU 指示
- **姿态传感器**：`iic3` 自动识别 `MSA321`（兼容 `QMI8658`/`SC7A20`），实时显示三轴加速度与倾角气泡图
- **TF 卡检测**：支持热插拔挂载、容量读取与 0 扇区实读校验
- **2.4 GHz Wi-Fi**：周边热点扫描与信号列表显示

---

## 固件烧录与串口日志

### macOS（Apple Silicon & Intel 通用，零第三方依赖）

`tools/macos/` 提供了完整的免按键自动烧录与 UART 日志工具：

```sh
# 1. 首次部署：安装一次特权 USB 接管服务（输入本机管理员密码）
sudo ./tools/macos/install_capture_service.sh

# 2. 检查服务与开发板连接状态
python3 tools/macos/flash_devkit_mac.py status

# 3. 一键自动进 BOOT → 写前 16 MiB 备份 → 烧录并逐字节回读校验 → 自动复位并输出开机日志
python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin

# 常用辅助命令：单独复位 / 持续读取 PB6 串口日志
python3 tools/macos/flash_devkit_mac.py reset
python3 tools/macos/flash_devkit_mac.py logs --seconds 10
```

更多说明（macOS 编译方案、浏览器下载去隔离属性、多板指定、无 CH32 手工 BOOT 模式、排障与卸载服务等）见：
- **[macOS 编译与部署完整指南](docs/macos-build-and-deploy.md)**
- [tools/macos/README.md](tools/macos/README.md)（工具目录速查）

### Windows

- 使用 `build.py` / `build.bat` 编译生成的 `*_full.bin` 为完整 16 MiB SPI NOR Flash 镜像，起始物理地址为 `0x000000`。
- 可使用杰理官方下载工具（`sdk/cpu/wl83/tools/isd_download.exe`）配合板载 CH32 AutoFlash 自动进入下载模式写入完整镜像，或按住板载 `BOOT/UPDATE` 键上电进入 `WL83UBOOT1.00` 下载模式烧录。

---

## 二次开发入口与测试

- **硬件全功能测试示例**：[codex_hw_test.c](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c)
- **板级配置与外设初始化**：[board_ac7923af.h](firmware/codex_pet/board/wl83/board_ac7923af.h)、[board.c](firmware/codex_pet/board/wl83/board.c)
- **屏幕/触摸与系统适配层**：`firmware/codex_pet/components/axs15260d/`、`firmware/port/`
- **最小裸机点亮工程**：[app_main.c](firmware/app_main.c)、[board.c](firmware/board.c)、[lcd_axs15260d.c](firmware/lcd_axs15260d.c)、[touch_axs15260.c](firmware/touch_axs15260.c)
- **运行宿主离线回归测试**：
  ```sh
  python3 -X utf8 -m unittest discover -s tests -v
  ```

---

## 开源许可与第三方声明

- 本仓库原创的板级支持包配置、硬件测试代码、构建与测试脚本及文档采用 **木兰宽松许可证，第 2 版（[MulanPSL-2.0](LICENSE)）** 开源（`Copyright (c) 2026 Sila`）。
- 仓库内包含的第三方与原厂组件各自保留原有版权与许可条款，不受本仓库 MulanPSL-2.0 覆盖：
  - `sdk/`：杰理官方 WL83 SDK V3.2.0（及其内含的 LVGL、FreeType、lwIP、mbedTLS 等开源组件，均遵循各自原协议）；
  - `tools/pi32/`：杰理 PI32 编译工具链（遵循原厂工具链许可）；
  - `tools/macos/` 中的预编译烧录与探针二进制文件（随本开发板工具链提供，按原样分发用于开发板烧录与调试）。
