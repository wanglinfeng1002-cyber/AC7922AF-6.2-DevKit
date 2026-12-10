"""macOS Universal 自动烧录工具的离线回归测试。"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MACOS_DIR = ROOT / "tools" / "macos"
sys.path.insert(0, str(MACOS_DIR))
import flash_devkit_mac as mac_flash  # noqa: E402


class MacosFlasherTests(unittest.TestCase):
    def test_bundled_files_and_permissions(self):
        required = (
            "autoflash_cli",
            "jl_host_probe",
            "jl_legacy_probe",
            "install_capture_service.sh",
            "flash_devkit_mac.py",
            "com.sila.ac792.wl83-capture.plist",
            "README.md",
        )
        for name in required:
            path = MACOS_DIR / name
            self.assertTrue(path.is_file(), name)
        if os.name == "posix":
            for exe in ("autoflash_cli", "jl_host_probe", "jl_legacy_probe",
                        "install_capture_service.sh", "flash_devkit_mac.py"):
                self.assertTrue(os.access(MACOS_DIR / exe, os.X_OK), exe)
        # Ensure proprietary Objective-C probe sources are not bundled publicly.
        self.assertEqual(list(MACOS_DIR.glob("*.m")), [])
        self.assertEqual(list(MACOS_DIR.glob("*.h")), [])

    def test_validate_firmware_headers_and_alignment(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for pid in (b"AC792N_STORY", b"FRENIX_CHIP62"):
                good = root / f"{pid.decode()}.bin"
                good.write_bytes(b"\xff" * 16 + pid + b"\xff" * (4096 - 16 - len(pid)))
                self.assertEqual(len(mac_flash.validate_firmware(good)), 4096)

            unaligned = root / "unaligned.bin"
            unaligned.write_bytes(b"\xff" * 16 + b"AC792N_STORY" + b"\xff" * 100)
            with self.assertRaises(mac_flash.FlashError):
                mac_flash.validate_firmware(unaligned)

            bad_header = root / "bad_header.bin"
            bad_header.write_bytes(b"\xff" * 4096)
            with self.assertRaises(mac_flash.FlashError):
                mac_flash.validate_firmware(bad_header)

    def test_parse_inventory_and_same_hub_boot_matching(self):
        snap = {
            "devices": [
                {"id": "10", "parent": "1", "vid": 0x1A86, "pid": 0x8091, "serial": "", "location": 0x02110000, "names": [], "is_boot": False, "is_autoflash": False},
                {"id": "11", "parent": "10", "vid": 0x1A86, "pid": 0xFE07, "serial": "AF-AAA", "location": 0x02111000, "names": ["AutoFlash"], "is_boot": False, "is_autoflash": True},
                {"id": "12", "parent": "10", "vid": 0x4C4A, "pid": 0x2942, "serial": "", "location": 0x02112000, "names": ["WL83UBOOT1.00"], "is_boot": True, "is_autoflash": False},
                {"id": "20", "parent": "2", "vid": 0x1A86, "pid": 0x8091, "serial": "", "location": 0x02120000, "names": [], "is_boot": False, "is_autoflash": False},
                {"id": "21", "parent": "20", "vid": 0x1A86, "pid": 0xFE07, "serial": "AF-BBB", "location": 0x02121000, "names": ["AutoFlash"], "is_boot": False, "is_autoflash": True},
                {"id": "22", "parent": "20", "vid": 0x4C4A, "pid": 0x2942, "serial": "", "location": 0x02122000, "names": ["WL83UBOOT1.00"], "is_boot": True, "is_autoflash": False},
            ]
        }
        with self.assertRaises(mac_flash.FlashError):
            mac_flash.find_boot_for_autoflash(snap)
        self.assertEqual(mac_flash.find_boot_for_autoflash(snap, serial_number="af-aaa")["location"], 0x02112000)
        self.assertEqual(mac_flash.find_boot_for_autoflash(snap, location_id=0x02122000)["id"], "22")

        text_sample = (
            "+-o Root <class IORegistryEntry, id 0x1, registered>\n"
            "  +-o USB2.0 Hub <class IOUSBHostDevice, id 0x10, registered>\n"
            '      "idVendor" = 6790\n'
            '      "idProduct" = 32913\n'
            '      "locationID" = 34668544\n'
            "    +-o WL83UBOOT1.00 <class IOUSBHostDevice, id 0x12, registered>\n"
            '        "idVendor" = 19530\n'
            '        "idProduct" = 10562\n'
            '        "locationID" = 34676736\n'
            '        "USB Product Name" = "WL83UBOOT1.00"\n'
        )
        parsed = mac_flash.parse_inventory(mac_flash.parse_ioreg_text(text_sample))
        boots = [d for d in parsed["devices"] if d["is_boot"]]
        self.assertEqual(len(boots), 1)
        self.assertEqual(boots[0]["parent"], "16")
        self.assertEqual(boots[0]["location"], 34676736)

    def test_cli_help_exits_zero(self):
        proc = subprocess.run(
            [sys.executable, "-X", "utf8", str(MACOS_DIR / "flash_devkit_mac.py"), "--help"],
            capture_output=True, text=True, encoding="utf-8", check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("flash", proc.stdout)


if __name__ == "__main__":
    unittest.main()
