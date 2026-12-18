**简体中文** | [English](README_EN.md)

# AC7922AF 6.2 寸开发板 · 3D 赛博鱼缸（`cyber-aquarium`）

本分支为 AC7922AF 6.2 英寸触摸宽屏（`1280×452`）提供独立的 **3D 赛博鱼缸** 固件与离线桌面预览工程，支持多物种游动动画、多套水景主题、角色互动、双屏联机以及 TF 卡素材同步。

## 玩法与特性

- **宽屏 2.5D / 3D 水族景观**（`firmware/codex_pet/aquarium/`）：支持多种场景主题（日景/夕阳/夜景/亚马逊等）、2.5D 鱼群、底栖生物、鲨鱼、潜水员及美人鱼舞蹈动画。
- **触摸互动与音效**：支持喂食、调光、切换物种与水景菜单，搭配板载 NS4150B 音频输出。
- **双屏联机与 TF 卡素材分离**：全部高清场景与生物素材存放在 TF 卡 `aquarium/` 目录，Flash 内仅保留兜底字体；内置 `tools/sync_aquarium_sd.py` 支持通过 USB 同步 TF 素材。
- **PC 预览与回归测试**：`tests/aquarium_preview/` 可在电脑端直接渲染鱼缸画面并做离线回归测试。

## 快速开始

### 1. 获取本分支源码

```sh
# GitHub
git -c core.autocrlf=false clone -b cyber-aquarium --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee 镜像
# git -c core.autocrlf=false clone -b cyber-aquarium --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. 准备字体并编译固件（Windows）

准备一份原版小米 **MiSans-Medium.ttf**，通过环境变量 `MISANS_TTF` 指定其路径后运行构建：

```powershell
$env:MISANS_TTF = "C:\path\to\MiSans-Medium.ttf"
python build.py --check-sdk
python build.py --target aquarium
```

输出文件：
- 完整固件：`output/AC7922AF_DevKit_Aquarium_full.bin`
- TF 卡素材目录：`output/aquarium_sd/aquarium/`（拷贝至 FAT32 TF 卡根目录的 `aquarium/`，或运行 `python tools/sync_aquarium_sd.py` 同步）

## 联系作者

交流主板适配和使用问题，可通过邮箱联系 **SILA**：[wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)。
