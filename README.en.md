# CodeBuddy Assistant · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`ai/codebuddy-assistant`**

See the active model, context usage and messages from WorkBuddy or CodeBuddy IDE. The example shows Hunyuan.

![CodeBuddy Assistant screen preview](docs/images/codebuddy.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [Changelog](CHANGELOG.md)

Install the desktop companion once for your operating system. The flasher installs firmware and assets separately.

## Build on Windows

The default target is `workspace` with WL83 SDK 3.1.9. Use Git, Python 3.10 or newer and the included PI32 toolchain. Run these commands from the branch root.

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target workspace
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

Omit `--target` for the same build. The full image is `output/AC7922AF_DevKit_CodeBuddyAssistant_full.bin` at `0x000000`. Building alone does not write to the board. Use `--target test` for a minimal color-bar and touch check. Add `--web-package` to the build command to produce a matching `.fxu` update.

> Back up before flashing. Check the paired board identity, the USB hub and the single download port. After reset, verify the new build ID, first frame and at least 30 seconds of logs.

## Set up and test

WorkBuddy and CodeBuddy IDE share one provider. Switch models and send a message, then compare the model reported by the client with the character on screen.

The board boots directly into the workspace. Check `CONFIG_AI_LOCKED_PROVIDER` in the [WL83 Makefile](firmware/codex_pet/board/wl83/Makefile) for `CODEX_PROVIDER_CODEBUDDY`. Test USB CDC disconnect and reconnect with the board. The [driver SDK](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main/driver-sdk) accepts third-party AI status events on Windows.

The [offline packager](tools/workspace_flasher/build_offline_package.py) expects the matching FXU and `output/workspace_tf_stage/`. Supply `assets.json` and the external files it lists, or point `--tf-stage` to a verified directory. Building the BIN does not generate character videos.

## Contact

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [WeChat QR code](docs/images/sila-wechat.jpg) · [Website and downloads](https://frenix.cn/products/chipmoe-62/plays/)

For bug reports, include the branch, firmware version and steps to reproduce the issue.

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA WeChat QR code">](docs/images/sila-wechat.jpg)
