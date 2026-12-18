/* SPDX-License-Identifier: Apache-2.0
 * AC7922AF_DevKit USB UAC1 扬声器直通板载 DAC + NS4150B 功放 (PA_CTRL=PC6)
 *
 * 电脑将设备识别为免驱标准 USB 扬声器 (48 kHz / 16-bit / 立体声)，
 * 下行音频经立体声下混单声道、平滑对数音量控制与软限幅后送入板载喇叭外放，
 * 并可向 PixelDeck 频谱引擎提供原采样率实时音频监听（免上位机也能跳频谱）。
 */

#include "app_config.h"
#include "codex_link.h"

#if TCFG_USB_SLAVE_AUDIO_ENABLE && TCFG_USB_SLAVE_AUDIO_SPK_ENABLE

#include "system/includes.h"
#include "event/device_event.h"
#include "generic/circular_buf.h"
#include "media/audio_dac.h"
#include "asm/gpio.h"
#include "usb/device/usb_stack.h"
#include "usb/device/uac_audio.h"
#include "uac_stream.h"
#include <string.h>

#define USPK_LOG(fmt, ...)      printf("🔊[usb_spk] " fmt "\n", ##__VA_ARGS__)

#define USPK_RING_BYTES         (24 * 1024)   /* ~128 ms @ 48 kHz stereo 16-bit */
#define USPK_PREBUF_MS          16            /* 启动/恢复预缓冲，避免起步爆音与断续 */
#define USPK_DRIFT_HIGH_MS      32
#define USPK_DRIFT_LOW_MS       8
#define USPK_IDLE_MUTE_MS       150           /* 超过 150 ms 无数据包自动淡出并关功放防底噪 */
#define USPK_SILENCE_MUTE_MS    600           /* Windows 共享模式持续发全零静音包超 600 ms 后自动关功放并交回环境麦 */
#define USPK_SIGNAL_THRESH      4             /* 16-bit 有效声音门限（约 -78 dBFS，高于 dither 本底） */
#define USPK_BLOCK_FRAMES       192           /* 每次处理 4 ms @ 48 kHz */
#define USPK_PA_PIN             IO_PORTC_06
#define USPK_MAX_GAIN_Q14       13600         /* ~0.83x 满幅，保护小腔体喇叭与 USB 供电 */
#define USPK_GAIN_SLEW          36            /* ~8 ms 无爆音平滑淡入淡出 */

extern struct audio_dac_hdl dac_hdl;

static struct {
    struct audio_dac_channel dac_ch;
    u8 ring_mem[USPK_RING_BYTES];
    cbuffer_t ring;
    OS_SEM sem;
    OS_MUTEX lock;
    OS_MUTEX tap_lock;   /* LVGL 注销回调时等待在途 PCM 交付结束 */
    bool waiting;
    u32 dac_bytes, errors, expand, shrink, recoveries;
    bool ready;
    volatile bool active;
    volatile bool playing;
    volatile bool task_run;
    volatile int task_pid;
    volatile u32 sample_rate;
    volatile u8 channels;
    volatile u8 bitwidth;
    volatile u16 target_gain_q14;
    volatile u8 vol_percent;
    volatile u32 last_rx_ms;
    volatile u32 rx_packets;
    volatile u32 rx_drops;
    volatile codex_mic_pcm_cb_t pcm_listener;
} s_uspk;

static DEFINE_SPINLOCK(s_uspk_irq_lock);

static int uspk_init(void)
{
    if (os_mutex_create(&s_uspk.lock) != 0) return -1;
    if (os_mutex_create(&s_uspk.tap_lock) != 0) return -1;
    if (os_sem_create(&s_uspk.sem, 0) != 0) return -1;
    s_uspk.vol_percent = 80;
    s_uspk.target_gain_q14 = (u16)((u32)USPK_MAX_GAIN_Q14 * 80u * 80u / 10000u);
    s_uspk.ready = true;
    return 0;
}
late_initcall(uspk_init);

static u16 uspk_vol_to_gain_q14(u16 vol_percent)
{
    if (vol_percent == 0) return 0;
    if (vol_percent > 100) vol_percent = 100;
    /* 混合线性+平方曲线：低音量细腻不突兀，高音量饱满不破音 */
    u32 lin = vol_percent * 100u;
    u32 quad = (u32)vol_percent * (u32)vol_percent;
    u32 mix = (lin * 3u + quad * 7u) / 10u; /* 0..10000 */
    u32 gain = (u32)USPK_MAX_GAIN_Q14 * mix / 10000u;
    return (u16)(gain > USPK_MAX_GAIN_Q14 ? USPK_MAX_GAIN_Q14 : gain);
}

static inline s16 uspk_soft_limit(int sample)
{
    const int knee = 24000;
    const int ceil = 28500;
    int a = sample >= 0 ? sample : -sample;
    if (a <= knee) return (s16)sample;
    int over = a - knee;
    int span = ceil - knee;
    int compressed = knee + (over * span) / (over + span);
    if (compressed > 32767) compressed = 32767;
    return (s16)(sample >= 0 ? compressed : -compressed);
}

static void uspk_pa_set(bool on)
{
    gpio_direction_output(USPK_PA_PIN, on ? 1 : 0);
}

static void uspk_usb_rx_cb(void *priv, void *buf, int len)
{
    (void)priv;
    if (!buf || len <= 0 || !s_uspk.active) return;

    u32 written = 0;
    bool need_post = false;
    spin_lock(&s_uspk_irq_lock);
    if (s_uspk.active && (len > USPK_RING_BYTES || (u32)len % (2u * s_uspk.channels))) {
        ++s_uspk.rx_drops;
    } else if (s_uspk.active) {
        u32 avail = cbuf_get_data_len(&s_uspk.ring);
        u32 free_bytes = avail < USPK_RING_BYTES ? (USPK_RING_BYTES - avail) : 0u;
        if (free_bytes < (u32)len) {
            /* 环形缓冲快满时丢弃最旧一小段，避免延迟越积越大 */
            u32 drop = (u32)len - free_bytes + 384u;
            if (drop > avail) drop = avail;
            if (drop) cbuf_read_updata(&s_uspk.ring, drop);
            s_uspk.rx_drops++;
        }
        written = cbuf_write(&s_uspk.ring, buf, (u32)len);
        s_uspk.rx_packets++;
        s_uspk.last_rx_ms = timer_get_ms();
        if (written != (u32)len) ++s_uspk.rx_drops;
        need_post = s_uspk.waiting;
        s_uspk.waiting = false;
    }
    spin_unlock(&s_uspk_irq_lock);

    if (written && need_post) {
        os_sem_post(&s_uspk.sem);
    }
}

/* 只有写入全部采样才算成功。USB 包计数不能说明 DAC 是否收到数据。 */
static bool uspk_write_dac_blocking(const s16 *mono, int frames)
{
    const int bytes = frames * (int)sizeof(s16);
    int sent = 0;
    u32 start = timer_get_ms();
    while (sent < bytes && s_uspk.task_run) {
        int n = audio_dac_channel_write(&s_uspk.dac_ch, &dac_hdl, (u8 *)mono + sent, bytes - sent);
        if (n < 0 || n > bytes - sent || (n & 1)) return false;
        if (n) {
            sent += n;
            s_uspk.dac_bytes += n;
            start = timer_get_ms();
        } else {
            if (timer_get_ms() - start >= 120) return false;
            os_time_dly(1);
        }
    }
    return sent == bytes;
}

/* 在整块上分摊一个采样的时差，保留首尾样本，避免硬删点或重复末点。 */
static int uspk_adjust(s16 *pcm, int n, int delta)
{
    if (!delta || n < 4) return n;
    const int end = n - 1 + delta;
    if (delta > 0) {
        pcm[end] = pcm[n-1];
        for (int i = end-1; i > 0; --i)
            pcm[i] += ((int)pcm[i-1] - pcm[i]) * i / end;
    } else {
        for (int i = 1; i <= end; ++i)
            pcm[i] += ((int)pcm[i+1] - pcm[i]) * i / end;
    }
    return end + 1;
}

static bool uspk_open_dac(u32 rate)
{
    struct audio_dac_channel_attr attr = {
        .write_mode = WRITE_MODE_BLOCK, .delay_time = 50, .protect_time = 8,
    };
    memset(&s_uspk.dac_ch, 0, sizeof(s_uspk.dac_ch));
    if (audio_dac_new_channel(&dac_hdl, &s_uspk.dac_ch) != 0) return false;
    /* WL83 的 new_channel 只初始化结构体，start 才加入 FIFO。 */
    if (audio_dac_channel_set_attr(&s_uspk.dac_ch, &attr) < 0 ||
        audio_dac_set_sample_rate(&dac_hdl, rate) < 0 ||
        audio_dac_set_bit_mode(&dac_hdl, 0) < 0) return false;
    audio_dac_channel_start(&s_uspk.dac_ch);
    audio_dac_set_analog_vol(&dac_hdl, 6);
    audio_dac_set_digital_vol(&dac_hdl, 16384);
    return true;
}

static void uspk_stats(void)
{
    USPK_LOG("rx=%u drop=%u dac_bytes=%u errors=%u recovered=%u expand=%u shrink=%u",
             s_uspk.rx_packets, s_uspk.rx_drops, s_uspk.dac_bytes, s_uspk.errors,
             s_uspk.recoveries, s_uspk.expand, s_uspk.shrink);
}

static void uspk_play_task(void *arg)
{
    (void)arg;
    const u32 rate = s_uspk.sample_rate ? s_uspk.sample_rate : 48000u;
    const u8 ch = s_uspk.channels == 1 ? 1 : 2;
    const u32 bytes_per_frame = (u32)ch * 2u;
    const u32 bytes_per_ms = (rate * bytes_per_frame + 500u) / 1000u;
    const u32 prebuf_bytes = bytes_per_ms * USPK_PREBUF_MS;
    const u32 high_water = bytes_per_ms * USPK_DRIFT_HIGH_MS;
    const u32 low_water = bytes_per_ms * USPK_DRIFT_LOW_MS;
    s16 raw[USPK_BLOCK_FRAMES * 2];
    s16 mono[USPK_BLOCK_FRAMES + 1];
    int cur_gain = 0;
    bool dac_open = false;
    bool pa_on = false;
    bool prebuffering = true;
    u32 drift_tick = 0;
    u32 last_signal_ms = 0;

    u32 report_ms = timer_get_ms();
    bool recovering = false;
    uspk_pa_set(false);
    while (s_uspk.task_run) {
        if (!dac_open) {
            if (!uspk_open_dac(rate)) goto recover;
            dac_open = true;
            USPK_LOG("DAC 启动 rate=%u ch=%u vol=%u%%", rate, ch, s_uspk.vol_percent);
        }
        u32 avail = 0;
        u32 last_rx = 0;
        spin_lock(&s_uspk_irq_lock);
        avail = cbuf_get_data_len(&s_uspk.ring);
        last_rx = s_uspk.last_rx_ms;
        s_uspk.waiting = avail < (prebuffering ? prebuf_bytes : bytes_per_frame * USPK_BLOCK_FRAMES);
        spin_unlock(&s_uspk_irq_lock);

        u32 now = timer_get_ms();
        bool idle = !last_rx || (now - last_rx > USPK_IDLE_MUTE_MS);

        if (now - report_ms >= 5000) {
            uspk_stats();
            report_ms = now;
        }
        if (prebuffering && avail < prebuf_bytes) {
            os_sem_pend(&s_uspk.sem, 2);
            continue;
        }
        prebuffering = false;
        /* 按整块消耗，否则低水位下每个 1 ms USB 包会提前耗尽。停包时排完尾块。 */
        if (avail < bytes_per_frame ||
            (avail < bytes_per_frame * USPK_BLOCK_FRAMES && now - last_rx < 5u)) {
            if (idle) {
                uspk_pa_set(false);
                pa_on = s_uspk.playing = false;
                cur_gain = 0;
                last_signal_ms = 0;
                prebuffering = true;
            }
            os_sem_pend(&s_uspk.sem, 1);
            continue;
        }

        u32 want_frames = USPK_BLOCK_FRAMES;
        u32 max_frames = avail / bytes_per_frame;
        if (want_frames > max_frames) want_frames = max_frames;
        u32 read_bytes = want_frames * bytes_per_frame;

        u32 got = 0;
        spin_lock(&s_uspk_irq_lock);
        got = cbuf_read(&s_uspk.ring, raw, read_bytes);
        spin_unlock(&s_uspk_irq_lock);

        int frames = (int)(got / bytes_per_frame);
        if (frames <= 0) continue;

        int correction = 0;
        if (frames == USPK_BLOCK_FRAMES && (++drift_tick & 3u) == 0)
            correction = avail < low_water ? 1 : (avail > high_water ? -1 : 0);
        int block_peak = 0;
        for (int i = 0; i < frames; ++i) {
            int mix = (ch == 2)
                ? (((int)raw[2 * i] + (int)raw[2 * i + 1]) >> 1)
                : (int)raw[i];
            int a = mix >= 0 ? mix : -mix;
            if (a > block_peak) block_peak = a;
        }

        int vol_gain = (int)s_uspk.target_gain_q14;
        if (block_peak > USPK_SIGNAL_THRESH && vol_gain > 0) {
            last_signal_ms = now;
        }
        bool has_audio = (vol_gain > 0) && last_signal_ms && ((now - last_signal_ms) <= USPK_SILENCE_MUTE_MS);
        int target_gain = has_audio ? vol_gain : 0;

        int out_frames = 0;
        for (int i = 0; i < frames; ++i) {
            int mix = (ch == 2)
                ? (((int)raw[2 * i] + (int)raw[2 * i + 1]) >> 1)
                : (int)raw[i];

            /* 下混后的原始 PCM 留给频谱，复用已经读过的输入位置。 */
            raw[i] = (s16)mix;
            if (cur_gain < target_gain) {
                cur_gain += USPK_GAIN_SLEW;
                if (cur_gain > target_gain) cur_gain = target_gain;
            } else if (cur_gain > target_gain) {
                cur_gain -= USPK_GAIN_SLEW;
                if (cur_gain < target_gain) cur_gain = target_gain;
            }

            int scaled = (mix * cur_gain) >> 14;
            mono[out_frames++] = uspk_soft_limit(scaled);
        }

        out_frames = uspk_adjust(mono, out_frames, correction);
        if (correction > 0) ++s_uspk.expand;
        if (correction < 0) ++s_uspk.shrink;
        if (!uspk_write_dac_blocking(mono, out_frames)) goto recover;
        if (recovering) {
            ++s_uspk.recoveries;
            recovering = false;
            USPK_LOG("DAC recovered bytes=%u", s_uspk.dac_bytes);
        }
        if (has_audio && s_uspk.task_run) {
            if (!pa_on) {
                uspk_pa_set(true);
                pa_on = s_uspk.playing = true;
                USPK_LOG("功放开启 vol=%u%%", s_uspk.vol_percent);
            }
            if (os_mutex_pend(&s_uspk.tap_lock, 0) == 0) {
                if (s_uspk.pcm_listener) s_uspk.pcm_listener(raw, frames, rate);
                os_mutex_post(&s_uspk.tap_lock);
            }
        }

        if (target_gain == 0 && cur_gain == 0 && (pa_on || s_uspk.playing)) {
            if (pa_on) {
                uspk_pa_set(false);
                pa_on = false;
            }
            s_uspk.playing = false;
            USPK_LOG("静音待机，功放关闭");
        }
        continue;
recover:
        if (!s_uspk.task_run) break;
        uspk_pa_set(false);
        pa_on = s_uspk.playing = false;
        ++s_uspk.errors;
        if (!recovering || (s_uspk.errors % 50u) == 0)
            USPK_LOG("DAC fault started=%d count=%u", dac_open, s_uspk.errors);
        if (dac_open) audio_dac_channel_close(&s_uspk.dac_ch);
        dac_open = false;
        recovering = prebuffering = true;
        last_signal_ms = cur_gain = 0;
        /* 由原线程重试，丢弃故障期间积压的旧音频，可随时响应 CLOSE。 */
        for (int i = 0; i < 10 && s_uspk.task_run; ++i) os_time_dly(1);
        spin_lock(&s_uspk_irq_lock);
        cbuf_init(&s_uspk.ring, s_uspk.ring_mem, sizeof(s_uspk.ring_mem));
        spin_unlock(&s_uspk_irq_lock);
    }

    if (pa_on) {
        uspk_pa_set(false);
        pa_on = false;
    }
    if (dac_open) {
        audio_dac_channel_close(&s_uspk.dac_ch);
    }
    s_uspk.playing = false;
    uspk_stats();
}

static void uspk_stop_locked(usb_dev usb_id)
{
    set_uac_speaker_rx_handler(usb_id, NULL, NULL);
    spin_lock(&s_uspk_irq_lock);
    s_uspk.active = false;
    spin_unlock(&s_uspk_irq_lock);

    if (s_uspk.task_run) {
        s_uspk.task_run = false;
        os_sem_post(&s_uspk.sem);
        thread_kill((int *)&s_uspk.task_pid, KILL_WAIT);
    }
    s_uspk.playing = false;
    uspk_pa_set(false);
}

static void uspk_start_locked(usb_dev usb_id, u32 sr, u8 ch, u8 bits)
{
    if (!sr) sr = 48000u;
    if (!ch) ch = 2;
    if (!bits) bits = 16;
    if (bits != 16 || sr != 48000 || ch > 2) {
        uspk_stop_locked(usb_id);
        USPK_LOG("unsupported format rate=%u bits=%u", sr, bits);
        return;
    }

    if (s_uspk.active && s_uspk.sample_rate == sr && s_uspk.channels == ch && s_uspk.bitwidth == bits) {
        set_uac_speaker_rx_handler(usb_id, NULL, uspk_usb_rx_cb);
        return;
    }

    uspk_stop_locked(usb_id);

    u16 lv = 0, rv = 0;
    uac_speaker_stream_get_volume(usb_id, &lv, &rv);
    u16 avg_vol = (u16)((lv + rv) / 2u);
    if (avg_vol > 100u) avg_vol = 100u;

    s_uspk.sample_rate = sr;
    s_uspk.channels = ch;
    s_uspk.bitwidth = bits;
    s_uspk.vol_percent = (u8)avg_vol;
    s_uspk.target_gain_q14 = uspk_vol_to_gain_q14(avg_vol);
    s_uspk.dac_bytes = s_uspk.errors = s_uspk.recoveries = 0;
    s_uspk.expand = s_uspk.shrink = 0;
    s_uspk.waiting = false;
    s_uspk.rx_packets = 0;
    s_uspk.rx_drops = 0;
    s_uspk.last_rx_ms = 0;

    cbuf_init(&s_uspk.ring, s_uspk.ring_mem, sizeof(s_uspk.ring_mem));
    os_sem_set(&s_uspk.sem, 0);

    s_uspk.task_run = true;
    if (thread_fork("uspk_play", 18, 3072, 0, (int *)&s_uspk.task_pid, uspk_play_task, NULL) != 0) {
        s_uspk.task_run = false;
        USPK_LOG("创建播放线程失败");
        return;
    }

    spin_lock(&s_uspk_irq_lock);
    s_uspk.active = true;
    spin_unlock(&s_uspk_irq_lock);
    set_uac_speaker_rx_handler(usb_id, NULL, uspk_usb_rx_cb);
    USPK_LOG("open rate=%u ch=%u bits=%u vol=%u%%", sr, ch, bits, avg_vol);
}

static int codex_uac_spk_event_handler(struct sys_event *e)
{
    if (e->from != DEVICE_EVENT_FROM_UAC || !s_uspk.ready) {
        return 0;
    }
    struct device_event *event = (struct device_event *)e->payload;
    usb_dev usb_id = (usb_dev)(int)event->arg;

    switch (event->event) {
    case USB_AUDIO_PLAY_OPEN:
    case USB_AUDIO_PLAY_RESTART: {
        u32 sr = (u32)(event->value & 0xFFFFFu);
        u8 bits = (u8)((event->value >> 20) & 0xFFu);
        u8 ch = (u8)((event->value >> 28) & 0x0Fu);
        if (os_mutex_pend(&s_uspk.lock, 0) == 0) {
            uspk_start_locked(usb_id, sr, ch, bits);
            os_mutex_post(&s_uspk.lock);
        }
        return 1;
    }
    case USB_AUDIO_PLAY_CLOSE:
        if (os_mutex_pend(&s_uspk.lock, 0) == 0) {
            uspk_stop_locked(usb_id);
            os_mutex_post(&s_uspk.lock);
        }
        return 1;
    case USB_AUDIO_SET_PLAY_VOL: {
        u16 lv = (u16)(event->value & 0xFFFFu);
        u16 rv = (u16)((event->value >> 16) & 0xFFFFu);
        u16 avg = (u16)((lv + rv) / 2u);
        if (avg > 100u) avg = 100u;
        s_uspk.vol_percent = (u8)avg;
        s_uspk.target_gain_q14 = uspk_vol_to_gain_q14(avg);
        USPK_LOG("vol=%u%% (L=%u R=%u)", avg, lv, rv);
        return 1;
    }
    default:
        break;
    }
    return 0;
}

SYS_EVENT_STATIC_HANDLER_REGISTER(codex_usb_spk_evt, 1) = {
    .event_type   = SYS_DEVICE_EVENT,
    .prob_handler = codex_uac_spk_event_handler,
    .post_handler = NULL,
};

bool codex_usb_spk_is_playing(void)
{
    return s_uspk.playing;
}

void codex_usb_spk_set_pcm_listener(codex_mic_pcm_cb_t cb)
{
    if (!s_uspk.ready || os_mutex_pend(&s_uspk.tap_lock, 0)) return;
    s_uspk.pcm_listener = cb;
    os_mutex_post(&s_uspk.tap_lock);
}

#else
bool codex_usb_spk_is_playing(void)
{
    return false;
}

void codex_usb_spk_set_pcm_listener(codex_mic_pcm_cb_t cb)
{
    (void)cb;
}
#endif
