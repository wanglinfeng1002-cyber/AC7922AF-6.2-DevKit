"""可在没有板卡的电脑上运行：python -m unittest discover -s tests -v。"""
import contextlib
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build
from firmware import flash_devkit
from firmware.assets import prepare_workbuddy_videos as assets
from web_package import PLACEHOLDER, stamp_application


class BuildIdentityTests(unittest.TestCase):
    def test_web_image_requires_vid_and_pid(self):
        with tempfile.TemporaryDirectory() as wd:
            image = Path(wd) / "image.bin"
            valid = bytes(4) + b"0.01" + bytes(8) + b"FRENIX_CHIP62" + b"\xff"*3
            image.write_bytes(valid)
            build.verify_web_header(image)
            for bad in (valid.replace(b"0.01", b"\xff"*4), valid[:16], bytes(32)):
                image.write_bytes(bad)
                with self.assertRaises(RuntimeError):
                    build.verify_web_header(image)

    def test_code_resources_and_order(self):
        with tempfile.TemporaryDirectory() as wd:
            d = Path(wd)
            (d / "cfg").write_bytes(b"sound A")
            (d / "rom").write_bytes(b"boot")
            entries = [(n, d / n) for n in ("cfg", "rom")]

            def build_id(code=b"A", inputs=entries):
                (d / "app.bin").write_bytes(code + PLACEHOLDER)
                stamp_application(d, inputs)
                return (d / "app.bin").read_bytes().split(b"|")[-2]

            first = build_id()
            self.assertRegex(first.decode(), "^[0-9a-f]{20}$")
            self.assertEqual(first, build_id(inputs=list(reversed(entries))))
            self.assertNotEqual(first, build_id(b"B"))
            (d / "cfg").write_bytes(b"sound B")
            self.assertNotEqual(first, build_id())
            self.assertNotEqual(build_id(), build_id(inputs=entries[1:]))

    def test_missing_or_duplicate_marker(self):
        with tempfile.TemporaryDirectory() as wd:
            pack = Path(wd)
            for raw in (b"", PLACEHOLDER * 2):
                (pack / "app.bin").write_bytes(raw)
                with self.assertRaises(ValueError):
                    stamp_application(pack, [])
                self.assertEqual(raw, (pack / "app.bin").read_bytes())


class FlashSafetyTests(unittest.TestCase):
    assistant = {"path": b"my-HID", "serial_number": "AF-1"}
    owner = {"id": r"USB\ASSISTANT\AF-1", "parent": "our hub", "vid": 1, "pid": 2, "is_boot": False}
    live = {"id": r"USB\RUNTIME\1234", "parent": "our hub", "vid": 0x303A, "pid": 0x4001, "is_boot": False}
    boot = {"id": "boot A", "parent": "our hub", "vid": 0x4C4A, "pid": 0x2942, "is_boot": True}

    def port(self, downloading, *devices):
        snap = {"devices": [self.owner, *devices], "owners": {"my-hid": self.owner["id"]}}
        return flash_devkit.check_port(snap, self.assistant, "1234", downloading)

    def test_paired_runtime_and_single_boot(self):
        self.assertEqual(self.port(False, self.live), self.live["id"])
        self.assertEqual(self.port(True, self.boot), self.boot["id"])

    def test_unknown_runtime_and_existing_boot(self):
        for device in (dict(self.live, id=r"USB\RUNTIME\9876"), self.boot):
            with self.assertRaises(RuntimeError):
                self.port(False, device)

    def test_duplicate_runtime(self):
        with self.assertRaises(RuntimeError):
            self.port(False, self.live, dict(self.live, id=r"USB\RUNTIME\9876"))

    def test_foreign_ambiguous_or_unidentified_boot(self):
        foreign = dict(self.boot, id="boot B", parent="another hub")
        for nodes in ([foreign], [self.boot, foreign], [dict(self.boot, is_boot=False)], [self.boot, self.live], []):
            with self.subTest(nodes=nodes), self.assertRaises(RuntimeError):
                self.port(True, *nodes)

    def test_driver_check_precedes_board_access_and_build(self):
        with patch.object(build, "check_flash_host", side_effect=RuntimeError("blocked")), \
             patch.object(build, "build_codex_pet") as compile_firmware, \
             patch.dict(sys.modules, {"autoflash": None}), \
             patch.object(sys, "argv", ["build.py", "--target", "workspace", "--flash"]):
            with self.assertRaisesRegex(RuntimeError, "blocked"):
                build.main()
            with self.assertRaisesRegex(RuntimeError, "blocked"):
                flash_devkit.program("workspace", "AF-1", "1234")
            compile_firmware.assert_not_called()


    def test_missing_helper_prevents_programming(self):
        with tempfile.TemporaryDirectory() as empty, patch.dict(build.os.environ, CH32_AUTOFLASH_HOME=empty), patch.object(build.subprocess, "run") as launch:
            with self.assertRaises(RuntimeError):
                build.flash_device("workspace")
            launch.assert_not_called()

    def test_network_capture_checks_same_stream_and_does_not_echo_raw_logs(self):
        session = Mock()
        fragments = ["boot id [DevKit] ready\nprivate-value\n[DeskWiFi] DHCP re",
                     "ady (saved)\n[EverestCloud] NTP time ready epoch=123\n",
                     "[EverestCloud] Open-Meteo ready city_id=456\n"]
        session.read_logs.side_effect = [dict(connected=True, capture_error=False, missed_bytes=0,
                                             log_cursor=10 + i, text=chunk, remaining=True)
                                         for i, chunk in enumerate(fragments, 1)]
        stream = io.StringIO()
        with contextlib.redirect_stdout(stream):
            flash_devkit.wait_for_log(session, 10, ["boot id", "[DevKit] ready"], verify_wifi=True)
        self.assertEqual([c.args[1] for c in session.read_logs.call_args_list], [10, 11, 12])
        out = stream.getvalue()
        self.assertIn("DHCP ready (saved)", out)
        self.assertIn("NTP time ready", out)
        self.assertIn("Open-Meteo ready", out)
        self.assertNotIn("private-value", out)
        self.assertNotIn("city_id", out)

    def test_network_capture_does_not_accept_ui_only(self):
        session = Mock()
        session.read_logs.return_value = dict(connected=True, capture_error=False, missed_bytes=0,
                                              log_cursor=2, text="[DevKit] ready", remaining=True)
        with patch.object(flash_devkit.time, "monotonic", side_effect=[0, 1, 91]):
            with self.assertRaisesRegex(RuntimeError, "应用已启动.*DHCP"):
                flash_devkit.wait_for_log(session, 1, ["[DevKit] ready"], verify_wifi=True)

    def observe_display(self, events):
        session = Mock()
        packets = iter(events)
        elapsed = 0

        def read(_, cursor):
            nonlocal elapsed
            elapsed, text = next(packets)
            return dict(connected=True, capture_error=False, missed_bytes=0, text=text,
                        log_cursor=cursor + 1, remaining=False)

        session.read_logs.side_effect = read
        with patch.object(flash_devkit.time, "monotonic", side_effect=lambda: elapsed), \
             patch.object(flash_devkit.time, "sleep"), contextlib.redirect_stdout(io.StringIO()):
            flash_devkit.wait_for_log(session, 0, ["build-id", "[DevKit] ready"], check_display=True)
        return session.read_logs.call_count

    def test_boot_requires_display_and_in_service_logs(self):
        packets = [(1, "build-id\n[LCD] PB1\n[DevKit] ready\n"),
                   (2, "[DevKit] first frame sub"), (3, "mitted\n"),
                   (10, "[POWER] USB type=3\n"), (20, "[POWER] USB type=3\n"),
                   (32, ""), (33, "")]
        self.assertEqual(self.observe_display(packets), 7)
        with self.assertRaisesRegex(RuntimeError, "首帧标记"):
            self.observe_display([packets[0], (25, "")])

    def test_watch_detects_crash_or_reboot_after_first_frame(self):
        ready = "build-id\n[LCD] PB1\n[DevKit] ready\n[DevKit] first frame submitted\n"
        with self.assertRaisesRegex(RuntimeError, "重复启动"):
            self.observe_display([(3, ready), (8, "build-"), (9, "id\n")])
        with self.assertRaisesRegex(RuntimeError, r"固件异常，返回地址 0x814803e"):
            self.observe_display([(3, ready), (6, "\n[00:00:06.150]------except"),
                                  (7, "ion error ------\nreti: 0x814803e\n"), (9, "")])

    def test_reset_failure_reaches_caller(self):
        session = Mock()
        session.control.return_value = {"sequence_completed": False}
        with self.assertRaises(RuntimeError):
            flash_devkit.restart(session)
        with patch.object(Path, "is_file", return_value=True), patch.object(build.subprocess, "run", side_effect=subprocess.CalledProcessError(1, "helper")) as launch:
            with self.assertRaises(subprocess.CalledProcessError):
                build.flash_device("workspace")
            self.assertIs(launch.call_args.kwargs["check"], True)


    @patch.object(build, "check_flash_host", return_value=None)
    def test_physical_port_change_and_failed_post_download_reset(self, _host_check):
        session = Mock()
        session.connect.return_value = {"log_capture_supported": True}
        modules = {
            "autoflash": SimpleNamespace(devices=lambda: [self.assistant]),
            "jl_session": SimpleNamespace(DebugSession=lambda: session),
            "usb_topology": SimpleNamespace(inventory=lambda: {
                "owners": {"my-hid": self.owner["id"]},
                "devices": [self.owner, self.boot if in_boot else self.live],
            }),
        }

        def control(boot, timeout):
            nonlocal in_boot
            in_boot = boot
            return {"boot_confirmed": True} if boot else {"sequence_completed": False}

        session.control.side_effect = control
        binary = b"complete regression image"

        def downloader(args, **kwargs):
            (Path(kwargs["cwd"]) / args[-1]).write_bytes(binary)
            return subprocess.CompletedProcess(args, 0, stdout=b"Flash UUID : 12 34\nDownload completed.\n")

        with tempfile.TemporaryDirectory() as tmp, patch.dict(sys.modules, modules):
            root = Path(tmp)
            output = root / "output"
            pack = root / ".build/workspace/pack"
            output.mkdir()
            pack.mkdir(parents=True)
            filename = build.IMAGE_NAMES["workspace"]
            for folder in (output, pack):
                (folder / filename).write_bytes(binary)
            (pack / "app.bin").write_bytes(flash_devkit.PREFIX + b"0123456789abcdef0123|")
            for same_port in (False, True):
                with self.subTest(same_port=same_port):
                    in_boot = False
                    session.reset_mock()
                    def physical_port(instance):
                        return {"port A"} if same_port or instance == self.live["id"] else {"port B"}
                    with patch.object(build, "ROOT", root), patch.object(flash_devkit, "location_paths", physical_port), patch.object(flash_devkit.subprocess, "run", side_effect=downloader) as launch:
                        message = "复位" if same_port else "物理 USB 端口"
                        with contextlib.redirect_stdout(io.StringIO()), self.assertRaisesRegex(RuntimeError, message):
                            flash_devkit.program("workspace", "AF-1", "1234")
                        self.assertEqual(sum("-package-only" not in call.args[0] for call in launch.call_args_list), int(same_port))
                        session.disconnect.assert_called_once()


class AssetValidationTests(unittest.TestCase):
    def test_names_and_all_models_are_checked_before_conversion(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for model in ("deepseek", "glm"):
                video = root / ("source_" + model + "_test") / "视频"
                video.mkdir(parents=True)
                for name in assets.REQUIRED_CLIPS:
                    (video / (name + ".webm")).touch()
            glm = root / "source_glm_test" / "视频"
            args = ["prepare", str(root), str(root / "out"), "--models", "deepseek", "glm"]
            with patch.object(sys, "argv", args), patch.object(assets, "convert") as convert:
                (glm / "listen.webm").rename(glm / "listen_typo.webm")
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                    assets.main()
                convert.assert_not_called()
                (glm / "listen_typo.webm").rename(glm / "listen.webm")
                transition = glm.parent / "过渡"
                transition.mkdir()
                (transition / "sleep_in.webm").touch()
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                    assets.main()
                convert.assert_not_called()
                (transition / "sleep_in.webm").unlink()
                assets.main()
                self.assertEqual(convert.call_count, 2 * len(assets.REQUIRED_CLIPS))


class DisplaySwapTests(unittest.TestCase):
    def test_direct_double_buffer_fifo_never_aliases_slots(self):
        source = (ROOT / "firmware/port/display/lv_port_disp.c").read_text(encoding="utf-8")
        self.assertIn("_lv_port_draw_buf_update(next_buf, disp, next_map.baddr);", source)
        self.assertNotIn("_lv_port_draw_buf_update(draw_buf, disp, next_map.baddr);", source)
        self.assertIn("DcuFlushinvRegion((u32 *)px_map, disp->buf_act->data_size);", source)


class PerformanceOptTests(unittest.TestCase):
    def test_flush_finishes_after_the_final_swap(self):
        source = (ROOT / 'firmware/port/display/lv_port_disp.c').read_text(encoding='utf-8')
        flush = source[source.index('if (disp->flushing_last)'):]
        self.assertLess(flush.index('DcuFlushinvRegion('), flush.index('_lv_lcd_swap_fb(disp, px_map);'))
        self.assertLess(flush.index('_lv_lcd_swap_fb(disp, px_map);'), flush.index('lv_display_flush_ready(disp);'))


class PowerTests(unittest.TestCase):
    def test_power_runs_independently_of_ui(self):
        root = Path(__file__).resolve().parents[1]
        board = (root / "firmware/codex_pet/board/wl83/board.c").read_text(encoding="utf-8")
        self.assertIn('devkit_power_start("iic3");', board)
        self.assertIn('lamp_update(pct, -1);', board)
        gate = board.split("#define DEVKIT_GATE_FIRST_FRAME")[0].splitlines()[-1]
        self.assertNotIn("CONFIG_DEVKIT_WORKSPACE", gate)
        self.assertNotIn("CONFIG_ANGRY_CAT_APP", gate)
        power = (root / "firmware/devkit_power.inc").read_text(encoding="utf-8")
        self.assertIn('thread_fork("devkit_power"', power)
        self.assertIn("devkit_supply_poll(", power)


if __name__ == "__main__":
    unittest.main()
