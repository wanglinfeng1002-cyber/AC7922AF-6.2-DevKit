#!/usr/bin/env bash
# Cross-compile and package AC7922AF_DevKit_FruitNinja_full.bin on macOS via jieli-ac792 Docker container.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
TOOLCHAIN_DIR=${AC792_TOOLCHAIN_DIR:?Set AC792_TOOLCHAIN_DIR to the Linux PI32 toolchain directory}
JLTOOLS_DIR=${AC792_JLTOOLS_DIR:?Set AC792_JLTOOLS_DIR to the Linux packaging tools directory}
IMAGE=${AC792_BUILD_IMAGE:-jieli-ac792:latest}
JOBS=${JOBS:-8}
MISANS_TTF=${COVERDESK_MISANS_TTF:-$ROOT/firmware/codex_pet/shared_fonts/MiSans-Medium.ttf}

[[ -x "$TOOLCHAIN_DIR/pi32v2/bin/clang" ]] || { echo "Missing clang in $TOOLCHAIN_DIR"; exit 1; }
[[ -x "$JLTOOLS_DIR/isd_download" ]] || { echo "Missing isd_download in $JLTOOLS_DIR"; exit 1; }
[[ -f "$MISANS_TTF" ]] || { echo "Missing MiSans TTF: $MISANS_TTF"; exit 1; }

echo "[PvZ Build] Checking SDK integrity..."
python3 "$ROOT/build.py" --check-sdk

echo "[PvZ Build] Compiling PVZ=1 inside $IMAGE..."
mkdir -p "$ROOT/.build/pvz/obj" "$ROOT/.build/pvz/pack" "$ROOT/output"
docker run --rm --network none --platform linux/amd64 --ulimit nofile=16384:16384 \
    -v "$ROOT:/work" \
    -v "$TOOLCHAIN_DIR:/opt/jieli:ro" \
    "$IMAGE" \
    make -C /work/firmware/codex_pet/board/wl83 \
        build LINK_AT=1 -j"$JOBS" \
        TOOL_DIR=/opt/jieli/pi32v2/bin \
        BUILD_DIR=/work/.build/pvz/obj \
        OUT_ELF=/work/.build/pvz/pvz.elf \
        PACK_DIR=/work/.build/pvz/pack \
        AQUARIUM=0 PVZ=1 DEVKIT_WORKSPACE=1

echo "[PvZ Build] Preparing pack directory, MiSans subset font, and TF assets..."
COVERDESK_MISANS_TTF="$MISANS_TTF" python3 - <<'PY'
import re, shutil
from pathlib import Path
import sys
root = Path.cwd()
sys.path.insert(0, str(root))
import build

pack = root / ".build/pvz/pack"
sdk_tools = root / "sdk/cpu/wl83/tools"
codex_assets = root / "firmware/codex_pet/assets"

# Verify partitions & strip standalone bracket comment line that Linux isd_download misparses as a section header
ini = pack / "isd_config.ini"
build.check_product_partitions(ini, "pvz")
raw_ini = ini.read_bytes()
cleaned_ini = re.sub(b"(?m)^[ \\t]*\\[" + "长度16byte".encode("utf-8") + b"[^\\r\\n]*\\r?\\n", b"", raw_ini)
# Also strip GBK-encoded variant if present
cleaned_ini = re.sub(b"(?m)^[ \\t]*\\[" + "长度16byte".encode("gbk") + b"[^\\r\\n]*\\r?\\n", b"", cleaned_ini)
ini.write_bytes(cleaned_ini)

for name in ("uboot.boot", "wl83loader.bin", "cfg_tool.bin", "ota.bin", "script.ver", "version.ver"):
    shutil.copyfile(sdk_tools / name, pack / name)
for name in ("cfg_tool.bin", "stream.bin", "tone_zh.cfg"):
    shutil.copyfile(codex_assets / "pack" / name, pack / name)

cfg = pack / "cfg"
if cfg.exists():
    shutil.rmtree(cfg)
build.pack_pvz_font(cfg, "pvz_misans.ttf")
build.stage_pvz_sd_assets(root / "output/pvz_sd")
print("Pack staging complete.")
PY

echo "[PvZ Build] Extracting app.bin and running Linux isd_download..."
docker run --rm --network none --platform linux/amd64 \
    -v "$ROOT:/work" \
    -v "$TOOLCHAIN_DIR:/opt/jieli:ro" \
    -v "$JLTOOLS_DIR:/opt/jltools:ro" \
    "$IMAGE" \
    bash -euo pipefail -c '
        cd /work/.build/pvz/pack
        for sec in text data dcache_ram_data video_ram_data ram0_data; do
            /opt/jieli/pi32v2/bin/objcopy -O binary -j ".$sec" /work/.build/pvz/pvz.elf "$sec.bin"
        done
        cat text.bin data.bin dcache_ram_data.bin video_ram_data.bin ram0_data.bin > app.bin
        rm -f text.bin data.bin dcache_ram_data.bin video_ram_data.bin ram0_data.bin
        cp /opt/jltools/isd_download /opt/jltools/fw_add /opt/jltools/ufw_maker .
        chmod +x isd_download fw_add ufw_maker
    '

python3 - <<'PY'
from pathlib import Path
import build
tools = [name.removesuffix(".exe") for name in (*build.PACK_TOOLS, "fw_add", "ufw_maker")]
build.prepare_product_app(Path(".build/pvz/pack"), tools)
PY

docker run --rm --network none --platform linux/amd64 \
    -v "$ROOT:/work" "$IMAGE" \
    bash -euo pipefail -c '
        cd /work/.build/pvz/pack
        ./isd_download isd_config.ini -gen2 -tonorflash -dev wl83 -boot 0x103000 -div1 \
            -uboot uboot.boot -app app.bin cfg_tool.bin \
            -res cfg stream.bin -tone tone_zh.cfg -extend-bin \
            -package-only -output-bin AC7922AF_DevKit_FruitNinja_full.bin
    '

python3 - <<'PY'
import hashlib, shutil
from pathlib import Path
root = Path.cwd()
src = root / ".build/pvz/pack/AC7922AF_DevKit_FruitNinja_full.bin"
dst = root / "output/AC7922AF_DevKit_FruitNinja_full.bin"
data = src.read_bytes()
assert len(data) <= 16 * 1024 * 1024 and len(data) > 256 * 1024, f"Unexpected image size: {len(data)}"
assert data[4:8] == b"0.01", f"Invalid VID header at [4:8]: {data[4:8]!r}"
shutil.copyfile(src, dst)
print(f"OK: {dst} ({len(data):,} bytes, VID={data[4:8].decode()}, sha256={hashlib.sha256(data).hexdigest()[:16]})")
PY
python3 "$ROOT/build.py" --check-sdk
