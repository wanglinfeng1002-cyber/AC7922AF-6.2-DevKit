# Mac Extended Display · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`productivity/mac-wireless-extended-display`**

Move a player or a system monitor to the small screen. Connect over USB or Wi-Fi and send touch input back to the Mac.

![Mac Extended Display screen preview](docs/images/mac-wireless.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Changelog](CHANGELOG.md)

Install the desktop companion once for your operating system. The flasher installs firmware and assets separately.

## Build on Windows

The default target is `mac_display` with WL83 SDK 3.2.0 Beta. Use Git, Python 3.10 or newer and the included PI32 toolchain. Run these commands from the branch root.

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target mac_display
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

Omit `--target` for the same build. The full image is `output/AC7922AF_DevKit_MacDisplay_full.bin` at `0x000000`. Building alone does not write to the board. Use `--target test` for a minimal color-bar and touch check.

> Back up before flashing. Check the paired board identity, the USB hub and the single download port. After reset, verify the new build ID, first frame and at least 30 seconds of logs.

## Set up and test

Install the Mac client from the driver package. Try USB 2.0 High-Speed first. For Wi-Fi, select a 2.4 GHz network in `WIFI SETUP`, enter the password and tap `CONNECT`. Follow the [dual-mode guide](docs/mac-display.md) and check image updates, orientation and touch feedback on both connections.

## Optional board diagnostics

![Color bars and touch crosshair illustration](docs/devkit-banner.png)

Use [hw_test](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) for a full peripheral check or [test](firmware/app_main.c) for color bars and touch. The branch includes JieLi WL83 SDK 3.2.0 Beta (`39b494862`) and the Windows PI32 toolchain. Clone with line-ending conversion disabled.

```sh
git -c core.autocrlf=false clone --branch productivity/mac-wireless-extended-display https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit
```

### Build on Windows

Use the included PI32 toolchain. See [Windows build and troubleshooting](docs/windows-build.md).

```powershell
python build.py --check-sdk
python build.py --target hw_test
```

A successful integrity check reports `SDK 39b494862: 10622 files verified`.

| Target | Full image |
| --- | --- |
| `hw_test` | `output/AC7922AF_DevKit_HWTest_full.bin` |
| `--target test` | `output/AC7922AF_DevKit_AXS15260D_v0.2_full.bin` |

### Flash and verify

> Flashing overwrites data. Back up the device first. Connect only the target board and verify the board identity, panel and image.

- **macOS** — Follow the [USB service and device setup guide](docs/macos-build-and-deploy.md). Transfer the Windows-built image to the Mac and use the [native flashing tools](tools/macos/README.md).
- **Windows** — Use the [manufacturer’s WL83 download tool](docs/windows-build.md).

For `hw_test`, check the landscape test page and the `[HW_TEST]` log on `PB6 · 115200 8N1`.

| Try this | Expected result |
| --- | --- |
| Move the brightness slider and tap the solid-color test | The backlight changes. Tap again to cycle colors. |
| Change the volume and play both tones | Both tones play at the selected volume. |
| Speak into the microphone and tilt the board | The spectrum follows the sound. The bubble and three axes follow the tilt. |
| Press the user key and retest the inserted TF card | The counter increases and the card capacity appears. |
| Rescan Wi-Fi | Nearby 2.4 GHz networks and signal strengths appear. This checks scanning only. |

For `test`, look for eight color bars, a white border and the `[LCD]` first-frame message. The crosshair should track your finger and match `[TP]` coordinates. After `FLASH_VERIFY_OK`, reset and check both the display and log.

### Development and offline checks

- [Hardware and pinout](docs/hardware.md) · [360° view](docs/devkit-360.gif) · [macOS commands and backup locations](tools/macos/README.md)
- Keep board changes in `firmware/`. The [build script](build.py) runs [integrity checks](tools/sdk_integrity.py) on the original `sdk/` files.
- Run these tests without a board. On macOS, use `python3` in place of `python`.

```sh
python -X utf8 -m unittest discover -s tests -v
```

See the [changelog](CHANGELOG.md) for SDK and hardware test changes.

## License

Copyright © 2026 Sila. When sharing source or firmware under the [noncommercial license](LICENSE), include the full license, preserve notices and identify changes. Rights already granted under [Mulan PSL v2](LICENSES/MulanPSL-2.0.txt) remain in effect.

JieLi SDK components, including LVGL, FreeType, lwIP and mbedTLS, retain their own terms. The PI32 toolchain follows its vendor’s terms. Prebuilt macOS flashers and probes are distributed as supplied for board programming and debugging. These components and binaries are outside the project’s noncommercial license.

## Contact

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [WeChat QR code](docs/images/sila-wechat.jpg) · [Website and downloads](https://frenix.cn/products/chipmoe-62/plays/)

For bug reports, include the branch, firmware version and steps to reproduce the issue.

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA WeChat QR code">](docs/images/sila-wechat.jpg)
