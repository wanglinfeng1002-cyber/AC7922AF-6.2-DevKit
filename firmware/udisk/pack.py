"""使用同一份上位机源码更新 DevKit 只读 U 盘中的 Windows 和 macOS 安装包。"""
import argparse
import hashlib
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
IMAGE = ROOT / "firmware/codex_pet/assets/udisk/udisk.img"


SHARED_FILES = ("codex_host_ui.py", "codex_tail.py", "antigravity_tail.py", "codebuddy_bridge.py", "workbuddy_tail.py", "workbuddy_balance.py", "codex_control.py", "requirements-host.txt")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host-repo", type=Path, default=ROOT.parent / "AC792N-CodexPets")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--windows-assistant", type=Path, help="独立助手分支构建的已验收 EXE")
    args = parser.parse_args()
    fat = runpy.run_path(str(args.host_repo / "tools/build-udisk.py"))
    original = IMAGE.read_bytes()
    files = fat["read_image"](original)
    # 指定 Windows 交付物时，只替换该平台的安装程序。
    if not args.windows_assistant:
        host = args.host_repo / "host"
        for name in (*SHARED_FILES, "codex_desktop_mac.py"):
            files["Mac/" + name] = (host / "tools" / name).read_text(encoding="utf-8").encode()
        for name in ("README.txt", "install.command"):
            files["Mac/" + name] = (host / "udisk/Mac" / name).read_text(encoding="utf-8").encode()
    installer = "Windows/CoverDesk.exe"
    payload = args.windows_assistant.read_bytes() if args.windows_assistant else files.get(installer)
    if payload is None or hashlib.sha256(payload).hexdigest() != (HERE / "windows-release.sha256").read_text().strip():
        raise SystemExit("请提供已核对的 Windows 通用助手 整合版安装程序")
    files[installer] = payload
    # Windows 安装盘只发布已核验的整合 EXE 和使用说明。
    files = {name: data for name, data in files.items()
             if not name.startswith("Windows/") or name == installer}
    for name, path, encoding in (
        ("安装消息同步.cmd", "安装消息同步.cmd", "ascii"),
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
    updated = fat["build_image"](directories[""], image_size=2 * 1024 * 1024)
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
