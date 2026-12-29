# AC7922AF 6.2-inch Touchscreen DevKit

[简体中文](README.md) · **English**　 / 　[Contact](#contact) · [Quick start](#quick-start)

**6.2″　·　1280 × 452　·　`main`**　·　[Bambu Lab P2S monitor](https://frenix.cn/plays/#bambu)

Start with `hw_test` to check the board, or use `test` for display and touch. The image below shows the color-bar test.

![Color bars and touch crosshair illustration](docs/devkit-banner.png)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [macOS](docs/macos-build-and-deploy.md) · [Windows](docs/windows-build.md) · [Hardware](docs/hardware.md)

Install the desktop companion once for your OS. The flasher handles firmware and resources separately. The [driver SDK](driver-sdk/README.md) sends third-party AI status events to the three assistant screens on Windows.

## Screen previews

Browse 11 public application branches and one firmware-only release. Each entry links to its branch guide or the web flasher. Previews use sample data.

| Preview | Application and links |
| --- | --- |
| ![Bambu Lab P2S dashboard showing print progress and a spiral vase](docs/images/bambu-p2s.jpg) | **Bambu Lab P2S monitor · V34**<br>Check the current layer, time left and AMS filament levels on Cover Desk. Watch the nozzle over your local network or rotate a compatible 3MF model from the printer’s USB drive.<br>[Watch the demo or sign in to flash over USB](https://frenix.cn/plays/#bambu) · Firmware only |
| ![Codex Assistant](docs/images/codex.webp) | **Codex Assistant**<br>Follow the active tool, token usage and remaining quota without leaving your editor.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/ai/codex-assistant/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/ai/codex-assistant/README.en.md)<br>Codex 5.18 TF card assets (ZIP, 75 MB) · [Gitee download](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [GitHub download](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [Release notes](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/tag/codex-assets-5.18) |
| ![Antigravity Assistant](docs/images/antigravity.webp) | **Antigravity Assistant**<br>Compare five-hour and weekly Gemini quotas above a list of recent tasks grouped by workspace.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/ai/antigravity-assistant/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/ai/antigravity-assistant/README.en.md) |
| ![CodeBuddy Assistant](docs/images/codebuddy.webp) | **CodeBuddy Assistant**<br>See the active model, context usage and messages from WorkBuddy or CodeBuddy IDE. The example shows Hunyuan.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/ai/codebuddy-assistant/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/ai/codebuddy-assistant/README.en.md) |
| ![Scenic Weather Clock](docs/images/scenic.webp) | **Scenic Weather Clock**<br>Read the time and weather over a landscape. Tilt the board to see the foreground, skyline and clouds shift at different speeds.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/display/scenic-weather-clock-everest/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/display/scenic-weather-clock-everest/README.en.md) |
| ![3D Aquarium](docs/images/cyber.webp) | **3D Aquarium**<br>Feed the fish on one screen or link two tanks. This preview shows fish swimming under lily pads in one of seven scenes.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/interactive/cyber-aquarium-3d-dual-tank/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/interactive/cyber-aquarium-3d-dual-tank/README.en.md) |
| ![Angry Cat](docs/images/angry-cat.png) | **Angry Cat**<br>Choose one of five companions that react to typing and mouse input. Tap the speaker to mute it or hold to change the sound.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/interactive/angry-cat-desk-companion/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/interactive/angry-cat-desk-companion/README.en.md) |
| ![Mac Extended Display](docs/images/mac-wireless.webp) | **Mac Extended Display**<br>Move a player or a system monitor to the small screen. Connect over USB or Wi-Fi and send touch input back to the Mac.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/productivity/mac-wireless-extended-display/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/productivity/mac-wireless-extended-display/README.en.md) |
| ![Pixel Deck](docs/images/pixel.webp) | **Pixel Deck**<br>Watch the record, lyrics and spectrum move with the music. Connect the desktop companion to monitor the computer.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/productivity/pixel-deck-music-and-monitor/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/productivity/pixel-deck-music-and-monitor/README.en.md) |
| ![Plants vs. Zombies](docs/images/pvz.webp) | **Plants vs. Zombies**<br>Pick a card at the top and tap a lawn tile to plant. The wide view keeps the full defense and approaching enemies in sight.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/game/pvz-widescreen-1280x452/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/game/pvz-widescreen-1280x452/README.en.md) |
| ![Fruit Ninja](docs/images/fruit.webp) | **Fruit Ninja**<br>Swipe through fruit and watch the blade trail, slices and combo score. The countdown sits above the action.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/game/fruit-ninja-widescreen-1280x452/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/game/fruit-ninja-widescreen-1280x452/README.en.md) |
| ![Angry Birds](docs/images/angry-birds.webp) | **Angry Birds**<br>Pull back the slingshot, aim and release. The launcher and target structure fit on the same screen.<br>[Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/game/angry-birds-widescreen-1280x452/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/game/angry-birds-widescreen-1280x452/README.en.md) |

## Default build targets

Save changes before switching branches. Except for Pixel Deck, run `python -X utf8 build.py --check-sdk` and then `python -X utf8 build.py` from the branch root. Full images in `output/` start at `0x000000`. Check the filename and build time before flashing.

| Branch | Target | WL83 SDK | Full image |
| --- | --- | --- | --- |
| `main` | `hw_test` | 3.2.0 Beta | `AC7922AF_DevKit_HWTest_full.bin` |
| `ai/antigravity-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_AntigravityAssistant_full.bin` |
| `ai/codebuddy-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_CodeBuddyAssistant_full.bin` |
| `ai/codex-assistant` | `workspace` | 3.1.9 | `AC7922AF_DevKit_CodexAssistant_full.bin` |
| `display/scenic-weather-clock-everest` | `everest` | 3.1.9 | `AC7922AF_DevKit_Everest_full.bin` |
| `game/angry-birds-widescreen-1280x452` | `angry_birds` | 3.1.9 | `AC7922AF_DevKit_AngryBirds_full.bin` |
| `game/fruit-ninja-widescreen-1280x452` | `fruit_ninja` | 3.1.9 | `AC7922AF_DevKit_FruitNinja_full.bin` |
| `game/pvz-widescreen-1280x452` | `pvz` | 3.1.9 | `AC7922AF_DevKit_PvZ_full.bin` |
| `interactive/angry-cat-desk-companion` | `angry_cat` | 3.2.0 Beta | `AC7922AF_DevKit_AngryCat_full.bin` |
| `interactive/cyber-aquarium-3d-dual-tank` | `aquarium` | 3.1.9 | `AC7922AF_DevKit_Aquarium_full.bin` |
| `productivity/mac-wireless-extended-display` | `mac_display` | 3.2.0 Beta | `AC7922AF_DevKit_MacDisplay_full.bin` |
| `productivity/pixel-deck-music-and-monitor` | Modules only | — | [Full firmware](https://frenix.cn/products/chipmoe-62/plays/) |

## Quick start

The board uses the AXS15260D touch display. The repository includes JieLi WL83 SDK 3.2.0 Beta (`39b494862`) and the Windows PI32 toolchain. Install Git and Python 3. Use a USB-C data cable when flashing. You can build without a board.

Clone with line-ending conversion disabled to preserve the SDK checksums. Run the commands from the repository root.

```sh
git -c core.autocrlf=false clone https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit
```

### Build on macOS

Start Docker Desktop or OrbStack. The first build downloads and verifies the JieLi Linux toolchain. Subsequent builds reuse the local image. See the [illustrated macOS guide](docs/macos-build-and-deploy.md).

```sh
python3 build.py --target test
```

This builds the color-bar demo. Run `python3 build.py` for the LVGL hardware test instead. Without `--flash`, neither command writes to the board.

![macOS terminal showing the completed color-bar firmware build](docs/images/mac-test.png)

### Build on Windows

Use the included PI32 toolchain. See [Windows build and troubleshooting](docs/windows-build.md).

```powershell
python build.py --check-sdk
python build.py
```

A successful integrity check reports `SDK 39b494862: 10622 files verified`.

| Target | Full image |
| --- | --- |
| `hw_test` | `output/AC7922AF_DevKit_HWTest_full.bin` |
| `--target test` | `output/AC7922AF_DevKit_AXS15260D_v0.2_full.bin` |

### Flash and verify

> Flashing overwrites data. Back up the device first. Connect only the target board and verify the board identity, panel and image.

- **macOS** — Follow the [USB service and device setup guide](docs/macos-build-and-deploy.md). Run `python3 build.py --target test --flash` for color bars or `python3 build.py --flash` for diagnostics. The native tools handle backup, writing, readback, reset and serial capture.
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

python -X utf8 -m unittest discover -s driver-sdk -p 'test*.py' -v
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
