[简体中文](README.md) | **English**

# AC7922AF 6.2-inch DevKit · Plants vs. Zombies Native Wide-Screen Port (`pvz`)

This branch ports *Plants vs. Zombies* natively to the AC7922AF 6.2-inch touch display (`1280×452`), delivering ~**58 FPS** double-buffered rendering over the WL83 display pipeline with capacitive touch controls and onboard audio.

## Features

- **Native 1280×452 Game Engine (`firmware/codex_pet/pvz/`)**: Full touch gameplay (planting, sun collection, wave progression) on a tear-free double-buffered display pipeline.
- **Audio & BGM**: Plays game music and sound effects through the onboard NS4150B amplifier.
- **TF Card Asset Layout**: Background (`bg.bin`), sprites (`sprites.bin`), audio (`bgm.bin`), and fonts are loaded from `/pvz/` on the TF card while Flash keeps a compact fallback font.
- **Desktop Preview**: `tests/pvz_preview/` allows running and testing game logic on PC.

## Quick Start

### 1. Clone This Branch

```sh
# GitHub
git -c core.autocrlf=false clone -b pvz --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee Mirror
# git -c core.autocrlf=false clone -b pvz --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

### 2. Build Firmware

- **Windows (bundled PI32 toolchain)**:
  ```powershell
  $env:MISANS_TTF = "C:\path\to\MiSans-Medium.ttf"
  python build.py --check-sdk
  python build.py --target pvz
  ```
- **macOS (Docker `jieli-ac792` Linux toolchain)**:
  ```bash
  export AC792_TOOLCHAIN_DIR=/path/to/jieli/linux-toolchain
  export AC792_JLTOOLS_DIR=/path/to/linux/jltools
  export MISANS_TTF=/path/to/MiSans-Medium.ttf
  bash tools/pvz/build_wl83_docker.sh
  ```

Outputs:
- Full flash image: `output/AC7922AF_DevKit_PvZ_full.bin`
- TF card assets: `output/pvz_sd/pvz/` (copy to `/pvz/` on a FAT32 TF card)

## Notice & Contact

- This branch is an embedded porting study and hardware demo; all third-party game art/audio copyrights belong to their respective owners.
- Contact: **SILA** — [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com)
