# Mac 扩展副屏 · AC7922AF

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者)　 / 　全部分支 · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main)

**6.2″　·　1280 × 452　·　`productivity/mac-wireless-extended-display`**

把播放器或监控窗口拖到这块小屏上。可通过 USB 或 Wi-Fi 传输画面，并将触摸操作传回 Mac。

![Mac 扩展副屏 屏幕预览](docs/images/mac-wireless.webp)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。

当前分支为 `productivity/mac-wireless-extended-display`，默认目标为 `mac_display`。对应 1280×452 横屏，沿用 WL83 SDK 3.2.0 Beta。[全部分支与 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [变更记录](CHANGELOG.md)

## Windows 构建

使用 Git、Python 3.10 或更高版本及随仓库提供的 PI32 工具链。在本分支根目录执行以下命令。

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target mac_display
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

省略 `--target` 也会构建 `mac_display`。完整镜像为 `output/AC7922AF_DevKit_MacDisplay_full.bin`，烧录地址 `0x000000`。默认只编译。最小彩条与触摸测试另用 `--target test`。

写入前备份，核对配对身份、同一 USB Hub 和唯一下载口。重启后按本次版本、首帧和至少 30 秒的运行日志验收。

## 使用与验证

副屏提供 USB 和 Wi-Fi 两种传输。通过 Wi-Fi 连接时，在 `WIFI SETUP` 选择 2.4 GHz 网络，输入密码并点 `CONNECT`。按 [双模副屏说明](docs/mac-display.md) 配置电脑端。验收分别检查连接、图像更新、方向和触摸回传。

## 板级测试与硬件资料

![AC7922AF 6.2 英寸触摸屏开发板，彩条与触点示意图](docs/devkit-banner.png)

**[Windows 编译](docs/windows-build.md) · [macOS 烧录](docs/macos-build-and-deploy.md) · [硬件与引脚](docs/hardware.md)**

这套板级支持包适用于 **6.2 英寸 AXS15260D 触摸屏开发板**。检查整板外设选 `hw_test`，只调试显示和触摸选彩条示例。

| 目标与源码 | 烧录后能看到什么 |
| --- | --- |
| **[硬件测试](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c)** `hw_test` | LVGL 横屏界面，可调亮度和音量、扫描 Wi-Fi、查看频谱和倾角 |
| **[彩条示例](firmware/app_main.c)** `test` | 八色彩条、白色边框和跟随触点的十字，效果见本节示意图 |

## 板级测试快速开始

仓库包含杰理 **WL83 SDK V3.2.0 Beta**（`39b494862`）和 Windows PI32 工具链。准备好 Git、Python 3 和一根支持数据传输的 USB-C 线。只编译时无需接板。

### 1. 获取源码

```sh
git -c core.autocrlf=false clone --branch productivity/mac-wireless-extended-display https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit
```

这条克隆命令保留原始换行，避免 Windows 改变 SDK 校验清单。下面的命令都在仓库根目录运行。

### 2. 在 Windows 编译

```powershell
python build.py --check-sdk
python build.py --target hw_test
```

校验成功会显示 `SDK 39b494862: 10622 files verified`。上述产测命令生成 `output/AC7922AF_DevKit_HWTest_full.bin`。如需彩条示例，改用 `python build.py --target test`。

**编译只生成文件，不会写入开发板。** 只有 Mac 时，可在 Windows 虚拟机编译，再将镜像复制到 Mac。详见 [Windows 构建与排错](docs/windows-build.md)。

### 3. 烧录并检查启动

- **macOS**　按 [首次部署指南](docs/macos-build-and-deploy.md) 安装 USB 服务、核对板卡，再使用板载 CH32 自动烧录。支持 Apple Silicon 和 Intel。
- **Windows**　使用适配 WL83 的原厂下载工具。仓库没有集成 Windows 一键烧录脚本，详见 [镜像选择与下载说明](docs/windows-build.md)。

> **写入前**　只连接目标板，确认固件来自本工程并与屏幕型号匹配。烧录可能覆盖板上原有数据，请先备份。

## 产测固件第一次上电看什么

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

## 许可

Copyright © 2026 Sila。项目原创部分适用[非商业使用许可](LICENSE)。分享源码或固件须附许可全文、保留原有声明并标明修改。此前按[木兰宽松许可证第 2 版](LICENSES/MulanPSL-2.0.txt)已取得的权利继续有效。

杰理 SDK 及其中的 LVGL、FreeType、lwIP、mbedTLS 等组件沿用各自的许可。PI32 编译工具链遵循原厂条款。随板提供的 macOS 预编译烧录与探针程序按原样分发，用于开发板烧录和调试。上述第三方组件与预编译程序均不在本项目非商业使用许可的覆盖范围内。

## 联系作者

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [微信二维码](docs/images/sila-wechat.jpg) · [官网与下载](https://frenix.cn/products/chipmoe-62/plays/)

反馈问题时，请附上分支名、固件版本和复现步骤。

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA 微信二维码">](docs/images/sila-wechat.jpg)
