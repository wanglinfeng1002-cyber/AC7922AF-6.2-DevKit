# AC7922AF 6.2 英寸触摸屏开发板

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者) · [快速开始](#bsp-快速开始)

**6.2″　·　1280 × 452　·　`main`**　·　[拓竹 P2S 打印机监控](https://frenix.cn/plays/#bambu)

先用 `hw_test` 检查整板外设，或用 `test` 检查显示和触摸。下图为彩条触摸示意。

![彩条与触摸十字示意图](docs/devkit-banner.png)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Mac 编译与烧录](docs/macos-build-and-deploy.md) · [Windows 编译](docs/windows-build.md) · [硬件与引脚](docs/hardware.md)

按系统安装一次电脑端助手，切换玩法无需重装。烧录工具只负责固件与资源。Windows 用户可通过 [驱动 SDK](driver-sdk/README.md) 把第三方 AI 的工作状态发到下方三款助手界面。

## 全部分支与玩法导航

下表收录 11 个公开应用分支和 1 款官网固件。点击对应入口查看源码说明或烧录固件。预览使用示例数据。

| 屏幕预览 | 玩法与入口 |
| --- | --- |
| ![拓竹 P2S 打印进度与螺旋花瓶模型](docs/images/bambu-p2s.jpg) | **拓竹打印机监控 · P2S · V34**<br>在 Cover Desk 上查看当前层数、剩余时间和 AMS 耗材余量。点开局域网实况看喷嘴，也能旋转预览打印机 U 盘中兼容的 3MF 模型。<br>[官网演示与 USB 烧录](https://frenix.cn/plays/#bambu) · 登录后烧录，暂未开放源码 |
| ![Codex 助手](docs/images/codex.webp) | **Codex 助手**<br>把会话放在副屏上，抬眼就能看到正在执行的工具、Token 消耗和剩余额度。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/ai/codex-assistant) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/ai/codex-assistant)<br>Codex 5.18 TF 卡素材包（ZIP，75 MB） · [Gitee 下载](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [GitHub 下载](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [安装说明](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/tag/codex-assets-5.18) |
| ![Antigravity 助手](docs/images/antigravity.webp) | **Antigravity 助手**<br>同屏对照 Gemini 的五小时和每周额度，下方按项目列出最近的任务。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/ai/antigravity-assistant) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/ai/antigravity-assistant) |
| ![CodeBuddy 助手](docs/images/codebuddy.webp) | **CodeBuddy 助手**<br>查看 WorkBuddy 或 CodeBuddy IDE 的当前模型、上下文用量和消息。图中是混元会话。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/ai/codebuddy-assistant) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/ai/codebuddy-assistant) |
| ![全景天气时钟](docs/images/scenic.webp) | **全景天气时钟**<br>时间和天气叠在风景上。轻轻倾斜屏幕，前景、远景和云层会错开移动。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/display/scenic-weather-clock-everest) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/display/scenic-weather-clock-everest) |
| ![3D 鱼缸](docs/images/cyber.webp) | **3D 鱼缸**<br>单屏可以投喂，双屏可以联动。图中是七组场景之一，鱼群在荷叶下游动。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/interactive/cyber-aquarium-3d-dual-tank) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/interactive/cyber-aquarium-3d-dual-tank) |
| ![暴躁猫猫](docs/images/angry-cat.png) | **暴躁猫猫**<br>在五个角色间切换，看桌宠跟着键盘和鼠标做动作。轻点喇叭可静音，长按可换音效。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/interactive/angry-cat-desk-companion) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/interactive/angry-cat-desk-companion) |
| ![Mac 扩展副屏](docs/images/mac-wireless.webp) | **Mac 扩展副屏**<br>把播放器或监控窗口拖到这块小屏上。可通过 USB 或 Wi-Fi 传输画面，并将触摸操作传回 Mac。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/productivity/mac-wireless-extended-display) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/productivity/mac-wireless-extended-display) |
| ![Pixel Deck 像素音乐与监控](docs/images/pixel.webp) | **Pixel Deck 像素音乐与监控**<br>唱片、歌词和频谱跟着音乐变化。连接电脑端驱动后还可查看电脑状态。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/productivity/pixel-deck-music-and-monitor) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/productivity/pixel-deck-music-and-monitor) |
| ![植物大战僵尸](docs/images/pvz.webp) | **植物大战僵尸**<br>上方选卡片，下方点草坪种植。宽屏同时显示整条防线和右侧来敌。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/game/pvz-widescreen-1280x452) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/game/pvz-widescreen-1280x452) |
| ![水果忍者](docs/images/fruit.webp) | **水果忍者**<br>沿水果划过屏幕，观察刀光、切面和连击得分。倒计时位于正上方。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/game/fruit-ninja-widescreen-1280x452) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/game/fruit-ninja-widescreen-1280x452) |
| ![愤怒的小鸟](docs/images/angry-birds.webp) | **愤怒的小鸟**<br>向后拖动弹弓，调整角度后松手。左侧起点和右侧目标同时在画面中。<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/game/angry-birds-widescreen-1280x452) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/game/angry-birds-widescreen-1280x452) |

## 各分支默认构建目标

切换分支前先保存改动。除 Pixel Deck 外，可在对应分支根目录运行 `python -X utf8 build.py --check-sdk`，再用 `python -X utf8 build.py` 构建默认目标。完整镜像位于 `output/`，起始地址 `0x000000`。写入前核对文件名和构建时间。

| 分支 | 默认目标 | WL83 SDK | 完整镜像 |
| --- | --- | --- | --- |
| `main` | `hw_test` | 3.2.0 Beta | `AC7922AF_DevKit_HWTest_full.bin` |
| `ai/antigravity-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_AntigravityAssistant_full.bin` |
| `ai/codebuddy-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_CodeBuddyAssistant_full.bin` |
| `ai/codex-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_CodexAssistant_full.bin` |
| `display/scenic-weather-clock-everest` | `everest` | 3.1.9 | `AC7922AF_DevKit_Everest_full.bin` |
| `game/angry-birds-widescreen-1280x452` | `angry_birds` | 3.1.9 | `AC7922AF_DevKit_AngryBirds_full.bin` |
| `game/fruit-ninja-widescreen-1280x452` | `fruit_ninja` | 3.1.9 | `AC7922AF_DevKit_FruitNinja_full.bin` |
| `game/pvz-widescreen-1280x452` | `pvz` | 3.1.9 | `AC7922AF_DevKit_PvZ_full.bin` |
| `interactive/angry-cat-desk-companion` | `angry_cat` | 3.2.0 Beta | `AC7922AF_DevKit_AngryCat_full.bin` |
| `interactive/cyber-aquarium-3d-dual-tank` | `aquarium` | 3.1.9 | `AC7922AF_DevKit_Aquarium_full.bin` |
| `productivity/mac-wireless-extended-display` | `mac_display` | 3.2.0 Beta | `AC7922AF_DevKit_MacDisplay_full.bin` |
| `productivity/pixel-deck-music-and-monitor` | 仅模块源码 | — | [官网完整固件](https://frenix.cn/products/chipmoe-62/plays/) |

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

## 联系作者

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [微信二维码](docs/images/sila-wechat.jpg) · [官网与下载](https://frenix.cn/products/chipmoe-62/plays/)

反馈问题时，请附上分支名、固件版本和复现步骤。

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA 微信二维码">](docs/images/sila-wechat.jpg)
