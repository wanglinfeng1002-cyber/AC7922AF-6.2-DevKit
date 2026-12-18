"""按 Windows 2.2.0 离线烧录器规格发布已验收的黑猫工位镜像。"""
import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import tempfile
import zipfile
from pathlib import Path

from build_bridge import build_bridge

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PACK = ROOT / ".build/angry_cat/pack"
VERSION = "2.2.1"
EXE = "AngryCatFlasher.exe"
RELEASE = f"AngryCat-Offline-Flasher-{VERSION}"
IMAGE = "AC7922AF_DevKit_AngryCat_full.bin"
# 每次更换发布固件，重新核对实机启动标识、同次链接的应用和完整镜像。
STAMP = "desk-v17 tail DMA Dec 18 2026 15:39:51"
APP_SHA = "f0a5ed6e0f6328cfaa45c2077c8d6f37e7beb225f9ac3aa7fbbe989f0c346ce7"
FULL_SHA = "aa99fd126ebb634b95519fea76bce3dee903c14494479be657c86054cb5ecbe9"
LOADER_SHA = "b2a48064fe659a63975a72ca5031f4b1811d1a8e7f650ea14c8d1b6a04e10461"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def publish(project, out, *props):
    subprocess.run(["dotnet", "publish", str(project), "-c", "Release", "-r", "win-x64",
                    "--self-contained", "true", "--ignore-failed-sources", "-p:NuGetAudit=false",
                    "-p:PublishSingleFile=true", "-p:IncludeNativeLibrariesForSelfExtract=true",
                    "-p:EnableCompressionInSingleFile=true", "-p:DebugType=None",
                    "-p:BaseIntermediateOutputPath=" + str(out) + "-obj/",
                    "-p:BaseOutputPath=" + str(out) + "-bin/", "-o", str(out), *props],
                   cwd=ROOT, check=True)


def package(stage, sdk):
    image = (ROOT / "output" / IMAGE).read_bytes()
    app = (PACK / "app.bin").read_bytes()
    loader = (PACK / "wl83loader.bin").read_bytes()
    if (digest(image) != FULL_SHA or digest(app) != APP_SHA or
            (PACK / IMAGE).read_bytes() != image or digest(loader) != LOADER_SHA):
        raise ValueError("与已验收的黑猫工位固件、应用或加载器不一致")
    assets = ROOT / "firmware/codex_pet/assets/angry_cat"
    info = {}
    for name in ("desk.bin", "sound.bin"):
        data = (assets / name).read_bytes()
        if not data or app.count(data) != 1:
            raise ValueError(f"未在同次链接的应用中核对到完整素材 {name}")
        info[name] = digest(data)
        print("ASSET_OK", name, len(data), info[name])

    build_bridge(sdk, stage / "autoflash_cli.exe")
    blobs = {"angry_cat.bin": image, "wl83loader.bin": loader,
             "autoflash_cli.exe": (stage / "autoflash_cli.exe").read_bytes(),
             "SOUNDS.md": (assets / "SOUNDS.md").read_bytes()}
    meta = dict(Version=VERSION, Edition="angry_cat", Stamp=STAMP, ImageSha256=FULL_SHA,
                ImageSize=len(image), Assets=info,
                Files={n: digest(b) for n, b in blobs.items()})
    manifest = stage / "manifest.json"
    manifest.write_bytes(json.dumps(meta, indent=2).encode())
    with zipfile.ZipFile(stage / "payload.zip", "w", zipfile.ZIP_STORED) as z:
        z.write(manifest, "manifest.json")
        for n, b in blobs.items():
            z.writestr(n, b)
    publish(HERE / "src/AngryCatFlasher.csproj", stage / "publish",
            "-p:Version=" + VERSION, "-p:PayloadManifest=" + str(manifest))
    base = stage / "publish" / EXE
    payload = stage / "payload.zip"
    folder = stage / RELEASE
    folder.mkdir()
    final = folder / EXE
    with final.open("wb") as f:
        for p in (base, payload):
            with p.open("rb") as src:
                shutil.copyfileobj(src, f)
        f.write(struct.pack("<QQ8s", base.stat().st_size, payload.stat().st_size, b"FXWS1PK!"))
    report = stage / "selftest.txt"
    proc = subprocess.run([str(final), "--self-test", str(report)], cwd=folder, timeout=90)
    text = report.read_text(encoding="utf-8-sig").strip() if report.exists() else ""
    print(text)
    if proc.returncode or not text.startswith("SELF_TEST_OK single_file=1 autoflash=1 edition=angry_cat"):
        raise RuntimeError("离线包自检未通过，停止发布")
    sha = digest(final.read_bytes())
    (folder / "SHA256.txt").write_text(f"{sha}  {EXE}\n", encoding="ascii")
    notes = (HERE / "使用说明.txt").read_text(encoding="utf8")
    (folder / "使用说明.txt").write_text(notes + "\nSHA-256  " + sha + "\n", encoding="utf-8-sig")
    dest = ROOT / "output" / RELEASE
    dest.mkdir(exist_ok=True)
    for f in folder.iterdir():
        f.replace(dest / f.name)
    if digest((dest / EXE).read_bytes()) != sha:
        raise RuntimeError("发布后文件校验失败")
    print("SINGLE_EXE_READY", dest / EXE, final.name, (dest / EXE).stat().st_size, sha)
    return dest, sha


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, default=ROOT.parent / "CH32X035-AutoFlash/sdk")
    parser.add_argument("--no-desktop", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="cat-singlefile-", dir=ROOT / ".build") as work:
        dest, sha = package(Path(work), args.sdk.resolve())
    if not args.no_desktop:
        desktop = Path.home() / "Desktop"
        with tempfile.TemporaryDirectory(dir=desktop) as tmp:
            copy = Path(tmp) / EXE
            shutil.copy2(dest / EXE, copy)
            if digest(copy.read_bytes()) != sha:
                raise RuntimeError("桌面副本校验失败")
            copy.replace(desktop / EXE)
        print("DESKTOP_READY", desktop / EXE, sha)
