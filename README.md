# Codex 助手 · AC7922AF

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者)　 / 　全部分支 · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main)

**6.2″　·　1280 × 452　·　`ai/codex-assistant`**

把会话放在副屏上，抬眼就能看到正在执行的工具、Token 消耗和剩余额度。

![Codex 助手 屏幕预览](docs/images/codex.webp)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。 在 Windows 上可通过主干 [driver-sdk](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main/driver-sdk) 接入第三方 AI 状态。

当前分支为 `ai/codex-assistant`，默认目标为 `workspace`。对应 1280×452 横屏，沿用 WL83 SDK 3.1.9。[全部分支与 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [变更记录](CHANGELOG.md)

## Codex 5.18 TF 卡素材

### 通过 USB 同步内置 TF 卡 · Mac 1.0.1

**[Gitee 下载完整工具包](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip) · [GitHub 下载完整工具包](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip)**（`Codex-TF-USB-Mac-1.0.1.zip`，75.5 MB）

SHA-256 校验文件 [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip.sha256) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-TF-USB-Mac-1.0.1.zip.sha256)

**旧版写入时出现 `ERR timeout`？** 等传输停止，关闭旧页面，将新版解压到新目录。用桌面版 Chrome 打开新目录里的 `Codex-TF.html`，确认页脚显示 **1.0.1 · 512 B**，再按下方步骤重新核对。无需清卡。

电脑上看到的 **128 KiB 只读盘** 只放驱动说明。内置 TF 卡由屏幕管理，电脑通过 USB 串口把文件交给固件写入。无需切换 U 盘模式、拆机、格式化或重刷固件。

完整工具包已含本地同步页、中文图文指南 `Codex-TF-Guide.pdf` 和 5.18 配套的 21 个文件（19 段动画、字体和许可）。无需另下纯素材包。页面在本机校验文件，只接受 `jl-codex-5.14` 和 `jl-codex-5.18` 固件。

**Mac 实测范围**　工具 1.0.1 将每块传输上限从 4096 字节降到 512 字节。在 macOS 上用 Chrome 连接一块运行 Codex 5.18 的实板，成功写回 `retry.mjpg`，跳过 20 个一致文件。重启后，21 项大小和 SHA-256 全部匹配。此次未测试空卡全量写入、Windows 写入或 5.14 实机。

#### 第一步　选择与板上固件匹配的构建

下载并完整解压 ZIP，用桌面版 Chrome 在本机打开 `Codex-TF.html`。不要在压缩包或聊天软件里预览。若要核对下载文件，在 Mac 上将 ZIP 和对应的 `.sha256` 放在同一目录，在该目录的终端运行 `shasum -a 256 -c Codex-TF-USB-Mac-1.0.1.zip.sha256`，确认结果为 `OK`。

| 屏幕当前运行的固件 | 在页面中选择 |
| --- | --- |
| 自行编译并烧录 | 选「自己编译」→「选择构建文件」。用**当时烧录的那次构建**生成的 `.build/workspace/pack/app.bin`，或同次使用 `--web-package` 生成的 `output/AC7922AF_DevKit_CodexAssistant_full.fxu`。这两个文件只用于核对构建号。 |
| 官网 Codex 助手 5.18 | 选「官网 5.18」。工具对应的构建号是 `8951d6a873d9b80dba82`。 |
| 只编译过，或不确定板上版本 | 按下方接线说明连接，点「只查构建号」。无需先选文件。编译本身不会更改设备。若板上运行其他玩法，请停止。 |

Mac 访达按 `Command + Shift + .` 可显示隐藏的 `.build` 目录。**先保存原构建文件**，重新编译会重建打包目录，构建号也可能变化。不要把 `*_full.bin` 当作核对文件，也不要单独烧录 `app.bin`。

#### 第二步　连接、核对并补齐素材

1. **准备设备。** 先备份同名自定义素材。等其他传输结束，退出桌面助手、烧录工具、串口终端和其他连接屏幕的网页。用 USB 数据线直连一块板，等屏幕正常启动。
2. **选择目录。** 点「选择 chipmoe 文件夹」，选解压目录里的 `assets/chipmoe`，里面应有 `font.otf`、`OFL.txt` 和 `gpt`。浏览器若提示上传文件夹，确认目录正确后允许读取。页面不会把文件上传到网站。
3. **核对设备。** 本地 21 项校验通过后，点「连接并核对」，在浏览器中选择运行串口（USB `303A:4001`）。Mac 上可能显示为 `USBAudio2.0 (cu.usbmodem…)`，末尾编号可能变化。点「连接」，核对设备尾号、目标构建和板上构建。右侧列出「一致」「缺失」「不同」。显示「21 / 21 一致」即可结束。
4. **写入差异项。** 确认列表后勾选同意框，点「写入差异项」。工具会再次核对设备，跳过内容一致的文件，补齐缺失项并**替换内容不同的同名文件**。保持供电、页面在前台，勿拔线。
5. **验收。** 进度到 100% 后，继续等待设备提交文件并回读。看到最终提示「21 / 21 一致」及写入、跳过的数量后再关闭页面。确认传输已结束后重新上电，打开电脑助手，检查中文、待机和唤醒动画。

#### 同步遇到问题

- **设备身份或固件版本不符。** Mac 离线助手会核对完整构建号，显示版本相同也可能不匹配。自编译请用原构建文件。若只剩整片镜像，保留它，向技术支持提供板上构建号、目标构建号和报错截图，不要跳过校验。
- **没有串口或设备忙。** 先结束其他传输，检查 USB 数据线、供电和串口占用。只选运行串口，勿选调试或下载口。
- **卡未就绪、`ERR no_sd` 或 `ERR not_fat32`。** 检查 TF 卡能否挂载、是否为可写的 FAT32。空卡建议预留至少 100 MiB，替换文件还需临时空间。先备份，勿抹掉只读驱动盘。
- **`ERR timeout`、传输中断或回读失败。** 保持供电，等页面停止，检查线缆和串口占用。用 1.0.1 重新点「连接并核对」。已匹配的文件会跳过，未完成的文件会从头传输。若再次报错，请停止写入，记录板上构建号、文件名和完整报错。

> 「只查构建号」只发送一次 `fw_info`。开关串口可能重置传输会话，查询可能清除一次升级失败标记。「连接并核对」可能触发固件恢复上次中断的文件。

### 使用读卡器时可单独下载 5.18 纯素材包

[Gitee 下载](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip) · [GitHub 下载](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/download/codex-assets-5.18/Codex-5.18-TF-assets.zip)（ZIP，75 MB） · [发行说明与 SHA-256 校验值](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/releases/tag/codex-assets-5.18)

仅当 TF 卡可取出且有读卡器时使用。关机取卡，插入读卡器。已通过 USB 同步的用户无需再复制。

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
