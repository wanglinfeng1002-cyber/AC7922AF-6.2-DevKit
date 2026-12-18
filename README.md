**简体中文** | [English](README_EN.md)

# AC7922AF 6.2 寸开发板 · 《植物大战僵尸》宽屏原生固件（`pvz`）

本分支将《植物大战僵尸》原生移植到 AC7922AF 6.2 英寸触摸宽屏（`1280×452`），基于 WL83 DMA2D 双缓冲管线实现约 **58 FPS** 流畅渲染、触摸种植/收集阳光与原声音乐/音效输出。

## 玩法与特性

- **1280×452 宽屏原生引擎**（`firmware/codex_pet/pvz/`）：完整触控交互、植物种植、僵尸波次与双缓冲无撕裂渲染管线。
- **独立音效与 BGM**：通过板载 NS4150B 功放输出游戏 BGM 与交互音效。
- **TF 卡资源分离**：游戏背景（`bg.bin`）、精灵图集（`sprites.bin`）、音频（`bgm.bin`）与字体放置在 TF 卡 `pvz/` 目录，Flash 仅保留精简兜底字体。
- **桌面预览工程**：`tests/pvz_preview/` 可在 PC 上直接运行与调试游戏逻辑。

## 快速开始

### 1. 获取本分支源码

```sh
# GitHub
git -c core.autocrlf=false clone -b pvz --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee 镜像
# git -c core.autocrlf=false clone -b pvz --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. 编译固件

- **Windows（自带 PI32 工具链）**：
  ```powershell
  $env:MISANS_TTF = "C:\path\to\MiSans-Medium.ttf"
  python build.py --check-sdk
  python build.py --target pvz
  ```
- **macOS（Docker `jieli-ac792` Linux 工具链）**：
  ```bash
  export AC792_TOOLCHAIN_DIR=/path/to/jieli/linux-toolchain
  export AC792_JLTOOLS_DIR=/path/to/linux/jltools
  export MISANS_TTF=/path/to/MiSans-Medium.ttf
  bash tools/pvz/build_wl83_docker.sh
  ```

输出文件：
- 完整固件：`output/AC7922AF_DevKit_PvZ_full.bin`
- TF 卡资源：`output/pvz_sd/pvz/`（拷贝至 FAT32 TF 卡根目录 `pvz/`）

## 说明与联系

- 本分支为嵌入式移植学习与硬件演示项目，涉及的第三方游戏美术/音频素材版权归原作者所有。
- 联系作者：**SILA** — [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)
