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

    def test_angry_cat_sgm41542s_no_battery_power_guard(self):
        root = Path(__file__).resolve().parents[1]
        guard = (root / "firmware/codex_pet/board/wl83/cover_power_guard.h").read_text(encoding="utf-8")
        self.assertIn("COVER_POWER_SAFE_DUTY = 30", guard)
        board = (root / "firmware/codex_pet/board/wl83/board.c").read_text(encoding="utf-8")
        self.assertIn('#include "cover_power_guard.h"', board)
        self.assertIn("u8 reg01_no_chg = (u8)(prep.reg01_after & ~0x10u);", board)
        self.assertIn("[BOOT] VDDIO_POR=%d VDDIO_LVD=%d DVDD_POR=%d P33_WDT=%d P11_WDT=%d MCLR=%d\\n", board)
        self.assertIn("charger_write(0x01, (u8)((reg01 & 0x21u) | 0xce))", board)
        self.assertIn("pct = pct < s_cat_backlight_limit ? pct : s_cat_backlight_limit;", board)
        self.assertIn("cat_supply_start();", board.split("void board_init(void)", 1)[1])
        app = (root / "firmware/codex_pet/components/codex_pet/src/angry_cat_app.c").read_text(encoding="utf-8")
        self.assertIn("devkit_cat_power_apply();", app)

