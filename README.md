# Codex 助手 · AC7922AF

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者)　 / 　全部分支 · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main)

**6.2″　·　1280 × 452　·　`ai/codex-assistant`**

把会话放在副屏上，抬眼就能看到正在执行的工具、Token 消耗和剩余额度。

![Codex 助手 屏幕预览](docs/images/codex.webp)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。 在 Windows 上可通过主干 [driver-sdk](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main/driver-sdk) 接入第三方 AI 状态。

当前分支为 `ai/codex-assistant`，默认目标为 `workspace`。对应 1280×452 横屏，沿用 WL83 SDK 3.1.9。[全部分支与 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [变更记录](CHANGELOG.md)

## Codex 5.18 TF 卡素材

[Gitee 下载](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [GitHub 下载](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip)（ZIP，75 MB） · [发行说明与 SHA-256 校验值](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/tag/codex-assets-5.18)

首次使用空卡，或需要恢复动画和字体时，按以下步骤安装。已用官网安装包同步过素材的设备可跳过。

1. 解压后，把 `chipmoe` 文件夹复制到 FAT32 格式的 TF 卡根目录。若已有同名文件夹，请合并并保留其他玩法的文件，覆盖前先备份自定义素材。
2. 确认卡上有 `chipmoe/font.otf`、`chipmoe/OFL.txt` 和 `chipmoe/gpt/` 下的 19 段动画。压缩包内的 `assets.json` 列出了全部 21 个文件及校验值。
3. 安全弹出 TF 卡，在屏幕关机时插卡，再开机检查中文显示和动画。

## Windows 构建

使用 Git、Python 3.10 或更高版本及随仓库提供的 PI32 工具链。在本分支根目录执行以下命令。

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target workspace
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

省略 `--target` 也会构建 `workspace`。完整镜像为 `output/AC7922AF_DevKit_CodexAssistant_full.bin`，烧录地址 `0x000000`。默认只编译。最小彩条与触摸测试另用 `--target test`。需要生成网页升级包时，在构建命令后追加 `--web-package`，生成同名 `.fxu`。

写入前备份，核对配对身份、同一 USB Hub 和唯一下载口。重启后按本次版本、首帧和至少 30 秒的运行日志验收。

## 使用与验证

设备开机进入工作台。本分支固定使用 `CODEX_PROVIDER_CODEX`。连接后核对会话消息、额度和角色状态。

在 [WL83 Makefile](firmware/codex_pet/board/wl83/Makefile) 核对 `CONFIG_AI_LOCKED_PROVIDER`。用实际设备的 USB CDC 连接验证会话与重连。

当前分支的[离线打包脚本](tools/workspace_flasher/build_offline_package.py)仍要求旧版 145 项素材。上面的 21 项素材可直接复制到 TF 卡，不能直接用作旧脚本的 `--tf-stage` 输入。

## 联系作者

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [微信二维码](docs/images/sila-wechat.jpg) · [官网与下载](https://frenix.cn/products/chipmoe-62/plays/)

反馈问题时，请附上分支名、固件版本和复现步骤。

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA 微信二维码">](docs/images/sila-wechat.jpg)
