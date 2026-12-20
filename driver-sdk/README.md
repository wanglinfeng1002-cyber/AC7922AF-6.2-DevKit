# Cover Desk AI SDK 1.0

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。
>
> **Source available for noncommercial use only.** Commercial use requires separate written permission. See the [license](LICENSE).

把任意 AI 的工作状态发送到 6.2 英寸 AI 工作台。Python 3.10+，基础调用只用标准库。**当前仅支持 Windows**，需要在本机运行 [Windows 整合驱动](https://frenix.cn/products/chipmoe-62/plays/#drivers) 1.8.0.26 或更高版本并开启同步（暂不支持 macOS，待 macOS 整合驱动确定 `AI-v1` 文件队列目录后再补充适配）。无需 API 密钥。使用本机文件队列，不监听网络端口，不接收固件写入、设备控制或任意原始串口命令。

## 快速试用

在设备管理器中核对 USB 父设备的实际 16 位序列号。将下面示例值替换为本机序列号。按当前固件选择页面，Codex 用 codex，Antigravity 用 gemini，CodeBuddy 用 codebuddy。卡片、游戏、Mac 副屏不使用此接口。

~~~powershell
python -m unittest -v test_coverdesk
python coverdesk.py 0123456789ABCDEF codex start
python coverdesk.py 0123456789ABCDEF codex busy --text "正在检查文件"
python coverdesk.py 0123456789ABCDEF codex usage --tokens 123
python coverdesk.py 0123456789ABCDEF codex done
~~~

~~~python
from coverdesk import send

def on_ai_event(serial, event):
    states = {"begin": "start", "running": "busy", "confirm": "wait",
              "complete": "done", "failed": "error"}
    return send(serial, "codex", states[event])
~~~

只在状态变化时调用。busy 可选单行提示，最多 480 个 UTF-8 字节。不要传入提示词、对话正文、凭据或隐私数据。usage 接受 0 至 2147483647 的累计 Token 数。发送结果 sent 表示驱动已完成串口写入，设备显示须另行验证。页面不符会拒绝，默认 5 秒超时，断线时不要自动重发过期动作。

## MCP stdio

在单独虚拟环境安装可选依赖，运行 python -m pip install "mcp>=1.9,<2"。在支持 MCP 的 AI 客户端中添加以下配置，按实际路径、页面和序列号修改。工具 coverdesk_status 只接受 start、busy、wait、done、error。

~~~json
{"mcpServers":{"coverdesk":{"command":"C:/venv/Scripts/python.exe","args":["D:/driver-sdk/mcp_server.py"],"env":{"COVERDESK_SERIAL":"0123456789ABCDEF","COVERDESK_PROVIDER":"codex"}}}}
~~~

## 第三方实现

每次调用将 UTF-8 JSON 对象写到当前用户 %LOCALAPPDATA%/CoverDesk/AI-v1/大写序列号/ 下。文件名为 19 位 Unix 纳秒时间戳、短横线、32 位小写十六进制随机数及 .tmp 后缀。写完原子更名为 .json。示例请求为 {"provider":"codex","state":"busy","text":"检查中","tokens":null}。文件不得超过 2048 字节。驱动校验并转换为 USB CDC v5 对应事件，写入同名 .ack，内容为 sent 或 rejected。调用者负责清理文件。15 秒过期。仅限同一可信 Windows 账户的本机程序，勿共享该目录。

## 许可

本目录的原创代码适用[非商业使用许可](LICENSE)。第三方依赖保留各自许可。