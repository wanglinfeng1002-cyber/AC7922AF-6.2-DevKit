from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import build


class BuildGuardTests(unittest.TestCase):
    def test_failed_build_checks_sdk_again_and_does_not_flash(self):
        with patch.object(sys, "argv", ["build.py", "--target", "test", "--flash"]), \
             patch.object(build, "check_flash_host"), \
             patch.object(build, "check_sdk") as check, \
             patch.object(build, "build_screen_test", side_effect=subprocess.CalledProcessError(1, "make")), \
             patch.object(build, "flash_device") as flash:
            with self.assertRaises(subprocess.CalledProcessError):
                build.main()
            self.assertEqual(check.call_count, 2)
            flash.assert_not_called()

    def test_post_build_integrity_failure_blocks_flash(self):
        with patch.object(sys, "argv", ["build.py", "--target", "test", "--flash"]), \
             patch.object(build, "check_flash_host"), \
             patch.object(build, "check_sdk", side_effect=[10592, RuntimeError("integrity")]), \
             patch.object(build, "build_screen_test", return_value=Path("test.bin")), \
             patch.object(build, "flash_device") as flash:
            with self.assertRaisesRegex(RuntimeError, "integrity"):
                build.main()
            flash.assert_not_called()

    def test_product_partitions_reject_moved_vm_and_ambiguous_size(self):
        base = (b"FLASH_SIZE=16M;\nPID=FRENIX_CHIP62;\n"
                b"VM_ADR=0xC00000;\nVM_LEN=40K;\nVM_OPT=1;\n"
                b"BTIF_ADR=0xC0A000;\nBTIF_LEN=0x1000;\nBTIF_OPT=1;\n"
                b"PETA_ADR=0xC10000;\nPETA_LEN=0x3E0000;\nPETA_OPT=1;\n")
        with tempfile.TemporaryDirectory() as tmp:
            ini = Path(tmp) / "isd_config.ini"
            ini.write_bytes(base)
            build.check_product_partitions(ini, "workspace")
            for contents, field in ((base.replace(b"0xC00000", b"0"), "VM_ADR"),
                                    (base + b"FLASH_SIZE=8M;\n", "FLASH_SIZE")):
                ini.write_bytes(contents)
                with self.assertRaisesRegex(RuntimeError, field):
                    build.check_product_partitions(ini, "workspace")

    def test_app_pack_layout_requires_official_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            ld = root / "sdk.ld"
            output = root / "app.bin"
            with patch.object(build.subprocess, "run") as run:
                ld.write_text("data_lma = 0;\n")
                with self.assertRaisesRegex(RuntimeError, "unknown"):
                    build.extract_app_bin(root, root / "test.elf", output, ld)
                run.assert_not_called()

                def fake_process(argv, *, cwd, check):
                    if "-j" in argv:
                        Path(argv[-1]).write_bytes(argv[argv.index("-j") + 1].encode())
                    else:
                        self.assertEqual(argv[1:], ["-dict", "text.bin", "-input", "ram0_data.bin", "0",
                                                   "data.bin", "0", "-o", "compress.bin"])
                        (cwd / "compress.bin").write_bytes(b"LZ4")

                run.side_effect = fake_process
                ld.write_text("data_lma = text_begin + SIZEOF(.text);\n")
                build.extract_app_bin(root, root / "test.elf", output, ld)
                self.assertEqual(output.read_bytes(), b".text.data.dcache_ram_data.video_ram_data.ram0_data")
                ld.write_text("data_lma = text_begin + SIZEOF(.text) + SIZEOF(.dcache_ram_data)"
                              " + SIZEOF(.video_ram_data) + SIZEOF(.ram0_data);\n")
                build.extract_app_bin(root, root / "test.elf", output, ld)
                self.assertEqual(output.read_bytes(), b".text.dcache_ram_data.video_ram_dataLZ4")
