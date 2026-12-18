"""Mac USB 副屏管理模块（供 Codex 宠物屏 / AI 助手上位机复用）。

负责：
- 发现与管控原生 Swift 引擎 MacDisplayBridge（CGVirtualDisplay + ScreenCaptureKit + libusb + turbojpeg）
- 实时下发亮度、方向、帧率、画质、触摸开关等参数
- 解析结构化 JSON 状态并驱动 Tkinter 界面或后台静默模式
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Callable


MAC_DISPLAY_DEFAULTS = {
    "mac_display_auto_start": True,
    "mac_display_serial": "",
    "mac_display_transport": "wifi",
    "mac_display_host": "",
    "mac_display_wifi_ssid": "",
    "mac_display_fps": 60,
    "mac_display_quality": 80,
    "mac_display_brightness": 75,
    "mac_display_orientation": 0,
    "mac_display_rotation": 0,
    "mac_display_touch": True,
    "mac_display_hidpi": False,
    "mac_display_hybrid": True,
    "mac_display_placement": "auto",
}


def find_bridge_binary() -> Path | None:
    """按优先级查找已编译的 MacDisplayBridge 原生二进制。"""
    here = Path(__file__).resolve().parent
    candidates = [
        Path.home() / ".codex_pet_host" / "bin" / "MacDisplayBridge",
        here / ".build" / "release" / "MacDisplayBridge",
        here / ".build" / "debug" / "MacDisplayBridge",
    ]
    for path in candidates:
        if path.is_file() and os.access(path, os.X_OK):
            return path
    return None


def list_mac_display_devices() -> list[dict]:
    """查询当前 USB 在线的 Sila Mac Display (VID=0x3654, PID=0x4D44) 设备。"""
    binary = find_bridge_binary()
    if binary is None:
        return []
    try:
        proc = subprocess.run(
            [str(binary), "--list-devices"],
            capture_output=True,
            text=True,
            timeout=3.0,
            check=False,
        )
    except (OSError, subprocess.SubprocessError):
        return []
    for line in proc.stdout.splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            payload = json.loads(line)
        except json.JSONDecodeError:
            continue
        if payload.get("event") == "devices" and isinstance(payload.get("devices"), list):
            return payload["devices"]
    return []


def device_choices(devices: list[dict], preferred: str) -> tuple[dict[str, str], str]:
    """Keep explicit serial selection even across an empty USB/Wi-Fi enumeration."""
    automatic = "自动识别 Sila Mac Display"
    choices = {automatic: ""}
    selected = automatic
    for device in devices:
        serial = (device.get("serial") or "").strip()
        if not serial:
            continue  # A bus/address label cannot pin the bridge to a serial.
        transport = (device.get("transport") or "usb").lower()
        if transport == "wifi":
            ip = (device.get("ip") or "").strip()
            rssi = device.get("rssi")
            rssi_txt = f" {rssi}dBm" if rssi is not None else ""
            label = f"Wi-Fi {ip}{rssi_txt} [{serial}]"
        else:
            label = f"{device.get('product') or 'Sila Mac Display'} [{serial}]"
        choices[label] = serial
        if preferred.casefold() == serial.casefold() and selected == automatic:
            selected = label
    if preferred and selected == automatic:
        selected = f"等待指定设备 [{preferred}]"
        choices[selected] = preferred
    return choices, selected


def detect_current_mac_wifi_ssid() -> str:
    """读取本机当前连接的 Wi-Fi SSID（仅辅助预填，不读取密码）。"""
    if sys.platform != "darwin":
        return ""
    for cmd in (
        ["networksetup", "-getairportnetwork", "en0"],
        ["ipconfig", "getsummary", "en0"],
    ):
        try:
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=2.0, check=False)
        except (OSError, subprocess.SubprocessError):
            continue
        for line in proc.stdout.splitlines():
            if "Current Wi-Fi Network:" in line:
                ssid = line.split("Current Wi-Fi Network:", 1)[1].strip()
                if ssid:
                    return ssid
            if " SSID :" in line:
                ssid = line.split(" SSID :", 1)[1].strip()
                if ssid and ssid != "<redacted>":
                    return ssid
    return ""


def provision_board_wifi_cli(ssid: str, password: str, *, serial: str = "", host: str = "") -> tuple[bool, str]:
    """当副屏引擎未运行时，通过 MacDisplayBridge 一次性将 Wi-Fi 配置写入开发板 Flash。"""
    binary = find_bridge_binary()
    if binary is None:
        return False, "未找到 MacDisplayBridge"
    cmd = [str(binary), "--set-wifi-ssid", ssid, "--set-wifi-password", password]
    if serial:
        cmd.extend(["--serial", serial])
    if host:
        cmd.extend(["--host", host])
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=8.0, check=False)
    except (OSError, subprocess.SubprocessError) as exc:
        return False, str(exc)
    for line in proc.stdout.splitlines():
        try:
            ev = json.loads(line)
        except json.JSONDecodeError:
            continue
        if ev.get("event") == "wifi_saved":
            ok = bool(ev.get("ok"))
            msg = str(ev.get("message") or ("已写入开发板 Flash 并开始连接" if ok else "写入失败"))
            return ok, msg
    return proc.returncode == 0, ("已写入开发板 Flash" if proc.returncode == 0 else "设备未响应 Wi-Fi 配网指令")


class MacDisplayManager:
    """管理 MacDisplayBridge 子进程并通过 stdin/stdout JSON-line 实时双向通信。"""

    def __init__(
        self,
        on_event: Callable[[dict], None] | None = None,
        on_log: Callable[[str], None] | None = None,
    ) -> None:
        self._on_event = on_event
        self._on_log = on_log
        self._lock = threading.Lock()
        self._proc: subprocess.Popen | None = None
        self._reader_thread: threading.Thread | None = None
        self._stopping = False
        self._last_status: dict = {}

    def is_running(self) -> bool:
        with self._lock:
            return self._proc is not None and self._proc.poll() is None

    def last_status(self) -> dict:
        with self._lock:
            return dict(self._last_status)

    def _emit_log(self, text: str) -> None:
        if self._on_log:
            try:
                self._on_log(text)
            except Exception:
                pass

    def _emit_event(self, payload: dict) -> None:
        if self._on_event:
            try:
                self._on_event(payload)
            except Exception:
                pass

    def start(self, config: dict, *, virtual_only: bool = False) -> bool:
        if sys.platform != "darwin":
            self._emit_log("Mac 副屏仅支持 macOS 平台")
            return False

        binary = find_bridge_binary()
        if binary is None:
            self._emit_log("未找到 MacDisplayBridge，请先执行 tools/mac_display/build_bridge.sh 编译")
            return False

        with self._lock:
            if self._proc is not None and self._proc.poll() is None:
                return True
            self._stopping = False

            rot = int(config.get("mac_display_rotation", 180 if int(config.get("mac_display_orientation", 0)) else 0))
            if rot not in (0, 90, 180, 270):
                rot = 0
            cmd = [
                str(binary),
                "--transport", str(config.get("mac_display_transport", "wifi")),
                "--fps", str(int(config.get("mac_display_fps", 60))),
                "--quality", str(int(config.get("mac_display_quality", 80))),
                "--brightness", str(int(config.get("mac_display_brightness", 75))),
                "--rotation", str(rot),
                "--touch", "1" if config.get("mac_display_touch", True) else "0",
                "--hidpi", "1" if config.get("mac_display_hidpi", False) else "0",
                "--hybrid", "1" if config.get("mac_display_hybrid", True) else "0",
                "--placement", str(config.get("mac_display_placement", "auto")),
            ]
            serial = str(config.get("mac_display_serial") or "").strip()
            if serial:
                cmd.extend(["--serial", serial])
            host = str(config.get("mac_display_host") or "").strip()
            if host:
                cmd.extend(["--host", host])
            if virtual_only:
                cmd.append("--virtual-only")

            try:
                proc = subprocess.Popen(
                    cmd,
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    bufsize=1,
                )
            except OSError as exc:
                self._emit_log(f"启动 MacDisplayBridge 失败: {exc}")
                return False

            self._proc = proc
            self._reader_thread = threading.Thread(
                target=self._read_loop,
                args=(proc,),
                name="MacDisplayBridgeReader",
                daemon=True,
            )
            self._reader_thread.start()

        self._emit_log(f"已启动 Mac 副屏引擎 ({binary.name}{' [纯虚拟屏测试]' if virtual_only else ''})")
        return True

    def send_command(self, payload: dict) -> bool:
        with self._lock:
            proc = self._proc
            if proc is None or proc.poll() is not None or proc.stdin is None:
                return False
            try:
                proc.stdin.write(json.dumps(payload, ensure_ascii=False) + "\n")
                proc.stdin.flush()
                return True
            except OSError:
                return False

    def update_config(self, config: dict) -> bool:
        rot = int(config.get("mac_display_rotation", 180 if int(config.get("mac_display_orientation", 0)) else 0))
        if rot not in (0, 90, 180, 270):
            rot = 0
        return self.send_command({
            "cmd": "set_config",
            "transport": str(config.get("mac_display_transport", "wifi")),
            "host": str(config.get("mac_display_host") or "").strip(),
            "brightness": int(config.get("mac_display_brightness", 75)),
            "rotation": rot,
            "quality": int(config.get("mac_display_quality", 80)),
            "fps": int(config.get("mac_display_fps", 60)),
            "touch": bool(config.get("mac_display_touch", True)),
            "hidpi": bool(config.get("mac_display_hidpi", False)),
            "hybrid": bool(config.get("mac_display_hybrid", True)),
            "placement": str(config.get("mac_display_placement", "auto")),
        })

    def send_wifi_config(self, ssid: str, password: str) -> bool:
        return self.send_command({
            "cmd": "set_wifi",
            "ssid": ssid,
            "password": password,
        })

    def stop(self) -> None:
        with self._lock:
            self._stopping = True
            proc = self._proc
        if proc is None:
            return
        try:
            self.send_command({"cmd": "stop"})
        except Exception:
            pass
        try:
            proc.wait(timeout=2.5)
        except subprocess.TimeoutExpired:
            proc.terminate()
            try:
                proc.wait(timeout=1.5)
            except subprocess.TimeoutExpired:
                proc.kill()
        with self._lock:
            if self._proc is proc:
                self._proc = None
        self._emit_event({"event": "stopped"})

    def _read_loop(self, proc: subprocess.Popen) -> None:
        assert proc.stdout is not None
        try:
            for raw in proc.stdout:
                line = raw.strip()
                if not line:
                    continue
                try:
                    payload = json.loads(line)
                except json.JSONDecodeError:
                    self._emit_log(line)
                    continue
                event_type = payload.get("event")
                if event_type == "status":
                    with self._lock:
                        self._last_status = payload
                    self._emit_event(payload)
                elif event_type == "log":
                    self._emit_log(str(payload.get("message") or ""))
                elif event_type == "error":
                    self._emit_log("错误: " + str(payload.get("message") or ""))
                    self._emit_event(payload)
                elif event_type in ("hello", "key", "wifi_saved"):
                    self._emit_event(payload)
        finally:
            code = proc.wait()
            with self._lock:
                stopping = self._stopping
                if self._proc is proc:
                    self._proc = None
            if not stopping:
                self._emit_log(f"MacDisplayBridge 已退出 (code={code})")
            self._emit_event({"event": "stopped", "code": code})


def attach_mac_display_tab(
    notebook,
    host_app,
) -> dict:
    """将「Mac 副屏 (USB)」标签页挂载到 Codex 宠物屏上位机的 ttk.Notebook 上。"""
    import tkinter as tk
    from tkinter import scrolledtext, ttk

    cfg = host_app.config
    tab = ttk.Frame(notebook, padding=12)
    notebook.add(tab, text="Mac 副屏 (USB/Wi-Fi)")
    tab.columnconfigure(0, weight=1)
    tab.rowconfigure(4, weight=1)

    state_vars = {
        "serial": tk.StringVar(value=str(cfg.get("mac_display_serial") or "")),
        "transport": tk.StringVar(value=str(cfg.get("mac_display_transport", "wifi"))),
        "host": tk.StringVar(value=str(cfg.get("mac_display_host") or "")),
        "wifi_ssid": tk.StringVar(value=str(cfg.get("mac_display_wifi_ssid") or "")),
        "wifi_pwd": tk.StringVar(value=""),
        "fps": tk.IntVar(value=int(cfg.get("mac_display_fps", 60))),
        "quality": tk.IntVar(value=int(cfg.get("mac_display_quality", 80))),
        "brightness": tk.IntVar(value=int(cfg.get("mac_display_brightness", 75))),
        "rotation": tk.IntVar(value=int(cfg.get("mac_display_rotation", 180 if int(cfg.get("mac_display_orientation", 0)) else 0))),
        "touch": tk.BooleanVar(value=bool(cfg.get("mac_display_touch", True))),
        "hidpi": tk.BooleanVar(value=bool(cfg.get("mac_display_hidpi", False))),
        "hybrid": tk.BooleanVar(value=bool(cfg.get("mac_display_hybrid", True))),
        "placement": tk.StringVar(value=str(cfg.get("mac_display_placement", "auto"))),
        "auto_start": tk.BooleanVar(value=bool(cfg.get("mac_display_auto_start", True))),
        "status": tk.StringVar(value="未启动（支持 USB 2.0 HS + Wi-Fi 无线副屏）"),
        "metrics": tk.StringVar(value="虚拟屏: -   |   帧率: - FPS   |   带宽: - kbps   |   解码: - ms"),
    }

    device_frame = ttk.LabelFrame(tab, text="副屏设备 (1280×452 · USB 2.0 HS / Wi-Fi 无线双模)", padding=10)
    device_frame.grid(row=0, column=0, sticky="ew", pady=(0, 10))
    device_frame.columnconfigure(1, weight=1)

    ttk.Label(device_frame, text="目标设备").grid(row=0, column=0, sticky="w", padx=(0, 8))
    device_combo = ttk.Combobox(device_frame, textvariable=state_vars["serial"], state="readonly")
    device_combo.grid(row=0, column=1, sticky="ew")
    refresh_btn = ttk.Button(device_frame, text="刷新设备")
    refresh_btn.grid(row=0, column=2, padx=(8, 0))

    ttk.Label(device_frame, textvariable=state_vars["status"]).grid(
        row=1, column=0, columnspan=3, sticky="w", pady=(8, 0)
    )
    ttk.Label(device_frame, textvariable=state_vars["metrics"]).grid(
        row=2, column=0, columnspan=3, sticky="w", pady=(4, 0)
    )

    opts = ttk.LabelFrame(tab, text="显示与交互参数（实时生效）", padding=10)
    opts.grid(row=1, column=0, sticky="ew", pady=(0, 10))
    opts.columnconfigure(1, weight=1)
    opts.columnconfigure(3, weight=1)

    ttk.Label(opts, text="背光亮度 (%)").grid(row=0, column=0, sticky="w", padx=(0, 8))
    brightness_scale = tk.Scale(
        opts, from_=0, to=100, orient="horizontal",
        variable=state_vars["brightness"], showvalue=True, length=180,
    )
    brightness_scale.grid(row=0, column=1, sticky="ew", padx=(0, 16))

    ttk.Label(opts, text="JPEG 画质").grid(row=0, column=2, sticky="w", padx=(0, 8))
    quality_scale = tk.Scale(
        opts, from_=45, to=95, orient="horizontal",
        variable=state_vars["quality"], showvalue=True, length=180,
    )
    quality_scale.grid(row=0, column=3, sticky="ew")

    ttk.Label(opts, text="目标帧率 (FPS)").grid(row=1, column=0, sticky="w", padx=(0, 8), pady=(8, 0))
    fps_combo = ttk.Combobox(opts, textvariable=state_vars["fps"], values=(30, 45, 60), state="readonly", width=10)
    fps_combo.grid(row=1, column=1, sticky="w", pady=(8, 0))

    ttk.Label(opts, text="屏幕旋转角度").grid(row=1, column=2, sticky="w", padx=(0, 8), pady=(8, 0))
    rot_labels = {
        "0° 标准横屏 (默认)": 0,
        "90° 竖屏 (顺时针)": 90,
        "180° 倒置横屏": 180,
        "270° 竖屏 (逆时针)": 270,
    }
    rot_rev = {v: k for k, v in rot_labels.items()}
    ori_var_label = tk.StringVar(
        value=rot_rev.get(state_vars["rotation"].get(), "0° 标准横屏 (默认)")
    )
    ori_combo = ttk.Combobox(opts, textvariable=ori_var_label, values=list(rot_labels.keys()), state="readonly", width=20)
    ori_combo.grid(row=1, column=3, sticky="w", pady=(8, 0))

    ttk.Label(opts, text="扩展排列位置").grid(row=2, column=0, sticky="w", padx=(0, 8), pady=(8, 0))
    place_labels = {
        "跟随系统设置排列 (推荐)": "auto",
        "主屏右侧 (程序坞留主屏)": "right",
        "主屏左侧 (程序坞留主屏)": "left",
        "主屏正下方 (程序坞会下移)": "below",
    }
    place_rev = {v: k for k, v in place_labels.items()}
    place_var_label = tk.StringVar(value=place_rev.get(state_vars["placement"].get(), "跟随系统设置排列 (推荐)"))
    place_combo = ttk.Combobox(opts, textvariable=place_var_label, values=list(place_labels.keys()), state="readonly", width=20)
    place_combo.grid(row=2, column=1, sticky="w", pady=(8, 0))

    ttk.Label(opts, text="连接模式").grid(row=2, column=2, sticky="w", padx=(0, 8), pady=(8, 0))
    xport_labels = {
        "自动 (优先USB，拔线切Wi-Fi)": "auto",
        "仅 USB (有线)": "usb",
        "仅 Wi-Fi (无线)": "wifi",
    }
    xport_rev = {v: k for k, v in xport_labels.items()}
    xport_var_label = tk.StringVar(value=xport_rev.get(state_vars["transport"].get(), "自动 (优先USB，拔线切Wi-Fi)"))
    xport_combo = ttk.Combobox(opts, textvariable=xport_var_label, values=list(xport_labels.keys()), state="readonly", width=24)
    xport_combo.grid(row=2, column=3, sticky="w", pady=(8, 0))

    checks = ttk.Frame(opts)
    checks.grid(row=3, column=0, columnspan=4, sticky="ew", pady=(10, 0))
    ttk.Checkbutton(checks, text="启用触摸回传（点击/拖拽）", variable=state_vars["touch"]).grid(row=0, column=0, sticky="w")
    ttk.Checkbutton(checks, text="小块无损 RGB565（文字锐利）", variable=state_vars["hybrid"]).grid(row=0, column=1, sticky="w", padx=(16, 0))
    ttk.Checkbutton(checks, text="HiDPI 2x 缩放", variable=state_vars["hidpi"]).grid(row=0, column=2, sticky="w", padx=(16, 0))
    ttk.Checkbutton(checks, text="后台自动监听并启停副屏", variable=state_vars["auto_start"]).grid(row=1, column=0, columnspan=2, sticky="w", pady=(6, 0))

    wifi_frame = ttk.LabelFrame(tab, text="无线 Wi-Fi 配网（插 USB 一键写入开发板 Flash，拔线纯供电自动无线连接）", padding=10)
    wifi_frame.grid(row=2, column=0, sticky="ew", pady=(0, 10))
    wifi_frame.columnconfigure(1, weight=1)
    wifi_frame.columnconfigure(3, weight=1)

    ttk.Label(wifi_frame, text="2.4G Wi-Fi").grid(row=0, column=0, sticky="w", padx=(0, 6))
    ttk.Entry(wifi_frame, textvariable=state_vars["wifi_ssid"]).grid(row=0, column=1, sticky="ew", padx=(0, 8))
    ttk.Label(wifi_frame, text="密码").grid(row=0, column=2, sticky="w", padx=(0, 6))
    ttk.Entry(wifi_frame, textvariable=state_vars["wifi_pwd"], show="*").grid(row=0, column=3, sticky="ew", padx=(0, 8))
    read_ssid_btn = ttk.Button(wifi_frame, text="读本机Wi-Fi")
    read_ssid_btn.grid(row=0, column=4, padx=(0, 6))
    save_wifi_btn = ttk.Button(wifi_frame, text="写入开发板")
    save_wifi_btn.grid(row=0, column=5)

    ttk.Label(wifi_frame, text="指定IP(可选)").grid(row=1, column=0, sticky="w", padx=(0, 6), pady=(8, 0))
    host_entry = ttk.Entry(wifi_frame, textvariable=state_vars["host"])
    host_entry.grid(row=1, column=1, sticky="ew", padx=(0, 8), pady=(8, 0))
    ttk.Label(wifi_frame, text="留空则自动局域网发现；切换 IP 后自动重连").grid(
        row=1, column=2, columnspan=4, sticky="w", pady=(8, 0)
    )

    actions = ttk.Frame(tab)
    actions.grid(row=3, column=0, sticky="ew", pady=(0, 10))
    start_btn = ttk.Button(actions, text="启动 Mac 副屏")
    start_btn.grid(row=0, column=0, sticky="w")
    stop_btn = ttk.Button(actions, text="停止副屏", state="disabled")
    stop_btn.grid(row=0, column=1, sticky="w", padx=(8, 0))
    virtual_btn = ttk.Button(actions, text="无硬件测试虚拟屏")
    virtual_btn.grid(row=0, column=2, sticky="w", padx=(16, 0))

    log_frame = ttk.LabelFrame(tab, text="副屏日志", padding=8)
    log_frame.grid(row=4, column=0, sticky="nsew")
    log_frame.columnconfigure(0, weight=1)
    log_frame.rowconfigure(0, weight=1)
    log_box = scrolledtext.ScrolledText(log_frame, height=10, wrap="word")
    log_box.grid(row=0, column=0, sticky="nsew")
    log_box.configure(state="disabled")

    serial_map: dict[str, str] = {"自动识别 Sila Mac Display": ""}

    def append_md_log(msg: str) -> None:
        ts = time.strftime("%H:%M:%S")
        def _do() -> None:
            try:
                log_box.configure(state="normal")
                log_box.insert("end", f"[{ts}] {msg}\n")
                line_count = int(log_box.index("end-1c").split(".")[0])
                if line_count > 1000:
                    log_box.delete("1.0", f"{line_count - 1000}.0")
                log_box.see("end")
                log_box.configure(state="disabled")
            except Exception:
                pass
        try:
            host_app.root.after(0, _do)
        except Exception:
            pass

    def collect_md_config() -> dict:
        selected_label = state_vars["serial"].get()
        serial_val = serial_map.get(selected_label, "")
        rot_val = rot_labels.get(ori_var_label.get(), 0)
        state_vars["rotation"].set(rot_val)
        place_val = place_labels.get(place_var_label.get(), "auto")
        state_vars["placement"].set(place_val)
        xport_val = xport_labels.get(xport_var_label.get(), "auto")
        state_vars["transport"].set(xport_val)
        return {
            "mac_display_auto_start": bool(state_vars["auto_start"].get()),
            "mac_display_serial": serial_val,
            "mac_display_transport": xport_val,
            "mac_display_host": state_vars["host"].get().strip(),
            "mac_display_wifi_ssid": state_vars["wifi_ssid"].get().strip(),
            "mac_display_fps": int(state_vars["fps"].get() or 60),
            "mac_display_quality": int(state_vars["quality"].get() or 80),
            "mac_display_brightness": int(state_vars["brightness"].get()),
            "mac_display_orientation": 1 if rot_val == 180 else 0,
            "mac_display_rotation": rot_val,
            "mac_display_touch": bool(state_vars["touch"].get()),
            "mac_display_hidpi": bool(state_vars["hidpi"].get()),
            "mac_display_hybrid": bool(state_vars["hybrid"].get()),
            "mac_display_placement": place_val,
        }

    def on_bridge_event(ev: dict) -> None:
        etype = ev.get("event")
        def _update() -> None:
            try:
                if etype == "status":
                    connected = bool(ev.get("connected"))
                    vonly = bool(ev.get("virtual_only"))
                    did = ev.get("display_id", 0)
                    serial = ev.get("serial") or ""
                    if vonly:
                        state_vars["status"].set(f"纯虚拟屏测试运行中（Display ID={did}）")
                    elif connected:
                        xport = str(ev.get("transport") or "usb").lower()
                        host_ip = str(ev.get("host") or "")
                        if xport == "wifi":
                            state_vars["status"].set(f"已连接 Wi-Fi 无线副屏 {host_ip or serial}（Display ID={did}）")
                        else:
                            state_vars["status"].set(f"已连接 USB 副屏 {serial or '3654:4D44'}（Display ID={did}）")
                    else:
                        state_vars["status"].set("监听中：请连接 USB 线，或确保开发板已连入同一 2.4G Wi-Fi")
                    live_rot = ev.get("rotation")
                    if live_rot in rot_rev and state_vars["rotation"].get() != live_rot:
                        state_vars["rotation"].set(live_rot)
                        ori_var_label.set(rot_rev[live_rot])
                    state_vars["metrics"].set(
                        f"虚拟屏: #{did} ({live_rot if live_rot is not None else 0}°)   |   主机/设备: {ev.get('fps', 0)}/{ev.get('device_fps', 0)} FPS"
                        f"   |   带宽: {ev.get('kbps', 0)} kbps   |   编码/发送/板端: {ev.get('encode_ms', 0)}/{ev.get('send_ms', 0)}/{ev.get('device_decode_ms', 0)} ms"
                        f"   |   模式: {ev.get('mode', '-')}"
                    )
                elif etype == "wifi_saved":
                    ok = bool(ev.get("ok"))
                    msg = str(ev.get("message") or ("开发板已保存 Wi-Fi 配置并开始连接" if ok else "写入开发板 Wi-Fi 失败"))
                    append_md_log(msg)
                elif etype == "stopped":
                    state_vars["status"].set("已停止")
                    start_btn.configure(state="normal")
                    virtual_btn.configure(state="normal")
                    stop_btn.configure(state="disabled")
            except Exception:
                pass
        try:
            host_app.root.after(0, _update)
        except Exception:
            pass

    manager = MacDisplayManager(on_event=on_bridge_event, on_log=append_md_log)

    def refresh_devices() -> None:
        devices = list_mac_display_devices()
        prev_val = state_vars["serial"].get()
        prev_serial = serial_map.get(prev_val, prev_val)
        choices, selected = device_choices(devices, prev_serial)
        serial_map.clear()
        serial_map.update(choices)
        device_combo["values"] = list(choices)
        state_vars["serial"].set(selected)
        if devices:
            append_md_log(f"发现 {len(devices)} 台 Mac 副屏设备")
        else:
            append_md_log("未发现 VID=0x3654 PID=0x4D44 副屏设备（请确认已刷入 mac_display 固件）")

    def push_live_config(*_args) -> None:
        md_cfg = collect_md_config()
        host_app.config.update(md_cfg)
        if manager.is_running():
            manager.update_config(md_cfg)

    def start_display(virtual_only: bool = False) -> None:
        md_cfg = collect_md_config()
        host_app.config.update(md_cfg)
        if manager.start(md_cfg, virtual_only=virtual_only):
            start_btn.configure(state="disabled")
            virtual_btn.configure(state="disabled")
            stop_btn.configure(state="normal")
            state_vars["status"].set("正在启动副屏引擎...")

    def stop_display() -> None:
        manager.stop()

    refresh_btn.configure(command=refresh_devices)
    start_btn.configure(command=lambda: start_display(False))
    virtual_btn.configure(command=lambda: start_display(True))
    stop_btn.configure(command=stop_display)

    slider_timer = None

    def schedule_slider_update(_value) -> None:
        nonlocal slider_timer
        if slider_timer is not None:
            host_app.root.after_cancel(slider_timer)
        slider_timer = host_app.root.after(80, push_live_config)

    brightness_scale.configure(command=schedule_slider_update)
    quality_scale.configure(command=schedule_slider_update)
    def select_device(_event) -> None:
        md_cfg = collect_md_config()
        host_app.config.update(md_cfg)
        if manager.is_running():
            append_md_log("目标设备已保存，停止并重新启动副屏后生效")

    device_combo.bind("<<ComboboxSelected>>", select_device)
    def read_local_wifi() -> None:
        ssid = detect_current_mac_wifi_ssid()
        if ssid:
            state_vars["wifi_ssid"].set(ssid)
            append_md_log(f"已读取本机当前 Wi-Fi: {ssid}（请确认路由器开启 2.4GHz）")
        else:
            append_md_log("未能自动读取本机 Wi-Fi 名称，请手动输入 2.4GHz Wi-Fi 名称")

    def save_wifi_to_board() -> None:
        ssid = state_vars["wifi_ssid"].get().strip()
        pwd = state_vars["wifi_pwd"].get()
        md_cfg = collect_md_config()
        host_app.config.update(md_cfg)
        if manager.is_running():
            if manager.send_wifi_config(ssid, pwd):
                append_md_log(f"正在通过当前连接写入 Wi-Fi 配置 (SSID={ssid or '<清空>'})...")
            else:
                append_md_log("发送 Wi-Fi 配置失败，请确认设备已连接")
            return
        append_md_log(f"正在通过 USB 写入 Wi-Fi 配置 (SSID={ssid or '<清空>'})...")
        def _worker() -> None:
            ok, msg = provision_board_wifi_cli(
                ssid, pwd,
                serial=md_cfg.get("mac_display_serial", ""),
                host=md_cfg.get("mac_display_host", ""),
            )
            append_md_log(("✅ " if ok else "❌ ") + msg)
        threading.Thread(target=_worker, daemon=True).start()

    read_ssid_btn.configure(command=read_local_wifi)
    save_wifi_btn.configure(command=save_wifi_to_board)
    xport_combo.bind("<<ComboboxSelected>>", push_live_config)
    host_entry.bind("<Return>", push_live_config)
    host_entry.bind("<FocusOut>", push_live_config)
    fps_combo.bind("<<ComboboxSelected>>", push_live_config)
    ori_combo.bind("<<ComboboxSelected>>", push_live_config)
    place_combo.bind("<<ComboboxSelected>>", push_live_config)
    for k in ("touch", "hidpi", "hybrid", "auto_start"):
        state_vars[k].trace_add("write", push_live_config)

    refresh_devices()
    if state_vars["auto_start"].get() and find_bridge_binary() is not None:
        host_app.root.after(600, lambda: start_display(False))

    return {
        "manager": manager,
        "collect_config": collect_md_config,
        "stop": stop_display,
    }
