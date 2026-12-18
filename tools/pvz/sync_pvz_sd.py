#!/usr/bin/env python3
"""Sync angry_birds SD assets over USB CDC (HUSB1)."""

from __future__ import annotations

import argparse
import glob
import hashlib
import os
from pathlib import Path
import select
import struct
import time

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_SD_DIR = REPO_ROOT / "output" / "pvz_sd" / "pvz"
FILES = ("ab_bg.bin", "ab_spr.bin", "ab_bgm.bin")


def find_cdc_port() -> str:
    if os.name == "nt":
        raise RuntimeError("Windows 下请用 --port COM编号 明确指定设备")
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        raise RuntimeError("未找到 USB CDC 设备 (/dev/cu.usbmodem*)")
    if len(ports) != 1:
        raise RuntimeError(f"检测到多个串口，请用 --port 指定目标设备：{ports}")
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


class PosixCdc:
    def __init__(self, path: str):
        import fcntl
        import termios
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.ioctl(self.fd, termios.TIOCEXCL)
        except OSError:
            pass
        a = termios.tcgetattr(self.fd)
        a[0] = a[1] = a[3] = 0
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        a[4] = a[5] = termios.B115200
        a[6][termios.VMIN] = 0
        a[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.buf = bytearray()

    def close(self) -> None:
        if self.fd >= 0:
            os.close(self.fd)
            self.fd = -1

    def write_all(self, data: bytes, timeout: float = 15.0) -> None:
        view = memoryview(data)
        sent = 0
        end = time.monotonic() + timeout
        while sent < len(view):
            rem = end - time.monotonic()
            if rem <= 0:
                raise TimeoutError(f"USB write timeout at {sent}/{len(view)}")
            _, w, _ = select.select([], [self.fd], [], min(0.25, rem))
            if not w:
                continue
            try:
                n = os.write(self.fd, view[sent: sent + 1024])
            except BlockingIOError:
                continue
            if n <= 0:
                raise IOError("USB write returned 0")
            sent += n
            if sent < len(view):
                time.sleep(0.0004)

    def readline(self, timeout: float = 15.0) -> str:
        end = time.monotonic() + timeout
        while True:
            nl = self.buf.find(b"\n")
            if nl >= 0:
                line = bytes(self.buf[:nl]).decode("utf-8", errors="replace").strip()
                del self.buf[:nl + 1]
                if line.startswith("PVZ"):
                    return line
                continue
            rem = end - time.monotonic()
            if rem <= 0:
                raise TimeoutError("USB read timeout waiting for PVZ response")
            r, _, _ = select.select([self.fd], [], [], min(0.25, rem))
            if not r:
                continue
            chunk = os.read(self.fd, 4096)
            if chunk:
                self.buf.extend(chunk)


RawCdc = WindowsCdc if os.name == "nt" else PosixCdc


def load_assets(directory: Path) -> dict[str, bytes]:
    assets: dict[str, bytes] = {}
    for name in FILES:
        path = directory / name
        if not path.is_file():
            raise FileNotFoundError(f"缺少资源文件: {path}")
        data = path.read_bytes()
        magic = data[:4]
        if name.endswith("_bg.bin"):
            if len(data) != 20 + 1280 * 452 * 2 or struct.unpack_from("<4sIIII", data) != (b"PVZB", 1, 1, 1280, 452):
                raise ValueError(f"{name} 头部或长度错误")
        elif name.endswith("_spr.bin"):
            if magic != b"PVZS" or not 16 < len(data) <= 5 * 1024 * 1024:
                raise ValueError(f"{name} PVZS 错误")
        elif name.endswith("_bgm.bin"):
            if magic != b"PVZM" or not 52 < len(data) <= 1536 * 1024:
                raise ValueError(f"{name} PVZM 错误")
        assets[name] = data
    font = directory / "misans.ttf"
    if font.is_file():
        data = font.read_bytes()
        if not data.startswith(b"\x00\x01\x00\x00") or len(data) > 12 * 1024 * 1024:
            raise ValueError("MiSans 文件格式或大小异常")
        assets[font.name] = data
    return assets


def expect_status(line: str, tag: str, *required: str) -> None:
    parts = line.split()
    if not parts or parts[0] != tag or not all(key + "=1" in parts[1:] for key in required):
        raise RuntimeError(f"设备状态异常 ({tag}): {line}")


def sync_assets(cdc: RawCdc, assets: dict[str, bytes], force: bool) -> None:
    cdc.write_all(b"PVZPING\n")
    status = cdc.readline()
    expect_status(status, "PVZPONG", "sd")
    reload_needed = not {"bg=1", "art=1"}.issubset(status.split())
    for name, data in assets.items():
        digest = hashlib.sha256(data).hexdigest()
        if not force:
            cdc.write_all(f"PVZSTAT {name}\n".encode())
            parts = cdc.readline(timeout=30.0).split()
            if len(parts) != 4 or parts[:2] != ["PVZSTAT", name]:
                raise RuntimeError(f"Unexpected PVZSTAT: {parts}")
            if parts[2:] == [str(len(data)), digest]:
                print(f"Up-to-date: {name} ({len(data):,} B)")
                continue

        print(f"Uploading {name} ({len(data):,} B)...")
        t0 = time.monotonic()
        cdc.write_all(f"PVZPUT {name} {len(data)} {digest}\n".encode())
        parts = cdc.readline().split()
        if len(parts) != 2 or parts[0] != "PVZREADY" or not 0 < int(parts[1]) <= 32768:
            raise RuntimeError(f"PVZPUT rejected: {parts}")
        chunk_sz = int(parts[1])
        for off in range(0, len(data), chunk_sz):
            part = data[off:off + chunk_sz]
            cdc.write_all(part, timeout=20.0)
            end = off + len(part)
            expected = f"PVZACK {end}" if end < len(data) else f"PVZDONE {name} {end}"
            ack = cdc.readline(timeout=60.0)
            if ack != expected:
                raise RuntimeError(f"Expected {expected}, got {ack}")
        print(f"Done {name} in {time.monotonic() - t0:.1f}s")
        reload_needed = True

    if reload_needed:
        cdc.write_all(b"PVZRELOAD\n")
        expect_status(cdc.readline(timeout=30.0), "PVZRELOADED", "ok", "bg", "art")
    cdc.write_all(b"PVZPING\n")
    final = cdc.readline()
    expect_status(final, "PVZPONG", "sd", "bg", "art")
    print("FINAL ->", final)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port")
    parser.add_argument("--dir", type=Path, default=DEFAULT_SD_DIR)
    parser.add_argument("--force", action="store_true")
    args = parser.parse_args()
    assets = load_assets(args.dir)
    port_path = args.port or find_cdc_port()
    print(f"Using CDC port: {port_path}")
    cdc = RawCdc(port_path)
    try:
        sync_assets(cdc, assets, args.force)
    finally:
        cdc.close()


if __name__ == "__main__":
    main()
