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
