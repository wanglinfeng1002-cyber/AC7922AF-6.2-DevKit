# Scenic Weather Clock · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`display/scenic-weather-clock-everest`**

Read the time and weather over a landscape. Tilt the board to see the foreground, skyline and clouds shift at different speeds.

![Scenic Weather Clock screen preview](docs/images/scenic.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Changelog](CHANGELOG.md)

Install the desktop companion once for your operating system. The flasher installs firmware and assets separately.

## Build on Windows

The default target is `everest` with WL83 SDK 3.1.9. Use Git, Python 3.10 or newer and the included PI32 toolchain. Run these commands from the branch root.

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target everest
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

Omit `--target` for the same build. The full image is `output/AC7922AF_DevKit_Everest_full.bin` at `0x000000`. Building alone does not write to the board. Use `--target test` for a minimal color-bar and touch check.

> Back up before flashing. Check the paired board identity, the USB hub and the single download port. After reset, verify the new build ID, first frame and at least 30 seconds of logs.

## Set up and test

The service addresses are empty by default. To enable requests, set `DEVICE_NTP_HOST` to your time server hostname and `EVEREST_OPEN_METEO_URL` to your full HTTPS endpoint in [network_config.h](firmware/codex_pet/everest/network_config.h).

Check the [V5 renderer](firmware/codex_pet/everest/everest_engine.c) for depth along three edges and clouds that cross the frame. Test the first frame, MSA321 tilt, touch orientation, network time and weather. Wi-Fi setup reuses `everest/setup_wifi.c`.

With GCC installed, run these PowerShell checks. Both rendering paths draw 360 frames. The second simulates a delayed DMA2D copy. Keep assertions enabled to catch buffer access errors.

```powershell
$src = "firmware/codex_pet/everest"
New-Item -ItemType Directory -Force .build | Out-Null
gcc -O3 -I$src tests/everest_preview/tilt_test.c "$src/everest_engine.c" -lm -o .build/tilt.exe
.build/tilt.exe
gcc -O3 -I$src tests/everest_preview/pixel_test.c "$src/everest_engine.c" -lm -o .build/cpu.exe
.build/cpu.exe
gcc -O3 -DCONFIG_EVEREST -I$src tests/everest_preview/pixel_test.c "$src/everest_engine.c" -lm -o .build/dma.exe
.build/dma.exe
```

## Contact

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [WeChat QR code](docs/images/sila-wechat.jpg) · [Website and downloads](https://frenix.cn/products/chipmoe-62/plays/)

For bug reports, include the branch, firmware version and steps to reproduce the issue.

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA WeChat QR code">](docs/images/sila-wechat.jpg)
