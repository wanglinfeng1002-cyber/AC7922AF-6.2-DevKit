![AC7922AF 6.2 英寸触摸屏开发板，彩条与触点示意图](docs/devkit-banner.png)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。
>
> **Source available for noncommercial use only.** Commercial use requires separate written permission. See the [license](LICENSE).

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。

**[全部分支与玩法导航](#全部分支与玩法导航) · [Mac 编译与烧录 · 图文教程](docs/macos-build-and-deploy.md) · [Windows 编译](docs/windows-build.md) · [硬件与引脚](docs/hardware.md)**

# AC7922AF 6.2 英寸开发板 BSP

适用于 AXS15260D。默认 hw_test 验证硬件，test 用于彩条和触摸。通过 [开放 SDK](driver-sdk/README.md) 接入 AI 工作台。

## 全部分支与玩法导航

各独立玩法分支按官网玩法中心（https://frenix.cn/products/chipmoe-62/plays/）的五大分类组织；点击分支名即可直接跳转查看对应源码：

### 1. 主干（BSP 与开放 SDK）

| 分支 | 定位与说明 |
| --- | --- |
| [`main`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) | **统一 BSP 底座与开放 SDK**（本分支）。包含四线 SD0/外设驱动修复、Windows PI32 与 macOS Docker 全套编译烧录工具链。 |

### 2. AI 助手（`ai/` · 官网 3 款独立代码分支）

| 分支 | 对应玩法与说明 |
| --- | --- |
| [`ai/codex-assistant`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/ai/codex-assistant) | **Codex 助手（`ai-codex`）**：已剥离 CoverDesk 代码并锁定 `CODEX_PROVIDER_CODEX`，开机直入 Codex 会话监控、配额状态与桌宠互动工作台。 |
| [`ai/antigravity-assistant`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/ai/antigravity-assistant) | **Antigravity 助手（`ai-antigravity`）**：已剥离 CoverDesk 代码并锁定 `CODEX_PROVIDER_GEMINI`，开机直入 Antigravity 任务/对话进度与角色动画工作台。 |
| [`ai/codebuddy-assistant`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/ai/codebuddy-assistant) | **CodeBuddy 助手（`ai-codebuddy`）**：已剥离 CoverDesk 代码并锁定 `CODEX_PROVIDER_CODEBUDDY`，开机直入 CodeBuddy / WorkBuddy 会话与听写反馈工作台。 |

### 3. 桌面显示（`display/` · 官网 2 款）

| 分支 | 对应玩法与说明 |
| --- | --- |
| [`display/scenic-weather-clock-everest`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/display/scenic-weather-clock-everest) | **全景天气时钟（`scenic` / 赛博珠峰）**：3D 景深光影盒子、动态云层与实时天气时钟固件。 |

### 4. 效率工具（`productivity/` · 官网 2 款）

| 分支 | 对应玩法与说明 |
| --- | --- |
| [`productivity/pixel-deck-music-and-monitor`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/productivity/pixel-deck-music-and-monitor) | **像素音乐与监控**，公开像素专属源码，完整固件请从官网下载。 |
| [`productivity/mac-wireless-extended-display`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/productivity/mac-wireless-extended-display) | **Mac 无线扩展副屏（`macdisplay`）**：USB 2.0 HS 与 Wi-Fi 无线扩展屏固件、触摸配置弹窗及传输协议。 |

### 5. 桌面互动（`interactive/` · 官网 2 款）

| 分支 | 对应玩法与说明 |
| --- | --- |
| [`interactive/cyber-aquarium-3d-dual-tank`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/interactive/cyber-aquarium-3d-dual-tank) | **3D 鱼缸（`aquarium`）**：支持单屏/双屏联动的 3D 水族缸、潜水员与美人鱼互动动画，支持网页在线烧录与 30 项 TF 素材同步。 |
| [`interactive/angry-cat-desk-companion`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/interactive/angry-cat-desk-companion) | **暴躁猫猫（`angry-cat`）**：基于轻量 BSP 的五角色黑猫工位副屏与 USB 联动协议。 |

### 6. 游戏（`game/` · 官网 3 款独立代码分支 + 新移植音游）

| 分支 | 对应玩法与说明 |
| --- | --- |
| [`game/pvz-widescreen-1280x452`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/game/pvz-widescreen-1280x452) | **植物大战僵尸（`pvz`）**：独立 `1280×452` 宽屏原生固件、双缓冲显示与高速 USB CDC 素材同步。 |
| [`game/fruit-ninja-widescreen-1280x452`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/game/fruit-ninja-widescreen-1280x452) | **水果忍者（`fruit-ninja`）**：已移除其他游戏源码与素材，独立 `1280×452` 宽屏触控切水果固件（`fn_bg/fn_spr/fn_bgm` 与双向 OTA）。 |
| [`game/angry-birds-widescreen-1280x452`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/game/angry-birds-widescreen-1280x452) | **愤怒的小鸟（`angry-birds`）**：已移除其他游戏源码与素材，独立 `1280×452` 宽屏物理弹弓固件（`ab_bg/ab_spr/ab_bgm` 与双向 OTA）。 |
| [`game/chroma-impact-rhythm-1280x452-port`](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/game/chroma-impact-rhythm-1280x452-port) | **《極彩夜行·重击》（`chroma-impact`）**：1.4.1 音游 `1280×452` 宽屏原生移植，含 5 点多点触控、IMA-ADPCM BGM/WAV 混音与宿主 SDL2 预览测试。 |

---

## 各分支默认构建目标

切换分支前先保存当前改动。切换后在根目录运行 `python -X utf8 build.py --check-sdk`，再用 `python -X utf8 build.py` 构建表中默认目标。完整镜像位于 `output/`，起始地址 `0x000000`。同一工作目录跨分支使用时，先核对产物文件名与本次构建时间。

| 分支 | 默认目标 | WL83 SDK | 完整镜像 |
| --- | --- | --- | --- |
| `main` | `hw_test` | 3.2.0 Beta | `AC7922AF_DevKit_HWTest_full.bin` |
| `ai/antigravity-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_AntigravityAssistant_full.bin` |
| `ai/codebuddy-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_CodeBuddyAssistant_full.bin` |
| `ai/codex-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_CodexAssistant_full.bin` |
| `display/scenic-weather-clock-everest` | `everest` | 3.1.9 | `AC7922AF_DevKit_Everest_full.bin` |
| `game/angry-birds-widescreen-1280x452` | `angry_birds` | 3.1.9 | `AC7922AF_DevKit_AngryBirds_full.bin` |
| `game/chroma-impact-rhythm-1280x452-port` | `chroma_impact` | 3.1.9 | `AC7922AF_DevKit_ChromaImpact_full.bin` |
| `game/fruit-ninja-widescreen-1280x452` | `fruit_ninja` | 3.1.9 | `AC7922AF_DevKit_FruitNinja_full.bin` |
| `game/pvz-widescreen-1280x452` | `pvz` | 3.1.9 | `AC7922AF_DevKit_PvZ_full.bin` |
| `interactive/angry-cat-desk-companion` | `angry_cat` | 3.2.0 Beta | `AC7922AF_DevKit_AngryCat_full.bin` |
| `interactive/cyber-aquarium-3d-dual-tank` | `aquarium` | 3.1.9 | `AC7922AF_DevKit_Aquarium_full.bin` |
| `productivity/mac-wireless-extended-display` | `mac_display` | 3.2.0 Beta | `AC7922AF_DevKit_MacDisplay_full.bin` |
| `productivity/pixel-deck-music-and-monitor` | `pixel_deck` | 3.1.9 | `AC7922AF_DevKit_PixelDeck_full.bin` |

## BSP 快速开始

仓库包含杰理 **WL83 SDK V3.2.0 Beta**（`39b494862`）和 Windows PI32 工具链。准备好 Git、Python 3 和一根支持数据传输的 USB-C 线。只编译时无需接板。

### 1. 获取源码

```sh
git -c core.autocrlf=false clone https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit
```

这条克隆命令保留原始换行，避免 Windows 改变 SDK 校验清单。下面的命令都在仓库根目录运行。

### 2. 选择编译环境

**Mac 用户**　启动本机 Docker Desktop 或 OrbStack，直接在终端运行以下命令。首次运行会自动下载并校验杰理 Linux 工具链，后续复用本机镜像，无需 Windows 虚拟机。详见 [Mac 从零开始 · 图文教程](docs/macos-build-and-deploy.md)。

```sh
python3 build.py --target test
```

这条命令编译彩条示例。要体验 LVGL 硬件测试页，运行 `python3 build.py`。**不加 `--flash` 只编译，无需接板。**

![Mac 编译彩条触摸示例，生成完整固件](docs/images/mac-test.png)

**Windows 用户**　直接使用仓库内的 PI32 工具链。详见 [Windows 构建与排错](docs/windows-build.md)。

```powershell
python build.py --check-sdk
python build.py
```

两种环境使用相同的 SDK 和输出文件名。校验通过时会显示 `SDK 39b494862: 10622 files verified`。

| 目标 | 生成的完整镜像 |
| --- | --- |
| 默认 `hw_test` | `output/AC7922AF_DevKit_HWTest_full.bin` |
| `--target test` | `output/AC7922AF_DevKit_AXS15260D_v0.2_full.bin` |

### 3. 烧录并检查启动

> **写入将覆盖板上原有内容。** 只连接目标板，确认固件与板型、屏幕匹配，先备份重要数据。

- **macOS**　首次先按 [图文教程第 4～5 步](docs/macos-build-and-deploy.md) 安装 USB 服务、核对设备身份。之后用 `python3 build.py --target test --flash` 编译并写入彩条示例，或用 `python3 build.py --flash` 写入硬件测试页。Mac 原生工具负责备份、写入、回读、复位和串口采集。
- **Windows**　使用适配 WL83 的原厂下载工具。详见 [镜像选择与下载说明](docs/windows-build.md)。

## 第一次上电看什么

**硬件测试**启动后应看到横屏测试页。串口使用 `PB6 · 115200 8N1`，可查找 `[HW_TEST] AC7922AF 硬件产测与 Wi-Fi 热点扫描界面初始化`。

| 操作 | 预期现象 |
| --- | --- |
| 拖动亮度滑条，点「全屏纯色/坏点测试」 | 背光随滑条变化，点击屏幕可切换纯色 |
| 调整音量，点「提示音 1」或「提示音 2」 | 能听到提示音，改变音量后再次播放可听出差别 |
| 对着板载麦克风说话，轻轻倾斜开发板 | 频谱随声音变化，三轴读数和气泡随姿态变化 |
| 按下用户键，插卡后点「重测 TF 卡」 | 按键计数增加，能读出卡容量 |
| 点「立即重新扫描 Wi-Fi」 | 显示附近的 2.4 GHz 热点与信号强度。此项只验证扫描 |

**彩条示例**启动后应看到白框和彩条，串口输出 `[LCD] 首帧已扫描`。触摸屏幕时检查十字位置和 `[TP]` 坐标。若只看到 `FLASH_VERIFY_OK`，还需要复位并检查画面和串口。

## 二次开发与离线测试

- [硬件与引脚](docs/hardware.md) · [360° 外观动图](docs/devkit-360.gif)　查找屏幕时序、I²C 地址、两套示例的总线编号和驱动入口。
- [构建脚本](build.py) · [SDK 校验脚本](tools/sdk_integrity.py)　板级修改放在 `firmware/`，保留 `sdk/` 原始文件。构建前后都会校验 SDK。
- [macOS 命令速查](tools/macos/README.md)　查看设备、复位、采集日志和查找备份。

离线回归测试无需接板。在 Windows 使用下列命令，macOS 将 `python` 换成 `python3`：

```sh
# BSP 与工具链测试
python -X utf8 -m unittest discover -s tests -v

# 开放 SDK 测试
python -X utf8 -m unittest discover -s driver-sdk -p 'test*.py' -v
```

查看 [更新记录](CHANGELOG.md) 了解 SDK 版本、产测与主干整合变化。

## 许可

Copyright © 2026 Sila。项目原创部分适用[非商业使用许可](LICENSE)。分享源码或固件须附许可全文、保留原有声明并标明修改。此前按[木兰宽松许可证第 2 版](LICENSES/MulanPSL-2.0.txt)已取得的权利继续有效。

杰理 SDK 及其中的 LVGL、FreeType、lwIP、mbedTLS 等组件沿用各自的许可。PI32 编译工具链遵循原厂条款。随板提供的 macOS 预编译烧录与探针程序按原样分发，用于开发板烧录和调试。上述第三方组件与预编译程序均不在本项目非商业使用许可的覆盖范围内。
