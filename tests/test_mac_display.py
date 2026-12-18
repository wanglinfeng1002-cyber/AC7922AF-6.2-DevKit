"""Mac USB 副屏协议、固件安全守卫与上位机模块回归测试。"""

from pathlib import Path
import importlib.util
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MAC_FW = ROOT / "firmware" / "mac_display"
MAC_TOOL = ROOT / "tools" / "mac_display"


class MacDisplayFirmwareGuardTests(unittest.TestCase):
    def test_no_dcu_invalid_region_in_mac_display_firmware(self):
        for path in MAC_FW.glob("*.[ch]"):
            text = path.read_text(encoding="utf-8")
            code_only = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
            code_only = re.sub(r"//.*", "", code_only)
            self.assertNotIn("DcuInvalidRegion", code_only, f"{path.name} must use DcuFlushinvRegion")

    def test_usb_endpoints_are_isolated_and_power_rails_safe(self):
        cfg = (MAC_FW / "app_config.h").read_text(encoding="utf-8")
        self.assertIn("#define PTR_BULK_EP_OUT                    1", cfg)
        self.assertIn("#define CDC_DATA_EP_OUT                    2", cfg)
        self.assertIn("#define CONFIG_USB_MAC_DISPLAY_ENABLE      1", cfg)
        self.assertIn("#define USB_DEVICE_CLASS_CONFIG_2_0        (CDC_CLASS | PRINTER_CLASS)", cfg)

        board = (MAC_FW / "board.c").read_text(encoding="utf-8")
        self.assertIn("VDDIOM_VOL_320V", board)
        self.assertNotIn("VDDIOM_VOL_330V", board)
        self.assertIn("mclr_reset_disable();", board)
        self.assertIn("go_mask_usb_updata();", board)

    def test_smdp_c_parser_and_touch_mapping(self):
        cc = shutil.which("clang") or shutil.which("cc") or shutil.which("gcc")
        if not cc:
            self.skipTest("No host C compiler available")

        harness = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "smdp_parser.h"

static int g_count = 0;
static smdp_hdr_t g_last_hdr;
static uint8_t g_last_payload[64];

static void on_pkt(const smdp_hdr_t *hdr, const uint8_t *payload, void *user)
{
    (void)user;
    g_count++;
    g_last_hdr = *hdr;
    if (payload && hdr->payload_len <= sizeof(g_last_payload)) {
        memcpy(g_last_payload, payload, hdr->payload_len);
    }
}

int main(void)
{
    uint8_t buf[1024];
    smdp_parser_t p;
    smdp_parser_init(&p, buf, sizeof(buf));

    /* 1. Noise + PING */
    uint8_t stream1[40];
    memset(stream1, 0xAA, 7);
    smdp_hdr_t ping = {
        .magic = SMDP_MAGIC_HOST,
        .version = SMDP_PROTO_VERSION,
        .cmd = SMDP_CMD_PING,
        .flags = 0,
        .x = 0, .y = 0, .w = 0, .h = 0,
        .payload_len = 0,
    };
    memcpy(stream1 + 7, &ping, sizeof(ping));
    for (size_t i = 0; i < 7 + sizeof(ping); ++i) {
        smdp_parser_feed(&p, stream1 + i, 1, on_pkt, NULL);
    }
    assert(g_count == 1);
    assert(g_last_hdr.cmd == SMDP_CMD_PING);
    assert(p.resync_bytes == 7);

    /* 2. Bad header (out-of-bounds rect) followed by valid SET_CONFIG */
    smdp_hdr_t bad = {
        .magic = SMDP_MAGIC_HOST,
        .version = SMDP_PROTO_VERSION,
        .cmd = SMDP_CMD_FRAME_RGB565,
        .flags = SMDP_FLAG_COMMIT,
        .x = 450, .y = 0, .w = 10, .h = 10,
        .payload_len = 200,
    };
    smdp_hdr_t setcfg = {
        .magic = SMDP_MAGIC_HOST,
        .version = SMDP_PROTO_VERSION,
        .cmd = SMDP_CMD_SET_CONFIG,
        .flags = 0,
        .x = 0, .y = 0, .w = 0, .h = 0,
        .payload_len = sizeof(smdp_config_payload_t),
    };
    smdp_config_payload_t cfg_body = { .brightness = 85, .orientation = 1, .standby_timeout_s = 10 };
    uint8_t stream2[sizeof(bad) + sizeof(setcfg) + sizeof(cfg_body)];
    memcpy(stream2, &bad, sizeof(bad));
    memcpy(stream2 + sizeof(bad), &setcfg, sizeof(setcfg));
    memcpy(stream2 + sizeof(bad) + sizeof(setcfg), &cfg_body, sizeof(cfg_body));
    smdp_parser_feed(&p, stream2, sizeof(stream2), on_pkt, NULL);
    assert(g_count == 2);
    assert(p.invalid_headers == 1);
    assert(g_last_hdr.cmd == SMDP_CMD_SET_CONFIG);
    assert(g_last_payload[0] == 85 && g_last_payload[1] == 1 && g_last_payload[2] == 10);

    /* 3. Valid RGB565 dirty rect chunked in 5-byte slices */
    smdp_hdr_t rgb = {
        .magic = SMDP_MAGIC_HOST,
        .version = SMDP_PROTO_VERSION,
        .cmd = SMDP_CMD_FRAME_RGB565,
        .flags = SMDP_FLAG_COMMIT,
        .x = 10, .y = 20, .w = 4, .h = 2,
        .payload_len = 16,
    };
    uint8_t pixels[16];
    for (uint8_t i = 0; i < 16; ++i) pixels[i] = (uint8_t)(0x30 + i);
    uint8_t stream3[sizeof(rgb) + sizeof(pixels)];
    memcpy(stream3, &rgb, sizeof(rgb));
    memcpy(stream3 + sizeof(rgb), pixels, sizeof(pixels));
    for (size_t off = 0; off < sizeof(stream3); off += 5) {
        size_t n = sizeof(stream3) - off;
        if (n > 5) n = 5;
        smdp_parser_feed(&p, stream3 + off, n, on_pkt, NULL);
    }
    assert(g_count == 3);
    assert(g_last_hdr.cmd == SMDP_CMD_FRAME_RGB565);
    assert(memcmp(g_last_payload, pixels, 16) == 0);

    /* 4. SMDP_CMD_SET_WIFI: reject wrong length, accept 96B config */
    smdp_hdr_t bad_wifi = {
        .magic = SMDP_MAGIC_HOST,
        .version = SMDP_PROTO_VERSION,
        .cmd = SMDP_CMD_SET_WIFI,
        .flags = 0,
        .x = 0, .y = 0, .w = 0, .h = 0,
        .payload_len = 12,
    };
    assert(!smdp_header_is_valid(&bad_wifi, sizeof(buf)));

    smdp_hdr_t set_wifi = {
        .magic = SMDP_MAGIC_HOST,
        .version = SMDP_PROTO_VERSION,
        .cmd = SMDP_CMD_SET_WIFI,
        .flags = 0,
        .x = 0, .y = 0, .w = 0, .h = 0,
        .payload_len = sizeof(smdp_wifi_config_t),
    };
    assert(smdp_header_is_valid(&set_wifi, sizeof(buf)));
    smdp_wifi_config_t wifi_cfg;
    memset(&wifi_cfg, 0, sizeof(wifi_cfg));
    strcpy(wifi_cfg.ssid, "Test24G");
    strcpy(wifi_cfg.password, "secret123");
    uint8_t stream4[sizeof(set_wifi) + sizeof(wifi_cfg)];
    memcpy(stream4, &set_wifi, sizeof(set_wifi));
    memcpy(stream4 + sizeof(set_wifi), &wifi_cfg, sizeof(wifi_cfg));
    smdp_parser_feed(&p, stream4, sizeof(stream4), on_pkt, NULL);
    assert(g_count == 4);
    assert(g_last_hdr.cmd == SMDP_CMD_SET_WIFI);
    assert(g_last_hdr.payload_len == sizeof(smdp_wifi_config_t));

    /* 5. Touch coordinate mapping for orientation 0 and 1 */
    uint16_t tx = 0, ty = 0;
    smdp_map_touch(0, 0, 0, &tx, &ty);
    assert(tx == 0 && ty == 0);
    smdp_map_touch(0, 0, 1, &tx, &ty);
    assert(tx == 1279 && ty == 451);
    smdp_map_touch(100, 50, 1, &tx, &ty);
    assert(tx == 1179 && ty == 401);

    printf("SMDP_HOST_TEST_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            test_c = tmp_dir / "test_smdp.c"
            out_bin = tmp_dir / "test_smdp"
            test_c.write_text(harness, encoding="utf-8")
            subprocess.run(
                [cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 f"-I{MAC_FW}", str(test_c), str(MAC_FW / "smdp_parser.c"),
                 "-o", str(out_bin)],
                check=True,
            )
            res = subprocess.run([str(out_bin)], capture_output=True, text=True, check=True)
            self.assertIn("SMDP_HOST_TEST_OK", res.stdout)

    def test_wifi_rf_power_and_boot_order_guards(self):
        wifi_c = (MAC_FW / "mac_display_wifi.c").read_text(encoding="utf-8")
        self.assertIn("wifi_set_pwr(2);", wifi_c)
        self.assertIn("SMDP_WIFI_TCP_PORT", wifi_c)
        self.assertIn("SMDP_WIFI_UDP_PORT", wifi_c)

        wifi_conf = (ROOT / "firmware" / "port" / "net" / "wifi_conf.c").read_text(encoding="utf-8")
        self.assertIn("CONFIG_USB_MAC_DISPLAY_ENABLE", wifi_conf)
        self.assertIn("RFIinitUseTrimValue", wifi_conf)
        self.assertIn("CONFIG_WPA3_SUPPORT", wifi_conf)

        app_main = (MAC_FW / "app_main.c").read_text(encoding="utf-8")
        wifi_pos = app_main.index("mac_display_wifi_start(")
        bl_pos = app_main.index("board_start_backlight(")
        self.assertLess(wifi_pos, bl_pos, "RF calibration must finish before LCD backlight ramp")

        board = (MAC_FW / "board.c").read_text(encoding="utf-8")
        self.assertIn("sgm41542s_prepare_usb_input(&bus, 1500", board)

    def test_wifi_touchscreen_ui_state_machine(self):
        cc = shutil.which("clang") or shutil.which("cc") or shutil.which("gcc")
        if not cc:
            self.skipTest("No host C compiler available")

        harness = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "mac_display_wifi_ui.h"

static uint16_t fb[SMDP_PANEL_W * SMDP_PANEL_H];

static md_wifi_ui_action_t tap(mac_display_wifi_ui_t *ui, uint16_t x, uint16_t y)
{
    assert(mac_display_wifi_ui_touch(ui, x, y, true) == MD_WIFI_UI_ACT_NONE);
    return mac_display_wifi_ui_touch(ui, x, y, false);
}

int main(void)
{
    mac_display_wifi_ui_t ui;
    mac_display_wifi_ui_init(&ui);
    assert(ui.mode == MD_WIFI_UI_SCAN);

    mac_display_wifi_ap_t aps[2] = {
        { .ssid = "Home24G", .rssi = -48, .channel = 6, .open = false },
        { .ssid = "GuestOpen", .rssi = -65, .channel = 1, .open = true },
    };
    mac_display_wifi_ui_set_aps(&ui, aps, 2);

    mac_display_wifi_status_t wst;
    memset(&wst, 0, sizeof(wst));
    mac_display_wifi_ui_render(&ui, fb, 0, &wst, 0);

    /* Tap AP #0 card (x=48..632, y=94..156) -> password keyboard */
    assert(tap(&ui, 200, 120) == MD_WIFI_UI_ACT_NONE);
    assert(ui.mode == MD_WIFI_UI_PASSWORD);
    assert(strcmp(ui.selected_ssid, "Home24G") == 0);

    /* Type SHIFT + 'a' -> 'A', SHIFT off + 'q' -> 'q', '1', SYM + '!' + '@' + DEL -> "Aq1!" */
    assert(tap(&ui, 80, 390) == MD_WIFI_UI_ACT_NONE);   /* SHIFT on */
    assert(tap(&ui, 80, 310) == MD_WIFI_UI_ACT_NONE);   /* 'A' (row2 col0) */
    assert(tap(&ui, 80, 390) == MD_WIFI_UI_ACT_NONE);   /* SHIFT off */
    assert(tap(&ui, 80, 240) == MD_WIFI_UI_ACT_NONE);   /* 'q' (row1 col0) */
    assert(tap(&ui, 80, 170) == MD_WIFI_UI_ACT_NONE);   /* '1' (row0 col0) */
    assert(tap(&ui, 220, 390) == MD_WIFI_UI_ACT_NONE);  /* SYM on */
    assert(tap(&ui, 80, 170) == MD_WIFI_UI_ACT_NONE);   /* '!' (row0 col0) */
    assert(tap(&ui, 200, 170) == MD_WIFI_UI_ACT_NONE);  /* '@' (row0 col1) */
    assert(tap(&ui, 1180, 310) == MD_WIFI_UI_ACT_NONE); /* DEL (row2 col9) */
    assert(strcmp(ui.password, "Aq1!") == 0);

    mac_display_wifi_ui_render(&ui, fb, 0, &wst, 1);

    /* Tap CONNECT (x=1042..1246, y=356..424) */
    assert(tap(&ui, 1140, 390) == MD_WIFI_UI_ACT_CONNECT);
    assert(ui.mode == MD_WIFI_UI_SCAN);
    assert(strcmp(ui.selected_ssid, "Home24G") == 0);
    assert(strcmp(ui.password, "Aq1!") == 0);

    /* Tap CLOSE (x=1062..1234, y=24..72) -> standby */
    assert(tap(&ui, 1150, 48) == MD_WIFI_UI_ACT_NONE);
    assert(ui.mode == MD_WIFI_UI_STANDBY);
    mac_display_wifi_ui_render(&ui, fb, 0, &wst, 2);

    /* Tap WIFI SETUP on standby (x=392..672, y=308..364) -> reopen scan */
    assert(tap(&ui, 500, 336) == MD_WIFI_UI_ACT_SCAN);
    assert(ui.mode == MD_WIFI_UI_SCAN);

    printf("WIFI_UI_TEST_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            test_c = tmp_dir / "test_wifi_ui.c"
            out_bin = tmp_dir / "test_wifi_ui"
            test_c.write_text(harness, encoding="utf-8")
            subprocess.run(
                [cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 f"-I{MAC_FW}", str(test_c), str(MAC_FW / "mac_display_wifi_ui.c"),
                 "-o", str(out_bin)],
                check=True,
            )
            res = subprocess.run([str(out_bin)], capture_output=True, text=True, check=True)
            self.assertIn("WIFI_UI_TEST_OK", res.stdout)

    def test_wifi_adaptive_tx_power_tuner_three_environments(self):
        cc = shutil.which("clang") or shutil.which("cc") or shutil.which("gcc")
        if not cc:
            self.skipTest("No host C compiler available")

        harness = r"""
#include <assert.h>
#include <stdio.h>
#include "mac_display_pwr_tuner.h"

/* Simulate closed-loop convergence against a channel's err_ratio(pwr) curve */
static uint8_t simulate(uint8_t saved_pwr, int rssi, const unsigned err_by_pwr[7], bool *out_saved)
{
    md_pwr_tuner_t t;
    md_pwr_tuner_init(&t, saved_pwr);
    uint8_t pwr = md_pwr_tuner_on_connect(&t, rssi, 1000u);
    *out_saved = false;
    for (uint32_t step = 0; step < 20u; ++step) {
        uint8_t next = pwr;
        bool should_save = false;
        if (md_pwr_tuner_observe(&t, 20u, err_by_pwr[pwr], rssi,
                                 2000u + step * 2000u, &next, &should_save)) {
            pwr = next;
        }
        if (should_save) *out_saved = true;
    }
    return pwr;
}

int main(void)
{
    bool saved = false;

    /* 1. Close-range AP (RSSI -38): pwr=6 saturates PA (88% err), pwr=2 is clean (4%) */
    const unsigned env_close[7] = { 90, 60, 4, 18, 42, 70, 88 };
    assert(simulate(6, -38, env_close, &saved) == 2);
    assert(saved);

    /* 2. Attenuated DevKit (RSSI -54): pwr=2..4 weak (65..32%), pwr=6 clean (5%) */
    const unsigned env_far[7] = { 95, 85, 65, 48, 32, 18, 5 };
    assert(simulate(0, -54, env_far, &saved) == 6);
    assert(saved);

    /* 3. Mid-range linear sweet spot (RSSI -48): pwr=2 weak (45%), pwr=4 best (6%), pwr=6 saturates (52%) */
    const unsigned env_mid[7] = { 90, 70, 45, 22, 6, 26, 52 };
    assert(simulate(0, -48, env_mid, &saved) == 4);
    assert(saved);

    /* 4. Noisy environment where no level < 15%: picks exact minimum (pwr=3 @ 21%) without oscillating */
    const unsigned env_noisy[7] = { 90, 80, 40, 21, 28, 35, 50 };
    assert(simulate(0, -52, env_noisy, &saved) == 3);

    printf("PWR_TUNER_TEST_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            test_c = tmp_dir / "test_pwr_tuner.c"
            out_bin = tmp_dir / "test_pwr_tuner"
            test_c.write_text(harness, encoding="utf-8")
            subprocess.run(
                [cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 f"-I{MAC_FW}", str(test_c), str(MAC_FW / "mac_display_pwr_tuner.c"),
                 "-o", str(out_bin)],
                check=True,
            )
            res = subprocess.run([str(out_bin)], capture_output=True, text=True, check=True)
            self.assertIn("PWR_TUNER_TEST_OK", res.stdout)


class MacDisplayHostModuleTests(unittest.TestCase):
    def test_host_module_loads_and_defaults_valid(self):
        spec = importlib.util.spec_from_file_location("mac_display_host", MAC_TOOL / "mac_display_host.py")
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        self.assertEqual(mod.MAC_DISPLAY_DEFAULTS["mac_display_fps"], 60)
        self.assertEqual(mod.MAC_DISPLAY_DEFAULTS["mac_display_orientation"], 0)
        self.assertEqual(mod.MAC_DISPLAY_DEFAULTS["mac_display_transport"], "wifi")
        self.assertEqual(mod.MAC_DISPLAY_DEFAULTS["mac_display_host"], "")
        self.assertEqual(mod.MAC_DISPLAY_DEFAULTS["mac_display_wifi_ssid"], "")
        if sys.platform == "darwin" and mod.find_bridge_binary() is not None:
            devices = mod.list_mac_display_devices()
            self.assertIsInstance(devices, list)

    @unittest.skipUnless(sys.platform == "darwin", "native macOS bridge")
    def test_release_bridge_usb_enumeration(self):
        binary = MAC_TOOL / ".build/release/MacDisplayBridge"
        if not binary.is_file():
            self.skipTest("Release bridge has not been built")
        # Use the actual build, not the installed version or the UI's empty-list fallback.
        for _ in range(3):
            output = subprocess.check_output([binary, "--list-devices"], timeout=4, text=True)
            result = json.loads(output)
            self.assertEqual(result["event"], "devices")
            self.assertIsInstance(result["devices"], list)

    def test_native_bridge_guards_against_libusb_and_queue_deadlocks(self):
        native_m = (MAC_TOOL / "Sources" / "CVirtualDisplay" / "MacDisplayNative.m").read_text(encoding="utf-8")
        native_code = re.sub(r"/\*.*?\*/", "", native_m, flags=re.S)
        native_code = re.sub(r"//.*", "", native_code)
        self.assertIn("md_usb_shared_context", native_code)
        self.assertNotIn("libusb_exit(", native_code, "Must not call libusb_exit() on reconnect/close (macOS Darwin deadlock)")

        main_swift = (MAC_TOOL / "Sources" / "MacDisplayBridge" / "main.swift").read_text(encoding="utf-8")
        self.assertIn("didWakeNotification", main_swift)
        self.assertIn("ensureDisplayAndCaptureHealthy", main_swift)
        self.assertIn("lifecycleQueue", main_swift)
        self.assertIn("usbReadGroup", main_swift)
        self.assertNotIn("handleUsbDisconnected", main_swift)

    def test_firmware_present_and_standby(self):
        cc = shutil.which("clang") or shutil.which("cc")
        if not cc:
            self.skipTest("C compiler unavailable")
        source = (MAC_FW / "app_main.c").read_text()
        def section(begin, end):
            start = source.index(begin)
            return source[start:source.index(end, start)]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / "frame_path.inc").write_text(
                section("/* Dual 452x1280", "/* ---------------- USB hooks") +
                section("static void handle_smdp_packet", "/* ---------------- High-priority") +
                "static void check_idle(u32 now) { u32 last_standby_ms = 0;\n" +
                section("/* Fast path must not block", "if (now - last_stat_ms") + "}\n"
            )
            subprocess.run([cc, "-std=c11", f"-I{tmp}", f"-I{MAC_FW}",
                            str(ROOT / "tests/mac_display_frames.c"), str(MAC_FW / "smdp_parser.c"),
                            "-o", str(path / "frames")], check=True)
            self.assertIn("FRAME_PATH_OK", subprocess.check_output([path / "frames"], text=True))

    @unittest.skipUnless(sys.platform == "darwin", "native macOS encoder")
    def test_batch_encoder_to_firmware_parser(self):
        native = MAC_TOOL / "Sources/CVirtualDisplay"
        local = MAC_TOOL / ".build/compat13"
        flags = ["-framework", "Foundation", "-framework", "CoreGraphics",
                 "-framework", "IOKit", "-framework", "Security", "-framework", "CoreFoundation"]
        if (local / "lib/libturbojpeg.a").exists() and (local / "lib/libusb-1.0.a").exists():
            flags += [f"-I{local}/include", f"-I{local}/include/libusb-1.0",
                      str(local / "lib/libturbojpeg.a"), str(local / "lib/libusb-1.0.a")]
        else:
            for formula, lib, include in (("libusb", "usb-1.0", "/libusb-1.0"), ("jpeg-turbo", "turbojpeg", "")):
                prefix = next((Path(a) / formula for a in ("/opt/homebrew/opt", "/usr/local/opt")
                               if (Path(a) / formula).is_dir()), None)
                if not prefix:
                    self.skipTest(f"{formula} unavailable")
                flags += [f"-I{prefix}/include{include}", f"-L{prefix}/lib", f"-l{lib}"]
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "encoder"
            subprocess.run(["clang", "-O2", "-fobjc-arc", f"-I{native}/include", f"-I{MAC_FW}",
                            str(ROOT / "tests/mac_display_encoder.c"), str(native / "MacDisplayNative.m"),
                            str(MAC_FW / "smdp_parser.c"), *flags, "-o", str(binary)], check=True)
            result = subprocess.check_output([binary], text=True)
            self.assertIn("ENCODER_OK", result)
            self.assertIn("batch=56", result)

    def test_manual_serial_survives_disconnect_and_other_boards(self):
        spec = importlib.util.spec_from_file_location("mac_display_host", MAC_TOOL / "mac_display_host.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        selected = "A"
        for serials in (["A", "B"], [], ["B"], ["B", "A"]):
            choices, label = mod.device_choices([{"serial": s} for s in serials], selected)
            selected = choices[label]
            self.assertEqual(selected, "A")
        choices, label = mod.device_choices([{"serial": "B"}], "")
        self.assertEqual(choices[label], "")

    def test_device_choices_formats_wifi_and_usb(self):
        spec = importlib.util.spec_from_file_location("mac_display_host", MAC_TOOL / "mac_display_host.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        devices = [
            {"transport": "usb", "serial": "5003177910636E1C", "location": 0x02114320},
            {"transport": "wifi", "serial": "5003177910636E1C", "ip": "192.168.1.88", "rssi": -48},
        ]
        choices, label = mod.device_choices(devices, "")
        self.assertEqual(choices[label], "")
        self.assertTrue(any("Wi-Fi 192.168.1.88 -48dBm" in k for k in choices))
        self.assertTrue(any("Sila Mac Display [5003177910636E1C]" in k for k in choices))

    def test_offline_single_exe_flasher_packaging_and_trailer(self):
        import hashlib
        import io
        import json
        import zipfile

        flasher_dir = ROOT / "tools" / "mac_display_flasher"
        csproj = (flasher_dir / "src" / "MacDisplayFlasher.csproj").read_text(encoding="utf-8")
        for token in (
            "<TargetFramework>net8.0-windows</TargetFramework>",
            "<UseWPF>true</UseWPF>",
            "<PublishSingleFile>true</PublishSingleFile>",
            "<SelfContained>true</SelfContained>",
            "<RuntimeIdentifier>win-x64</RuntimeIdentifier>",
            "<IncludeNativeLibrariesForSelfExtract>true</IncludeNativeLibrariesForSelfExtract>",
            "<EnableCompressionInSingleFile>true</EnableCompressionInSingleFile>",
        ):
            self.assertIn(token, csproj)

        wl83_cs = (flasher_dir / "src" / "Wl83Flasher.cs").read_text(encoding="utf-8")
        for token in (
            'b2a48064fe659a63975a72ca5031f4b1811d1a8e7f650ea14c8d1b6a04e10461',
            'HasText(data, 0x10, "AC792N_STORY")',
            'Capacity = 0x1000000',
            'FLASH_VERIFY_OK',
            '0xfc0c',
        ):
            self.assertIn(token, wl83_cs)

        runner_cs = (flasher_dir / "src" / "FlashRunner.cs").read_text(encoding="utf-8")
        self.assertIn("IsBoardTargetPort", runner_cs)
        self.assertIn("JL_AUTO_BOOT", runner_cs)

        offline_cs = (flasher_dir / "src" / "OfflinePackage.cs").read_text(encoding="utf-8")
        self.assertIn('"MDFL1PK!"', offline_cs)
        self.assertIn("ReadOnlySubStream", offline_cs)

        packager_path = flasher_dir / "build_offline_package.py"
        spec = importlib.util.spec_from_file_location("md_offline_pkg", packager_path)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            mock_fw = bytearray(8192)
            mock_fw[4:8] = b"0.01"
            mock_fw[0x10:0x1C] = b"AC792N_STORY"
            fw_path = t / "mock_mac_display.bin"
            fw_path.write_bytes(mock_fw)

            bad_fw = t / "bad.bin"
            bad_fw.write_bytes(b"\x00" * 4096)
            with self.assertRaises(SystemExit):
                mod.validate_firmware_image(bad_fw)

            base_exe = t / "base.exe"
            base_bytes = b"MZ" + b"\x90" * 4094
            base_exe.write_bytes(base_bytes)

            mock_af = t / "autoflash_cli.exe"
            mock_af.write_bytes(b"MZAF" * 64)

            out_dir = t / "release"
            subprocess.run(
                [
                    sys.executable,
                    str(packager_path),
                    "--version",
                    "1.2.3",
                    "--image",
                    str(fw_path),
                    "--base-exe",
                    str(base_exe),
                    "--autoflash-cli",
                    str(mock_af),
                    "--out-dir",
                    str(out_dir),
                    "--skip-self-test",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            final_exe = out_dir / "MacDisplayFlasher.exe"
            self.assertTrue(final_exe.is_file())
            self.assertTrue((out_dir / "SHA256.txt").is_file())
            self.assertTrue((out_dir / "使用说明.txt").is_file())

            offset, length, payload = mod.read_trailer_package(final_exe)
            self.assertEqual(offset, len(base_bytes))
            self.assertEqual(final_exe.stat().st_size, offset + length + 24)
            with zipfile.ZipFile(io.BytesIO(payload), "r") as zf:
                names = set(zf.namelist())
                self.assertEqual(names, {"manifest.json", "firmware.bin", "wl83loader.bin", "autoflash_cli.exe"})
                for info in zf.infolist():
                    self.assertEqual(info.compress_type, zipfile.ZIP_STORED)
                manifest = json.loads(zf.read("manifest.json").decode("utf-8"))
                self.assertEqual(manifest["format"], "MACDISPLAY-OFFLINE-1")
                self.assertEqual(manifest["version"], "1.2.3")
                self.assertEqual(manifest["firmware_size"], len(mock_fw))
                self.assertEqual(manifest["firmware_sha256"], hashlib.sha256(mock_fw).hexdigest())
                self.assertEqual(manifest["loader_sha256"], mod.LOADER_SHA256)
                self.assertEqual(manifest["autoflash_cli_sha256"], hashlib.sha256(mock_af.read_bytes()).hexdigest())


if __name__ == "__main__":
    unittest.main()
