import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from tools.sdk_integrity import SDK_COMMIT, verify


ROOT = Path(__file__).resolve().parent
SDK = ROOT / "sdk"
BUNDLED_TOOL_DIR = ROOT / "tools" / "pi32" / "bin"
FALLBACK_TOOL_DIR = Path("C:/JL/pi32/bin")
APP_SECTIONS = (".text", ".data", ".dcache_ram_data", ".video_ram_data", ".ram0_data")

# 最小点亮测试目标
TEST_IMAGE_NAME = "AC7922AF_DevKit_AXS15260D_v0.2_full.bin"
PACK_TOOLS = ("isd_download.exe", "uboot.boot", "wl83loader.bin",
              "cfg_tool.bin", "ota.bin", "script.ver", "version.ver")
TEST_DOWNLOAD_ARGS = (
    "isd_config.ini", "-gen2", "-tonorflash", "-dev", "wl83",
    "-boot", "0x103000", "-div1", "-uboot", "uboot.boot",
    "-app", "app.bin", "cfg_tool.bin", "-extend-bin",
)

# Codex 宠物目标
CODEX_APP = ROOT / "firmware" / "codex_pet"
CODEX_BOARD = CODEX_APP / "board" / "wl83"
CODEX_ASSETS = CODEX_APP / "assets"
SDK_PACK_TOOLS = SDK / "cpu" / "wl83" / "tools"
CODEX_IMAGE_NAME = "AC7922AF_DevKit_CodexPet_full.bin"
CODEX_DOWNLOAD_ARGS = (
    "isd_config.ini", "-gen2", "-tonorflash", "-dev", "wl83",
    "-boot", "0x103000", "-div1", "-uboot", "uboot.boot",
    "-app", "app.bin", "cfg_tool.bin",
    "-res", "cfg", "stream.bin", "-tone", "tone_zh.cfg",
    "-extend-bin",
)


DEFAULT_TARGET = "aquarium"
TARGET_ALIASES = {}
IMAGE_NAMES = {
    "codex_pet": CODEX_IMAGE_NAME,
    "aquarium": "AC7922AF_DevKit_Aquarium_full.bin",
    "test": TEST_IMAGE_NAME,
}
BUILD_TARGETS = (*TARGET_ALIASES, *IMAGE_NAMES)


def check_sdk():
    return verify(ROOT / "sdk", ROOT / "firmware" / "sdk_v3.1.9.sha256")


def pack_dir(target):
    return ROOT / ".build" / target / "pack"


def output_directory(path):
    if path.resolve() != path:
        raise RuntimeError(f"构建输出目录不能是链接: {path}")
    path.mkdir(parents=True, exist_ok=True)
    return path


def default_tool_dir():
    return BUNDLED_TOOL_DIR if BUNDLED_TOOL_DIR.is_dir() else FALLBACK_TOOL_DIR


@contextmanager
def usable_tool_dir(directory):
    """杰理 LTO wrapper 拼接插件路径时会截断空格。"""
    if os.name != "nt" or " " not in str(directory):
        yield directory
        return

    import ctypes
    short = ctypes.create_unicode_buffer(32768)
    length = ctypes.windll.kernel32.GetShortPathNameW(str(directory), short, len(short))
    if 0 < length < len(short) and " " not in short.value:
        yield Path(short.value)
        return

    # 关闭了 8.3 短文件名的卷使用临时盘符，同时保留 bin 旁边的 lib 和 include。
    subst = Path(os.environ["SystemRoot"]) / "System32/subst.exe"
    for letter in reversed("DEFGHIJKLMNOPQRSTUVWXYZ"):
        drive = letter + ":"
        if subprocess.run([str(subst), drive, str(directory.parent)],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
            try:
                yield Path(drive + "/") / directory.name
            finally:
                subprocess.run([str(subst), drive, "/D"], check=True)
            return
    raise RuntimeError("外部工具链路径包含空格，无法取得可供杰理链接器使用的临时盘符")


def extract_app_bin(tool_dir: Path, elf: Path, out_app: Path, linker_script: Path):
    modes = re.findall(rb'(?m)^\s*data_lma\s*=\s*([^;]+);', linker_script.read_bytes())
    normal = b'text_begin+SIZEOF(.text)'
    lz4 = normal + b'+SIZEOF(.dcache_ram_data)+SIZEOF(.video_ram_data)+SIZEOF(.ram0_data)'
    if len(modes) != 1 or (mode := re.sub(rb'\s+', b'', modes[0])) not in (normal, lz4):
        raise RuntimeError("SDK linker script has an unknown app section layout")
    with tempfile.TemporaryDirectory(dir=out_app.parent) as work:
        stage = Path(work)
        sections = []
        for section in APP_SECTIONS:
            binary = stage / (section[1:] + ".bin")
            subprocess.run([str(tool_dir / "llvm-objcopy.exe"), "-O", "binary", "-j", section,
                            str(elf), str(binary)], cwd=stage, check=True)
            sections.append(binary)
        if mode == lz4:
            subprocess.run([str(SDK_PACK_TOOLS / "lz4_packet.exe"), "-dict", "text.bin", "-input",
                            "ram0_data.bin", "0", "data.bin", "0", "-o", "compress.bin"],
                           cwd=stage, check=True)
            sections = [sections[0], *sections[2:4], stage / "compress.bin"]
        with out_app.open("wb") as output:
            for binary in sections:
                with binary.open("rb") as source:
                    shutil.copyfileobj(source, output)


def check_product_partitions(ini: Path, target: str):
    # These offsets apply to the three full DevKit products, not the minimal LCD image.
    if target == "test":
        return
    expected = {
        b"FLASH_SIZE": b"16M",
        b"PID": b"FRENIX_CHIP62" if target == "aquarium" else b"AC792N_STORY",
        b"VM_ADR": b"0xC00000", b"VM_LEN": b"40K", b"VM_OPT": b"1",
        b"BTIF_ADR": b"0xC0A000", b"BTIF_LEN": b"0x1000", b"BTIF_OPT": b"1",
        b"PETA_ADR": b"0xC10000", b"PETA_LEN": b"0x3E0000", b"PETA_OPT": b"1",
    }
    content = ini.read_bytes()
    for name, value in expected.items():
        values = re.findall(rb"(?m)^[ \t]*" + name + rb"\s*=\s*([^;]*);", content)
        if [v.strip().upper() for v in values] != [value.upper()]:
            raise RuntimeError(f"目标 {target} 的分区配置不匹配: {name.decode('ascii')}")


AQUARIUM_SD_ASSET_MAP = (
    *((f"aq_scene{i}{wing}.bin", f"scene{i}{wing}.bin")
      for wing in ("", "r", "s") for i in range(12, 19)),
    ("aq_fish.bin", "fish.bin"),
    ("aq_species.bin", "species.bin"),
    ("aq_benthic.bin", "benthic.bin"),
    ("aq_shark.bin", "shark.bin"),
    ("aq_fish25d.bin", "fish25d.bin"),
    ("aq_dave.bin", "dave.bin"),
    ("aq_mermaid.bin", "mermaid.bin"),
    ("aq_dance.bin", "dance.bin"),
)


def redact_wifi_logs(app: Path):
    # The precompiled WL83 radio library prints credentials on every retry.
    # Remove only its password conversions before computing the application ID.
    # Preserve string length, trailing conversions and all section offsets.
    data = app.read_bytes().replace(b"ssid=%s,pwd=%s,best=%d", b"ssid=%s,pwd=**,best=**")
    for old in (b"ssid=%s,pwd=%s", b"wifi_module_enter_sta_mode->%s, %s",
                b"wifi_module_enter_ap_mode->%s, %s"):
        data = data.replace(old, old[:-2] + b"**")
    if re.search(rb"(?:pwd=|password=|wifi_module_enter_\w+_mode->%s,\s*)%s", data, re.I):
        raise RuntimeError("Wi-Fi credential diagnostic remains in product image")
    app.write_bytes(data)


def pack_aquarium_font(directory: Path, filename: str = "aq_misans.ttf"):
    from tools.game_fonts.pack_misans import resolve_font_path, subset_ttf_keep_gids

    source = "".join((CODEX_APP / "aquarium" / name).read_text(encoding="utf-8")
                     for name in ("aquarium_ui.c", "aquarium_gestures.inc", "aquarium_state.inc",
                                  "aquarium_prediction.inc", "aquarium_species.inc", "aquarium_mermaid.inc", "aquarium_dave.c"))
    codepoints = set(range(0x20, 0x7F)) | {ord(ch) for ch in source if ord(ch) >= 0x80}
    raw = resolve_font_path().read_bytes()
    directory.mkdir(parents=True, exist_ok=True)
    (directory / filename).write_bytes(subset_ttf_keep_gids(raw, codepoints))


def stage_aquarium_sd_assets(sd_root: Path) -> Path:
    from tools.game_fonts.pack_misans import resolve_font_path

    assets_dir = CODEX_APP / "aquarium" / "assets"
    target_dir = sd_root / "aquarium"
    target_dir.mkdir(parents=True, exist_ok=True)

    for src_name, sd_name in AQUARIUM_SD_ASSET_MAP:
        art = assets_dir / src_name
        with art.open("rb") as stream:
            if src_name.startswith("aq_scene"):
                header = b"AQSC"
            elif src_name == "aq_fish25d.bin":
                header = b"AQ2P"
            elif src_name in ("aq_shark.bin", "aq_mermaid.bin"):
                header = b"AQS2"
            elif src_name == "aq_dance.bin":
                header = b"AQMB"
            elif src_name == "aq_dave.bin":
                header = b"AQDV"
            else:
                header = b"AQS1"
            if stream.read(4) != header:
                raise RuntimeError(f"鱼缸透明素材格式错误：{src_name}")
        shutil.copyfile(art, target_dir / sd_name)

    # Full MiSans on TF. Only the recovery font in Flash is subsetted.
    source = resolve_font_path()
    with source.open("rb") as stream:
        if not 2 * 1024 * 1024 < source.stat().st_size <= 12 * 1024 * 1024 or stream.read(4) != b"\0\1\0\0":
            raise RuntimeError("请用 COVERDESK_MISANS_TTF 指定完整的 MiSans Medium TTF 字体")
    shutil.copyfile(source, target_dir / "misans.ttf")
    # Only clean the generated package. Never delete files on a mounted card.
    if target_dir.resolve() == ROOT / "output" / "aquarium_sd" / "aquarium":
        for i in range(12):
            for wing in ("", "r"):
                (target_dir / f"scene{i}{wing}.bin").unlink(missing_ok=True)
    return target_dir


def build_target(tool_dir: Path, jobs: int, target: str):
    pack = pack_dir(target)
    output_directory(pack.parent)
    # Never consume an old INI, application or product image as this build's output.
    if pack.is_symlink() or pack.resolve() != pack:
        raise RuntimeError(f"打包目录不能是链接: {pack}")
    if pack.exists():
        shutil.rmtree(pack)
    pack.mkdir()
    objects = output_directory(pack.parent / "obj")
    elf = pack.parent / f"{target}.elf"
    utils = SDK / "tools" / "utils"
    env = dict(os.environ, PATH=os.pathsep.join((str(tool_dir), str(utils), os.environ["PATH"])))
    cwd, args = (ROOT, ["-f", "firmware/Makefile"]) if target == "test" else (CODEX_BOARD, [])
    subprocess.run([str(utils / "make.exe"), *args, "build", "LINK_AT=1", f"-j{jobs}",
                    f"TOOL_DIR={tool_dir.as_posix()}", f"BUILD_DIR={objects.as_posix()}",
                    f"OUT_ELF={elf.as_posix()}", f"PACK_DIR={pack.as_posix()}",
                    f"AQUARIUM={int(target == 'aquarium')}",
                    f"DEVKIT_WORKSPACE={int(target == 'aquarium')}"],
                   cwd=cwd, env=env, check=True)

    check_product_partitions(pack / "isd_config.ini", target)
    pack_tools = (*PACK_TOOLS, "fw_add.exe", "ufw_maker.exe")
    for name in pack_tools:
        shutil.copyfile(SDK_PACK_TOOLS / name, pack / name)
    app = pack / "app.bin"
    extract_app_bin(tool_dir, elf, app, objects / "sdk.ld")
    if target != "test":
        for name in ("cfg_tool.bin", "stream.bin", "tone_zh.cfg"):
            shutil.copyfile(CODEX_ASSETS / "pack" / name, pack / name)
        cfg = pack / "cfg"
        if target == "aquarium":
            # Flash 仅保留 MiSans 兜底字体（缺卡时仍可清晰显示中文提示），
            # 全部鱼缸底图、3D 场景与生物素材统一存放在内存卡 aquarium/ 目录。
            redact_wifi_logs(app)
            pack_aquarium_font(cfg, "aq_misans.ttf")
            stage_aquarium_sd_assets(output_directory(ROOT / "output") / "aquarium_sd")
        else:
            shutil.copytree(SDK_PACK_TOOLS / "cfg", cfg)
            for mp3 in (CODEX_ASSETS / "sounds").glob("*.mp3"):
                shutil.copyfile(mp3, cfg / mp3.name)
            shutil.copyfile(CODEX_ASSETS / "udisk" / "udisk.img", cfg / "udisk.img")
        if target == "aquarium":
            from web_package import stamp_application
            names = (*pack_tools, "isd_config.ini", "isd_config_loader.ini", "stream.bin", "tone_zh.cfg")
            inputs = [(name, pack / name) for name in names]
            inputs.extend((p.relative_to(pack).as_posix(), p) for p in cfg.rglob("*") if p.is_file())
            stamp_application(pack, inputs)

    name = IMAGE_NAMES[target]
    image = pack / name
    download_args = TEST_DOWNLOAD_ARGS if target == "test" else CODEX_DOWNLOAD_ARGS
    subprocess.run([str(pack / "isd_download.exe"), *download_args, "-package-only", "-output-bin", name],
                   cwd=pack, check=True)
    if not image.is_file() or not app.stat().st_size < image.stat().st_size <= 16 * 1024 * 1024:
        raise RuntimeError(f"杰理工具未生成完整 Flash 镜像：{target}")

    output = output_directory(ROOT / "output")
    dest = output / name
    with tempfile.TemporaryDirectory(dir=output) as work:
        staged = Path(work) / name
        shutil.copyfile(image, staged)
        staged.replace(dest)
    return dest


def build_codex_pet(tool_dir: Path, jobs: int, target: str):
    return build_target(tool_dir, jobs, target)


def build_screen_test(tool_dir: Path, jobs: int):
    return build_target(tool_dir, jobs, "test")


def check_flash_host():
    """在任何设备枚举或复位前检查导致两次蓝屏的 Windows 驱动。"""
    if os.name != "nt":
        return
    import ctypes
    import time

    # 仅查询服务和文件。使用固定格式，避免依赖本地化的 sc.exe 文本。
    probe = r"""
$ErrorActionPreference = 'Stop'
try { $driver = Get-Service -Name PECKbdProtector -ErrorAction Stop }
catch {
    if ($_.FullyQualifiedErrorId -like 'NoServiceFoundForGivenName,*') { 'inactive'; exit 0 }
    throw
}
if ($driver.Status -eq 'Stopped') { 'inactive'; exit 0 }
if ($driver.Status -ne 'Running') { throw 'Driver state is changing' }
$key = 'HKLM:\SYSTEM\CurrentControlSet\Services\PECKbdProtector'
$path = [Environment]::ExpandEnvironmentVariables((Get-ItemProperty -LiteralPath $key).ImagePath)
$path = $path.Trim('"') -replace '^\\\?\?\\','' -replace '^\\SystemRoot\\',"$env:SystemRoot\" -replace '^System32\\',"$env:SystemRoot\System32\"
$file = Get-Item -LiteralPath $path
$v = $file.VersionInfo
'{0}.{1}.{2}.{3}' -f $v.FileMajorPart,$v.FileMinorPart,$v.FileBuildPart,$v.FilePrivatePart
([DateTimeOffset]([DateTime]::FromFileTimeUtc([Math]::Max($file.CreationTimeUtc.ToFileTimeUtc(), $file.LastWriteTimeUtc.ToFileTimeUtc())))).ToUnixTimeSeconds()
"""
    powershell = Path(os.environ["SystemRoot"]) / "System32/WindowsPowerShell/v1.0/powershell.exe"
    try:
        result = subprocess.check_output([str(powershell), "-NoProfile", "-NonInteractive",
                                          "-Command", probe], timeout=12)
        lines = result.decode("ascii").strip().splitlines()
        if lines == ["inactive"]:
            return
        version, modified = lines
        parts = tuple(int(part) for part in version.split("."))
        if len(parts) != 4 or not any(parts):
            raise ValueError("invalid driver version")
        file_time = int(modified)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        raise RuntimeError("无法确认网银键盘驱动状态，烧录已暂停。") from exc
    if parts == (1, 5, 19, 0):
        raise RuntimeError("烧录已暂停：PECKP_x64.SYS 1.5.19.0 正在运行，曾在 USB 切换时导致蓝屏。"
                           "请在另一台电脑烧录，或先安装银行确认兼容的驱动并重启。")
    # 若本次开机后替换过驱动，磁盘文件可能与当前加载的版本不同。
    tick_count = ctypes.windll.kernel32.GetTickCount64
    tick_count.restype = ctypes.c_ulonglong
    if file_time >= int(time.time() - tick_count() / 1000):
        raise RuntimeError("网银键盘驱动文件在本次开机后发生变化，请重启后再烧录。")


def flash_device(target, assistant_serial=None, device_serial=None, verify_wifi=False):
    helper = Path(os.environ.get("CH32_AUTOFLASH_HOME", ROOT.parent / "CH32X035-AutoFlash"))
    interpreter = helper / ".venv/Scripts/python.exe"
    if not interpreter.is_file() or not (helper / "tools/jl_session.py").is_file():
        raise RuntimeError("未找到 CH32 助手。请通过 CH32_AUTOFLASH_HOME 指定其安装目录")
    args = [str(interpreter), str(ROOT / "firmware/flash_devkit.py"), target, str(helper / "tools")]
    if assistant_serial:
        args.extend(["--assistant-serial", assistant_serial])
    if device_serial:
        args.extend(["--device-serial", device_serial])
    if verify_wifi:
        args.append("--verify-wifi")
    subprocess.run(args, check=True)


def main():
    parser = argparse.ArgumentParser(description="AC7922AF 6.2 英寸 · 3D 双缸鱼缸")
    parser.add_argument("--target", choices=BUILD_TARGETS, default=DEFAULT_TARGET,
                        help="默认 aquarium（3D 双缸鱼缸），test 为彩条触摸测试")
    parser.add_argument("--tool-dir", type=Path, default=default_tool_dir(),
                        help="PI32 编译工具链 bin 目录")
    parser.add_argument("-j", "--jobs", type=int, default=8, help="并行编译线程数")
    parser.add_argument("--flash", action="store_true", help="编译完成后自动烧录并重启设备")
    parser.add_argument("--check-sdk", action="store_true", help="仅校验官方 V3.1.9 SDK，不编译")
    parser.add_argument("--web-package", action="store_true", help="生成芯萌网页升级包")
    parser.set_defaults(verify_wifi=False)
    parser.add_argument("--assistant-serial", help="已配对的 CH32 助手序列号")
    parser.add_argument("--device-serial", help="对应 DevKit 的 USB 运行态序列号")
    args = parser.parse_args()
    args.target = TARGET_ALIASES.get(args.target, args.target)
    if args.check_sdk:
        if args.flash or args.web_package:
            parser.error("--check-sdk cannot be combined with --flash or --web-package")
        print(f"SDK {SDK_COMMIT[:9]}: {check_sdk()} files verified")
        return
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.web_package and args.target != "aquarium":
        parser.error("--web-package 仅支持 3D 双缸鱼缸")

    if args.flash:
        check_flash_host()

    tool_dir = args.tool_dir.resolve()
    if not (tool_dir / "clang.exe").is_file():
        raise SystemExit(f"未找到编译工具链: {tool_dir / 'clang.exe'}")

    check_sdk()
    try:
        with usable_tool_dir(tool_dir) as compiler:
            if args.target == "test":
                result = build_screen_test(compiler, args.jobs)
            else:
                result = build_codex_pet(compiler, args.jobs, args.target)
        print(f"已生成 {result}")
        if args.web_package:
            from web_package import make_package
            package = make_package(pack_dir(args.target), result.with_suffix(".fxu"), SDK_PACK_TOOLS)
            print(package)
            if args.target == "aquarium":
                from web_package import stage_aquarium
                print(stage_aquarium(package, result.parent / "aquarium_sd/aquarium",
                                     result.parent / "aquarium-web"))
    finally:
        check_sdk()
    if args.flash:
        flash_device(args.target, args.assistant_serial, args.device_serial, args.verify_wifi)


if __name__ == "__main__":
    main()
