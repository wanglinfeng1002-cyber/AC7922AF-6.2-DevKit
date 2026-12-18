from pathlib import Path
import argparse
import os
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
SUITE = HERE.parent / "wifi_host"


def main():
    parser = argparse.ArgumentParser(description="Run the Everest Wi-Fi C host regression tests")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        suite = Path(tmp) / ("wifi-test.exe" if os.name == "nt" else "wifi-test")
        subprocess.run([
            args.cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O2",
            "-I", str(SUITE),
            str(SUITE / "setup_wifi_test.c"), "-o", str(suite),
        ], check=True)
        subprocess.run([str(suite)], check=True)


if __name__ == "__main__":
    main()
