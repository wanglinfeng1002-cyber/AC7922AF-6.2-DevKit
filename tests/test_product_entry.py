"""检查真实参数解析和分支说明，测试期间不调用编译器或访问硬件。"""
import argparse
from pathlib import Path
import unittest
from unittest.mock import patch

import build


class ProductEntryTests(unittest.TestCase):
    def test_default_and_image(self):
        class Parsed(Exception):
            pass

        parse = argparse.ArgumentParser.parse_args
        def stop_at_parse(parser):
            args = parse(parser, [])
            self.assertEqual(args.target, "everest")
            self.assertFalse(getattr(args, "flash", False))
            raise Parsed

        with patch.object(argparse.ArgumentParser, "parse_args", stop_at_parse):
            with self.assertRaises(Parsed):
                build.main()
        name = build.IMAGE_NAMES["everest"]
        self.assertEqual(name, "AC7922AF_DevKit_Everest_full.bin")
        readme = (Path(__file__).resolve().parents[1] / "README.md").read_text(encoding="utf-8")
        self.assertIn(name, readme)
        self.assertIn("display/scenic-weather-clock-everest", readme)

    def test_supported_targets(self):
        self.assertEqual(build.TARGET_ALIASES.get("everest", "everest"), "everest")
        self.assertEqual(set(build.BUILD_TARGETS), set(build.IMAGE_NAMES) | set(build.TARGET_ALIASES))
        self.assertLessEqual(set(build.TARGET_ALIASES.values()), set(build.IMAGE_NAMES))
        self.assertIn("test", build.BUILD_TARGETS)

    def test_lwip_auto_ntp_disabled(self):
        wifi_conf = (Path(__file__).resolve().parents[1] / "firmware/port/net/wifi_conf.c").read_text(encoding="utf-8")
        self.assertIn("const u8 ntp_get_time_init = 0;", wifi_conf)
        self.assertNotIn("const u8 ntp_get_time_init = 1;", wifi_conf)

    def test_usb_mic_disabled(self):
        board = (Path(__file__).resolve().parents[1] / "firmware/codex_pet/board/wl83/board_ac7923af.h").read_text(encoding="utf-8")
        self.assertIn("#define TCFG_USB_SLAVE_AUDIO_ENABLE         0", board)
        self.assertIn("#define TCFG_USB_SLAVE_AUDIO_MIC_ENABLE     0", board)
        self.assertNotIn("MIC_CLASS", board)
