/* SPDX-License-Identifier: Apache-2.0
 * AC7922AF DevKit (1280x452) 硬件综合产测与 Wi-Fi 热点扫描测试页 (hw-test 分支专用)
 * 功能：
 *   1. Wi-Fi 2.4GHz 热点实时扫描 (自动扫描 + 手动刷新，按 RSSI 信号强度从强到弱排序显示 SSID / 信道 / dBm)
 *   2. 屏幕纯色/彩条坏点全屏测试 (红/绿/蓝/白/黑/黄/青/品红循环) + 背光 PWM 10%~100% 实时滑条
 *   3. 喇叭提示音与音量测试、板载麦克风电平及实时频谱
 *   4. TF 卡重测与容量、运动传感器、触摸坐标、物理按键和运行状态
 */

#include "app_config.h"

#if defined(USE_LVGL_V9_UI_DEMO)

#include "lvgl.h"
#include "codex_link.h"
#include "codex_sound.h"
#include "esp_timer.h"
#include "system/includes.h"
#include "wifi/wifi_connect.h"
#include "asm/crc16.h"
#include "asm/sfc_norflash_api.h"
#include <stdlib.h>
#include <string.h>

extern void devkit_backlight_set_percent(uint8_t percent);
extern const lv_font_t *codex_font_small;
extern const lv_font_t *codex_font_big;

/* WL83 射频共享校准默认参数（供 wl_rf_common.a / user_cfg.c 读取） */
const struct wifi_calibration_param wifi_calibration_param = {
    .xosc_l = 0xb,
    .xosc_r = 0xb,
    .pa_trim_data = {1, 7, 4, 7, 11, 1, 7},
    .mcs_dgain = {
        43, 42, 42, 41,
        51, 50, 60, 51, 44, 44, 43, 38,
        50, 71, 52, 44, 44, 43, 38, 33,
    },
};

/* WL83 calls this hook before setting up the wireless network interface. */
int init_net_device_mac_addr(char *macaddr, char ap_mode)
{
    (void)ap_mode;
    const u8 *flash_uid = get_norflash_uuid(0);
    if (!flash_uid) return -1;

    u32 high = CRC32(flash_uid, 16);
    u16 low = CRC16(flash_uid, 16);
    u8 mac[6];
    memcpy(mac, &high, sizeof(high));
    memcpy(mac + sizeof(high), &low, sizeof(low));
    mac[0] = (mac[0] & 0xFC) | 0x02; /* locally administered, unicast */
    mac[5] &= 0xFE; /* WL83 reserves bit 0 for its P2P interface. */
    memcpy(macaddr, mac, sizeof(mac));
    return 0;
}

#if CONFIG_HW_TEST_MODE
#include "device/device.h"
#include "device/iic.h"
#include "fs/fs.h"

extern int codex_sd0_recheck(bool force_remount, u32 *cap_mb_out);
extern const char *codex_sd_root_path(void);

static const lv_font_t *hw_font_s(void)
{
#if LV_FONT_MONTSERRAT_20
    return codex_font_small ? codex_font_small : &lv_font_montserrat_20;
#else
    return codex_font_small ? codex_font_small : LV_FONT_DEFAULT;
#endif
}

static const lv_font_t *hw_font_b(void)
{
    return codex_font_big ? codex_font_big : hw_font_s();
}

/* ==================== 1. Wi-Fi 热点扫描模块 ==================== */
#define HW_WIFI_MAX_SHOW 16
#define HW_WIFI_SCAN_INTERVAL_US 8000000LL
#define HW_WIFI_SCAN_TIMEOUT_US 12000000LL
#define HW_WIFI_START_TIMEOUT_US 15000000LL

typedef struct {
    char ssid[34];
    int rssi;
    int ch;
} hw_ap_item_t;

/* The Wi-Fi callback publishes results under this mutex; LVGL owns the scan UI state. */
static OS_MUTEX s_wifi_mutex;
static bool s_wifi_mutex_ready;
static bool s_wifi_ready;
static bool s_wifi_start_failed;
static bool s_wifi_result_pending;
static hw_ap_item_t s_ap_list[HW_WIFI_MAX_SHOW];
static int s_ap_count;

typedef enum {
    HW_SCAN_IDLE,
    HW_SCAN_RUNNING,
    HW_SCAN_REJECTED,
    HW_SCAN_TIMED_OUT,
} hw_scan_state_t;

static hw_scan_state_t s_scan_state;
static int64_t s_wifi_start_deadline_us;
static int64_t s_next_scan_us;
static int64_t s_scan_deadline_us;

static void hw_wifi_collect_results(void)
{
    u32 cnt = 0;
    struct wifi_scan_ssid_info *info = wifi_get_scan_result(&cnt);
    int n = 0;
    hw_ap_item_t tmp[HW_WIFI_MAX_SHOW];
    if (info && cnt > 0) {
        for (u32 i = 0; i < cnt; ++i) {
            if (info[i].ssid_len == 0 || info[i].ssid[0] == '\0') {
                continue;
            }
            hw_ap_item_t item;
            size_t len = info[i].ssid_len;
            if (len >= sizeof(item.ssid)) len = sizeof(item.ssid) - 1;
            memcpy(item.ssid, info[i].ssid, len);
            item.ssid[len] = '\0';
            item.rssi = (int)(signed char)info[i].rssi;
            item.ch = (int)info[i].channel_number;

            /* 去重：同名 SSID 保留信号最强的一条 */
            int dup = -1;
            for (int j = 0; j < n; ++j) {
                if (strcmp(tmp[j].ssid, item.ssid) == 0) {
                    dup = j;
                    break;
                }
            }
            if (dup >= 0) {
                if (item.rssi > tmp[dup].rssi) {
                    tmp[dup] = item;
                }
            } else if (n < HW_WIFI_MAX_SHOW) {
                tmp[n++] = item;
            } else {
                /* 替换最弱项 */
                int min_idx = 0;
                for (int j = 1; j < n; ++j) {
                    if (tmp[j].rssi < tmp[min_idx].rssi) min_idx = j;
                }
                if (item.rssi > tmp[min_idx].rssi) {
                    tmp[min_idx] = item;
                }
            }
        }
        /* 按 RSSI 从强到弱排序 */
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                if (tmp[j].rssi > tmp[i].rssi) {
                    hw_ap_item_t swap = tmp[i];
                    tmp[i] = tmp[j];
                    tmp[j] = swap;
                }
            }
        }
    }
    wifi_clear_scan_result();
    free(info); /* wifi_get_scan_result returns a caller-owned snapshot. */

    os_mutex_pend(&s_wifi_mutex, 0);
    memcpy(s_ap_list, tmp, (size_t)n * sizeof(hw_ap_item_t));
    s_ap_count = n;
    s_wifi_result_pending = true;
    os_mutex_post(&s_wifi_mutex);

    printf("📶 [HW_TEST] Wi-Fi 扫描完成: 共 %d 个热点 (原始 %u 条)\n", n, (unsigned)cnt);
    for (int i = 0; i < n && i < 8; ++i) {
        printf("   [%d] %-24s  RSSI=%4d dBm  CH=%2d\n",
               i + 1, tmp[i].ssid, tmp[i].rssi, tmp[i].ch);
    }
}

static void hw_wifi_trigger_scan(int64_t now)
{
    printf("📶 [HW_TEST] 发起 Wi-Fi 扫描 (wifi_scan_req)...\n");
    int rc = wifi_scan_req();
    s_next_scan_us = now + HW_WIFI_SCAN_INTERVAL_US;
    if (rc != 0) {
        s_scan_state = HW_SCAN_REJECTED;
        printf("[HW_TEST] Wi-Fi 扫描请求未受理: rc=%d\n", rc);
        return;
    }
    s_scan_state = HW_SCAN_RUNNING;
    s_scan_deadline_us = now + HW_WIFI_SCAN_TIMEOUT_US;
}

static int hw_wifi_event_cb(void *network_ctx, enum WIFI_EVENT event)
{
    (void)network_ctx;
    switch (event) {
    case WIFI_EVENT_MODULE_INIT: {
        /* Use STA for scanning without reusing or storing provisioning credentials. */
        struct wifi_store_info mode = {.mode = STA_MODE, .ssid = {"_SCAN_ONLY_7922_"}};
        wifi_set_sta_connect_timeout(8);
        wifi_set_sta_connect_best_ssid(0);
        int rc = wifi_set_default_mode(&mode, 1, 0);
        printf("📶 [HW_TEST] WIFI_EVENT_MODULE_INIT: STA scan only, rc=%d\n", rc);
        break;
    }
    case WIFI_EVENT_MODULE_START:
        printf("📶 [HW_TEST] WIFI_EVENT_MODULE_START -> Wi-Fi 就绪\n");
        os_mutex_pend(&s_wifi_mutex, 0);
        s_wifi_ready = true;
        s_wifi_start_failed = false;
        os_mutex_post(&s_wifi_mutex);
        break;
    case WIFI_EVENT_MODULE_START_ERR:
    case WIFI_EVENT_MODULE_STOP:
        os_mutex_pend(&s_wifi_mutex, 0);
        s_wifi_ready = false;
        s_wifi_start_failed = true;
        s_wifi_result_pending = false;
        os_mutex_post(&s_wifi_mutex);
        break;
    case WIFI_EVENT_STA_SCAN_COMPLETED:
        hw_wifi_collect_results();
        break;
    default:
        break;
    }
    return 0;
}

static void hw_wifi_start_task(void *arg)
{
    (void)arg;
    os_time_dly(20);
    printf("📶 [HW_TEST] 启动 Wi-Fi 模块 (wifi_on)...\n");
    wifi_set_event_callback(hw_wifi_event_cb);
    int rc = wifi_on();
    if (rc != 0) {
        os_mutex_pend(&s_wifi_mutex, 0);
        s_wifi_start_failed = !s_wifi_ready;
        os_mutex_post(&s_wifi_mutex);
        printf("[HW_TEST] Wi-Fi 启动返回 rc=%d\n", rc);
    }
}

/* ==================== 2. 板载麦克风 ==================== */
enum {
    HW_MIC_FFT_SIZE = 256,
    HW_MIC_FFT_Q = 14,
    HW_MIC_FFT_ONE = 1 << HW_MIC_FFT_Q,
    HW_MIC_BANDS = 24,
    HW_MIC_SLOT_EMPTY = 2,
    HW_MIC_SILENCE_PEAK = 32,
    HW_MIC_MIN_DB = -60,
    HW_MIC_PEAK_HOLD_MS = 300,
    HW_MIC_DECAY_MS = 400,
    HW_MIC_NO_DATA_MS = 1500,
    HW_MIC_STATUS_MS = 150,
};

static const uint8_t s_mic_band_edges[HW_MIC_BANDS + 1] = {
    2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 16, 19,
    22, 26, 31, 37, 44, 52, 62, 73, 85, 97, 109, 121
};

/* PI32 lowers even __atomic_load_n to a library call that takes a global lock.
 * Use aligned SRAM words and hardware barriers for the single-producer handoff. */
#ifdef CONFIG_CPU_WL83
AT(.sram)
#endif
static struct {
    int16_t slots[2][HW_MIC_FFT_SIZE];
    uint32_t ready_slot;
    uint32_t callback_count;
    uint32_t sample_rate;
} s_mic_capture;

#ifdef CONFIG_CPU_WL83
AT(.sram)
#endif
static struct {
    unsigned write_slot, used, decim_count;
    int32_t decim_sum;
} s_mic_writer;

static int16_t s_mic_hann[HW_MIC_FFT_SIZE];
static int16_t s_mic_cos[HW_MIC_FFT_SIZE / 2], s_mic_neg_sin[HW_MIC_FFT_SIZE / 2];
static int32_t s_mic_re[HW_MIC_FFT_SIZE], s_mic_im[HW_MIC_FFT_SIZE];
static lv_obj_t *s_mic_status_lbl, *s_mic_spec;
static struct {
    uint8_t bar[HW_MIC_BANDS], cap[HW_MIC_BANDS], vu;
    uint32_t peak_tick[HW_MIC_BANDS];
    uint32_t callback_count, last_pcm_tick, status_tick;
    int dbfs;
    bool frame_received;
} s_mic_view = { .dbfs = HW_MIC_MIN_DB };

static inline uint32_t hw_mic_load(const volatile uint32_t *word, int order)
{
#ifdef CONFIG_CPU_WL83
    const uint32_t value = *word;
    if (order == __ATOMIC_ACQUIRE) __asm__ volatile("csync" ::: "memory");
    return value;
#else
    return __atomic_load_n(word, order);
#endif
}

static inline void hw_mic_store(volatile uint32_t *word, uint32_t value, int order)
{
#ifdef CONFIG_CPU_WL83
    if (order == __ATOMIC_RELEASE) __asm__ volatile("csync" ::: "memory");
    *word = value;
#else
    __atomic_store_n(word, value, order);
#endif
}

/* ADC DMA IRQ. The producer owns the write slot until publishing a full frame. */
static void hw_mic_pcm_cb(const int16_t *pcm, int samples, uint32_t sample_rate)
{
    if (!pcm || samples <= 0 || !sample_rate) return;

    if (sample_rate != hw_mic_load(&s_mic_capture.sample_rate, __ATOMIC_RELAXED)) {
        s_mic_writer.used = s_mic_writer.decim_count = 0;
        s_mic_writer.decim_sum = 0;
        hw_mic_store(&s_mic_capture.sample_rate, sample_rate, __ATOMIC_RELAXED);
    }
#ifdef CONFIG_CPU_WL83
    /* Only the serialized ADC callback writes the count. LVGL only loads it. */
    const uint32_t count = hw_mic_load(&s_mic_capture.callback_count, __ATOMIC_RELAXED);
    hw_mic_store(&s_mic_capture.callback_count, count + 1, __ATOMIC_RELEASE);
#else
    __atomic_fetch_add(&s_mic_capture.callback_count, 1, __ATOMIC_RELEASE);
#endif

    const int decim = sample_rate > 20000u ? (sample_rate + 8000u) / 16000u : 1;
    for (int i = 0; i < samples; ++i) {
        s_mic_writer.decim_sum += pcm[i];
        if (++s_mic_writer.decim_count != (unsigned)decim) continue;
        s_mic_capture.slots[s_mic_writer.write_slot][s_mic_writer.used++] = s_mic_writer.decim_sum / decim;
        s_mic_writer.decim_count = 0;
        s_mic_writer.decim_sum = 0;
        if (s_mic_writer.used != HW_MIC_FFT_SIZE) continue;

        s_mic_writer.used = 0;
        /* If LVGL is still holding the other slot, reuse this one for the next frame. */
        if (hw_mic_load(&s_mic_capture.ready_slot, __ATOMIC_ACQUIRE) == HW_MIC_SLOT_EMPTY) {
            hw_mic_store(&s_mic_capture.ready_slot, s_mic_writer.write_slot, __ATOMIC_RELEASE);
            s_mic_writer.write_slot ^= 1u;
        }
    }
}

/* Interpolate LVGL's integer-degree cosine while building the Q14 tables. */
static int32_t hw_mic_cos_q14(unsigned step, unsigned steps, int phase)
{
    const int angle = (int)(step * 360u / steps) + phase;
    const int frac = (int)(step * 360u % steps);
    const int32_t a = lv_trigo_cos(angle);
    const int32_t b = lv_trigo_cos(angle + 1);
    return (a + (b - a) * frac / (int)steps) / (LV_TRIGO_SIN_MAX / HW_MIC_FFT_ONE);
}

static void hw_mic_init_fft(void)
{
    for (unsigned i = 0; i < HW_MIC_FFT_SIZE; ++i)
        s_mic_hann[i] = (HW_MIC_FFT_ONE - hw_mic_cos_q14(i, HW_MIC_FFT_SIZE - 1, 0)) / 2;
    for (unsigned i = 0; i < HW_MIC_FFT_SIZE / 2; ++i) {
        s_mic_cos[i] = hw_mic_cos_q14(i, HW_MIC_FFT_SIZE, 0);
        s_mic_neg_sin[i] = hw_mic_cos_q14(i, HW_MIC_FFT_SIZE, 90);
    }
}

static void hw_mic_fft(void)
{
    /* The imaginary input is zero, so only the real input needs bit reversal. */
    for (unsigned i = 1, rev = 0; i < HW_MIC_FFT_SIZE; ++i) {
        unsigned bit = HW_MIC_FFT_SIZE / 2;
        for (; rev & bit; bit >>= 1) rev ^= bit;
        rev ^= bit;
        if (i < rev) {
            const int32_t tmp = s_mic_re[i];
            s_mic_re[i] = s_mic_re[rev];
            s_mic_re[rev] = tmp;
        }
    }

    /* Scale by 1/2 per stage to keep the fixed-point products in 32 bits. */
    for (unsigned width = 2; width <= HW_MIC_FFT_SIZE; width *= 2) {
        const unsigned half = width / 2, step = HW_MIC_FFT_SIZE / width;
        for (unsigned base = 0; base < HW_MIC_FFT_SIZE; base += width) {
            for (unsigned j = 0; j < half; ++j) {
                const unsigned lo = base + j, hi = lo + half, w = j * step;
                const int32_t re = (s_mic_re[hi] * s_mic_cos[w] - s_mic_im[hi] * s_mic_neg_sin[w]) >> HW_MIC_FFT_Q;
                const int32_t im = (s_mic_re[hi] * s_mic_neg_sin[w] + s_mic_im[hi] * s_mic_cos[w]) >> HW_MIC_FFT_Q;
                s_mic_re[hi] = (s_mic_re[lo] - re) >> 1;
                s_mic_im[hi] = (s_mic_im[lo] - im) >> 1;
                s_mic_re[lo] = (s_mic_re[lo] + re) >> 1;
                s_mic_im[lo] = (s_mic_im[lo] + im) >> 1;
            }
        }
    }
}

static int hw_mic_dbfs(unsigned peak)
{
    if (peak <= HW_MIC_SILENCE_PEAK) return HW_MIC_MIN_DB;

    /* Each octave is about 6 dB. Interpolate within the leading-bit interval. */
    peak = LV_MIN(peak, 32767u);
    const int exponent = 31 - __builtin_clz(peak);
    const unsigned base = 1u << exponent;
    const int fraction = (int)(((peak - base) * 6 + base / 2) / base);
    return LV_MAX(HW_MIC_MIN_DB, (exponent - 15) * 6 + fraction);
}

static int hw_mic_percent(int dbfs)
{
    return (dbfs - HW_MIC_MIN_DB) * 100 / -HW_MIC_MIN_DB;
}

static bool hw_mic_read_frame(uint8_t bands[HW_MIC_BANDS])
{
    const unsigned slot = hw_mic_load(&s_mic_capture.ready_slot, __ATOMIC_ACQUIRE);
    if (slot == HW_MIC_SLOT_EMPTY) return false;

    int32_t sum = 0;
    for (unsigned i = 0; i < HW_MIC_FFT_SIZE; ++i) {
        s_mic_re[i] = s_mic_capture.slots[slot][i];
        sum += s_mic_re[i];
    }
    hw_mic_store(&s_mic_capture.ready_slot, HW_MIC_SLOT_EMPTY, __ATOMIC_RELEASE);

    const int32_t mean = sum / HW_MIC_FFT_SIZE;
    unsigned peak = 0;
    for (unsigned i = 0; i < HW_MIC_FFT_SIZE; ++i) {
        const int32_t sample = s_mic_re[i] - mean;
        peak = LV_MAX(peak, (unsigned)abs(sample));
        s_mic_re[i] = (sample * s_mic_hann[i]) >> HW_MIC_FFT_Q;
    }
    s_mic_view.dbfs = hw_mic_dbfs(peak);
    memset(s_mic_im, 0, sizeof(s_mic_im));
    hw_mic_fft();

    for (unsigned band = 0; band < HW_MIC_BANDS; ++band) {
        unsigned magnitude = 0;
        for (unsigned bin = s_mic_band_edges[band]; bin < s_mic_band_edges[band + 1]; ++bin) {
            const unsigned re = (unsigned)abs(s_mic_re[bin]), im = (unsigned)abs(s_mic_im[bin]);
            magnitude = LV_MAX(magnitude, LV_MAX(re, im) + LV_MIN(re, im) * 3 / 8);
        }
        /* Undo the Hann coherent gain and the split between the two sides of the FFT. */
        bands[band] = (uint8_t)hw_mic_percent(hw_mic_dbfs(magnitude * 4));
    }
    return true;
}

static void hw_mic_rect(lv_layer_t *layer, int x, int y, int w, int h, uint32_t color)
{
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_hex(color);
    dsc.bg_opa = LV_OPA_COVER;
    const lv_area_t area = {x, y, x + w - 1, y + h - 1};
    lv_draw_rect(layer, &dsc, &area);
}

static uint32_t hw_mic_level_color(int level)
{
    if (level >= 92) return 0xF43F5E;
    if (level >= 72) return 0xFBBF24;
    return level >= 42 ? 0x22D3EE : 0x10B981;
}

static void hw_mic_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target_obj(e), &area);
    const int x = area.x1 + 8, y = area.y1 + 7;
    const int width = lv_area_get_width(&area) - 16;
    const int height = lv_area_get_height(&area) - 22;
    if (width < HW_MIC_BANDS * 4 || height < 3) return;

    const int bottom = y + height - 1;
    hw_mic_rect(layer, x, y + height / 3, width, 1, 0x1E293B);
    hw_mic_rect(layer, x, y + height * 2 / 3, width, 1, 0x1E293B);
    for (int i = 0; i < HW_MIC_BANDS; ++i) {
        const int left = width * i / HW_MIC_BANDS;
        const int w = width * (i + 1) / HW_MIC_BANDS - left - 3;
        const int bar = s_mic_view.bar[i], cap = s_mic_view.cap[i];
        if (bar) {
            const int h = LV_MAX(1, height * bar / 100);
            hw_mic_rect(layer, x + left + 1, bottom - h + 1, w, h, hw_mic_level_color(bar));
        }
        if (cap) {
            const int h = LV_MAX(3, height * cap / 100);
            hw_mic_rect(layer, x + left + 1, bottom - h + 1, w, 3, 0xF8FAFC);
        }
    }

    hw_mic_rect(layer, x, bottom + 5, width, 4, 0x1E293B);
    if (s_mic_view.vu) {
        hw_mic_rect(layer, x, bottom + 5, width * s_mic_view.vu / 100, 4,
                    hw_mic_level_color(s_mic_view.vu));
    }
}

static void hw_mic_update_status(uint32_t elapsed)
{
    int dbfs = s_mic_view.dbfs;
    uint32_t color = 0x38BDF8;
    if (elapsed > HW_MIC_NO_DATA_MS) {
        lv_label_set_text(s_mic_status_lbl, "未收到数据");
        color = 0xEF4444;
    } else if (!s_mic_view.frame_received) {
        lv_label_set_text(s_mic_status_lbl, "等待收音…");
    } else {
        const unsigned rate = hw_mic_load(&s_mic_capture.sample_rate, __ATOMIC_RELAXED);
        const char *state = dbfs == HW_MIC_MIN_DB ? "静音" : "正常";
        if (dbfs >= -2) {
            state = "过响";
            color = 0xF43F5E;
        } else if (dbfs >= -24) {
            state = "有声";
            color = 0x10B981;
        }
        if (rate % 1000u >= 100u)
            lv_label_set_text_fmt(s_mic_status_lbl, "%u.%ukHz %ddB %s", rate / 1000u, rate % 1000u / 100u, dbfs, state);
        else
            lv_label_set_text_fmt(s_mic_status_lbl, "%ukHz %ddB %s", rate / 1000u, dbfs, state);
    }
    lv_obj_set_style_text_color(s_mic_status_lbl, lv_color_hex(color), 0);
}

static int hw_mic_release(int current, int target)
{
    if (target >= current) return target;
    return current - LV_MAX(1, (current - target) / 4);
}

static void hw_mic_timer_cb(lv_timer_t *t)
{
    (void)t;
    const uint32_t now = lv_tick_get();
    const uint32_t count = hw_mic_load(&s_mic_capture.callback_count, __ATOMIC_ACQUIRE);
    if (count != s_mic_view.callback_count) {
        s_mic_view.callback_count = count;
        s_mic_view.last_pcm_tick = now;
    }
    const uint32_t elapsed = now - s_mic_view.last_pcm_tick;
    const bool stalled = elapsed > HW_MIC_DECAY_MS;
    uint8_t bands[HW_MIC_BANDS] = {0};
    const bool new_frame = hw_mic_read_frame(bands);
    if (new_frame && !s_mic_view.frame_received) {
        s_mic_view.frame_received = true;
        const unsigned rate = hw_mic_load(&s_mic_capture.sample_rate, __ATOMIC_RELAXED);
        printf("🎤 [HW_TEST] 麦克风收音就绪: %uHz\n", rate);
    }

    bool changed = false;
    for (unsigned i = 0; i < HW_MIC_BANDS; ++i) {
        const int bar = stalled ? 0 : hw_mic_release(s_mic_view.bar[i], bands[i]);
        int cap = s_mic_view.cap[i];
        if (stalled) {
            cap = 0;
        } else if (bar && bar >= cap) {
            cap = bar;
            s_mic_view.peak_tick[i] = now;
        } else if (now - s_mic_view.peak_tick[i] >= HW_MIC_PEAK_HOLD_MS) {
            cap = LV_MAX(bar, cap - 4);
        }
        changed |= bar != s_mic_view.bar[i] || cap != s_mic_view.cap[i];
        s_mic_view.bar[i] = (uint8_t)bar;
        s_mic_view.cap[i] = (uint8_t)cap;
    }

    const int target_vu = new_frame ? hw_mic_percent(s_mic_view.dbfs) : 0;
    const int vu = stalled ? 0 : hw_mic_release(s_mic_view.vu, target_vu);
    changed |= vu != s_mic_view.vu;
    s_mic_view.vu = (uint8_t)vu;
    if (stalled) s_mic_view.dbfs = HW_MIC_MIN_DB;
    if (changed) lv_obj_invalidate(s_mic_spec);

    if (now - s_mic_view.status_tick >= HW_MIC_STATUS_MS) {
        s_mic_view.status_tick = now;
        hw_mic_update_status(elapsed);
    }
}

/* ==================== 3. 运动传感器 ==================== */
typedef enum {
    HW_IMU_MSA321, HW_IMU_QMI8658, HW_IMU_SC7A20
} hw_imu_chip_t;

typedef struct {
    hw_imu_chip_t chip;
    const char *name;
    u8 addr, id_reg, id;
} hw_imu_candidate_t;

static const hw_imu_candidate_t s_imu_candidates[] = {
    {HW_IMU_MSA321,  "MSA321",  0x62, 0x01, 0x13},
    {HW_IMU_MSA321,  "MSA321",  0x26, 0x01, 0x13},
    {HW_IMU_QMI8658, "QMI8658", 0x6A, 0x00, 0x05},
    {HW_IMU_SC7A20,  "SC7A20",  0x18, 0x0F, 0x11},
    {HW_IMU_SC7A20,  "SC7A20",  0x19, 0x0F, 0x11},
};

typedef struct {
    bool probed, present, has_gyro;
    const char *chip_name;
    u8 addr;
    int ax_mg, ay_mg, az_mg, gx_dps, gy_dps, gz_dps;
    u32 samples, err_count;
} hw_imu_snapshot_t;

static OS_MUTEX s_imu_mutex;
static hw_imu_snapshot_t s_imu_snapshot;
static lv_obj_t *s_imu_status_lbl, *s_imu_box, *s_imu_bubble, *s_imu_val_lbl;
static int s_imu_dot_x, s_imu_dot_y;
static bool s_imu_dot_visible;

/* Only the known IMU addresses may receive a register pointer or data write. */
static bool hw_imu_reg_address_allowed(u8 addr)
{
    for (unsigned i = 0; i < sizeof(s_imu_candidates) / sizeof(s_imu_candidates[0]); ++i)
        if (s_imu_candidates[i].addr == addr) return true;
    return false;
}

static int hw_imu_select_register(void *bus, u8 addr, u8 reg)
{
    int ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_START_BIT, addr << 1);
    if (ret) return ret;
    delay(10);
    return dev_ioctl(bus, IOCTL_IIC_TX_BYTE, reg);
}

static int hw_imu_read(void *bus, u8 addr, u8 reg, u8 *data, unsigned count)
{
    if (!hw_imu_reg_address_allowed(addr)) return -1;
    dev_ioctl(bus, IOCTL_IIC_START, 0);
    int ret = hw_imu_select_register(bus, addr, reg);
    if (!ret) {
        delay(10);
        ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_START_BIT, (addr << 1) | 1);
    }
    if (!ret) {
        delay(10);
        for (unsigned i = 0; i < count; ++i) {
            const u32 cmd = i + 1 == count ? IOCTL_IIC_RX_BYTE_WITH_STOP_BIT : IOCTL_IIC_RX_BYTE_WITH_ACK;
            if ((ret = dev_ioctl(bus, cmd, (u32)(uintptr_t)&data[i])) != 0) {
                dev_ioctl(bus, IOCTL_IIC_TX_STOP_BIT, 0);
                break;
            }
        }
    }
    dev_ioctl(bus, IOCTL_IIC_STOP, 0);
    return ret;
}

static int hw_imu_write(void *bus, u8 addr, u8 reg, u8 value)
{
    if (!hw_imu_reg_address_allowed(addr)) return -1;
    dev_ioctl(bus, IOCTL_IIC_START, 0);
    int ret = hw_imu_select_register(bus, addr, reg);
    if (!ret) {
        delay(10);
        ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_STOP_BIT, value);
    }
    dev_ioctl(bus, IOCTL_IIC_STOP, 0);
    return ret;
}

static bool hw_imu_configure(void *bus, const hw_imu_candidate_t *sensor)
{
    const u8 addr = sensor->addr;
    if (sensor->chip == HW_IMU_MSA321) {
        if (hw_imu_write(bus, addr, 0x11, 0x1E) ||
            hw_imu_write(bus, addr, 0x10, 0x07) ||
            hw_imu_write(bus, addr, 0x0F, 0x02)) {
            return false;
        }
        u8 range = 0xFF, odr = 0xFF, pwr = 0xFF;
        if (hw_imu_read(bus, addr, 0x0F, &range, 1) ||
            hw_imu_read(bus, addr, 0x10, &odr, 1) ||
            hw_imu_read(bus, addr, 0x11, &pwr, 1)) {
            return false;
        }
        return (pwr & 0xC0) == 0x00 && (odr & 0x0F) == 0x07 && (range & 0x03) == 0x02;
    }
    if (sensor->chip == HW_IMU_SC7A20) {
        return !hw_imu_write(bus, addr, 0x23, 0x88) &&
               !hw_imu_write(bus, addr, 0x20, 0x57);
    }

    u8 ctrl1, ctrl7;
    if (hw_imu_read(bus, addr, 0x02, &ctrl1, 1) || hw_imu_read(bus, addr, 0x08, &ctrl7, 1))
        return false;
    /* Wake the serial interface, select little endian and enable address increment. */
    const u8 ctrl1_run = (ctrl1 & ~(BIT(0) | BIT(5))) | BIT(6);
    return (ctrl1 == ctrl1_run || !hw_imu_write(bus, addr, 0x02, ctrl1_run)) &&
           (!(ctrl7 & 0x03) || !hw_imu_write(bus, addr, 0x08, ctrl7 & ~0x03)) &&
           !hw_imu_write(bus, addr, 0x03, 0x25) &&
           !hw_imu_write(bus, addr, 0x04, 0x55) &&
           !hw_imu_write(bus, addr, 0x08, ctrl7 | 0x03);
}

static const hw_imu_candidate_t *hw_imu_probe(void *bus)
{
    for (unsigned i = 0; i < sizeof(s_imu_candidates) / sizeof(s_imu_candidates[0]); ++i) {
        const hw_imu_candidate_t *sensor = &s_imu_candidates[i];
        u8 id;
        if (!hw_imu_read(bus, sensor->addr, sensor->id_reg, &id, 1) && id == sensor->id &&
            hw_imu_configure(bus, sensor)) return sensor;
    }
    return NULL;
}

static void hw_imu_scan_read_addresses(void *bus)
{
    char found[(0x77 - 0x08 + 1) * 5 + 1] = {0};
    unsigned len = 0;
    for (unsigned addr = 0x08; addr <= 0x77; ++addr) {
        dev_ioctl(bus, IOCTL_IIC_START, 0);
        /* Only the read address byte goes on the wire, including at charger 0x6B. */
        const int ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_START_BIT, (addr << 1) | 1);
        if (ret == 0) dev_ioctl(bus, IOCTL_IIC_TX_STOP_BIT, 0);
        dev_ioctl(bus, IOCTL_IIC_STOP, 0);
        if (ret == 0) len += lv_snprintf(found + len, sizeof(found) - len, " 0x%02X", addr);
        os_time_dly(1);
    }
    printf("🧭 [HW_TEST] iic3 应答地址:%s\n", len ? found : " 无");
}

static int hw_imu_axis(const u8 *data)
{
    return (int16_t)(data[0] | (data[1] << 8));
}

static bool hw_imu_sample(void *bus, const hw_imu_candidate_t *sensor, hw_imu_snapshot_t *sample)
{
    const bool gyro = sensor->chip == HW_IMU_QMI8658;
    const u8 reg = gyro ? 0x35 : sensor->chip == HW_IMU_MSA321 ? 0x02 : (0x28 | 0x80);
    u8 data[12];
    if (hw_imu_read(bus, sensor->addr, reg, data, gyro ? sizeof(data) : 6)) return false;

    int mg[3];
    for (unsigned axis = 0; axis < 3; ++axis) {
        const int raw = hw_imu_axis(&data[axis * 2]);
        if (gyro) mg[axis] = raw * 1000 / 4096;
        else if (sensor->chip == HW_IMU_MSA321) mg[axis] = (raw >> 4) * 1000 / 256;
        else mg[axis] = raw >> 4;
    }
    /* Do not publish a blank frame or stale axes from a sleeping MSA321. */
    if (!(mg[0] || mg[1] || mg[2])) return false;
    if (sensor->chip == HW_IMU_MSA321 && sample->samples % 20u == 0) {
        u8 pwr;
        if (hw_imu_read(bus, sensor->addr, 0x11, &pwr, 1)) return false;
        if (pwr & 0xC0) {
            hw_imu_configure(bus, sensor);
            return false;
        }
    }
    sample->has_gyro = gyro;
    sample->ax_mg = mg[0];
    sample->ay_mg = mg[1];
    sample->az_mg = mg[2];
    if (gyro) {
        sample->gx_dps = hw_imu_axis(&data[6]) / 64;
        sample->gy_dps = hw_imu_axis(&data[8]) / 64;
        sample->gz_dps = hw_imu_axis(&data[10]) / 64;
    }
    return true;
}

static void hw_imu_task(void *arg)
{
    (void)arg;
    void *bus = NULL;
    const hw_imu_candidate_t *sensor = NULL;
    hw_imu_snapshot_t sample = {0};
    bool scanned = false;
    unsigned failures = 0;

    for (;;) {
        if (!bus) bus = dev_open("iic3", NULL);
        if (!sensor && bus) {
            sensor = hw_imu_probe(bus);
            if (sensor) {
                failures = 0;
                os_time_dly(8);
            } else if (!scanned) {
                hw_imu_scan_read_addresses(bus);
                scanned = true;
            }
        }

        if (sensor && hw_imu_sample(bus, sensor, &sample)) {
            failures = 0;
            sample.present = true;
            sample.chip_name = sensor->name;
            sample.addr = sensor->addr;
            sample.samples++;
            if (sample.samples == 1) {
                printf("🧭 [HW_TEST] 传感器就绪: %s (iic3 0x%02X) X=%d Y=%d Z=%d mg\n",
                       sample.chip_name, (unsigned)sample.addr, sample.ax_mg, sample.ay_mg, sample.az_mg);
            } else if (sample.samples == 20) {
                printf("🧭 [HW_TEST] 传感器持续采样中: %s #%u X=%d Y=%d Z=%d mg\n",
                       sample.chip_name, (unsigned)sample.samples, sample.ax_mg, sample.ay_mg, sample.az_mg);
            }
        } else if (sensor) {
            sample.present = false;
            sample.err_count++;
            if (++failures >= 3) sensor = NULL;
        }
        if (!sensor) sample.present = false;
        sample.probed = true;
        if (os_mutex_pend(&s_imu_mutex, 0) == 0) {
            s_imu_snapshot = sample;
            os_mutex_post(&s_imu_mutex);
        }
        os_time_dly(sensor ? 5 : 300);
    }
}

static const char *hw_imu_attitude(const hw_imu_snapshot_t *sample)
{
    const int x = abs(sample->ax_mg), y = abs(sample->ay_mg), z = abs(sample->az_mg);
    if (z >= x && z >= y) return sample->az_mg >= 0 ? "平放" : "倒置";
    if (x >= y) return sample->ax_mg >= 0 ? "右倾" : "左倾";
    return sample->ay_mg >= 0 ? "后倾" : "前倾";
}

static void hw_imu_bubble_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target_obj(e), &area);
    const int x = (area.x1 + area.x2 + 1) / 2, y = (area.y1 + area.y2 + 1) / 2;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = lv_color_hex(0x111C30);
    dsc.border_width = 1;
    dsc.border_color = lv_color_hex(0x334155);
    lv_draw_rect(layer, &dsc, &area);
    hw_mic_rect(layer, x - 20, y, 41, 1, 0x334155);
    hw_mic_rect(layer, x, y - 20, 1, 41, 0x334155);
    if (s_imu_dot_visible) {
        const lv_area_t dot = {x + s_imu_dot_x - 5, y + s_imu_dot_y - 5,
                               x + s_imu_dot_x + 4, y + s_imu_dot_y + 4};
        dsc.bg_color = lv_color_hex(0x22D3EE);
        dsc.border_width = 0;
        lv_draw_rect(layer, &dsc, &dot);
    }
}

static void hw_imu_refresh_ui(const hw_imu_snapshot_t *sample)
{
    if (!sample->probed) return;
    char status[48], values[96];
    if (!sample->present) {
        lv_snprintf(status, sizeof(status), "未检测到 (iic3)");
        lv_snprintf(values, sizeof(values), "iic3 未发现传感器\nMSA321/QMI8658/SC7A20");
    } else {
        lv_snprintf(status, sizeof(status), "%s 0x%02X 正常", sample->chip_name, (unsigned)sample->addr);
        if (sample->has_gyro) {
            lv_snprintf(values, sizeof(values), "A:%+4d %+4d %+4d\nG:%+4d %+4d %+4d",
                        sample->ax_mg, sample->ay_mg, sample->az_mg,
                        sample->gx_dps, sample->gy_dps, sample->gz_dps);
        } else {
            lv_snprintf(values, sizeof(values), "X:%+4d Y:%+4d Z:%+4d\n姿态: %s (#%u)",
                        sample->ax_mg, sample->ay_mg, sample->az_mg,
                        hw_imu_attitude(sample), (unsigned)sample->samples);
        }
    }
    if (strcmp(lv_label_get_text(s_imu_status_lbl), status)) {
        lv_label_set_text(s_imu_status_lbl, status);
        lv_obj_set_style_text_color(s_imu_status_lbl, lv_color_hex(sample->present ? 0x10B981 : 0xEF4444), 0);
    }
    if (strcmp(lv_label_get_text(s_imu_val_lbl), values)) lv_label_set_text(s_imu_val_lbl, values);

    /* Keep the dot inside the reticle even when both axes clip at once. */
    const int target_x = LV_CLAMP(-1000, sample->ax_mg, 1000) * 14 / 1000;
    const int target_y = LV_CLAMP(-1000, sample->ay_mg, 1000) * 14 / 1000;
    const int x = sample->present ? target_x + (s_imu_dot_x - target_x) / 2 : 0;
    const int y = sample->present ? target_y + (s_imu_dot_y - target_y) / 2 : 0;
    if (x != s_imu_dot_x || y != s_imu_dot_y || sample->present != s_imu_dot_visible) {
        s_imu_dot_x = x;
        s_imu_dot_y = y;
        s_imu_dot_visible = sample->present;
        lv_obj_invalidate(s_imu_bubble);
    }
}

static void hw_imu_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    static u32 s_imu_ui_last_samples = 0, s_imu_ui_updates = 0;
    if (os_mutex_pend(&s_imu_mutex, 2) != 0) return;
    const hw_imu_snapshot_t sample = s_imu_snapshot;
    os_mutex_post(&s_imu_mutex);
    hw_imu_refresh_ui(&sample);
    if (sample.present && sample.samples != s_imu_ui_last_samples) {
        s_imu_ui_last_samples = sample.samples;
        if (++s_imu_ui_updates == 10) {
            printf("🧭 [HW_TEST] 陀螺仪界面持续刷新: #%u (%s X=%d Y=%d Z=%d mg)\n",
                   (unsigned)sample.samples, sample.chip_name, sample.ax_mg, sample.ay_mg, sample.az_mg);
        }
    }
}

/* ==================== 4. 硬件测试 UI 界面 ==================== */
static lv_obj_t *s_hdr_uptime = NULL;
static lv_obj_t *s_wifi_badge = NULL;
static lv_obj_t *s_wifi_badge_lbl = NULL;
static lv_obj_t *s_wifi_list = NULL;
static lv_obj_t *s_bl_val_lbl = NULL;
static lv_obj_t *s_vol_val_lbl = NULL;
static lv_obj_t *s_sd_status_lbl = NULL;
static lv_obj_t *s_touch_info_lbl = NULL;
static lv_obj_t *s_touch_dot = NULL;
static lv_obj_t *s_key_lbl = NULL;
static unsigned s_sd_poll_ticks;

static lv_obj_t *s_color_overlay = NULL;
static lv_obj_t *s_color_hint = NULL;
static int s_color_step = 0;

static volatile uint32_t s_key_count = 0;
static uint32_t s_touch_count = 0;
static uint8_t s_bl_pct = 100;

void codex_hw_test_on_key_click(void)
{
    s_key_count++;
    printf("🔘 [HW_TEST] 物理按键按下 count=%u\n", (unsigned)s_key_count);
}

static void rebuild_wifi_list(const hw_ap_item_t *items, int count)
{
    lv_obj_clean(s_wifi_list);
    if (count == 0) {
        lv_obj_t *empty = lv_label_create(s_wifi_list);
        lv_label_set_text(empty, "暂未发现热点，请点下方重扫");
        lv_obj_set_style_text_color(empty, lv_color_hex(0x94A3B8), 0);
        return;
    }

    for (int i = 0; i < count; ++i) {
        lv_obj_t *row = lv_obj_create(s_wifi_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 30);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 6, 0);

        lv_obj_t *ssid_lbl = lv_label_create(row);
        lv_label_set_text(ssid_lbl, items[i].ssid);
        lv_obj_set_width(ssid_lbl, 0);
        lv_obj_set_flex_grow(ssid_lbl, 1);
        lv_label_set_long_mode(ssid_lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_color(ssid_lbl, lv_color_hex(0xF8FAFC), 0);

        lv_obj_t *rssi_lbl = lv_label_create(row);
        lv_label_set_text_fmt(rssi_lbl, "%ddBm C%d", items[i].rssi, items[i].ch);
        uint32_t col = (items[i].rssi >= -55) ? 0x34D399
                     : (items[i].rssi >= -72) ? 0xFBBF24 : 0xF87171;
        lv_obj_set_style_text_color(rssi_lbl, lv_color_hex(col), 0);
    }
}

static void refresh_wifi_ui(bool manual_scan)
{
    hw_ap_item_t items[HW_WIFI_MAX_SHOW];
    if (!s_wifi_mutex_ready) return;
    os_mutex_pend(&s_wifi_mutex, 0);
    bool ready = s_wifi_ready;
    bool start_failed = s_wifi_start_failed;
    bool result_pending = s_wifi_result_pending;
    int count = s_ap_count;
    if (result_pending) {
        memcpy(items, s_ap_list, (size_t)count * sizeof(items[0]));
        s_wifi_result_pending = false;
    }
    os_mutex_post(&s_wifi_mutex);

    int64_t now = esp_timer_get_time();
    if (result_pending && ready) {
        s_scan_state = HW_SCAN_IDLE;
        rebuild_wifi_list(items, count);
    }
    if (!ready) {
        s_scan_state = HW_SCAN_IDLE;
        s_next_scan_us = 0;
        if (start_failed || now >= s_wifi_start_deadline_us) {
            lv_obj_set_style_bg_color(s_wifi_badge, lv_color_hex(0xEF4444), 0);
            lv_label_set_text(s_wifi_badge_lbl, "Wi-Fi 启动未就绪");
        }
        return;
    }
    if (s_scan_state == HW_SCAN_RUNNING && now >= s_scan_deadline_us) {
        s_scan_state = HW_SCAN_TIMED_OUT;
        s_next_scan_us = now + HW_WIFI_SCAN_INTERVAL_US;
        printf("[HW_TEST] Wi-Fi 扫描超时，可重扫\n");
    }
    if (s_scan_state != HW_SCAN_RUNNING && (manual_scan || now >= s_next_scan_us)) {
        hw_wifi_trigger_scan(now);
    }

    switch (s_scan_state) {
    case HW_SCAN_RUNNING:
        lv_obj_set_style_bg_color(s_wifi_badge, lv_color_hex(0x0EA5E9), 0);
        lv_label_set_text(s_wifi_badge_lbl, "扫描热点中…");
        break;
    case HW_SCAN_REJECTED:
        lv_obj_set_style_bg_color(s_wifi_badge, lv_color_hex(0xEF4444), 0);
        lv_label_set_text(s_wifi_badge_lbl, "扫描请求未受理，可重扫");
        break;
    case HW_SCAN_TIMED_OUT:
        lv_obj_set_style_bg_color(s_wifi_badge, lv_color_hex(0xEF4444), 0);
        lv_label_set_text(s_wifi_badge_lbl, "扫描超时，可重扫");
        break;
    case HW_SCAN_IDLE:
        lv_obj_set_style_bg_color(s_wifi_badge,
                                  lv_color_hex(count > 0 ? 0x10B981 : 0xEF4444), 0);
        lv_label_set_text_fmt(s_wifi_badge_lbl, "已扫到 %d 个热点", count);
        break;
    }
}

static void wifi_rescan_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    refresh_wifi_ui(true);
    codex_sound_play(CODEX_SOUND_CONNECT);
}

static void refresh_sd_status(bool force_remount)
{
    u32 cap_mb = 0;
    const int ready = codex_sd0_recheck(force_remount, &cap_mb);
    const char *root = codex_sd_root_path();
    bool fs_readable = ready && fdir_exist(root);
    if (ready && !fs_readable) {
        struct vfscan *scan = fscan(root, "-t -sn -d", 1);
        if (scan) {
            fscan_release(scan);
            fs_readable = true;
        }
    }

    char status[64];
    if (!ready) lv_snprintf(status, sizeof(status), "TF 卡: 未检测到存储设备");
    else if (!fs_readable) lv_snprintf(status, sizeof(status), "TF 卡: 文件系统读取失败");
    else if (cap_mb) lv_snprintf(status, sizeof(status), "TF 卡: 正常 %u MB", (unsigned)cap_mb);
    else lv_snprintf(status, sizeof(status), "TF 卡: 已挂载 (sd0 正常)");

    const bool changed = strcmp(lv_label_get_text(s_sd_status_lbl), status) != 0;
    if (changed) {
        lv_label_set_text(s_sd_status_lbl, status);
        lv_obj_set_style_text_color(s_sd_status_lbl, lv_color_hex(fs_readable ? 0x10B981 : 0xEF4444), 0);
    }
    if (changed || force_remount)
        printf("💾 [HW_TEST] TF 卡检测(force=%d): ready=%d cap=%uMB root=%s\n",
               force_remount ? 1 : 0, ready, (unsigned)cap_mb, root);
    s_sd_poll_ticks = 0;
}

static void sd_recheck_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    refresh_sd_status(true);
    codex_sound_play(CODEX_SOUND_CONNECT);
}

static void bl_slider_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    lv_obj_t *sl = lv_event_get_target_obj(e);
    int v = (int)lv_slider_get_value(sl);
    if (v < 10) v = 10;
    if (v > 100) v = 100;
    s_bl_pct = (uint8_t)v;
    devkit_backlight_set_percent(s_bl_pct);
    if (s_bl_val_lbl) lv_label_set_text_fmt(s_bl_val_lbl, "%d%%", v);
}

static void vol_slider_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_RELEASED) return;
    lv_obj_t *sl = lv_event_get_target_obj(e);
    int v = (int)lv_slider_get_value(sl);
    codex_sound_set_volume_percent(v);
    if (s_vol_val_lbl) {
        if (v <= 0) lv_label_set_text(s_vol_val_lbl, "静音");
        else lv_label_set_text_fmt(s_vol_val_lbl, "%d%%", v);
    }
    if (code == LV_EVENT_RELEASED && v > 0) {
        codex_sound_play(CODEX_SOUND_CONNECT);
    }
}

static void play_tone1_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    codex_sound_play(CODEX_SOUND_CONNECT);
}

static void play_tone2_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    codex_sound_play(CODEX_SOUND_SUCCESS);
}

static void apply_color_step(void)
{
    if (!s_color_overlay) return;
    static const uint32_t k_colors[] = {
        0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF, 0x000000, 0xFFFF00, 0x00FFFF, 0xFF00FF
    };
    static const char *k_names[] = {
        "纯红 (点按切换)", "纯绿 (点按切换)", "纯蓝 (点按切换)",
        "纯白 (点按切换)", "纯黑 (点按切换)", "纯黄 (点按切换)",
        "纯青 (点按切换)", "纯品红 (点按退出)"
    };
    if (s_color_step >= (int)(sizeof(k_colors) / sizeof(k_colors[0]))) {
        lv_obj_add_flag(s_color_overlay, LV_OBJ_FLAG_HIDDEN);
        s_color_step = 0;
        return;
    }
    lv_obj_set_style_bg_color(s_color_overlay, lv_color_hex(k_colors[s_color_step]), 0);
    if (s_color_hint) {
        bool dark_bg = (s_color_step == 2 || s_color_step == 4);
        lv_obj_set_style_text_color(s_color_hint, lv_color_hex(dark_bg ? 0xFFFFFF : 0x111827), 0);
        lv_label_set_text(s_color_hint, k_names[s_color_step]);
    }
}

static void open_color_test_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    s_color_step = 0;
    apply_color_step();
    lv_obj_clear_flag(s_color_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_color_overlay);
}

static void color_overlay_click_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    s_color_step++;
    apply_color_step();
}

static void touch_pad_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    lv_obj_t *pad = lv_event_get_target_obj(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED) s_touch_count++;
    if (s_touch_info_lbl) {
        lv_label_set_text_fmt(s_touch_info_lbl, "触摸: X=%d Y=%d (次数 %u)",
                              (int)pt.x, (int)pt.y, (unsigned)s_touch_count);
    }
    if (s_touch_dot) {
        lv_area_t a;
        lv_obj_get_coords(pad, &a);
        int32_t max_x = lv_area_get_width(&a) - 14;
        int32_t max_y = lv_area_get_height(&a) - 14;
        int32_t lx = pt.x - a.x1 - 7;
        int32_t ly = pt.y - a.y1 - 7;
        if (lx < 0) lx = 0;
        if (ly < 0) ly = 0;
        if (max_x >= 0 && lx > max_x) lx = max_x;
        if (max_y >= 0 && ly > max_y) ly = max_y;
        lv_obj_set_pos(s_touch_dot, lx, ly);
        lv_obj_clear_flag(s_touch_dot, LV_OBJ_FLAG_HIDDEN);
    }
}

static void hw_status_timer_cb(lv_timer_t *t)
{
    (void)t;
    refresh_wifi_ui(false);
    /* Poll mounted cards too so the UI can notice removal before the next insertion. */
    if (++s_sd_poll_ticks >= 4) refresh_sd_status(false);
    if (s_hdr_uptime) {
        uint32_t sec = (uint32_t)(esp_timer_get_time() / 1000000ULL);
        lv_label_set_text_fmt(s_hdr_uptime, "运行 %02u:%02u",
                              (unsigned)(sec / 60), (unsigned)(sec % 60));
    }
    if (s_key_lbl) {
        lv_label_set_text_fmt(s_key_lbl, "物理按键: %u 次", (unsigned)s_key_count);
    }
}

static lv_obj_t *make_card(lv_obj_t *parent, int32_t w, int32_t h, const char *title)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x334155), 0);
    lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_set_style_pad_row(card, 10, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *tl = lv_label_create(card);
    lv_label_set_text(tl, title);
    lv_obj_set_style_text_font(tl, hw_font_s(), 0);
    lv_obj_set_style_text_color(tl, lv_color_hex(0x94A3B8), 0);
    return card;
}

static lv_obj_t *make_btn(lv_obj_t *parent, int32_t w, int32_t h,
                          uint32_t bg, const char *text, lv_event_cb_t cb,
                          lv_obj_t **lbl_out)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, hw_font_s(), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    return btn;
}

void codex_hw_test_ui_create(lv_display_t *disp)
{
    (void)disp;
    printf("🧪 [HW_TEST] AC7922AF 硬件产测与 Wi-Fi 热点扫描界面初始化\n");
    codex_sound_start();
    hw_mic_init_fft();
    hw_mic_store(&s_mic_capture.ready_slot, HW_MIC_SLOT_EMPTY, __ATOMIC_RELEASE);
    codex_usb_mic_set_ambient_listener(hw_mic_pcm_cb);
    devkit_backlight_set_percent(s_bl_pct);

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_font(scr, hw_font_s(), 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *content = lv_obj_create(scr);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(content, 16, 0);
    lv_obj_set_style_pad_ver(content, 12, 0);
    lv_obj_set_style_pad_row(content, 12, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    /* 顶栏 */
    lv_obj_t *hdr = lv_obj_create(content);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), 46);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *title = lv_label_create(hdr);
    lv_label_set_text(title, "AC7922AF 硬件产测 · Wi-Fi 热点扫描 (hw-test)");
    lv_obj_set_style_text_font(title, hw_font_s(), 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xF8FAFC), 0);

    s_hdr_uptime = lv_label_create(hdr);
    lv_label_set_text(s_hdr_uptime, "运行 00:00");
    lv_obj_set_style_text_color(s_hdr_uptime, lv_color_hex(0x38BDF8), 0);

    /* 主体三列卡片 */
    lv_obj_t *grid = lv_obj_create(content);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, LV_PCT(100), 370);
    lv_obj_set_style_pad_column(grid, 14, 0);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    /* ---- 卡片 1: Wi-Fi 2.4GHz 热点扫描列表 ---- */
    lv_obj_t *c_wifi = make_card(grid, 430, 368, "1. Wi-Fi 热点扫描 (按信号强度排序)");

    s_wifi_badge = lv_obj_create(c_wifi);
    lv_obj_set_size(s_wifi_badge, LV_SIZE_CONTENT, 32);
    lv_obj_set_style_radius(s_wifi_badge, 16, 0);
    lv_obj_set_style_bg_color(s_wifi_badge, lv_color_hex(0xF59E0B), 0);
    lv_obj_set_style_border_width(s_wifi_badge, 0, 0);
    lv_obj_set_style_pad_hor(s_wifi_badge, 12, 0);
    lv_obj_set_style_pad_ver(s_wifi_badge, 0, 0);
    lv_obj_clear_flag(s_wifi_badge, LV_OBJ_FLAG_SCROLLABLE);
    s_wifi_badge_lbl = lv_label_create(s_wifi_badge);
    lv_label_set_text(s_wifi_badge_lbl, "Wi-Fi 初始化中…");
    lv_obj_set_style_text_color(s_wifi_badge_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(s_wifi_badge_lbl);

    s_wifi_list = lv_obj_create(c_wifi);
    lv_obj_set_size(s_wifi_list, LV_PCT(100), 0);
    lv_obj_set_flex_grow(s_wifi_list, 1);
    lv_obj_set_style_radius(s_wifi_list, 10, 0);
    lv_obj_set_style_bg_color(s_wifi_list, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_border_width(s_wifi_list, 1, 0);
    lv_obj_set_style_border_color(s_wifi_list, lv_color_hex(0x334155), 0);
    lv_obj_set_style_pad_hor(s_wifi_list, 10, 0);
    lv_obj_set_style_pad_ver(s_wifi_list, 6, 0);
    lv_obj_set_style_pad_row(s_wifi_list, 2, 0);
    lv_obj_set_flex_flow(s_wifi_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_wifi_list, LV_DIR_VER);

    make_btn(c_wifi, LV_PCT(100), 42, 0x2563EB, "立即重新扫描 Wi-Fi", wifi_rescan_cb, NULL);

    /* ---- 卡片 2: 屏幕 / 喇叭 / 麦克风 ---- */
    lv_obj_t *c_io = make_card(grid, 390, 368, "2. 屏幕 / 喇叭 / 麦克风");
    lv_obj_set_style_pad_all(c_io, 12, 0);
    lv_obj_set_style_pad_row(c_io, 6, 0);

    make_btn(c_io, LV_PCT(100), 36, 0x0EA5E9, "全屏纯色/坏点测试", open_color_test_cb, NULL);

    /* 背光滑条 */
    lv_obj_t *bl_row = lv_obj_create(c_io);
    lv_obj_remove_style_all(bl_row);
    lv_obj_set_size(bl_row, LV_PCT(100), 24);
    lv_obj_set_flex_flow(bl_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bl_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *bl_t = lv_label_create(bl_row);
    lv_label_set_text(bl_t, "背光 PWM");
    lv_obj_set_style_text_color(bl_t, lv_color_hex(0xE2E8F0), 0);
    s_bl_val_lbl = lv_label_create(bl_row);
    lv_label_set_text_fmt(s_bl_val_lbl, "%d%%", (int)s_bl_pct);
    lv_obj_set_style_text_color(s_bl_val_lbl, lv_color_hex(0xFBBF24), 0);

    lv_obj_t *bl_sl = lv_slider_create(c_io);
    lv_obj_set_size(bl_sl, LV_PCT(100), 10);
    lv_obj_set_style_pad_all(bl_sl, 3, LV_PART_KNOB);
    lv_obj_set_ext_click_area(bl_sl, 6);
    lv_slider_set_range(bl_sl, 10, 100);
    lv_slider_set_value(bl_sl, s_bl_pct, LV_ANIM_OFF);
    lv_obj_add_event_cb(bl_sl, bl_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* 音量滑条 */
    lv_obj_t *vol_row = lv_obj_create(c_io);
    lv_obj_remove_style_all(vol_row);
    lv_obj_set_size(vol_row, LV_PCT(100), 24);
    lv_obj_set_flex_flow(vol_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *vol_t = lv_label_create(vol_row);
    lv_label_set_text(vol_t, "喇叭音量");
    lv_obj_set_style_text_color(vol_t, lv_color_hex(0xE2E8F0), 0);
    s_vol_val_lbl = lv_label_create(vol_row);
    lv_label_set_text_fmt(s_vol_val_lbl, "%d%%", codex_sound_get_volume_percent());
    lv_obj_set_style_text_color(s_vol_val_lbl, lv_color_hex(0x34D399), 0);

    lv_obj_t *vol_sl = lv_slider_create(c_io);
    lv_obj_set_size(vol_sl, LV_PCT(100), 10);
    lv_obj_set_style_pad_all(vol_sl, 3, LV_PART_KNOB);
    lv_obj_set_ext_click_area(vol_sl, 6);
    lv_slider_set_range(vol_sl, 0, 100);
    lv_slider_set_value(vol_sl, codex_sound_get_volume_percent(), LV_ANIM_OFF);
    lv_obj_add_event_cb(vol_sl, vol_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(vol_sl, vol_slider_cb, LV_EVENT_RELEASED, NULL);

    lv_obj_t *snd_row = lv_obj_create(c_io);
    lv_obj_remove_style_all(snd_row);
    lv_obj_set_size(snd_row, LV_PCT(100), 36);
    lv_obj_set_style_pad_column(snd_row, 10, 0);
    lv_obj_set_flex_flow(snd_row, LV_FLEX_FLOW_ROW);
    lv_obj_t *b1 = make_btn(snd_row, 0, 36, 0x059669, "提示音 1", play_tone1_cb, NULL);
    lv_obj_set_flex_grow(b1, 1);
    lv_obj_t *b2 = make_btn(snd_row, 0, 36, 0x7C3AED, "提示音 2", play_tone2_cb, NULL);
    lv_obj_set_flex_grow(b2, 1);

    lv_obj_t *mic_row = lv_obj_create(c_io);
    lv_obj_remove_style_all(mic_row);
    lv_obj_set_size(mic_row, LV_PCT(100), 24);
    lv_obj_set_flex_flow(mic_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mic_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *mic_title = lv_label_create(mic_row);
    lv_label_set_text(mic_title, "麦克风");
    lv_obj_set_style_text_color(mic_title, lv_color_hex(0xE2E8F0), 0);
    s_mic_status_lbl = lv_label_create(mic_row);
    lv_label_set_text(s_mic_status_lbl, "等待收音…");
    lv_obj_set_style_text_color(s_mic_status_lbl, lv_color_hex(0x38BDF8), 0);

    s_mic_spec = lv_obj_create(c_io);
    lv_obj_set_size(s_mic_spec, LV_PCT(100), 0);
    lv_obj_set_flex_grow(s_mic_spec, 1);
    lv_obj_set_style_radius(s_mic_spec, 10, 0);
    lv_obj_set_style_bg_color(s_mic_spec, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_mic_spec, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_mic_spec, 1, 0);
    lv_obj_set_style_border_color(s_mic_spec, lv_color_hex(0x334155), 0);
    lv_obj_clear_flag(s_mic_spec, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_mic_spec, hw_mic_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    /* ---- 卡片 3: TF 卡 / 陀螺仪 / 触摸 ---- */
    lv_obj_t *c_sys = make_card(grid, 392, 368, "3. TF 卡 / 陀螺仪 / 触摸");
    lv_obj_set_style_pad_all(c_sys, 12, 0);
    lv_obj_set_style_pad_row(c_sys, 6, 0);

    s_sd_status_lbl = lv_label_create(c_sys);
    lv_obj_set_height(s_sd_status_lbl, 24);
    lv_label_set_text(s_sd_status_lbl, "TF 卡: 检测中…");
    refresh_sd_status(false);

    lv_obj_t *sd_key_row = lv_obj_create(c_sys);
    lv_obj_remove_style_all(sd_key_row);
    lv_obj_set_size(sd_key_row, LV_PCT(100), 34);
    lv_obj_set_flex_flow(sd_key_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sd_key_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_key_lbl = lv_label_create(sd_key_row);
    lv_label_set_text(s_key_lbl, "物理按键: 0 次");
    lv_obj_set_style_text_color(s_key_lbl, lv_color_hex(0xE2E8F0), 0);

    make_btn(sd_key_row, 120, 34, 0x475569, "重测 TF 卡", sd_recheck_cb, NULL);

    lv_obj_t *imu_row = lv_obj_create(c_sys);
    lv_obj_remove_style_all(imu_row);
    lv_obj_set_size(imu_row, LV_PCT(100), 24);
    lv_obj_set_flex_flow(imu_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(imu_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *imu_title = lv_label_create(imu_row);
    lv_label_set_text(imu_title, "陀螺仪");
    lv_obj_set_style_text_color(imu_title, lv_color_hex(0xE2E8F0), 0);
    s_imu_status_lbl = lv_label_create(imu_row);
    lv_label_set_text(s_imu_status_lbl, "探测中…");
    lv_obj_set_style_text_color(s_imu_status_lbl, lv_color_hex(0xF59E0B), 0);

    s_imu_box = lv_obj_create(c_sys);
    lv_obj_set_size(s_imu_box, LV_PCT(100), 58);
    lv_obj_set_style_radius(s_imu_box, 10, 0);
    lv_obj_set_style_bg_color(s_imu_box, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_imu_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_imu_box, 1, 0);
    lv_obj_set_style_border_color(s_imu_box, lv_color_hex(0x334155), 0);
    lv_obj_set_style_pad_hor(s_imu_box, 8, 0);
    lv_obj_set_style_pad_ver(s_imu_box, 4, 0);
    lv_obj_set_style_pad_column(s_imu_box, 8, 0);
    lv_obj_set_flex_flow(s_imu_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_imu_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(s_imu_box, LV_OBJ_FLAG_SCROLLABLE);

    s_imu_bubble = lv_obj_create(s_imu_box);
    lv_obj_remove_style_all(s_imu_bubble);
    lv_obj_set_size(s_imu_bubble, 50, 50);
    lv_obj_clear_flag(s_imu_bubble, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_imu_bubble, hw_imu_bubble_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    lv_obj_t *imu_values = lv_obj_create(s_imu_box);
    lv_obj_remove_style_all(imu_values);
    lv_obj_set_height(imu_values, 50);
    lv_obj_set_flex_grow(imu_values, 1);
    lv_obj_set_flex_flow(imu_values, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(imu_values, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(imu_values, LV_OBJ_FLAG_SCROLLABLE);
    s_imu_val_lbl = lv_label_create(imu_values);
    lv_obj_set_width(s_imu_val_lbl, LV_PCT(100));
    lv_obj_set_style_text_line_space(s_imu_val_lbl, -2, 0);
    lv_obj_set_style_text_color(s_imu_val_lbl, lv_color_hex(0xE2E8F0), 0);
    lv_label_set_long_mode(s_imu_val_lbl, LV_LABEL_LONG_CLIP);
    lv_label_set_text(s_imu_val_lbl, "iic3 探测中…");

    s_touch_info_lbl = lv_label_create(c_sys);
    lv_obj_set_height(s_touch_info_lbl, 24);
    lv_label_set_text(s_touch_info_lbl, "触摸: 请在下方区域滑动");
    lv_obj_set_style_text_color(s_touch_info_lbl, lv_color_hex(0x38BDF8), 0);

    lv_obj_t *tpad = lv_obj_create(c_sys);
    lv_obj_set_size(tpad, LV_PCT(100), 0);
    lv_obj_set_flex_grow(tpad, 1);
    lv_obj_set_style_radius(tpad, 12, 0);
    lv_obj_set_style_bg_color(tpad, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_border_width(tpad, 1, 0);
    lv_obj_set_style_border_color(tpad, lv_color_hex(0x475569), 0);
    lv_obj_set_style_pad_all(tpad, 0, 0);
    lv_obj_clear_flag(tpad, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tpad, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(tpad, touch_pad_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(tpad, touch_pad_cb, LV_EVENT_PRESSING, NULL);

    s_touch_dot = lv_obj_create(tpad);
    lv_obj_set_size(s_touch_dot, 14, 14);
    lv_obj_set_style_radius(s_touch_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_touch_dot, lv_color_hex(0xF43F5E), 0);
    lv_obj_set_style_border_width(s_touch_dot, 0, 0);
    lv_obj_add_flag(s_touch_dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_touch_dot, LV_OBJ_FLAG_CLICKABLE);

    /* 全屏纯色坏点测试遮罩 */
    s_color_overlay = lv_obj_create(scr);
    lv_obj_remove_style_all(s_color_overlay);
    lv_obj_add_flag(s_color_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_color_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_color_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_color_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_color_overlay, 0, 0);
    lv_obj_set_style_radius(s_color_overlay, 0, 0);
    lv_obj_set_style_border_width(s_color_overlay, 0, 0);
    lv_obj_set_style_bg_opa(s_color_overlay, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_color_overlay, color_overlay_click_cb, LV_EVENT_CLICKED, NULL);

    s_color_hint = lv_label_create(s_color_overlay);
    lv_obj_set_style_text_font(s_color_hint, hw_font_b(), 0);
    lv_obj_center(s_color_hint);

    lv_screen_load(scr);
    lv_timer_create(hw_status_timer_cb, 500, NULL);
    s_mic_view.last_pcm_tick = s_mic_view.status_tick = lv_tick_get();
    lv_timer_create(hw_mic_timer_cb, 33, NULL);

    if (os_mutex_create(&s_imu_mutex) == 0 &&
        thread_fork("hw_imu", 14, 2048, 0, NULL, hw_imu_task, NULL) == OS_NO_ERR) {
        lv_timer_create(hw_imu_timer_cb, 50, NULL);
    } else {
        lv_label_set_text(s_imu_status_lbl, "探测启动失败");
        lv_obj_set_style_text_color(s_imu_status_lbl, lv_color_hex(0xEF4444), 0);
        lv_label_set_text(s_imu_val_lbl, "iic3 任务不可用");
        printf("[HW_TEST] iic3 探测任务启动失败\n");
    }

    /* 后台启动 Wi-Fi，扫描请求由 LVGL 定时器或重扫按钮发起。 */
    s_wifi_start_deadline_us = esp_timer_get_time() + HW_WIFI_START_TIMEOUT_US;
    s_wifi_mutex_ready = os_mutex_create(&s_wifi_mutex) == 0;
    if (!s_wifi_mutex_ready) {
        lv_obj_set_style_bg_color(s_wifi_badge, lv_color_hex(0xEF4444), 0);
        lv_label_set_text(s_wifi_badge_lbl, "Wi-Fi 初始化失败");
        printf("[HW_TEST] Wi-Fi 互斥锁初始化失败\n");
    } else if (thread_fork("hw_wifi_init", 15, 2048, 0, NULL, hw_wifi_start_task, NULL) != OS_NO_ERR) {
        s_wifi_start_failed = true;
        printf("[HW_TEST] Wi-Fi 启动任务创建失败\n");
    }
}

#endif
#endif
