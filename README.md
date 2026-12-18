**简体中文** | [English](README_EN.md)

# AC7922AF 6.2 寸开发板 · Codex 宠物 USB 终端（`codex-pet`）

本分支在 AC7922AF DevKit 6.2 寸触摸宽屏（`1280×452`）上移植了 **Codex 宠物 USB 终端固件**（源自 ESP32-P4 `codex-pet-usb` / WL83 `jl-codex-5.14`），通过 USB 实时展示电脑端 AI 会话消息、账号额度与动态宠物动画。

## 核心特性

- **供电管理**：开机通过 `iic3`（`PB14/PB15`）配置 `SGM41542S`（`PFM_DIS=1`、`SYS_MIN=3700 mV`、`VINDPM=4100 mV`）。
- **显示与背光**：AXS15260D 4-Lane MIPI DSI（原生 `452×1280`，LVGL 横屏 `1280×452` 旋转输出，含 `COLMOD 0x3A=0x77`），背光 `PB1`（SY7200）以 1 kHz PWM 软启至 45%。
- **触摸与音频**：AXS15260 触摸（`iic2` `PA14/PA15`、中断 `PA13`、复位 `PB0`）；NS4150B 功放静音控制 `PC6`。
- **USB 协议与驱动 U 盘**：CDC + 只读 MSD 复合设备（`VID:PID = 303A:4001`），支持 `codex_link v5`、8 套内置宠物动画与 Flash `PETA` A/B 动态形象槽。
- **串口日志**：`PB6` `115200 8N1` 接板载 CH32 采集。

## 硬件引脚

| 引脚 | 功能 |
| --- | --- |
| `PA12`、`PB1` | LCD 低有效复位、SY7200 高有效背光（PWM 1 kHz） |
| `PA13` | AXS15260 触摸中断，下降沿 |
| `PA14`、`PA15` | 触摸 SDA、SCL，I²C 7 位地址 `0x3B` |
| `PB0` | 触摸低有效复位 |
| `PB6` | 通过 R34 接板载 CH32 PB11（115200 日志） |
| `PB14`、`PB15` | SGM41542S 供电管理 SCL、SDA（`iic3`，`0x6B`） |
| `PC6` | NS4150B 功放使能（低电平静音） |
| `PD8` | WS2812 `RGB_DIN`（已禁用 MCLR 复位） |
| DSI D0–D4 | FPC2 数据 0/1、时钟、数据 2/3 |

## 快速开始

```sh
# GitHub
git -c core.autocrlf=false clone -b codex-pet --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee 镜像
# git -c core.autocrlf=false clone -b codex-pet --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

在 Windows 下运行 `build.bat` 或 `python build.py` 默认编译打包 **Codex 宠物固件**，输出为 `output/AC7922AF_DevKit_CodexPet_full.bin`；如需最小彩条/触摸测试固件，运行 `python build.py --target test`。

## 联系作者

交流主板适配和使用问题，可通过邮箱联系 **SILA**：[wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)。
