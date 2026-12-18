![AC7922AF 6.2 英寸触摸屏开发板，彩条与触点示意图](docs/devkit-banner.png)

**简体中文** | [English](README_EN.md) · [Mac 编译与烧录 · 图文教程](docs/macos-build-and-deploy.md) · [Windows 编译](docs/windows-build.md) · [硬件与引脚](docs/hardware.md)

# AC7922AF 开发板 BSP

这套板级支持包适用于 **6.2 英寸 AXS15260D 触摸屏开发板**。检查整板外设选默认固件，只调试显示和触摸选彩条示例。

| 目标与源码 | 烧录后能看到什么 |
| --- | --- |
| **[硬件测试](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c)** `hw_test` | LVGL 横屏界面，可调亮度和音量、扫描 Wi-Fi、查看频谱和倾角 |
| **[彩条示例](firmware/app_main.c)** `test` | 八色彩条、白色边框和跟随触点的十字，效果见页首示意图 |

## 快速开始

仓库包含杰理 **WL83 SDK V3.2.0 Beta**（`39b494862`）和 Windows PI32 工具链。准备好 Git、Python 3 和一根支持数据传输的 USB-C 线。只编译时无需接板。

### 1. 获取源码

```sh
# GitHub
git -c core.autocrlf=false clone https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee 镜像
# git -c core.autocrlf=false clone https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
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

## 二次开发

- [硬件与引脚](docs/hardware.md) · [360° 外观动图](docs/devkit-360.gif)　查找屏幕时序、I²C 地址、两套示例的总线编号和驱动入口。
- [构建脚本](build.py) · [SDK 校验脚本](tools/sdk_integrity.py)　板级修改放在 `firmware/`，保留 `sdk/` 原始文件。构建前后都会校验 SDK。
- [macOS 命令速查](tools/macos/README.md)　查看设备、复位、采集日志和查找备份。

离线回归测试无需接板。在 Windows 使用下列命令，macOS 将 `python` 换成 `python3`。

```sh
python -X utf8 -m unittest discover -s tests -v
```

查看 [更新记录](CHANGELOG.md) 了解 SDK 版本和产测功能的变化。

## 其他玩法与分支

每个分支对应一种独立玩法，已剥离无关模块，按需检出对应分支即可构建：

| 玩法 | 分支 | 简介 | 浏览 |
| --- | --- | --- | --- |
| Mac 双模副屏 | `mac-display` | USB 2.0 HS + 2.4 GHz Wi-Fi 原生 macOS 扩展副屏、四向旋转与触摸回传 | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/mac-display) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/mac-display) |
| 黑猫工位桌宠 | `angry-cat-desk` | 五角色互动桌宠副屏 + 极简 Windows Raw Input 键鼠同步弹窗上位机 | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/angry-cat-desk) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/angry-cat-desk) |
| Codex 宠物终端 | `codex-pet` | USB CDC+MSC 复合设备，实时展示电脑端 AI 会话消息、额度与动态宠物 | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/codex-pet) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/codex-pet) |
| 3D 赛博鱼缸 | `cyber-aquarium` | 宽屏 2.5D/3D 水族景观、多物种与角色动画、双屏联机与 TF 素材同步 | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/cyber-aquarium) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/cyber-aquarium) |
| 植物大战僵尸 | `pvz` | 《植物大战僵尸》1280×452 宽屏 58 FPS 双缓冲原生触控移植固件 | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/pvz) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/pvz) |
| 極彩夜行·重击 | `chroma-impact` | 《極彩夜行·重击》1.4.1 宽屏原生移植与多点触控动作固件 | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/chroma-impact) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/chroma-impact) |

## 许可

Copyright © 2026 Sila。原创板级配置、硬件测试代码、构建与测试脚本及文档采用 [木兰宽松许可证，第 2 版（MulanPSL-2.0）](LICENSE)。

杰理 SDK 及其中的 LVGL、FreeType、lwIP、mbedTLS 等组件沿用各自的许可。PI32 编译工具链遵循原厂条款。随板提供的 macOS 预编译烧录与探针程序按原样分发，用于开发板烧录和调试。上述第三方组件与预编译程序均不在本仓库木兰许可的覆盖范围内。

## 联系作者

交流主板适配和使用问题，可通过邮箱联系 **SILA**：[wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)。
