"""可在没有板卡的电脑上运行：python -m unittest discover -s tests -v。"""
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


class HardwareTestPageTests(unittest.TestCase):
    def test_board_rotation_and_touch_mirrors_are_shared_by_all_targets(self):
        board = ROOT / "firmware/codex_pet/board/wl83/board_ac7923af.h"
        expected = {
            "TCFG_AXS15260D_REVERSE_LANDSCAPE": "1",
            "TCFG_TP_X_MIRROR": "TCFG_AXS15260D_REVERSE_LANDSCAPE",
            "TCFG_TP_Y_MIRROR": "(!TCFG_AXS15260D_REVERSE_LANDSCAPE)",
        }
        conditions = []
        definitions = {}
        for directive, argument in re.findall(r"^\s*#\s*(\w+)[ \t]*([^\n]*)",
                                              board.read_text(encoding="utf-8"), re.M):
            if directive in ("ifdef", "ifndef", "if"):
                conditions.append((directive, argument.strip()))
            elif directive in ("else", "elif"):
                conditions[-1] = (directive, argument.strip())
            elif directive == "endif":
                conditions.pop()
            elif directive in ("define", "undef"):
                name, *value = argument.split(maxsplit=1)
                if name in expected:
                    self.assertEqual(directive, "define", name)
                    self.assertEqual(conditions, [("ifdef", "CONFIG_BOARD_AC7923AF")], name)
                    self.assertNotIn(name, definitions)
                    definitions[name] = value[0]
        self.assertEqual(definitions, expected)

    def test_hw_test_registers_mic_capture_and_draws_spectrum(self):
        source = (ROOT / "firmware/codex_pet/components/codex_pet/src/codex_hw_test.c").read_text(encoding="utf-8")
        create = source.split("void codex_hw_test_ui_create(", 1)[1]
        self.assertIn('#include "codex_link.h"', source)
        self.assertGreater(create.index("codex_usb_mic_set_ambient_listener(hw_mic_pcm_cb);"),
                           create.index("codex_sound_start();"))
        self.assertIn("lv_obj_add_event_cb(s_mic_spec, hw_mic_draw_cb, LV_EVENT_DRAW_MAIN, NULL);", create)
        self.assertIn("lv_draw_rect(layer, &dsc, &area);", source)

    def test_hw_test_sd_button_forces_remount_and_poll_checks_physical_media(self):
        mount = (ROOT / "firmware/port/system/device_mount.c").read_text(encoding="utf-8")
        self.assertIn("static u8 sd_recheck_sector[512] __attribute__((aligned(32)));", mount)
        recheck = mount.split("int codex_sd0_recheck(", 1)[1].split("#else", 1)[0]
        self.assertLess(recheck.index("if (force_remount) unmount_sd_to_fs(SDX_DEV);"),
                        recheck.index("storage_device_ready()"))
        for call in ("IOCTL_GET_CAPACITY", "IOCTL_GET_BLOCK_SIZE", "dev_bulk_read(fd, sd_recheck_sector, 0, 1)"):
            self.assertIn(call, recheck)

        source = (ROOT / "firmware/codex_pet/components/codex_pet/src/codex_hw_test.c").read_text(encoding="utf-8")
        refresh = source.split("static void refresh_sd_status(", 1)[1].split("static void sd_recheck_cb", 1)[0]
        manual = source.split("static void sd_recheck_cb(", 1)[1].split("static void bl_slider_cb", 1)[0]
        self.assertIn("codex_sd0_recheck(force_remount, &cap_mb)", refresh)
        self.assertIn("refresh_sd_status(true);", manual)
        self.assertIn("if (++s_sd_poll_ticks >= 4) refresh_sd_status(false);", source)

    def test_hw_test_imu_only_writes_sensor_addresses_and_draws_tilt(self):
        source = (ROOT / "firmware/codex_pet/components/codex_pet/src/codex_hw_test.c").read_text(encoding="utf-8")
        candidates = source.split("s_imu_candidates[] = {", 1)[1].split("};", 1)[0]
        addresses = re.findall(r'"(\w+)"\s*,\s*(0x[0-9A-Fa-f]+)', candidates)
        self.assertEqual({(name, int(addr, 16)) for name, addr in addresses}, {
            ("MSA321", 0x62), ("MSA321", 0x26), ("QMI8658", 0x6A),
            ("SC7A20", 0x18), ("SC7A20", 0x19),
        })
        for method in ("hw_imu_read", "hw_imu_write"):
            transaction = source.split(f"static int {method}(", 1)[1].split("\n}", 1)[0]
            self.assertLess(transaction.index("if (!hw_imu_reg_address_allowed(addr)) return -1;"),
                            transaction.index("hw_imu_select_register(bus, addr, reg)"))
        scan = source.split("static void hw_imu_scan_read_addresses(", 1)[1].split("\n}", 1)[0]
        self.assertEqual(re.findall(r"IOCTL_IIC_TX_BYTE_WITH_START_BIT, ([^\n]+)", scan), ["(addr << 1) | 1);"])
        self.assertNotIn("IOCTL_IIC_TX_BYTE,", scan)
        self.assertIn('dev_open("iic3", NULL)', source)
        self.assertIn("lv_obj_add_event_cb(s_imu_bubble, hw_imu_bubble_draw_cb, LV_EVENT_DRAW_MAIN, NULL);", source)
        self.assertNotIn("os_mutex_accept(", source)
        timer_cb = source.split("static void hw_imu_timer_cb(", 1)[1].split("\n}", 1)[0]
        self.assertIn("os_mutex_pend(&s_imu_mutex, 2) != 0", timer_cb)
        configure = source.split("static bool hw_imu_configure(", 1)[1].split("\n}", 1)[0]
        self.assertLess(configure.index("hw_imu_write(bus, addr, 0x11, 0x1E)"),
                        configure.index("hw_imu_write(bus, addr, 0x10, 0x07)"))
        self.assertLess(configure.index("hw_imu_write(bus, addr, 0x10, 0x07)"),
                        configure.index("hw_imu_write(bus, addr, 0x0F, 0x02)"))
        self.assertIn("(pwr & 0xC0) == 0x00", configure)


if __name__ == "__main__":
    unittest.main()
