# Codex Assistant · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`ai/codex-assistant`**

Follow the active tool, token usage and remaining quota without leaving your editor.

![Codex Assistant screen preview](docs/images/codex.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Changelog](CHANGELOG.md)

Install the desktop companion once for your operating system. The flasher installs firmware and assets separately.

## Codex 5.18 TF card assets

### Sync the built-in TF card over USB · Mac 1.0.1

**[Download the USB kit from Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip) · [Download the USB kit from GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip)** (`Codex-TF-USB-Mac-1.0.1.zip`, 75.5 MB)

SHA-256 checksum files on [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip.sha256) and [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip.sha256)

**Did the previous version show `ERR timeout` while writing?** Wait for the transfer to stop, close the old page and extract the new ZIP into a fresh folder. Open the new `Codex-TF.html` in desktop Chrome. Check that the footer says **1.0.1 · 512 B**, then run the check below. Leave the card intact.

The **128 KiB read-only drive** contains driver instructions. The display manages the internal microSD (TF) card. It receives files over USB serial and writes them to the card. You can leave the card in place and keep your current firmware. No drive-mode switch or formatting is needed.

The kit includes the local sync page, an illustrated guide in Chinese (`Codex-TF-Guide.pdf`) and all 21 assets for 5.18 (19 animations, one font and its license). **You only need this ZIP.** The page checks files locally and accepts only `jl-codex-5.14` and `jl-codex-5.18` firmware for this branch. The Chinese labels below match the interface.

**Mac test results.** Version 1.0.1 reduces the maximum transfer block from 4096 to 512 bytes. On one board running Codex 5.18, Chrome on macOS wrote `retry.mjpg` and skipped 20 matching files. After a restart, the sizes and SHA-256 hashes of all 21 files matched. This test did not cover a full write to an empty card, Windows transfers or a board running 5.14.

#### Step 1. Match the build running on the display

Extract the entire ZIP and open `Codex-TF.html` locally in desktop Chrome. Avoid archive and messaging app previews. To verify the download on a Mac, put the ZIP and its `.sha256` file in the same folder. In Terminal, run `shasum -a 256 -c Codex-TF-USB-Mac-1.0.1.zip.sha256` from that folder and check for `OK`.

| Firmware on the display | Which option to select |
| --- | --- |
| Your own build | Choose **自己编译** (self-built), then **选择构建文件** (choose build file). Select `.build/workspace/pack/app.bin` from **the exact build you flashed**, or `output/AC7922AF_DevKit_CodexAssistant_full.fxu` generated with `--web-package` in that build. The page uses the file only to check the build ID. |
| Official Codex Assistant 5.18 | Choose **官网 5.18** (official 5.18). This option expects build `8951d6a873d9b80dba82`. |
| Unsure, or compiled but never flashed | Connect the board as described below, then click **只查构建号** (read build ID only). No files are required. Compiling alone leaves the device unchanged. Stop if it runs a different app. |

In Finder, press `Command + Shift + .` to reveal `.build`. **Keep the original build files.** Rebuilding recreates the packaging directory and may change the build ID. Do not select `*_full.bin` for this check or flash `app.bin` on its own.

#### Step 2. Check the files and write only the differences

1. **Prepare the board.** Back up any custom files with matching names. Let active transfers finish. Close the desktop companion, flashers, serial monitors and any browser tabs using the device. Connect one board directly with a USB data cable and wait for it to start.
2. **Select the folder.** Click **选择 chipmoe 文件夹** and choose `assets/chipmoe` in the extracted kit. It should contain `font.otf`, `OFL.txt` and `gpt`. If Chrome asks to upload a folder, confirm that you selected the right one. The page reads the files locally and sends nothing to a website.
3. **Check the target.** After all 21 local files pass verification, click **连接并核对** (connect and check). Select the runtime serial port (USB `303A:4001`). On a Mac it may appear as `USBAudio2.0 (cu.usbmodem…)`. The number can change. Click **Connect** and check the device ID suffix and both build IDs. The list shows **一致** (matches), **缺失** (missing) or **不同** (different). If you see **21 / 21 一致**, you are done.
4. **Apply changes.** Review the list, tick the confirmation box and click **写入差异项** (write differences). The tool rechecks the device, skips matches, adds missing files and **replaces files with the same name but different contents**. Keep the tab in front, the board powered and the cable connected.
5. **Verify the result.** At 100%, wait for the board to commit the file and finish reading it back. Close the page only when the final message shows **21 / 21 一致** and the counts of files written and skipped. Once transfers have finished, power-cycle the board, reopen the companion and check Chinese text, idle animations and wake-up playback.

#### Troubleshooting

- **Device or firmware mismatch.** The Mac offline installer checks the full build ID. Two builds can share a version label. Use your original build files. If only the full flash image remains, keep it and send support the available build IDs and a screenshot of the error. Keep the identity checks enabled.
- **No serial port or device busy.** Wait for other transfers, check the data cable and power, and close apps using the port. Use the runtime port only. Avoid debug and bootloader ports.
- **Card unavailable, `ERR no_sd` or `ERR not_fat32`.** Check that the display can mount a writable FAT32 card. Allow at least 100 MiB on an empty card and extra space for temporary copies when replacing files. Back up first. Do not erase the driver volume.
- **`ERR timeout`, interrupted transfer or failed readback.** Keep the board powered and wait for the page to stop. Check the cable and close other apps using the port. Click **连接并核对** again in 1.0.1. Matching files are skipped and incomplete files restart from the beginning. If it fails again, stop writing and record the board build ID, filename and exact error.

> **只查构建号** sends a single `fw_info` request. Opening or closing the port can reset a transfer session. The query can clear a pending loader error. **连接并核对** may trigger firmware recovery of an interrupted file.

### Optional 5.18 assets-only ZIP for a card reader

[Download from Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [Download from GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) (ZIP, 75 MB) · [Release notes and SHA-256](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/tag/codex-assets-5.18)

Use this assets-only ZIP with a removable card and a card reader. Power off the display before removing the card. Skip this section if you synced over USB.

1. Extract the ZIP and copy the `chipmoe` folder to the root of a FAT32 TF card. Merge existing folders to keep files for other apps. Back up custom assets before replacing them.
2. Check for `chipmoe/font.otf`, `chipmoe/OFL.txt` and 19 animation clips in `chipmoe/gpt/`. The included `assets.json` lists all 21 files and their checksums.
3. Eject the card and insert it with the display powered off. Turn the display on to check the text and animations.

## Build on Windows

The default target is `workspace` with WL83 SDK 3.1.9. Use Git, Python 3.10 or newer and the included PI32 toolchain. Run these commands from the branch root.

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target workspace
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

Omit `--target` for the same build. The full image is `output/AC7922AF_DevKit_CodexAssistant_full.bin` at `0x000000`. Building alone does not write to the board. Use `--target test` for a minimal color-bar and touch check. Add `--web-package` to the build command to produce a matching `.fxu` update.

> Back up before flashing. Check the paired board identity, the USB hub and the single download port. After reset, verify the new build ID, first frame and at least 30 seconds of logs.

## Set up and test

Connect the desktop companion and compare messages, quota and character state with the current Codex session.

The board boots directly into the workspace. Check `CONFIG_AI_LOCKED_PROVIDER` in the [WL83 Makefile](firmware/codex_pet/board/wl83/Makefile) for `CODEX_PROVIDER_CODEX`. Test USB CDC disconnect and reconnect with the board. The [driver SDK](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main/driver-sdk) accepts third-party AI status events on Windows.

The [offline packager](tools/workspace_flasher/build_offline_package.py) on this branch expects the older 145-file collection. The 21-file download above is ready to copy to a card. It cannot be used directly as the old packager’s `--tf-stage` input.

## Contact

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [WeChat QR code](docs/images/sila-wechat.jpg) · [Website and downloads](https://frenix.cn/products/chipmoe-62/plays/)

For bug reports, include the branch, firmware version and steps to reproduce the issue.

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA WeChat QR code">](docs/images/sila-wechat.jpg)
