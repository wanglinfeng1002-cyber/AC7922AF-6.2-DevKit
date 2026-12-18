# Pixel Deck 像素音乐与监控

[官网整合驱动与完整固件](https://frenix.cn/products/chipmoe-62/plays/#drivers) · [开放 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main/driver-sdk)

本分支公开像素界面、音频 DSP、USB 音频、素材处理脚本和音频测试。完整镜像还依赖未公开的卡片桌面基础模块，无法仅用此分支编译固件。安装请使用官网的「像素音乐与监控」。

安装 Python 3 与 GCC 后，执行 python -m unittest discover -s tests 运行音频回放测试。
