/* SPDX-License-Identifier: Apache-2.0
 * AC7922AF DevKit (1280x452) 硬件综合产测与 Wi-Fi 热点扫描测试页 (hw-test 分支专用)
 * 功能：
 *   1. Wi-Fi 2.4GHz 热点实时扫描 (自动扫描 + 手动刷新，按 RSSI 信号强度从强到弱排序显示 SSID / 信道 / dBm)
 *   2. 屏幕纯色/彩条坏点全屏测试 (红/绿/蓝/白/黑/黄/青/品红循环) + 背光 PWM 10%~100% 实时滑条
 *   3. 功放与喇叭音频测试 (提示音播放 + 0%~100% 音量滑条)
 *   4. TF 卡挂载与目录读取检测、实时触摸坐标与画点测试、物理按键计数与系统运行状态
 */

#include "app_config.h"

#if defined(USE_LVGL_V9_UI_DEMO)

#include "lvgl.h"
#include "codex_sound.h"
#include "esp_timer.h"
#include "system/includes.h"
#include "wifi/wifi_connect.h"
#include "asm/crc16.h"
#include "asm/sfc_norflash_api.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void devkit_backlight_set_percent(uint8_t percent);
extern int storage_device_ready(void);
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

/* ==================== 2. 硬件测试 UI 界面 ==================== */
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

static void refresh_sd_status(void)
{
    if (!s_sd_status_lbl) return;
    if (!storage_device_ready()) {
        lv_obj_set_style_text_color(s_sd_status_lbl, lv_color_hex(0xEF4444), 0);
        lv_label_set_text(s_sd_status_lbl, "TF 卡: 未检测到存储设备");
        return;
    }
    extern const char *codex_sd_root_path(void);
    char font_path[96];
    snprintf(font_path, sizeof(font_path), "%schipmoe/font.otf", codex_sd_root_path());
    FILE *fp = fopen(font_path, "rb");
    if (fp) {
        fseek(fp, 0, SEEK_END);
        long sz = ftell(fp);
        fclose(fp);
        lv_obj_set_style_text_color(s_sd_status_lbl, lv_color_hex(0x10B981), 0);
        lv_label_set_text_fmt(s_sd_status_lbl, "TF 卡: 正常 (font.otf %u KB)", (unsigned)(sz / 1024));
    } else {
        lv_obj_set_style_text_color(s_sd_status_lbl, lv_color_hex(0x10B981), 0);
        lv_label_set_text(s_sd_status_lbl, "TF 卡: 已挂载 (sd0 正常)");
    }
}

static void sd_recheck_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    refresh_sd_status();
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

    /* ---- 卡片 2: 屏幕 / 背光 / 音频 ---- */
    lv_obj_t *c_io = make_card(grid, 390, 368, "2. 屏幕 / 背光 / 功放喇叭");

    make_btn(c_io, LV_PCT(100), 44, 0x0EA5E9, "全屏纯色/坏点测试", open_color_test_cb, NULL);

    /* 背光滑条 */
    lv_obj_t *bl_row = lv_obj_create(c_io);
    lv_obj_remove_style_all(bl_row);
    lv_obj_set_size(bl_row, LV_PCT(100), 30);
    lv_obj_set_flex_flow(bl_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bl_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *bl_t = lv_label_create(bl_row);
    lv_label_set_text(bl_t, "背光 PWM");
    lv_obj_set_style_text_color(bl_t, lv_color_hex(0xE2E8F0), 0);
    s_bl_val_lbl = lv_label_create(bl_row);
    lv_label_set_text_fmt(s_bl_val_lbl, "%d%%", (int)s_bl_pct);
    lv_obj_set_style_text_color(s_bl_val_lbl, lv_color_hex(0xFBBF24), 0);

    lv_obj_t *bl_sl = lv_slider_create(c_io);
    lv_obj_set_size(bl_sl, LV_PCT(100), 12);
    lv_slider_set_range(bl_sl, 10, 100);
    lv_slider_set_value(bl_sl, s_bl_pct, LV_ANIM_OFF);
    lv_obj_add_event_cb(bl_sl, bl_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* 音量滑条 */
    lv_obj_t *vol_row = lv_obj_create(c_io);
    lv_obj_remove_style_all(vol_row);
    lv_obj_set_size(vol_row, LV_PCT(100), 30);
    lv_obj_set_flex_flow(vol_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *vol_t = lv_label_create(vol_row);
    lv_label_set_text(vol_t, "喇叭音量");
    lv_obj_set_style_text_color(vol_t, lv_color_hex(0xE2E8F0), 0);
    s_vol_val_lbl = lv_label_create(vol_row);
    lv_label_set_text_fmt(s_vol_val_lbl, "%d%%", codex_sound_get_volume_percent());
    lv_obj_set_style_text_color(s_vol_val_lbl, lv_color_hex(0x34D399), 0);

    lv_obj_t *vol_sl = lv_slider_create(c_io);
    lv_obj_set_size(vol_sl, LV_PCT(100), 12);
    lv_slider_set_range(vol_sl, 0, 100);
    lv_slider_set_value(vol_sl, codex_sound_get_volume_percent(), LV_ANIM_OFF);
    lv_obj_add_event_cb(vol_sl, vol_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(vol_sl, vol_slider_cb, LV_EVENT_RELEASED, NULL);

    lv_obj_t *snd_row = lv_obj_create(c_io);
    lv_obj_remove_style_all(snd_row);
    lv_obj_set_size(snd_row, LV_PCT(100), 44);
    lv_obj_set_style_pad_column(snd_row, 10, 0);
    lv_obj_set_flex_flow(snd_row, LV_FLEX_FLOW_ROW);
    lv_obj_t *b1 = make_btn(snd_row, 0, 44, 0x059669, "提示音 1", play_tone1_cb, NULL);
    lv_obj_set_flex_grow(b1, 1);
    lv_obj_t *b2 = make_btn(snd_row, 0, 44, 0x7C3AED, "提示音 2", play_tone2_cb, NULL);
    lv_obj_set_flex_grow(b2, 1);

    /* ---- 卡片 3: TF 卡 / 触摸 / 按键 ---- */
    lv_obj_t *c_sys = make_card(grid, 392, 368, "3. TF 卡 / 触摸屏 / 按键");

    s_sd_status_lbl = lv_label_create(c_sys);
    lv_label_set_text(s_sd_status_lbl, "TF 卡: 检测中…");
    refresh_sd_status();

    lv_obj_t *sd_key_row = lv_obj_create(c_sys);
    lv_obj_remove_style_all(sd_key_row);
    lv_obj_set_size(sd_key_row, LV_PCT(100), 38);
    lv_obj_set_flex_flow(sd_key_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sd_key_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_key_lbl = lv_label_create(sd_key_row);
    lv_label_set_text(s_key_lbl, "物理按键: 0 次");
    lv_obj_set_style_text_color(s_key_lbl, lv_color_hex(0xE2E8F0), 0);

    make_btn(sd_key_row, 130, 36, 0x475569, "重测 TF 卡", sd_recheck_cb, NULL);

    s_touch_info_lbl = lv_label_create(c_sys);
    lv_label_set_text(s_touch_info_lbl, "触摸: 请在下方区域滑动");
    lv_obj_set_style_text_color(s_touch_info_lbl, lv_color_hex(0x38BDF8), 0);

    lv_obj_t *tpad = lv_obj_create(c_sys);
    lv_obj_set_size(tpad, LV_PCT(100), 156);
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
