#!/usr/bin/env python3
"""AC7922AF 6.2-inch DevKit macOS auto-flashing CLI (Python stdlib only)."""

import argparse
from contextlib import contextmanager
try:
    import fcntl
except ImportError:
    fcntl = None
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
MACOS_DIR = Path(__file__).resolve().parent
AUTOFLASH_CLI = MACOS_DIR / "autoflash_cli"
PROBE = MACOS_DIR / "jl_legacy_probe"
LOCAL_HELPER = MACOS_DIR / "jl_host_probe"
LOADER = ROOT / "sdk/cpu/wl83/tools/wl83loader.bin"
HELPER = Path("/Library/PrivilegedHelperTools/com.sila.ac792.wl83-capture")
SERVICE = "system/com.sila.ac792.wl83-capture"
REQUEST = Path("/tmp/com.sila.ac792.wl83-capture.port-v2.request")
ACK = REQUEST.with_suffix(".ack")
SUPPORTED_PRODUCTS = (
    b"AC792N_STORY",
    b"FRENIX_CHIP62",
    b"AIGALLERY_HID",
    b"AIGALLERY_BLE",
)
IOREG = "/usr/sbin/ioreg"


class FlashError(RuntimeError):
    """Raised when preflight checks, USB topology matching, or flashing fails."""


def _require(condition, message):
    if not condition:
        raise FlashError(message)


def run_autoflash(cmd, device_id=None, timeout=20):
    """Invoke autoflash_cli and parse its leading JSON status line."""
    _require(AUTOFLASH_CLI.is_file() and os.access(AUTOFLASH_CLI, os.X_OK),
             f"缺失或无执行权限: {AUTOFLASH_CLI}")
    args = [str(AUTOFLASH_CLI), cmd]
    if device_id:
        args.append(device_id)
    proc = subprocess.run(
        args, capture_output=True, timeout=timeout, check=False,
    )
    stdout = proc.stdout.decode("utf-8", errors="replace")
    lines = stdout.splitlines()
    if not lines:
        stderr = proc.stderr.decode("utf-8", errors="replace").strip()
        raise FlashError(f"autoflash_cli {cmd} 无输出: {stderr or proc.returncode}")
    try:
        header = json.loads(lines[0])
    except json.JSONDecodeError as exc:
        raise FlashError(f"autoflash_cli {cmd} 返回非 JSON: {lines[0]!r}") from exc
    if not header.get("ok"):
        raise FlashError(header.get("error") or f"autoflash_cli {cmd} 失败")
    if cmd == "logs":
        raw_log = "\n".join(lines[1:])
        return header, raw_log
    return header


def _walk_nodes(roots):
    for node in roots:
        yield node
        yield from _walk_nodes(node.get("IORegistryEntryChildren", ()))


def _name_values(value):
    if isinstance(value, str):
        yield value
    elif isinstance(value, dict):
        for key, child in value.items():
            if any(word in key.lower() for word in ("name", "product", "vendor", "inquiry", "characteristics")):
                yield from _name_values(child)
    elif isinstance(value, list):
        for child in value:
            yield from _name_values(child)


def parse_ioreg_text(text):
    """Fallback text parser when ioreg -a XML plist output is unavailable."""
    roots, stack = [], []
    entry = re.compile(r"^([ |]*)\+-o (.*?)\s+<class ([^,]+), id (0x[0-9a-fA-F]+),")
    prop = re.compile(r'^\s*[ |]*"([^"]+)" = (.+)$')
    for line in text.splitlines():
        match = entry.match(line)
        if match:
            indent, name, cls, ident = match.groups()
            depth = len(indent)
            node = {
                "IORegistryEntryID": int(ident, 16),
                "IORegistryEntryName": name,
                "IOObjectClass": cls,
                "IORegistryEntryChildren": [],
            }
            while stack and stack[-1][0] >= depth:
                stack.pop()
            siblings = stack[-1][1]["IORegistryEntryChildren"] if stack else roots
            siblings.append(node)
            stack.append((depth, node))
            continue
        match = prop.match(line)
        if not (match and stack):
            continue
        key, value = match.groups()
        if key in ("idVendor", "idProduct", "locationID", "USB Address") and value.isdecimal():
            stack[-1][1][key] = int(value)
        elif value.startswith('"') and value.endswith('"'):
            stack[-1][1][key] = value[1:-1]
        elif key in ("Device Characteristics", "SCSI Inquiry Data"):
            stack[-1][1][key] = dict(re.findall(r'"([^"]+)"\s*=\s*"([^"]*)"', value))
    return roots


def parse_inventory(roots):
    """Build USB device list preserving Hub parent relationships."""
    if isinstance(roots, bytes):
        roots = plistlib.loads(roots)
    devices = {}

    def walk(node, owner=None):
        registry_id = node.get("IORegistryEntryID")
        cls = node.get("IOObjectClass")
        if (
            registry_id is not None
            and "idVendor" in node
            and "idProduct" in node
            and (cls == "IOUSBHostDevice" or (not cls and "locationID" in node))
        ):
            ident = str(registry_id)
            device = devices.setdefault(
                ident,
                dict(
                    id=ident,
                    parent=None,
                    vid=node["idVendor"],
                    pid=node["idProduct"],
                    serial=node.get("USB Serial Number", ""),
                    location=node.get("locationID"),
                    address=node.get("USB Address"),
                    names=set(),
                ),
            )
            if owner is not None:
                device["parent"] = owner
            owner = ident
        if owner is not None:
            devices[owner]["names"].update(_name_values(node))
        for child in node.get("IORegistryEntryChildren", ()):
            walk(child, owner)

    for root in roots:
        walk(root)

    for d in devices.values():
        d["names"] = sorted(d["names"])
        names_upper = " ".join(d["names"]).upper()
        d["is_boot"] = (d["vid"], d["pid"]) == (0x4C4A, 0x2942) and "WL83UBOOT1.00" in names_upper
        d["is_autoflash"] = (d["vid"], d["pid"]) == (0x1A86, 0xFE07)
    return {"devices": list(devices.values())}


def inventory():
    """Read current USB topology from macOS IORegistry."""
    try:
        out = subprocess.run([IOREG, "-a", "-r", "-c", "IOUSBHostDevice"],
                             capture_output=True, check=True, timeout=10).stdout
        return parse_inventory(plistlib.loads(out))
    except (subprocess.CalledProcessError, plistlib.InvalidFileException):
        out = subprocess.run([IOREG, "-l", "-w0", "-r", "-c", "IOUSBHostDevice"],
                             capture_output=True, check=True, timeout=10).stdout
        roots = parse_ioreg_text(out.decode("utf-8", errors="replace"))
        return parse_inventory(roots)


def parse_location_id(value):
    """Parse hex or decimal USB locationID string into int."""
    if value is None:
        return None
    if isinstance(value, int):
        loc = value
    else:
        text = str(value).strip()
        loc = int(text, 16) if text.lower().startswith("0x") else int(text, 0)
    _require(0 < loc <= 0xFFFFFFFF, f"无效的 USB locationID: {value}")
    return loc


def find_boot_for_autoflash(snap, serial_number=None, location_id=None):
    """Resolve the unique WL83UBOOT1.00 device sharing a Hub with the target CH32."""
    devices = snap["devices"]
    boots = [d for d in devices if d.get("is_boot")]
    if location_id is not None:
        matched = [d for d in boots if d.get("location") == location_id]
        _require(len(matched) == 1, f"指定端口 0x{location_id:08x} 未发现唯一 WL83UBOOT1.00")
        return matched[0]

    controllers = [d for d in devices if d.get("is_autoflash")]
    if serial_number:
        target_sn = serial_number.strip().upper()
        controllers = [
            c for c in controllers
            if (c.get("serial") or "").strip().upper() == target_sn
        ]
    _require(len(controllers) == 1,
             f"需要唯一匹配的 CH32 AutoFlash 控制器，当前找到 {len(controllers)} 个")
    parent_id = controllers[0].get("parent")
    _require(parent_id is not None, "无法确认 CH32 AutoFlash 所在 USB Hub")

    same_hub = [b for b in boots if b.get("parent") == parent_id]
    _require(len(same_hub) == 1,
             f"同一 USB Hub 下需要唯一 WL83UBOOT1.00 下载设备，当前找到 {len(same_hub)} 个")
    return same_hub[0]


def validate_firmware(path):
    """Verify firmware binary exists, is 4 KiB aligned <= 16 MiB, and has a WL83 product header."""
    fw_path = Path(path)
    _require(fw_path.is_file(), f"固件文件不存在: {fw_path}")
    data = fw_path.read_bytes()
    size = len(data)
    _require(0 < size <= 16 * 1024 * 1024 and size % 4096 == 0,
             f"固件大小必须为 4 KiB 的整数倍且不超过 16 MiB: {size}")
    header = data[16:32]
    _require(any(header.startswith(pid) for pid in SUPPORTED_PRODUCTS),
             "固件缺少有效产品头（支持 AC792N_STORY / FRENIX_CHIP62 / AIGALLERY_*）")
    return data


def check_capture_service():
    """Verify com.sila.ac792.wl83-capture LaunchDaemon is installed and running."""
    proc = subprocess.run(["launchctl", "print", SERVICE], capture_output=True, check=False)
    if proc.returncode != 0 or not HELPER.is_file() or b"port-v2.request" not in HELPER.read_bytes():
        raise FlashError(
            "macOS USB 接管服务未安装或版本过旧，请先执行一次：\n"
            f"  sudo {MACOS_DIR / 'install_capture_service.sh'}"
        )


@contextmanager
def capture_port(location):
    """Request privileged USB capture on the verified physical port only."""
    _require(fcntl is not None, "capture_port 仅支持在 macOS 上运行")
    lock_path = REQUEST.with_suffix(".lock")
    with os.fdopen(os.open(lock_path, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600), "r+") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as exc:
            raise FlashError("已有其它烧录任务正在运行，请先等待完成") from exc
        if REQUEST.exists():
            raise FlashError(f"检测到残留接管请求 {REQUEST}，请确认无其它烧录任务后删除重试")
        ACK.unlink(missing_ok=True)
        payload_text = f"{location:08x}\n"
        with REQUEST.open("x", encoding="ascii") as req_file:
            try:
                req_file.write(payload_text)
                req_file.flush()
                deadline = time.monotonic() + 15.0
                while not ACK.exists():
                    if time.monotonic() >= deadline:
                        raise FlashError("USB 接管服务响应超时，请确认服务已正常运行")
                    time.sleep(0.1)
                if ACK.read_text(encoding="ascii") != payload_text:
                    raise FlashError("USB 接管服务确认的端口与目标不一致")
                yield
            finally:
                fcntl.flock(req_file, fcntl.LOCK_EX)
                REQUEST.unlink(missing_ok=True)
                ACK.unlink(missing_ok=True)


def _select_autoflash_device(requested_device=None):
    listing = run_autoflash("list")
    devs = listing.get("devices") or []
    if requested_device:
        needle = requested_device.strip().upper()
        matched = [
            d for d in devs
            if d.get("device_id", "").upper() == needle or d.get("serial_number", "").upper() == needle
        ]
        _require(len(matched) == 1, f"未找到唯一的指定设备 {requested_device!r}，当前列表: {devs}")
        return matched[0]
    _require(len(devs) == 1, f"需要连接唯一 CH32 AutoFlash 设备（或用 --device 指定），当前找到 {len(devs)} 个")
    return devs[0]


def flash_build(image, requested):
    """One-command path: require the bundled service and a unique, identified board."""

    check_capture_service()
    if HELPER.read_bytes() != LOCAL_HELPER.read_bytes():
        raise FlashError("USB 服务与仓库版本不符，请核对 install_capture_service.sh status 和安装说明")
    if any(device.get("is_boot") for device in inventory()["devices"]):
        raise FlashError("已有 WL83 下载设备，请先检查连接，保留一块正常运行的目标板")
    board = _select_autoflash_device()
    serial = board.get("serial_number")
    device = board.get("device_id")
    if not serial or not device or (requested and requested.upper() not in (device.upper(), serial.upper())):
        raise FlashError("无法确认目标板身份，请检查 CH32 序列号或 device_id")
    main(["flash", str(image), "--device", serial, "--logs-sec", "15"])


def cmd_status(_args):
    service_proc = subprocess.run(["launchctl", "print", SERVICE], capture_output=True, check=False)
    service_ready = (
        service_proc.returncode == 0
        and HELPER.is_file()
        and b"port-v2.request" in HELPER.read_bytes()
    )
    autoflash_list = run_autoflash("list") if AUTOFLASH_CLI.is_file() else {"ok": False, "error": "missing"}
    snap = inventory()
    boots = [
        {
            "location": f"0x{d['location']:08x}" if isinstance(d.get("location"), int) else None,
            "names": d.get("names", []),
        }
        for d in snap["devices"]
        if d.get("is_boot")
    ]
    print(json.dumps({
        "capture_service_ready": service_ready,
        "capture_helper_matches": HELPER.is_file() and HELPER.read_bytes() == LOCAL_HELPER.read_bytes(),
        "autoflash": autoflash_list,
        "wl83_boot_devices": boots,
    }, ensure_ascii=False, indent=2))


def cmd_reset(args):
    dev = _select_autoflash_device(args.device)
    res = run_autoflash("restart", dev["device_id"])
    print(json.dumps(res, ensure_ascii=False, indent=2))


def cmd_logs(args):
    dev = _select_autoflash_device(args.device)
    deadline = time.monotonic() + args.seconds
    while True:
        _, text = run_autoflash("logs", dev["device_id"])
        if text:
            sys.stdout.write(text)
            if not text.endswith("\n"):
                sys.stdout.write("\n")
            sys.stdout.flush()
        if time.monotonic() >= deadline:
            break
        time.sleep(0.15)


def cmd_flash(args):
    _require(PROBE.is_file() and os.access(PROBE, os.X_OK), f"缺失或无执行权限: {PROBE}")
    _require(LOADER.is_file() and LOADER.stat().st_size == 36032, f"无效 Loader: {LOADER}")
    fw_bytes = validate_firmware(args.firmware)
    loader_bytes = LOADER.read_bytes()
    check_capture_service()

    explicit_loc = parse_location_id(args.location_id)
    target_dev = None
    if not args.no_ch32:
        target_dev = _select_autoflash_device(args.device)
        print(f"[MAC-FLASH] 触发 AutoFlash ({target_dev['device_id']}) 进入下载模式...", flush=True)
        run_autoflash("enter-boot", target_dev["device_id"])
        deadline = time.monotonic() + 15.0
        boot_dev = None
        while time.monotonic() < deadline:
            try:
                boot_dev = find_boot_for_autoflash(
                    inventory(),
                    serial_number=target_dev.get("serial_number"),
                    location_id=explicit_loc,
                )
                break
            except FlashError:
                time.sleep(0.3)
        if boot_dev is None:
            boot_dev = find_boot_for_autoflash(
                inventory(),
                serial_number=target_dev.get("serial_number"),
                location_id=explicit_loc,
            )
    else:
        print("[MAC-FLASH] 等待 WL83UBOOT1.00 下载设备...", flush=True)
        deadline = time.monotonic() + 30.0
        boot_dev = None
        while time.monotonic() < deadline:
            snap = inventory()
            boots = [d for d in snap["devices"] if d.get("is_boot")]
            if explicit_loc is not None:
                boots = [d for d in boots if d.get("location") == explicit_loc]
            if len(boots) == 1:
                boot_dev = boots[0]
                break
            _require(len(boots) <= 1, "检测到多个 WL83UBOOT1.00 设备，请使用 --location-id 指定")
            time.sleep(0.3)
        _require(boot_dev is not None, "超时未检测到 WL83UBOOT1.00 下载设备")

    location = boot_dev.get("location")
    _require(isinstance(location, int) and 0 < location <= 0xFFFFFFFF, "无法读取目标 USB 物理端口")
    print(f"[MAC-FLASH] 已锁定目标端口 0x{location:08x}，开始写前整片备份与校验烧录...", flush=True)

    run_dir = Path(args.backup_dir) / time.strftime("flash-%Y%m%d-%H%M%S")
    run_dir.mkdir(parents=True, exist_ok=True)
    backup_file = run_dir / "flash-before.bin"
    log_file = run_dir / "flash.log"

    with capture_port(location):
        with backup_file.open("xb") as bf, log_file.open("wb") as lf:
            proc = subprocess.run(
                [str(PROBE), "--wait-backup-and-flash", "--location-id", hex(location)],
                input=loader_bytes + fw_bytes,
                stdout=bf,
                stderr=lf,
                timeout=240,
                check=False,
            )

    report = log_file.read_text(encoding="utf-8", errors="replace")
    print("\n".join(report.strip().splitlines()[-20:]), flush=True)
    _require(proc.returncode == 0 and "FLASH_VERIFY_OK" in report,
             f"烧录或回读校验失败，详情见日志: {log_file}")
    _require(backup_file.stat().st_size == 16 * 1024 * 1024,
             f"写前备份大小异常: {backup_file.stat().st_size}")

    backup_sha = hashlib.sha256(backup_file.read_bytes()).hexdigest()
    (run_dir / "SHA256SUMS").write_text(f"{backup_sha}  {backup_file.name}\n", encoding="utf-8")
    print(f"[MAC-FLASH] 烧录及逐字节回读通过 (FLASH_VERIFY_OK)，备份位于 {run_dir}", flush=True)

    if not args.no_ch32 and not args.no_reboot and target_dev is not None:
        print("[MAC-FLASH] 复位重启设备...", flush=True)
        run_autoflash("restart", target_dev["device_id"])
        if args.logs_sec > 0:
            print(f"[MAC-FLASH] 采集开机串口日志 ({args.logs_sec:g}s):", flush=True)
            deadline = time.monotonic() + args.logs_sec
            while time.monotonic() < deadline:
                _, text = run_autoflash("logs", target_dev["device_id"])
                if text:
                    sys.stdout.write(text)
                    sys.stdout.flush()
                time.sleep(0.15)
            print("", flush=True)


def build_parser():
    parser = argparse.ArgumentParser(description="AC7922AF 6.2-inch DevKit macOS 自动烧录工具")
    sub = parser.add_subparsers(dest="command", required=True)

    p_status = sub.add_parser("status", help="检查 USB 接管服务、CH32 AutoFlash 与 WL83 BOOT 状态")
    p_status.set_defaults(func=cmd_status)

    p_flash = sub.add_parser("flash", help="自动进入 BOOT、备份 16 MiB、烧录并回读校验")
    p_flash.add_argument("firmware", type=Path, help="目标完整固件 .bin 路径（如 AC7922AF_DevKit_HWTest_full.bin）")
    p_flash.add_argument("--device", help="指定 CH32 AutoFlash device_id 或序列号（多板连接时使用）")
    p_flash.add_argument("--location-id", help="指定目标 WL83 USB 物理端口（如 0x02114200）")
    p_flash.add_argument("--no-ch32", action="store_true", help="不使用 CH32 自动控制，直接等待手工按 BOOT 进入下载模式")
    p_flash.add_argument("--no-reboot", action="store_true", help="烧录完成后不自动复位重启")
    p_flash.add_argument("--logs-sec", type=float, default=6.0, help="重启后自动打印开机日志时长（秒，0 表示跳过）")
    p_flash.add_argument("--backup-dir", type=Path, default=ROOT / ".build/mac-flash", help="写前备份与日志输出目录")
    p_flash.set_defaults(func=cmd_flash)

    p_reset = sub.add_parser("reset", help="通过 CH32 正常断电复位目标板")
    p_reset.add_argument("--device", help="指定 CH32 AutoFlash device_id 或序列号")
    p_reset.set_defaults(func=cmd_reset)

    p_logs = sub.add_parser("logs", help="通过 CH32 读取目标板 UART 启动与运行日志")
    p_logs.add_argument("--device", help="指定 CH32 AutoFlash device_id 或序列号")
    p_logs.add_argument("--seconds", type=float, default=5.0, help="持续读取秒数（默认 5）")
    p_logs.set_defaults(func=cmd_logs)

    return parser


def main(argv=None):
    args = build_parser().parse_args(argv)
    if sys.platform != "darwin" and argv is None:
        raise SystemExit("tools/macos/flash_devkit_mac.py 仅支持在 macOS 上运行")
    try:
        args.func(args)
    except (FlashError, subprocess.SubprocessError, OSError, ValueError) as exc:
        raise SystemExit(f"错误: {exc}") from None


if __name__ == "__main__":
    main()
