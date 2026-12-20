# 3D Aquarium · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`interactive/cyber-aquarium-3d-dual-tank`**

Feed the fish on one screen or link two tanks. This preview shows fish swimming under lily pads in one of seven scenes.

![3D Aquarium screen preview](docs/images/cyber.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Changelog](CHANGELOG.md)

Install the desktop companion once for your operating system. The flasher installs firmware and assets separately.

## Build on Windows

The default target is `aquarium` with WL83 SDK 3.1.9. Use Git, Python 3.10 or newer and the included PI32 toolchain. Run these commands from the branch root. You also need the original MiSans Medium font. Set `COVERDESK_MISANS_TTF` to its local TTF file.

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target aquarium
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

Omit `--target` for the same build. The full image is `output/AC7922AF_DevKit_Aquarium_full.bin` at `0x000000`. Building alone does not write to the board. Use `--target test` for a minimal color-bar and touch check. Add `--web-package` to the build command to produce a matching `.fxu` update.

> Back up before flashing. Check the paired board identity, the USB hub and the single download port. After reset, verify the new build ID, first frame and at least 30 seconds of logs.

## Set up and test

The [aquarium](firmware/codex_pet/aquarium/) includes seven scenes. `aquarium_ui.c` coordinates saves, motion prediction and gestures. Copy `output/aquarium_sd/aquarium/` to the TF card root with all 30 files, including MiSans. Alternatively, run `python tools/sync_aquarium_sd.py --port <PORT>` using your device port. Install pyserial on Windows.

For two tanks, flash the same full image on both boards. Confirm left and right roles, TF loading, the first frame, linked motion and recovery after a disconnect. The web asset index is `output/aquarium-web/<digest>/manifest.json`.

## Host preview

Build the firmware first. In Windows PowerShell, use CMake, Ninja and MinGW GCC to run the preview checks.

```powershell
cmake -S tests/aquarium_preview -B .build/host -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cc
cmake --build .build/host --parallel 8
ctest --test-dir .build/host --output-on-failure
$env:AQUARIUM_TEST_SD_DIR = (Resolve-Path output/aquarium_sd).Path
$env:COVERDESK_SD_DIR = $env:AQUARIUM_TEST_SD_DIR
$env:COVERDESK_ASSET_DIR = (Resolve-Path .build/aquarium/pack/cfg).Path
$env:AQUARIUM_CHECK_MOTION = "1"
Push-Location .build/host
try { .\aquarium_preview.exe } finally { Pop-Location }
```

## Contact

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [WeChat QR code](docs/images/sila-wechat.jpg) · [Website and downloads](https://frenix.cn/products/chipmoe-62/plays/)

For bug reports, include the branch, firmware version and steps to reproduce the issue.

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA WeChat QR code">](docs/images/sila-wechat.jpg)
