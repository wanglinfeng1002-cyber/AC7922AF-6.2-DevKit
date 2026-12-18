#!/usr/bin/env python3
"""Build a verified single-file Windows offline flasher EXE (MacDisplayFlasher.exe).

Synced from origin/cover-desk's trailer-append single-file EXE pattern
(tools/workspace_flasher/build_offline_package.py) combined with the pure C#
WL83 SCSI SPTD flasher (tools/cover_desk_flasher/src/Wl83Flasher.cs).

Binary layout of the final single-file EXE:
  [MacDisplayFlasher.exe (net8.0-windows PublishSingleFile SelfContained win-x64)]
  [payload.zip (ZIP_STORED: manifest.json + firmware.bin + wl83loader.bin + optional autoflash_cli.exe)]
  [offset: uint64 LE][length: uint64 LE][magic: b"MDFL1PK!"]  (24-byte trailer)
"""
import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DEFAULT_IMAGE = ROOT / "output" / "AC7922AF_DevKit_MacDisplay_full.bin"
DEFAULT_LOADER = ROOT / "sdk" / "cpu" / "wl83" / "tools" / "wl83loader.bin"
LOADER_SIZE = 36032
LOADER_SHA256 = "b2a48064fe659a63975a72ca5031f4b1811d1a8e7f650ea14c8d1b6a04e10461"
MAX_IMAGE_SIZE = 0xC00000  # 12 MiB
SECTOR_SIZE = 4096
TRAILER_MAGIC = b"MDFL1PK!"
TRAILER_STRUCT = struct.Struct("<QQ8s")
MANIFEST_FORMAT = "MACDISPLAY-OFFLINE-1"


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


def git_short_commit() -> str:
    try:
        res = subprocess.run(
            ["git", "rev-parse", "--short=12", "HEAD"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=True,
        )
        return res.stdout.strip() or "unknown"
    except Exception:
        return "unknown"


def validate_firmware_image(image_path: Path) -> tuple[int, str]:
    if not image_path.is_file():
        raise SystemExit(f"找不到 MacDisplay 固件镜像：{image_path}")
    data = image_path.read_bytes()
    size = len(data)
    if size <= 0 or size > MAX_IMAGE_SIZE or (size % SECTOR_SIZE) != 0:
        raise SystemExit(
            f"固件镜像大小无效：{size} 字节（必须为 4096 对齐且不超过 {MAX_IMAGE_SIZE} 字节）"
        )
    if data[4:8] != b"0.01" or data[0x10:0x1C] != b"AC792N_STORY":
        raise SystemExit(
            f"固件头校验失败：{image_path.name} 不是有效的 WL83 MacDisplay 完整镜像"
        )
    return size, sha256_bytes(data)


def validate_loader(loader_path: Path) -> str:
    if not loader_path.is_file():
        raise SystemExit(f"找不到 WL83 Loader：{loader_path}")
    data = loader_path.read_bytes()
    digest = sha256_bytes(data)
    if len(data) != LOADER_SIZE or digest != LOADER_SHA256:
        raise SystemExit(
            f"wl83loader.bin 校验失败：size={len(data)} (expected {LOADER_SIZE}), sha256={digest}"
        )
    return digest


def build_payload_zip(
    image_path: Path,
    loader_path: Path,
    payload_zip: Path,
    version: str,
    autoflash_cli: Path | None = None,
    git_commit: str | None = None,
) -> dict:
    fw_size, fw_sha = validate_firmware_image(image_path)
    loader_sha = validate_loader(loader_path)

    af_file = None
    af_size = 0
    af_sha = None
    if autoflash_cli is not None:
        if not autoflash_cli.is_file():
            raise SystemExit(f"找不到指定的 autoflash_cli.exe：{autoflash_cli}")
        af_file = "autoflash_cli.exe"
        af_size = autoflash_cli.stat().st_size
        af_sha = sha256_file(autoflash_cli)

    manifest = {
        "format": MANIFEST_FORMAT,
        "product": "AC7922AF-MacDisplay",
        "version": version,
        "git_commit": git_commit or git_short_commit(),
        "firmware_file": "firmware.bin",
        "firmware_size": fw_size,
        "firmware_sha256": fw_sha,
        "loader_file": "wl83loader.bin",
        "loader_size": LOADER_SIZE,
        "loader_sha256": loader_sha,
        "autoflash_cli_file": af_file,
        "autoflash_cli_size": af_size,
        "autoflash_cli_sha256": af_sha,
    }
    manifest_bytes = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8")

    # ZIP_STORED enables O(1) random-access streaming from the tail of the single-file EXE.
    with zipfile.ZipFile(payload_zip, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr("manifest.json", manifest_bytes)
        zf.write(image_path, "firmware.bin")
        zf.write(loader_path, "wl83loader.bin")
        if autoflash_cli is not None:
            zf.write(autoflash_cli, "autoflash_cli.exe")

    return manifest


def append_trailer_package(base_exe: Path, payload_zip: Path, final_exe: Path) -> tuple[int, int]:
    base_size = base_exe.stat().st_size
    payload_size = payload_zip.stat().st_size
    if base_size <= 0 or payload_size <= 64:
        raise ValueError(f"Invalid base_exe ({base_size}) or payload_zip ({payload_size})")
    with final_exe.open("wb") as out:
        with base_exe.open("rb") as src:
            shutil.copyfileobj(src, out, 4 * 1024 * 1024)
        with payload_zip.open("rb") as src:
            shutil.copyfileobj(src, out, 4 * 1024 * 1024)
        out.write(TRAILER_STRUCT.pack(base_size, payload_size, TRAILER_MAGIC))
    return base_size, payload_size


def read_trailer_package(exe_path: Path) -> tuple[int, int, bytes]:
    size = exe_path.stat().st_size
    if size <= TRAILER_STRUCT.size:
        raise ValueError("EXE 文件过小，不含离线包尾标")
    with exe_path.open("rb") as f:
        f.seek(-TRAILER_STRUCT.size, os.SEEK_END)
        trailer = f.read(TRAILER_STRUCT.size)
        offset, length, magic = TRAILER_STRUCT.unpack(trailer)
        if magic != TRAILER_MAGIC:
            raise ValueError(f"尾标魔数不匹配：{magic!r}")
        if offset <= 0 or length <= 64 or offset + length != size - TRAILER_STRUCT.size:
            raise ValueError(
                f"尾标偏移无效：offset={offset}, length={length}, file_size={size}"
            )
        f.seek(offset)
        payload = f.read(length)
    return offset, length, payload


def make_readme(manifest: dict, exe_sha: str) -> str:
    fw_kb = manifest["firmware_size"] / 1024.0
    af_line = (
        "已内嵌板载 CH32 AutoFlash 自动进 Boot 桥接程序（支持免按键自动进下载模式）"
        if manifest.get("autoflash_cli_file")
        else "支持 MacDisplay 在线自动进 Boot（JL_AUTO_BOOT）及直接识别 WL83UBOOT1.00 下载模式"
    )
    return (
        f"AC7922AF 6.2 英寸 · Mac 无线副屏单文件离线烧录工具 v{manifest['version']}\r\n"
        f"提交号：{manifest['git_commit']}  |  内置固件：{fw_kb:.1f} KiB ({manifest['firmware_sha256'][:12]})\r\n"
        f"EXE SHA-256：{exe_sha}\r\n"
        "========================================================================\r\n\r\n"
        "一、特点\r\n"
        "1. 单文件绿色免安装：双击 MacDisplayFlasher.exe 即可运行，无需解压、无需安装 .NET、无需联网。\r\n"
        f"2. 下载模式支持：{af_line}。\r\n"
        "3. 纯 C# 直通 WL83 SCSI SPTD 协议：内置校验后的 wl83loader.bin，写前自动备份完整 16 MiB Flash，"
        "差异扇区写入后逐字节回读校验（FLASH_VERIFY_OK）才软重启运行。\r\n\r\n"
        "二、使用步骤\r\n"
        "1. 使用 USB-C 数据线将 6.2 英寸设备直连 Windows 电脑（请只连接一台目标板）。\r\n"
        "2. 双击运行 MacDisplayFlasher.exe，并在弹出的 UAC 提示中允许管理员权限（访问 WL83 裸磁盘必需）。\r\n"
        "3. 若设备当前未运行 MacDisplay 且未内嵌 AutoFlash CLI，请按住 BOOT 键重新上电进入 WL83UBOOT1.00 模式。\r\n"
        "4. 确认窗口识别到设备后点击「一键安全烧录」，等待出现 FLASH_VERIFY_OK 与自动重启提示即可。\r\n"
        "5. 每次写前 16 MiB 完整备份与日志保存在 %LOCALAPPDATA%\\MacDisplayFlasher\\。\r\n"
    )


def publish_base_exe(stage: Path, version: str) -> Path:
    dotnet = shutil.which("dotnet")
    if not dotnet:
        raise SystemExit(
            "未检测到 dotnet SDK。请在安装 .NET 8 SDK 的 Windows 环境运行本脚本，"
            "或使用 --payload-only / --base-exe <预编译基础EXE> 参数。"
        )
    pub = stage / "publish"
    subprocess.run(
        [
            dotnet,
            "publish",
            str(HERE / "src" / "MacDisplayFlasher.csproj"),
            "-c",
            "Release",
            "--ignore-failed-sources",
            "-o",
            str(pub),
            "-p:NuGetAudit=false",
            f"-p:Version={version}",
            "-p:BaseIntermediateOutputPath=" + str(stage / "obj") + os.sep,
            "-p:BaseOutputPath=" + str(stage / "bin") + os.sep,
        ],
        cwd=ROOT,
        check=True,
    )
    base_exe = pub / "MacDisplayFlasher.exe"
    if not base_exe.is_file():
        raise SystemExit("dotnet publish 未生成 MacDisplayFlasher.exe")
    return base_exe


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="1.0.0", help="发布版本号，默认 1.0.0")
    parser.add_argument("--image", type=Path, default=DEFAULT_IMAGE, help="完整固件镜像路径")
    parser.add_argument("--loader", type=Path, default=DEFAULT_LOADER, help="wl83loader.bin 路径")
    parser.add_argument("--autoflash-cli", type=Path, default=None, help="可选：内嵌 autoflash_cli.exe")
    parser.add_argument(
        "--base-exe",
        type=Path,
        default=None,
        help="可选：直接基于已编译的 MacDisplayFlasher.exe 裸壳追加 payload.zip（跨平台秒级重打包）",
    )
    parser.add_argument(
        "--payload-only",
        action="store_true",
        help="仅生成并校验 payload.zip 与 manifest.json（不调用 dotnet publish）",
    )
    parser.add_argument("--out-dir", type=Path, default=None, help="自定义输出目录")
    parser.add_argument("--skip-self-test", action="store_true", help="跳过执行最终 EXE --self-test")
    args = parser.parse_args()

    image_path = args.image.resolve()
    loader_path = args.loader.resolve()
    af_path = args.autoflash_cli.resolve() if args.autoflash_cli else None

    release_name = f"MacDisplay-Offline-Flasher-{args.version}"
    release_dir = args.out_dir.resolve() if args.out_dir else (ROOT / "output" / release_name)
    if release_dir.exists():
        shutil.rmtree(release_dir)
    release_dir.mkdir(parents=True)

    build_tmp_parent = ROOT / ".build"
    build_tmp_parent.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="md-singlefile-", dir=build_tmp_parent) as tmp:
        stage = Path(tmp)
        payload_zip = stage / "payload.zip"
        manifest = build_payload_zip(image_path, loader_path, payload_zip, args.version, af_path)

        if args.payload_only:
            out_zip = release_dir / "payload.zip"
            shutil.copy2(payload_zip, out_zip)
            (release_dir / "manifest.json").write_text(
                json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
            )
            zip_sha = sha256_file(out_zip)
            (release_dir / "SHA256.txt").write_text(f"{zip_sha}  payload.zip\r\n", encoding="utf-8")
            print(
                f"PAYLOAD_READY={out_zip} SIZE={out_zip.stat().st_size} "
                f"FW_SHA256={manifest['firmware_sha256']} ZIP_SHA256={zip_sha}"
            )
            return

        if args.base_exe is not None:
            base_exe = args.base_exe.resolve()
            if not base_exe.is_file():
                raise SystemExit(f"找不到指定的 --base-exe：{base_exe}")
        else:
            base_exe = publish_base_exe(stage, args.version)

        final_exe = release_dir / "MacDisplayFlasher.exe"
        base_size, payload_size = append_trailer_package(base_exe, payload_zip, final_exe)

        # Verify trailer structure immediately in Python on every host OS.
        off, length, raw_zip = read_trailer_package(final_exe)
        assert off == base_size and length == payload_size
        assert sha256_bytes(raw_zip) == sha256_file(payload_zip)

    if not args.skip_self_test and sys.platform == "win32":
        report_file = release_dir / "_selftest.tmp"
        subprocess.run([str(final_exe), "--self-test", str(report_file)], check=True)
        report = report_file.read_text(encoding="utf-8").strip()
        report_file.unlink()
        print("SELF_TEST:", report)
        if not report.startswith("SELF_TEST_OK single_file=1"):
            raise SystemExit(f"单文件离线自检失败：{report}")

    exe_sha = sha256_file(final_exe)
    exe_size = final_exe.stat().st_size
    (release_dir / "使用说明.txt").write_text(make_readme(manifest, exe_sha), encoding="utf-8-sig")
    (release_dir / "SHA256.txt").write_text(f"{exe_sha}  MacDisplayFlasher.exe\r\n", encoding="utf-8")
    print(
        f"SINGLE_EXE_READY={final_exe} SIZE={exe_size} ({exe_size / 1048576:.2f} MiB) "
        f"FW_SHA256={manifest['firmware_sha256']} EXE_SHA256={exe_sha}"
    )


if __name__ == "__main__":
    main()
