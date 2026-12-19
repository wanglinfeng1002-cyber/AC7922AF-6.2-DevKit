#!/usr/bin/env python3
"""Build the optional Windows AutoFlash CLI bridge (autoflash_cli.exe) from AutoFlash SDK."""
import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent


def default_gcc() -> Path:
    env_cc = os.environ.get("CC")
    if env_cc:
        return Path(env_cc)
    found = shutil.which("gcc") or shutil.which("cc")
    return Path(found) if found else Path("gcc")


GCC = default_gcc()


def build_bridge(sdk: Path, output: Path, gcc: Path = GCC) -> None:
    # Extend Windows HID product discovery while keeping SDK VID/PID,
    # status signature, serial binding, and same-Hub download verification intact.
    source = (sdk / "src/autoflash_sdk.c").read_text(encoding="utf-8")
    check = "if (matches_product_name(prod)) {"
    if source.count(check) != 1:
        raise SystemExit("AutoFlash SDK 的 Windows 枚举逻辑已变化，请核对版本。")
    source = '#include "autoflash_name.h"\n' + source.replace(
        check, "if (matches_product_name(prod) || macdisplay_autoflash_name(prod)) {"
    )
    adapter = (sdk / "examples/autoflash_adapter.c").read_text(encoding="utf-8")
    for name in ("autoflash_enter_boot", "autoflash_restart"):
        call = f"{name}(h, 300, 2500, 50, &st)"
        if adapter.count(call) != 1:
            raise SystemExit("AutoFlash SDK 时序接口已变化，请核对版本。")
        adapter = adapter.replace(call, f"{name}(h, 3000, 3500, 100, &st)")
    marker = '    } else if (strcmp(cmd, "restart") == 0) {'
    if adapter.count(marker) != 1:
        raise SystemExit("AutoFlash CLI 已变化，请核对版本。")
    adapter = adapter.replace(
        marker,
        """
    } else if (strcmp(cmd, "recover-boot") == 0) {
        rc = autoflash_enter_boot(h, 4500, 5000, 500, &st);
        if (rc == AUTOFLASH_OK) print_status_json(&info, &st);
"""
        + marker,
    )
    with tempfile.TemporaryDirectory() as temp:
        variant = Path(temp) / "autoflash_macdisplay.c"
        variant.write_text(source, encoding="utf-8")
        cli = Path(temp) / "adapter.c"
        cli.write_text(adapter, encoding="utf-8")
        subprocess.run(
            [
                str(gcc),
                "-O2",
                "-s",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{sdk / 'include'}",
                f"-I{HERE}",
                str(variant),
                str(cli),
                "-lhid",
                "-lsetupapi",
                "-lcfgmgr32",
                "-o",
                str(output),
            ],
            check=True,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--gcc", type=Path, default=GCC)
    args = parser.parse_args()
    build_bridge(args.sdk, args.output, args.gcc)
