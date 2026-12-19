"""Exercise Pvz CDC routing in host C, with stubbed SDK, JSON and storage."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = ROOT / "firmware/codex_pet/pvz/pvz_usb.c"


class PvzUpdate(unittest.TestCase):
    def test_dispatch(self):
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            self.skipTest("requires a C compiler")
        src = SOURCE.read_text(encoding="utf8")
        def between(a, b):
            start = src.index(a)
            return src[start:src.index(b, start)]
        code = STUBS + between("enum {", "static const char *const k_allowed")
        code += between("typedef struct {", "static bool name_allowed")
        code += between("static void handle_firmware(", 'if (!strcmp(cmd, "PVZPING"))')
        code += 'if (!strcmp(cmd, "PVZPING")) usb_reply("PVZPONG");}\n'
        code += between("static void poll_usb(", "void pvz_usb_start(")
        code += TESTS
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
            f = pathlib.Path(d) / "router.c"
            exe = f.with_name("router.exe")
            f.write_text(code, encoding="utf8")
            subprocess.run([cc, "-std=c11", str(f), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True, timeout=10)


STUBS = r"""
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
typedef uint32_t u32;
typedef uint8_t u8;
typedef int lv_timer_t;
#define CONFIG_ROOT_PATH "sd"
enum { pvz_usb_id = 1 };
typedef struct {int dummy;} Sha256Context;
static int sd=1, gen=3, session=1, locked, now=20, staging, installing;
static char reply[80];
static unsigned cdc_write_data(int id, u8 *p, unsigned n) {
    assert(n<sizeof(reply)); memcpy(reply,p,n); reply[n]=0; return n;
}
static int cdc_get_session(int id) {return session;}
static int cdc_read_data(int id, void *p, int n) {return 0;}
static void consume_bytes(const uint8_t *p, size_t n) {assert(0);}
static void delay_us(unsigned n) {}
static void abort_upload(void) {}
static unsigned lv_tick_get(void) {return now;}
static unsigned lv_tick_elaps(unsigned t) {return now-t;}
static void lv_timer_set_period(lv_timer_t *t, unsigned n) {}
static int storage_device_ready(void) {return sd;}
static const char *codex_sd_root_path(void) {return "sd";}
static unsigned codex_sd0_generation(void) {return gen;}
static int codex_sd0_font_lock(unsigned g) {assert(!locked); return locked=(g==gen);}
static void codex_sd0_font_unlock(void) {assert(locked);locked=0;}
static bool chipmoe_web_staging(void) {return staging;}
static bool chipmoe_web_installing(void) {return installing;}
static void chipmoe_web_forget(void) {assert(!locked);staging=0;}
static void web_abort(void) {assert(locked);staging=0;}
static void chipmoe_web_send_ack(int id,const char *msg) {assert(id==3);strcpy(reply,msg);}
typedef struct {const char *valuestring;int valueint; double valuedouble;} cJSON;
static cJSON type, ident={NULL,3,3};
static cJSON *cJSON_ParseWithOpts(const char *s,void *p,int strict) {
    assert(strict);type.valuestring=s+1;return &type;
}
static cJSON *cJSON_GetObjectItemCaseSensitive(cJSON *root,const char *k) {
    return !strcmp(k,"id")?&ident:root;
}
static bool cJSON_IsString(const cJSON *v) {return v==&type;}
static bool cJSON_IsNumber(const cJSON *v) {return v==&ident;}
static void cJSON_Delete(cJSON *v) {}
void chipmoe_web_reply(const char *line,unsigned len);
static void web_command(const char *op,cJSON *root) {
    if(strcmp(op,"fw_info") && !installing) assert(locked);
    if(!strcmp(op,"fw_begin")) staging=1;
    chipmoe_web_reply(op,strlen(op));
}
"""
TESTS = r"""
static void check(const char *cmd,const char *expected) {
    reply[0]=0;handle_cmd(cmd);assert(!locked);assert(!strcmp(reply,expected));
}
int main(void) {
    _Static_assert(sizeof(g_usb.line)>=8192+128, "firmware frame capacity");
    poll_usb(NULL);
    sd=0;check("{fw_info","fw_info");check("{fw_begin","sd_unavailable");
    sd=1;check("PVZPING","PVZPONG");check("{[","PVZERR json\n");
    g_usb.rx_active=1;check("{fw_begin","busy");g_usb.rx_active=0;
    check("{fw_begin","fw_begin");assert(pvz_usb_busy());
    check("PVZPING","PVZERR busy\n");check("{fw_write","fw_write");
    gen++;check("{fw_write","sd_unavailable");assert(!pvz_usb_busy());
    check("{fw_begin","fw_begin");now+=30001;poll_usb(NULL);assert(!staging && !locked);
    check("{fw_begin","fw_begin");session++;poll_usb(NULL);assert(!staging && !locked);
    installing=1;check("PVZPING","PVZERR busy\n");check("{fw_info","fw_info");
    return 0;
}
"""
