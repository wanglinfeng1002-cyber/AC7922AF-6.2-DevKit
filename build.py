import argparse
from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from typing import Optional

from tools.sdk_integrity import SDK_COMMIT, verify


ROOT = Path(__file__).resolve().parent
SDK = ROOT / "sdk"
BUNDLED_TOOL_DIR = ROOT / "tools" / "pi32" / "bin"
FALLBACK_TOOL_DIR = Path("C:/JL/pi32/bin")
APP_SECTIONS = (".text", ".data", ".dcache_ram_data", ".video_ram_data", ".ram0_data")

# 最小彩条与触摸点亮测试目标
TEST_IMAGE_NAME = "AC7922AF_DevKit_AXS15260D_v0.2_full.bin"
PACK_TOOLS = (
    "isd_download.exe",
    "uboot.boot",
    "wl83loader.bin",
    "cfg_tool.bin",
    "ota.bin",
    "script.ver",
    "version.ver",
)
TEST_DOWNLOAD_ARGS = (
    "isd_config.ini",
    "-gen2",
    "-tonorflash",
    "-dev",
    "wl83",
    "-boot",
    "0x103000",
    "-div1",
    "-uboot",
    "uboot.boot",
    "-app",
    "app.bin",
    "cfg_tool.bin",
    "-extend-bin",
)

# 默认开发板硬件全功能产测目标
HW_TEST_APP = ROOT / "firmware" / "codex_pet"
HW_TEST_BOARD = HW_TEST_APP / "board" / "wl83"
HW_TEST_ASSETS = HW_TEST_APP / "assets"
SDK_PACK_TOOLS = SDK / "cpu" / "wl83" / "tools"
HW_TEST_IMAGE_NAME = "AC7922AF_DevKit_HWTest_full.bin"
HW_TEST_DOWNLOAD_ARGS = (
    "isd_config.ini",
    "-gen2",
    "-tonorflash",
    "-dev",
    "wl83",
    "-boot",
    "0x103000",
    "-div1",
    "-uboot",
    "uboot.boot",
    "-app",
    "app.bin",
    "cfg_tool.bin",
    "-res",
    "cfg",
    "stream.bin",
    "-tone",
    "tone_zh.cfg",
    "-extend-bin",
)

IMAGE_NAMES = {
    "hw_test": HW_TEST_IMAGE_NAME,
    "test": TEST_IMAGE_NAME,
}


def check_sdk():
    return verify(ROOT / "sdk", ROOT / "firmware" / "sdk_v3.2.0.sha256")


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
    if directory is None or os.name != "nt" or " " not in str(directory):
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
        if (
            subprocess.run(
                [str(subst), drive, str(directory.parent)],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            ).returncode
            == 0
        ):
            try:
                yield Path(drive + "/") / directory.name
            finally:
                subprocess.run([str(subst), drive, "/D"], check=True)
            return
    raise RuntimeError("外部工具链路径包含空格，无法取得可供杰理链接器使用的临时盘符")


def extract_app_bin(tool_dir: Path, elf: Path, out_app: Path, linker_script: Path, *, linux=False):
    modes = re.findall(rb"(?m)^\s*data_lma\s*=\s*([^;]+);", linker_script.read_bytes())
    normal = b"text_begin+SIZEOF(.text)"
    lz4 = normal + b"+SIZEOF(.dcache_ram_data)+SIZEOF(.video_ram_data)+SIZEOF(.ram0_data)"
    if len(modes) != 1 or (mode := re.sub(rb"\s+", b"", modes[0])) not in (normal, lz4):
        raise RuntimeError("SDK linker script has an unknown app section layout")
    if linux and mode == lz4:
        raise RuntimeError("当前 Linux 工具包不含 lz4_packet，不能打包该布局")
    objcopy = tool_dir / ("objcopy" if linux else "llvm-objcopy.exe")
    with tempfile.TemporaryDirectory(dir=out_app.parent) as work:
        stage = Path(work)
        sections = []
        for section in APP_SECTIONS:
            binary = stage / (section[1:] + ".bin")
            subprocess.run(
                [str(objcopy), "-O", "binary", "-j", section, str(elf), str(binary)],
                cwd=stage,
                check=True,
            )
            sections.append(binary)
        if mode == lz4:
            subprocess.run(
                [
                    str(SDK_PACK_TOOLS / "lz4_packet.exe"),
                    "-dict",
                    "text.bin",
                    "-input",
                    "ram0_data.bin",
                    "0",
                    "data.bin",
                    "0",
                    "-o",
                    "compress.bin",
                ],
                cwd=stage,
                check=True,
            )
            sections = [sections[0], *sections[2:4], stage / "compress.bin"]
        with out_app.open("wb") as output:
            for binary in sections:
                with binary.open("rb") as source:
                    shutil.copyfileobj(source, output)


def check_product_partitions(ini: Path, target: str):
    if target == "test":
        return
    expected = {
        b"FLASH_SIZE": b"16M",
        b"PID": b"AC792N_STORY",
        b"VM_ADR": b"0xC00000",
        b"VM_LEN": b"40K",
        b"VM_OPT": b"1",
        b"BTIF_ADR": b"0xC0A000",
        b"BTIF_LEN": b"0x1000",
        b"BTIF_OPT": b"1",
        b"PETA_ADR": b"0xC10000",
        b"PETA_LEN": b"0x3E0000",
        b"PETA_OPT": b"1",
    }
    content = ini.read_bytes()
    for name, value in expected.items():
        values = re.findall(rb"(?m)^[ \t]*" + name + rb"\s*=\s*([^;]*);", content)
        if [v.strip().upper() for v in values] != [value.upper()]:
            raise RuntimeError(f"目标 {target} 的分区配置不匹配: {name.decode('ascii')}")


def prepare_linux_ini(ini):
    # Linux 版把独立的方括号注释当作新配置节，导致其后的 VID 等字段失效。
    lines = ini.read_text(encoding="utf-8").splitlines(keepends=True)
    ini.write_text("".join(line for line in lines if not line.lstrip().startswith("[长度16byte,")),
                   encoding="utf-8")


def validate_image(image, app_size):
    if (image.is_symlink() or not image.is_file()
            or not 0 < app_size < image.stat().st_size <= 16 * 1024 * 1024):
        raise RuntimeError(f"未生成完整 Flash 镜像: {image.name}")
    with image.open("rb") as stream:
        header = stream.read(32)
    if image.stat().st_size % 4096 or header[4:8] != b"0.01" or header[16:28] != b"AC792N_STORY":
        raise RuntimeError(f"固件未按 4 KiB 对齐，或版本与产品头不符: {image.name}")


def build_target(tool_dir: Optional[Path], jobs: int, target: str, *, linux=False):
    if tool_dir is None:
        from tools.macos.docker_build import run_build
        return run_build(ROOT, jobs, target) / IMAGE_NAMES[target]

    screen_test = target == "test"
    pack = pack_dir(target)
    output_directory(pack.parent)
    if pack.is_symlink() or pack.resolve() != pack:
        raise RuntimeError(f"打包目录不能是链接: {pack}")
    if pack.exists():
        shutil.rmtree(pack)
    pack.mkdir()
    objects = output_directory(pack.parent / "obj")
    elf = pack.parent / f"{target}.elf"
    utils = SDK / "tools" / "utils"
    env = dict(os.environ, PATH=os.pathsep.join((str(tool_dir), str(utils), os.environ["PATH"])))
    cwd, args = (ROOT, ["-f", "firmware/Makefile"]) if screen_test else (HW_TEST_BOARD, [])
    subprocess.run(
        [
            *(["make", "JL_LINUX=1"] if linux else [str(utils / "make.exe")]),
            *args,
            "build",
            "LINK_AT=1",
            f"-j{jobs}",
            f"TOOL_DIR={tool_dir.as_posix()}",
            f"BUILD_DIR={objects.as_posix()}",
            f"OUT_ELF={elf.as_posix()}",
            f"PACK_DIR={pack.as_posix()}",
        ],
        cwd=cwd,
        env=env,
        check=True,
    )

    ini = pack / "isd_config.ini"
    if linux:
        prepare_linux_ini(ini)
    check_product_partitions(ini, target)
    pack_tools = (*PACK_TOOLS, "fw_add.exe", "ufw_maker.exe")
    for name in pack_tools:
        if linux and name.endswith(".exe"):
            continue
        shutil.copyfile(SDK_PACK_TOOLS / name, pack / name)
    app = pack / "app.bin"
    extract_app_bin(tool_dir, elf, app, objects / "sdk.ld", linux=linux)
    if not screen_test:
        for name in ("cfg_tool.bin", "stream.bin", "tone_zh.cfg"):
            shutil.copyfile(HW_TEST_ASSETS / "pack" / name, pack / name)
        cfg = pack / "cfg"
        shutil.copytree(SDK_PACK_TOOLS / "cfg", cfg)
        for mp3 in (HW_TEST_ASSETS / "sounds").glob("*.mp3"):
            shutil.copyfile(mp3, cfg / mp3.name)

    name = IMAGE_NAMES[target]
    image = pack / name
    download_args = TEST_DOWNLOAD_ARGS if screen_test else HW_TEST_DOWNLOAD_ARGS
    packer = Path("/opt/jieli/isd_download") if linux else pack / "isd_download.exe"
    subprocess.run(
        [str(packer), *download_args, "-package-only", "-output-bin", name],
        cwd=pack,
        check=True,
    )
    return image


def publish_image(image):
    validate_image(image, (image.parent / "app.bin").stat().st_size)
    name = image.name
    output = output_directory(ROOT / "output")
    dest = output / name
    with tempfile.TemporaryDirectory(dir=output) as work:
        staged = Path(work) / name
        shutil.copyfile(image, staged)
        staged.replace(dest)
    return dest


def main():
    parser = argparse.ArgumentParser(description="编译 AC7922AF 6.2 寸 DevKit BSP 固件（WL83 SDK V3.2.0）")
    parser.add_argument(
        "--target",
        choices=("hw_test", "test"),
        default="hw_test",
        help="构建目标：hw_test（默认硬件全功能产测固件）、test（最小彩条/触摸点亮测试）",
    )
    parser.add_argument("--tool-dir", type=Path, help="Windows PI32 编译工具链 bin 目录")
    parser.add_argument("-j", "--jobs", type=int, default=8, help="并行编译线程数")
    parser.add_argument("--check-sdk", action="store_true", help="仅校验官方 WL83 SDK V3.2.0，不编译")
    parser.add_argument("--flash", action="store_true", help="macOS 编译通过后备份、写入和回读唯一目标板")
    parser.add_argument("--device", help="配合 --flash 指定要核对的 CH32 序列号或 device_id")
    args = parser.parse_args()
    mac = sys.platform == "darwin"
    if args.flash and (not mac or args.check_sdk):
        parser.error("--flash 仅可用于 macOS 完整构建")
    if args.device is not None and (not args.flash or not args.device.strip()):
        parser.error("--device 不能为空且必须配合 --flash")
    if mac and args.tool_dir:
        parser.error("Mac 由 Docker 提供工具链，无需 --tool-dir")
    if args.check_sdk:
        print(f"SDK {SDK_COMMIT[:9]}: {check_sdk()} files verified")
        return
    if args.jobs < 1:
        parser.error("--jobs must be positive")

    tool_dir = None if mac else (args.tool_dir or default_tool_dir()).resolve()
    if tool_dir is not None and not (tool_dir / "clang.exe").is_file():
        raise SystemExit(f"未找到编译工具链: {tool_dir / 'clang.exe'}")

    if mac:
        from tools.macos.docker_build import build_lock
        with build_lock(ROOT):
            build_and_deploy(tool_dir, args)
    else:
        build_and_deploy(tool_dir, args)


def build_and_deploy(tool_dir, args):
    print(f"SDK {SDK_COMMIT[:9]}: {check_sdk()} files verified", flush=True)
    try:
        with usable_tool_dir(tool_dir) as compiler:
            image = build_target(compiler, args.jobs, args.target)
    finally:
        check_sdk()
    result = publish_image(image)
    print(f"已生成 {result.relative_to(ROOT)} ({result.stat().st_size} bytes)")
    print("SHA256", hashlib.sha256(result.read_bytes()).hexdigest(), flush=True)
    if args.flash:
        from tools.macos.flash_devkit_mac import flash_build
        flash_build(result, args.device)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"操作失败: {error}")
