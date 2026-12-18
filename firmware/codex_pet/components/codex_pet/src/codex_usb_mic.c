/* SPDX-License-Identifier: Apache-2.0
 * AC7922AF_DevKit 板载模拟麦克风 (PC10=MIC_BIAS, PC11=MIC1P, PC12=MIC1N 差分)
 * 直通 USB UAC1 麦克风 (MIC_CLASS)，免驱枚举为 Windows 标准麦克风，
 * 供微信输入法等电脑端语音助手直接使用设备自带麦克风收音。
 */

#include "app_config.h"

/* A USB microphone interface without its capture path enumerates but stays silent. */

#if TCFG_USB_SLAVE_AUDIO_ENABLE && TCFG_USB_SLAVE_AUDIO_MIC_ENABLE && TCFG_AUDIO_ADC_ENABLE

#include "system/includes.h"
#include "event/device_event.h"
#include "generic/circular_buf.h"
#include "audio_adc.h"
#include "audio_config.h"
#include "asm/audio_dma_malloc.h"
#include "asm/dcache.h"
#include "usb/device/usb_stack.h"
#include "usb/device/uac_audio.h"
#include "uac_stream.h"
#include "codex_link.h"
#include <string.h>

#define UMIC_LOG(fmt, ...)  printf("🎤[usb_mic] " fmt "\n", ##__VA_ARGS__)

#define UMIC_CHANNEL_MAP    AUDIO_ADC_MIC_1
#define UMIC_CHANNEL_INDEX  1
#define UMIC_GAIN           12
#define UMIC_IRQ_POINTS     256
#define UMIC_DMA_BUF_NUM    3
#define UMIC_RING_BYTES     (16 * 1024)

extern struct audio_adc_hdl adc_hdl;
extern const struct adc_platform_cfg adc_platform_cfg_table[AUDIO_ADC_MAX_NUM];

static struct {
    struct adc_mic_ch mic_ch;
    struct audio_adc_output_hdl output;
    s16 *dma_buf;
    u8 ring_mem[UMIC_RING_BYTES];
    cbuffer_t ring;
    u8 adc_seq;
    u8 adc_stride;
    u8 started;
    u32 sample_rate;
} s_umic;

static u32 s_umic_cb_cnt = 0;
static s16 s_umic_max_pk = 0;
static u32 s_umic_tx_cnt = 0;
static u32 s_umic_tx_underrun = 0;

/* libvad.a exports the WebRTC VAD interface. Analyse a copy of native-rate
 * mono PCM away from the ADC interrupt and the USB transmit path. */
typedef struct Fvad Fvad;
extern Fvad *fvad_new(void);
extern void fvad_free(Fvad *vad);
extern int fvad_set_mode(Fvad *vad, int mode);
extern int fvad_set_sample_rate(Fvad *vad, int rate);
extern int fvad_process(Fvad *vad, const int16_t *pcm, size_t samples);

enum {
    VAD_MAX_FRAME_SAMPLES = 480, /* 10 ms at 48 kHz */
    VAD_RING_FRAMES = 10,        /* 100 ms 缓冲，避免 MJPG/TF 卡抖动丢帧 */
    VAD_ATTACK_FRAMES = 3,       /* 连续 30 ms 人声才点亮，过滤瞬态敲击 */
    VAD_HOLD_FRAMES = 25,        /* 250 ms 释放挂起，避免字间短停顿导致光晕闪烁 */
};
static struct {
    Fvad *handle;
    cbuffer_t ring;
    s16 samples[VAD_RING_FRAMES * VAD_MAX_FRAME_SAMPLES];
    unsigned frame_samples;
    volatile bool running;
    volatile int pid;
} s_vad;

static void umic_vad_task(void *arg)
{
    (void)arg;
    s16 frame[VAD_MAX_FRAME_SAMPLES];
    unsigned bytes = s_vad.frame_samples * sizeof(frame[0]);
    unsigned voiced = 0;
    unsigned hold = 0;
    u32 last_frame = timer_get_ms();
    while (s_vad.running) {
        if (cbuf_get_data_len(&s_vad.ring) < bytes) {
            if (timer_get_ms() - last_frame > 150) {
                voiced = 0;
                hold = 0;
                codex_link_notify_voice_activity(false);
            }
            os_time_dly(1);
            continue;
        }
        if (cbuf_read(&s_vad.ring, frame, bytes) != bytes) continue;
        last_frame = timer_get_ms();
        int result = fvad_process(s_vad.handle, frame, s_vad.frame_samples);
        if (result == 1) {
            if (voiced < VAD_ATTACK_FRAMES) ++voiced;
            if (voiced >= VAD_ATTACK_FRAMES || hold > 0) {
                hold = VAD_HOLD_FRAMES;
            }
        } else {
            voiced = 0;
            if (hold > 0) --hold;
        }
        /* 连续人声触发点亮 + 释放挂起，避免说话字间停顿导致 Logo 红晕频繁熄灭重启。 */
        codex_link_notify_voice_activity(hold > 0);
    }
}

static void umic_vad_start(u32 rate)
{
    unsigned frame = rate / 100;
    if (!frame || frame > VAD_MAX_FRAME_SAMPLES) return;
    s_vad.handle = fvad_new();
    if (!s_vad.handle) return;
    if (fvad_set_sample_rate(s_vad.handle, rate) == 0 &&
        fvad_set_mode(s_vad.handle, 2) == 0) {
        cbuf_init(&s_vad.ring, s_vad.samples, sizeof(s_vad.samples));
        s_vad.frame_samples = frame;
        s_vad.running = true;
        if (thread_fork("umic_vad", 16, 2048, 0, (int *)&s_vad.pid, umic_vad_task, NULL) == 0)
            return;
        s_vad.running = false;
    }
    fvad_free(s_vad.handle);
    s_vad.handle = NULL;
    UMIC_LOG("人声检测未启动");
}

static void umic_vad_stop(void)
{
    if (s_vad.running) {
        s_vad.running = false;
        thread_kill(&s_vad.pid, KILL_WAIT);
        fvad_free(s_vad.handle);
        s_vad.handle = NULL;
    }
    codex_link_notify_voice_activity(false);
}

static void umic_adc_output(void *priv, s16 *data, int len)
{
    (void)priv;
    if (!s_umic.started || !data || len <= 0) {
        return;
    }
    int samples = len / (int)sizeof(s16);
    int stride = s_umic.adc_stride ? (int)s_umic.adc_stride : 1;
    int seq = s_umic.adc_seq;
    s16 mono[UMIC_IRQ_POINTS];

    /* ADC DMA 绕过 CPU D-Cache 直写内存，读前必须失效对应缓存行 */
    DcuInvalidRegion((u32 *)data, (u32)(len * stride));

    /* 开麦前 ~160ms 屏蔽隔直电容充电瞬态爆音 */
    if (s_umic_cb_cnt < 30) {
        s_umic_cb_cnt++;
        return;
    }

    for (int i = 0; i < samples; i++) {
        int v = data[i * stride + seq];
        if (v < 0) v = -v;
        if (v > 32767) v = 32767;
        if ((s16)v > s_umic_max_pk) s_umic_max_pk = (s16)v;
    }
    s_umic_cb_cnt++;

    while (samples > 0) {
        int n = samples > UMIC_IRQ_POINTS ? UMIC_IRQ_POINTS : samples;
        for (int i = 0; i < n; i++) {
            mono[i] = data[i * stride + seq];
        }
        u32 bytes = (u32)n * sizeof(s16);
        /* 仅消费者在 USB ISO 中断中推进读指针，满时丢弃最新样本避免并发破坏 ring 指针。 */
        if (cbuf_is_write_able(&s_umic.ring, bytes)) {
            cbuf_write(&s_umic.ring, mono, bytes);
        }
        if (s_vad.running && cbuf_is_write_able(&s_vad.ring, bytes))
            cbuf_write(&s_vad.ring, mono, bytes);
        data += n * stride;
        samples -= n;
    }
}

static int umic_usb_tx_cb(void *priv, void *buf, int len)
{
    (void)priv;
    if (!buf || len <= 0) {
        return 0;
    }
    s_umic_tx_cnt++;
    u32 avail = cbuf_get_data_len(&s_umic.ring);
    if (avail >= (u32)len) {
        return (int)cbuf_read(&s_umic.ring, buf, (u32)len);
    }
    s_umic_tx_underrun++;
    if (avail > 0) {
        cbuf_read(&s_umic.ring, buf, avail);
        memset((u8 *)buf + avail, 0, (u32)len - avail);
    } else {
        memset(buf, 0, (u32)len);
    }
    return len;
}

static void umic_stop(usb_dev usb_id)
{
    set_uac_mic_tx_handler(usb_id, NULL, NULL);
    if (!s_umic.started) {
        return;
    }
    s_umic.started = 0;
    audio_adc_del_output_handler(&adc_hdl, &s_umic.output);
    umic_vad_stop();
    /* audio_adc_mic_close 内部会自动调用 media_dma_free 释放 dma_buf，严禁重复释放 */
    audio_adc_mic_close(&s_umic.mic_ch);
    s_umic.dma_buf = NULL;
    codex_link_notify_usb_mic(false);
    UMIC_LOG("⏹️ 板载 USB 麦克风已关闭 (cb=%u max_pk=%d tx=%u underrun=%u)",
             (unsigned)s_umic_cb_cnt, (int)s_umic_max_pk,
             (unsigned)s_umic_tx_cnt, (unsigned)s_umic_tx_underrun);
}

static int umic_start(usb_dev usb_id, u32 sample_rate)
{
    struct mic_open_param mic_param = {0};
    int ret, stride, dma_len;

    if (sample_rate == 0) {
        sample_rate = 48000;
    }
    if (s_umic.started) {
        if (s_umic.sample_rate == sample_rate) {
            set_uac_mic_tx_handler(usb_id, NULL, umic_usb_tx_cb);
            return 0;
        }
        umic_stop(usb_id);
    }

    cbuf_init(&s_umic.ring, s_umic.ring_mem, sizeof(s_umic.ring_mem));

    if (adc_hdl.max_adc_num == 0) {
        /* 对齐 SDK audio_all_adc_file_init(): 按最大通道数注册 ADC0+ADC1，使 MIC1 落在正确的 seq=1 */
        for (int i = 0; i < AUDIO_ADC_MAX_NUM; i++) {
            audio_adc_add_ch(&adc_hdl, (u8)i);
        }
    }

    audio_adc_param_fill(&mic_param,
                         (struct adc_platform_cfg *)&adc_platform_cfg_table[UMIC_CHANNEL_INDEX]);
    ret = audio_adc_mic_open(&s_umic.mic_ch, UMIC_CHANNEL_MAP, &adc_hdl, &mic_param);
    if (ret) {
        UMIC_LOG("❌ 打开板载 MIC1 失败 ret=%d", ret);
        return ret;
    }

    audio_adc_mic_set_gain(&s_umic.mic_ch, UMIC_CHANNEL_MAP, UMIC_GAIN);
    audio_adc_mic_gain_boost(UMIC_CHANNEL_MAP, AUD_MIC_GB_6dB);
    audio_adc_mic_set_sample_rate(&s_umic.mic_ch, sample_rate);

    dma_len = UMIC_DMA_BUF_NUM * UMIC_IRQ_POINTS * (int)sizeof(s16) * AUDIO_ADC_MAX_NUM;
    s_umic.dma_buf = (s16 *)AUD_ADC_DMA_MALLOC((unsigned long)dma_len);
    if (!s_umic.dma_buf) {
        UMIC_LOG("❌ ADC DMA 申请失败 len=%d", dma_len);
        audio_adc_mic_close(&s_umic.mic_ch);
        return -ENOMEM;
    }
    memset(s_umic.dma_buf, 0, (size_t)dma_len);
    DcuFlushRegion((u32 *)s_umic.dma_buf, (u32)dma_len);

    ret = audio_adc_mic_set_buffs(&s_umic.mic_ch, s_umic.dma_buf,
                                  UMIC_IRQ_POINTS * (int)sizeof(s16), UMIC_DMA_BUF_NUM);
    if (ret) {
        UMIC_LOG("❌ 配置 ADC DMA 缓冲失败 ret=%d", ret);
        AUD_ADC_DMA_FREE(s_umic.dma_buf);
        s_umic.dma_buf = NULL;
        audio_adc_mic_close(&s_umic.mic_ch);
        return ret;
    }

    /* 先按当前已注册通道预设 stride/seq，避免启动瞬间首个中断读到 0 值。 */
    stride = adc_hdl.max_adc_num ? adc_hdl.max_adc_num : 1;
    s_umic.adc_stride = (u8)stride;
    s_umic.adc_seq = get_adc_seq(&adc_hdl, UMIC_CHANNEL_MAP);
    if (s_umic.adc_seq >= stride) {
        s_umic.adc_seq = 0;
    }

    s_umic.output.priv = &s_umic;
    s_umic.output.handler = umic_adc_output;
    audio_adc_add_output_handler(&adc_hdl, &s_umic.output);
    s_umic.sample_rate = sample_rate;
    s_umic_cb_cnt = 0;
    s_umic_max_pk = 0;
    s_umic_tx_cnt = 0;
    s_umic_tx_underrun = 0;
    umic_vad_start(sample_rate);
    s_umic.started = 1;

    ret = audio_adc_mic_start(&s_umic.mic_ch);
    if (ret) {
        UMIC_LOG("❌ 启动 MIC1 失败 ret=%d", ret);
        umic_stop(usb_id);
        return ret;
    }

    /* 重新查询 start 后的实际通道数与序号，避免只开单通道时 stride 错位 */
    stride = adc_hdl.max_adc_num ? adc_hdl.max_adc_num : 1;
    s_umic.adc_stride = (u8)stride;
    s_umic.adc_seq = get_adc_seq(&adc_hdl, UMIC_CHANNEL_MAP);
    if (s_umic.adc_seq >= stride) {
        s_umic.adc_seq = 0;
    }

    set_uac_mic_tx_handler(usb_id, NULL, umic_usb_tx_cb);
    codex_link_notify_usb_mic(true);
    UMIC_LOG("✅ 板载 USB 麦克风已开启 (PC10/PC11/PC12, %uHz, gain=%d, max_adc=%d, seq=%d, ADA_CON0=%x CON1=%x CON2=%x CON3=%x CON4=%x CON5=%x)",
             (unsigned)sample_rate, UMIC_GAIN, (int)adc_hdl.max_adc_num, (int)s_umic.adc_seq,
             JL_ADDA->ADA_CON0, JL_ADDA->ADA_CON1, JL_ADDA->ADA_CON2,
             JL_ADDA->ADA_CON3, JL_ADDA->ADA_CON4, JL_ADDA->ADA_CON5);
    return 0;
}

static int codex_uac_event_handler(struct sys_event *e)
{
    if (e->from != DEVICE_EVENT_FROM_UAC) {
        return 0;
    }
    struct device_event *event = (struct device_event *)e->payload;
    usb_dev usb_id = (usb_dev)(int)event->arg;
    u32 sr = (u32)(event->value & 0xFFFFF);

    switch (event->event) {
    case USB_AUDIO_MIC_OPEN:
    case USB_AUDIO_MIC_RESTART:
        umic_start(usb_id, sr);
        return 1;
    case USB_AUDIO_MIC_CLOSE:
        umic_stop(usb_id);
        return 1;
    default:
        break;
    }
    return 0;
}

SYS_EVENT_STATIC_HANDLER_REGISTER(codex_usb_mic_evt, 1) = {
    .event_type   = SYS_DEVICE_EVENT,
    .prob_handler = codex_uac_event_handler,
    .post_handler = NULL,
};

#endif
