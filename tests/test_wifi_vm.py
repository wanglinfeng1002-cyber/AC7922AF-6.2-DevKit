import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "firmware/mac_display"


def between(text, start, end):
    pos = text.index(start)
    return text[pos:text.index(end, pos)]


class WifiPersistence(unittest.TestCase):
    def test_vm_reboot(self):
        gcc = shutil.which("gcc") or shutil.which("cc")
        if not gcc:
            self.skipTest("host C compiler required")
        code = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
static unsigned char vm[2][512];
static int stored[2], fail_read = -1, corrupt = -1, writes, locked;
static int syscfg_write(int id, const void *data, int n) {
    assert(id < 2 && n <= 512);
    memcpy(vm[id], data, n);
    ++writes;
    return stored[id] = n;
}
static int syscfg_read(int id, void *out, int n) {
    if (id == fail_read || !stored[id] || n < stored[id]) return -1;
    memcpy(out, vm[id], stored[id]);
    if (id == corrupt) ((unsigned char *)out)[8] ^= 1;
    return stored[id];
}
#define os_mutex_pend(m, t) assert(!locked++)
#define os_mutex_post(m) assert(locked-- == 1)
"""
        wifi = (SRC / "mac_display_wifi.c").read_text(encoding="utf-8")
        sources = [str(SRC / "mac_display_pwr_tuner.c")]
        code += r"""
#include "mac_display_pwr_tuner.h"
#define CFG_USER_DEFINE_BEGIN (-19)
static md_pwr_tuner_t s_pwr_tuner;
static bool s_retry_vm, s_scan_requested, s_scanning, s_configured, s_connect_requested;
static uint8_t s_saved_best_pwr;
static char s_ssid[33], s_password[65];
static uint16_t CRC16(const void *p, unsigned len) {
    uint16_t v = 0;
    while (len) v = 31 * v + ((const uint8_t *)p)[--len];
    return v;
}
"""
        code += between(wifi, "#define CFG_MD_WIFI_INFO", "static OS_MUTEX")
        code += between(wifi, "static uint16_t store_checksum_v1", "static void init_serial_hex")
        code += between(wifi, "static void retry_boot_credentials", "static void wifi_beacon_task")
        code += r"""
int main(void) {
    assert(!save_credentials_to_vm("office", "old", 4));
    corrupt = 0;
    assert(save_credentials_to_vm("office", "new", 3) < 0);
    corrupt = -1;
    fail_read = 0;
    assert(!load_credentials_from_vm(s_ssid, s_password, &s_saved_best_pwr));
    fail_read = -1;
    s_retry_vm = s_scanning = true;
    retry_boot_credentials();
    assert(s_retry_vm && !s_connect_requested);
    s_scanning = false;
    retry_boot_credentials();
    assert(!s_retry_vm && s_configured && s_connect_requested && writes == 2);
    assert(!strcmp(s_password, "new") && s_saved_best_pwr == 3 && !locked);
    s_configured = s_connect_requested = false;
    assert(!save_credentials_to_vm("", "", 0));
    s_retry_vm = true;
    retry_boot_credentials();
    assert(!s_configured && !s_connect_requested && !s_retry_vm);
    md_wifi_store_v1_t legacy = {MD_WIFI_STORE_MAGIC, MD_WIFI_STORE_V1, 0, "legacy", "one"};
    legacy.crc16 = store_checksum_v1(legacy.ssid, legacy.password);
    syscfg_write(0, &legacy, sizeof legacy);
    s_retry_vm = true;
    retry_boot_credentials();
    assert(s_configured && !strcmp(s_ssid, "legacy") && !s_saved_best_pwr);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "vm-check.exe"
            subprocess.run([gcc, "-std=gnu11", "-Wall", "-Werror", "-I", str(SRC),
                            "-x", "c", "-", *sources, "-o", str(exe)],
                           input=code, text=True, check=True, timeout=45)
            subprocess.run([exe], check=True, timeout=10)
