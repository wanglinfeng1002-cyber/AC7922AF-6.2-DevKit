# Pixel Deck 像素音乐与监控 · AC7922AF

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者)　 / 　全部分支 · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main)

**6.2″　·　1280 × 452　·　`productivity/pixel-deck-music-and-monitor`**

唱片、歌词和频谱跟着音乐变化。连接电脑端驱动后还可查看电脑状态。

![Pixel Deck 像素音乐与监控 屏幕预览](docs/images/pixel.webp)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动与完整固件](https://frenix.cn/products/chipmoe-62/plays/) · [Driver SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main/driver-sdk)

## 这个分支可以做什么

本分支提供像素界面、USB 音频、麦克风信号处理、素材脚本和音频测试。编译完整镜像还需要未公开的卡片桌面基础模块。要在开发板上运行，请在官网选择「像素音乐与监控」。

官网完整固件默认背光为 100%，保留已保存的亮度设置。供电异常时会暂时降低亮度，供电稳定后逐步恢复。共用电源驱动和回归测试见主分支的供电说明（[GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/blob/main/docs/devkit-power.md) · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/blob/main/docs/devkit-power.md)）。

硬件适配层使用 `CONFIG_PIXEL_TARGET` 启用板端接口。

[像素界面](firmware/codex_pet/pixel/cards/pixel_deck.c) · [麦克风 DSP](firmware/codex_pet/pixel/cards/pixel_mic_dsp.c) · [素材打包](tools/pixel/pack_pixel_deck_art.py) · [音频测试](tests/test_pixel_audio.py)

安装 Python 3 与 GCC 后，在仓库根目录执行音频回放测试。

```sh
python -m unittest discover -s tests
```

## 联系作者

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [微信二维码](docs/images/sila-wechat.jpg) · [官网与下载](https://frenix.cn/products/chipmoe-62/plays/)

反馈问题时，请附上分支名、固件版本和复现步骤。

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA 微信二维码">](docs/images/sila-wechat.jpg)
