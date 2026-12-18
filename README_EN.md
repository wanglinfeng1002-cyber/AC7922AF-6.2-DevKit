![AC7922AF 6.2-inch Touch Display DevKit Color Bars and Touch Crosshair Overview](docs/devkit-banner.png)

[简体中文](README.md) | **English** · [macOS Build & Flash Guide](docs/macos-build-and-deploy.md) · [Windows Build Guide](docs/windows-build.md) · [Hardware & Pinout](docs/hardware.md)

# AC7922AF 6.2-inch DevKit BSP

This Board Support Package (BSP) targets the **AC7922AF 6.2-inch AXS15260D touch display development board**. Use the default firmware to test all onboard peripherals, or build the color-bar demo to verify display and touch only.

| Target & Entry Source | What You See After Flashing |
| --- | --- |
| **[Hardware Test](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c)** `hw_test` | Landscape LVGL UI for backlight/volume sliders, Wi-Fi scan, microphone spectrum, and IMU tilt |
| **[Color-Bar Demo](firmware/app_main.c)** `test` | 8-color bars, white border, and a touch-tracking crosshair (shown in the banner above) |

## Quick Start

This repository bundles the JieLi **WL83 SDK V3.2.0 Beta** (`39b494862`) and the Windows PI32 toolchain. Prepare Git, Python 3, and a data-capable USB-C cable. No board connection is needed for build-only runs.

### 1. Clone the Repository

```sh
# GitHub
git -c core.autocrlf=false clone https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee Mirror
# git -c core.autocrlf=false clone https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

Keeping original line endings via `core.autocrlf=false` prevents Windows from altering the SDK integrity manifest. Run all commands below from the repository root.

### 2. Choose Your Build Environment

**macOS**: Start Docker Desktop or OrbStack and run the command below directly in Terminal. The first run downloads and verifies the JieLi Linux toolchain automatically; subsequent builds reuse the local image without a Windows VM. See the [macOS Step-by-Step Guide](docs/macos-build-and-deploy.md).

```sh
python3 build.py --target test
```

This builds the color-bar touch demo. To build the full LVGL hardware test firmware, run `python3 build.py`. **Omitting `--flash` builds offline without a board connected.**

![Building the color-bar touch demo on macOS](docs/images/mac-test.png)

**Windows**: Uses the bundled PI32 toolchain directly. See the [Windows Build & Troubleshooting Guide](docs/windows-build.md).

```powershell
python build.py --check-sdk
python build.py
```

Both environments share the same SDK and output paths. A passing integrity check prints `SDK 39b494862: 10622 files verified`.

| Target | Generated Full Image |
| --- | --- |
| Default `hw_test` | `output/AC7922AF_DevKit_HWTest_full.bin` |
| `--target test` | `output/AC7922AF_DevKit_AXS15260D_v0.2_full.bin` |

### 3. Flash and Verify Boot

> **Flashing overwrites existing flash contents.** Connect only the target board, verify the firmware matches your board/panel, and back up important data first.

- **macOS**: On first use, complete Steps 4–5 of the [macOS Guide](docs/macos-build-and-deploy.md) to install the USB service and verify board identity. Thereafter run `python3 build.py --target test --flash` (color-bar demo) or `python3 build.py --flash` (hardware test). The native macOS tool handles backup, flashing, readback verification, reset, and serial log capture.
- **Windows**: Use the official WL83 download tool. See [Image Selection & Flashing Notes](docs/windows-build.md).

## First Boot Checklist

For **Hardware Test**, a landscape test UI appears on screen. Monitor serial logs on `PB6 · 115200 8N1` and look for `[HW_TEST] AC7922AF 硬件产测与 Wi-Fi 热点扫描界面初始化`.

| Action | Expected Behavior |
| --- | --- |
| Drag the brightness slider and tap Full-Screen Solid/Dead-Pixel Test | Backlight adjusts smoothly; tapping cycles solid test colors |
| Adjust volume and tap Tone 1 / Tone 2 | Audible chime plays with noticeable level change after volume adjustment |
| Speak toward the onboard mic and tilt the board gently | Audio spectrum reacts to voice; 3-axis IMU values and bubble follow tilt |
| Press the user button; insert a TF card and tap Retest TF Card | Button press counter increments; detected TF card capacity is shown |
| Tap Rescan Wi-Fi Now | Lists nearby 2.4 GHz access points and RSSI (scan-only check) |

For the **Color-Bar Demo**, verify the white frame and color bars on screen plus `[LCD] 首帧已扫描` on serial. Touch the screen to verify the crosshair position and `[TP]` coordinates. If only `FLASH_VERIFY_OK` appears, reset the board and confirm display + serial output.

## Customization & Development

- [Hardware & Pinout](docs/hardware.md) · [360° Board Preview](docs/devkit-360.gif) — Panel timing, I²C addresses, bus assignments, and driver entry points.
- [Build Script](build.py) · [SDK Integrity Checker](tools/sdk_integrity.py) — Keep board changes under `firmware/` and leave `sdk/` untouched; SDK integrity is checked before and after every build.
- [macOS CLI Quick Reference](tools/macos/README.md) — Inspect connected boards, reset, capture serial logs, and locate backups.

Run offline regression tests without a board connected (replace `python` with `python3` on macOS):

```sh
python -X utf8 -m unittest discover -s tests -v
```

See [CHANGELOG.md](CHANGELOG.md) for SDK and hardware-test release history.

## Other Applications & Playstyle Branches

Each branch contains a clean, standalone application without unrelated modules. Clone the branch you want directly:

| Application | Branch | Highlights | Browse |
| --- | --- | --- | --- |
| macOS Dual-Mode Display | `mac-display` | Native macOS extended monitor over USB 2.0 HS & 2.4 GHz Wi-Fi with 4-way rotation & touch | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/mac-display) · [EN README](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/mac-display/README_EN.md) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/mac-display) |
| Angry Cat Desk Pet | `angry-cat-desk` | 5-character interactive desk pet + minimal Windows Raw Input USB tray companion | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/angry-cat-desk) · [EN README](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/angry-cat-desk/README_EN.md) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/angry-cat-desk) |
| Codex Pet Terminal | `codex-pet` | USB CDC+MSC companion showing AI session status, quota, and dynamic pet avatars | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/codex-pet) · [EN README](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/codex-pet/README_EN.md) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/codex-pet) |
| 3D Cyber Aquarium | `cyber-aquarium` | Wide-screen 2.5D/3D aquarium with multi-species animations, dual-screen link & TF sync | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/cyber-aquarium) · [EN README](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/cyber-aquarium/README_EN.md) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/cyber-aquarium) |
| Plants vs. Zombies | `pvz` | Native 1280×452 wide-screen ~58 FPS double-buffered touch port with audio | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/pvz) · [EN README](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/pvz/README_EN.md) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/pvz) |
| Chroma Impact | `chroma-impact` | Native wide-screen port of Chroma Impact 1.4.1 with multi-touch gameplay | [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/chroma-impact) · [EN README](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/chroma-impact/README_EN.md) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/chroma-impact) |

## License

Copyright © 2026 Sila. Original board configurations, hardware test code, build/test scripts, and documentation are licensed under the [Mulan Permissive Software License, Version 2 (MulanPSL-2.0)](LICENSE).

The JieLi SDK and its bundled components (LVGL, FreeType, lwIP, mbedTLS, etc.) remain under their respective licenses. The PI32 compiler toolchain is governed by the vendor's terms. The bundled prebuilt macOS flashing/probing utilities are distributed as-is for board flashing and debugging. None of these third-party components or prebuilt binaries are covered by the repository's MulanPSL-2.0 license.

## Contact

For board adaptation and usage questions, reach out to **SILA** via email: [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com).
