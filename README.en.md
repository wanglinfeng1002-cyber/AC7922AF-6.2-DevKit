# Codex Assistant · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`ai/codex-assistant`**

Follow the active tool, token usage and remaining quota without leaving your editor.

![Codex Assistant screen preview](docs/images/codex.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Changelog](CHANGELOG.md)

Install the desktop companion once for your operating system. The flasher installs firmware and assets separately.

## Codex 5.18 TF card assets

[Download from Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [Download from GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) (ZIP, 75 MB) · [Release notes and SHA-256](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/tag/codex-assets-5.18)

Use this pack for a new TF card or to restore missing animations or text. Skip it if the official installer already synced the files.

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
