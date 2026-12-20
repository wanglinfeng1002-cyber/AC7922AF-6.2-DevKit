# CodeBuddy 助手 · AC7922AF

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者)　 / 　全部分支 · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main)

**6.2″　·　1280 × 452　·　`ai/codebuddy-assistant`**

查看 WorkBuddy 或 CodeBuddy IDE 的当前模型、上下文用量和消息。图中是混元会话。

![CodeBuddy 助手 屏幕预览](docs/images/codebuddy.webp)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。 在 Windows 上可通过主干 [driver-sdk](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main/driver-sdk) 接入第三方 AI 状态。

当前分支为 `ai/codebuddy-assistant`，默认目标为 `workspace`。对应 1280×452 横屏，沿用 WL83 SDK 3.1.9。[全部分支与 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [变更记录](CHANGELOG.md)

## Windows 构建

使用 Git、Python 3.10 或更高版本及随仓库提供的 PI32 工具链。在本分支根目录执行以下命令。

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target workspace
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

省略 `--target` 也会构建 `workspace`。完整镜像为 `output/AC7922AF_DevKit_CodeBuddyAssistant_full.bin`，烧录地址 `0x000000`。默认只编译。最小彩条与触摸测试另用 `--target test`。需要生成网页升级包时，在构建命令后追加 `--web-package`，生成同名 `.fxu`。

写入前备份，核对配对身份、同一 USB Hub 和唯一下载口。重启后按本次版本、首帧和至少 30 秒的运行日志验收。

## 使用与验证

设备开机进入工作台。WorkBuddy 和 CodeBuddy IDE 共用 `CODEX_PROVIDER_CODEBUDDY`。客户端切换模型后发送一条消息，核对上位机收到的模型和设备显示的角色。

在 [WL83 Makefile](firmware/codex_pet/board/wl83/Makefile) 核对 `CONFIG_AI_LOCKED_PROVIDER`。用实际设备的 USB CDC 连接验证会话与重连。

离线包脚本 [build_offline_package.py](tools/workspace_flasher/build_offline_package.py) 默认读取本分支同名 FXU 和 `output/workspace_tf_stage/`。先准备外部素材清单 `assets.json` 及其对应的数据文件，或用 `--tf-stage` 指向已校验的目录。构建 BIN 不会生成角色视频。

## 联系作者

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [微信二维码](docs/images/sila-wechat.jpg) · [官网与下载](https://frenix.cn/products/chipmoe-62/plays/)

反馈问题时，请附上分支名、固件版本和复现步骤。

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA 微信二维码">](docs/images/sila-wechat.jpg)
