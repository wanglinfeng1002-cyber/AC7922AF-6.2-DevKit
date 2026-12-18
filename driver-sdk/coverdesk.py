"""Cover Desk AI SDK。仅允许向指定设备发送状态和显式选择的短文本。"""
import argparse
from datetime import datetime
import json
import os
from pathlib import Path
import re
import time
import uuid

PROVIDERS = ("codex", "gemini", "codebuddy")
STATES = {"start": "task_started", "busy": "reasoning", "wait": "await_user",
          "done": "task_complete", "error": "failed", "usage": "token_count"}


def message(provider, state, text="", tokens=None):
    if provider not in PROVIDERS or state not in STATES:
        raise ValueError("不支持的设备页面或状态")
    if type(text) is not str or len(text.encode()) > 480 or any(ord(c) < 32 for c in text):
        raise ValueError("单行正文最多 480 个 UTF-8 字节")
    event = dict(type=STATES[state], v=5, provider=provider, time=datetime.now().strftime("%H:%M"))
    if text:
        if state != "busy":
            raise ValueError("仅 busy 支持自定义状态文字")
        event["text"] = text
    if state == "usage":
        if type(tokens) is not int or not 0 <= tokens <= 2**31 - 1:
            raise ValueError("用量必须是非负的 32 位有符号整数")
        event["total_tokens"] = tokens
    elif tokens is not None:
        raise ValueError("仅 usage 接受 tokens")
    return event


def inbox(serial):
    if not isinstance(serial, str) or not re.fullmatch("[0-9a-fA-F]{16}", serial):
        raise ValueError("请指定实际设备的 16 位 USB 序列号")
    root = os.environ.get("LOCALAPPDATA")
    if not root:
        raise RuntimeError("此接入方式要求本机运行 Windows 整合驱动")
    return Path(root) / "CoverDesk" / "AI-v1" / serial.upper()


def send(serial, provider, state, text="", tokens=None, *, timeout=5):
    """通过整合驱动写入，成功表示串口已发送，不表示已经送屏。"""
    message(provider, state, text, tokens)
    if not 0 < timeout <= 15:
        raise ValueError("超时时间须大于 0 且不超过 15 秒")
    folder = inbox(serial)
    folder.mkdir(exist_ok=True, parents=True)
    path = folder / (str(time.time_ns()) + "-" + uuid.uuid4().hex + ".json")
    temp = path.with_suffix(".tmp")
    receipt = path.with_suffix(".ack")
    data = dict(provider=provider, state=state, text=text, tokens=tokens)
    end = time.monotonic() + timeout
    try:
        temp.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
        temp.replace(path)
        while time.monotonic() < end:
            try:
                result = receipt.read_text("ascii")
            except FileNotFoundError:
                time.sleep(.05)
                continue
            if result == "sent":
                return result
            raise RuntimeError("驱动拒绝请求，请核对设备当前 AI 页面和 SDK 版本")
        raise TimeoutError("未收到串口回执，请检查设备、驱动版本及同步开关")
    finally:
        for f in (temp, path, receipt):
            f.unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial")
    parser.add_argument("provider", choices=PROVIDERS)
    parser.add_argument("state", choices=STATES)
    parser.add_argument("--text", default="")
    parser.add_argument("--tokens", type=int)
    print(send(**vars(parser.parse_args())))
