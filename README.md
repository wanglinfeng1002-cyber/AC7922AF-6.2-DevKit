![AC7922AF 6.2 英寸触摸屏开发板](docs/devkit-banner.png)

**简体中文** | [English](README_EN.md) · [Windows 同步助手](tools/angry_cat_host/README.md) · [Windows 编译](docs/windows-build.md) · [硬件与引脚](docs/hardware.md)

# AC7922AF 6.2 寸开发板 · 黑猫工位桌宠副屏（`angry-cat-desk`）

本分支基于轻量 BSP（WL83 SDK V3.2.0 Beta），在 AC7922AF 6.2 英寸触摸宽屏（`1280×452`）上实现 **五角色黑猫工位交互副屏** 与配套的 **极简 Windows USB 弹窗上位机**。

## 玩法与特性

- **五角色切换与触摸互动**：直接在 6.2 寸副屏上切换 5 套工位宠物角色、3 套紧凑键盘配色并进行触摸互动，所有配置保存在板端。
- **键鼠同步打字动画**：Windows 上位机通过 Win32 Raw Input 监听物理键位与鼠标动作（不转换、不记录输入文本），经 USB CDC（`VID_303A&PID_4001`，`CAT 4` 协议）实时驱动屏幕上的角色拍键盘/互动动画。
- **自动校时与静音托盘**：上位机每 30 秒自动校时，单实例弹窗设计，关闭自动收纳到系统托盘，支持 `--sync` 参数随登录静默启动。
- **保留基础产测目标**：本分支同时保留 `hw_test`（硬件产测）与 `test`（彩条触摸）目标。

## 快速开始

### 1. 获取本分支源码

```sh
# GitHub
git -c core.autocrlf=false clone -b angry-cat-desk --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee 镜像
# git -c core.autocrlf=false clone -b angry-cat-desk --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. 编译固件

```powershell
python build.py --check-sdk
python build.py --target angry_cat
```

默认输出完整固件：`output/AC7922AF_DevKit_AngryCat_full.bin`。

### 3. 编译并运行 Windows 上位机

```powershell
dotnet build tools/angry_cat_host/AngryCatHost.csproj -c Release
.\tools\angry_cat_host\bin\Release\net8.0-windows\AngryCatHost.exe
```

主机预览工程位于 `tests/angry_cat_preview/`，更多细节见 [tools/angry_cat_host/README.md](tools/angry_cat_host/README.md)。

## 许可与联系

- 许可：原创代码与文档采用 [MulanPSL-2.0](LICENSE)，杰理 SDK 及第三方组件遵循各自条款。
- 联系作者：**SILA** — [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)
