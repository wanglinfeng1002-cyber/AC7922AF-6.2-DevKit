"""通过已配对的 CH32 和同一物理 Hub 核对 DevKit，下载后核对镜像和启动日志。"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import shutil
from contextlib import contextmanager
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build
from web_package import PREFIX

# 本项目工作台已配对的样机。其他工位通过两个命令行参数指定自己的配对。
BENCH_PAIR = ("AF-5321ABCDBD08BE1AFFFFFFFF", "500317791063631C")
BOOT_IDS = (0x4C4A, 0x2942)


def check_port(snapshot, assistant, device_serial, downloading):
    nodes = snapshot["devices"]
    owner = snapshot["owners"].get(assistant["path"].decode().casefold())
    controller = next((d for d in nodes if d["id"] == owner), None)
    if not controller or not controller["parent"] or not owner.upper().endswith("\\" + assistant["serial_number"].upper()):
        raise RuntimeError("无法核对选定 CH32 的物理 Hub")
    boots = [d for d in nodes if d["is_boot"] or (d["vid"], d["pid"]) == BOOT_IDS]
    if downloading:
        if any((d["vid"], d["pid"]) == (0x303A, 0x4001) and
               d["id"].rsplit("\\", 1)[-1].upper() == device_serial for d in nodes):
            raise RuntimeError("目标板仍在运行，下载态身份无法确认")
        if (len(boots) != 1 or not boots[0]["is_boot"] or (boots[0]["vid"], boots[0]["pid"]) != BOOT_IDS
                or boots[0]["parent"] != controller["parent"]):
            raise RuntimeError("全机下载口无法唯一绑定到目标 DevKit")
        return boots[0]["id"]
    if boots:
        raise RuntimeError("发现已处于下载模式的设备，请先让目标板运行并核对身份")
    peers = [d for d in nodes if d["parent"] == controller["parent"]
             and (d["vid"], d["pid"]) == (0x303A, 0x4001)]
    if peers and (len(peers) != 1 or peers[0]["id"].rsplit("\\", 1)[-1].upper() != device_serial):
        raise RuntimeError("当前运行态设备与选定的 DevKit 序列号不符")
    return peers[0]["id"] if peers else None


def location_paths(instance):
    command = ("$ErrorActionPreference='Stop'; "
               "(Get-PnpDeviceProperty -InstanceId $env:DEVKIT_PNP_INSTANCE "
               "-KeyName DEVPKEY_Device_LocationPaths).Data")
    value = subprocess.check_output(["powershell.exe", "-NoProfile", "-NonInteractive",
                                     "-Command", command], timeout=12,
                                    env=dict(os.environ, DEVKIT_PNP_INSTANCE=instance))
    paths = {line.strip().upper() for line in value.splitlines() if line.strip()}
    if not paths:
        raise RuntimeError("无法取得目标板的物理 USB 端口")
    return paths


BOOT_FAULT = re.compile(
    r"(?im)^(?:\[[0-9:.]+\])?[ \t]*(?:-+[ \t]*exception error|CPU\d+ exception_analyze|"
    r"\[0-CPU\][^\r\n]*emu err msg|(?:kernel )?panic\b|ASSERT\b[^\r\n]*\bfailed\b|"
    r"stack ?overflow\b|watchdog (?:timeout|reset)\b)"
)
FAULT_REGISTER = re.compile(r"(?im)^(?:\[[0-9:.]+\])?(?:rets|reti):[ \t]*0x([0-9a-f]{1,8})\b")
DISPLAY_STABLE_SECONDS = 30
DISPLAY_ALIVE = "[POWER] USB type="


def wait_for_log(session, cursor, markers, timeout=25, *, echo=True, verify_wifi=False, check_display=False,
                 first_frame="[DevKit] first frame submitted"):
    required = set(markers)
    if check_display:
        required.update((first_frame, "[LCD] PB1"))
    dhcp = ("[DeskWiFi] DHCP ready (saved)", "[DeskWiFi] DHCP ready (manual)")
    cloud = ("[EverestCloud] NTP time ready", "[EverestCloud] Open-Meteo ready")
    network = set(dhcp + cloud) if verify_wifi else set()
    counts = dict.fromkeys(required | network | ({DISPLAY_ALIVE} if check_display else set()), 0)
    tail = ""
    stable_since = fault_at = None
    registers = set()
    initial_heartbeats = 0
    started = time.monotonic()
    deadline = started + (90 if verify_wifi else timeout + (DISPLAY_STABLE_SECONDS if check_display else 0))
    while time.monotonic() < deadline:
        packet = session.read_logs(256, cursor)
        if not packet["connected"] or packet["capture_error"] or packet["missed_bytes"]:
            raise RuntimeError("目标板启动日志采集中断")
        cursor = packet["log_cursor"]
        chunk = packet["text"]
        if chunk:
            if echo and not (verify_wifi or check_display):
                sys.stdout.buffer.write(chunk.encode(sys.stdout.encoding or "utf-8", errors="backslashreplace"))
                sys.stdout.buffer.flush()
            combined = tail + chunk
            for line in re.finditer(r"\[Aquarium\] (?:animation |steady |cpu=)[^\r\n]+\r?\n", combined):
                if line.end() > len(tail):
                    print(line[0].strip(), flush=True)
            for marker, count in counts.items():
                added = combined.count(marker) - tail.count(marker)
                if added and not count and marker in network:
                    print(f"已观察到 {marker}", flush=True)
                counts[marker] += added
            if fault_at is None and BOOT_FAULT.search(combined):
                fault_at = time.monotonic()
            if fault_at is not None:
                registers.update(FAULT_REGISTER.findall(combined))
            elif any(counts[marker] > 1 for marker in markers):
                raise RuntimeError("烧录后验收失败，检测到重复启动")
            # Keep enough text to recognize markers split across UART packets.
            tail = combined[-512:]

        now = time.monotonic() if check_display or fault_at is not None else None
        if stable_since is None and all(counts[marker] for marker in required):
            stable_since = now if check_display else started
            initial_heartbeats = counts.get(DISPLAY_ALIVE, 0)
            if check_display and fault_at is None:
                print("已核对构建和首帧，继续观察运行日志。", flush=True)

        if fault_at is not None:
            if now - fault_at >= 1.5:
                break
        elif stable_since is not None:
            wifi_ready = not verify_wifi or (any(counts[m] for m in dhcp) and all(counts[m] for m in cloud))
            display_ready = not check_display or (
                now - stable_since >= DISPLAY_STABLE_SECONDS and counts[DISPLAY_ALIVE] - initial_heartbeats >= 2
                and not packet["remaining"])
            if wifi_ready and display_ready:
                if check_display:
                    print(f"首帧后已持续观察 {DISPLAY_STABLE_SECONDS} 秒，运行日志通过。", flush=True)
                return
        elif (now if now is not None else time.monotonic()) >= started + timeout:
            break
        if not packet["remaining"]:
            time.sleep(0.07)

    if fault_at is not None:
        detail = "，返回地址 " + " / ".join("0x" + r for r in sorted(registers)) if registers else ""
        raise RuntimeError(f"烧录后验收失败，检测到固件异常{detail}")
    missing = sorted(marker for marker in required if not counts[marker])
    if missing:
        raise RuntimeError("重启后未读到预期固件启动或首帧标记 " + ", ".join(missing))
    if check_display and (time.monotonic() - stable_since < DISPLAY_STABLE_SECONDS
                          or counts[DISPLAY_ALIVE] - initial_heartbeats < 2):
        raise RuntimeError("已读到首帧，但持续运行日志不足")
    missing_network = ([] if any(counts[m] for m in dhcp) else ["DHCP"]) + [m for m in cloud if not counts[m]]
    raise RuntimeError("应用已启动，但 90 秒内未观察到全部联网证据；未见：" + ", ".join(missing_network))


def restart(session):
    result = session.control(False, 14)
    if not result.get("sequence_completed"):
        raise RuntimeError("CH32 未确认目标板复位完成")
    return result["log_cursor"]


@contextmanager
def download_snapshot(target):
    source = build.pack_dir(target)
    image = build.IMAGE_NAMES[target]
    expected = (build.ROOT / "output" / image).read_bytes()
    if not expected or expected != (source / image).read_bytes():
        raise RuntimeError("待写入的完整镜像与构建输出不一致")
    # Another build replaces pack/. Keep the vendor tool, its inputs and results together.
    with tempfile.TemporaryDirectory(dir=source.parent, prefix="flash-") as temp:
        pack = Path(temp)
        for item in source.iterdir():
            if item.name == "cfg" and item.is_dir():
                shutil.copytree(item, pack / item.name)
            elif item.is_file() and item.name != image and not item.name.endswith("_extend.bin"):
                shutil.copyfile(item, pack / item.name)
        args = build.TEST_DOWNLOAD_ARGS if target == "test" else build.CODEX_DOWNLOAD_ARGS
        subprocess.run([str(pack / "isd_download.exe"), *args, "-package-only", "-output-bin", image],
                       cwd=pack, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        if (pack / image).read_bytes() != expected:
            raise RuntimeError("独立烧录副本重新打包与构建输出不一致")
        yield pack, expected


def program(target, assistant_id, device_serial, verify_wifi=False):
    build.check_flash_host()
    if verify_wifi:
        raise ValueError("Wi-Fi verification is unavailable for this firmware")
    with download_snapshot(target) as (pack, expected):
        program_snapshot(target, assistant_id, device_serial, verify_wifi, pack, expected)


def program_snapshot(target, assistant_id, device_serial, verify_wifi, pack, expected):
    from autoflash import devices
    from jl_session import DebugSession
    from usb_topology import inventory

    if target in ("workspace", "aquarium"):
        ids = re.findall(re.escape(PREFIX) + rb"[0-9a-f]{20}\|", (pack / "app.bin").read_bytes())
        if len(ids) != 1:
            raise RuntimeError("缺少本次工作台固件的构建标识")
        ready = {"aquarium": "[Aquarium] ready 1280x452",
                 "workspace": "Codex Pet UI 初始化完成"}
        markers = [ids[0].decode(), ready[target]]
        if target == "aquarium":
            markers.extend(("[Aquarium] backdrop=animated RGB565",
                            "[Aquarium] plant motion=continuous subpixel sway cache=ready", "[Aquarium] fish=painted 8 poses",
                            "[Aquarium] crab and clam=painted 13 poses", "[Aquarium] catalogue=29 species painted reactions=44",
                            "[Aquarium] sunlight=synchronized refraction cache=ready",
                            "[Aquarium] controls=left-edge drawer, top-edge fish quantities",
                            "[Aquarium] shark=painted jaw and sinking bone, width=332", "[Aquarium] animation "))
    elif target == "codex_pet":
        markers = ["[HW_TEST]"]
    else:
        markers = ["[DevKit v0.2]", "[LCD] 首帧已扫描"]
    matches = [a for a in devices() if (a.get("serial_number") or "").upper() == assistant_id]
    if len(matches) != 1:
        raise RuntimeError("无法唯一找到已配对的 CH32 助手")
    assistant = matches[0]
    session = DebugSession()
    try:
        status = session.connect(assistant["path"].decode())
        if not status.get("log_capture_supported"):
            raise RuntimeError("该助手无法验证 DevKit 的启动日志")
        snap = inventory()
        if status.get("boot_confirmed"):
            # 不能拿同 Hub 上已有的下载口冒充运行态身份。
            check_port(snap, assistant, device_serial, True)
            restart(session)
            time.sleep(3)
        runtime = check_port(inventory(), assistant, device_serial, False)
        if target == "aquarium" and not runtime:
            deadline = time.monotonic() + 17
            while not runtime and time.monotonic() < deadline:
                time.sleep(0.1)
                runtime = check_port(inventory(), assistant, device_serial, False)
            if not runtime:
                name = "Aquarium"
                raise RuntimeError(f"未捕获配对 {name} 的运行态 USB，无法确认自动烧录目标")
        port = location_paths(runtime) if runtime else None
        if not runtime:
            # 最小固件没有运行态 USB，通过配对助手验证冷启动日志中的 Flash 序列号。
            cursor = restart(session)
            wait_for_log(session, cursor, ["[DevKit v0.2] AXS15260D 6.2in", "DevKit UID=" + device_serial],
                         echo=not verify_wifi)
            check_port(inventory(), assistant, device_serial, False)
        result = session.control(True, 14)
        if not result.get("boot_confirmed") or result.get("already_in_boot"):
            raise RuntimeError("未观察到目标板由运行态进入下载态")
        boot = check_port(inventory(), assistant, device_serial, True)
        boot_port = location_paths(boot)
        if port and port.isdisjoint(boot_port):
            raise RuntimeError("下载口与运行态 DevKit 的物理 USB 端口不一致")
        args = build.TEST_DOWNLOAD_ARGS if target == "test" else build.CODEX_DOWNLOAD_ARGS
        with tempfile.TemporaryDirectory(dir=pack) as temp:
            output = Path(temp) / "written.bin"
            if location_paths(boot).isdisjoint(boot_port) or check_port(inventory(), assistant, device_serial, True) != boot:
                raise RuntimeError("执行下载前目标 USB 路径已变化")
            # 原厂下载器扫描全机。只允许刚刚确认的唯一下载口，禁止等待后来接入的设备。
            run = subprocess.run([str(pack / "isd_download.exe"), *args, "-wait", "0",
                                  "-output-bin", str(output)], cwd=pack, stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT, timeout=180)
            print(run.stdout.decode("gb18030", errors="replace"), flush=True)
            run.check_returncode()
            uid = re.search(rb"Flash UUID\s*:\s*([0-9a-fA-F ]+)", run.stdout)
            if (not uid or not uid[1].replace(b" ", b"").upper().startswith(device_serial.encode())
                    or b"Download completed" not in run.stdout or output.read_bytes() != expected):
                raise RuntimeError("下载结果、Flash UUID 或写入镜像与目标不符")
        wait_for_log(session, restart(session), markers, verify_wifi=verify_wifi,
                     check_display=target == "aquarium",
                     first_frame="[Aquarium] first frame submitted" if target == "aquarium"
                     else "[DevKit] first frame submitted")
        print("已核对目标 DevKit、完整镜像和复位后的应用启动日志。")
    finally:
        session.disconnect()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("target", choices=("workspace", "codex_pet", "aquarium", "test"))
    parser.add_argument("directory", type=Path)
    parser.add_argument("--verify-wifi", action="store_true")
    parser.add_argument("--assistant-serial")
    parser.add_argument("--device-serial")
    opts = parser.parse_args()
    if bool(opts.assistant_serial) != bool(opts.device_serial):
        parser.error("请同时指定助手和 DevKit 的序列号")
    aid, uid = (opts.assistant_serial, opts.device_serial) if opts.assistant_serial else BENCH_PAIR
    if not re.fullmatch(r"AF-[0-9a-f]{24}", aid, re.I) or not re.fullmatch(r"[0-9a-f]{16}", uid, re.I):
        parser.error("助手或 DevKit 序列号格式不正确")
    sys.path.insert(0, str(opts.directory))
    program(opts.target, aid.upper(), uid.upper(), opts.verify_wifi)
