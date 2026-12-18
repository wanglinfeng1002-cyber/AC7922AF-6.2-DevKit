#!/bin/bash
set -euo pipefail
cd "$HOME/.codex_pet_host"
exec "$HOME/.codex_pet_host/venv/bin/python" "$HOME/.codex_pet_host/macos/codex_host_ui.py" --auto-start
