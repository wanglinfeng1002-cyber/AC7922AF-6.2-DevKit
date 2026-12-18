#!/usr/bin/env python3
"""Sync PvZ SD-card assets (bg.bin, sprites.bin) over USB CDC (HUSB1)."""

from __future__ import annotations

import argparse
import ctypes
import glob
import hashlib
import os
from pathlib import Path
import re
import select
import struct
import time

if os.name != "nt":
    import fcntl
    import termios
else:
    fcntl = None
    termios = None

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_SD_DIR = REPO_ROOT / "output" / "pvz_sd" / "pvz"
FILES = ("bg.bin", "sprites.bin", "bgm.bin")


def find_cdc_port() -> str:
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        raise RuntimeError("未找到 USB CDC 设备 (/dev/cu.usbmodem*)")
    if len(ports) != 1:
        raise RuntimeError(f"检测到多个串口，请用 --port 指定目标设备：{ports}")
    return ports[0]


class RawCdc:
    def __init__(self, path: str):
        self.buf = bytearray()
        if os.name == "nt":
            self._init_win32(path)
        else:
            self._init_posix(path)

    def _init_posix(self, path: str) -> None:
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        self._handle = None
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

    def _init_win32(self, path: str) -> None:
        self.fd = -1
        if not re.fullmatch(r"COM[0-9]+", path, re.IGNORECASE):
            raise RuntimeError(f"无效串口名：{path}")
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        self._k32 = k32
        INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
        handle = k32.CreateFileW(f"\\\\.\\{path}", 0xC0000000, 0, None, 3, 0, None)
        if handle == INVALID_HANDLE_VALUE or not handle:
            raise OSError(ctypes.get_last_error(), f"无法打开串口 {path}")
        self._handle = handle
        try:
            class DCB(ctypes.Structure):
                _fields_ = [
                    ("DCBlength", ctypes.c_uint32), ("BaudRate", ctypes.c_uint32),
                    ("Flags", ctypes.c_uint32), ("wReserved", ctypes.c_uint16),
                    ("XonLim", ctypes.c_uint16), ("XoffLim", ctypes.c_uint16),
                    ("ByteSize", ctypes.c_uint8), ("Parity", ctypes.c_uint8),
                    ("StopBits", ctypes.c_uint8), ("XonChar", ctypes.c_char),
                    ("XoffChar", ctypes.c_char), ("ErrorChar", ctypes.c_char),
                    ("EofChar", ctypes.c_char), ("EvtChar", ctypes.c_char),
                    ("wReserved1", ctypes.c_uint16),
                ]

            class COMMTIMEOUTS(ctypes.Structure):
                _fields_ = [
                    ("ReadIntervalTimeout", ctypes.c_uint32),
                    ("ReadTotalTimeoutMultiplier", ctypes.c_uint32),
                    ("ReadTotalTimeoutConstant", ctypes.c_uint32),
                    ("WriteTotalTimeoutMultiplier", ctypes.c_uint32),
                    ("WriteTotalTimeoutConstant", ctypes.c_uint32),
                ]

            dcb = DCB(DCBlength=ctypes.sizeof(DCB))
            if k32.GetCommState(handle, ctypes.byref(dcb)):
                dcb.BaudRate = 460800
                dcb.ByteSize = 8
                dcb.Parity = 0
                dcb.StopBits = 0
                dcb.Flags = 1 | (1 << 4) | (1 << 12)
                k32.SetCommState(handle, ctypes.byref(dcb))
            # MAXDWORD/MAXDWORD/150: return immediately as soon as any byte arrives
            # (never stall 20ms waiting for 4096 bytes after a 13-byte PVZACK).
            timeouts = COMMTIMEOUTS(0xFFFFFFFF, 0xFFFFFFFF, 150, 0, 5000)
            k32.SetCommTimeouts(handle, ctypes.byref(timeouts))
            k32.PurgeComm(handle, 0x0C)
            k32.EscapeCommFunction(handle, 5)  # SETDTR
            k32.EscapeCommFunction(handle, 3)  # SETRTS
            time.sleep(0.15)
        except Exception:
            k32.CloseHandle(handle)
            self._handle = None
            raise

    def close(self) -> None:
        if os.name == "nt":
            if getattr(self, "_handle", None):
                self._k32.EscapeCommFunction(self._handle, 6)  # CLRDTR
                self._k32.CloseHandle(self._handle)
                self._handle = None
        elif self.fd >= 0:
            os.close(self.fd)
            self.fd = -1

    def write_all(self, data: bytes, timeout: float = 15.0) -> None:
        if os.name == "nt":
            view = bytes(data)
            sent = 0
            written = ctypes.c_uint32(0)
            while sent < len(view):
                chunk = view[sent:]
                ok = self._k32.WriteFile(
                    self._handle, chunk, len(chunk), ctypes.byref(written), None
                )
                if not ok or written.value == 0:
                    raise OSError(ctypes.get_last_error(), f"USB write failed at {sent}/{len(view)}")
                sent += written.value
            return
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
                n = os.write(self.fd, view[sent:])
            except BlockingIOError:
                continue
            if n <= 0:
                raise IOError("USB write returned 0")
            sent += n

    def readline(self, timeout: float = 15.0) -> str:
        end = time.monotonic() + timeout
        rx_buf = ctypes.create_string_buffer(4096) if os.name == "nt" else None
        got = ctypes.c_uint32(0) if os.name == "nt" else None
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
            if os.name == "nt":
                ok = self._k32.ReadFile(self._handle, rx_buf, 4096, ctypes.byref(got), None)
                if not ok:
                    raise OSError(ctypes.get_last_error(), "USB read failed")
                if got.value > 0:
                    self.buf.extend(rx_buf.raw[:got.value])
                continue
            r, _, _ = select.select([self.fd], [], [], min(0.25, rem))
            if not r:
                continue
            chunk = os.read(self.fd, 4096)
            if chunk:
                self.buf.extend(chunk)


def load_assets(directory: Path) -> dict[str, bytes]:
    # Validate both inputs before issuing any PUT. The firmware embeds its font.
    assets = {name: (directory / name).read_bytes() for name in FILES}
    bg = assets["bg.bin"]
    if len(bg) != 20 + 3 * 1280 * 452 * 2 or struct.unpack_from("<4sIIII", bg) != (b"PVZB", 1, 3, 1280, 452):
        raise ValueError("bg.bin 格式或长度错误")
    atlas = assets["sprites.bin"]
    if not 16 <= len(atlas) <= 5 * 1024 * 1024:
        raise ValueError("sprites.bin 长度错误")
    magic, version, animations, frames = struct.unpack_from("<4sIII", atlas)
    offset = 16 + 8 * animations
    payload = len(atlas) - offset - 12 * frames
    if (magic != b"PVZS" or version != 1 or not 0 < animations <= 256 or
            not 0 < frames <= 1024 or payload <= 0):
        raise ValueError("sprites.bin 索引错误")
    for i in range(animations):
        start, count = struct.unpack_from("<HH", atlas, 16 + i * 8)
        if not count or start + count > frames:
            raise ValueError(f"sprites.bin 动画 {i} 越界")
    for i in range(frames):
        start, w, h = struct.unpack_from("<IHH", atlas, offset + i * 12)
        if not w or not h or start + w * h * 3 > payload:
            raise ValueError(f"sprites.bin 帧 {i} 越界")
    bgm = assets["bgm.bin"]
    if not 52 <= len(bgm) <= 1536 * 1024:
        raise ValueError("bgm.bin 长度错误")
    bmagic, bver, brate, bcnt, scnt = struct.unpack_from("<4sIIII", bgm)
    total_tracks = bcnt + scnt
    bpayload = len(bgm) - 20 - 12 * total_tracks
    if bmagic != b"PVZM" or bver != 2 or brate != 16000 or bcnt != 3 or scnt != 19 or bpayload <= 0:
        raise ValueError("bgm.bin 头部错误")
    for i in range(total_tracks):
        boff, blen, bsamples = struct.unpack_from("<III", bgm, 20 + i * 12)
        if not blen or not bsamples or bsamples > blen * 2 or boff + blen > bpayload:
            raise ValueError(f"bgm.bin 音轨 {i} 越界")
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
