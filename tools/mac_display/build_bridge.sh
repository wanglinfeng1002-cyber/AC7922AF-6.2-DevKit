#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

echo "[MacDisplayBridge] Building release binary..."
swift build -c release

BIN_PATH="$SCRIPT_DIR/.build/release/MacDisplayBridge"
if [[ ! -x "$BIN_PATH" ]]; then
    echo "Error: build did not produce $BIN_PATH" >&2
    exit 1
fi

INSTALL_DIR="$HOME/.codex_pet_host/bin"
mkdir -p "$INSTALL_DIR"
TMP_BIN="$INSTALL_DIR/.MacDisplayBridge.tmp.$$"
trap 'rm -f "$TMP_BIN"' EXIT
cp "$BIN_PATH" "$TMP_BIN"
chmod +x "$TMP_BIN"
# Atomic rename guarantees a fresh inode on Apple Silicon so macOS AMFI never SIGKILLs (137) stale vnode signatures.
codesign --force --sign - "$TMP_BIN"
codesign --verify --strict "$TMP_BIN"
# Verify USB initialization before replacing the installed bridge.
"$TMP_BIN" --list-devices >/dev/null
mv -f "$TMP_BIN" "$INSTALL_DIR/MacDisplayBridge"

echo "[MacDisplayBridge] Built: $BIN_PATH"
echo "[MacDisplayBridge] Installed: $INSTALL_DIR/MacDisplayBridge"
