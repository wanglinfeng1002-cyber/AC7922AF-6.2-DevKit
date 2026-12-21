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
            self.assertEqual(args.target, "angry_cat")
            self.assertFalse(getattr(args, "flash", False))
            raise Parsed

        with patch.object(argparse.ArgumentParser, "parse_args", stop_at_parse):
            with self.assertRaises(Parsed):
                build.main()
        name = build.IMAGE_NAMES["angry_cat"]
        self.assertEqual(name, "AC7922AF_DevKit_AngryCat_full.bin")
        readme = (Path(__file__).resolve().parents[1] / "README.md").read_text(encoding="utf-8")
        self.assertIn(name, readme)
        self.assertIn("interactive/angry-cat-desk-companion", readme)

    def test_angry_cat_usb_mic_disabled(self):
        root = Path(__file__).resolve().parents[1]
        board = (root / "firmware/codex_pet/board/wl83/board_ac7923af.h").read_text(encoding="utf-8")
        self.assertIn("#ifdef CONFIG_ANGRY_CAT_APP\n#define TCFG_USB_SLAVE_AUDIO_ENABLE         0", board)
        self.assertIn("#ifdef CONFIG_ANGRY_CAT_APP\n#define USB_DEVICE_CLASS_CONFIG             (CDC_CLASS)\n#define USB_DEVICE_CLASS_CONFIG_2_0         (CDC_CLASS)", board)
        self.assertIn("#define TCFG_USB_SLAVE_AUDIO_MIC_ENABLE     TCFG_USB_SLAVE_AUDIO_ENABLE", board)
        win32 = (root / "tools/angry_cat_flasher/src/Win32Serial.cs").read_text(encoding="utf-8")
        self.assertNotIn("&MI_02", win32)
        self.assertIn("TryReadPort(rootId)", win32)

    def test_cdc_guards_unready_bulk_endpoints(self):
        root = Path(__file__).resolve().parents[1]
        cdc = (root / "firmware/port/usb/cdc.c").read_text(encoding="utf-8")
        self.assertIn("static volatile bool cdc_endpoints_ready[USB_MAX_HW_NUM];", cdc)
        self.assertIn("if (cdc_hdl[usb_id] == NULL || !cdc_endpoints_ready[usb_id] ||\n        cdc_hdl[usb_id]->maxp_size_bulkout == 0)", cdc)
        self.assertIn("if (cdc_hdl[usb_id] == NULL || !cdc_endpoints_ready[usb_id] ||\n        cdc_hdl[usb_id]->maxp_size_bulkin == 0)", cdc)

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

