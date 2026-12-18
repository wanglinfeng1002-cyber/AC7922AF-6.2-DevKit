"""Exercise BSP driver code on the host with simulated I/O and interrupts."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1] / "firmware"
BOARD = ROOT / "codex_pet/board/wl83"
PORT = ROOT / "port"


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2] + "\n"


class DriverTests(unittest.TestCase):
    def run_c(self, code):
        cc = shutil.which("cc") or shutil.which("clang")
        if not cc:
            self.skipTest("host C compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "probe.c"
            binary = source.with_suffix(".exe")
            source.write_text("""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uintptr_t u32;
""" + code, encoding="utf-8")
            subprocess.run([cc, "-std=c11", "-O2", str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], timeout=5, check=True)
            # Windows 有时在进程退出后仍短暂持有可执行文件。
            for attempt in range(10):
                try:
                    binary.unlink()
                    break
                except PermissionError as exc:
                    if getattr(exc, "winerror", None) != 32 or attempt == 9:
                        raise
                    time.sleep(0.05)

    def test_sd0_wiring_and_startup(self):
        header = (BOARD / "board_ac7923af.h").read_text(encoding="utf-8")
        board = (BOARD / "board.c").read_text(encoding="utf-8")
        for key, value in {"ENABLE": "1", "DAT_WIDTH": "4", "CLK": "24000000",
                           "PORTS_GROUP": "'B'", "DET_MODE": "SD_CMD_DECT"}.items():
            self.assertEqual(re.findall(r"(?m)^#define TCFG_SD0_" + key + r"[ \t]+(\S+)", header), [value])
        pins = re.search(r"#define TCFG_SD0_PORTS\s+(.+)", header)[1]
        self.assertEqual(re.findall(r"IO_PORTA_(\d+)", pins), ["07", "06", "05", "08", "09", "10"])
        self.assertIn("#if TCFG_SD0_DAT_WIDTH != 4", board)
        self.assertRegex(board, r"\.data_width\s*= TCFG_SD0_DAT_WIDTH,")
        recover = function(board, "static void devkit_sd0_bus_recover(").split("sd0_bitbang_clocks(80)")[0]
        for pin in ("05", "06", "08", "09", "10"):
            self.assertIn(f"gpio_set_mode(IO_PORTA_{pin}, GPIO_INPUT_PULL_UP_10K)", recover)

    def test_probe_error_cannot_unmount_replacement(self):
        mount = (PORT / "system/device_mount.c").read_text(encoding="utf-8")
        self.run_c("""
#define SDX_DEV "sd0"
#define CONFIG_ROOT_PATH "storage/sd0/C/"
#define log_info(...)
enum {SD_UNMOUNT, SD_MOUNT_SUSS};
static u32 sd_generation[2], sd_mount[2], sd_mount_fail_cnt[2], sd_mount_retry_ms[2];
static int sd_mutex, removed;
static char sd_active_root[24];
static int os_mutex_pend(int *m, int t) { assert(!*m); *m=1; return 0; }
static void os_mutex_post(int *m) { assert(*m); *m=0; }
static void unmount(const char *p) { assert(sd_mutex); removed++; }
""" + function(mount, "static void sd_unmount_if_current(") + """
int main(void) {
    u32 stale = 2;
    sd_generation[0] = 4;
    sd_mount[0] = SD_MOUNT_SUSS;
    sd_unmount_if_current("sd0", &stale);
    assert(!removed && !sd_mutex && sd_mount[0] == SD_MOUNT_SUSS);
    u32 current = sd_generation[0];
    sd_unmount_if_current("sd0", &current);
    assert(removed == 1 && !sd_mutex && sd_generation[0] == 5);
}
""")

    def test_polling_overwrites_both_halves_of_lvgl_coordinates(self):
        touch = (PORT / "display/lv_port_indev.c").read_text(encoding="utf-8")
        self.assertNotIn("(uint16_t *)&data->point", touch)
        self.run_c("""
typedef struct { int32_t x,y; } lv_point_t;
static void sample(uint16_t *x, uint16_t *y, u8 *pressed) { *x=1279; *y=451; *pressed=1; }
static void empty(uint16_t *x, uint16_t *y, u8 *pressed) {}
""" + function(touch, "static void poll_touch_point(") + """
int main(void) {
    lv_point_t p={-1,-1};
    u8 pressed=255;
    poll_touch_point(sample, &p, &pressed);
    assert(p.x==1279 && p.y==451 && pressed==1);
    poll_touch_point(empty, &p, &pressed);
    assert(!p.x && !p.y && !pressed);
}
""")

    def test_lcd_missing_irq_wrong_address_and_retry(self):
        lcd = (PORT / "display/fb_lcd.c").read_text(encoding="utf-8")
        self.run_c("""
typedef int OS_SEM;
#define DEFINE_SPINLOCK(name) int name
#define spin_lock(p) assert(!*(p)); *(p)=1
#define spin_unlock(p) assert(*(p)); *(p)=0
#define CPU_ADDR(a) (a)
#define LCD_MIPI 1
#define LCD_RGB 2
#define dev_ioctl(...) (assert(0), -1)
static struct { void *lcd, *next_disp; int lcd_kick_start,lcd_type; } panel={0,0,1,LCD_MIPI};
#define __this (&panel)
static u32 dmm_addr_base, g_fb_lcd_vsync_cnt, now;
static OS_SEM *g_fb_lcd_vsync_sem;
static int mode;
static u32 get_system_us(void) { return ++now; }
static void os_sem_post(int *s) { ++*s; }
static void os_sem_set(int *s,int n) { *s=n; }
static int os_sem_pend(int *s,int ticks);
""" + lcd[lcd.index("#define LCD_WAIT_TICKS"):lcd.index("static u16 __fb_abs")] +
                   function(lcd, "static int __fb_lcd_line_done_wait(") +
                   function(lcd, "static void *__fb_lcd_frame_end_hook_func(") +
                   function(lcd, "static int __fb_lcd_frame_swap_flush(") + """
static int os_sem_pend(int *s,int ticks) {
    assert(!swap_lock && ticks>0 && ticks<=6);
    if (mode && s==&line_ready) __fb_lcd_line_done_hook_func(400);
    if (mode && s==&swap_taken) {
        void *frame=__fb_lcd_frame_end_hook_func();
        if (mode==1) dmm_addr_base=(u32)frame;
    }
    return *s ? 0 : -1;
}
int main(void) {
    u8 a,b;
    line_ready=1;
    assert(__fb_lcd_line_done_wait()!=0);
    assert(__fb_lcd_frame_swap_flush(0,&a)!=0);
    assert(!__fb_lcd_frame_end_hook_func());
    mode=1;
    assert(!__fb_lcd_line_done_wait());
    assert(!__fb_lcd_frame_swap_flush(0,&a));
    mode=2;
    assert(__fb_lcd_frame_swap_flush(0,&b)!=0);
    assert(now<300 && !panel.next_disp);
    mode=1;
    assert(!__fb_lcd_frame_swap_flush(0,&b));
    assert(dmm_addr_base==(u32)&b);
}
""")

    def test_mount_failure_preserves_card(self):
        source = (PORT / "system/device_mount.c").read_text(encoding="utf-8")
        mount = function(source, "static int mount_sd_to_fs(")
        self.assertNotIn("f_format(", mount)
        self.assertIn("++sd_generation[id]", mount)

    def test_cdc_and_mic_endpoints_without_hid(self):
        setup = (PORT / "usb/user_setup.c").read_text(encoding="utf-8")
        self.run_c("""
#define TCFG_USB_SLAVE_CDC_ENABLE 1
#define TCFG_USB_SLAVE_AUDIO_ENABLE 1
#define USB_DEVICE_CLASS_CONFIG (CDC_CLASS | MIC_CLASS)
#define USB_DEVICE_CLASS_CONFIG_2_0 USB_DEVICE_CLASS_CONFIG
#define CDC_CLASS 16
#define MIC_CLASS 4
#define SPEAKER_CLASS 2
#define CDC_DATA_EP_IN 2
#define CDC_DATA_EP_OUT 2
#define MIC_ISO_EP_IN 3
#define SPK_ISO_EP_OUT 3
""" + function(setup, "u32 check_ep_vaild(") + """
int main(void) {
    assert(check_ep_vaild(0) && check_ep_vaild(2) && check_ep_vaild(3));
    assert(!check_ep_vaild(1) && !check_ep_vaild(4));
}
""")

    def test_cache_flush_respects_stride_and_bounds(self):
        disp = (PORT / "display/lv_port_disp.c").read_text(encoding="utf-8")
        self.run_c("""
typedef struct {int x1,y1,x2,y2;} lv_area_t;
typedef struct {struct {int w,h,stride,cf;} header; u8 *data; size_t data_size;} lv_draw_buf_t;
#define lv_area_get_height(a) ((a)->y2-(a)->y1+1)
#define lv_color_format_get_bpp(cf) 16
#define LV_COLOR_FORMAT_IS_INDEXED(cf) ((cf)==1)
#define LV_COLOR_FORMAT_RGB565A8 2
static u8 pixels[24];
static int count;
static void DcuFlushRegion(u32 *p, size_t n) {
    if(count<2) assert((u8 *)p==pixels+8*count+2 && n==4);
    else assert((u8 *)p==pixels && n==sizeof pixels);
    count++;
}
""" + function(disp, "static void _lv_port_buf_flush_cache_cb(") + """
int main(void) {
    lv_draw_buf_t b={{3,3,8,0},pixels,sizeof pixels};
    lv_area_t a={1,0,2,1};
    _lv_port_buf_flush_cache_cb(&b,&a);
    assert(count==2);
    b.header.cf=1;
    _lv_port_buf_flush_cache_cb(&b,&a);
    assert(count==3);
    a.y2=3;
    _lv_port_buf_flush_cache_cb(&b,&a);
    assert(count==3);
}
""")
