/* SPDX-License-Identifier: Apache-2.0 */

#include "codex_link.h"

#include <stdbool.h>
#include <stdlib.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "codex_bubble.h"
#include "codex_feed.h"
#include "codex_pet.h"
#include "codex_gpt_mjpg.h"
#include "codex_pet_storage.h"
#include "codex_quota_bar.h"
#include "codex_sound.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "system/includes.h"
#include "system/spinlock.h"
#include "os/os_api.h"
#include "event/device_event.h"
#include "usb/device/cdc.h"
#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
#include "usb/device/hid.h"
#endif
#include "asm/cpu.h"
#include "app_config.h"   /* 板级 USB 配置: CDC 最大包长等 */

/* 所有 UI 操作与 lv_timer_handler 使用同一把 LVGL 锁。 */
#define lvgl_port_lock(timeout) lv_lock()
#define lvgl_port_unlock() lv_unlock()

__attribute__((weak)) void codex_demo_stop(void) {}

static const char *TAG = "codex_link";

/* 平台层 (codex_link_jieli.inc) 提供, 在文件末尾包含。 */
static void send_hello(void);

#define LINE_BUF_SIZE 32768
#define CODEX_LINK_PROTOCOL_VERSION 5
/* 随 hello 上报的固件版本; README、firmware/版本说明.md 与 tools/check-device.py 须同步。 */
#define CODEX_LINK_FW_VERSION "jl-codex-5.14"
#define CODEX_AVATAR_PROTOCOL_VERSION 2
#define TX_LINE_MAX_LEN 1024  // 允许跨 CDC FIFO 分段发送完整状态 JSON
#define CONTROL_LINE_MAX_LEN 192  // 短控制行 (control_request/set_dictation/version_mismatch)
#define TX_QUEUE_DEPTH 8

/* 反向 TX 队列项: 一行 JSON 字符串 (含末尾 '\n'). 不超过 TX_LINE_MAX_LEN. */
typedef struct {
    char line[TX_LINE_MAX_LEN];
    size_t len;
} tx_item_t;

static codex_link_ui_t s_ui = {0};
static int s_rx_task_handle;
static bool s_started;
static OS_SEM s_rx_wakeup;
static OS_MUTEX s_tx_mutex;
static tx_item_t s_tx_items[TX_QUEUE_DEPTH];
static unsigned s_tx_head, s_tx_count;
static const usb_dev s_usb_id = 1;
static tx_item_t s_pending_tx;
static size_t s_pending_tx_offset;
static volatile unsigned s_session_epoch;
static volatile bool s_host_online;
static unsigned s_rx_epoch;
/* CDC 接收诊断: 自启动累计, 主机按前后差值核对实际从 USB 读到的字节与包。
 * 只在 rx 任务内更新和读取 (send_diag 由 handle_line 在同一任务调用)。 */
#define RX_STATS_RECENT 6
typedef struct {
    uint32_t bytes;
    uint32_t packets;
    uint32_t full;
    uint32_t short_pkts;
    uint32_t max_len;
    uint32_t budget_hits;
    uint32_t recent_at[RX_STATS_RECENT];
    uint16_t recent_len[RX_STATS_RECENT];
    uint8_t recent_next;
} rx_stats_t;
static rx_stats_t s_rx_stats;
static int64_t s_last_rx_us;
#define AVATAR_RX_TIMEOUT_US (30LL * 1000 * 1000)
/* 每次上电随机, 随 hello 发给上位机: 区分真重启与仅重新打开串口。 */
static uint32_t s_boot_id;
/* 当前会话推理强度 id (来自 session_status / effort_set), 供循环切换定位。 */
static char s_current_effort[16];
static char s_current_model[96];
static unsigned s_current_session_epoch;
/* 上位机已确认写入 config.toml 的强度; 与当前 turn 不同时标签显示 "高→中"。 */
static bool s_effort_pending;
static int64_t s_effort_pending_at_us;
/* 倍速(service_tier=priority)状态与切换待定。 */
static bool s_fast;
static bool s_fast_pending;
static int64_t s_fast_pending_at_us;
static bool s_session_fast;
static bool s_session_fast_known;
/* 底部控制只采用 Desktop 回读；上下文令牌和编号用于拒绝迟到应答。 */
static char s_control_context[33];
static char s_request_context[33];
static char s_control_effort[32];
static bool s_control_ready;
static bool s_fast_known;
static uint32_t s_control_request_id;
static unsigned s_control_epoch;
/* 听写会话状态独立于麦克风的人声提示。 */
static bool s_dictating;
static bool s_dictation_pending;
static int64_t s_dictation_pending_at_us;
static volatile bool s_usb_mic_active;
static volatile uint32_t s_usb_mic_seq;
static uint32_t s_seen_usb_mic_seq;
static volatile bool s_host_data_online;
static volatile uint32_t s_host_online_seq;
static uint32_t s_seen_online_seq;
static int64_t s_usb_mic_close_at_us = 0;
static bool s_turn_active = false;
static unsigned s_turn_tool_calls = 0;
static DEFINE_SPINLOCK(s_provider_lock);
static volatile codex_provider_t s_provider = CODEX_PROVIDER_CODEX;
static bool s_workbuddy = true; /* 共享入口在首次收到客户端身份前显示 WorkBuddy。 */

bool codex_link_uses_workbuddy(void) {
    return s_workbuddy;
}
static volatile unsigned s_provider_epoch = 0;
static volatile unsigned s_codebuddy_epoch = 0;
static unsigned s_rx_provider_epoch = 0;
static unsigned s_handle_provider_epoch = 0;
static volatile unsigned s_usage_refresh_gen = 0;
static int64_t s_quota_deadline_us;
#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
static volatile bool s_hid_voice_pending;
static volatile bool s_hid_voice_done;
static volatile bool s_hid_voice_failed;
static unsigned s_hid_voice_epoch, s_hid_voice_provider;
static int64_t s_hid_voice_last_us;
static volatile uint8_t s_hid_voice_mod = 0x03; /* 默认 Ctrl+Shift+D (ChatGPT/Codex 语音听写快捷键) */
static volatile uint8_t s_hid_voice_key = 0x07;
#define HID_VOICE_DEBOUNCE_US (350 * 1000LL)
#endif
#define CONTROL_PENDING_TIMEOUT_US (15 * 1000 * 1000)

typedef struct {
    char *body;            /* lv_malloc, 在 cb 中释放 */
    char *title;
    char *bubble_role;
    char *bubble_text;
    char *time_text;
    char *project_icon;
    char task_id[25];
    char *detail_summary, *detail_rows;
    codex_task_state_t task_state;
    uint32_t task_elapsed;
    uint32_t project_color;
    codex_pet_state_t next_state;
    codex_feed_kind_t kind;
    int64_t total_tokens;
    int primary_percent;
    int secondary_percent;
    char *avatar_id;
    char *primary_reset;
    char *secondary_reset;
    char *plan;
    bool plan_known;          /* 事件里带了 plan 字段 (空串表示已登出/未知, 需隐藏徽章) */
    int primary_window_minutes; /* 短窗口时长, 0 = 未知 */
    char *session_model;
    char codebuddy_persona[16];
    bool workbuddy;
    char turn_credits[16];
    char remaining_credits[32];
    bool balance_pending;
    char *session_effort;
    int context_window;
    int session_tps_tenths;   /* 输出 token/秒 * 10, 负值 = 未知 */
    bool effort_reply;        /* effort_set 应答 */
    bool effort_ok;
    char *config_effort;      /* config.toml 默认强度, NULL = 事件未携带 */
    int fast_state;           /* -1 未携带, 0 关, 1 开 */
    bool control_update;
    bool control_result;
    bool control_ok;
    bool control_available;
    uint32_t control_request_id;
    char control_context[33];
    char request_context[33];
    bool fast_reply;          /* fast_set 应答 */
    bool fast_ok;
    bool dictation_reply;     /* dictation_set 应答 */
    bool dictation_ok;
    bool desktop_synced;      /* 应答携带 desktop=true: Desktop 选择器已实际改变 */
    int dictation_state;      /* -1 未携带, 0 空闲, 1 听写中 */
    bool change_state;
    bool add_card;
    bool show_bubble;
    bool hide_bubble;
    bool stop_demo;
    bool update_usage;
    bool tokens_only;
    bool update_session;
    bool reset_codebuddy_session;
    bool update_avatar;
    bool builtin_avatar;
    bool enter_await_user;
    const char *mjpg_override;
    bool update_live;
    codex_live_op_t live_op;
    const char *live_tag;
    char *live_text;
    uint32_t live_accent;
    unsigned provider_epoch;
    unsigned codebuddy_epoch;
    unsigned epoch;
} ui_event_t;

/* ui_event_t 用 lv_malloc_zeroed 分配, fast_state 需显式标记为"未携带"。 */
static ui_event_t *new_ui_event(void) {
    ui_event_t *ev = lv_malloc_zeroed(sizeof(*ev));
    if (ev) {
        ev->epoch = s_session_epoch;
        ev->provider_epoch = s_handle_provider_epoch;
        ev->codebuddy_epoch = s_codebuddy_epoch;
        ev->fast_state = -1;
        ev->dictation_state = -1;
    }
    return ev;
}

static char *dup_lv_text(const char *text) {
    if (!text || !text[0]) return NULL;
    size_t n = strlen(text);
    char *out = lv_malloc(n + 1);
    if (out) memcpy(out, text, n + 1);
    return out;
}

/* 一条消息从入队到全部发送完成始终由收发任务持有。 */
static bool enqueue_tx_line(const char *line, size_t len) {
    if (!s_started || !line || !len || len >= TX_LINE_MAX_LEN) return false;
    os_mutex_pend(&s_tx_mutex, 0);
    bool room = s_tx_count < TX_QUEUE_DEPTH;
    if (room) {
        tx_item_t *item = &s_tx_items[(s_tx_head + s_tx_count) % TX_QUEUE_DEPTH];
        memcpy(item->line, line, len);
        item->line[len] = 0;
        item->len = len;
        ++s_tx_count;
    }
    os_mutex_post(&s_tx_mutex);
    if (room) os_sem_post(&s_rx_wakeup);
    else ESP_LOGW(TAG, "TX 队列已满，无法发送：%.*s", (int)(len < 40 ? len : 40), line);
    return room;
}

static void drain_tx_queue(void) {
    if (!s_started || !s_host_online) return;
    for (unsigned budget = 0; budget < TX_QUEUE_DEPTH; ++budget) {
        if (s_rx_epoch != cdc_get_session(s_usb_id)) return;
        if (!s_pending_tx.len) {
            os_mutex_pend(&s_tx_mutex, 0);
            bool available = s_tx_count != 0;
            if (available) {
                s_pending_tx = s_tx_items[s_tx_head];
                s_tx_head = (s_tx_head + 1) % TX_QUEUE_DEPTH;
                --s_tx_count;
            }
            os_mutex_post(&s_tx_mutex);
            if (!available) return;
            s_pending_tx_offset = 0;
        }
        for (unsigned attempt = 0; attempt < 3 && s_pending_tx_offset < s_pending_tx.len; ++attempt) {
            if (s_rx_epoch != cdc_get_session(s_usb_id)) return;
            size_t sent = cdc_write_data(s_usb_id,
                (u8 *)s_pending_tx.line + s_pending_tx_offset,
                s_pending_tx.len - s_pending_tx_offset);
            s_pending_tx_offset += sent;
            if (s_pending_tx_offset < s_pending_tx.len) os_time_dly(1);
        }
        if (s_pending_tx_offset < s_pending_tx.len) return;
        s_pending_tx.len = s_pending_tx_offset = 0;
    }
}

/* 百分比协议: 0-100 为真实剩余比例 (0 = 已耗尽), 负值 = 未知 (上位机
 * 无快照时省略字段或发 -1). 两端共用这一定义, 不再用 0 兼作未知. */
#define PERCENT_UNKNOWN (-1)

static int clamp_percent(int value) {
    if (value < 0) return 0;
    if (value > 100) return 100;
    return value;
}

static int weekly_percent_from_raw(int primary_percent,
                                   int secondary_percent) {
    return secondary_percent >= 0 ? secondary_percent : primary_percent;
}

static const char *weekly_reset_from_raw(const ui_event_t *ev) {
    return ev->secondary_percent >= 0 ? ev->secondary_reset : ev->primary_reset;
}

/* 订阅套餐 ID 映射为徽章文案, 未知套餐原样显示。 */
static const char *plan_display_name(const char *plan) {
    if (!plan || !plan[0]) return "";
    if (strcmp(plan, "ultra") == 0) return "Ultra";
    if (strcmp(plan, "plus") == 0) return "Plus";
    if (strcmp(plan, "pro") == 0) return "Pro";
    if (strcmp(plan, "prolite") == 0) return "Pro";
    if (strcmp(plan, "free") == 0) return "Free";
    if (strcmp(plan, "team") == 0) return "Team";
    if (strcmp(plan, "business") == 0) return "Business";
    if (strcmp(plan, "enterprise") == 0) return "Enterprise";
    if (strcmp(plan, "edu") == 0) return "Edu";
    return plan;
}

static void update_usage(const ui_event_t *ev) {
    if (!ev->update_usage) return;
    if (s_ui.token_total_label) codex_ui_set_token_total(ev->total_tokens);
    if (ev->tokens_only) return;
    s_quota_deadline_us = 0;
    typedef struct {
        int64_t total;
        int primary, secondary, minutes;
        unsigned epoch;
        unsigned provider_epoch, codebuddy_epoch;
        unsigned refresh_gen;
        bool plan_known;
        char primary_reset[128], secondary_reset[128], plan[64];
    } usage_snapshot_t;
    static usage_snapshot_t last;
    static bool valid;
    usage_snapshot_t current;
    memset(&current, 0, sizeof(current));
    current.total = ev->total_tokens;
    current.primary = ev->primary_percent;
    current.secondary = ev->secondary_percent;
    current.minutes = ev->primary_window_minutes;
    current.epoch = ev->epoch;
    current.provider_epoch = ev->provider_epoch;
    current.codebuddy_epoch = ev->codebuddy_epoch;
    current.refresh_gen = s_usage_refresh_gen;
    current.plan_known = ev->plan_known;
    bool cacheable = strlcpy(current.primary_reset, ev->primary_reset ? ev->primary_reset : "", sizeof(current.primary_reset)) < sizeof(current.primary_reset);
    cacheable &= strlcpy(current.secondary_reset, ev->secondary_reset ? ev->secondary_reset : "", sizeof(current.secondary_reset)) < sizeof(current.secondary_reset);
    cacheable &= strlcpy(current.plan, ev->plan ? ev->plan : "", sizeof(current.plan)) < sizeof(current.plan);
    if (cacheable && valid && memcmp(&last, &current, sizeof(last)) == 0) return;
    last = current;
    valid = cacheable;

    bool is_gemini = (s_provider == CODEX_PROVIDER_GEMINI);
    /* ChatGPT 双窗口才显示 5h（走方案 A 双行）；单周额度（如 GPT Pro）恢复经典上文字+下满宽进度条。 */
    bool five_known = is_gemini ? (ev->primary_percent >= 0)
                                : (ev->primary_percent >= 0 && ev->secondary_percent >= 0);
    bool show_five = is_gemini || five_known;
    if (s_ui.set_dual_quota) {
        s_ui.set_dual_quota(show_five);
    }

    /* 一周额度优先取 secondary；ChatGPT 单窗口账号的周额度落在 primary。 */
    int weekly_raw = is_gemini ? ev->secondary_percent
                               : weekly_percent_from_raw(ev->primary_percent,
                                                         ev->secondary_percent);
    const char *weekly_reset = is_gemini ? ev->secondary_reset
                                         : weekly_reset_from_raw(ev);
    if (weekly_raw >= 0) {
        int weekly = clamp_percent(weekly_raw);
        if (s_ui.weekly_quota_bar) {
            codex_quota_bar_set_value(s_ui.weekly_quota_bar, weekly);
        }
        if (s_ui.weekly_quota_label) {
            lv_label_set_text_fmt(s_ui.weekly_quota_label, "%d%%", weekly);
        }
        if (s_ui.weekly_reset_label && weekly_reset) {
            if (!show_five && weekly_reset[0] && strcmp(weekly_reset, "--") != 0 &&
                !strstr(weekly_reset, "重置")) {
                lv_label_set_text_fmt(s_ui.weekly_reset_label, "%s 重置", weekly_reset);
            } else {
                lv_label_set_text(s_ui.weekly_reset_label,
                                  strcmp(weekly_reset, "--") == 0 ? "" : weekly_reset);
            }
        }
    } else if (s_provider != CODEX_PROVIDER_CODEBUDDY) {
        if (s_ui.weekly_quota_bar) codex_quota_bar_set_value(s_ui.weekly_quota_bar, 0);
        if (s_ui.weekly_quota_label) lv_label_set_text(s_ui.weekly_quota_label, "--");
        if (s_ui.weekly_reset_label) lv_label_set_text(s_ui.weekly_reset_label, "待读取");
    }

    if (s_ui.five_quota_cell) {
        if (show_five) {
            lv_obj_clear_flag(s_ui.five_quota_cell, LV_OBJ_FLAG_HIDDEN);
            if (five_known) {
                int five = clamp_percent(ev->primary_percent);
                if (s_ui.five_quota_bar) {
                    codex_quota_bar_set_value(s_ui.five_quota_bar, five);
                }
                if (s_ui.five_quota_label) {
                    lv_label_set_text_fmt(s_ui.five_quota_label, "%d%%", five);
                }
                if (s_ui.five_reset_label && ev->primary_reset) {
                    lv_label_set_text(s_ui.five_reset_label,
                                      strcmp(ev->primary_reset, "--") == 0 ? "" : ev->primary_reset);
                }
            } else {
                if (s_ui.five_quota_bar) codex_quota_bar_set_value(s_ui.five_quota_bar, 0);
                if (s_ui.five_quota_label) lv_label_set_text(s_ui.five_quota_label, "--");
                if (s_ui.five_reset_label) lv_label_set_text(s_ui.five_reset_label, "待读取");
            }
        } else {
            lv_obj_add_flag(s_ui.five_quota_cell, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (s_ui.five_caption_label && show_five && ev->primary_window_minutes > 0) {
        int minutes = ev->primary_window_minutes;
        if (minutes % 60 == 0) {
            lv_label_set_text_fmt(s_ui.five_caption_label, "%dh", minutes / 60);
        } else {
            lv_label_set_text_fmt(s_ui.five_caption_label, "%dm", minutes);
        }
    }

    /* 带 plan 字段才动徽章: 非空显示, 空串(登出/未知)隐藏, 没带则保持不变。 */
    if (s_ui.plan_label && ev->plan_known) {
        lv_obj_t *chip = lv_obj_get_parent(s_ui.plan_label);
        if (ev->plan && ev->plan[0]) {
            lv_label_set_text(s_ui.plan_label, plan_display_name(ev->plan));
            lv_obj_clear_flag(chip, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(chip, LV_OBJ_FLAG_HIDDEN);
        }
    }
    ESP_LOGI(TAG, "📊 用量快照 total=%" PRId64 " weekly=%d%%/%s five=%d%%/%s plan=%s",
             ev->total_tokens, weekly_raw, weekly_reset ? weekly_reset : "--",
             five_known ? ev->primary_percent : -1,
             five_known && ev->primary_reset ? ev->primary_reset : "--",
             ev->plan && ev->plan[0] ? ev->plan : "--");
}

/* 推理强度: 档位 id (session_status) 或 Desktop 选择器文案 (control_state) -> 屏幕短标签
 * 与额度条能量档。文案取自 Codex Desktop 26.930 安装包 zh-CN 资源, 同时兼容 26.8 的
 * 旧文案 (最低/标准/深度/超高)。CLI 0.160 起 xhigh、max、ultra 是三个独立档位,
 * 不能再合并显示成 Ultra。短标签避免 "medium" 把 88px 的 label 挤成省略号。
 * 同步自 ESP32-P4 codex-pet-usb 8dbeec72。 */
typedef struct {
    const char *key;
    const char *label;
    int level;   /* 0..CODEX_QUOTA_BAR_ENERGY_MAX, 仅影响动效 */
} effort_entry_t;

static const effort_entry_t EFFORT_TABLE[] = {
    {"none", "无", 0},          {"无", "无", 0},
    {"minimal", "极低", 0},     {"极低", "极低", 0},   {"最低", "极低", 0},
    {"low", "轻度", 1},         {"轻度", "轻度", 1},   {"低", "轻度", 1},
    {"medium", "中", 2},        {"中", "中", 2},       {"标准", "中", 2},
    {"high", "高", 3},          {"高", "高", 3},       {"深度", "高", 3},
    {"persistent", "持续", 3},  {"持续", "持续", 3},
    {"xhigh", "极高", 4},       {"极高", "极高", 4},
    {"max", "Max", 5},          {"Max", "Max", 5},
    {"ultra", "Ultra", 6},      {"Ultra", "Ultra", 6}, {"超高", "Ultra", 6},
};

static const effort_entry_t *find_effort(const char *effort) {
    if (!effort || !effort[0]) return NULL;
    for (size_t i = 0; i < sizeof(EFFORT_TABLE) / sizeof(EFFORT_TABLE[0]); ++i) {
        if (strcmp(effort, EFFORT_TABLE[i].key) == 0) return &EFFORT_TABLE[i];
    }
    return NULL;
}

static const char *effort_label(const char *effort) {
    if (!effort || !effort[0]) return "--";
    const effort_entry_t *entry = find_effort(effort);
    return entry ? entry->label : effort;
}

/* 控制可用时展示选择器，否则回退到本次连接收到的会话信息。
 * 此回退仅用于显示，request_control 仍要求桌面上下文确认。 */
static const char *preferred_effort(void) {
    return s_control_ready ? s_control_effort :
           (s_current_session_epoch == s_session_epoch ? s_current_effort : "--");
}

/* 格式化模型显示名，例如 "gpt-6.2-astra" -> "GPT-6.2 Astra"、"gpt-5.4-codex" -> "GPT-5.4 Codex"。 */
static void format_model_display_name(const char *raw, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    if (!raw || !raw[0] || strcmp(raw, "--") == 0) {
        strlcpy(out, "--", out_size);
        return;
    }
    /* 已包含空格或大写字母（如 Desktop 直接返回的 "GPT-6.2 Astra"）保持原样 */
    bool has_upper_or_space = false;
    for (const char *p = raw; *p; ++p) {
        if (*p == ' ' || (*p >= 'A' && *p <= 'Z')) {
            has_upper_or_space = true;
            break;
        }
    }
    if (has_upper_or_space) {
        strlcpy(out, raw, out_size);
        return;
    }

    size_t i = 0, o = 0;
    bool after_version = false;
    bool cap_next = true;
    if (strncasecmp(raw, "gpt-", 4) == 0) {
        const char *pfx = "GPT-";
        while (*pfx && o + 1 < out_size) out[o++] = *pfx++;
        i = 4;
        cap_next = false;
    } else if (strncasecmp(raw, "gemini-", 7) == 0) {
        const char *pfx = "Gemini ";
        while (*pfx && o + 1 < out_size) out[o++] = *pfx++;
        i = 7;
        after_version = true;
        cap_next = true;
    }
    while (raw[i] && o + 1 < out_size) {
        char c = raw[i++];
        if (c == '-' || c == '_') {
            if (!after_version && o > 0 && out[o - 1] >= '0' && out[o - 1] <= '9') {
                after_version = true;
                out[o++] = ' ';
                cap_next = true;
            } else if (after_version) {
                out[o++] = ' ';
                cap_next = true;
            } else {
                out[o++] = '-';
                cap_next = true;
            }
            continue;
        }
        if (cap_next && c >= 'a' && c <= 'z') {
            out[o++] = (char)(c - 'a' + 'A');
            cap_next = false;
        } else {
            out[o++] = c;
            if (c >= '0' && c <= '9') {
                cap_next = false;
            }
        }
    }
    out[o] = '\0';
}

static void refresh_session_model(void) {
    if (s_provider == CODEX_PROVIDER_CODEBUDDY) return;
    if (!s_control_ready && s_ui.session_model_label) {
        char formatted[64];
        const char *src = (s_current_session_epoch == s_session_epoch && s_current_model[0])
                              ? s_current_model : "--";
        format_model_display_name(src, formatted, sizeof(formatted));
        lv_label_set_text(s_ui.session_model_label, formatted);
    }
}

/* 动效映射只影响视觉，不用于推断或发送 Desktop 的控制档位。 */
static int energy_level(void) {
    const effort_entry_t *entry = find_effort(preferred_effort());
    return entry ? entry->level : 0;
}

/* 优先采用 Desktop 实时控制状态，否则回退到 config.toml / thread_settings_applied 的 session_status。 */
static bool effective_fast(void) {
    if (s_control_ready && s_fast_known) return s_fast;
    return s_session_fast_known && s_session_fast;
}

/* 额度条动效 = 能量档位 (强度) + 倍速琥珀光轨: 强度越高越快, Ultra 狂暴配色。 */
static void apply_energy(void) {
    int level = energy_level();
    bool fast = effective_fast();
    if (s_ui.weekly_quota_bar) codex_quota_bar_set_energy(s_ui.weekly_quota_bar, level, fast);
    if (s_ui.five_quota_bar) codex_quota_bar_set_energy(s_ui.five_quota_bar, level, fast);
}

/* 闪电图标与胶囊底色: 开启点亮琥珀金光晕，关闭暖沙灰，待定淡金。 */
static void refresh_fast_label(void) {
    if (!s_ui.fast_icon) return;
    bool enabled = s_control_ready && s_fast_known ? s_fast :
                   s_current_session_epoch == s_session_epoch && effective_fast();
    codex_ui_set_fast_state(enabled, s_fast_pending);
}

/* 强度标签只显示档位本身 (极低/轻度/中/高/极高/Max/Ultra), 待定时加省略号。 */
static void refresh_effort_label(void) {
    if (!s_ui.session_effort_label || s_provider == CODEX_PROVIDER_CODEBUDDY) return;
    lv_label_set_text_fmt(s_ui.session_effort_label, "%s%s",
                          effort_label(preferred_effort()),
                          s_effort_pending ? "…" : "");
}

static void update_session(const ui_event_t *ev) {
    if (!ev->update_session) return;
    if (s_provider == CODEX_PROVIDER_CODEBUDDY) {
        const char *model = ev->session_model ? ev->session_model : "--";
        const char *persona = ev->codebuddy_persona;
        const char *hy_title = NULL;
        if (ev->workbuddy) {
            if (!strcmp(model, "hy4std")) hy_title = "混元 Hy4";
            else if (!strcmp(model, "hy4flash-free")) hy_title = "混元 Hy4 flash";
            if (hy_title && !*persona) persona = "hunyuan"; /* 兼容未识别该模型的旧上位机。 */
        }
        s_workbuddy = ev->workbuddy;
        codex_ui_set_context_window(ev->context_window);
        codex_gpt_mjpg_set_codebuddy_model(persona);
        if (s_ui.set_workbuddy_usage) s_ui.set_workbuddy_usage(ev->workbuddy, ev->turn_credits, ev->remaining_credits, ev->balance_pending);
        if (s_ui.session_model_label) {
            lv_label_set_text(s_ui.session_model_label, hy_title ? hy_title : model);
        }
        if (s_ui.session_effort_label)
            lv_label_set_text(s_ui.session_effort_label, ev->session_effort ? ev->session_effort : "--");
        return;
    }
    s_current_session_epoch = s_session_epoch;
    strlcpy(s_current_model, ev->session_model ? ev->session_model : "--", sizeof(s_current_model));
    /* 会话日志只记录当前轮次，不覆盖底部“桌面下一次发送”的控制状态。 */
    if (ev->session_effort) {
        strlcpy(s_current_effort, ev->session_effort, sizeof(s_current_effort));
    } else {
        s_current_effort[0] = '\0';
    }
    if (ev->fast_state >= 0) {
        s_session_fast_known = true;
        s_session_fast = (ev->fast_state == 1);
    }
    refresh_session_model();
    refresh_effort_label();
    refresh_fast_label();
    apply_energy();
    if (ev->session_tps_tenths >= 0) {
        ESP_LOGD(TAG, "📝 会话状态已刷新 model=%s effort=%s tps=%d.%d",
                 ev->session_model ? ev->session_model : "--",
                 effort_label(ev->session_effort),
                 ev->session_tps_tenths / 10, ev->session_tps_tenths % 10);
    } else {
        ESP_LOGD(TAG, "📝 会话状态已刷新 model=%s effort=%s tps=未知",
                 ev->session_model ? ev->session_model : "--",
                 effort_label(ev->session_effort));
    }
}

static void update_control(const ui_event_t *ev) {
    if (!ev->control_update) return;
    bool pending = s_effort_pending || s_fast_pending;
    if (ev->control_result) {
        if (!pending || ev->control_request_id != s_control_request_id ||
            strcmp(ev->request_context, s_request_context) != 0) {
            ESP_LOGW(TAG, "忽略过期控制应答：编号=%u", (unsigned)ev->control_request_id);
            return;
        }
        s_effort_pending = s_fast_pending = false;
        codex_sound_play(ev->control_ok ? CODEX_SOUND_SUCCESS : CODEX_SOUND_ERROR);
        if (!ev->control_ok && ev->body && s_ui.bubble) {
            codex_bubble_show(s_ui.bubble, "system", ev->body);
        }
        ESP_LOGI(TAG, "底部控制已确认：编号=%u，成功=%d，强度=%s，快速模式=%d",
                 (unsigned)ev->control_request_id, ev->control_ok,
                 ev->session_effort ? ev->session_effort : "--", ev->fast_state);
    } else if (pending) {
        return;
    }
    s_control_epoch = s_session_epoch;
    s_control_ready = ev->control_available && strlen(ev->control_context) == 32;
    strlcpy(s_control_context, ev->control_context, sizeof(s_control_context));
    strlcpy(s_control_effort, ev->session_effort ? ev->session_effort : "--", sizeof(s_control_effort));
    s_fast_known = s_control_ready && ev->fast_state >= 0;
    if (s_fast_known) s_fast = ev->fast_state == 1;
    if (s_control_ready && ev->session_model && s_ui.session_model_label) {
        char formatted[64];
        format_model_display_name(ev->session_model, formatted, sizeof(formatted));
        lv_label_set_text(s_ui.session_model_label, formatted);
    } else if (!s_control_ready) {
        if (s_current_session_epoch == s_session_epoch && s_current_model[0]) {
            refresh_session_model();
        } else if (s_ui.session_model_label && s_provider != CODEX_PROVIDER_CODEBUDDY) {
            lv_label_set_text(s_ui.session_model_label, "未就绪");
        }
    }
    refresh_effort_label();
    refresh_fast_label();
    apply_energy();
}


/* Written by the microphone's VAD task. Only the LVGL timer touches the icon. */
static volatile bool s_voice_active;

void codex_link_notify_voice_activity(bool speaking)
{
    s_voice_active = speaking;
}

static void update_dictation_reply(const ui_event_t *ev) {
    if (!ev->dictation_reply) return;
    s_dictation_pending = false;
    if (ev->dictation_ok && ev->dictation_state >= 0) {
        s_dictating = ev->dictation_state == 1;
        codex_sound_play(s_dictating ? CODEX_SOUND_CONNECT : CODEX_SOUND_SUCCESS);
        ESP_LOGI(TAG, "⚙️ 听写%s", s_dictating ? "已开始" : "已结束(转录并发送)");
    } else {
        codex_sound_play(CODEX_SOUND_ERROR);
        ESP_LOGW(TAG, "⚠️ 听写切换失败");
    }
    codex_gpt_mjpg_set_listening(s_dictating);
    if (s_ui.bubble) {
        if (s_dictating) {
            codex_bubble_show(s_ui.bubble, "listen", "正在倾听...");
        } else {
            codex_bubble_hide(s_ui.bubble);
        }
    }
}


/* 素材热切换不走 UI 事件: 它由 apply_stored_avatar() 在收发任务里
 * "锁外展开 + 锁内换指针"完成, 这里只处理形象选择。 */
static void update_avatar(const ui_event_t *ev) {
    if (!ev->update_avatar || !s_ui.pet || !ev->avatar_id) return;
    bool updated = false;
    if (ev->builtin_avatar) {
        codex_pet_avatar_t avatar;
        updated = codex_pet_avatar_from_id(ev->avatar_id, &avatar) &&
                  codex_pet_set_avatar(s_ui.pet, avatar);
    } else {
        updated = codex_pet_set_avatar_by_id(s_ui.pet, ev->avatar_id);
    }
    if (!updated) {
        ESP_LOGW(TAG, "⚠️ 不支持的宠物形象: %s", ev->avatar_id);
    }
}

static void free_ui_event(ui_event_t *ev) {
    if (!ev) return;
    if (ev->body) lv_free(ev->body);
    if (ev->title) lv_free(ev->title);
    if (ev->bubble_role) lv_free(ev->bubble_role);
    if (ev->bubble_text) lv_free(ev->bubble_text);
    if (ev->avatar_id) lv_free(ev->avatar_id);
    if (ev->time_text) lv_free(ev->time_text);
    if (ev->project_icon) lv_free(ev->project_icon);
    if (ev->primary_reset) lv_free(ev->primary_reset);
    if (ev->secondary_reset) lv_free(ev->secondary_reset);
    if (ev->plan) lv_free(ev->plan);
    if (ev->session_model) lv_free(ev->session_model);
    if (ev->session_effort) lv_free(ev->session_effort);
    if (ev->config_effort) lv_free(ev->config_effort);
    if (ev->live_text) lv_free(ev->live_text);
    lv_free(ev->detail_summary);
    lv_free(ev->detail_rows);
    lv_free(ev);
}

static void apply_ui_event(void *arg) {
    ui_event_t *ev = arg;
    if (!ev) return;
    if (ev->epoch != s_session_epoch || ev->provider_epoch != s_provider_epoch ||
        ev->codebuddy_epoch != s_codebuddy_epoch) {
        free_ui_event(ev);
        return;
    }

    if (ev->stop_demo) codex_demo_stop();
    if (ev->change_state &&
        (ev->kind == CODEX_FEED_USER || ev->kind == CODEX_FEED_TASK_START)) {
        if (s_provider == CODEX_PROVIDER_GEMINI && s_ui.feed)
            codex_feed_mark_new_turn(s_ui.feed);
        /* 语音转文字发出后 Desktop 会产生 user_message/task_started; 即使听写应答
         * 丢失或判定失败, 这里也收起角色的倾听动画。 */
        if (s_dictating) {
            s_dictating = false;
            s_dictation_pending = false;
            s_usb_mic_close_at_us = 0;
            codex_gpt_mjpg_set_listening(false);
            ESP_LOGI(TAG, "⚙️ 检测到新消息发出, 倾听动画结束");
        }
    }
    update_usage(ev);
    if (ev->reset_codebuddy_session) {
        s_workbuddy = ev->workbuddy;
        codex_gpt_mjpg_set_codebuddy_model(NULL);
        if (s_ui.set_workbuddy_usage)
            s_ui.set_workbuddy_usage(s_workbuddy, ev->turn_credits, ev->remaining_credits, ev->balance_pending);
        codex_ui_set_token_total(-1);
        codex_ui_set_context_window(0);
        if (s_ui.feed) codex_feed_clear(s_ui.feed);
        if (s_ui.bubble) codex_bubble_hide(s_ui.bubble);
        if (s_ui.session_model_label) lv_label_set_text(s_ui.session_model_label, "--");
        if (s_ui.session_effort_label) lv_label_set_text(s_ui.session_effort_label, "--");
    }
    update_session(ev);
    update_control(ev);
    update_dictation_reply(ev);
    update_avatar(ev);

    if (ev->change_state && s_ui.pet) {
        codex_pet_set_state(s_ui.pet, ev->next_state);
        if (ev->enter_await_user) {
            codex_gpt_mjpg_enter_await_user();
        } else if (ev->mjpg_override && ev->mjpg_override[0]) {
            codex_gpt_mjpg_play_override(ev->mjpg_override, false);
        }
    }
    bool thinking_phase = ev->kind == CODEX_FEED_AGENT && !ev->add_card &&
                          ev->update_live && ev->live_op == CODEX_LIVE_PHASE &&
                          ev->live_text && ev->live_text[0];
    if (ev->update_live && !thinking_phase && s_ui.feed) {
        codex_feed_set_live(s_ui.feed, ev->live_op, ev->live_tag,
                            ev->live_text, ev->live_accent);
    }
    if ((ev->task_id[0] || ev->task_state == CODEX_TASK_RESET) && s_ui.feed) {
        codex_feed_project_task(s_ui.feed, ev->task_id, ev->task_state, ev->title,
                                ev->body, ev->time_text, ev->project_color, ev->task_elapsed);
        codex_feed_set_task_detail(s_ui.feed, ev->task_id, ev->detail_summary, ev->detail_rows);
    } else if (ev->add_card && s_ui.feed) {
        codex_feed_add_project(s_ui.feed, ev->kind, ev->title,
                               ev->body, ev->time_text,
                               ev->project_icon, ev->project_color);
    }
    if (s_ui.feed) {
        if (ev->kind == CODEX_FEED_USER || ev->kind == CODEX_FEED_TASK_START) {
            if (ev->change_state) {
                codex_feed_set_thinking(s_ui.feed, true,
                                        ev->kind == CODEX_FEED_USER ? "正在思考" : "正在准备");
            }
        } else if (thinking_phase) {
            codex_feed_set_thinking(s_ui.feed, true, ev->live_text);
        } else if ((ev->change_state && ev->kind == CODEX_FEED_AGENT && !ev->update_live) ||
                   (ev->change_state && (ev->kind == CODEX_FEED_TASK_DONE ||
                                         ev->kind == CODEX_FEED_FAILED))) {
            codex_feed_set_thinking(s_ui.feed, false, NULL);
        }
    }
    if (ev->show_bubble && s_ui.bubble) {
        bool allow_bubble = true;
        if (s_provider == CODEX_PROVIDER_GEMINI) {
            /* Gemini 右侧已实时呈现任务进度与改动，角色脚下胶囊仅在听写/报错/等待确认时弹出降噪。 */
            const char *r = ev->bubble_role ? ev->bubble_role : "";
            allow_bubble = ev->enter_await_user ||
                           strcmp(r, "listen") == 0 ||
                           strcmp(r, "error") == 0;
        }
        if (allow_bubble) {
            codex_bubble_show(s_ui.bubble, ev->bubble_role, ev->bubble_text);
        }
    } else if (ev->hide_bubble && s_ui.bubble) {
        codex_bubble_hide(s_ui.bubble);
    }

    free_ui_event(ev);
}

/* 从 codex_rx 任务投递到 LVGL 任务. lv_async_call 会向 LVGL 全局 timer
 * 链表插入节点, 与 LVGL 任务的 lv_timer_handler 并发, 必须持 LVGL 锁. */
#define UI_QUEUE_LIMIT 32
static ui_event_t *s_ui_events[UI_QUEUE_LIMIT];
static unsigned s_ui_event_count;

static int coalescible_kind(const ui_event_t *ev) {
    if (ev->update_usage) return ev->tokens_only ? 4 : 1;
    if (ev->update_session) return 2;
    if (ev->show_bubble && !ev->change_state && !ev->add_card) return 3;
    return 0;
}

static void consume_ui_event(void) {
    ui_event_t *ev = s_ui_events[0];
    --s_ui_event_count;
    memmove(s_ui_events, s_ui_events + 1, s_ui_event_count * sizeof(s_ui_events[0]));
    apply_ui_event(ev);
}

static void apply_dictating_ui(bool on, bool play_sound) {
    s_dictation_pending = false;
    s_dictating = on;
    if (play_sound) {
        codex_sound_play(on ? CODEX_SOUND_CONNECT : CODEX_SOUND_SUCCESS);
    }
    codex_gpt_mjpg_set_listening(on);
    if (s_ui.bubble) {
        if (on) {
            codex_bubble_show(s_ui.bubble, "listen", "正在倾听...");
        } else {
            codex_bubble_hide(s_ui.bubble);
        }
    }
}

void codex_link_notify_usb_mic(bool active) {
    s_usb_mic_active = active;
    s_usb_mic_seq++;
}

static bool s_was_idle_for_bubble = true;

static void ui_event_timer(lv_timer_t *timer) {
    (void)timer;
    /* 在 LVGL 线程统一同步上位机在线/离线状态，消除与 codex_rx 的跨线程竞争 */
    uint32_t online_seq = s_host_online_seq;
    if (online_seq != s_seen_online_seq) {
        bool online_now = s_host_data_online;
        s_seen_online_seq = online_seq;
        codex_gpt_mjpg_set_online(online_now);
        if (s_ui.feed) codex_feed_set_online(s_ui.feed, online_now);
        if (!online_now && s_quota_deadline_us) {
            s_quota_deadline_us = 0;
            if (s_ui.weekly_reset_label) lv_label_set_text(s_ui.weekly_reset_label, "主机已断开");
        }
    }
    /* 同步板载 USB 麦克风硬件启停状态：电脑开麦自动进入倾听，电脑关麦 400ms 防抖后自动退出倾听 */
#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
    spin_lock(&s_provider_lock);
    bool hid_done = s_hid_voice_done;
    bool failed = s_hid_voice_failed;
    s_hid_voice_done = false;
    s_hid_voice_failed = false;
    spin_unlock(&s_provider_lock);
    if (hid_done) {
        s_dictation_pending = false;
        s_usb_mic_close_at_us = 0;
        bool next_on = !s_dictating;
        ESP_LOGI(TAG, "🎤 HID 语音快捷键已送达 -> 听写%s", next_on ? "开启" : "关闭");
        apply_dictating_ui(next_on, true);
    } else if (failed && s_dictation_pending) {
        s_dictation_pending = false;
        codex_sound_play(CODEX_SOUND_ERROR);
        if (s_ui.bubble) codex_bubble_show(s_ui.bubble, "error", "语音快捷键未送达");
    }
#endif
    uint32_t mic_seq = s_usb_mic_seq;
    if (mic_seq != s_seen_usb_mic_seq) {
        bool mic_on = s_usb_mic_active;
        s_seen_usb_mic_seq = mic_seq;
        if (mic_on) {
            s_usb_mic_close_at_us = 0;
            if (!s_dictating) {
                ESP_LOGI(TAG, "🎤 检测到电脑开启板载麦克风 -> 同步进入倾听态");
                apply_dictating_ui(true, false);
            }
        } else {
            s_usb_mic_close_at_us = esp_timer_get_time();
        }
    }
    if (s_usb_mic_close_at_us > 0 &&
        (esp_timer_get_time() - s_usb_mic_close_at_us) >= 400000LL) {
        s_usb_mic_close_at_us = 0;
        if (s_dictating) {
            ESP_LOGI(TAG, "🎤 检测到电脑关闭板载麦克风 -> 同步退出倾听态");
            apply_dictating_ui(false, true);
        }
    }
    codex_ui_set_voice_state(s_dictating, s_voice_active);
    for (unsigned i = 0; i < 8 && s_ui_event_count; ++i) consume_ui_event();

    /* 当 GPT 娘从活跃/等待确认态自然落回日常待机或休眠时，自动淡出状态胶囊并收起右侧实时进度条 */
    bool idle_now = codex_gpt_mjpg_is_idle_or_sleep();
    if (idle_now && !s_was_idle_for_bubble && !s_dictating) {
        if (s_ui.bubble) {
            codex_bubble_hide(s_ui.bubble);
        }
        if (s_ui.feed) {
            codex_feed_set_live(s_ui.feed, CODEX_LIVE_HIDE, NULL, NULL, 0);
            codex_feed_set_thinking(s_ui.feed, false, NULL);
        }
    }
    s_was_idle_for_bubble = idle_now;
}

static void post_event_async(ui_event_t *ev, const char *what) {
    (void)what;
    lvgl_port_lock(0);
    int kind = coalescible_kind(ev);
    if (kind) {
        for (unsigned i = 0; i < s_ui_event_count; ++i) {
            if (s_ui_events[i]->epoch == ev->epoch &&
                s_ui_events[i]->provider_epoch == ev->provider_epoch &&
                s_ui_events[i]->codebuddy_epoch == ev->codebuddy_epoch &&
                coalescible_kind(s_ui_events[i]) == kind) {
                ui_event_t *old = s_ui_events[i];
                if (kind == 1 && !ev->plan_known && old->plan_known) {
                    ev->plan_known = true;
                    lv_free(ev->plan);
                    ev->plan = old->plan;
                    old->plan = NULL;
                }
                if (kind == 2 && !ev->config_effort && old->config_effort) {
                    ev->config_effort = old->config_effort;
                    old->config_effort = NULL;
                }
                if (kind == 2 && ev->fast_state < 0) ev->fast_state = old->fast_state;
                free_ui_event(old);
                --s_ui_event_count;
                memmove(s_ui_events + i, s_ui_events + i + 1,
                        (s_ui_event_count - i) * sizeof(s_ui_events[0]));
                break;
            }
        }
    }
    if (s_ui_event_count == UI_QUEUE_LIMIT) {
        /* 队列满: 先丢最旧的可合并事件 (用量/会话/纯气泡), 它们本来就会被后续
         * 同类事件覆盖; 这样不必在收发任务的栈上代跑建卡和布局。 */
        unsigned drop = UI_QUEUE_LIMIT;
        for (unsigned i = 0; i < s_ui_event_count; ++i) {
            if (coalescible_kind(s_ui_events[i])) { drop = i; break; }
        }
        if (drop < UI_QUEUE_LIMIT) {
            free_ui_event(s_ui_events[drop]);
            --s_ui_event_count;
            memmove(s_ui_events + drop, s_ui_events + drop + 1,
                    (s_ui_event_count - drop) * sizeof(s_ui_events[0]));
        } else {
            // 全是正式消息时在同一 LVGL 锁内先消费最旧事件，正式消息不静默丢弃。
            consume_ui_event();
        }
    }
    s_ui_events[s_ui_event_count++] = ev;
    lvgl_port_unlock();
}

static void post_ui_event_live(codex_feed_kind_t kind, const char *title,
                               const char *text, bool add_card,
                               bool change_state, codex_pet_state_t st,
                               const char *bubble_role,
                               const char *bubble_text,
                               const char *time_text,
                               const char *project_icon,
                               uint32_t project_color,
                               const char *mjpg_override,
                               bool enter_await_user,
                               bool update_live,
                               codex_live_op_t live_op,
                               const char *live_tag,
                               const char *live_text,
                               uint32_t live_accent) {
    ui_event_t *ev = new_ui_event();
    if (!ev) {
        ESP_LOGE(TAG, "❌ UI 事件内存分配失败");
        return;
    }

    ev->body = dup_lv_text(text);
    ev->title = dup_lv_text(title);
    ev->kind = kind;
    ev->add_card = add_card;
    ev->change_state = change_state;
    ev->next_state = st;
    ev->mjpg_override = mjpg_override;
    ev->enter_await_user = enter_await_user;
    ev->update_live = update_live;
    ev->live_op = live_op;
    ev->live_tag = live_tag;
    ev->live_text = dup_lv_text(live_text);
    ev->live_accent = live_accent;
    ev->bubble_role = dup_lv_text(bubble_role ? bubble_role : "system");
    ev->time_text = dup_lv_text(time_text);
    ev->project_icon = dup_lv_text(project_icon);
    ev->project_color = project_color;
    /* 气泡作为持久状态牌使用: 有新状态就替换, 待机后由 ui_event_timer 自动淡出隐藏。 */
    const char *bt = bubble_text && bubble_text[0] ? bubble_text : text;
    ev->bubble_text = dup_lv_text(bt);
    ev->show_bubble = change_state && ev->bubble_text && ev->bubble_text[0];
    ev->hide_bubble = false;
    ev->stop_demo = add_card || change_state;

    post_event_async(ev, "UI");
}

static void post_ui_event(codex_feed_kind_t kind, const char *title,
                          const char *text, bool add_card,
                          bool change_state, codex_pet_state_t st,
                          const char *bubble_role,
                          const char *bubble_text,
                          const char *time_text,
                          const char *project_icon,
                          uint32_t project_color) {
    post_ui_event_live(kind, title, text, add_card, change_state, st,
                       bubble_role, bubble_text, time_text,
                       project_icon, project_color, NULL, false,
                       false, CODEX_LIVE_HIDE, NULL, NULL, 0);
}

/* 只更新气泡, 不切宠物状态、不创建消息卡 (伪打字机增量帧). */
static void post_bubble_event(const char *role, const char *text) {
    if (!text || !text[0]) return;
    ui_event_t *ev = new_ui_event();
    if (!ev) {
        ESP_LOGE(TAG, "❌ 气泡事件内存分配失败");
        return;
    }
    /* role 指向 cJSON 树内部, handle_line 返回前会被释放, 必须复制 */
    ev->bubble_role = dup_lv_text(role ? role : "thinking");
    ev->bubble_text = dup_lv_text(text);
    ev->show_bubble = ev->bubble_text != NULL;
    // kind/change_state/add_card 等保持 0/false, apply_ui_event 只走 bubble 分支

    post_event_async(ev, "气泡");
}

static void post_avatar_event(const char *avatar_id, bool builtin) {
    ui_event_t *ev = new_ui_event();
    if (!ev) {
        ESP_LOGE(TAG, "❌ 宠物形象事件内存分配失败");
        return;
    }

    ev->avatar_id = dup_lv_text(avatar_id);
    ev->kind = CODEX_FEED_TASK_DONE;
    ev->update_avatar = true;
    ev->builtin_avatar = builtin;
    ev->stop_demo = true;
    ESP_LOGI(TAG, "🖼️ 同步宠物形象 avatar=%s source=%s",
             avatar_id ? avatar_id : "(空)", builtin ? "builtin" : "dynamic");

    post_event_async(ev, "宠物形象");
}

static esp_err_t apply_stored_avatar(void) {
    esp_err_t err = codex_pet_storage_map_active();
    if (err != ESP_OK) return err;

    /* 几 MB 的展开放在 LVGL 锁外做: 本函数跑在 codex_rx (优先级 12, 高于
     * LVGL 任务的 18), 在锁内展开会让整个界面停住几百毫秒。
     * prepare 内部无论成败都会释放存储层副本, 这里不用再 release。 */
    void *prepared = codex_pet_prepare_external();
    if (!prepared) {
        /* 固定 TF 卡 GPT 娘 MJPG 模式下不展开外部 .cpet 包，兼容返回 OK 避免上位机误判重连 */
        ESP_LOGI(TAG, "ℹ️ 当前为固定 GPT 娘 TF 卡形象模式，兼容确认外部素材槽");
        return ESP_OK;
    }

    /* 锁内只换指针 + 切一帧, O(1)。 */
    lvgl_port_lock(0);
    bool applied = s_ui.pet && codex_pet_apply_external(s_ui.pet, prepared);
    lvgl_port_unlock();

    if (!applied) {
        codex_pet_discard_external(prepared);
        ESP_LOGE(TAG, "素材应用失败：保留旧形象，允许重试");
    }
    return applied ? ESP_OK : ESP_FAIL;
}

static void send_avatar_reply(const char *type, bool ok, esp_err_t err) {
    char line[TX_LINE_MAX_LEN];
    int n = snprintf(line, sizeof(line),
                     "{\"type\":\"%s\",\"ok\":%s,\"error\":\"%s\"}\n",
                     type, ok ? "true" : "false",
                     ok ? "" : esp_err_to_name(err));
    if (n > 0 && (size_t)n < sizeof(line)) {
        enqueue_tx_line(line, (size_t)n);
    }
}

static void send_avatar_status(void) {
    codex_pet_storage_status_t status;
    codex_pet_storage_get_status(&status);
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "avatar_status");
    cJSON_AddBoolToObject(root, "apply_ack", true);
    cJSON_AddNumberToObject(root, "proto", CODEX_AVATAR_PROTOCOL_VERSION);
    cJSON_AddNumberToObject(root, "active", status.active_slot);
    cJSON_AddBoolToObject(root, "receiving", status.receiving);
    cJSON_AddNumberToObject(root, "received", status.received_size);
    cJSON_AddNumberToObject(root, "expected", status.expected_size);
    cJSON *slots = cJSON_AddArrayToObject(root, "slots");
    if (!slots) { cJSON_Delete(root); return; }
    for (int slot = 0; slot < 2; ++slot) {
        if (!status.slots[slot].available) {
            cJSON_AddItemToArray(slots, cJSON_CreateNull());
            continue;
        }
        cJSON *item = cJSON_CreateObject();
        if (!item) { cJSON_Delete(root); return; }
        cJSON_AddNumberToObject(item, "s", slot);
        cJSON_AddStringToObject(item, "a", status.slots[slot].avatar_id);
        cJSON_AddStringToObject(item, "h", status.slots[slot].sha256);
        cJSON_AddNumberToObject(item, "z", status.slots[slot].size);
        cJSON_AddNumberToObject(item, "g", status.slots[slot].generation);
        cJSON_AddItemToArray(slots, item);
    }
    char line[TX_LINE_MAX_LEN];
    if (cJSON_PrintPreallocated(root, line, sizeof(line) - 2, false)) {
        size_t n = strlen(line);
        line[n++] = '\n';
        line[n] = '\0';
        enqueue_tx_line(line, n);
    } else {
        ESP_LOGE(TAG, "素材状态序列化失败：应答超长或内存不足");
    }
    cJSON_Delete(root);
}

/* 板子没有接调试串口, {"type":"diag"} 让上位机直接读到播放链路等自检快照。 */
static void send_diag(void) {
    codex_sound_diag_t sound;
    codex_sound_get_diag(&sound);
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "diag");
    cJSON_AddStringToObject(root, "fw_ver", CODEX_LINK_FW_VERSION);
    cJSON *audio = cJSON_AddObjectToObject(root, "sound");
    if (audio) {
        cJSON_AddBoolToObject(audio, "started", sound.started);
        cJSON_AddBoolToObject(audio, "enabled", sound.enabled);
        cJSON_AddBoolToObject(audio, "running", sound.running);
        cJSON_AddNumberToObject(audio, "queue", sound.queue);
        cJSON_AddNumberToObject(audio, "plays", sound.plays);
        cJSON_AddNumberToObject(audio, "play_errors", sound.play_errors);
        cJSON_AddNumberToObject(audio, "finished", sound.finished);
        cJSON_AddNumberToObject(audio, "last_error", sound.last_error);
        cJSON_AddNumberToObject(audio, "last_event", sound.last_event);
        cJSON_AddNumberToObject(audio, "last_play_ms", sound.last_play_ms);
        cJSON_AddNumberToObject(audio, "tone_pipeline", sound.tone_pipeline);
        cJSON_AddNumberToObject(audio, "file_size", sound.file_size);
        cJSON_AddNumberToObject(audio, "volume", sound.volume);
        cJSON_AddNumberToObject(audio, "volume_max", sound.volume_max);
        cJSON_AddNumberToObject(audio, "pa_auto_mute", sound.pa_auto_mute);
        cJSON_AddNumberToObject(audio, "pa_port", sound.pa_port);
        cJSON_AddNumberToObject(audio, "pa_level", sound.pa_level);
        cJSON_AddNumberToObject(audio, "pa_mute_level", sound.pa_mute_level);
        cJSON_AddStringToObject(audio, "stream", sound.stream);
    }
    cJSON *rx = cJSON_AddObjectToObject(root, "rx");
    if (rx) {
        cJSON_AddNumberToObject(rx, "bytes", s_rx_stats.bytes);
        cJSON_AddNumberToObject(rx, "packets", s_rx_stats.packets);
        cJSON_AddNumberToObject(rx, "full", s_rx_stats.full);
        cJSON_AddNumberToObject(rx, "short", s_rx_stats.short_pkts);
        cJSON_AddNumberToObject(rx, "max", s_rx_stats.max_len);
        cJSON_AddNumberToObject(rx, "budget", s_rx_stats.budget_hits);
        cJSON *recent = cJSON_AddArrayToObject(rx, "recent");
        for (int i = 0; recent && i < RX_STATS_RECENT; ++i) {
            int k = (s_rx_stats.recent_next + i) % RX_STATS_RECENT;
            if (!s_rx_stats.recent_len[k]) continue;
            cJSON *pair = cJSON_CreateArray();
            if (!pair) break;
            cJSON_AddItemToArray(pair, cJSON_CreateNumber(s_rx_stats.recent_at[k]));
            cJSON_AddItemToArray(pair, cJSON_CreateNumber(s_rx_stats.recent_len[k]));
            cJSON_AddItemToArray(recent, pair);
        }
    }
    char line[TX_LINE_MAX_LEN];
    if (cJSON_PrintPreallocated(root, line, sizeof(line) - 2, false)) {
        size_t n = strlen(line);
        line[n++] = '\n';
        line[n] = '\0';
        enqueue_tx_line(line, n);
    }
    cJSON_Delete(root);
}

static void post_usage_event(int64_t total_tokens, int primary_percent,
                             int secondary_percent,
                             const char *primary_reset,
                             const char *secondary_reset,
                             const char *plan, bool plan_known,
                             int primary_window_minutes, bool tokens_only) {
    ui_event_t *ev = new_ui_event();
    if (!ev) {
        ESP_LOGE(TAG, "❌ Token 事件内存分配失败");
        return;
    }

    ev->kind = CODEX_FEED_TASK_DONE;
    ev->total_tokens = total_tokens;
    ev->primary_percent = primary_percent;
    ev->secondary_percent = secondary_percent;
    ev->primary_reset = dup_lv_text(primary_reset ? primary_reset : "--");
    ev->secondary_reset = dup_lv_text(secondary_reset ? secondary_reset : "--");
    ev->plan = dup_lv_text(plan);
    ev->plan_known = plan_known;
    ev->primary_window_minutes = primary_window_minutes;
    ev->update_usage = true;
    ev->tokens_only = tokens_only;
    ESP_LOGD(TAG, "📊 用量同步 total=%" PRId64 " primary=%d%%/%s secondary=%d%%/%s",
             total_tokens, primary_percent, primary_reset ? primary_reset : "--",
             secondary_percent, secondary_reset ? secondary_reset : "--");

    post_event_async(ev, "Token");
}

static void post_session_event(const char *model, const char *persona, const char *effort,
                               int window, bool workbuddy, const char *turn_credits, const char *remaining_credits,
                               bool balance_pending, int tps_tenths, const char *config_effort,
                               int fast_state) {
    ui_event_t *ev = new_ui_event();
    if (!ev) {
        ESP_LOGE(TAG, "❌ 会话状态事件内存分配失败");
        return;
    }

    ev->kind = CODEX_FEED_TASK_DONE;
    ev->workbuddy = workbuddy;
    ev->balance_pending = balance_pending;
    ev->context_window = window;
    strlcpy(ev->turn_credits, turn_credits, sizeof(ev->turn_credits));
    strlcpy(ev->remaining_credits, remaining_credits, sizeof(ev->remaining_credits));
    strlcpy(ev->codebuddy_persona, persona, sizeof(ev->codebuddy_persona));
    ev->session_model = dup_lv_text(model && model[0] ? model : "--");
    ev->session_effort = dup_lv_text(effort);
    ev->session_tps_tenths = tps_tenths;
    ev->config_effort = dup_lv_text(config_effort);
    ev->fast_state = fast_state;
    ev->update_session = true;
    ESP_LOGD(TAG, "📝 会话状态同步 model=%s effort=%s tps_tenths=%d",
             model ? model : "--", effort ? effort : "--", tps_tenths);
    if (workbuddy) ESP_LOGD(TAG, "WorkBuddy 本轮消耗 %s 剩余积分 %s",
                            *turn_credits ? turn_credits : "--", *remaining_credits ? remaining_credits : "--");

    post_event_async(ev, "会话状态");
}


static void post_dictation_reply_event(bool ok, int state) {
    ui_event_t *ev = new_ui_event();
    if (!ev) return;
    ev->kind = CODEX_FEED_TASK_DONE;
    ev->dictation_reply = true;
    ev->dictation_ok = ok;
    ev->dictation_state = state;
    post_event_async(ev, "听写应答");
}


/* JSON 布尔: true/false -> 1/0, 缺失或非布尔 -> fallback。 */
static int json_bool_or(const cJSON *root, const char *name, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (cJSON_IsTrue(item)) return 1;
    if (cJSON_IsFalse(item)) return 0;
    return fallback;
}

static int json_number_or(const cJSON *root, const char *name, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    return cJSON_IsNumber(item) ? item->valueint : fallback;
}

static int64_t json_i64_or(const cJSON *root, const char *name, int64_t fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    return cJSON_IsNumber(item) ? (int64_t)item->valuedouble : fallback;
}

static uint32_t json_color_or(const cJSON *root, const char *name,
                              uint32_t fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (cJSON_IsNumber(item)) {
        return (uint32_t)item->valuedouble & 0xFFFFFFu;
    }
    if (cJSON_IsString(item) && item->valuestring) {
        const char *s = item->valuestring;
        if (s[0] == '#') s++;
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
        unsigned value = 0;
        if (sscanf(s, "%x", &value) == 1) {
            return value & 0xFFFFFFu;
        }
    }
    return fallback;
}

static const char *json_string_or(const cJSON *root, const char *name,
                                  const char *fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    return cJSON_IsString(item) ? item->valuestring : fallback;
}

#define LOW_QUOTA_ALERT_PERCENT 20

/* 低额度提示只在跨过阈值时响一次。上位机每 30 秒会强制重发 token_count,
 * 若按当前值判断, 额度低于阈值期间会每分钟响一声直到周额度重置。
 * 只在收发任务调用; 额度回升到阈值以上后再次跌落才会重新提醒。 */
static bool s_low_quota_alerted;

static void play_quota_alert_if_needed(codex_provider_t provider,
                                       int primary_percent,
                                       int secondary_percent) {
    /* 与 update_usage 同口径：Gemini 仅按 secondary_percent 判断周额度，避免 5h 误触发。 */
    bool is_gemini = (provider == CODEX_PROVIDER_GEMINI);
    int weekly_percent = is_gemini ? secondary_percent
                                   : weekly_percent_from_raw(primary_percent,
                                                             secondary_percent);
    if (weekly_percent < 0) return;
    bool low = weekly_percent <= LOW_QUOTA_ALERT_PERCENT;
    if (low && !s_low_quota_alerted) {
        codex_sound_play(CODEX_SOUND_LOW_QUOTA);
    }
    s_low_quota_alerted = low;
}

#ifdef CONFIG_CHIPMOE_WEB_UPDATE
#include "chipmoe_web_update.h"
void chipmoe_web_reply(const char *line,unsigned len) { enqueue_tx_line(line,len); }
#if defined(CONFIG_CHIPMOE_TF_SYNC)
#include "workspace_tf_sync.h"
static uint8_t *s_tf_staging;
static size_t s_tf_received, s_tf_size;
static uint32_t s_tf_crc;
static bool s_tf_is_fw;
static int64_t s_tf_last_us;

static void tf_cancel_staging(void) {
    free(s_tf_staging);
    s_tf_staging = NULL;
    s_tf_received = s_tf_size = 0;
    s_tf_is_fw = false;
}

static void tf_finish_staging(void) {
    if (!s_tf_is_fw) {
        workspace_tf_sync_submit_chunk(s_tf_staging, s_tf_size, s_tf_crc);
        s_tf_staging = NULL;
        tf_cancel_staging();
        return;
    }
    if (workspace_cdc_crc32(s_tf_staging, s_tf_size) != s_tf_crc) {
        tf_cancel_staging();
        chipmoe_web_reply("ERR checksum\n", 13);
        return;
    }
    unsigned next = 0;
    char ack[32];
    if (web_write_binary(s_tf_staging, s_tf_size, &next))
        snprintf(ack, sizeof(ack), "TF OK %u\n", next);
    else
        strcpy(ack, "ERR io\n");
    tf_cancel_staging();
    chipmoe_web_reply(ack, strlen(ack));
}

static bool tf_handle_line(const char *line) {
    if (!strcmp(line, "COVERDESK?")) {
        /* AI 工作台绝不可回复 COVERDESK 1 400，否则 CoverDesk 桌面助手的
         * windows_hardware.recognize() 会将其误判为桌面时钟(desk)模式并反复断开，
         * 导致 GPT/Gemini/CodeBuddy 数据无法同步。改为立即回发 JSON hello，
         * 让上位机零延时准确识别为 AI 工作台。 */
        send_hello();
        return true;
    }
    if (strncmp(line, "TF ", 3)) return false;
    if (!strncmp(line, "TF PREPARE ", 11) || !strncmp(line, "TF FAT32 ", 9)) {
        chipmoe_web_reply("ERR changed\n", 12);
        return true;
    }
    bool firmware = !strncmp(line, "TF FWCHUNK ", 11);
    size_t size = 0;
    if (firmware) {
        unsigned offset = 0, length = 0;
        char extra = 0;
        if (sscanf(line + 11, "%8u %5u %8" SCNx32 " %c", &offset, &length, &s_tf_crc, &extra) != 3 ||
            !web_accept_binary(offset, length)) {
            chipmoe_web_reply("ERR chunk\n", 10);
            return true;
        }
        size = length;
    } else {
        size = workspace_tf_sync_command(line, s_rx_epoch, &s_tf_crc);
    }
    if (size) {
        tf_cancel_staging();
        s_tf_staging = malloc(size);
        if (!s_tf_staging) {
            chipmoe_web_reply("ERR memory\n", 11);
            return true;
        }
        s_tf_is_fw = firmware;
        s_tf_size = size;
        s_tf_received = 0;
        s_tf_last_us = esp_timer_get_time();
        chipmoe_web_reply("TF READY\n", 9);
    }
    return true;
}
#endif
#endif

static void handle_line(const char *line) {
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    if (tf_handle_line(line)) return;
#endif
    codex_provider_t cur_provider;
    unsigned cur_provider_epoch;
    spin_lock(&s_provider_lock);
    cur_provider = s_provider;
    cur_provider_epoch = s_provider_epoch;
    spin_unlock(&s_provider_lock);
    s_handle_provider_epoch = cur_provider_epoch;
    if (cur_provider_epoch != s_rx_provider_epoch) {
        s_rx_provider_epoch = cur_provider_epoch;
        s_low_quota_alerted = false;
        s_turn_active = false;
        s_turn_tool_calls = 0;
    }

    cJSON *root = cJSON_Parse(line);
    if (!root) {
        ESP_LOGW(TAG, "⚠️ JSON 解析失败: %.80s", line);
        return;
    }

    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "text");
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "v");
    const char *t = cJSON_IsString(type) ? type->valuestring : "";
#ifdef CONFIG_CHIPMOE_WEB_UPDATE
    if (!strncmp(t, "fw_", 3)) {
        web_command(t,root);
        cJSON_Delete(root);
        return;
    }
#endif
    if (t[0]) {
        extern void codex_udisk_set_host_installed(bool installed);
        codex_udisk_set_host_installed(true);
        if (!s_host_data_online) {
            s_host_data_online = true;
            ++s_host_online_seq;
        }
    }
    const char *msg = cJSON_IsString(text) ? text->valuestring : NULL;
    const char *provider_str = json_string_or(root, "provider", NULL);
    const char *time_text = json_string_or(root, "time", NULL);
    const char *project = json_string_or(root, "project", NULL);
    const char *project_icon = json_string_or(root, "project_icon", NULL);
    uint32_t project_color = json_color_or(root, "project_color", 0);
    bool has_usage_snapshot = cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(root, "total_tokens"));
    /* 严格平台隔离：在 Gemini 页面时，缺省 provider 或 provider="codex" 的 GPT 相关事件一律丢弃；
     * 在 ChatGPT 页面时，provider="gemini" 的谷歌事件一律丢弃。仅全局设备指令放行。 */
    bool is_global_cmd =
        strcmp(t, "set_voice_hotkey") == 0 ||
        strcmp(t, "ping") == 0 ||
        strcmp(t, "hello") == 0 ||
        strcmp(t, "diag") == 0 ||
        strncmp(t, "avatar_", 7) == 0 ||
        strcmp(t, "pet_avatar") == 0;
    if (!is_global_cmd) {
        if (strcmp(provider_str ? provider_str : "codex", codex_provider_id(cur_provider)) != 0) {
            cJSON_Delete(root);
            return;
        }
    }
    if (cJSON_IsNumber(version) && version->valueint != CODEX_LINK_PROTOCOL_VERSION) {
        ESP_LOGW(TAG, "⚠️ 协议版本不匹配: PC=%d 板端=%d",
                 version->valueint, CODEX_LINK_PROTOCOL_VERSION);
        codex_sound_play(CODEX_SOUND_ERROR);
        // 反向告警: PC 端 GUI 可据此提示用户刷固件 / 更新上位机
        char reply[CONTROL_LINE_MAX_LEN];
        int n = snprintf(reply, sizeof(reply),
                         "{\"type\":\"version_mismatch\",\"v\":%d,"
                         "\"board_v\":%d,\"pc_v\":%d}\n",
                         CODEX_LINK_PROTOCOL_VERSION,
                         CODEX_LINK_PROTOCOL_VERSION, version->valueint);
        if (n > 0 && (size_t)n < sizeof(reply)) {
            enqueue_tx_line(reply, (size_t)n);
        }
    }
    if (strcmp(t, "bubble") != 0 && strcmp(t, "ping") != 0 && strcmp(t, "control_status") != 0)
        ESP_LOGD(TAG, "📡 收到事件 type=%s text=%.40s", t, msg ? msg : "(空)");
    /* 用量快照统一在这里处理: 既覆盖随事件附带的快照, 也覆盖纯 token_count */
    if (has_usage_snapshot || strcmp(t, "token_count") == 0) {
        int primary_percent =
            json_number_or(root, "primary_percent", PERCENT_UNKNOWN);
        int secondary_percent =
            json_number_or(root, "secondary_percent", PERCENT_UNKNOWN);
        const cJSON *plan_item = cJSON_GetObjectItemCaseSensitive(root, "plan");
        post_usage_event(json_i64_or(root, "total_tokens", -1),
                         primary_percent,
                         secondary_percent,
                         json_string_or(root, "primary_reset", "--"),
                         json_string_or(root, "secondary_reset", "--"),
                         json_string_or(root, "plan", NULL),
                         cJSON_IsString(plan_item),
                         json_number_or(root, "primary_window_minutes", 0),
                         strcmp(t, "token_count") != 0 && !plan_item &&
                         !cJSON_GetObjectItemCaseSensitive(root, "primary_percent") &&
                         !cJSON_GetObjectItemCaseSensitive(root, "secondary_percent"));
        play_quota_alert_if_needed(cur_provider, primary_percent, secondary_percent);
    }

    if (cur_provider == CODEX_PROVIDER_CODEBUDDY && strcmp(t, "codebuddy_session") == 0) {
        ++s_codebuddy_epoch;
        s_turn_active = false;
        s_turn_tool_calls = 0;
        ui_event_t *ev = new_ui_event();
        if (ev) {
            ev->reset_codebuddy_session = true;
            ev->workbuddy = strcmp(json_string_or(root, "client", ""), "workbuddy") == 0;
            strlcpy(ev->turn_credits, json_string_or(root, "turn_credits", ""), sizeof(ev->turn_credits));
            strlcpy(ev->remaining_credits, json_string_or(root, "remaining_credits", ""), sizeof(ev->remaining_credits));
            ev->balance_pending = json_bool_or(root, "balance_pending", 0) == 1;
            post_event_async(ev, "CodeBuddy 会话");
        }
    } else if (cur_provider == CODEX_PROVIDER_GEMINI && strcmp(t, "gemini_tasks_reset") == 0) {
        ui_event_t *ev = new_ui_event();
        if (ev) {
            ev->task_state = CODEX_TASK_RESET;
            post_event_async(ev, "Gemini 项目重连");
        }
    } else if (cur_provider == CODEX_PROVIDER_GEMINI && strcmp(t, "gemini_task") == 0) {
        const char *key = json_string_or(root, "task_id", "");
        const char *state = json_string_or(root, "state", "");
        bool remove = strcmp(state, "remove") == 0;
        bool done = strcmp(state, "done") == 0;
        bool edit = strcmp(state, "edit") == 0;
        if (strlen(key) == 24 && (remove || ((done || edit || strcmp(state, "active") == 0) && project && msg && *msg))) {
            ui_event_t *ev = new_ui_event();
            if (ev) {
                strlcpy(ev->task_id, key, sizeof(ev->task_id));
                ev->detail_summary = dup_lv_text(json_string_or(root, "detail_summary", ""));
                ev->detail_rows = dup_lv_text(json_string_or(root, "detail_rows", ""));
                ev->task_state = remove ? CODEX_TASK_REMOVE : edit ? CODEX_TASK_EDIT : done ? CODEX_TASK_DONE : CODEX_TASK_ACTIVE;
                ev->title = dup_lv_text(project);
                ev->body = dup_lv_text(msg);
                ev->time_text = dup_lv_text(time_text);
                ev->project_color = project_color;
                int elapsed = json_number_or(root, "elapsed", 0);
                ev->task_elapsed = elapsed > 0 ? (uint32_t)elapsed : 0;
                if (edit) {
                    ev->kind = CODEX_FEED_TOOL;
                    ev->change_state = true;
                    ev->next_state = CODEX_PET_STATE_RUNNING;
                    ev->mjpg_override = dup_lv_text("create");
                } else if (ev->task_state == CODEX_TASK_ACTIVE) {
                    ev->kind = CODEX_FEED_TOOL;
                    ev->change_state = true;
                    ev->next_state = CODEX_PET_STATE_RUNNING_RIGHT;
                }
                post_event_async(ev, "Gemini 项目任务");
            }
        }
    } else if (cur_provider == CODEX_PROVIDER_GEMINI && strcmp(t, "gemini_progress") == 0 && msg && *msg) {
        ui_event_t *ev = new_ui_event();
        if (ev) {
            ev->kind = CODEX_FEED_PROGRESS;
            ev->body = dup_lv_text(msg);
            ev->time_text = dup_lv_text(time_text);
            ev->add_card = ev->body != NULL;
            post_event_async(ev, "Gemini 工作进度");
        }
    } else if (strcmp(t, "user_message") == 0) {
        /* 提问只驱动人物和听写状态，避免隐私剥离后的空正文建空卡。 */
        post_ui_event_live(CODEX_FEED_USER, NULL, NULL, false, true,
                           CODEX_PET_STATE_WAITING, "user",
                           "收到提问，开始思考", time_text,
                           NULL, project_color, NULL, false,
                           true, CODEX_LIVE_CLEAR_ACTION, NULL,
                           "收到提问，开始思考", 0x10B981);
    } else if (strcmp(t, "agent_message") == 0 ||
               (cur_provider == CODEX_PROVIDER_CODEX &&
                (strcmp(t, "codex_final_reply") == 0 || strcmp(t, "codex_progress_message") == 0))) {
        bool show_reply = cur_provider == CODEX_PROVIDER_CODEX &&
                          strcmp(t, "agent_message") != 0 && msg && *msg;
        codex_sound_play(CODEX_SOUND_MESSAGE);
        /* 轮次进行中的过程说明保持 progress 推进态，避免过早播放 complete；独立回复则进 REVIEW */
        codex_pet_state_t msg_state = s_turn_active
            ? CODEX_PET_STATE_RUNNING_RIGHT
            : CODEX_PET_STATE_REVIEW;
        bool is_gemini = (cur_provider == CODEX_PROVIDER_GEMINI);
        const char *fallback_title = codex_provider_title(cur_provider);
        const char *bubble_txt = cur_provider == CODEX_PROVIDER_CODEBUDDY ? "CodeBuddy 回复" : is_gemini
            ? (s_turn_active ? "Gemini 同步进展" : "Gemini 已返回回复")
            : (s_turn_active ? "Codex 同步进展" : "Codex 已返回回复");
        post_ui_event(CODEX_FEED_AGENT,
                      project && project[0] ? project : fallback_title,
                      show_reply ? msg : NULL, show_reply, true,
                      msg_state, "agent",
                      bubble_txt, time_text,
                      project_icon, project_color);
    } else if (strcmp(t, "reasoning") == 0) {
        codex_sound_play(CODEX_SOUND_WORKING);
        const char *body = msg ? msg : "正在思考";
        const char *phase_txt = body;
        if (strncmp(phase_txt, "思考: ", 8) == 0) phase_txt += 8;
        post_ui_event_live(CODEX_FEED_AGENT, "思考",
                           body, false, true,
                           CODEX_PET_STATE_WAITING, "thinking",
                           body, time_text,
                           project_icon, project_color, NULL, false,
                           true, CODEX_LIVE_PHASE, NULL,
                           phase_txt, 0);
    } else if (strcmp(t, "function_call") == 0) {
        codex_sound_play(CODEX_SOUND_WORKING);
        s_turn_tool_calls++;
        const char *body = msg ? msg : "正在运行";
        codex_pet_state_t tool_state = CODEX_PET_STATE_RUNNING;
        const char *act_tag = ">_";
        const char *act_txt = body;
        bool is_create = (strstr(body, "write") || strstr(body, "edit") ||
                          strstr(body, "patch") || strstr(body, "create") ||
                          strstr(body, "写入") || strstr(body, "修改") ||
                          strstr(body, "编辑") || strstr(body, "创建"));
        if (strstr(body, "图片") || strstr(body, "image")) {
            tool_state = CODEX_PET_STATE_RUNNING_LEFT;
            act_tag = "图";
        } else if (is_create) {
            act_tag = "改";
        } else if (strstr(body, "search") || strstr(body, "grep") || strstr(body, "find") ||
                   strstr(body, "read") ||
                   strstr(body, "搜索") || strstr(body, "查找") ||
                   strstr(body, "查看") || strstr(body, "读取")) {
            tool_state = CODEX_PET_STATE_RUNNING_LEFT;
            act_tag = "查";
        } else if (strstr(body, "wait") || strstr(body, "sleep") ||
                   strstr(body, "plan") || strstr(body, "compact") ||
                   strstr(body, "等待") || strstr(body, "整理") ||
                   strstr(body, "计划") || strstr(body, "推进")) {
            tool_state = CODEX_PET_STATE_RUNNING_RIGHT;
            act_tag = "等";
        }
        /* 第 2 行已有 [>_] 徽章，剥掉冗余 "执行: " 前缀让命令行更贴近桌面端排版 */
        if (strncmp(act_txt, "执行: ", 8) == 0) act_txt += 8;
        else if (strncmp(act_txt, "正在查看: ", 14) == 0) act_txt += 14;
        else if (strncmp(act_txt, "正在编辑: ", 14) == 0) act_txt += 14;
        else if (strncmp(act_txt, "正在编译: ", 14) == 0) act_txt += 14;
        post_ui_event_live(CODEX_FEED_TOOL, "工具",
                           body, false, true,
                           tool_state, "thinking",
                           body, time_text,
                           project_icon, project_color,
                           is_create ? "create" : NULL, false,
                           true, CODEX_LIVE_ACTION, act_tag,
                           act_txt, 0);
    } else if (strcmp(t, "tool_result") == 0) {
        int ok = json_bool_or(root, "ok", 1);
        if (ok == 0) {
            codex_sound_play(CODEX_SOUND_ERROR);
            post_ui_event_live(CODEX_FEED_FAILED, "工具出错",
                               msg ? msg : "命令执行失败，准备排查", false, true,
                               CODEX_PET_STATE_FAILED, "error",
                               msg ? msg : "执行出错，准备重试", time_text,
                               project_icon, project_color, NULL, false,
                               true, CODEX_LIVE_RESULT_ERR, "!",
                               msg ? msg : "命令执行失败", 0xEF4444);
        } else {
            /* 工具正常返回处于任务推进中，使用 progress，并把实时条徽章切绿 ✓ */
            post_ui_event_live(CODEX_FEED_TOOL, "工具返回",
                               msg ? msg : "工具已返回结果", false, true,
                               CODEX_PET_STATE_RUNNING_RIGHT, "thinking",
                               "正在整理结果", time_text,
                               project_icon, project_color, NULL, false,
                               true, CODEX_LIVE_RESULT_OK, "✓",
                               NULL, 0x10B981);
        }
    } else if (strcmp(t, "await_user") == 0) {
        codex_sound_play(CODEX_SOUND_MESSAGE);
        post_ui_event_live(CODEX_FEED_AGENT, "等待确认",
                           msg ? msg : "需要你的回复或确认", false, true,
                           CODEX_PET_STATE_REVIEW, "system",
                           msg ? msg : "等待你的确认", time_text,
                           project_icon, project_color,
                           NULL, true,
                           true, CODEX_LIVE_CLEAR_ACTION, NULL,
                           msg ? msg : "等待你的确认", 0xD97706);
    } else if (strcmp(t, "task_started") == 0) {
        s_turn_active = true;
        s_turn_tool_calls = 0;
        codex_sound_play(CODEX_SOUND_WORKING);
        post_ui_event_live(CODEX_FEED_TASK_START, "任务", "新任务已开始",
                           false, true, CODEX_PET_STATE_WAVING, "thinking",
                           "正在准备", time_text,
                           project_icon, project_color, NULL, false,
                           true, CODEX_LIVE_CLEAR_ACTION, NULL,
                           "新任务已开始，准备执行", 0);
    } else if (strcmp(t, "task_complete") == 0) {
        /* 复杂任务（调用过 ≥2 次工具）播 celebrate 庆祝，轻任务播 complete，播完后均自动衔接 await_user */
        codex_pet_state_t done_state = (s_turn_tool_calls >= 2)
            ? CODEX_PET_STATE_JUMPING
            : CODEX_PET_STATE_REVIEW;
        s_turn_active = false;
        s_turn_tool_calls = 0;
        codex_sound_play(CODEX_SOUND_SUCCESS);
        const char *done = cur_provider == CODEX_PROVIDER_CODEBUDDY ? "本轮回复结束" : "任务已完成";
        post_ui_event_live(CODEX_FEED_TASK_DONE, "完成", done,
                           false, true, done_state, "system",
                           done, time_text,
                           project_icon, project_color, NULL, false,
                           true, CODEX_LIVE_CLEAR_ACTION, NULL,
                           cur_provider == CODEX_PROVIDER_CODEBUDDY ? done : "✓ 任务已完成，等待下一步", 0x10B981);
    } else if (strcmp(t, "failed") == 0) {
        s_turn_active = false;
        codex_sound_play(CODEX_SOUND_ERROR);
        post_ui_event_live(CODEX_FEED_FAILED, "出错",
                           msg ? msg : "任务执行失败", false, true,
                           CODEX_PET_STATE_FAILED, "error",
                           msg ? msg : "请查看电脑端日志", time_text,
                           project_icon, project_color, NULL, false,
                           true, CODEX_LIVE_PHASE, NULL,
                           msg ? msg : "任务执行失败", 0xEF4444);
    } else if (strcmp(t, "set_voice_hotkey") == 0) {
#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
        int mod = json_number_or(root, "mod", 0x03);
        int key = json_number_or(root, "key", 0x07);
        if (mod == 0x0B && key == 0x00) {
            /* 忽略旧版上位机默认下发的 Ctrl+Win+Shift，保持 ChatGPT 语音快捷键 Ctrl+Shift+D */
            ESP_LOGI(TAG, "⌨️ 保留默认 ChatGPT 语音快捷键: mod=0x%02x key=0x%02x (Ctrl+Shift+D)",
                     (unsigned)s_hid_voice_mod, (unsigned)s_hid_voice_key);
        } else if (mod >= 0 && mod <= 255 && key >= 0 && key <= 255 && (mod != 0 || key != 0)) {
            s_hid_voice_mod = (uint8_t)mod;
            s_hid_voice_key = (uint8_t)key;
            ESP_LOGI(TAG, "⌨️ 语音快捷键已更新: mod=0x%02x key=0x%02x (%s)",
                     (unsigned)s_hid_voice_mod, (unsigned)s_hid_voice_key,
                     json_string_or(root, "label", "--"));
        }
#endif
    } else if (strcmp(t, "token_count") == 0) {
        // 用量快照已在上方统一处理
    } else if (strcmp(t, "dictation_set") == 0) {
        post_dictation_reply_event(json_bool_or(root, "ok", 0) == 1,
                                   json_bool_or(root, "on", -1));
    } else if (strcmp(t, "control_status") == 0 || strcmp(t, "control_result") == 0) {
        ui_event_t *ev = new_ui_event();
        if (ev) {
            ev->control_update = true;
            ev->control_result = strcmp(t, "control_result") == 0;
            ev->control_ok = json_bool_or(root, "ok", 0) == 1;
            ev->control_available = json_bool_or(root, "available", 0) == 1;
            ev->control_request_id = (uint32_t)json_i64_or(root, "request_id", 0);
            strlcpy(ev->control_context, json_string_or(root, "context", ""), sizeof(ev->control_context));
            strlcpy(ev->request_context, json_string_or(root, "request_context", ""), sizeof(ev->request_context));
            ev->session_model = dup_lv_text(json_string_or(root, "model", "--"));
            ev->session_effort = dup_lv_text(json_string_or(root, "effort_label", "--"));
            ev->body = dup_lv_text(json_string_or(root, "error", ""));
            ev->fast_state = json_bool_or(root, "fast", -1);
            post_event_async(ev, "桌面控制状态");
        }
    } else if (strcmp(t, "fast_set") == 0 || strcmp(t, "effort_set") == 0) {
        ESP_LOGW(TAG, "忽略没有请求编号的旧控制应答");
    } else if (strcmp(t, "session_status") == 0) {
        /* tps 用一位小数传输, 板端不做浮点格式化。 */
        char context[24] = "--";
        int window = json_number_or(root, "context_window", 0);
        if (window >= 1000000 && window % 1000000 == 0) snprintf(context, sizeof(context), "%dM", window / 1000000);
        else if (window >= 1000 && window % 1000 == 0) snprintf(context, sizeof(context), "%dK", window / 1000);
        else if (window > 0) snprintf(context, sizeof(context), "%d", window);
        post_session_event(json_string_or(root, "model", NULL), json_string_or(root, "persona", ""),
                           cur_provider == CODEX_PROVIDER_CODEBUDDY ? context : json_string_or(root, "effort", NULL),
                           window, strcmp(json_string_or(root, "client", ""), "workbuddy") == 0,
                           json_string_or(root, "turn_credits", ""),
                           json_string_or(root, "remaining_credits", ""),
                           json_bool_or(root, "balance_pending", 0) == 1,
                           json_number_or(root, "tps_tenths", -1),
                           json_string_or(root, "config_effort", NULL),
                           json_bool_or(root, "fast", -1));
    } else if (strcmp(t, "pet_avatar") == 0) {
        const char *avatar = json_string_or(root, "avatar", "codex");
        bool builtin = strcmp(json_string_or(root, "source", "dynamic"), "builtin") == 0;
        if (json_bool_or(root, "ack", 0) == 1) {
            const codex_pet_package_header_t *stored = codex_pet_storage_active_header();
            esp_err_t err = ESP_ERR_NOT_FOUND;
            if (!builtin && stored && strcmp(stored->avatar_id, avatar) == 0) {
                /* 上位机每次连接都会对当前素材再发一次 ack; 屏幕上已经是这套
                 * 分区素材时直接确认, 不再整包重读 Flash、重新展开几 MB。 */
                lvgl_port_lock(0);
                bool showing = s_ui.pet && codex_pet_showing_external(s_ui.pet, avatar);
                lvgl_port_unlock();
                err = showing ? ESP_OK : apply_stored_avatar();
            } else {
                lvgl_port_lock(0);
                codex_pet_avatar_t id;
                bool ok = s_ui.pet && codex_pet_avatar_from_id(avatar, &id) && codex_pet_set_avatar(s_ui.pet, id);
                lvgl_port_unlock();
                err = ok ? ESP_OK : ESP_ERR_NOT_FOUND;
            }
            send_avatar_reply("avatar_selected", err == ESP_OK, err);
        } else {
            post_avatar_event(avatar, builtin);
        }
        codex_sound_play(CODEX_SOUND_AVATAR);
    } else if (strcmp(t, "avatar_status") == 0) {
        send_avatar_status();
    } else if (strcmp(t, "avatar_begin") == 0) {
        if (codex_pet_storage_is_receiving()) {
            codex_pet_storage_abort();
        }
        int64_t size = json_i64_or(root, "size", 0);
        esp_err_t err = size > 0 && (uint64_t)size <= SIZE_MAX
                            ? codex_pet_storage_begin(
                                  (size_t)size,
                                  json_string_or(root, "avatar", ""),
                                  json_string_or(root, "sha256", ""))
                            : ESP_ERR_INVALID_ARG;
        send_avatar_reply("avatar_ready", err == ESP_OK, err);
    } else if (strcmp(t, "avatar_commit") == 0) {
        codex_pet_storage_status_t previous;
        codex_pet_storage_get_status(&previous);
        esp_err_t err = codex_pet_storage_commit();
        if (err == ESP_OK) {
            err = apply_stored_avatar();
            if (err != ESP_OK) codex_pet_storage_restore_active(previous.active_slot);
        }
        send_avatar_reply("avatar_committed", err == ESP_OK, err);
        if (err == ESP_OK) {
            codex_sound_play(CODEX_SOUND_AVATAR);
        } else {
            codex_pet_storage_abort();
        }
    } else if (strcmp(t, "avatar_activate") == 0) {
        codex_pet_storage_status_t previous;
        codex_pet_storage_get_status(&previous);
        int64_t slot = json_i64_or(root, "slot", -1);
        esp_err_t err = (slot < 0 || slot > 1) ? ESP_ERR_INVALID_ARG : codex_pet_storage_activate(
            (int)slot, json_string_or(root, "avatar", ""),
            json_string_or(root, "sha256", ""));
        if (err == ESP_OK) {
            err = apply_stored_avatar();
            if (err != ESP_OK) codex_pet_storage_restore_active(previous.active_slot);
        }
        send_avatar_reply("avatar_activated", err == ESP_OK, err);
        if (err == ESP_OK) {
            codex_sound_play(CODEX_SOUND_AVATAR);
        }
    } else if (strcmp(t, "avatar_abort") == 0) {
        codex_pet_storage_abort();
        send_avatar_reply("avatar_aborted", true, ESP_OK);
    } else if (strcmp(t, "bubble") == 0) {
        // 伪打字机增量帧: 只更新气泡, 不动其他 UI / 宠物状态
        const char *role = json_string_or(root, "role", "thinking");
        if (msg && strcmp(role, "user") && strcmp(role, "agent") && strcmp(role, "assistant"))
            post_bubble_event(role, msg);
    } else if (strcmp(t, "diag") == 0) {
        send_diag();
    } else if (strcmp(t, "hello") == 0) {
        /* 上位机被强杀后 Windows 不一定把 DTR 拉低, 板端看不到重新连接的边沿就
         * 不会再发 hello; 上位机因此可以显式索要一次, 不必依赖线路重握手。
         * 本函数已在收发任务里, 直接入队即可。 */
        send_hello();
    } else if (strcmp(t, "ping") == 0) {
        /* 上位机保活心跳，静默忽略，避免 115200 调试串口刷屏阻塞。 */
    } else {
        ESP_LOGD(TAG, "🔍 忽略未知事件 type=%s", t);
    }

    cJSON_Delete(root);
}

typedef struct {
    char line[LINE_BUF_SIZE];
    size_t line_len;
    bool dropping_line;
    bool skip_lf;
} rx_line_state_t;

static rx_line_state_t s_rx_line_state = {0};
static size_t s_binary_discard_remaining;

static void process_rx_bytes(rx_line_state_t *st, const uint8_t *buf, size_t n) {
    if (!st || !buf || n == 0) return;

    for (size_t i = 0; i < n;) {
        if (s_rx_epoch != cdc_get_session(s_usb_id)) return;
        if (st->skip_lf) {
            st->skip_lf = false;
            if (buf[i] == '\n') {
                ++i;
                continue;
            }
        }
        if (s_binary_discard_remaining > 0) {
            size_t chunk = n - i;
            if (chunk > s_binary_discard_remaining) chunk = s_binary_discard_remaining;
            s_binary_discard_remaining -= chunk;
            i += chunk;
            continue;
        }
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        if (s_tf_staging) {
            size_t chunk = s_tf_size - s_tf_received;
            if (chunk > n - i) chunk = n - i;
            memcpy(s_tf_staging + s_tf_received, buf + i, chunk);
            s_tf_received += chunk;
            i += chunk;
            s_tf_last_us = esp_timer_get_time();
            if (s_tf_received == s_tf_size) tf_finish_staging();
            continue;
        }
#endif
        size_t remaining = codex_pet_storage_remaining();
        if (codex_pet_storage_is_receiving() && remaining > 0) {
            size_t chunk = n - i;
            if (chunk > remaining) chunk = remaining;
            esp_err_t err = codex_pet_storage_write(buf + i, chunk);
            i += chunk;
            if (err != ESP_OK) {
                s_binary_discard_remaining = remaining - chunk;
                codex_pet_storage_abort();
                send_avatar_reply("avatar_received", false, err);
            } else if (codex_pet_storage_remaining() == 0) {
                send_avatar_reply("avatar_received", true, ESP_OK);
                ESP_LOGI(TAG, "✅ 宠物素材二进制数据接收完成");
            }
            continue;
        }
        uint8_t c = buf[i];
        ++i;
        if (c == '\n' || c == '\r') {
            if (c == '\r') st->skip_lf = true;
            if (st->dropping_line) {
                ESP_LOGW(TAG, "⚠️ 丢弃超长事件行");
                st->dropping_line = false;
                st->line_len = 0;
            } else if (st->line_len > 0) {
                st->line[st->line_len] = 0;
                handle_line(st->line);
                st->line_len = 0;
            }
        } else if (!st->dropping_line && st->line_len < sizeof(st->line) - 1) {
            st->line[st->line_len++] = (char)c;
        } else {
            st->dropping_line = true;
            st->line_len = 0;
        }
    }
}

#include "codex_link_jieli.inc"

static void set_link_ui(const codex_link_ui_t *ui, bool log_update) {
    if (!ui) {
        memset(&s_ui, 0, sizeof(s_ui));
        return;
    }
    s_ui = *ui;
    refresh_fast_label();
    if (log_update) ESP_LOGI(TAG, "✅ UI 目标已刷新");
}

void codex_link_update_ui(const codex_link_ui_t *ui) {
    set_link_ui(ui, true);
}

static void pending_watchdog_cb(lv_timer_t *timer);

void codex_link_start(const codex_link_ui_t *ui) {
    set_link_ui(ui, false);
    if (s_started) return;
    s_boot_id = rand32();
    if (os_mutex_create(&s_tx_mutex) || os_sem_create(&s_rx_wakeup, 0)) {
        ESP_LOGE(TAG, "收发同步对象创建失败");
        return;
    }
    lv_timer_create(pending_watchdog_cb, 1000, NULL);
    lv_timer_create(ui_event_timer, 20, NULL);
    s_started = true;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    workspace_tf_sync_start();
#endif
    /* ⚠️ 优先级必须高于 LVGL 主任务(18)。本 SDK 是 FreeRTOS 语义 (os_cfg.h:
     * OS_LOWEST_PRIO=0, tskIDLE_PRIORITY=OS_LOWEST_PRIO), 数字越大优先级越高;
     * 而 OS_MUTEX 与 OS_SEM 同为 StaticSemaphore_t, 不能指望优先级继承。
     * 收发任务在 post_event_async()/apply_stored_avatar() 里要持 LVGL 全局锁,
     * 如果它低于 systimer(14)/app_core(15)/LVGL(18), 持锁期间一被抢占,
     * LVGL 主任务就会阻塞在这把锁上 —— 界面直接冻住。
     * 放在 19: 高于 LVGL, 低于 fb/lcd(20) 和音频(22+), 不挡显示刷新。 */
    /* 3072 字 = 12 KB: 队列全是正式消息时仍可能在本任务栈上代跑一次建卡布局,
     * 叠在 handle_line 的 1 KB 局部数组和 cJSON 之上, 8 KB 余量偏紧。 */
    if (thread_fork("codex_rx", 19, 3072, 0, &s_rx_task_handle, rx_task, NULL)) {
        s_started = false;
        ESP_LOGE(TAG, "收发任务创建失败");
        return;
    }
    ESP_LOGI(TAG, "协议 v5 收发任务已启动，栈空间 12288 字节");
}

/* 应答丢失时不能让待定态永久卡住: 每秒检查一次, 超时即回退并提示。
 * 在 LVGL 定时器上下文运行, 可直接改控件。 */
static void pending_watchdog_cb(lv_timer_t *timer) {
    (void)timer;
    int64_t now = esp_timer_get_time();
    if (s_control_epoch != s_session_epoch) {
        s_control_ready = s_fast_known = false;
        s_effort_pending = s_fast_pending = false;
        s_control_context[0] = '\0';
        s_control_epoch = s_session_epoch;
        refresh_session_model();
        refresh_effort_label();
        refresh_fast_label();
    }
    if (s_effort_pending && now - s_effort_pending_at_us >= CONTROL_PENDING_TIMEOUT_US) {
        s_effort_pending = false;
        s_control_ready = false;
        refresh_session_model();
        ESP_LOGW(TAG, "⚠️ 强度切换应答超时, 回退显示");
        codex_sound_play(CODEX_SOUND_ERROR);
        refresh_effort_label();
    }
    if (s_fast_pending && now - s_fast_pending_at_us >= CONTROL_PENDING_TIMEOUT_US) {
        s_fast_pending = false;
        s_control_ready = s_fast_known = false;
        refresh_session_model();
        ESP_LOGW(TAG, "快速模式应答超时，状态待重新确认");
        codex_sound_play(CODEX_SOUND_ERROR);
        apply_energy();
        refresh_fast_label();
    }
    if (s_quota_deadline_us && now >= s_quota_deadline_us) {
        s_quota_deadline_us = 0;
        if (s_ui.weekly_reset_label) lv_label_set_text(s_ui.weekly_reset_label, "刷新超时，点此重试");
    }
    if (s_dictation_pending && now - s_dictation_pending_at_us >= CONTROL_PENDING_TIMEOUT_US) {
        s_dictation_pending = false;
        ESP_LOGW(TAG, "⚠️ 听写应答超时");
        if (s_ui.bubble) codex_bubble_show(s_ui.bubble, "error", "听写状态未确认");
        codex_sound_play(CODEX_SOUND_ERROR);
    }
}

static void request_control(bool fast) {
    if (s_provider != CODEX_PROVIDER_CODEX) return;
    if (s_effort_pending || s_fast_pending) return;
    if (!s_control_ready || s_control_epoch != s_session_epoch) {
        const char sync[] = "{\"type\":\"control_sync\"}\n";
        enqueue_tx_line(sync, sizeof(sync) - 1);
        ESP_LOGW(TAG, "桌面控制状态未确认，已请求刷新，请稍后重试");
        return;
    }
    if (++s_control_request_id == 0) ++s_control_request_id;
    /* 控制请求约 110 字节, 与上游一致改用短缓冲。 */
    char line[CONTROL_LINE_MAX_LEN];
    int n = snprintf(line, sizeof(line),
                     "{\"type\":\"control_request\",\"request_id\":%u,\"context\":\"%s\",\"action\":\"%s\"}\n",
                     (unsigned)s_control_request_id, s_control_context,
                     fast ? "toggle_fast" : "cycle_effort");
    if (n <= 0 || (size_t)n >= sizeof(line) ||
        !enqueue_tx_line(line, (size_t)n)) {
        codex_sound_play(CODEX_SOUND_ERROR);
        return;
    }
    strlcpy(s_request_context, s_control_context, sizeof(s_request_context));
    s_fast_pending = fast;
    s_effort_pending = !fast;
    s_effort_pending_at_us = s_fast_pending_at_us = esp_timer_get_time();
    refresh_effort_label();
    refresh_fast_label();
    ESP_LOGI(TAG, "请求桌面控制：编号=%u，动作=%s", (unsigned)s_control_request_id,
             fast ? "切换快速模式" : "下一强度档位");
}

void codex_link_cycle_effort(void) {
    request_control(false);
}

void codex_link_toggle_fast(void) {
    request_control(true);
}

void codex_link_toggle_dictation(void) {
    if (s_provider == CODEX_PROVIDER_CODEBUDDY) return;
#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
    /* 硬件 USB HID 键盘直发可配置语音快捷键（默认 Ctrl+Win+Shift），不受桌面隔离/UIPI 限制。
     * 仅做 350ms 防抖与在途互斥，HID 送达后立刻翻转本地倾听态并解锁，确保再次点击可随时关闭。 */
    int64_t now = esp_timer_get_time();
    if (!s_started || s_dictation_pending ||
        (s_hid_voice_last_us && now - s_hid_voice_last_us < HID_VOICE_DEBOUNCE_US)) {
        return;
    }
    s_dictation_pending = true;
    s_dictation_pending_at_us = now;
    s_hid_voice_last_us = now;
    spin_lock(&s_provider_lock);
    s_hid_voice_epoch = s_session_epoch;
    s_hid_voice_provider = s_provider_epoch;
    s_hid_voice_done = false;
    s_hid_voice_failed = false;
    s_hid_voice_pending = true;
    spin_unlock(&s_provider_lock);
    os_sem_post(&s_rx_wakeup);
    return;
#else
    int64_t now = esp_timer_get_time();
    if (s_dictation_pending &&
        now - s_dictation_pending_at_us < CONTROL_PENDING_TIMEOUT_US) {
        return;
    }
    char line[CONTROL_LINE_MAX_LEN];
    int n = snprintf(line, sizeof(line),
                     "{\"type\":\"set_dictation\",\"action\":\"toggle\"}\n");
    if (n <= 0 || (size_t)n >= sizeof(line) ||
        !enqueue_tx_line(line, (size_t)n)) {
        codex_sound_play(CODEX_SOUND_ERROR);
        return;
    }
    s_dictation_pending = true;
    s_dictation_pending_at_us = now;
    ESP_LOGI(TAG, "⚙️ 请求%s", s_dictating ? "转录并发送" : "开始听写");
#endif
}

codex_provider_t codex_link_get_provider(void) {
    spin_lock(&s_provider_lock);
    codex_provider_t p = s_provider;
    spin_unlock(&s_provider_lock);
    return p;
}

void codex_link_set_provider(codex_provider_t provider) {
    unsigned next_epoch;
    spin_lock(&s_provider_lock);
    s_provider = provider;
    next_epoch = ++s_provider_epoch;
#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
    s_hid_voice_pending = false;
    s_hid_voice_done = false;
    s_hid_voice_failed = false;
#endif
    spin_unlock(&s_provider_lock);
    if (s_dictating) {
        s_dictating = false;
        codex_gpt_mjpg_set_listening(false);
    }
    s_usb_mic_close_at_us = 0;
    s_dictation_pending = false;
    s_quota_deadline_us = 0;
    s_control_ready = false;
    s_fast_known = false;
    s_fast = false;
    s_session_fast_known = false;
    s_session_fast = false;
    s_effort_pending = false;
    s_fast_pending = false;
    s_current_model[0] = '\0';
    s_current_effort[0] = '\0';
    s_control_effort[0] = '\0';
    char line[CONTROL_LINE_MAX_LEN];
    int n = snprintf(line, sizeof(line),
                     "{\"type\":\"select_provider\",\"provider\":\"%s\"}\n",
                     codex_provider_id(provider));
    if (n > 0 && (size_t)n < sizeof(line)) {
        enqueue_tx_line(line, (size_t)n);
    }
    ESP_LOGI(TAG, "🔀 切换 AI 平台 -> %s (epoch=%u)",
             codex_provider_title(provider),
             next_epoch);
}

void codex_link_request_quota_refresh(void) {
    if (s_provider == CODEX_PROVIDER_CODEBUDDY) return;
    /* 递增刷新代次，确保点屏显示「同步中…」后即使额度百分比未变也会刷新还原重置文案 */
    const char *prov = codex_provider_id(s_provider);
    char req[CONTROL_LINE_MAX_LEN];
    int n = snprintf(req, sizeof(req),
                     "{\"type\":\"refresh_quota\",\"provider\":\"%s\"}\n", prov);
    bool online = s_host_online && s_host_data_online;
    ++s_usage_refresh_gen;
    if (!online || n <= 0 || (size_t)n >= sizeof(req) || !enqueue_tx_line(req, (size_t)n)) {
        s_quota_deadline_us = 0;
        if (s_ui.weekly_reset_label)
            lv_label_set_text(s_ui.weekly_reset_label, online ? "发送失败，点此重试" : "主机未连接");
        codex_sound_play(CODEX_SOUND_ERROR);
        return;
    }
    s_quota_deadline_us = esp_timer_get_time() + CONTROL_PENDING_TIMEOUT_US;
    if (s_ui.weekly_reset_label) lv_label_set_text(s_ui.weekly_reset_label, "同步中…");
    codex_sound_play(CODEX_SOUND_CONNECT);
    ESP_LOGI(TAG, "🔄 已向主机请求刷新 %s 额度 (gen=%u)",
             prov, (unsigned)s_usage_refresh_gen);
}
