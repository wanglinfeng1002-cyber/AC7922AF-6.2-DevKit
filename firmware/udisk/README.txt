Sila USB 工具盘

Windows 10/11：双击根目录的「安装消息同步.cmd」，将 CodexPet 上位机安装到当前电脑。
安装完成后，它会自动寻找设备，推送本机 Codex 的会话消息和 Token 用量。以后登录 Windows 会自动启动。
首次安装需要联网下载 Python 依赖。电脑缺少 Python 时，脚本会尝试通过 winget 安装。
上位机连上后设备会隐藏本工具盘，这是正常现象。

macOS：运行 Mac/install.command 安装并注册登录自启。首次安装需要联网，以及带 Tk 8.6+ 的 Python 3.10+。步骤和辅助功能授权说明见 Mac/README.txt。
USB 副屏固件的 Windows 签名驱动仍在 Windows 目录，见 Windows/README.txt。
社区形象包可从原电脑的 ~/.codex/avatar_assets/ 复制。本盘只读。
