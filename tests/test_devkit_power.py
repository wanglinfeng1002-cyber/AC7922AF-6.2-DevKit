import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


class PowerRegression(unittest.TestCase):
    def test_board_entry_points(self):
        fw = Path(__file__).resolve().parents[1] / "firmware"
        for path, bus in (("board.c", "iic1"),
                          ("codex_pet/board/wl83/board.c", "iic3"),
                          ("mac_display/board.c", "iic1")):
            if path.startswith("mac_display") and not (fw / path).exists():
                continue
            with self.subTest(path=path):
                source = (fw / path).read_text(encoding="utf-8")
                self.assertIn(f'devkit_power_start("{bus}");', source)
                self.assertIn('devkit_power.inc"', source)
                self.assertIn('lamp_update(', source)
                self.assertNotIn('IOCTL_PWM_SET_DUTY', source)
                self.assertNotIn('charger_write(', source)
        self.assertFalse((fw / "codex_pet/board/wl83/sgm41542s.c").exists())

    def test_batteryless_supply(self):
        root = Path(__file__).resolve().parents[1]
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            self.skipTest("Host C compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            stub = Path(tmp) / "asm/power/power_reset.h"
            stub.parent.mkdir(parents=True)
            stub.touch()
            for name in ("power_test", "power_pwm_test"):
                with self.subTest(name=name):
                    exe = Path(tmp) / (name + ".exe")
                    subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                                    "-Ifirmware", "-I", tmp, "tests/" + name + ".c",
                                    "firmware/sgm41542s.c", "-o", str(exe)], cwd=root, check=True)
                    subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
