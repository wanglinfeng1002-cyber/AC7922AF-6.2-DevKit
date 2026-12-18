"""可选 MCP stdio 适配。设备和页面由本机用户固定，模型只选择状态。"""
import os
from mcp.server.fastmcp import FastMCP
from coverdesk import send

app = FastMCP("Cover Desk")
serial = os.environ["COVERDESK_SERIAL"]
provider = os.environ["COVERDESK_PROVIDER"]


@app.tool()
def coverdesk_status(state: str) -> str:
    """显示 AI 工作状态。只允许 start、busy、wait、done、error，不发送对话。"""
    if state not in ("start", "busy", "wait", "done", "error"):
        raise ValueError("不支持该状态")
    return send(serial, provider, state)


if __name__ == "__main__":
    app.run(transport="stdio")
