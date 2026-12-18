"""Wrap a fresh board-specific SDK build as a Web Serial upgrade package."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

BOARD = "chipmoe-62-ac7922af-sd0b"


PREFIX = ("FRENIXUSB|" + BOARD + "|").encode("ascii")
PLACEHOLDER = PREFIX + b"UNSTAMPED-DEVKIT-ID!|"


def stamp_application(pack, inputs):
    app = pack / "app.bin"
    code = app.read_bytes()
    if code.count(PLACEHOLDER) != 1:
        raise ValueError("工作台应用的构建号占位符缺失或重复")
    digest = hashlib.sha256(code)
    for label, path in sorted(inputs):
        name = label.encode("utf-8")
        digest.update(len(name).to_bytes(4, "big") + name)
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    identity = PREFIX + digest.hexdigest()[:20].encode("ascii") + b"|"
    assert len(identity) == len(PLACEHOLDER)
    app.write_bytes(code.replace(PLACEHOLDER, identity))


def make_package(pack, output, tools):
    ini = (pack / "isd_config.ini").read_bytes()
    if not re.search(rb"(?m)^PID=FRENIX_CHIP62;", ini):
        raise ValueError("Unexpected upgrade product ID")
    identities = set(re.findall(rb"FRENIXUSB\|chipmoe-62-ac7922af-sd0b\|[0-9a-f]{20}\|",
                                (pack / "app.bin").read_bytes()))
    if len(identities) != 1:
        raise ValueError("Missing or ambiguous firmware build identity")
    build = identities.pop().decode("ascii")
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp)
        shutil.copy2(pack / "jl_isd.fw", stage / "jl_isd.fw")
        for name in ("ota.bin", "script.ver", "version.ver"):
            shutil.copy2(pack / name, stage / name)
            args = ["-type", "100"] if name == "ota.bin" else []
            subprocess.run([str(tools/"fw_add.exe"), "-noenc", "-fw", "jl_isd.fw",
                            "-add", name, *args, "-out", "jl_isd.fw"], cwd=stage, check=True)
        subprocess.run([str(tools/"ufw_maker.exe"), "-fw_to_ufw", "jl_isd.fw"], cwd=stage, check=True)
        payload = (stage / "jl_isd.ufw").read_bytes()
        if not 512 <= len(payload) <= 12*1024*1024:
            raise ValueError("Invalid UFW length")
        header = dict(format="FRENIX-USB-1", board=BOARD, build=build,
                      size=len(payload), sha256=hashlib.sha256(payload).hexdigest())
        created = stage / output.name
        created.write_bytes(json.dumps(header,separators=(",",":")).encode()+b"\n"+payload)
        created.replace(output)
    return output


def stage_aquarium(package, assets, output):
    """Publish only the selected aquarium build and its TF allowlist, never the card."""
    from build import AQUARIUM_SD_ASSET_MAP
    data = package.read_bytes()
    header, payload = data.split(b"\n", 1)
    meta = json.loads(header)
    sha = lambda blob: hashlib.sha256(blob).hexdigest()
    if not (meta["format"] == "FRENIX-USB-1" and meta["board"] == BOARD and
            re.fullmatch(re.escape(PREFIX.decode()) + r"[a-f0-9]{20}\|", meta["build"]) and
            512 <= len(payload) == meta["size"] <= 12*1024*1024 and sha(payload) == meta["sha256"]):
        raise ValueError("鱼缸网页包校验失败")
    names = [name for _, name in AQUARIUM_SD_ASSET_MAP] + ["misans.ttf"]
    if len(set(names)) != 30:
        raise ValueError("鱼缸素材清单不完整")
    release = {"board": BOARD, "build": meta["build"], "size": len(data),
               "sha256": sha(data), "assets": []}
    output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        root = Path(tmp) / "files"
        root.mkdir()
        (root / "aquarium.fxu").write_bytes(data)
        for name in names:
            src = assets / name
            if src.is_symlink() or not src.is_file() or not 4 <= src.stat().st_size <= (12 if name == "misans.ttf" else 4)*1024*1024:
                raise ValueError(name)
            blob = src.read_bytes()
            (root / name).write_bytes(blob)
            release["assets"].append(dict(name=name, size=len(blob), sha256=sha(blob)))
        raw = (json.dumps(release, indent=2) + "\n").encode()
        (root / "manifest.json").write_bytes(raw)
        dest = output / sha(raw)
        if dest.exists():
            if (dest.is_symlink() or not dest.is_dir() or
                    {p.name for p in dest.iterdir()} != {p.name for p in root.iterdir()} or
                    any(p.is_symlink() or not p.is_file() or p.read_bytes() != (root / p.name).read_bytes() for p in dest.iterdir())):
                raise ValueError("同名发布目录与本次构建不符")
        else:
            root.rename(dest)
    return dest
