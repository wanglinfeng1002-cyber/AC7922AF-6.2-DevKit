# Mac USB / Wi-Fi 双模无线副屏方案（`mac_display`）

本分支（`mac-display`）在 AC7922AF 6.2 英寸 DevKit（`1280×452` 横屏 / 物理 `452×1280`）上实现了 **USB 2.0 High-Speed + 2.4GHz Wi-Fi 局域网双模原生 macOS 扩展副屏 + 触摸回传**，并与本机 AI 助手上位机（`~/.codex_pet_host/macos/codex_host_ui.py`）集成在同一界面中。

## 架构概览

- **双模传输（USB 2.0 HS 480 Mbps + 2.4GHz Wi-Fi LAN，无缝共用 `SMDP v1` 协议）**
  - **USB 复合设备（VID `0x3654` · PID `0x4D44`）**：
    - Interface 0/1：CDC ACM（EP2 512B），支持 `MACDISPLAY?`、`WIFI?`、`WIFI_SET <ssid>\t<pwd>`、`WIFI_CLEAR` 查询/配网与 `1200 bps` / `JL_AUTO_BOOT` / EP0 免按键自动进下载。
    - Interface 2：Vendor Bulk（EP1 512B，`0xFF/0x4D/0x01`），专跑 `SMDP v1` 高速视频流与 16 字节触摸/按键/帧回执事件。
  - **2.4GHz Wi-Fi 局域网无线副屏（强制无线主通道）**：
    - **开机触摸屏 Wi-Fi 扫描配网弹窗**（`mac_display_wifi_ui.{h,c}`）：开机自动弹出 `WIFI SETUP` 2.4GHz 扫描列表（2 列大卡片、信号格/信道/加密/RSSI、翻页与重扫），点击热点弹出全尺寸触控 QWERTY 键盘（完整 ASCII 大小写/数字/符号/显示密码/退格），点击 `CONNECT` 写入 Flash VM 并自动重启射频周期完成干净关联；Mac 连入即自动关闭弹窗进入副屏，待机页及 `PD0` 按键可随时重开。
    - **UDP `45200` 局域网自动发现 + TCP `45201` 低延迟双向流**：启用 `TCP_NODELAY`，复用与 USB 一致的 `SMDP v1` 硬件 JPEG + 批量 RGB565 脏矩形管线与 16 字节触摸事件回传；Mac 端 Wi-Fi 模式收紧 `SO_SNDBUF = 48 KB` 并启用 2 帧在途 ACK 流控与高动态自动降画质（`68`），消除无线缓冲膨胀。
    - **跨场景闭环自适应功率寻优**（`mac_display_pwr_tuner.{h,c}`）：结合 WL83 驱动原生 `wifi_get_cqi()` 与 TCP 卡顿反馈在 `2..6` 档间定向爬山寻优（近距自动下探避开 PA 饱和，中远距自动上探消除重传），按 SSID 持久化最优档位至 Flash VM v2；同时保留 `CONFIG_WPA3_SUPPORT=0`、`RFIinitUseTrimValue=0`、`RxReorderEnable=0`、`IINDPM >= 1500 mA`、RF 校准先于背光升压以及 `RtmpMlmeTask(20) > tcpip_thread/wl_rx_irq_thread(19) > tasklet(16) > md_wifi_srv(15) > md_service(14)` 原厂优先级序。
    - 保留 USB CDC 串口（`MACDISPLAY?`、`WIFI?`、`WIFI_SET`、`WIFI_CLEAR`、`WIFI_PWR auto|0..6`）与免按键下载口。
- **渲染管线（`firmware/mac_display/`）**
  - 主机端按面板物理方向预旋转为 `452×1280` 并做像素差异检测：
    - 小区域变化（光标、打字、局部 UI）走无损 `RGB565` 脏矩形直写，主机按 32×32 像素分块，最多合并为 8 个矩形，板端按上次变化区域同步前后缓冲。全屏更新后首次局部刷新使用 DMA2D 整帧同步；
    - 大区域/全屏变化按 16px MCU 对齐走 `libturbojpeg` Baseline YUV420 JPEG，固件端调用 WL83 硬件 JPEG 解码 + UYVY 交织 + DMA2D `YUV422_BT601 → RGB565` 双缓冲 VSYNC 零撕裂刷新。
  - 所有缓存同步严格 32B 对齐调用 `DcuFlushRegion` / `DcuFlushinvRegion`（禁用 `DcuInvalidRegion`）。
- **macOS 原生引擎（`tools/mac_display/`）**
  - `MacDisplayBridge`（Swift + Objective-C + `libusb-1.0` + `libturbojpeg`）：使用 `CGVirtualDisplay` 创建系统原生扩展显示器（自动解除镜像并支持在「系统设置 → 显示器 → 排列…」中自由拖拽持久化），`ScreenCaptureKit` 60 FPS 抓帧，空闲 2 秒 `PING` 保活防止静态桌面退回待机。
  - **全四向旋转（`0° / 90° / 180° / 270°`）**：监听 macOS「系统设置 → 显示器 → 旋转」变化并自动在 `1280×452` 横屏与 `452×1280` 竖屏间切换，AXS15260 触摸坐标实时四向映射到全局 `CGEvent` 左键点击/拖拽。
  - 检测到 USB 拔出时自动销毁虚拟显示器，窗口安全回到主屏。

## 传输与恢复

主机发送配置后等待有效的 HELLO。HELLO.x 的 bit 0 表示支持批量 RGB565（`SMDP_CAP_BATCH_RGB565`），bit 1 表示支持 Wi-Fi 无线副屏与配网（`SMDP_CAP_WIFI`），旧固件返回零时沿用单矩形模式。批量传输只在最后一包设置 COMMIT。每次 VSYNC 成功换帧后，固件才发送 ACK。解码或换帧失败、待机收到 PING 时，固件发送 RESYNC（0x05），新主机从最近的采集画面补发完整帧。

`MacDisplayBridge` 支持 `--transport wifi|auto|usb`（默认 `wifi` 强制纯无线模式，自动经 UDP 45200 发现并连接 TCP 45201）和 `--host <IP>` 直连，以及 `--set-wifi-ssid` / `--set-wifi-password` 一键配网。主机状态中 `encode_ms` 包含像素旋转、差异计算和编码，`send_ms` 表示 USB/TCP 发送耗时。为兼容旧界面保留 `device_decode_ms`，该值包含最后一包的板端处理及等待换帧时间。选择特定序列号后，即使暂时离线也保留选择，切换目标要重新启动副屏。

## 构建与使用

### 1. 编译固件

- Windows（PI32 工具链）：

```powershell
python build.py --target mac_display
```

- macOS（Docker `jieli-ac792` Linux 工具链）：

```bash
bash tools/mac_display/build_firmware_mac.sh
```

输出镜像：`output/AC7922AF_DevKit_MacDisplay_full.bin`。

### 2. 编译/更新 macOS 副屏引擎

默认使用 Homebrew 的 libusb 和 jpeg-turbo。若本机的库要求高于 macOS 13 的系统版本，可先运行 `bash tools/mac_display/build_compat_deps.sh`。脚本需要 Xcode、CMake 和网络，下载并校验固定版本源码，在本项目的 `.build/compat13` 编译本地静态库。清理该目录后需要重新生成。分发静态链接版本前须核查第三方许可证和重新链接要求。

仅构建和运行主机回归测试时，在仓库根目录执行

```bash
swift build --package-path tools/mac_display -c release
python3 -B -m unittest discover -s tests -v
```

需要更新已安装的引擎时执行

```bash
bash tools/mac_display/build_bridge.sh
```

会自动编译 Release 二进制并安装到 `~/.codex_pet_host/bin/MacDisplayBridge`。

### 3. 启动统一上位机（AI 助手 + Mac 副屏）

双击 `tools/mac_display/启动上位机.command`，在「Mac 副屏 (USB/Wi-Fi)」标签页中：
1. **无线配网（首次）**：插 USB 线，填写 2.4GHz Wi-Fi 名称（可点「读本机Wi-Fi」）与密码，点击「写入开发板」，待屏幕状态显示 `WIFI 192.168.x.x`。
2. **双模运行**：连接模式默认「自动 (USB优先 → Wi-Fi)」，拔掉 USB 仅供电即可自动无线连接；也可手动切为「仅 Wi-Fi (无线)」或填写指定 IP。
3. **显示与触摸**：自由调节亮度、`0° / 90° / 180° / 270°` 旋转角度、扩展排列位置、帧率、画质与触摸开关。首次使用需在「系统设置 → 隐私与安全性」中授予「录屏与系统录音」与「辅助功能」（用于触摸回传点击）权限。

### 4. 编译 Windows 单文件离线烧录包（`MacDisplayFlasher.exe`）

`tools/mac_display_flasher/` 同步了远端仓库的单文件离线烧录包机制：

- **单文件打包原理**（同步自 `origin/cover-desk` 的 `tools/workspace_flasher/`）：使用 `.NET 8 WPF`（`PublishSingleFile=true`、`SelfContained=true`、`win-x64`、`EnableCompressionInSingleFile=true`）编译独立基础程序，再将无压缩（`ZIP_STORED`）的 `payload.zip` 与 24 字节尾标 `[offset:u64][length:u64]["MDFL1PK!"]` 追加到 `.exe` 末尾；运行时直接通过 `ReadOnlySubStream` O(1) 随机读取，无需解压临时大文件。
- **纯 C# WL83 直通安全烧录**（同步自 `origin/cover-desk` 的 `tools/cover_desk_flasher/`）：内置 `Wl83Flasher.cs` + `BootDisk.cs` + `UsbProbe.cs` 与固定 SHA-256 的 `wl83loader.bin`，经 Windows SCSI SPTD 直接烧录完整 `.bin`（兼容 `VID_3654&PID_4D44` 发送 `JL_AUTO_BOOT` 自动进 Boot、可选内嵌 `autoflash_cli.exe` 同 Hub `#USB(1)/#USB(2)` 切换、以及直连 `WL83UBOOT1.00`），强制执行 16 MiB 写前备份落盘校验、差异扇区写入、全片逐字节回读校验（`FLASH_VERIFY_OK`）后软重启。

**Windows（需安装 .NET 8 SDK）一键编译单文件 EXE：**

```powershell
python tools/mac_display_flasher/build_offline_package.py --version 1.0.0
```

如需同时内嵌板载 CH32 AutoFlash 自动进 Boot 桥接程序，可先用 `build_bridge.py` 编译 `autoflash_cli.exe` 并传入 `--autoflash-cli <路径>`。输出位于 `output/MacDisplay-Offline-Flasher-<version>/MacDisplayFlasher.exe`（自动执行 `--self-test` 并生成 `SHA256.txt` 与 `使用说明.txt`）。

**macOS / Linux 跨平台验证或秒级重打包：**

```bash
# 仅生成并校验 payload.zip + manifest.json（无需 dotnet）
python3 tools/mac_display_flasher/build_offline_package.py --payload-only --version 1.0.0

# 已有 Windows 预编译裸壳时，在 macOS/Linux 上秒级替换最新固件生成新单文件 EXE
python3 tools/mac_display_flasher/build_offline_package.py --base-exe path/to/MacDisplayFlasher.base.exe --version 1.0.1
```
