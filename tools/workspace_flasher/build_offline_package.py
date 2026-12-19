#!/usr/bin/env python3
"""Build verified single-file Windows EXE (AIWorkspaceFlasher.exe) embedding firmware + 145 TF assets."""
import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
import sys
sys.path.insert(0, str(ROOT))
from build import DEFAULT_TARGET, IMAGE_NAMES

DEFAULT_FXU = (ROOT / "output" / IMAGE_NAMES[DEFAULT_TARGET]).with_suffix(".fxu")
DEFAULT_TF_STAGE = ROOT / "output" / "workspace_tf_stage"
DESKTOP = Path.home() / "Desktop"
TRAILER_MAGIC = b"FXWS1PK!"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


def make_readme(version: str, short_build: str, asset_count: int, total_mib: float, exe_sha: str) -> str:
    return (
        f"Cover Desk 6.2 英寸 · AI 工作台离线一键烧录单文件程序 v{version}\r\n"
        f"固件构建号：{short_build}  |  内置素材：{asset_count} 个（约 {total_mib:.1f} MiB，含 7 套 400×400@24fps 角色动画 + 字体）\r\n"
        f"SHA-256：{exe_sha}\r\n"
        "========================================================================\r\n\r\n"
        "一、特点\r\n"
        "1. 单文件绿色免安装：双击 AIWorkspaceFlasher.exe 直接运行，无需解压、无需安装 .NET、无需管理员权限、无需联网。\r\n"
        "2. 适用于已运行官方固件（卡片桌面 / 像素音乐与监控 / 全景天气时钟 / AI 工作台）的 Cover Desk 6.2 英寸触摸款。\r\n"
        "3. 设备内请预先插入 FAT32 格式 TF 卡，并确保剩余空间 ≥ 420 MB。\r\n\r\n"
        "二、使用步骤\r\n"
        "1. 用 USB-C 数据线将 Cover Desk 直连 Windows 电脑。\r\n"
        "2. 开始烧录或同步时，工具会自动暂停本机整合驱动并在完成后恢复；请勿同时打开其他串口工具。\r\n"
        "3. 双击 AIWorkspaceFlasher.exe，确认设备已识别后点击「一键安装固件并同步全部素材」。\r\n"
        "4. 中途断开或停止后，再次运行会自动跳过已有文件并从断点续传。\r\n"
        "5. 本工具仅负责固件与资源，不安装电脑端驱动。电脑端请从官网下载整合驱动包：https://frenix.cn/products/chipmoe-62/plays/#drivers\r\n"
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="1.0.0")
    parser.add_argument("--fxu", type=Path, default=DEFAULT_FXU)
    parser.add_argument("--tf-stage", type=Path, default=DEFAULT_TF_STAGE)
    parser.add_argument("--no-desktop", action="store_true")
    args = parser.parse_args()

    fxu_path = args.fxu.resolve()
    tf_stage = args.tf_stage.resolve()
    if not fxu_path.is_file():
        raise SystemExit(f"找不到离线固件：{fxu_path}")
    assets_json = tf_stage / "assets.json"
    if not assets_json.is_file():
        raise SystemExit(f"找不到素材清单：{assets_json}")

    # Verify .fxu header
    fxu_bytes = fxu_path.read_bytes()
    nl = fxu_bytes.find(b"\n", 0, 1024)
    meta = json.loads(fxu_bytes[:nl].decode("utf-8"))
    assert meta["format"] == "FRENIX-USB-1"
    assert meta["board"] == "chipmoe-62-ac7922af-sd0b"
    assert meta["size"] == len(fxu_bytes) - (nl + 1)
    assert meta["sha256"] == hashlib.sha256(fxu_bytes[nl + 1:]).hexdigest()
    short_build = meta["build"].split("|")[2]

    assets = json.loads(assets_json.read_text(encoding="utf-8"))
    assert len(assets) == 145, f"expected 145 assets, got {len(assets)}"
    total_mib = sum(a["size"] for a in assets) / (1024 * 1024)

    release_name = f"AIWorkspace-Offline-Flasher-{args.version}"
    out_root = ROOT / "output"
    out_root.mkdir(parents=True, exist_ok=True)
    release_dir = out_root / release_name
    if release_dir.exists():
        shutil.rmtree(release_dir)
    release_dir.mkdir(parents=True)

    with tempfile.TemporaryDirectory(prefix="ws-singlefile-", dir=ROOT / ".build") as tmp:
        stage = Path(tmp)
        pub = stage / "publish"
        subprocess.run([
            "dotnet", "publish", str(HERE / "src" / "AIWorkspaceFlasher.csproj"),
            "-c", "Release", "--ignore-failed-sources", "-o", str(pub),
            "-p:NuGetAudit=false",
            "-p:BaseIntermediateOutputPath=" + str(stage / "obj") + "/",
            "-p:BaseOutputPath=" + str(stage / "bin") + "/",
        ], cwd=ROOT, check=True)

        base_exe = pub / "AIWorkspaceFlasher.exe"
        if not base_exe.is_file():
            raise SystemExit("dotnet publish 未生成 AIWorkspaceFlasher.exe")

        # Build uncompressed payload.zip for O(1) random streaming access without temp extraction
        payload_zip = stage / "payload.zip"
        with zipfile.ZipFile(payload_zip, "w", compression=zipfile.ZIP_STORED) as zf:
            zf.write(fxu_path, "workspace.fxu")
            zf.write(assets_json, "assets.json")
            for item in assets:
                blob = tf_stage / f"{item['sha256']}.bin"
                if not blob.is_file() or blob.stat().st_size != item["size"]:
                    raise SystemExit(f"素材缺失或大小不符：{item['path']}")
                zf.write(blob, f"tf/{item['sha256']}.bin")

        # Combine: [base_exe] + [payload.zip] + [offset:u64][length:u64]["FXWS1PK!"]
        final_exe = release_dir / "AIWorkspaceFlasher.exe"
        base_size = base_exe.stat().st_size
        payload_size = payload_zip.stat().st_size
        with final_exe.open("wb") as out:
            with base_exe.open("rb") as src:
                shutil.copyfileobj(src, out, 4 * 1024 * 1024)
            with payload_zip.open("rb") as src:
                shutil.copyfileobj(src, out, 4 * 1024 * 1024)
            out.write(struct.pack("<QQ8s", base_size, payload_size, TRAILER_MAGIC))

    # Run self-test directly on the standalone single-file EXE (no external payload/ folder exists!)
    report_file = release_dir / "_selftest.tmp"
    subprocess.run([str(final_exe), "--self-test", str(report_file)], check=True)
    report = report_file.read_text(encoding="utf-8").strip()
    report_file.unlink()
    print("SELF_TEST:", report)
    if not report.startswith("SELF_TEST_OK single_file=1"):
        raise SystemExit(f"单文件离线自检失败：{report}")

    exe_sha = sha256_file(final_exe)
    exe_size = final_exe.stat().st_size
    (release_dir / "使用说明.txt").write_text(
        make_readme(args.version, short_build, len(assets), total_mib, exe_sha),
        encoding="utf-8-sig",
    )
    (release_dir / "SHA256.txt").write_text(f"{exe_sha}  AIWorkspaceFlasher.exe\r\n", encoding="utf-8")
    print(f"SINGLE_EXE_READY={final_exe} SIZE={exe_size} ({exe_size/1048576:.2f} MiB) SHA256={exe_sha}")

    # Remove superseded multi-file ZIP in output/
    old_out_zip = out_root / f"{release_name}-Win-x64.zip"
    if old_out_zip.is_file():
        old_out_zip.unlink()

    if not args.no_desktop and DESKTOP.is_dir():
        old_desk_zip = DESKTOP / f"{release_name}-Win-x64.zip"
        if old_desk_zip.is_file():
            old_desk_zip.unlink()
        desk_exe = DESKTOP / "AIWorkspaceFlasher.exe"
        tmp_desk = DESKTOP / ".AIWorkspaceFlasher.exe.tmp"
        shutil.copy2(final_exe, tmp_desk)
        if sha256_file(tmp_desk) != exe_sha:
            tmp_desk.unlink(missing_ok=True)
            raise SystemExit("复制到桌面的单文件 EXE 校验失败")
        tmp_desk.replace(desk_exe)
        print(f"DESKTOP_SINGLE_EXE={desk_exe} SIZE={exe_size} ({exe_size/1048576:.2f} MiB) SHA256={exe_sha}")


if __name__ == "__main__":
    main()
