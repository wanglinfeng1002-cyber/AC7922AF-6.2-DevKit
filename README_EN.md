![AC7922AF 6.2-inch Touch Display DevKit](docs/devkit-banner.png)

[简体中文](README.md) | **English** · [Windows Host Guide](tools/angry_cat_host/README.md) · [Windows Build](docs/windows-build.md) · [Hardware & Pinout](docs/hardware.md)

# AC7922AF 6.2-inch DevKit · Angry Cat Desk Pet (`angry-cat-desk`)

Built on the clean WL83 SDK V3.2.0 Beta BSP, this branch implements a **5-character desk-pet interactive display** for the AC7922AF 6.2-inch touch screen (`1280×452`), paired with a minimal **Windows USB tray companion app**.

## Features

- **5 Characters & On-Device Touch Controls**: Switch between 5 desk characters and 3 compact keyboard color themes directly on the 6.2-inch touch screen, with full touch interaction.
- **Live Keyboard & Mouse Reaction**: The Windows companion captures physical key/mouse activity via Win32 Raw Input (never translating or logging typed text) and streams triggers over USB CDC (`VID_303A&PID_4001`, `CAT 4` protocol).
- **Auto Time Sync & Tray Companion**: Syncs time every 30 seconds, runs single-instance with tray minimization, and supports `--sync` for silent startup.
- **Retains BSP Test Targets**: Also supports `--target hw_test` and `--target test`.

## Quick Start

### 1. Clone This Branch

```sh
# GitHub
git -c core.autocrlf=false clone -b angry-cat-desk --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee Mirror
# git -c core.autocrlf=false clone -b angry-cat-desk --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. Build Firmware

```powershell
python build.py --check-sdk
python build.py --target angry_cat
```

Output image: `output/AC7922AF_DevKit_AngryCat_full.bin`.

### 3. Build & Run Windows Companion

```powershell
dotnet build tools/angry_cat_host/AngryCatHost.csproj -c Release
.\tools\angry_cat_host\bin\Release\net8.0-windows\AngryCatHost.exe
```

A desktop LVGL preview target is available under `tests/angry_cat_preview/`.

## License & Contact

- License: Original code and docs are under [MulanPSL-2.0](LICENSE); JieLi SDK and third-party components follow their respective licenses.
- Contact: **SILA** — [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)
