![AC7922AF 6.2 英寸触摸屏开发板](docs/devkit-banner.png)

**简体中文** | [English](README_EN.md) · [详细技术架构](docs/mac-display.md) · [Windows 编译](docs/windows-build.md) · [硬件与引脚](docs/hardware.md)

# AC7922AF 6.2 寸开发板 · Mac USB / Wi-Fi 双模副屏（`mac-display`）

本分支基于轻量 BSP（WL83 SDK V3.2.0 Beta），在 AC7922AF 6.2 英寸宽屏（`1280×452` 横屏 / 物理 `452×1280`）上实现了 **USB 2.0 High-Speed + 2.4 GHz Wi-Fi 局域网双模原生 macOS 扩展副屏 + 触摸回传**。

## 核心特性

- **双模高速传输（共用 `SMDP v1` 协议）**：
  - **USB 2.0 HS 复合设备**（`VID:0x3654` / `PID:0x4D44`）：CDC 串口（查询、Wi-Fi 配网、免按键自动进下载）+ Vendor Bulk 视频与触摸通道；
  - **2.4 GHz Wi-Fi 局域网无线副屏**：开机触摸屏可视化扫描/QWERTY 键盘配网，UDP `45200` 自动发现 + TCP `45201` 低延迟双向流，支持 `wifi_get_cqi()` 闭环自适应发射功率寻优（`2..6` 档按 SSID 记忆）。
- **低延迟混合渲染管线（`firmware/mac_display/`）**：
  - 小区域变化走无损 `RGB565` 脏矩形批量直写（最多 8 块合并）；
  - 全屏/高动态画面走 `libturbojpeg` Baseline YUV420 + WL83 硬件 JPEG 解码 + DMA2D 双缓冲 VSYNC 零撕裂刷新。
- **macOS 原生副屏引擎（`tools/mac_display/`）**：
  - Swift + Objective-C `MacDisplayBridge`，使用 `CGVirtualDisplay` 创建系统原生扩展显示器、`ScreenCaptureKit` 60 FPS 抓帧；
  - 支持 `0° / 90° / 180° / 270°` 四向旋转自动适配，AXS15260 触摸实时映射为全局 `CGEvent` 点击与拖拽。

## 快速开始

### 1. 获取本分支源码

```sh
# GitHub
git -c core.autocrlf=false clone -b mac-display --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee 镜像
# git -c core.autocrlf=false clone -b mac-display --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. 编译固件

- **Windows（自带 PI32 工具链）**：
  ```powershell
  python build.py --check-sdk
  python build.py --target mac_display
  ```
- **macOS（Docker `jieli-ac792` Linux 工具链）**：
  ```bash
  export AC792_TOOLCHAIN_DIR=/path/to/jieli/linux-toolchain
  export AC792_ISD_DOWNLOAD=/path/to/linux/isd_download
  bash tools/mac_display/build_firmware_mac.sh
  ```

输出固件：`output/AC7922AF_DevKit_MacDisplay_full.bin`。如需最小彩条/硬件产测目标，可分别指定 `--target test` 或 `--target hw_test`。

### 3. 编译 macOS 副屏桥接程序

```bash
bash tools/mac_display/build_bridge.sh
```

完整协议细节、Wi-Fi 配网指令、回归测试及离线烧录包说明请查阅 [docs/mac-display.md](docs/mac-display.md)。

## 许可与联系

- 许可：原创代码与文档采用 [MulanPSL-2.0](LICENSE)，杰理 SDK 及第三方组件遵循各自条款。
- 联系作者：**SILA** — [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)
