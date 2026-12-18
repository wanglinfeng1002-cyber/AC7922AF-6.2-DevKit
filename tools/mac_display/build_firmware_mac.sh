#!/usr/bin/env bash
# Compile and package AC7922AF_DevKit_MacDisplay_full.bin on macOS via Linux Docker container.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TOOLCHAIN_DIR="${AC792_TOOLCHAIN_DIR:-/Users/sila/Embedded/AC792/AC792N-SoundBox/toolchain/linux}"
ISD_DOWNLOAD="${AC792_ISD_DOWNLOAD:-/Users/sila/JeiLi/AC7922AF-AIGallery/sdk/cpu/wl83/tools/isd_download}"
IMAGE="${AC792_BUILD_IMAGE:-jieli-ac792}"
JOBS="${JOBS:-8}"

[[ -x "$TOOLCHAIN_DIR/common/bin/clang" ]] || { echo "Missing clang in $TOOLCHAIN_DIR" >&2; exit 1; }
[[ -x "$TOOLCHAIN_DIR/pi32v2/bin/lto-wrapper" ]] || { echo "Missing lto-wrapper in $TOOLCHAIN_DIR" >&2; exit 1; }
[[ -x "$TOOLCHAIN_DIR/pi32v2/bin/objcopy" ]] || { echo "Missing objcopy in $TOOLCHAIN_DIR" >&2; exit 1; }
[[ -x "$ISD_DOWNLOAD" ]] || { echo "Missing Linux isd_download: $ISD_DOWNLOAD" >&2; exit 1; }

python3 "$ROOT/build.py" --check-sdk
trap 'python3 "$ROOT/build.py" --check-sdk' EXIT

mkdir -p "$ROOT/.build/mac_display/obj" "$ROOT/.build/mac_display/pack" "$ROOT/output"

echo "[mac_display] Compiling ELF in Docker ($IMAGE)..."
docker run --rm --network none --platform linux/amd64 --ulimit nofile=16384:16384 \
    -v "$ROOT:/work" \
    -v "$TOOLCHAIN_DIR:/opt/jieli:ro" \
    -w /work \
    "$IMAGE" \
    make -f firmware/mac_display/Makefile build LINK_AT=1 -j"$JOBS" \
    TOOL_DIR=/opt/jieli/common/bin \
    CC=/opt/jieli/common/bin/clang \
    LD=/opt/jieli/pi32v2/bin/lto-wrapper \
    BUILD_DIR=/work/.build/mac_display/obj \
    PACK_DIR=/work/.build/mac_display/pack \
    OUT_ELF=/work/.build/mac_display/mac_display.elf

echo "[mac_display] Sanitizing isd_config.ini and verifying product partitions..."
python3 - "$ROOT" <<'PY'
from pathlib import Path
import re
import sys

root = Path(sys.argv[1])
sys.path.insert(0, str(root))
import build

ini = root / ".build/mac_display/pack/isd_config.ini"
raw = ini.read_text(encoding="utf-8", errors="ignore")
# Strip standalone bracket comment line that Linux isd_download misparses as a section header.
lines = []
for line in raw.splitlines():
    stripped = line.strip()
    if stripped.startswith("[长度16byte") and stripped.endswith("]"):
        continue
    lines.append(line)
ini.write_text("\n".join(lines) + "\n", encoding="utf-8")
build.check_product_partitions(ini, "mac_display")

ld_text = (root / ".build/mac_display/obj/sdk.ld").read_bytes()
modes = re.findall(rb"(?m)^\s*data_lma\s*=\s*([^;]+);", ld_text)
if len(modes) != 1:
    raise SystemExit("Unexpected sdk.ld data_lma layout")
mode = re.sub(rb"\s+", b"", modes[0])
if mode != b"text_begin+SIZEOF(.text)":
    raise SystemExit(f"Unsupported compressed data_lma mode in Linux packager: {mode!r}")
print("[mac_display] Partition & linker layout verified (normal uncompressed app.bin)")
PY

echo "[mac_display] Packaging full 16 MiB-aligned Flash image..."
PACK_DIR="$ROOT/.build/mac_display/pack"
for f in uboot.boot wl83loader.bin cfg_tool.bin ota.bin script.ver version.ver; do
    cp "$ROOT/sdk/cpu/wl83/tools/$f" "$PACK_DIR/$f"
done

docker run --rm --network none --platform linux/amd64 \
    -v "$ROOT:/work" \
    -v "$TOOLCHAIN_DIR:/opt/jieli:ro" \
    -v "$ISD_DOWNLOAD:/opt/isd_download:ro" \
    -w /work/.build/mac_display/pack \
    "$IMAGE" bash -euo pipefail -c '
    : > app.bin
    for sec in text data dcache_ram_data video_ram_data ram0_data; do
        /opt/jieli/pi32v2/bin/objcopy -O binary -j ".$sec" ../mac_display.elf "$sec.bin"
        cat "$sec.bin" >> app.bin
    done
    rm -f jl_isd.bin jl_isd.fw AC7922AF_DevKit_MacDisplay_full.bin
    rc=0
    /opt/isd_download isd_config.ini -gen2 -tonorflash -dev wl83 \
        -boot 0x103000 -div1 -uboot uboot.boot -app app.bin cfg_tool.bin \
        -extend-bin > package.log 2>&1 || rc=$?
    cat package.log
    if [ "$rc" -ne 0 ] && { [ "$rc" -ne 245 ] || ! grep -q "Device Offline" package.log; }; then
        exit "$rc"
    fi
    test -s jl_isd.bin
'

python3 - "$ROOT" <<'PY'
from pathlib import Path
import shutil
import sys

root = Path(sys.argv[1])
pack = root / ".build/mac_display/pack"
src = pack / "jl_isd.bin"
app = pack / "app.bin"
data = src.read_bytes()
if data[4:8] != b"0.01":
    raise SystemExit(f"Invalid VID header [4:8]={data[4:8]!r}, expected b'0.01'")
if data[16:28] != b"AC792N_STORY":
    raise SystemExit(f"Invalid PID header [16:28]={data[16:28]!r}, expected b'AC792N_STORY'")
if len(data) % 4096 != 0:
    raise SystemExit(f"Image size {len(data)} is not 4096-byte aligned")
if not (app.stat().st_size < len(data) <= 16 * 1024 * 1024):
    raise SystemExit(f"Image size {len(data)} out of range (app={app.stat().st_size})")

dest = root / "output/AC7922AF_DevKit_MacDisplay_full.bin"
shutil.copyfile(src, dest)
print(f"[mac_display] Image verified: {dest} ({len(data)} bytes, VID={data[4:8].decode()}, PID={data[16:28].decode()})")
PY

shasum -a 256 "$ROOT/output/AC7922AF_DevKit_MacDisplay_full.bin"
