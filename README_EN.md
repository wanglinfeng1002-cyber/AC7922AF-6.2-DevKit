![AC7922AF 6.2-inch Touch Display DevKit](docs/devkit-banner.png)

[简体中文](README.md) | **English** · [Detailed Architecture (CN)](docs/mac-display.md) · [Windows Build](docs/windows-build.md) · [Hardware & Pinout](docs/hardware.md)

# AC7922AF 6.2-inch DevKit · macOS Dual-Mode USB / Wi-Fi Secondary Display (`mac-display`)

Built on the clean WL83 SDK V3.2.0 Beta BSP, this branch turns the AC7922AF 6.2-inch wide panel (`1280×452` landscape / `452×1280` physical) into a **native macOS extended display with capacitive touch feedback** over both **USB 2.0 High-Speed** and **2.4 GHz Wi-Fi LAN**.

## Highlights

- **Dual-Mode Transport (`SMDP v1`)**:
  - **USB 2.0 HS Composite Device** (`VID:0x3654` / `PID:0x4D44`): CDC ACM (status, Wi-Fi provisioning, buttonless auto-bootloader) + Vendor Bulk display/touch stream.
  - **2.4 GHz Wi-Fi LAN Wireless Display**: On-screen touch Wi-Fi scanner & full QWERTY keyboard provisioning, UDP `45200` auto-discovery + TCP `45201` low-latency stream, and closed-loop TX power tuning (`2..6` per SSID via `wifi_get_cqi()`).
- **Hybrid Rendering Pipeline (`firmware/mac_display/`)**:
  - Small UI deltas stream as lossless batched `RGB565` dirty rectangles (up to 8 merged rects);
  - Full-screen / motion updates stream as `libturbojpeg` Baseline YUV420 frames decoded via WL83 hardware JPEG + DMA2D double-buffered VSYNC scanout.
- **Native macOS Host Engine (`tools/mac_display/`)**:
  - Swift + Objective-C `MacDisplayBridge` using `CGVirtualDisplay` and 60 FPS `ScreenCaptureKit`;
  - Full `0° / 90° / 180° / 270°` rotation tracking with real-time AXS15260 touch-to-`CGEvent` pointer/drag mapping.

## Quick Start

### 1. Clone This Branch

```sh
# GitHub
git -c core.autocrlf=false clone -b mac-display --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee Mirror
# git -c core.autocrlf=false clone -b mac-display --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. Build Firmware

- **Windows (bundled PI32 toolchain)**:
  ```powershell
  python build.py --check-sdk
  python build.py --target mac_display
  ```
- **macOS (Docker `jieli-ac792` Linux toolchain)**:
  ```bash
  export AC792_TOOLCHAIN_DIR=/path/to/jieli/linux-toolchain
  export AC792_ISD_DOWNLOAD=/path/to/linux/isd_download
  bash tools/mac_display/build_firmware_mac.sh
  ```

Output image: `output/AC7922AF_DevKit_MacDisplay_full.bin`. You can also build `--target test` or `--target hw_test`.

### 3. Build the macOS Bridge

```bash
bash tools/mac_display/build_bridge.sh
```

See [docs/mac-display.md](docs/mac-display.md) for protocol specifications, Wi-Fi CLI commands, and host regression tests.

## License & Contact

- License: Original code and docs are under [MulanPSL-2.0](LICENSE); JieLi SDK and third-party components follow their respective licenses.
- Contact: **SILA** — [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)
