[简体中文](README.md) | **English**

# AC7922AF 6.2-inch DevKit · 3D Cyber Aquarium (`cyber-aquarium`)

This branch provides the standalone **3D Cyber Aquarium** firmware and desktop preview target for the AC7922AF 6.2-inch touch display (`1280×452`), featuring multi-species 2.5D/3D animations, multiple aquarium themes, interactive characters, dual-screen linking, and TF card asset syncing.

## Features

- **Wide-Screen 2.5D/3D Aquarium Engine (`firmware/codex_pet/aquarium/`)**: Multiple scene themes (day/sunset/night/Amazon), 2.5D fish schools, benthic creatures, sharks, diver, and mermaid dance animations.
- **Touch Controls & Audio**: Interactive feeding, brightness control, scene/species menus, and onboard NS4150B sound effects.
- **TF Card Asset Separation**: High-resolution scene and sprite packs live under `/aquarium/` on the TF card while Flash keeps a compact fallback font; use `tools/sync_aquarium_sd.py` for USB TF asset synchronization.
- **Host Preview**: `tests/aquarium_preview/` builds a desktop LVGL renderer for fast iteration and regression checks.

## Quick Start

### 1. Clone This Branch

```sh
# GitHub
git -c core.autocrlf=false clone -b cyber-aquarium --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee Mirror
# git -c core.autocrlf=false clone -b cyber-aquarium --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. Build Firmware (Windows)

Provide an original Xiaomi **MiSans-Medium.ttf** via `MISANS_TTF` and build:

```powershell
$env:MISANS_TTF = "C:\path\to\MiSans-Medium.ttf"
python build.py --check-sdk
python build.py --target aquarium
```

Outputs:
- Full flash image: `output/AC7922AF_DevKit_Aquarium_full.bin`
- TF card assets: `output/aquarium_sd/aquarium/` (copy to `/aquarium/` on a FAT32 TF card or sync via `tools/sync_aquarium_sd.py`)

## Contact

For board adaptation and usage questions, contact **SILA**: [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com).
