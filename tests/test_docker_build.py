"""Offline checks for the Mac build and the hand-off to the USB flasher."""
from contextlib import ExitStack
from pathlib import Path
from types import SimpleNamespace
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import build
from tools.macos import docker_build as docker, flash_devkit_mac as mac


class DockerBuildTests(unittest.TestCase):
    def setUp(self):
        suppress = patch("builtins.print")
        suppress.start()
        self.addCleanup(suppress.stop)

    @unittest.skipUnless(sys.platform == "darwin", "macOS lock")
    def test_concurrent_build_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            with docker.build_lock(root):
                with self.assertRaisesRegex(RuntimeError, "任务在运行"), docker.build_lock(root):
                    self.fail("the second build must be refused")

    def test_compilation_is_offline_and_only_target_is_writable(self):
        root = Path("/tmp/a b/工程")
        work = root / ".build/docker/cache/test"
        args = docker.container_command(root, work, 4, "test")
        self.assertEqual(args[args.index("--platform") + 1], "linux/amd64")
        self.assertEqual(args[args.index("--network") + 1], "none")
        self.assertNotIn("--privileged", args)
        self.assertNotIn("--device", args)
        self.assertEqual(args[-2:], ["4", "test"])
        volumes = [args[i + 1] for i, arg in enumerate(args) if arg == "-v"]
        self.assertIn(f"{root / 'sdk'}:/work/sdk:ro", volumes)
        self.assertIn(f"{root / 'firmware'}:/work/firmware:ro", volumes)
        self.assertEqual([v for v in volumes if not v.endswith(":ro")], [f"{work}:/work/.build/test:rw"])

    def test_image_built_only_on_cache_miss(self):
        with patch.object(docker.shutil, "which", return_value="docker"), \
                patch.object(subprocess, "run") as run:
            run.return_value.returncode = 0
            docker.ensure_image()
            self.assertEqual(run.call_count, 2)
            run.reset_mock()
            run.side_effect = [subprocess.CompletedProcess([], n) for n in (0, 1, 0)]
            docker.ensure_image()
            self.assertEqual(run.call_args.args[0][:2], ["docker", "build"])
            self.assertIn(docker.IMAGE, run.call_args.args[0])

    def test_ini_comment_does_not_create_a_section(self):
        with tempfile.TemporaryDirectory() as tmp:
            ini = Path(tmp) / "isd_config.ini"
            original = "[EXTRA_CFG_PARAM]\nPID=AC792N_STORY;\n  [长度16byte,示例]\nVID=0.01;\n[SYS_CFG_PARAM]\n"
            ini.write_text(original, encoding="utf-8")
            build.prepare_linux_ini(ini)
            self.assertEqual(ini.read_text(encoding="utf-8"), original.replace("  [长度16byte,示例]\n", ""))

    def test_missing_docker_does_not_start_build(self):
        with patch.object(docker.shutil, "which", return_value=None), patch.object(subprocess, "run") as run:
            with self.assertRaisesRegex(RuntimeError, "找不到 docker"):
                docker.ensure_image()
            run.assert_not_called()

    def test_bad_output_not_published(self):
        with tempfile.TemporaryDirectory() as tmp:
            test = Path(tmp) / "image.bin"
            good = bytearray(4096)
            good[4:8] = b"0.01"
            good[16:28] = b"AC792N_STORY"
            test.write_bytes(good)
            build.validate_image(test, 1024)
            for data in (good[:-1], bytes(4096), good.replace(b"0.01", b"0.99"),
                         good.replace(b"STORY", b"OTHER")):
                test.write_bytes(data)
                with self.assertRaises(RuntimeError):
                    build.validate_image(test, 1024)

    def test_failed_recheck_never_flashes_or_publishes(self):
        with patch.object(build, "check_sdk", side_effect=[10622, RuntimeError("modified")]), \
                patch.object(docker, "run_build", return_value=Path("/tmp/empty")), \
                patch.object(build, "publish_image") as publish, patch.object(mac, "flash_build") as flash:
            with self.assertRaisesRegex(RuntimeError, "modified"):
                build.build_and_deploy(None, SimpleNamespace(jobs=4, target="test", flash=True))
            publish.assert_not_called()
            flash.assert_not_called()

    def test_target_and_flash_opt_in(self):
        with ExitStack() as stack:
            stack.enter_context(patch.object(sys, "platform", "darwin"))
            stack.enter_context(patch.object(docker, "build_lock"))
            stack.enter_context(patch.object(build, "check_sdk", return_value=10622))
            compile_run = stack.enter_context(patch.object(docker, "run_build", return_value=Path("obj")))
            publish = stack.enter_context(patch.object(build, "publish_image", return_value=build.ROOT / "build.py"))
            flash = stack.enter_context(patch.object(mac, "flash_build"))
            with patch.object(sys, "argv", ["build.py"]):
                build.main()
            compile_run.assert_called_with(build.ROOT, 8, "hw_test")
            flash.assert_not_called()
            with patch.object(sys, "argv", ["build.py", "--target", "test", "--flash", "--device", "A"]):
                build.main()
            compile_run.assert_called_with(build.ROOT, 8, "test")
            publish.assert_called_with(Path("obj") / build.TEST_IMAGE_NAME)
            flash.assert_called_once_with(publish.return_value, "A")


class FlashPreflightTests(unittest.TestCase):
    def setUp(self):
        ctx = ExitStack()
        self.addCleanup(ctx.close)
        ctx.enter_context(patch.object(mac, "check_capture_service"))
        ctx.enter_context(patch.object(mac, "HELPER", mac.LOCAL_HELPER))
        self.inventory = ctx.enter_context(patch.object(mac, "inventory", return_value={"devices": []}))
        self.auto = ctx.enter_context(patch.object(mac, "run_autoflash"))
        self.auto.return_value = {"devices": [{"device_id": "P1", "serial_number": "SN1"}]}
        self.start = ctx.enter_context(patch.object(mac, "main"))

    def test_service_and_ports(self):
        with patch.object(mac, "HELPER", Path(__file__)):
            with self.assertRaisesRegex(mac.FlashError, "USB 服务"):
                mac.flash_build("fw.bin", None)
        self.inventory.return_value = {"devices": [{"is_boot": True}]}
        with self.assertRaisesRegex(mac.FlashError, "下载设备"):
            mac.flash_build("fw.bin", None)
        self.auto.assert_not_called()
        self.start.assert_not_called()

    def test_board_identity_and_no_multiple_devices(self):
        with self.assertRaises(mac.FlashError):
            mac.flash_build("fw.bin", "SN2")
        for boards in ([], [{"device_id": "P1"}], [{"device_id": "P1"}, {"device_id": "P2"}]):
            self.auto.return_value = {"devices": boards}
            with self.assertRaises(mac.FlashError):
                mac.flash_build("fw.bin", None)
        self.start.assert_not_called()

    def test_passes_actual_serial_not_explicit_port(self):
        mac.flash_build("fw.bin", "p1")
        self.start.assert_called_once_with(["flash", "fw.bin", "--device", "SN1", "--logs-sec", "15"])
