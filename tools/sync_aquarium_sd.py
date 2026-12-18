#!/usr/bin/env python3
"""Sync Aquarium SD-card assets to AC7922AF DevKit over USB CDC (HUSB1).

Usage:
    python3 tools/sync_aquarium_sd.py [--port /dev/cu.usbmodem...] [--dir output/aquarium_sd/aquarium] [--force]
"""

from __future__ import annotations

import argparse
import glob
import hashlib
import os
from pathlib import Path
import select
import subprocess
import sys
import time

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_SD_DIR = REPO_ROOT / "output" / "aquarium_sd" / "aquarium"

SD_ASSET_ORDER = (
    *(f"scene{i}{wing}.bin" for wing in ("", "r", "s") for i in range(12, 19)),
    "fish25d.bin",
    "species.bin",
    "benthic.bin",
    "shark.bin",
    "fish.bin",
    "dave.bin",
    "mermaid.bin",
    "dance.bin",
    "misans.ttf",
)


def find_cdc_port() -> str:
    if os.name == "nt":
        raise RuntimeError("Windows 下请用 --port 指定已核对的设备串口")
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if len(ports) != 1:
        raise RuntimeError(f"请用 --port 指定设备串口，当前候选为 {ports}")
    return ports[0]


class WindowsCdc:
    def __init__(self, path: str):
        import serial
        self.stream = serial.Serial(path, 115200, timeout=15, write_timeout=15)

    def close(self):
        self.stream.close()

    def write_all(self, data, timeout=15):
        self.stream.write_timeout = timeout
        if self.stream.write(data) != len(data):
            raise TimeoutError("串口写入不完整")

    def readline(self, timeout=15):
        self.stream.timeout = timeout
        data = self.stream.read_until(b"\n", 16384)
        if not data.endswith(b"\n"):
            raise TimeoutError("设备应答不完整")
        return data.decode("utf-8").strip()

    def drain(self, duration: float = 0.08):
        time.sleep(duration)
        self.stream.reset_input_buffer()


class PosixCdc:
    def __init__(self, path: str):
        import fcntl
        import termios
        self.path = path
        try:
            holders = subprocess.check_output(["lsof", "-t", path], text=True, stderr=subprocess.DEVNULL).strip()
        except Exception:
            holders = ""
        if holders:
            raise RuntimeError(
                f"串口 {path} 正被其他进程占用 (PID={holders.replace(chr(10), ',')})，"
                f"请先暂停占用进程（如 pm2 stop CodexPetHost）后再同步。"
            )
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.ioctl(self.fd, termios.TIOCEXCL)
        except OSError:
            pass
        attrs = termios.tcgetattr(self.fd)
        # Raw 8N1, no echo, no flow control
        attrs[0] = 0
        attrs[1] = 0
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        attrs[3] = 0
        attrs[4] = termios.B115200
        attrs[5] = termios.B115200
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self._buf = bytearray()

    def close(self) -> None:
        if self.fd >= 0:
            os.close(self.fd)
            self.fd = -1

    def write_all(self, data: bytes, timeout: float = 10.0) -> None:
        view = memoryview(data)
        sent = 0
        deadline = time.monotonic() + timeout
        while sent < len(view):
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"USB write timeout at {sent}/{len(view)} bytes")
            _, writable, _ = select.select([], [self.fd], [], min(0.25, remaining))
            if not writable:
                continue
            try:
                n = os.write(self.fd, view[sent: sent + 1024])
            except BlockingIOError:
                continue
            if n <= 0:
                raise IOError("USB write returned 0")
            sent += n
            if sent < len(view):
                time.sleep(0.0015)

    def readline(self, timeout: float = 10.0) -> str:
        deadline = time.monotonic() + timeout
        while True:
            nl = self._buf.find(b"\n")
            if nl >= 0:
                line = bytes(self._buf[:nl]).decode("utf-8", errors="replace").strip("\r")
                del self._buf[: nl + 1]
                if not line:
                    continue
                return line
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"USB read timeout (buffered={bytes(self._buf)!r})")
            readable, _, _ = select.select([self.fd], [], [], min(0.2, remaining))
            if not readable:
                continue
            try:
                chunk = os.read(self.fd, 4096)
            except BlockingIOError:
                continue
            if not chunk:
                time.sleep(0.01)
                continue
            self._buf.extend(chunk)

    def drain(self, duration: float = 0.08) -> None:
        deadline = time.monotonic() + duration
        while time.monotonic() < deadline:
            r, _, _ = select.select([self.fd], [], [], 0.02)
            if not r:
                break
            try:
                chunk = os.read(self.fd, 4096)
                if not chunk:
                    break
            except BlockingIOError:
                break
        self._buf.clear()


RawCdcPort = WindowsCdc if os.name == "nt" else PosixCdc


def sync_file(port: RawCdcPort, name: str, path: Path, force: bool) -> bool:
    data = path.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    size = len(data)

    if not force:
        port.write_all(f"AQSTAT {name}\n".encode("ascii"))
        stat_line = port.readline(timeout=70.0 if name == "misans.ttf" else 30.0)
        if not stat_line.startswith(f"AQSTAT {name} "):
            raise RuntimeError(f"Unexpected AQSTAT response: {stat_line!r}")
        parts = stat_line.split()
        if len(parts) == 4 and parts[0] == "AQSTAT" and parts[1] == name:
            if int(parts[2]) == size and parts[3].lower() == sha:
                print(f"  [SKIP] {name:12s} ({size:9d} B) SHA-256 already matches SD")
                return False

    t0 = time.monotonic()
    port.write_all(f"AQPUT {name} {size} {sha}\n".encode("ascii"))
    ready = port.readline(timeout=10.0)
    if not ready.startswith("AQREADY"):
        raise RuntimeError(f"Device rejected AQPUT {name}: {ready!r}")
    chunk_size = int(ready.split()[1]) if len(ready.split()) >= 2 else 32768

    offset = 0
    while offset < size:
        end = min(size, offset + chunk_size)
        port.write_all(data[offset:end], timeout=15.0)
        offset = end
        resp = port.readline(timeout=120.0 if end == len(data) else 20.0)
        if offset < size:
            if not resp.startswith("AQACK "):
                raise RuntimeError(f"Unexpected ACK for {name} at {offset}/{size}: {resp!r}")
            ack_off = int(resp.split()[1])
            if ack_off != offset:
                raise RuntimeError(f"Offset mismatch for {name}: host={offset} dev={ack_off}")
        else:
            if not resp.startswith("AQDONE "):
                raise RuntimeError(f"Finalize failed for {name}: {resp!r}")

    dt = max(0.001, time.monotonic() - t0)
    kbps = (size / 1024.0) / dt
    print(f"  [SYNC] {name:12s} ({size:9d} B) OK in {dt:.2f}s ({kbps:.0f} KiB/s)")
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description="Sync Aquarium assets to AC7922AF SD card via USB CDC")
    parser.add_argument("--port", default=None, help="USB CDC serial device path")
    parser.add_argument("--dir", type=Path, default=DEFAULT_SD_DIR, help="Staged aquarium SD directory")
    parser.add_argument("--force", action="store_true", help="Re-upload even when SHA-256 matches")
    parser.add_argument("--no-reload", action="store_true", help="Skip AQRELOAD after upload")
    args = parser.parse_args()

    sd_dir: Path = args.dir.resolve()
    if not sd_dir.is_dir():
        raise RuntimeError(f"找不到素材目录: {sd_dir}")

    files = []
    for name in SD_ASSET_ORDER:
        p = sd_dir / name
        if not p.is_file():
            raise RuntimeError(f"缺少必要素材文件: {p}")
        files.append((name, p))

    font_file = sd_dir / "misans.ttf"
    font_size = font_file.stat().st_size
    with font_file.open("rb") as font:
        if not 2 * 1024 * 1024 < font_size <= 12 * 1024 * 1024 or font.read(4) != b"\0\1\0\0":
            raise RuntimeError("鱼缸 TF 卡需使用完整的 MiSans Medium TTF 字体")

    port_path = args.port or find_cdc_port()
    print(f"Connecting to {port_path} ...")
    port = RawCdcPort(port_path)
    try:
        port.drain(0.15)
        port.write_all(b"AQABORT\n")
        time.sleep(0.1)
        port.drain(0.15)
        port.write_all(b"AQPING\n")
        pong = port.readline(timeout=5.0)
        print(f"Device: {pong}")
        if not pong.startswith("AQPONG "):
            raise RuntimeError(f"Unexpected AQPING response: {pong!r}")
        if "sd=1" not in pong:
            raise RuntimeError(f"SD card is not ready on device: {pong}")
        if "font_bytes=" not in pong:
            raise RuntimeError("请先烧录支持完整 TF 字体的七场景固件")

        t_all = time.monotonic()
        uploaded = 0
        total_bytes = 0
        for name, p in files:
            changed = False
            for attempt in range(1, 4):
                try:
                    changed = sync_file(port, name, p, force=args.force)
                    break
                except (RuntimeError, TimeoutError, OSError) as exc:
                    if attempt >= 3:
                        raise
                    print(f"  [RETRY {attempt}/3] {name}: {exc}")
                    port.close()
                    time.sleep(0.5)
                    port = RawCdcPort(port_path)
                    port.drain(0.15)
                    port.write_all(b"AQABORT\n")
                    time.sleep(0.15)
                    port.drain(0.15)
                    port.write_all(b"AQPING\n")
                    pong_retry = port.readline(timeout=5.0)
                    if not pong_retry.startswith("AQPONG "):
                        raise RuntimeError(f"Device did not recover on retry: {pong_retry!r}")
            if changed:
                uploaded += 1
                total_bytes += p.stat().st_size
                time.sleep(0.15)

        dt_all = time.monotonic() - t_all
        print(f"Sync complete: {uploaded}/{len(files)} file(s) written ({total_bytes / 1024.0:.1f} KiB) in {dt_all:.2f}s")

        if not args.no_reload:
            port.write_all(b"AQRELOAD\n")
            reloaded = port.readline(timeout=45.0)
            print(f"Reload: {reloaded}")
            fields = reloaded.split()
            if fields[:1] != ["AQRELOADED"] or not {"sd=9/9", "font=sd", "layers=2"}.issubset(fields):
                raise RuntimeError(f"AQRELOAD failed: {reloaded!r}")
            port.write_all(b"AQPING\n")
            active = port.readline(timeout=10.0)
            if not {"sd=1", "font=sd", f"font_bytes={font_size}"}.issubset(active.split()):
                raise RuntimeError(f"完整 TF 字体未生效，设备返回 {active!r}")
        return 0
    finally:
        port.close()


if __name__ == "__main__":
    sys.exit(main())
