# Fruit Ninja · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`game/fruit-ninja-widescreen-1280x452`**

Swipe through fruit and watch the blade trail, slices and combo score. The countdown sits above the action.

![Fruit Ninja screen preview](docs/images/fruit.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Changelog](CHANGELOG.md)

Install the desktop companion once for your operating system. The flasher installs firmware and assets separately.

## Build on Windows

The default target is `fruit_ninja` with WL83 SDK 3.1.9. Use Git, Python 3.10 or newer and the included PI32 toolchain. Run these commands from the branch root. You also need the original MiSans Medium font. Set `COVERDESK_MISANS_TTF` to its local TTF file.

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target fruit_ninja
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

Omit `--target` for the same build. The full image is `output/AC7922AF_DevKit_FruitNinja_full.bin` at `0x000000`. Building alone does not write to the board. Use `--target test` for a minimal color-bar and touch check. The legacy `--target pvz` alias and `.build/pvz/` directory are retained. Add `--web-package` to the build command to produce a matching `.fxu` update.

> Back up before flashing. Check the paired board identity, the USB hub and the single download port. After reset, verify the new build ID, first frame and at least 30 seconds of logs.

## Set up and test

The [screen code](firmware/codex_pet/pvz/pvz_ui.c) uses the full landscape panel. Check `output/pvz_sd/pvz/` for the font and the files `fn_bg.bin, fn_spr.bin, fn_bgm.bin`. Preserve your saves and copy the `pvz/` folder to the TF card root. These branches share a folder and USB protocol, so check asset names each time you switch.

For USB sync, run `python tests/pvz_preview/test_sync.py` first. Then run `python tools/arcade/sync_arcade_sd.py --port <PORT>` with your device port. Install pyserial on Windows.

## Host preview

Build the firmware first. In Windows PowerShell, use CMake, Ninja and MinGW GCC to run the preview checks.

```powershell
cmake -S tests/pvz_preview -B .build/host -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cc
cmake --build .build/host --parallel 8
ctest --test-dir .build/host --output-on-failure
```

## Container build

Before running `tools/pvz/build_wl83_docker.sh`, set `AC792_TOOLCHAIN_DIR` to the directory containing `pi32v2` and `AC792_JLTOOLS_DIR` to the one containing `isd_download`, `fw_add` and `ufw_maker`. The script uses the local `jieli-ac792:latest` image by default. Use Python 3.10 or newer.

## Contact

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [WeChat QR code](docs/images/sila-wechat.jpg) · [Website and downloads](https://frenix.cn/products/chipmoe-62/plays/)

For bug reports, include the branch, firmware version and steps to reproduce the issue.

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA WeChat QR code">](docs/images/sila-wechat.jpg)
