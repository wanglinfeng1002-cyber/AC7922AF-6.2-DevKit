# Pixel Deck · AC7922AF

[简体中文](README.md) · **English**　 / 　[Contact](#contact)　 / 　All branches · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/README.en.md) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/README.en.md)

**6.2″　·　1280 × 452　·　`productivity/pixel-deck-music-and-monitor`**

Watch the record, lyrics and spectrum move with the music. Connect the desktop companion to monitor the computer.

![Pixel Deck screen preview](docs/images/pixel.webp)

> **Source available for noncommercial use only.** You may study, modify and share the project free of charge. Commercial use, including preinstalled device sales, commercial integration and paid services, requires separate written permission. Third-party terms apply separately. See the [license](LICENSE).

[Desktop drivers and firmware](https://frenix.cn/products/chipmoe-62/plays/) · [Driver SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main/driver-sdk)

## What you can build

This branch contains the pixel UI, USB audio, microphone processing, asset tools and audio tests. A standalone firmware build also needs the unpublished card desktop framework. To run the demo on your board, download the complete Pixel Deck firmware from the website.

The complete firmware on the website defaults to 100% backlight brightness and keeps saved settings. It temporarily dims the backlight when power is unstable and gradually restores it after recovery. See the main branch for the shared [power driver](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/firmware/sgm41542s.c) and [regression tests](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/tests/test_devkit_power.py).

The hardware adapter defines `CONFIG_PIXEL_TARGET` for board-specific I/O.

[Pixel UI](firmware/codex_pet/pixel/cards/pixel_deck.c) · [Microphone DSP](firmware/codex_pet/pixel/cards/pixel_mic_dsp.c) · [Asset packer](tools/pixel/pack_pixel_deck_art.py) · [Audio tests](tests/test_pixel_audio.py)

Install Python 3 and GCC, then run the audio playback tests from the repository root.

```sh
python -m unittest discover -s tests
```

## Contact

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [WeChat QR code](docs/images/sila-wechat.jpg) · [Website and downloads](https://frenix.cn/products/chipmoe-62/plays/)

For bug reports, include the branch, firmware version and steps to reproduce the issue.

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA WeChat QR code">](docs/images/sila-wechat.jpg)
