"""使用同一份上位机源码更新 DevKit 只读 U 盘中的 Windows 和 macOS 安装包。"""
import argparse
import io
from pathlib import Path
import runpy
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
IMAGE = ROOT / "sdk/apps/AC7923AF_CodexPet/assets/udisk/udisk.img"
SHARED_FILES = ("codex_host_ui.py", "codex_tail.py", "antigravity_tail.py", "codex_control.py", "requirements-host.txt")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host-repo", type=Path, default=ROOT.parent / "AC792N-CodexPets")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    fat = runpy.run_path(str(args.host_repo / "tools/build-udisk.py"))
    original = IMAGE.read_bytes()
    files = fat["read_image"](original)
    host = args.host_repo / "host"
    shared = {name: (host / "tools" / name).read_text(encoding="utf-8").encode()
              for name in SHARED_FILES}
    archive = io.BytesIO()
    with ZipFile(archive, "w") as z:
        for name, data in shared.items():
            files["Mac/" + name] = data
            z.writestr(ZipInfo("tools/" + name), data, compress_type=ZIP_DEFLATED)
        for name in ("codex_desktop_ui.py", "codex_windows_runtime.py"):
            z.writestr(ZipInfo("tools/" + name), (host / "tools" / name).read_bytes(),
                       compress_type=ZIP_DEFLATED)
    files["Windows/host.zip"] = archive.getvalue()
    for source in (host / "tools/codex_desktop_mac.py", host / "udisk/Mac/install.command",
                   host / "udisk/Mac/README.txt"):
        files["Mac/" + source.name] = source.read_text(encoding="utf-8").encode()
    for name, path, encoding in (
        ("安装消息同步.cmd", "安装消息同步.cmd", "ascii"),
        ("Windows/install_sync.ps1", "install_sync.ps1", "utf-8-sig"),
        ("README.txt", "README.txt", "utf-8-sig"),
        ("Windows/README.txt", "Windows.txt", "utf-8-sig"),
    ):
        files[name] = (HERE / path).read_text(encoding="utf-8-sig").replace("\n", "\r\n").encode(encoding)

    directories = {"": []}
    for path, data in sorted(files.items()):
        parent = ""
        parts = path.split("/")
        for part in parts[:-1]:
            current = parent + part + "/"
            if current not in directories:
                directories[current] = []
                directories[parent].append(fat["Entry"](part, children=directories[current]))
            parent = current
        directories[parent].append(fat["Entry"](parts[-1], data=data))
    updated = fat["build_image"](directories[""])
    if fat["read_image"](updated) != files:
        raise SystemExit("U 盘镜像回读校验失败")
    if args.check and updated != original:
        raise SystemExit("U 盘镜像与安装脚本或上位机源码不一致")
    if updated != original:
        temporary = IMAGE.with_suffix(".img.tmp")
        temporary.write_bytes(updated)
        temporary.replace(IMAGE)
    print(f"U 盘校验通过，共 {len(files)} 个文件，镜像 {len(updated)} 字节")


if __name__ == "__main__":
    main()
