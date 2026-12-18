import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class WifiHostTests(unittest.TestCase):
    def test_everest_radio_state_machine(self):
        compiler = os.environ.get("CC") or shutil.which("gcc")
        if not compiler:
            self.skipTest("GCC is not on PATH; on Windows use the DevKit preview toolchain")
        root = Path(__file__).resolve().parent / "wifi_host"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("wifi-test.exe" if os.name == "nt" else "wifi-test")
            subprocess.run([compiler, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(root),
                            str(root / "setup_wifi_test.c"), "-o", str(exe)], check=True, timeout=45)
            run = subprocess.run([str(exe)], check=True, timeout=10, text=True, capture_output=True)
            self.assertIn("Wi-Fi recovery scenarios passed", run.stdout)
