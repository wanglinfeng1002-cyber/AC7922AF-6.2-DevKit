import argparse
import os
from pathlib import Path
import shutil
import subprocess


ROOT = Path(__file__).resolve().parent
SDK = ROOT / "sdk"
BUNDLED_TOOL_DIR = SDK / "tools" / "pi32" / "bin"
FALLBACK_TOOL_DIR = Path("C:/JL/pi32/bin")
APP_SECTIONS = (".text", ".data", ".dcache_ram_data", ".video_ram_data", ".ram0_data")

# 最小点亮测试目标
TEST_BUILD = ROOT / ".build" / "wl83"
TEST_IMAGE_NAME = "AC7922AF_DevKit_AXS15260D_v0.2_full.bin"
PACK_TOOLS = ("isd_download.exe", "uboot.boot", "wl83loader.bin",
              "cfg_tool.bin", "ota.bin", "script.ver", "version.ver")
TEST_DOWNLOAD_ARGS = (
    "isd_config.ini", "-gen2", "-tonorflash", "-dev", "wl83",
    "-boot", "0x103000", "-div1", "-uboot", "uboot.boot",
    "-app", "app.bin", "cfg_tool.bin", "-extend-bin",
)

# Codex 宠物目标
CODEX_BOARD = SDK / "apps" / "AC7923AF_CodexPet" / "board" / "wl83"
CODEX_ASSETS = SDK / "apps" / "AC7923AF_CodexPet" / "assets"
CODEX_TOOLS = SDK / "cpu" / "wl83" / "tools"
CODEX_IMAGE_NAME = "AC7922AF_DevKit_CodexPet_full.bin"
CODEX_DOWNLOAD_ARGS = (
    "isd_config.ini", "-gen2", "-tonorflash", "-dev", "wl83",
    "-boot", "0x103000", "-div1", "-uboot", "uboot.boot",
    "-app", "app.bin", "cfg_tool.bin",
    "-res", "cfg", "stream.bin", "-tone", "tone_zh.cfg",
    "-extend-bin",
)


def default_tool_dir():
    return BUNDLED_TOOL_DIR if BUNDLED_TOOL_DIR.is_dir() else FALLBACK_TOOL_DIR


def extract_app_bin(tool_dir: Path, elf: Path, out_app: Path, scratch_dir: Path):
    section_bin = scratch_dir / "devkit-section.bin"
    with out_app.open("wb") as stream:
        for section in APP_SECTIONS:
            subprocess.run(
                [str(tool_dir / "llvm-objcopy.exe"), "-O", "binary", "-j", section,
                 str(elf), str(section_bin)],
                check=True,
            )
            stream.write(section_bin.read_bytes())
    section_bin.unlink(missing_ok=True)


def build_codex_pet(tool_dir: Path, jobs: int):
    utils = SDK / "tools" / "utils"
    env = dict(os.environ, PATH=os.pathsep.join((str(tool_dir), str(utils), os.environ["PATH"])))
    subprocess.run(
        [str(utils / "make.exe"), "-C", str(CODEX_BOARD), "build", "LINK_AT=1", f"-j{jobs}"],
        cwd=ROOT, env=env, check=True,
    )

    elf = CODEX_TOOLS / "sdk.elf"
    app = CODEX_TOOLS / "app.bin"
    extract_app_bin(tool_dir, elf, app, CODEX_TOOLS)

    cfg_dir = CODEX_TOOLS / "cfg"
    cfg_dir.mkdir(exist_ok=True)
    for mp3 in (CODEX_ASSETS / "sounds").glob("*.mp3"):
        shutil.copyfile(mp3, cfg_dir / mp3.name)
    udisk = CODEX_ASSETS / "udisk" / "udisk.img"
    if not udisk.is_file():
        raise RuntimeError(f"缺少驱动 U 盘镜像: {udisk}")
    shutil.copyfile(udisk, cfg_dir / "udisk.img")

    image = CODEX_TOOLS / CODEX_IMAGE_NAME
    image.unlink(missing_ok=True)
    subprocess.run(
        [str(CODEX_TOOLS / "isd_download.exe"), *CODEX_DOWNLOAD_ARGS, "-package-only",
         "-output-bin", CODEX_IMAGE_NAME],
        cwd=CODEX_TOOLS, check=True,
    )
    if not image.is_file() or image.stat().st_size <= app.stat().st_size:
        raise RuntimeError("杰理工具未生成完整 CodexPet Flash 镜像")

    output = ROOT / "output"
    output.mkdir(exist_ok=True)
    dest = output / CODEX_IMAGE_NAME
    shutil.copyfile(image, dest)
    return dest


def build_screen_test(tool_dir: Path, jobs: int):
    TEST_BUILD.mkdir(parents=True, exist_ok=True)
    utils = SDK / "tools" / "utils"
    env = dict(os.environ, PATH=os.pathsep.join((str(tool_dir), str(utils), os.environ["PATH"])))
    subprocess.run(
        [str(utils / "make.exe"), "-f", "../firmware/Makefile", f"-j{jobs}",
         f"TOOL_DIR={tool_dir.as_posix()}"],
        cwd=SDK, env=env, check=True,
    )
    for name in PACK_TOOLS:
        shutil.copyfile(CODEX_TOOLS / name, TEST_BUILD / name)
    app = TEST_BUILD / "app.bin"
    extract_app_bin(tool_dir, TEST_BUILD / "devkit.elf", app, TEST_BUILD)

    image = TEST_BUILD / TEST_IMAGE_NAME
    image.unlink(missing_ok=True)
    subprocess.run(
        [str(TEST_BUILD / "isd_download.exe"), *TEST_DOWNLOAD_ARGS, "-package-only",
         "-output-bin", TEST_IMAGE_NAME],
        cwd=TEST_BUILD, check=True,
    )
    if not image.is_file() or image.stat().st_size <= app.stat().st_size:
        raise RuntimeError("杰理工具未生成完整测试 Flash 镜像")
    output = ROOT / "output"
    output.mkdir(exist_ok=True)
    dest = output / TEST_IMAGE_NAME
    shutil.copyfile(image, dest)
    return dest


def flash_device(target: str):
    """通过 isd_download.exe 烧录到已进入 WL83 UBOOT 模式的设备，若安装了 CH32 工具则自动触发进 Boot。"""
    ch32_tools = Path(r"D:\Embedded\AC792\CH32X035-AutoFlash\tools")
    ch32_py = Path(r"D:\Embedded\AC792\CH32X035-AutoFlash\.venv\Scripts\python.exe")
    if ch32_tools.is_dir() and ch32_py.is_file():
        subprocess.run(
            [str(ch32_py), "-c",
             "import sys; sys.path.insert(0, r'" + str(ch32_tools) + "'); "
             "from jl_session import DebugSession; s = DebugSession(); st = s.connect(); "
             "st.get('boot_confirmed') or s.control(True, 14); s.disconnect()"],
            check=True,
        )
    if target == "codex_pet":
        work_dir = CODEX_TOOLS
        args = (*CODEX_DOWNLOAD_ARGS, "-wait", "3000", "-reboot", "50")
    else:
        work_dir = TEST_BUILD
        args = (*TEST_DOWNLOAD_ARGS, "-wait", "300", "-reboot", "50")
    subprocess.run([str(work_dir / "isd_download.exe"), *args], cwd=work_dir, check=True)
    # 烧录完成后通过 CH32 硬断电重启，确保 USB CDC (COM 口) 重新枚举
    autoflash = ch32_tools / "autoflash.py"
    if autoflash.is_file() and ch32_py.is_file():
        subprocess.run([str(ch32_py), str(autoflash), "reset"], check=False)


def main():
    parser = argparse.ArgumentParser(description="编译/烧录 AC7922AF DevKit 固件（默认 Codex 宠物）")
    parser.add_argument("--target", choices=("codex_pet", "test"), default="codex_pet",
                        help="构建目标：codex_pet（默认，Codex 宠物）或 test（彩条/触摸最小测试）")
    parser.add_argument("--tool-dir", type=Path, default=default_tool_dir(),
                        help="PI32 编译工具链 bin 目录")
    parser.add_argument("-j", "--jobs", type=int, default=8, help="并行编译线程数")
    parser.add_argument("--flash", action="store_true", help="编译完成后自动烧录并重启设备")
    args = parser.parse_args()

    tool_dir = args.tool_dir.resolve()
    if not (tool_dir / "clang.exe").is_file():
        raise SystemExit(f"未找到编译工具链: {tool_dir / 'clang.exe'}")

    if args.target == "codex_pet":
        result = build_codex_pet(tool_dir, args.jobs)
    else:
        result = build_screen_test(tool_dir, args.jobs)
    print(f"已生成 {result}")
    if args.flash:
        flash_device(args.target)


if __name__ == "__main__":
    main()
