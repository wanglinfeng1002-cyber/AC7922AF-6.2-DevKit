"""在主机执行 PixelDeck 驱动原函数，替换 WL83 外设、时钟与线程调度。"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "firmware/codex_pet"
SRC = APP / "components/codex_pet/src"
CARDS = APP / "pixel/cards"


def section(file, start, end):
    code = file.read_text(encoding="utf-8")
    pos = code.index(start)
    return code[pos:code.index(end, pos)]


STUBS = r'''
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
typedef int OS_SEM, OS_MUTEX, usb_dev;
typedef int16_t s16;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef void (*codex_mic_pcm_cb_t)(const s16*,int,u32);
struct audio_dac_hdl{int n;} dac_hdl;
struct audio_dac_channel{int n;};
struct audio_dac_channel_attr{int write_mode,delay_time,protect_time;};
typedef struct{u32 n;} cbuffer_t;
#define DEFINE_SPINLOCK(a) int a
#define spin_lock(a)
#define spin_unlock(a)
#include <assert.h>
#define os_mutex_create(a) 0
#define os_mutex_pend(a,b) 0
#define os_mutex_post(a)
#define os_sem_create(a,b) 0
#define os_sem_set(a,b)
#define os_sem_post(a)
#define os_sem_pend(a,b) stop_if_empty()
#define late_initcall(a)
#define WRITE_MODE_BLOCK 0
#define KILL_WAIT 1
#define thread_kill(a,b)
#define IO_PORTC_06 6
#define cbuf_get_data_len(r) ((r)->n)
#define cbuf_read_updata(r,l) ((r)->n-=(l))
#define cbuf_write(r,b,nbytes) (((r)->n+=(nbytes)),(nbytes))
#define cbuf_init(r,b,l) ((r)->n=0)
static int fail, forks,opened,pa,writes,accepted,enabled,overlap, attempts, injected, waiting;
static u32 fake_ms=10;
static void delay_tick(void);
static int cbuf_read(cbuffer_t*r,void*b,int len){memset(b,0x12,len);r->n-=len;return len;}
static void stop_if_empty(void);
#define timer_get_ms() fake_ms
#define os_time_dly(t) delay_tick()
#define gpio_direction_output(i,v) (pa=(v))
#define audio_dac_new_channel(d,c) (++attempts,fail==1?-1:0)
#define audio_dac_channel_set_attr(c,a) (fail==6?-1:0)
#define audio_dac_set_sample_rate(d,r) (fail==2?-1:0)
#define audio_dac_set_bit_mode(d,r) (fail==5?-1:0)
#define audio_dac_channel_start(c) (++opened)
#define audio_dac_channel_close(c)
#define audio_dac_set_analog_vol(d,v)
#define audio_dac_set_digital_vol(d,v)
#define audio_dac_channel_write(c,d,b,len) (writes++, fail==3?-1:fail==4?0:fail==7 && writes==1?(accepted+=4,4):(accepted+=(len),(len)))
#define set_uac_speaker_rx_handler(id,p,cb)
#define uac_speaker_stream_get_volume(id,l,r) (*(l)=*(r)=80)
#define thread_fork(...) (forks++,0)
'''

PLAY = r'''
static bool mic_listening;
static void feed(int packets) {
    char buf[192] = {0};
    for (int i=0;i<packets;i++) uspk_usb_rx_cb(0,buf,sizeof(buf));
}
static void delay_tick(void) {
    fake_ms += 10;
    if (s_uspk.errors) {
        assert(!pa && !s_uspk.playing);
        fail = 0;
    }
}
static void stop_if_empty(void) {
    assert(++waiting < 8);
    if (!accepted && !injected) {
        injected = 1;
        feed(16);
        return;
    }
    assert(accepted && s_uspk.playing && pa);
    s_uspk.task_run = false;
}
void pixel_mic_dsp_push_pcm(const s16 *p,int n,u32 rate) {}
void codex_usb_mic_set_ambient_listener(codex_mic_pcm_cb_t cb) {
    if ((enabled || cb) && s_uspk.pcm_listener) overlap++;
    enabled = cb != NULL;
}
void reset_mic_audio(void) {assert(!enabled && !s_uspk.pcm_listener);}
'''

MIC = r'''
struct device_event {int event; intptr_t arg; u32 value;};
struct sys_event {int from; void *payload;};
enum {DEVICE_EVENT_FROM_UAC=1,USB_AUDIO_MIC_OPEN,USB_AUDIO_MIC_RESTART,USB_AUDIO_MIC_CLOSE,USB_AUDIO_SET_MIC_VOL};
static struct {int uac_active; u8 usb_volume; cbuffer_t ring; u8 ring_mem[2048];} s_umic;
static u32 s_umic_tx_cnt,s_umic_tx_underrun,s_umic_tx_silent,s_umic_tx_muted;
static bool s_umic_primed;
#define UMIC_IRQ_POINTS 256
#define UMIC_LOG(...)
#define umic_start(a,b) (s_umic.uac_active=1)
#define umic_stop(a) (s_umic.uac_active=0)
'''

MAIN = r'''
int main(void) {
    for(int test=0;test<=8;test++){
        memset(&s_uspk,0,sizeof(s_uspk));
        fake_ms=10;
        forks=opened=writes=accepted=pa=attempts=waiting=injected=0;
        fail=test;
        uspk_init();
        uspk_start_locked(0,48000,2,16);
        feed(test==8 ? 80 : 16);
        uspk_play_task(NULL);
        const int retry = test>=1 && test<=6;
        assert(forks==1 && attempts==1+retry);
        assert(s_uspk.errors==retry && s_uspk.recoveries==retry);
        assert(!pa && !s_uspk.playing && !s_uspk.rx_drops);
        assert(s_uspk.dac_bytes==accepted && accepted>=1536);
        if(test==8) assert(s_uspk.expand && s_uspk.shrink);
        if(test==7) assert(writes==5);
        uspk_stop_locked(0);
    }
    for(int d=-1;d<=1;d+=2) {
        s16 wave[193];
        for(int i=0;i<192;i++)wave[i]=i*100-9500;
        int n=uspk_adjust(wave,192,d);
        assert(n==192+d && wave[0]==-9500 && wave[n-1]==9600);
        for(int i=1;i<n;i++)assert(wave[i]-wave[i-1]>=99 && wave[i]-wave[i-1]<=101);
    }
    for(int i=0;i<100;i++){
        s_uspk.playing=i%2;
        sync_ambient_mic(true);
        assert(enabled != !!s_uspk.pcm_listener);
    }
    sync_ambient_mic(false);
    assert(!overlap && !enabled && !s_uspk.pcm_listener);

    struct device_event e={USB_AUDIO_MIC_OPEN,0,48000};
    struct sys_event sys={DEVICE_EVENT_FROM_UAC,&e};
    assert(codex_uac_event_handler(&sys));
    e.event=USB_AUDIO_SET_MIC_VOL;
    for(int volume=100;volume>=0;volume-=50){
        s_umic.ring.n=1536;
        e.value=volume;
        assert(codex_uac_event_handler(&sys));
        if (volume) s_umic.ring.n=1536;
        short pcm[48];
        assert(umic_usb_tx_cb(NULL,pcm,sizeof pcm)==sizeof pcm);
        for(int j=0;j<48;j++) assert(pcm[j]==0x1212*volume/100);
    }
    e.value=100;
    codex_uac_event_handler(&sys);
    assert(!s_umic.ring.n && s_umic_tx_muted==1);
    puts("PASS DAC recovery, partial writes, drift, PCM handoff, mic mute and volume");
    return 0;
}
'''


class PixelAudio(unittest.TestCase):
    def test_filter(self):
        import cmath
        import math
        import re
        taps = section(CARDS / "pixel_mic_dsp.c", "lowpass[31] = {", "};")
        coeff = [int(x) for x in re.findall(r"-?\d+", taps.split("{")[1])]
        self.assertEqual(len(coeff), 31)
        self.assertEqual(sum(coeff), 16384)
        self.assertLess(sum(map(abs, coeff)) * 32768, 2**31)

        def response(hz):
            return abs(sum(c * cmath.exp(-2j * math.pi * hz * i / 48000)
                           for i, c in enumerate(coeff))) / 16384

        self.assertGreater(response(3000), .98)
        self.assertLess(max(response(f) for f in range(10000, 24001, 100)), .01)

    def test_faults(self):
        cc = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc")
        if not cc:
            self.skipTest("请用 CC 指定主机 C 编译器")
        spk = SRC / "codex_usb_spk.c"
        mic = SRC / "codex_usb_mic.c"
        code = "\n".join([
            STUBS,
            section(spk, "#define USPK_LOG", "static int codex_uac_spk_event_handler"),
            section(spk, "bool codex_usb_spk_is_playing", "#else"),
            PLAY,
            section(CARDS / "pixel_deck.c", "static bool spk_listening;", "#endif"),
            MIC,
            section(mic, "static int umic_usb_tx_cb", "static void umic_hw_close"),
            section(mic, "static void umic_volume", "static void umic_start"),
            section(mic, "static int codex_uac_event_handler", "SYS_EVENT_STATIC_HANDLER_REGISTER"),
            MAIN,
        ])
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "test.c"
            source.write_text(code, encoding="utf-8")
            exe = source.with_suffix(".exe")
            subprocess.run([cc, "-std=c11", "-O1", str(source), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True, timeout=8)


if __name__ == "__main__":
    unittest.main()
