/* SPDX-License-Identifier: Apache-2.0
 * Codex Pet 1280×452 横屏：
 *   - 开机双公司 Logo 选择页（OpenAI/ChatGPT 与 Google/Gemini，5 秒倒计时自动进入上次选择）
 *   - 工作台页：左侧 400×400 原生角色动画 + 品牌头 + 快捷按钮，右侧顶部仪表卡 + 消息中心
 *   - Gemini (Antigravity) 模式支持 Gemini Models 与 Claude/GPT Models 双组四项额度展示
 */

#include "app_config.h"

#ifdef USE_LVGL_V9_UI_DEMO

#include "lvgl.h"
#include "codex_pet.h"
#include "codex_gpt_mjpg.h"
#include "codex_bubble.h"
#include "codex_feed.h"
#include "codex_theme.h"
#include "codex_link.h"
#include "codex_pet_assets.h"
#include "codex_pet_font.h"
#include "codex_quota_bar.h"
#include "codex_sound.h"
#include "esp_timer.h"
#include "syscfg/syscfg_id.h"
#include "user_cfg_id.h"
#include <stdio.h>
#include <string.h>

extern void devkit_backlight_set_percent(uint8_t percent);

/* 两个常驻页面：开机双 Logo 选择页 & 助手工作台页 */
static lv_obj_t *s_launcher_screen = NULL;
static lv_obj_t *s_workspace_screen = NULL;
static lv_obj_t *s_launcher_hint = NULL;
static const codex_theme_t *s_theme = &codex_theme_gpt;
static bool s_theme_applied;
static bool s_workbuddy_layout;
static lv_obj_t *s_card_gpt = NULL;
static lv_obj_t *s_card_gemini = NULL;
static lv_obj_t *s_card_codebuddy;
static lv_obj_t *s_buddy_card_logo;
static lv_obj_t *s_buddy_card_title;
static lv_obj_t *s_badge_codebuddy_last;
static lv_obj_t *s_badge_gpt_last = NULL;
static lv_obj_t *s_badge_gemini_last = NULL;
static lv_timer_t *s_boot_timer = NULL;
static int s_boot_countdown = 5;
static codex_provider_t s_saved_provider = CODEX_PROVIDER_CODEX;
static codex_provider_t s_active_provider = CODEX_PROVIDER_CODEX;

/* 工作台左侧与顶栏控件 */
static lv_obj_t *s_left_panel = NULL;
static lv_obj_t *s_right_panel = NULL;
static lv_obj_t *s_top_card = NULL;
static lv_obj_t *s_top_sep = NULL;
static lv_obj_t *s_tok_lbl = NULL;
static lv_obj_t *s_effort_button = NULL;
static lv_obj_t *s_pet = NULL;
static lv_obj_t *s_feed = NULL;
static lv_obj_t *s_bubble = NULL;
static lv_obj_t *s_sound_button = NULL;
static lv_obj_t *s_sound_icon = NULL;
static lv_obj_t *s_bl_button = NULL;
static lv_obj_t *s_switch_button = NULL;
static lv_obj_t *s_logo_icon = NULL;
static lv_obj_t *s_logo_mark = NULL;
static lv_obj_t *s_title_label = NULL;
static lv_obj_t *s_plan_chip = NULL;
static lv_obj_t *s_plan_label = NULL;

/* 亮度 / 音量滑条弹出浮层（点对应图标展开，点空白处关闭） */
typedef enum {
    CTRL_POPOVER_NONE = 0,
    CTRL_POPOVER_BRIGHTNESS,
    CTRL_POPOVER_VOLUME,
} ctrl_popover_mode_t;

static ctrl_popover_mode_t s_ctrl_mode = CTRL_POPOVER_NONE;
static lv_obj_t *s_ctrl_backdrop = NULL;
static lv_obj_t *s_ctrl_popover = NULL;
static lv_obj_t *s_ctrl_title_label = NULL;
static lv_obj_t *s_ctrl_val_label = NULL;
static lv_obj_t *s_ctrl_slider = NULL;
static uint8_t s_bl_percent = 65; /* 开机默认 65% */

/* 右上仪表卡控件（Codex 与 Antigravity 共用左区，右区按模式切换） */
static lv_obj_t *s_left_col = NULL;
static lv_obj_t *s_token_total = NULL;
static lv_obj_t *s_context_bar;
static lv_obj_t *s_context_chip;
static lv_obj_t *s_model_caption;
static lv_obj_t *s_credit_separator;
static int s_context_window;
static lv_obj_t *s_balance_status;
static int64_t s_token_target = -1;
static int64_t s_token_shown = -1;
static int64_t s_token_start;
static lv_obj_t *s_session_model_label = NULL;
static lv_obj_t *s_session_effort_label = NULL;
static lv_obj_t *s_fast_button = NULL;
static lv_obj_t *s_fast_icon = NULL;

/* 右侧额度区（双额度走方案 A 同行双条，单周额度恢复经典上文字+下满宽进度条） */
static lv_obj_t *s_quota_wrap = NULL;
typedef struct {
    lv_obj_t *caption;
    lv_obj_t *value;
    lv_obj_t *bar;
    lv_obj_t *scale;
    uint64_t full_cents;
} credit_meter_t;

static lv_obj_t *s_credit_panel;
static credit_meter_t s_balance_meter;
static lv_obj_t *s_bill, *s_bill_icon, *s_bill_value, *s_bill_unit;
static lv_image_dsc_t s_role_logo;
static uint8_t s_role_pixels[48 * 48 * 4] __attribute__((aligned(4)));

/* 从绿色底图恢复白色标志的覆盖率，保留原图边缘的 Alpha。 */
static void tint_workbuddy_logo(uint32_t accent)
{
    const uint8_t *src = workbuddy_logo_48.data;
    lv_image_cache_drop(&s_role_logo);
    s_role_logo = workbuddy_logo_48;
    s_role_logo.data = s_role_pixels;
    for (size_t i = 0; i < sizeof(s_role_pixels); i += 4) {
        unsigned white = src[i + 2] > 14 ? (src[i + 2] - 14) * 255u / 241 : 0;
        for (unsigned channel = 0; channel < 3; ++channel) {
            unsigned base = (accent >> (8 * channel)) & 255;
            s_role_pixels[i + channel] = base + (255 - base) * white / 255;
        }
        s_role_pixels[i + 3] = src[i + 3];
    }
    if (s_logo_mark) lv_obj_invalidate(s_logo_mark);
}
static void set_workbuddy_usage(bool workbuddy, const char *credits, const char *balance, bool balance_pending);
static lv_obj_t *s_weekly_quota_cell = NULL;
static lv_obj_t *s_weekly_top_row = NULL;
static lv_obj_t *s_weekly_caption_label = NULL;
static lv_obj_t *s_weekly_quota_bar = NULL;
static lv_obj_t *s_weekly_quota_label = NULL;
static lv_obj_t *s_weekly_reset_label = NULL;
static lv_obj_t *s_five_quota_cell = NULL;
static lv_obj_t *s_five_caption_label = NULL;
static lv_obj_t *s_five_quota_bar = NULL;
static lv_obj_t *s_five_quota_label = NULL;
static lv_obj_t *s_five_reset_label = NULL;
static int s_quota_dual_mode = -1;

static codex_link_ui_t s_link_ui = {0};

/* 固件内置字体。 */
extern const lv_font_t *codex_font_small;
extern const lv_font_t *codex_font_big;
extern const lv_font_t *codex_font_normal;

static const lv_font_t *font_small(void)
{
#if LV_FONT_MONTSERRAT_20
    return codex_font_small ? codex_font_small : &lv_font_montserrat_20;
#else
    return codex_font_small ? codex_font_small : LV_FONT_DEFAULT;
#endif
}

static const lv_font_t *font_small_numeric(void)
{
#if LV_FONT_MONTSERRAT_18
    return &lv_font_montserrat_18;
#else
    return LV_FONT_DEFAULT;
#endif
}

static const lv_font_t *font_big(void)
{
    return codex_font_big ? codex_font_big : font_small();
}

static codex_provider_t load_saved_provider(void)
{
#ifdef CONFIG_AI_LOCKED_PROVIDER
    return CONFIG_AI_LOCKED_PROVIDER;
#else
    uint8_t val = 0;
    int ret = syscfg_read(CFG_CODEX_PROVIDER_MODE, &val, sizeof(val));
    if (ret == (int)sizeof(val) && val <= (uint8_t)CODEX_PROVIDER_CODEBUDDY) {
        return (codex_provider_t)val;
    }
    return CODEX_PROVIDER_CODEX;
#endif
}

static void save_provider_choice(codex_provider_t provider)
{
    s_saved_provider = provider;
    uint8_t val = (uint8_t)provider;
    syscfg_write(CFG_CODEX_PROVIDER_MODE, &val, sizeof(val));
}

/* Render into a persistent buffer so counting does not allocate a string each frame. */
static void show_token_value(lv_obj_t *label, int64_t value)
{
    static char digits[32];
    char *end = digits + sizeof(digits) - 1;
    *end = 0;
    s_token_shown = value;
    const lv_font_t *font = value >= 1000000000000000LL ? font_small_numeric() : font_small();
    if (lv_obj_get_style_text_font(label, 0) != font) {
        lv_obj_set_style_text_font(label, font, 0);
        lv_obj_set_height(label, lv_font_get_line_height(font));
    }
    unsigned group = 0;
    do {
        if (group == 3) {
            *--end = ',';
            group = 0;
        }
        *--end = '0' + (char)(value % 10);
        value /= 10;
        ++group;
    } while (value);
    lv_label_set_text_static(label, end);
}

static void reset_token_display(void);

static void count_tokens_frame(void *label, int32_t phase)
{
    if (label != s_token_total) return;
    int64_t delta = s_token_target - s_token_start;
    /* Split the product to keep interpolation exact even for large 64-bit totals. */
    int64_t value = s_token_start + (delta / 1024) * phase + (delta % 1024) * phase / 1024;
    if (value != s_token_shown) show_token_value(label, value);
}

static void compact_tokens(char *out, size_t len, int64_t tokens)
{
    if (tokens < 0) {
        snprintf(out, len, "--");
        return;
    }
    int64_t unit = tokens >= 1000000 ? 1000000 : tokens >= 1000 ? 1000 : 1;
    const char *suffix = unit == 1000000 ? "M" : unit == 1000 ? "K" : "";
    unsigned tenth = (unsigned)((tokens % unit) * 10 / unit);
    if (tenth) snprintf(out, len, "%lld.%u%s", (long long)(tokens / unit), tenth, suffix);
    else snprintf(out, len, "%lld%s", (long long)(tokens / unit), suffix);
}

static void refresh_context_bar(void)
{
    if (!s_context_bar) return;
    bool visible = s_workbuddy_layout && s_context_window > 0 && s_token_target >= 0;
    lv_obj_set_flag(s_context_bar, LV_OBJ_FLAG_HIDDEN, !visible);
    if (s_context_chip && s_workbuddy_layout) {
        char used[32], capacity[20], caption[64];
        compact_tokens(used, sizeof(used), s_token_target);
        compact_tokens(capacity, sizeof(capacity), s_context_window > 0 ? s_context_window : -1);
        snprintf(caption, sizeof(caption), "%s / %s", used, capacity);
        if (strcmp(lv_label_get_text(s_context_chip), caption)) lv_label_set_text(s_context_chip, caption);
    }
    if (visible) {
        int64_t used = LV_MIN(s_token_target, s_context_window);
        lv_bar_set_value(s_context_bar, (int)(used * 1000 / s_context_window), LV_ANIM_OFF);
    }
}

void codex_ui_set_context_window(int window)
{
    s_context_window = window;
    refresh_context_bar();
}

void codex_ui_set_token_total(int64_t value)
{
    if (!s_token_total || value == s_token_target) return;
    if (value < 0) {
        reset_token_display();
        return;
    }
    lv_anim_delete(s_token_total, count_tokens_frame);
    bool snap = s_token_shown < 0 || value < s_token_target;
    s_token_target = value;
    refresh_context_bar();
    if (snap) {
        show_token_value(s_token_total, value);
        return;
    }

    s_token_start = s_token_shown;
    int64_t delta = value - s_token_start;
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, s_token_total);
    lv_anim_set_exec_cb(&anim, count_tokens_frame);
    lv_anim_set_values(&anim, 0, 1024);
    lv_anim_set_duration(&anim, delta < 32 ? (uint32_t)delta * 100 : 3200);
    if (!lv_anim_start(&anim)) show_token_value(s_token_total, value);
}

static void reset_token_display(void)
{
    if (!s_token_total) return;
    lv_anim_delete(s_token_total, count_tokens_frame);
    s_token_target = -1;
    s_token_shown = -1;
    refresh_context_bar();
    lv_obj_set_style_text_font(s_token_total, font_small(), 0);
    lv_label_set_text_static(s_token_total, "--");
}

static void apply_quota_layout(bool dual)
{
    /* 双额度（Gemini / ChatGPT Plus）：方案 A 同行双进度条；
     * 单周额度（如 ChatGPT Pro）：恢复经典上文字 + 下满宽进度条，在 88px 顶卡内居中舒展展示。 */
    if (!s_quota_wrap || !s_weekly_quota_cell || !s_weekly_top_row) return;
    lv_obj_set_style_pad_row(s_quota_wrap, dual ? 6 : 0, 0);
    int mode = dual ? 1 : 0;
    if (s_quota_dual_mode == mode) return;
    s_quota_dual_mode = mode;

    int32_t line_height = lv_font_get_line_height(font_small());
    int32_t top_row_h = LV_MAX(line_height, 32);
    if (dual) {
        lv_obj_add_flag(s_weekly_top_row, LV_OBJ_FLAG_HIDDEN);
        if (s_five_quota_cell) {
            lv_obj_set_size(s_five_quota_cell, LV_PCT(100), top_row_h);
        }
        lv_obj_set_size(s_weekly_quota_cell, LV_PCT(100), line_height);
        lv_obj_set_style_pad_row(s_weekly_quota_cell, 0, 0);
        lv_obj_set_style_pad_column(s_weekly_quota_cell, 8, 0);
        lv_obj_set_flex_flow(s_weekly_quota_cell, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(s_weekly_quota_cell, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_set_parent(s_weekly_caption_label, s_weekly_quota_cell);
        lv_obj_set_parent(s_weekly_quota_bar, s_weekly_quota_cell);
        lv_obj_set_parent(s_weekly_quota_label, s_weekly_quota_cell);
        lv_obj_set_parent(s_weekly_reset_label, s_weekly_quota_cell);

        lv_obj_set_size(s_weekly_caption_label, 44, line_height);
        lv_label_set_text(s_weekly_caption_label, "本周");

        lv_obj_set_width(s_weekly_quota_bar, 0);
        lv_obj_set_flex_grow(s_weekly_quota_bar, 1);

        lv_obj_set_size(s_weekly_quota_label, 54, line_height);
        lv_obj_set_style_text_align(s_weekly_quota_label, LV_TEXT_ALIGN_RIGHT, 0);

        lv_obj_set_size(s_weekly_reset_label, 108, line_height);
        lv_obj_set_flex_grow(s_weekly_reset_label, 0);
        lv_obj_set_style_text_align(s_weekly_reset_label, LV_TEXT_ALIGN_RIGHT, 0);

        lv_obj_move_to_index(s_weekly_caption_label, 0);
        lv_obj_move_to_index(s_weekly_quota_bar, 1);
        lv_obj_move_to_index(s_weekly_quota_label, 2);
        lv_obj_move_to_index(s_weekly_reset_label, 3);
    } else {
        lv_obj_set_size(s_weekly_quota_cell, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_row(s_weekly_quota_cell, 7, 0);
        lv_obj_set_style_pad_column(s_weekly_quota_cell, 0, 0);
        lv_obj_set_flex_flow(s_weekly_quota_cell, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_weekly_quota_cell, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_clear_flag(s_weekly_top_row, LV_OBJ_FLAG_HIDDEN);

        lv_obj_set_parent(s_weekly_caption_label, s_weekly_top_row);
        lv_obj_set_parent(s_weekly_reset_label, s_weekly_top_row);
        lv_obj_set_parent(s_weekly_quota_label, s_weekly_top_row);
        lv_obj_set_parent(s_weekly_quota_bar, s_weekly_quota_cell);

        lv_obj_set_size(s_weekly_caption_label, LV_SIZE_CONTENT, line_height);
        lv_label_set_text(s_weekly_caption_label, "本周剩余");

        lv_obj_set_size(s_weekly_reset_label, 0, line_height);
        lv_obj_set_flex_grow(s_weekly_reset_label, 1);
        lv_obj_set_style_text_align(s_weekly_reset_label, LV_TEXT_ALIGN_RIGHT, 0);

        lv_obj_set_size(s_weekly_quota_label, LV_SIZE_CONTENT, line_height);
        lv_obj_set_style_text_align(s_weekly_quota_label, LV_TEXT_ALIGN_RIGHT, 0);

        lv_obj_set_flex_grow(s_weekly_quota_bar, 0);
        lv_obj_set_width(s_weekly_quota_bar, LV_PCT(100));

        lv_obj_move_to_index(s_weekly_caption_label, 0);
        lv_obj_move_to_index(s_weekly_reset_label, 1);
        lv_obj_move_to_index(s_weekly_quota_label, 2);
        lv_obj_move_to_index(s_weekly_top_row, 0);
        lv_obj_move_to_index(s_weekly_quota_bar, 1);
    }
}

static void reset_quota_display(bool is_gemini)
{
    if (s_five_quota_bar) codex_quota_bar_set_value(s_five_quota_bar, 0);
    if (s_five_quota_label) lv_label_set_text(s_five_quota_label, "--");
    if (s_five_reset_label) lv_label_set_text(s_five_reset_label, is_gemini ? "待读取" : "");
    if (s_five_caption_label) lv_label_set_text(s_five_caption_label, "5h");
    if (s_five_quota_cell) {
        if (is_gemini) {
            /* Gemini 始终展示 5h + 本周两条进度条，避免未同步前右侧看似空白 */
            lv_obj_clear_flag(s_five_quota_cell, LV_OBJ_FLAG_HIDDEN);
            apply_quota_layout(true);
        } else {
            lv_obj_add_flag(s_five_quota_cell, LV_OBJ_FLAG_HIDDEN);
            apply_quota_layout(false);
        }
    }
    if (s_weekly_caption_label) lv_label_set_text(s_weekly_caption_label, is_gemini ? "本周" : "本周剩余");
    if (s_weekly_quota_bar) {
        codex_quota_bar_set_value(s_weekly_quota_bar, 0);
        codex_quota_bar_set_energy(s_weekly_quota_bar, 0, false);
    }
    if (s_five_quota_bar) {
        codex_quota_bar_set_energy(s_five_quota_bar, 0, false);
    }
    if (s_weekly_quota_label) lv_label_set_text(s_weekly_quota_label, "--");
    if (s_weekly_reset_label) lv_label_set_text(s_weekly_reset_label, is_gemini ? "点此同步" : "");
}

static void sync_codex_link_ui(void)
{
    s_link_ui = (codex_link_ui_t){
        .pet = s_pet,
        .feed = s_feed,
        .bubble = s_bubble,
        .token_total_label = s_token_total,
        .weekly_quota_bar = s_weekly_quota_bar,
        .weekly_quota_label = s_weekly_quota_label,
        .weekly_reset_label = s_weekly_reset_label,
        .five_quota_cell = s_five_quota_cell,
        .five_caption_label = s_five_caption_label,
        .five_quota_bar = s_five_quota_bar,
        .five_quota_label = s_five_quota_label,
        .five_reset_label = s_five_reset_label,
        .plan_label = s_plan_label,
        .set_workbuddy_usage = set_workbuddy_usage,
        .session_model_label = s_session_model_label,
        .session_effort_label = s_session_effort_label,
        .fast_icon = s_fast_icon,
        .logo_icon = s_logo_icon,
        .set_dual_quota = apply_quota_layout,
    };
    codex_link_update_ui(&s_link_ui);
}

static void refresh_sound_button(void)
{
    if (!s_sound_button || !s_sound_icon) return;
    bool enabled = codex_sound_is_enabled();
    uint32_t on_col = s_theme->pill_text;
    uint32_t off_bg = s_theme->btn_bg;
    uint32_t off_border = s_theme->btn_border;
    uint32_t off_icon = s_theme->text_sub;
    uint32_t pressed_bg = s_theme->btn_pressed;
    lv_obj_set_style_bg_color(s_sound_button,
                              lv_color_hex(enabled ? on_col : off_bg), 0);
    lv_obj_set_style_bg_color(s_sound_button, lv_color_hex(pressed_bg), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(s_sound_button,
                                  lv_color_hex(enabled ? on_col : off_border), 0);
    lv_image_set_src(s_sound_icon,
                     enabled ? &codex_sound_icon_on_28 : &codex_sound_icon_off_28);
    lv_obj_set_style_image_recolor(s_sound_icon,
                                  lv_color_hex(enabled ? 0xFFFFFF : off_icon), 0);
    lv_obj_set_style_image_recolor_opa(s_sound_icon, LV_OPA_COVER, 0);
}

static void close_ctrl_popover(void)
{
    s_ctrl_mode = CTRL_POPOVER_NONE;
    if (s_ctrl_backdrop) {
        lv_obj_add_flag(s_ctrl_backdrop, LV_OBJ_FLAG_HIDDEN);
    }
}

static void update_ctrl_popover_value(int val)
{
    if (!s_ctrl_val_label) return;
    if (s_ctrl_mode == CTRL_POPOVER_VOLUME && val <= 0) {
        lv_label_set_text(s_ctrl_val_label, "静音");
    } else {
        lv_label_set_text_fmt(s_ctrl_val_label, "%d%%", val);
    }
}

static void open_ctrl_popover(ctrl_popover_mode_t mode)
{
    if (!s_ctrl_backdrop || !s_ctrl_slider) return;
    if (s_ctrl_mode == mode && !lv_obj_has_flag(s_ctrl_backdrop, LV_OBJ_FLAG_HIDDEN)) {
        close_ctrl_popover();
        return;
    }
    s_ctrl_mode = mode;
    if (mode == CTRL_POPOVER_BRIGHTNESS) {
        if (s_ctrl_title_label) lv_label_set_text(s_ctrl_title_label, "屏幕亮度");
        lv_slider_set_range(s_ctrl_slider, 10, 100);
        lv_slider_set_value(s_ctrl_slider, s_bl_percent, LV_ANIM_OFF);
        update_ctrl_popover_value(s_bl_percent);
    } else {
        int vol = codex_sound_get_volume_percent();
        if (s_ctrl_title_label) lv_label_set_text(s_ctrl_title_label, "提示音量");
        lv_slider_set_range(s_ctrl_slider, 0, 100);
        lv_slider_set_value(s_ctrl_slider, vol, LV_ANIM_OFF);
        update_ctrl_popover_value(vol);
    }
    lv_obj_clear_flag(s_ctrl_backdrop, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ctrl_backdrop);
}

static void ctrl_backdrop_click_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    if (lv_event_get_target_obj(e) == s_ctrl_backdrop) {
        close_ctrl_popover();
    }
}

static void ctrl_slider_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_RELEASED) return;
    int val = (int)lv_slider_get_value(s_ctrl_slider);
    if (s_ctrl_mode == CTRL_POPOVER_BRIGHTNESS) {
        if (val < 10) val = 10;
        if (val > 100) val = 100;
        s_bl_percent = (uint8_t)val;
        devkit_backlight_set_percent(s_bl_percent);
        update_ctrl_popover_value(val);
    } else if (s_ctrl_mode == CTRL_POPOVER_VOLUME) {
        codex_sound_set_volume_percent(val);
        update_ctrl_popover_value(val);
        refresh_sound_button();
        if (code == LV_EVENT_RELEASED && val > 0) {
            codex_sound_play(CODEX_SOUND_CONNECT);
        }
    }
}

static void bl_button_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    open_ctrl_popover(CTRL_POPOVER_BRIGHTNESS);
}

static void effort_label_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    codex_link_cycle_effort();
}

static void fast_label_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    codex_link_toggle_fast();
}

static void quota_wrap_click_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    codex_link_request_quota_refresh();
}

typedef struct {
    uint32_t core, edge;
    uint16_t period;
    uint8_t phase;
} icon_glow_t;

static icon_glow_t s_logo_glow, s_fast_glow;

static void draw_icon_glow(lv_event_t *event)
{
    lv_obj_t *obj = lv_event_get_target_obj(event);
    const icon_glow_t *glow = lv_obj_get_user_data(obj);
    if (!glow->period) return;
    int phase = glow->phase;
    int strength = LV_MIN(255, LV_MIN(phase * 6, (255 - phase) * 3));
    if (strength == 0) return;

    lv_area_t bounds;
    lv_obj_get_coords(obj, &bounds);
    int cx = (bounds.x1 + bounds.x2 + 1) / 2;
    int cy = (bounds.y1 + bounds.y2 + 1) / 2;
    int limit = LV_MIN(lv_area_get_width(&bounds), lv_area_get_height(&bounds)) / 2 - 1;
    int radius = 4 + (limit - 4) * LV_MIN(phase, 176) / 176;

    /* 透明实心圆从外向内叠色；随时间只向外展开，到最大半径后原地淡出。 */
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_draw_rect_dsc_t disc;
    lv_draw_rect_dsc_init(&disc);
    disc.radius = LV_RADIUS_CIRCLE;
    lv_color_t core = lv_color_hex(glow->core), edge = lv_color_hex(glow->edge);
    for (int i = 0; i < 10; ++i) {
        int r = (radius * (10 - i) + 9) / 10;
        lv_area_t area = {cx - r, cy - r, cx + r - 1, cy + r - 1};
        disc.bg_opa = (18 + 6 * i) * strength / 255;
        disc.bg_color = lv_color_mix(core, edge, i * 255 / 9);
        lv_draw_rect(layer, &disc, &area);
    }
}

static void advance_icon_glow(void *obj, int32_t phase)
{
    icon_glow_t *glow = lv_obj_get_user_data(obj);
    glow->phase = (uint8_t)phase;
    lv_obj_invalidate(obj);
}

static void attach_icon_glow(lv_obj_t *obj, icon_glow_t *glow)
{
    *glow = (icon_glow_t){0};
    lv_obj_set_user_data(obj, glow);
    lv_obj_add_event_cb(obj, draw_icon_glow, LV_EVENT_DRAW_MAIN_END, NULL);
}

static void set_icon_glow(lv_obj_t *obj, uint16_t period, uint32_t core, uint32_t edge)
{
    icon_glow_t *glow = lv_obj_get_user_data(obj);
    if (glow->period == period && glow->core == core && glow->edge == edge) return;
    lv_anim_delete(obj, advance_icon_glow);
    *glow = (icon_glow_t){.period = period, .core = core, .edge = edge};
    lv_obj_invalidate(obj);
    if (!period) return;
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, obj);
    lv_anim_set_exec_cb(&anim, advance_icon_glow);
    lv_anim_set_values(&anim, 0, 255);
    lv_anim_set_duration(&anim, period);
    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&anim);
}

void codex_ui_set_voice_state(bool dictating, bool speaking)
{
    static lv_obj_t *s_last_icon = NULL;
    static int s_last_mode = -1;
    int mode = speaking ? 2 : (dictating ? 1 : 0);
    if (!s_logo_icon) {
        s_last_icon = NULL;
        s_last_mode = -1;
        return;
    }
    if (s_logo_icon == s_last_icon && mode == s_last_mode) return;
    s_last_icon = s_logo_icon;
    s_last_mode = mode;
    if (mode == 2) {
        lv_obj_set_style_bg_color(s_logo_icon, lv_color_hex(0xFEE2E2), 0);
        lv_obj_set_style_bg_opa(s_logo_icon, LV_OPA_60, 0);
        lv_obj_set_style_border_width(s_logo_icon, 2, 0);
        lv_obj_set_style_border_color(s_logo_icon, lv_color_hex(0xD94152), 0);
        lv_obj_set_style_border_opa(s_logo_icon, LV_OPA_COVER, 0);
        set_icon_glow(s_logo_icon, 900, 0xD94152, 0xED8885);
    } else if (mode == 1) {
        lv_obj_set_style_bg_color(s_logo_icon, lv_color_hex(0xFEE2E2), 0);
        lv_obj_set_style_bg_opa(s_logo_icon, LV_OPA_50, 0);
        lv_obj_set_style_border_width(s_logo_icon, 2, 0);
        lv_obj_set_style_border_color(s_logo_icon, lv_color_hex(0xDC2626), 0);
        lv_obj_set_style_border_opa(s_logo_icon, LV_OPA_90, 0);
        set_icon_glow(s_logo_icon, 1400, 0xDC2626, 0xF87171);
    } else {
        lv_obj_set_style_bg_opa(s_logo_icon, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_logo_icon, 0, 0);
        set_icon_glow(s_logo_icon, 0, 0xD94152, 0xED8885);
    }
}

void codex_ui_set_speaking(bool speaking)
{
    codex_ui_set_voice_state(false, speaking);
}

void codex_ui_set_fast_state(bool enabled, bool pending)
{
    if (!s_fast_icon) return;
    lv_obj_t *button = lv_obj_get_parent(s_fast_icon);
    uint32_t ink = pending ? 0xB37B40 : (enabled ? 0x995419 : 0x9C8B7A);
    lv_obj_set_style_image_recolor(s_fast_icon, lv_color_hex(ink), 0);
    lv_obj_set_style_image_recolor_opa(s_fast_icon, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(s_fast_icon, (enabled || pending) ? LV_OPA_COVER : LV_OPA_80, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(pending || enabled ? 0xFFF3E1 : 0xF4ECE1), 0);
    set_icon_glow(button, enabled && !pending ? 1600 : 0, 0xF3AB4E, 0xE58C76);
}

static void logo_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    codex_link_toggle_dictation();
}

static void pet_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    codex_gpt_mjpg_notify_activity();
    codex_link_toggle_dictation();
}

static void sound_button_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    open_ctrl_popover(CTRL_POPOVER_VOLUME);
}

/* ---------------- 开机双 Logo 选择页与切换逻辑 ---------------- */

static void refresh_launcher_cards(bool with_countdown)
{
    lv_obj_t *cards[] = {s_card_gpt, s_card_gemini, s_card_codebuddy};
    lv_obj_t *badges[] = {s_badge_gpt_last, s_badge_gemini_last, s_badge_codebuddy_last};
    const uint32_t selected[] = {0xD97706, 0x4F46E5, 0x09856D};
    const uint32_t border[] = {0xE5D4BE, 0xCDD6F5, 0xB8DBD1};
    for (unsigned i = 0; i < sizeof(cards) / sizeof(cards[0]); ++i) {
        bool active = i == (unsigned)s_saved_provider;
        if (cards[i]) {
            lv_obj_set_style_border_width(cards[i], active ? 2 : 1, 0);
            lv_obj_set_style_border_color(cards[i], lv_color_hex(active ? selected[i] : border[i]), 0);
        }
        if (badges[i]) lv_obj_set_flag(badges[i], LV_OBJ_FLAG_HIDDEN, !active);
    }
    if (s_launcher_hint) {
        if (with_countdown && s_boot_countdown > 0) {
            lv_label_set_text_fmt(s_launcher_hint, "%d 秒后自动进入 %s",
                                  s_boot_countdown,
                                  (s_saved_provider == CODEX_PROVIDER_CODEBUDDY && codex_link_uses_workbuddy()) ? "WorkBuddy" : codex_provider_title(s_saved_provider));
        } else {
            lv_label_set_text(s_launcher_hint, "点击卡片进入对应 AI 工作台");
        }
    }
}

static void stop_boot_countdown(void)
{
    if (s_boot_timer) {
        lv_timer_delete(s_boot_timer);
        s_boot_timer = NULL;
    }
}

static void style_credit_meter(credit_meter_t *meter, const codex_theme_t *theme)
{
    if (!meter->bar) return;
    lv_obj_set_style_text_color(meter->caption, lv_color_hex(theme->text_sub), 0);
    lv_obj_set_style_text_color(meter->value, lv_color_hex(theme->text_primary), 0);
    lv_obj_set_style_text_color(meter->scale, lv_color_hex(theme->text_muted), 0);
    codex_quota_bar_set_credit_theme(meter->bar, theme);
}

/* 视频均为 400×400；人物占比根据各角色的待机画面校准。 */
enum { WORKBUDDY_STAGE_W = 398 };

static void layout_stage_controls(bool workbuddy)
{
    lv_obj_t *brand = lv_obj_get_parent(s_title_label);
    lv_obj_t *header = lv_obj_get_parent(brand);
    lv_obj_set_width(header, workbuddy ? WORKBUDDY_STAGE_W - 1 : 407);
    lv_obj_set_width(brand, workbuddy ? 260 : 270);
    lv_obj_set_flag(header, LV_OBJ_FLAG_CLICKABLE, !workbuddy);
    if (s_pet) {
        /* 对齐 hw-test 与 2026-11-27 实机消闪结论：所有角色统一 400×400 原生 1:1 (scale=256)
         * RGB565 直刷，避免 LVGL 变换合成路径重绘舞台底色造成 Gemini 等角色背景闪烁。 */
        lv_image_set_scale(s_pet, 256);
        lv_obj_align(s_pet, workbuddy ? LV_ALIGN_BOTTOM_LEFT : LV_ALIGN_BOTTOM_MID,
                     workbuddy ? 1 : 0, -2);
    }
}

/* 五个角色共用 1280×452 工作台布局。 */
static void layout_workbuddy_dashboard(bool workbuddy)
{
    if (!s_context_chip || !s_balance_status) return;
    lv_obj_set_flag(s_context_chip, LV_OBJ_FLAG_HIDDEN, !workbuddy);
    lv_obj_set_flag(s_model_caption, LV_OBJ_FLAG_HIDDEN, !workbuddy);
    lv_obj_set_flag(s_effort_button, LV_OBJ_FLAG_HIDDEN, workbuddy);
    lv_obj_set_flag(s_token_total, LV_OBJ_FLAG_HIDDEN, workbuddy);
    lv_obj_set_style_pad_row(s_left_col, workbuddy ? 0 : 6, 0);
    lv_obj_set_style_pad_column(lv_obj_get_parent(s_context_bar), workbuddy ? 8 : 0, 0);
    lv_obj_set_flag(s_credit_separator, LV_OBJ_FLAG_HIDDEN, !workbuddy);
    lv_obj_set_style_pad_column(s_top_card, workbuddy ? 12 : 14, 0);
    lv_obj_set_style_pad_ver(s_top_card, workbuddy ? 2 : 7, 0);
    lv_obj_set_height(s_top_sep, workbuddy ? 50 : 54);
}

void codex_ui_set_persona_theme(const char *persona)
{
    if (!persona) persona = "";
    bool workbuddy = s_active_provider == CODEX_PROVIDER_CODEBUDDY && codex_link_uses_workbuddy();
    const codex_theme_t *theme = workbuddy && !strcmp(persona, "hunyuan")
                                 ? &codex_theme_hunyuan_mint : codex_theme_for_persona(persona);
    if (s_theme_applied && theme == s_theme && workbuddy == s_workbuddy_layout) return;
    s_workbuddy_layout = workbuddy;
    if (workbuddy) tint_workbuddy_logo(theme->accent);
    s_theme = theme;
    s_theme_applied = true;
    printf("[workspace] theme=%s stage=%06x accent=%06x\n", persona,
           (unsigned)theme->stage_bg, (unsigned)theme->accent);

    if (s_workspace_screen) {
        lv_obj_set_style_bg_color(s_workspace_screen, lv_color_hex(theme->panel_bg), 0);
    }
    if (s_left_panel) {
        lv_obj_set_width(s_left_panel, workbuddy ? WORKBUDDY_STAGE_W : 408);
        lv_obj_set_style_bg_color(s_left_panel, lv_color_hex(theme->stage_bg), 0);
        lv_obj_set_style_border_color(s_left_panel, lv_color_hex(theme->stage_border), 0);
    }
    if (s_right_panel) {
        lv_obj_set_style_pad_row(s_right_panel, workbuddy ? 4 : 10, 0);
        lv_obj_set_style_pad_left(s_right_panel, workbuddy ? 14 : 16, 0);
        lv_obj_set_style_pad_right(s_right_panel, workbuddy ? 10 : 16, 0);
        lv_obj_set_style_pad_ver(s_right_panel, workbuddy ? 6 : 12, 0);
        lv_obj_set_style_bg_color(s_right_panel, lv_color_hex(theme->panel_bg), 0);
    }
    layout_workbuddy_dashboard(workbuddy);
    refresh_context_bar();
    if (s_left_col) lv_obj_set_width(s_left_col, workbuddy ? 334 : s_active_provider == CODEX_PROVIDER_GEMINI ? 332 : 344);
    if (s_balance_meter.value) {
        lv_obj_set_style_text_font(s_balance_meter.value, font_small(), 0);
        lv_obj_set_height(s_balance_meter.bar, workbuddy ? 9 : 10);
        lv_obj_set_style_pad_column(s_credit_panel, workbuddy ? 12 : 20, 0);
    }
    if (s_balance_status) lv_obj_set_flag(s_balance_status, LV_OBJ_FLAG_HIDDEN, !workbuddy);
    if (s_top_card) {
        lv_obj_set_height(s_top_card, workbuddy ? 68 : 88);
        lv_obj_set_style_bg_color(s_top_card, lv_color_hex(theme->card_bg), 0);
        lv_obj_set_style_border_color(s_top_card, lv_color_hex(theme->card_border), 0);
        lv_obj_set_style_shadow_color(s_top_card, lv_color_hex(theme->card_shadow), 0);
    }
    if (s_top_sep) {
        lv_obj_set_style_bg_color(s_top_sep, lv_color_hex(theme->sep_col), 0);
    }
    if (s_title_label) {
        layout_stage_controls(workbuddy);
        lv_obj_set_style_transform_scale(s_title_label, workbuddy ? 207 : 256, 0);
        lv_obj_set_style_transform_scale(s_logo_mark, workbuddy ? 223 : 256, 0);
        lv_obj_set_style_transform_pivot_x(s_logo_mark, LV_PCT(50), 0);
        lv_obj_set_style_transform_pivot_y(s_logo_mark, LV_PCT(50), 0);
        lv_obj_set_style_transform_pivot_y(s_title_label, LV_PCT(50), 0);
        lv_obj_set_style_text_color(s_title_label, lv_color_hex(theme->text_primary), 0);
    }
    if (s_bl_button) {
        lv_obj_set_style_bg_color(s_bl_button, lv_color_hex(theme->btn_bg), 0);
        lv_obj_set_style_bg_color(s_bl_button, lv_color_hex(theme->btn_pressed), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(s_bl_button, lv_color_hex(theme->btn_border), 0);
        lv_obj_set_style_text_color(s_bl_button, lv_color_hex(theme->btn_text), 0);
        lv_obj_invalidate(s_bl_button);
    }
    if (s_switch_button) {
        lv_obj_set_style_bg_color(s_switch_button, lv_color_hex(theme->btn_bg), 0);
        lv_obj_set_style_bg_color(s_switch_button, lv_color_hex(theme->btn_pressed), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(s_switch_button, lv_color_hex(theme->btn_border), 0);
        lv_obj_set_style_text_color(s_switch_button, lv_color_hex(theme->btn_text), 0);
        lv_obj_invalidate(s_switch_button);
    }
    refresh_sound_button();

    if (s_ctrl_popover) {
        lv_obj_set_style_bg_color(s_ctrl_popover, lv_color_hex(theme->card_bg), 0);
        lv_obj_set_style_border_color(s_ctrl_popover, lv_color_hex(theme->card_border), 0);
        lv_obj_set_style_shadow_color(s_ctrl_popover, lv_color_hex(theme->card_shadow), 0);
    }
    if (s_ctrl_title_label) {
        lv_obj_set_style_text_color(s_ctrl_title_label, lv_color_hex(theme->text_primary), 0);
    }
    if (s_ctrl_val_label) {
        lv_obj_set_style_text_color(s_ctrl_val_label, lv_color_hex(theme->accent), 0);
    }
    if (s_ctrl_slider) {
        lv_obj_set_style_bg_color(s_ctrl_slider, lv_color_hex(theme->pill_bg), LV_PART_MAIN);
        lv_obj_set_style_bg_color(s_ctrl_slider, lv_color_hex(theme->accent), LV_PART_INDICATOR);
        lv_obj_set_style_border_color(s_ctrl_slider, lv_color_hex(theme->accent), LV_PART_KNOB);
    }

    if (s_session_model_label) {
        lv_obj_set_style_text_color(s_session_model_label, lv_color_hex(theme->text_primary), 0);
    }
    if (s_effort_button) {
        bool gemini = s_active_provider == CODEX_PROVIDER_GEMINI;
        lv_obj_set_style_radius(s_effort_button, gemini ? 10 : 16, 0);
        lv_obj_set_style_border_width(s_effort_button, gemini ? 0 : 1, 0);
        lv_obj_set_style_bg_color(s_effort_button, lv_color_hex(theme->pill_bg), 0);
        lv_obj_set_style_bg_color(s_effort_button, lv_color_hex(gemini ? theme->pill_bg : theme->pill_pressed), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(s_effort_button, lv_color_hex(theme->pill_border), 0);
    }
    if (s_session_effort_label) {
        lv_obj_set_style_text_color(s_session_effort_label, lv_color_hex(theme->pill_text), 0);
    }
    if (s_bill) {
        lv_obj_set_style_bg_color(s_bill, lv_color_hex(theme->pill_bg), 0);
        lv_obj_set_style_text_color(s_bill, lv_color_hex(theme->text_strong), 0);
        lv_obj_set_style_text_color(s_bill_icon, lv_color_hex(theme->accent), 0);
        lv_obj_set_style_bg_color(s_balance_status, lv_color_hex(theme->pill_bg), 0);
        lv_obj_set_style_text_color(s_balance_status, lv_color_hex(theme->pill_text), 0);
        lv_obj_set_style_bg_color(s_credit_separator, lv_color_hex(theme->sep_col), 0);
        lv_obj_set_style_text_color(s_model_caption, lv_color_hex(theme->text_strong), 0);
        lv_obj_set_style_bg_color(s_context_chip, lv_color_hex(theme->pill_bg), 0);
        lv_obj_set_style_border_color(s_context_chip, lv_color_hex(theme->pill_border), 0);
        lv_obj_set_style_text_color(s_context_chip, lv_color_hex(theme->pill_text), 0);
        lv_obj_set_style_bg_color(s_context_bar, lv_color_hex(theme->pill_bg), 0);
        lv_obj_set_style_bg_color(s_context_bar, lv_color_hex(theme->accent), LV_PART_INDICATOR);
    }
    style_credit_meter(&s_balance_meter, theme);
    if (s_plan_chip) lv_obj_set_style_bg_color(s_plan_chip, lv_color_hex(theme == &codex_theme_gpt ? theme->btn_text : theme->accent), 0);
    if (s_tok_lbl) {
        lv_obj_set_style_text_color(s_tok_lbl, lv_color_hex(theme->text_muted), 0);
    }
    if (s_token_total) {
        lv_obj_set_style_text_color(s_token_total, lv_color_hex(theme->text_strong), 0);
    }
    if (s_five_caption_label) {
        lv_obj_set_style_text_color(s_five_caption_label, lv_color_hex(theme->text_sub), 0);
    }
    if (s_weekly_caption_label) {
        lv_obj_set_style_text_color(s_weekly_caption_label, lv_color_hex(theme->text_sub), 0);
    }
    if (s_five_quota_label) {
        lv_obj_set_style_text_color(s_five_quota_label, lv_color_hex(theme->text_primary), 0);
    }
    if (s_weekly_quota_label) {
        lv_obj_set_style_text_color(s_weekly_quota_label, lv_color_hex(theme->text_primary), 0);
    }
    if (s_five_reset_label) {
        lv_obj_set_style_text_color(s_five_reset_label, lv_color_hex(theme->text_faint), 0);
    }
    if (s_weekly_reset_label) {
        lv_obj_set_style_text_color(s_weekly_reset_label, lv_color_hex(theme->text_faint), 0);
    }

    if (s_five_quota_bar) codex_quota_bar_set_theme(s_five_quota_bar, theme == &codex_theme_gemini);
    if (s_weekly_quota_bar) codex_quota_bar_set_theme(s_weekly_quota_bar, theme == &codex_theme_gemini);
    if (s_feed) codex_feed_set_theme(s_feed, theme, workbuddy);
    if (s_bubble) codex_bubble_set_theme(s_bubble, theme);
}

/* 主机发送十进制积分（最多两位小数）。刻度只描述本条的显示范围。 */
static int credit_fill(credit_meter_t *meter, const char *value, char *scale, size_t capacity)
{
    if (!value || *value < '0' || *value > '9') return -1;
    uint64_t cents = 0;
    while (*value >= '0' && *value <= '9') {
        /* 超大数保留文字，避免累加、缩放时整数溢出。 */
        if (cents >= 1000000000000ULL) return -1;
        cents = cents * 10 + (*value++ - '0');
    }
    cents *= 100;
    if (*value == '.') {
        ++value;
        if (*value < '0' || *value > '9') return -1;
        cents += (*value++ - '0') * 10;
        if (*value >= '0' && *value <= '9') cents += *value++ - '0';
    }
    if (*value) return -1;

    /* 余额刻度按 1、2、5 递增，结算后沿用当前量程，避免余额条突然跳满。 */
    uint64_t full = meter->full_cents;
    while (full < cents) {
        uint64_t magnitude = 1;
        while (magnitude * 10 <= full) magnitude *= 10;
        full = full < 2 * magnitude ? 2 * magnitude :
               full < 5 * magnitude ? 5 * magnitude : 10 * magnitude;
    }
    meter->full_cents = full;
    snprintf(scale, capacity, "0–%llu", (unsigned long long)(full / 100));
    return (int)((cents * 100 + full / 2) / full);
}

static void update_credit_meter(credit_meter_t *meter, const char *amount)
{
    const char *shown = amount && *amount ? amount : "--";
    if (!strcmp(shown, "Unlimited") || !strcmp(shown, "无限额") || !strcmp(shown, "无限制"))
        shown = "无限";
    char scale[32] = "";
    int fill = credit_fill(meter, shown, scale, sizeof(scale));
    if (!strcmp(lv_label_get_text(meter->value), shown) &&
        !strcmp(lv_label_get_text(meter->scale), scale)) return;
    lv_label_set_text(meter->value, shown);
    lv_label_set_text(meter->scale, scale);
    codex_quota_bar_set_value(meter->bar, fill < 0 ? 0 : fill);
    printf("[credit_meter] %s=%s %s fill=%d\n", lv_label_get_text(meter->caption), shown, scale, fill);
}

static void set_workbuddy_usage(bool workbuddy, const char *credits, const char *balance, bool balance_pending)
{
    if (s_active_provider == CODEX_PROVIDER_CODEBUDDY) {
        const char *name = workbuddy ? "WorkBuddy" : "CodeBuddy";
        const lv_image_dsc_t *mark = workbuddy && s_role_logo.data ? &s_role_logo : workbuddy ? &workbuddy_logo_48 : &codebuddy_logo_48;
        const lv_image_dsc_t *card_logo = workbuddy ? &workbuddy_logo_112 : &codebuddy_logo_112;
        if (s_title_label) lv_label_set_text(s_title_label, name);
        if (s_logo_mark && lv_image_get_src(s_logo_mark) != mark)
            lv_image_set_src(s_logo_mark, mark);
        if (s_buddy_card_logo && lv_image_get_src(s_buddy_card_logo) != card_logo) {
            lv_image_set_src(s_buddy_card_logo, card_logo);
            lv_label_set_text(s_buddy_card_title, name);
        }
    }
    if (s_tok_lbl) lv_label_set_text(s_tok_lbl, s_workbuddy_layout ? "上下文" : workbuddy ? "上下文占用" : "Token 消耗");
    if (s_credit_panel) {
        lv_obj_set_flag(s_credit_panel, LV_OBJ_FLAG_HIDDEN, !workbuddy);
        if (workbuddy) {
            const char *cost = credits && *credits ? credits : "--";
            bool numeric = cost[0] >= '0' && cost[0] <= '9';
            if (strcmp(lv_label_get_text(s_bill_value), cost)) {
                lv_label_set_text(s_bill_value, cost);
                lv_obj_set_style_text_font(s_bill_value, numeric && strlen(cost) >= 7 ? font_small_numeric() : font_small(), 0);
            }
            lv_obj_set_flag(s_bill_unit, LV_OBJ_FLAG_HIDDEN, !numeric);
            update_credit_meter(&s_balance_meter, balance);
            if (lv_screen_active() == s_workspace_screen) {
                printf("[credit_meter] credits_visible turn=%d balance=%d values=%s/%s\n",
                       lv_obj_is_visible(s_bill_value), lv_obj_is_visible(s_balance_meter.bar),
                       lv_label_get_text(s_bill_value), lv_label_get_text(s_balance_meter.value));
            }
            if (s_balance_status) {
                const char *status = !balance || !*balance ? "待同步" : balance_pending ? "上次同步" : "已更新";
                if (strcmp(lv_label_get_text(s_balance_status), status)) lv_label_set_text_static(s_balance_status, status);
            }
        }
    }
}

static void apply_provider_workspace(codex_provider_t provider)
{
    bool is_gemini = (provider == CODEX_PROVIDER_GEMINI);
    bool is_codebuddy = (provider == CODEX_PROVIDER_CODEBUDDY);
    s_active_provider = provider;

    codex_ui_set_persona_theme(is_codebuddy ? "codebuddy" : is_gemini ? "gemini" : "gpt");

    if (!is_codebuddy && s_logo_mark) {
        lv_image_set_src(s_logo_mark, is_gemini ? &gemini_logo_48 : &chatgpt_logo_48);
    }
    if (!is_codebuddy && s_title_label) {
        lv_label_set_text(s_title_label, codex_provider_title(provider));
    }
    set_workbuddy_usage(is_codebuddy && codex_link_uses_workbuddy(), NULL, NULL, true);
    if (s_plan_chip && s_plan_label) {
        /* 仅显示主机同步来的真实订阅等级（如 Ultra/Pro/Plus/Free），未同步前先隐藏，绝不硬编码 AGY */
        lv_obj_add_flag(s_plan_chip, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_left_col) {
        lv_obj_set_width(s_left_col, s_workbuddy_layout ? 334 : is_gemini ? 332 : 344);
    }
    if (s_effort_button) {
        lv_obj_set_style_radius(s_effort_button, is_gemini ? 10 : 16, 0);
        lv_obj_set_style_border_width(s_effort_button, is_gemini ? 0 : 1, 0);
    }
    if (s_fast_button) {
        if (is_gemini || is_codebuddy) {
            codex_ui_set_fast_state(false, false);
            lv_obj_add_flag(s_fast_button, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(s_fast_button, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (s_session_model_label) lv_label_set_text(s_session_model_label, "--");
    if (s_session_effort_label) lv_label_set_text(s_session_effort_label, "--");
    codex_ui_set_context_window(0);
    reset_token_display();
    reset_quota_display(is_gemini);
    if (s_quota_wrap) lv_obj_set_flag(s_quota_wrap, LV_OBJ_FLAG_HIDDEN, is_codebuddy);
    if (s_effort_button) lv_obj_set_flag(s_effort_button, LV_OBJ_FLAG_CLICKABLE, !is_codebuddy && !is_gemini);
    if (s_feed) codex_feed_clear(s_feed);
    if (s_bubble) codex_bubble_hide(s_bubble);

    codex_gpt_mjpg_set_persona(is_codebuddy ? "codebuddy" : is_gemini ? "gemini" : "gpt");
    codex_link_set_provider(provider);
}

static void enter_workspace(codex_provider_t provider, bool user_tapped)
{
    stop_boot_countdown();
    if (user_tapped) {
        save_provider_choice(provider);
        codex_sound_play(CODEX_SOUND_CONNECT);
    }
    bool switched = (provider != s_active_provider);
    if (switched) {
        apply_provider_workspace(provider);
    }
    if (s_workspace_screen) {
        bool was_launcher = (lv_screen_active() != s_workspace_screen);
        lv_screen_load(s_workspace_screen);
        if (was_launcher && !switched) {
            /* 开机 5 秒倒计时在选卡页期间，后台可能已播完首次 wake；切入工作台时再挥手登场一次 */
            codex_gpt_mjpg_play_override("wake", false);
        }
    }
    printf("🚀 进入 %s 工作台 (user_tapped=%d)\n",
           codex_provider_title(provider),
           (int)user_tapped);
}

static void open_launcher_cb(lv_event_t *e)
{
#ifdef CONFIG_AI_LOCKED_PROVIDER
    (void)e;
    return;
#else
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    close_ctrl_popover();
    stop_boot_countdown();
    s_boot_countdown = 0;
    refresh_launcher_cards(false);
    if (s_launcher_screen) {
        lv_screen_load(s_launcher_screen);
    }
#endif
}

static void card_gpt_click_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    enter_workspace(CODEX_PROVIDER_CODEX, true);
}

static void card_gemini_click_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    enter_workspace(CODEX_PROVIDER_GEMINI, true);
}

static void card_codebuddy_click_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) enter_workspace(CODEX_PROVIDER_CODEBUDDY, true);
}

static void boot_countdown_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (s_boot_countdown > 1) {
        s_boot_countdown--;
        refresh_launcher_cards(true);
    } else {
        enter_workspace(s_saved_provider, false);
    }
}

static lv_obj_t *create_provider_card(lv_obj_t *parent,
                                      const lv_image_dsc_t *logo_dsc,
                                      const char *title,
                                      const char *subtitle,
                                      uint32_t card_bg,
                                      uint32_t border_col,
                                      uint32_t shadow_col,
                                      uint32_t title_col,
                                      uint32_t sub_col,
                                      uint32_t badge_color,
                                      uint32_t pressed_bg,
                                      lv_obj_t **badge_out,
                                      lv_event_cb_t on_click)
{
    lv_obj_t *card = lv_button_create(parent);
    lv_obj_set_size(card, 356, 304);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(card_bg), 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(pressed_bg), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(border_col), 0);
    lv_obj_set_style_shadow_width(card, 16, 0);
    lv_obj_set_style_shadow_ofs_y(card, 4, 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_10, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(shadow_col), 0);
    lv_obj_set_style_pad_all(card, 24, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(card, on_click, LV_EVENT_CLICKED, NULL);

    lv_obj_t *badge = lv_obj_create(card);
    lv_obj_set_size(badge, LV_SIZE_CONTENT, 32);
    lv_obj_set_style_radius(badge, 16, 0);
    lv_obj_set_style_bg_color(badge, lv_color_hex(badge_color), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(badge, 0, 0);
    lv_obj_set_style_pad_hor(badge, 12, 0);
    lv_obj_set_style_pad_ver(badge, 0, 0);
    lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_t *badge_lbl = lv_label_create(badge);
    lv_label_set_text(badge_lbl, "上次选择");
    lv_obj_set_style_text_font(badge_lbl, font_small(), 0);
    lv_obj_set_style_text_color(badge_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(badge_lbl);
    if (badge_out) *badge_out = badge;

    lv_obj_t *content = lv_obj_create(card);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(content, 12, 0);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(content);

    if (logo_dsc) {
        lv_obj_t *img = lv_image_create(content);
        lv_image_set_src(img, logo_dsc);
        if (on_click == card_codebuddy_click_cb) s_buddy_card_logo = img;
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t *title_lbl = lv_label_create(content);
    lv_label_set_text(title_lbl, title);
    if (on_click == card_codebuddy_click_cb) s_buddy_card_title = title_lbl;
    lv_obj_set_style_text_font(title_lbl, font_big(), 0);
    lv_obj_set_style_text_color(title_lbl, lv_color_hex(title_col), 0);

    lv_obj_t *sub_lbl = lv_label_create(content);
    lv_label_set_text(sub_lbl, subtitle);
    lv_obj_set_style_text_font(sub_lbl, font_small(), 0);
    lv_obj_set_style_text_color(sub_lbl, lv_color_hex(sub_col), 0);

    return card;
}

static lv_obj_t *build_launcher_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_text_font(scr, font_small(), LV_PART_MAIN);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0xF7F6FA), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(scr, 48, 0);
    lv_obj_set_style_pad_ver(scr, 26, 0);
    lv_obj_set_style_pad_row(scr, 22, 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *header = lv_obj_create(scr);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, 1116, 54);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *h_title = lv_label_create(header);
    lv_label_set_text(h_title, "选择 AI 助手");
    lv_obj_set_style_text_font(h_title, font_big(), 0);
    lv_obj_set_style_text_color(h_title, lv_color_hex(0x28263A), 0);

    lv_obj_t *hint_pill = lv_obj_create(header);
    lv_obj_set_size(hint_pill, LV_SIZE_CONTENT, 38);
    lv_obj_set_style_radius(hint_pill, 19, 0);
    lv_obj_set_style_bg_color(hint_pill, lv_color_hex(0xEFEFF6), 0);
    lv_obj_set_style_bg_opa(hint_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hint_pill, 1, 0);
    lv_obj_set_style_border_color(hint_pill, lv_color_hex(0xDDDDE8), 0);
    lv_obj_set_style_pad_hor(hint_pill, 16, 0);
    lv_obj_set_style_pad_ver(hint_pill, 0, 0);
    lv_obj_clear_flag(hint_pill, LV_OBJ_FLAG_SCROLLABLE);

    s_launcher_hint = lv_label_create(hint_pill);
    lv_obj_set_style_text_font(s_launcher_hint, font_small(), 0);
    lv_obj_set_style_text_color(s_launcher_hint, lv_color_hex(0x4E4D66), 0);
    lv_obj_center(s_launcher_hint);

    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, 1116, 304);
    lv_obj_set_style_pad_column(row, 24, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    /* 左卡：暖香槟象牙（匹配 GPT 娘）；右卡：星光淡紫雾（匹配 Gemini 娘） */
    s_card_gpt = create_provider_card(row, &openai_logo_112,
                                      "ChatGPT", "OpenAI · Codex",
                                      0xFFFDF8, 0xE5D4BE, 0x8C735B,
                                      0x2B2118, 0x8C7B6B,
                                      0xD97706, 0xF5ECDF,
                                      &s_badge_gpt_last, card_gpt_click_cb);
    s_card_gemini = create_provider_card(row, &gemini_logo_112,
                                         "Gemini", "Google · Antigravity",
                                         0xF5F7FF, 0xCDD6F5, 0x5B63A8,
                                         0x1E224A, 0x5B63A8,
                                         0x4F46E5, 0xE5EAFF,
                                         &s_badge_gemini_last, card_gemini_click_cb);

    s_card_codebuddy = create_provider_card(row, &workbuddy_logo_112, "WorkBuddy", "WorkBuddy / CodeBuddy IDE",
                                           0xF4FCF8, 0xB8DBD1, 0x598478, 0x164E40,
                                           0x4C6D64, 0x09856D, 0xDDF3EA,
                                           &s_badge_codebuddy_last, card_codebuddy_click_cb);
    refresh_launcher_cards(true);
    return scr;
}

/* ---------------- 工作台页面构建 ---------------- */

/* 绘制清爽极简双向切换箭头图标 (⇄)，跟随按钮 text_color 自动适配双主题 */
static void draw_icon_line(lv_layer_t *layer, lv_color_t color,
                             int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.p1 = (lv_point_precise_t){x1, y1};
    dsc.p2 = (lv_point_precise_t){x2, y2};
    dsc.color = color;
    dsc.width = 2;
    dsc.round_start = 1;
    dsc.round_end = 1;
    lv_draw_line(layer, &dsc);
}

static void draw_switch_icon(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_color_t col = lv_obj_get_style_text_color(btn, LV_PART_MAIN);
    lv_area_t area;
    lv_obj_get_coords(btn, &area);
    int32_t cx = (area.x1 + area.x2 + 1) / 2;
    int32_t cy = (area.y1 + area.y2 + 1) / 2;

    /* 上方右向箭头 → */
    draw_icon_line(layer, col, cx - 7, cy - 4, cx + 7, cy - 4);
    draw_icon_line(layer, col, cx + 3, cy - 8, cx + 7, cy - 4);
    draw_icon_line(layer, col, cx + 3, cy,     cx + 7, cy - 4);
    /* 下方左向箭头 ← */
    draw_icon_line(layer, col, cx + 7, cy + 4, cx - 7, cy + 4);
    draw_icon_line(layer, col, cx - 3, cy,     cx - 7, cy + 4);
    draw_icon_line(layer, col, cx - 3, cy + 8, cx - 7, cy + 4);
}

/* 绘制清爽极简太阳亮度图标 (☀)，跟随按钮 text_color 自动适配双主题 */
static void draw_sun_icon(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_color_t col = lv_obj_get_style_text_color(btn, LV_PART_MAIN);
    lv_area_t area;
    lv_obj_get_coords(btn, &area);
    int32_t cx = (area.x1 + area.x2 + 1) / 2;
    int32_t cy = (area.y1 + area.y2 + 1) / 2;

    /* 中心圆环 */
    lv_draw_rect_dsc_t core;
    lv_draw_rect_dsc_init(&core);
    core.radius = LV_RADIUS_CIRCLE;
    core.bg_opa = LV_OPA_TRANSP;
    core.border_color = col;
    core.border_width = 2;
    core.border_opa = LV_OPA_COVER;
    lv_area_t ca = {cx - 4, cy - 4, cx + 4, cy + 4};
    lv_draw_rect(layer, &core, &ca);

    /* 8 方向太阳光线 */
    draw_icon_line(layer, col, cx,     cy - 9, cx,     cy - 7);
    draw_icon_line(layer, col, cx,     cy + 7, cx,     cy + 9);
    draw_icon_line(layer, col, cx - 9, cy,     cx - 7, cy);
    draw_icon_line(layer, col, cx + 7, cy,     cx + 9, cy);
    draw_icon_line(layer, col, cx - 6, cy - 6, cx - 5, cy - 5);
    draw_icon_line(layer, col, cx + 5, cy - 5, cx + 6, cy - 6);
    draw_icon_line(layer, col, cx - 6, cy + 6, cx - 5, cy + 5);
    draw_icon_line(layer, col, cx + 5, cy + 5, cx + 6, cy + 6);
}

static lv_obj_t *create_touch_button(lv_obj_t *parent, int32_t width,
                                     lv_color_t bg, lv_color_t border,
                                     lv_color_t pressed, lv_event_cb_t on_click)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, 38);
    lv_obj_set_style_radius(button, 11, 0);
    lv_obj_set_style_bg_color(button, bg, 0);
    lv_obj_set_style_bg_color(button, pressed, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, border, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, NULL);
    return button;
}

static lv_obj_t *build_left_stage(lv_obj_t *root)
{
    lv_obj_t *panel = lv_obj_create(root);
    s_left_panel = panel;
    lv_obj_set_size(panel, 408, LV_PCT(100));
    lv_obj_set_style_pad_all(panel, 0, 0);
    lv_obj_set_style_radius(panel, 0, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(CODEX_GPT_BG_RGB888), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_side(panel, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0xE6D7C5), 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    /* 原生尺寸贴底，点人物仍可切换听写。 */
    s_pet = codex_pet_create(panel);
    if (s_pet) {
        lv_obj_align(s_pet, LV_ALIGN_BOTTOM_MID, 0, -2);
        lv_obj_add_flag(s_pet, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_pet, pet_event_cb, LV_EVENT_CLICKED, NULL);
    }

    /* 左上角统一水平中线顶栏：左右固定分区，绝不因 Flex 内容测宽互相挤掉 */
    lv_obj_t *top_bar = lv_obj_create(panel);
    lv_obj_remove_style_all(top_bar);
    lv_obj_set_size(top_bar, 407, 56);
    lv_obj_align(top_bar, LV_ALIGN_TOP_LEFT, 0, 2);
    lv_obj_clear_flag(top_bar, LV_OBJ_FLAG_SCROLLABLE);

    /* 左侧品牌区（固定 270px，x=6..276）：Logo + 品牌名 + 真实会员徽章 */
    lv_obj_t *brand_row = lv_obj_create(top_bar);
    lv_obj_remove_style_all(brand_row);
    lv_obj_set_size(brand_row, 270, 52);
    lv_obj_align(brand_row, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_set_style_pad_column(brand_row, 5, 0);
    lv_obj_set_flex_flow(brand_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brand_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(brand_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *logo = lv_obj_create(brand_row);
    lv_obj_remove_style_all(logo);
    lv_obj_set_size(logo, 48, 48);
    lv_obj_set_style_radius(logo, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(logo, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(logo, lv_color_hex(0xFEE2E2), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(logo, LV_OPA_60, LV_STATE_PRESSED);
    attach_icon_glow(logo, &s_logo_glow);
    lv_obj_clear_flag(logo, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(logo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(logo, logo_event_cb, LV_EVENT_CLICKED, NULL);
    s_logo_mark = lv_image_create(logo);
    lv_image_set_src(s_logo_mark, &chatgpt_logo_48);
    lv_obj_remove_flag(s_logo_mark, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(s_logo_mark);
    s_logo_icon = logo;

    s_title_label = lv_label_create(brand_row);
    lv_label_set_text(s_title_label, "ChatGPT");
    lv_obj_set_style_text_font(s_title_label, font_big(), 0);
    lv_obj_set_style_text_color(s_title_label, lv_color_hex(0x2B2118), 0);
    lv_obj_add_flag(s_title_label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_title_label, open_launcher_cb, LV_EVENT_CLICKED, NULL);

    s_plan_chip = lv_obj_create(brand_row);
    lv_obj_set_size(s_plan_chip, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_radius(s_plan_chip, 15, 0);
    lv_obj_set_style_bg_color(s_plan_chip, lv_color_hex(0x4A3A2B), 0);
    lv_obj_set_style_bg_opa(s_plan_chip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_plan_chip, 0, 0);
    lv_obj_set_style_pad_hor(s_plan_chip, 8, 0);
    lv_obj_set_style_pad_ver(s_plan_chip, 0, 0);
    lv_obj_set_flex_flow(s_plan_chip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_plan_chip, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(s_plan_chip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_plan_chip, LV_OBJ_FLAG_HIDDEN);

    s_plan_label = lv_label_create(s_plan_chip);
    lv_label_set_text(s_plan_label, "--");
    lv_obj_set_style_text_font(s_plan_label, font_small(), 0);
    lv_obj_set_style_text_color(s_plan_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_max_width(s_plan_label, 72, 0);
    lv_obj_set_style_text_align(s_plan_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_plan_label, LV_LABEL_LONG_DOT);

    /* 右侧快捷图标组（固定 122×38，x=279..401）：☀ 亮度 → 🔊 音量 → ⇄ 切换平台 */
    lv_obj_t *btn_row = lv_obj_create(top_bar);
    lv_obj_remove_style_all(btn_row);
    lv_obj_set_size(btn_row, 122, 38);
    lv_obj_align(btn_row, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_clear_flag(btn_row, LV_OBJ_FLAG_SCROLLABLE);

    s_bl_button = create_touch_button(btn_row, 38, lv_color_hex(0xFFF8F3),
                                      lv_color_hex(0xDEC9B1),
                                      lv_color_hex(0xF3E6D6), bl_button_event_cb);
    lv_obj_set_pos(s_bl_button, 0, 0);
    lv_obj_set_style_text_color(s_bl_button, lv_color_hex(0x4A3A2B), 0);
    lv_obj_add_event_cb(s_bl_button, draw_sun_icon, LV_EVENT_DRAW_MAIN_END, NULL);

    s_sound_button = create_touch_button(btn_row, 38, lv_color_hex(0xFFFFFF),
                                         lv_color_hex(0xDEC9B1),
                                         lv_color_hex(0xF3E6D6), sound_button_event_cb);
    lv_obj_set_pos(s_sound_button, 42, 0);
    s_sound_icon = lv_image_create(s_sound_button);
    refresh_sound_button();
    lv_obj_center(s_sound_icon);

    s_switch_button = create_touch_button(btn_row, 38, lv_color_hex(0xFFF8F3),
                                          lv_color_hex(0xDEC9B1),
                                          lv_color_hex(0xF3E6D6), open_launcher_cb);
    lv_obj_set_pos(s_switch_button, 84, 0);
    lv_obj_set_style_text_color(s_switch_button, lv_color_hex(0x4A3A2B), 0);
    lv_obj_add_event_cb(s_switch_button, draw_switch_icon, LV_EVENT_DRAW_MAIN_END, NULL);
#ifdef CONFIG_AI_LOCKED_PROVIDER
    lv_obj_add_flag(s_switch_button, LV_OBJ_FLAG_HIDDEN);
#endif

    /* 悬浮状态胶囊：居中贴底悬浮，彻底不遮挡人物头顶、脸部与表情 */
    s_bubble = codex_bubble_create(panel);
    if (s_bubble) {
        lv_obj_add_flag(s_bubble, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(s_bubble, LV_ALIGN_BOTTOM_MID, 0, -12);
    }

    return panel;
}

static lv_obj_t *create_pill_button(lv_obj_t *parent, int32_t width, int32_t height,
                                    lv_color_t bg, lv_color_t border,
                                    lv_color_t pressed, lv_event_cb_t on_click)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_radius(button, height / 2, 0);
    lv_obj_set_style_bg_color(button, bg, 0);
    lv_obj_set_style_bg_color(button, pressed, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, border, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, NULL);
    return button;
}

/* 在余额条的连续填充上分出 10 个区间，保留每个分段内的精确比例。 */
static void draw_balance_ticks(lv_event_t *event)
{
    if (!s_workbuddy_layout) return;
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target_obj(event), &bounds);
    lv_draw_rect_dsc_t tick;
    lv_draw_rect_dsc_init(&tick);
    tick.bg_color = lv_color_hex(s_theme->card_bg);
    tick.bg_opa = LV_OPA_COVER;
    int32_t width = lv_area_get_width(&bounds);
    for (int i = 1; i < 10; ++i) {
        int32_t x = bounds.x1 + width * i / 10;
        lv_area_t gap = {x, bounds.y1, x + 2, bounds.y2};
        lv_draw_rect(lv_event_get_layer(event), &tick, &gap);
    }
}

static lv_obj_t *bill_row(lv_obj_t *parent)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

static void draw_receipt_icon(lv_event_t *e)
{
    lv_obj_t *icon = lv_event_get_target_obj(e);
    lv_area_t area;
    lv_obj_get_coords(icon, &area);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_color_t color = lv_obj_get_style_text_color(icon, 0);
    static const lv_point_t outline[] = {
        {2, 2}, {18, 2}, {18, 21}, {14, 18}, {10, 21}, {6, 18}, {2, 21}, {2, 2}
    };
    for (unsigned i = 1; i < sizeof(outline) / sizeof(outline[0]); ++i) {
        draw_icon_line(layer, color, area.x1 + outline[i-1].x, area.y1 + outline[i-1].y,
                       area.x1 + outline[i].x, area.y1 + outline[i].y);
    }
    draw_icon_line(layer, color, area.x1 + 6, area.y1 + 7, area.x1 + 14, area.y1 + 7);
    draw_icon_line(layer, color, area.x1 + 6, area.y1 + 12, area.x1 + 12, area.y1 + 12);
}

static void build_turn_bill(lv_obj_t *parent)
{
    s_bill = lv_obj_create(parent);
    lv_obj_remove_style_all(s_bill);
    lv_obj_set_size(s_bill, 148, LV_PCT(100));
    lv_obj_set_style_pad_hor(s_bill, 4, 0);
    lv_obj_set_style_radius(s_bill, 7, 0);
    lv_obj_set_style_bg_opa(s_bill, LV_OPA_50, 0);
    lv_obj_clear_flag(s_bill, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(s_bill, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_bill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *title = bill_row(s_bill);
    lv_obj_set_flex_align(title, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_bill_icon = lv_obj_create(title);
    lv_obj_remove_style_all(s_bill_icon);
    lv_obj_set_size(s_bill_icon, 21, 24);
    lv_obj_clear_flag(s_bill_icon, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_bill_icon, draw_receipt_icon, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_label_set_text_static(lv_label_create(title), "本轮消耗");
    lv_obj_t *amount = bill_row(s_bill);
    lv_obj_set_style_pad_column(amount, 3, 0);
    lv_obj_set_flex_align(amount, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_bill_value = lv_label_create(amount);
    lv_label_set_text_static(s_bill_value, "--");
    lv_obj_set_style_max_width(s_bill_value, 96, 0);
    lv_label_set_long_mode(s_bill_value, LV_LABEL_LONG_SCROLL_CIRCULAR);
    s_bill_unit = lv_label_create(amount);
    lv_label_set_text_static(s_bill_unit, "积分");
    lv_obj_add_flag(s_bill_unit, LV_OBJ_FLAG_HIDDEN);
}

static void build_credit_meter(lv_obj_t *panel, credit_meter_t *meter, const char *caption)
{
    lv_obj_t *cell = lv_obj_create(panel);
    lv_obj_remove_style_all(cell);
    lv_obj_set_size(cell, 0, LV_PCT(100));
    lv_obj_set_flex_grow(cell, 1);
    lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(cell, 2, 0);
    lv_obj_clear_flag(cell, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *row = lv_obj_create(cell);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    meter->caption = lv_label_create(row);
    lv_label_set_text_static(meter->caption, caption);
    meter->value = lv_label_create(row);
    lv_obj_set_width(meter->value, 0);
    lv_obj_set_flex_grow(meter->value, 1);
    lv_label_set_long_mode(meter->value, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(meter->value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text_static(meter->value, "--");
    s_balance_status = lv_label_create(row);
    lv_obj_move_to_index(s_balance_status, 1);
    lv_label_set_text_static(s_balance_status, "待同步");
    lv_obj_set_style_radius(s_balance_status, 6, 0);
    lv_obj_set_style_pad_hor(s_balance_status, 4, 0);
    lv_obj_set_style_margin_left(s_balance_status, 6, 0);
    lv_obj_set_style_bg_opa(s_balance_status, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_balance_status, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *footer = bill_row(cell);
    meter->bar = codex_quota_bar_create(footer);
    lv_obj_set_width(meter->bar, 0);
    lv_obj_set_flex_grow(meter->bar, 1);
    lv_obj_add_event_cb(meter->bar, draw_balance_ticks, LV_EVENT_DRAW_POST, NULL);
    meter->scale = lv_label_create(footer);
    lv_obj_set_style_text_font(meter->scale, font_small(), 0);
    lv_label_set_text_static(meter->scale, "");
    style_credit_meter(meter, s_theme);
}

/* 顶部超薄 88px 仪表卡（方案 A）：左区模型/强度/倍速+Token，右区 5h/本周 同行横排进度条 */
static void build_top_status_card(lv_obj_t *parent)
{
    int32_t line_height = lv_font_get_line_height(font_small());

    lv_obj_t *card = lv_obj_create(parent);
    s_top_card = card;
    lv_obj_set_size(card, LV_PCT(100), 88);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xFFFDF9), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0xE8DDD0), 0);
    lv_obj_set_style_shadow_width(card, 8, 0);
    lv_obj_set_style_shadow_ofs_y(card, 2, 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_10, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(0x8C735B), 0);
    lv_obj_set_style_pad_hor(card, 16, 0);
    lv_obj_set_style_pad_ver(card, 7, 0);
    lv_obj_set_style_pad_column(card, 14, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    /* 左区：模型控制行 + Token 累计消耗（32 + 6 + 29 = 67px，与右区双额度同行中线 0px 对齐） */
    int32_t top_row_h = LV_MAX(line_height, 32);
    s_left_col = lv_obj_create(card);
    lv_obj_set_size(s_left_col, 344, LV_PCT(100));
    lv_obj_set_style_bg_opa(s_left_col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_left_col, 0, 0);
    lv_obj_set_style_pad_all(s_left_col, 0, 0);
    lv_obj_set_style_pad_row(s_left_col, 6, 0);
    lv_obj_set_flex_flow(s_left_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_left_col, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(s_left_col, LV_OBJ_FLAG_SCROLLABLE);

    /* 上行：模型名 + 推理强度圆胶囊 + 倍速闪电圆胶囊（双胶囊统一 32px 高度） */
    lv_obj_t *model_row = lv_obj_create(s_left_col);
    lv_obj_set_size(model_row, LV_PCT(100), top_row_h);
    lv_obj_set_style_bg_opa(model_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(model_row, 0, 0);
    lv_obj_set_style_pad_all(model_row, 0, 0);
    lv_obj_set_style_pad_column(model_row, 8, 0);
    lv_obj_set_flex_flow(model_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(model_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(model_row, LV_OBJ_FLAG_SCROLLABLE);

    s_model_caption = lv_label_create(model_row);
    lv_label_set_text_static(s_model_caption, "模型");
    lv_obj_add_flag(s_model_caption, LV_OBJ_FLAG_HIDDEN);
    s_session_model_label = lv_label_create(model_row);
    lv_label_set_text(s_session_model_label, "--");
    lv_obj_set_size(s_session_model_label, 0, line_height);
    lv_obj_set_flex_grow(s_session_model_label, 1);
    lv_label_set_long_mode(s_session_model_label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(s_session_model_label, lv_color_hex(0x2B2118), 0);

    s_context_chip = lv_label_create(model_row);
    lv_label_set_text_static(s_context_chip, "-- / --");
    lv_obj_set_style_bg_opa(s_context_chip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_context_chip, lv_color_hex(0xE2F3E9), 0);
    lv_obj_set_style_radius(s_context_chip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_context_chip, 1, 0);
    lv_obj_set_style_border_color(s_context_chip, lv_color_hex(0xB4DDC7), 0);
    lv_obj_set_style_pad_hor(s_context_chip, 3, 0);
    lv_obj_set_style_pad_ver(s_context_chip, 2, 0);
    lv_obj_set_style_text_font(s_context_chip, font_small_numeric(), 0);
    lv_obj_set_style_text_color(s_context_chip, lv_color_hex(0x174934), 0);
    lv_obj_add_flag(s_context_chip, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *effort_button = create_pill_button(model_row, 70, 32,
                                                 lv_color_hex(0xF4ECE1),
                                                 lv_color_hex(0xE3D5C3),
                                                 lv_color_hex(0xE8DAC8),
                                                 effort_label_event_cb);
    s_effort_button = effort_button;
    s_session_effort_label = lv_label_create(effort_button);
    lv_label_set_text(s_session_effort_label, "--");
    lv_obj_set_size(s_session_effort_label, 62, line_height);
    lv_obj_center(s_session_effort_label);
    lv_label_set_long_mode(s_session_effort_label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_session_effort_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_session_effort_label, lv_color_hex(0x4A3728), 0);

    s_fast_button = create_pill_button(model_row, 44, 32,
                                       lv_color_hex(0xF4ECE1),
                                       lv_color_hex(0xE3D5C3),
                                       lv_color_hex(0xFDE68A),
                                       fast_label_event_cb);
    attach_icon_glow(s_fast_button, &s_fast_glow);
    s_fast_icon = lv_image_create(s_fast_button);
    lv_image_set_src(s_fast_icon, &codex_zap_icon_32);
    codex_ui_set_fast_state(false, false);
    lv_obj_center(s_fast_icon);

    /* 下行：Token 消耗（高度严格匹配字体行高，绝不裁切字底） */
    lv_obj_t *tok_row = lv_obj_create(s_left_col);
    lv_obj_set_size(tok_row, LV_PCT(100), line_height);
    lv_obj_set_style_bg_opa(tok_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(tok_row, 0, 0);
    lv_obj_set_style_pad_all(tok_row, 0, 0);
    lv_obj_set_flex_flow(tok_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tok_row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(tok_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *tok_lbl = lv_label_create(tok_row);
    s_tok_lbl = tok_lbl;
    lv_label_set_text(tok_lbl, "Token 消耗");
    lv_obj_set_style_text_font(tok_lbl, font_small(), 0);
    lv_obj_set_style_text_color(tok_lbl, lv_color_hex(0x8C7B6B), 0);

    s_token_total = lv_label_create(tok_row);
    lv_label_set_text_static(s_token_total, "--");
    lv_obj_set_height(s_token_total, line_height);
    lv_obj_set_flex_grow(s_token_total, 1);
    lv_label_set_long_mode(s_token_total, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(s_token_total, font_small(), 0);
    lv_obj_set_style_text_align(s_token_total, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(s_token_total, lv_color_hex(0x3F3126), 0);
    if (s_token_target >= 0) show_token_value(s_token_total, s_token_target);

    s_context_bar = lv_bar_create(tok_row);
    lv_obj_set_size(s_context_bar, 0, 12);
    lv_obj_set_flex_grow(s_context_bar, 1);
    lv_bar_set_range(s_context_bar, 0, 1000);
    lv_obj_set_style_bg_color(s_context_bar, lv_color_hex(codex_theme_hunyuan_mint.pill_bg), 0);
    lv_obj_set_style_bg_opa(s_context_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_context_bar, lv_color_hex(codex_theme_hunyuan_mint.accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_context_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_add_flag(s_context_bar, LV_OBJ_FLAG_HIDDEN);

    /* 柔和竖向分割线 */
    lv_obj_t *sep = lv_obj_create(card);
    s_top_sep = sep;
    lv_obj_set_size(sep, 1, 54);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0xEAE0D3), 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sep, 0, 0);
    lv_obj_set_style_pad_all(sep, 0, 0);
    lv_obj_clear_flag(sep, LV_OBJ_FLAG_SCROLLABLE);

    /* 右区：两行同行横排 [标签 44px | 弹性进度条 | 百分比 54px | 倒计时 84px]，整区可点刷新 */
    s_credit_panel = lv_obj_create(card);
    lv_obj_remove_style_all(s_credit_panel);
    lv_obj_set_size(s_credit_panel, 0, LV_PCT(100));
    lv_obj_set_flex_grow(s_credit_panel, 1);
    lv_obj_set_flex_flow(s_credit_panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_credit_panel, 20, 0);
    lv_obj_clear_flag(s_credit_panel, LV_OBJ_FLAG_SCROLLABLE);
    s_balance_meter.full_cents = 100000;  /* 1000 积分 */
    build_turn_bill(s_credit_panel);
    s_credit_separator = lv_obj_create(s_credit_panel);
    lv_obj_remove_style_all(s_credit_separator);
    lv_obj_set_size(s_credit_separator, 1, 50);
    lv_obj_set_style_bg_color(s_credit_separator, lv_color_hex(0xCDDFD5), 0);
    lv_obj_set_style_bg_opa(s_credit_separator, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_credit_separator, LV_OBJ_FLAG_HIDDEN);
    build_credit_meter(s_credit_panel, &s_balance_meter, "剩余积分");
    lv_obj_add_flag(s_credit_panel, LV_OBJ_FLAG_HIDDEN);
    s_quota_wrap = lv_obj_create(card);
    lv_obj_set_size(s_quota_wrap, 0, LV_PCT(100));
    lv_obj_set_flex_grow(s_quota_wrap, 1);
    lv_obj_set_style_bg_opa(s_quota_wrap, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_quota_wrap, 0, 0);
    lv_obj_set_style_pad_all(s_quota_wrap, 0, 0);
    lv_obj_set_style_pad_row(s_quota_wrap, 0, 0);
    lv_obj_set_flex_flow(s_quota_wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_quota_wrap, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(s_quota_wrap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_quota_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_quota_wrap, quota_wrap_click_cb, LV_EVENT_CLICKED, NULL);

    struct {
        const char *label;
        lv_obj_t **cell_out;
        lv_obj_t **caption_out;
        lv_obj_t **bar;
        lv_obj_t **pct_label;
        lv_obj_t **reset_label;
        bool hidden;
    } cells[] = {
        {"5h", &s_five_quota_cell, &s_five_caption_label,
         &s_five_quota_bar, &s_five_quota_label, &s_five_reset_label, true},
        {"本周", &s_weekly_quota_cell, &s_weekly_caption_label,
         &s_weekly_quota_bar, &s_weekly_quota_label, &s_weekly_reset_label, false},
    };

    for (size_t i = 0; i < sizeof(cells) / sizeof(cells[0]); ++i) {
        lv_obj_t *cell = lv_obj_create(s_quota_wrap);
        lv_obj_set_size(cell, LV_PCT(100), line_height);
        lv_obj_set_style_bg_opa(cell, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(cell, 0, 0);
        lv_obj_set_style_pad_all(cell, 0, 0);
        lv_obj_set_style_pad_column(cell, 8, 0);
        lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(cell, LV_OBJ_FLAG_CLICKABLE);
        if (cells[i].hidden) {
            lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);
        }
        if (cells[i].cell_out) {
            *cells[i].cell_out = cell;
        }

        lv_obj_t *lbl = lv_label_create(cell);
        lv_label_set_text(lbl, cells[i].label);
        lv_obj_set_size(lbl, 44, line_height);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0x6E5D4F), 0);
        if (cells[i].caption_out) {
            *cells[i].caption_out = lbl;
        }

        *cells[i].bar = codex_quota_bar_create(cell);
        lv_obj_set_width(*cells[i].bar, 0);
        lv_obj_set_flex_grow(*cells[i].bar, 1);

        *cells[i].pct_label = lv_label_create(cell);
        lv_label_set_text(*cells[i].pct_label, "--");
        lv_obj_set_size(*cells[i].pct_label, 54, line_height);
        lv_obj_set_style_text_font(*cells[i].pct_label, font_small(), 0);
        lv_label_set_long_mode(*cells[i].pct_label, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(*cells[i].pct_label, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_color(*cells[i].pct_label, lv_color_hex(0x2B2118), 0);

        *cells[i].reset_label = lv_label_create(cell);
        lv_label_set_text(*cells[i].reset_label, "");
        lv_obj_set_size(*cells[i].reset_label, 108, line_height);
        lv_label_set_long_mode(*cells[i].reset_label, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(*cells[i].reset_label, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_color(*cells[i].reset_label, lv_color_hex(0x9C8B7A), 0);
    }

    /* 单周额度模式专用顶行容器（[本周剩余 | 重置时间 | 百分比]），双额度模式下隐藏 */
    s_weekly_top_row = lv_obj_create(s_weekly_quota_cell);
    lv_obj_set_size(s_weekly_top_row, LV_PCT(100), line_height);
    lv_obj_set_style_bg_opa(s_weekly_top_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_weekly_top_row, 0, 0);
    lv_obj_set_style_pad_all(s_weekly_top_row, 0, 0);
    lv_obj_set_style_pad_column(s_weekly_top_row, 10, 0);
    lv_obj_set_flex_flow(s_weekly_top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_weekly_top_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(s_weekly_top_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_weekly_top_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_weekly_top_row, LV_OBJ_FLAG_HIDDEN);
    s_quota_dual_mode = -1;
    apply_quota_layout(false);
}

static lv_obj_t *build_right_panel(lv_obj_t *root)
{
    lv_obj_t *panel = lv_obj_create(root);
    s_right_panel = panel;
    lv_obj_set_size(panel, 0, LV_PCT(100));
    lv_obj_set_flex_grow(panel, 1);
    lv_obj_set_style_pad_hor(panel, 16, 0);
    lv_obj_set_style_pad_ver(panel, 12, 0);
    lv_obj_set_style_pad_row(panel, 10, 0);
    lv_obj_set_style_radius(panel, 0, 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0xF8F2EA), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    build_top_status_card(panel);

    s_feed = codex_feed_create(panel);
    lv_obj_set_width(s_feed, LV_PCT(100));
    lv_obj_set_flex_grow(s_feed, 1);
    return panel;
}

static void build_ctrl_popover(lv_obj_t *screen)
{
    int32_t line_h = lv_font_get_line_height(font_small());

    /* 全屏透明点击遮罩：点空白处即关闭滑动条浮层 */
    s_ctrl_backdrop = lv_obj_create(screen);
    lv_obj_remove_style_all(s_ctrl_backdrop);
    lv_obj_add_flag(s_ctrl_backdrop, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(s_ctrl_backdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_ctrl_backdrop, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_ctrl_backdrop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_ctrl_backdrop, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_ctrl_backdrop, 0, 0);
    lv_obj_add_event_cb(s_ctrl_backdrop, ctrl_backdrop_click_cb, LV_EVENT_CLICKED, NULL);

    /* 悬浮卡片：紧贴左上角按钮下方展开（x=88, y=62, 312×96） */
    s_ctrl_popover = lv_obj_create(s_ctrl_backdrop);
    lv_obj_set_size(s_ctrl_popover, 312, 96);
    lv_obj_set_pos(s_ctrl_popover, 88, 62);
    lv_obj_set_style_radius(s_ctrl_popover, 16, 0);
    lv_obj_set_style_bg_color(s_ctrl_popover, lv_color_hex(0xFFFDF9), 0);
    lv_obj_set_style_bg_opa(s_ctrl_popover, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_ctrl_popover, 1, 0);
    lv_obj_set_style_border_color(s_ctrl_popover, lv_color_hex(0xE8DDD0), 0);
    lv_obj_set_style_shadow_width(s_ctrl_popover, 18, 0);
    lv_obj_set_style_shadow_ofs_y(s_ctrl_popover, 6, 0);
    lv_obj_set_style_shadow_opa(s_ctrl_popover, LV_OPA_20, 0);
    lv_obj_set_style_shadow_color(s_ctrl_popover, lv_color_hex(0x8C735B), 0);
    lv_obj_set_style_pad_hor(s_ctrl_popover, 18, 0);
    lv_obj_set_style_pad_ver(s_ctrl_popover, 14, 0);
    lv_obj_set_style_pad_row(s_ctrl_popover, 14, 0);
    lv_obj_set_flex_flow(s_ctrl_popover, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_ctrl_popover, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(s_ctrl_popover, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hdr = lv_obj_create(s_ctrl_popover);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), line_h);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    s_ctrl_title_label = lv_label_create(hdr);
    lv_label_set_text(s_ctrl_title_label, "屏幕亮度");
    lv_obj_set_style_text_font(s_ctrl_title_label, font_small(), 0);
    lv_obj_set_style_text_color(s_ctrl_title_label, lv_color_hex(0x2B2118), 0);

    s_ctrl_val_label = lv_label_create(hdr);
    lv_label_set_text(s_ctrl_val_label, "65%");
    lv_obj_set_style_text_font(s_ctrl_val_label, font_small(), 0);
    lv_obj_set_style_text_color(s_ctrl_val_label, lv_color_hex(0xD97706), 0);

    s_ctrl_slider = lv_slider_create(s_ctrl_popover);
    lv_obj_set_size(s_ctrl_slider, LV_PCT(100), 12);
    lv_obj_set_style_radius(s_ctrl_slider, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ctrl_slider, lv_color_hex(0xEEE5DC), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ctrl_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(s_ctrl_slider, 6, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_ctrl_slider, lv_color_hex(0xD97706), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_ctrl_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_ctrl_slider, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_ctrl_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_border_width(s_ctrl_slider, 2, LV_PART_KNOB);
    lv_obj_set_style_border_color(s_ctrl_slider, lv_color_hex(0xD97706), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_ctrl_slider, 6, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s_ctrl_slider, 6, LV_PART_KNOB);
    lv_obj_set_style_shadow_opa(s_ctrl_slider, LV_OPA_20, LV_PART_KNOB);
    lv_obj_add_event_cb(s_ctrl_slider, ctrl_slider_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_ctrl_slider, ctrl_slider_event_cb, LV_EVENT_RELEASED, NULL);
}

static lv_obj_t *build_workspace_screen(void)
{
    lv_obj_t *screen = lv_obj_create(NULL);
    lv_obj_set_style_text_font(screen, font_small(), LV_PART_MAIN);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0xFBF6F0), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_pad_column(screen, 0, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_ROW);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_left_stage(screen);
    build_right_panel(screen);
    build_ctrl_popover(screen);
    codex_pet_set_state(s_pet, CODEX_PET_STATE_IDLE);
    return screen;
}

static void codex_handshake_timer_cb(lv_timer_t *t)
{
    (void)t;
    codex_link_handshake_tick();
}

void codex_pet_ui_create(lv_display_t *disp)
{
    codex_clock_init();
#if defined(CONFIG_HW_TEST_MODE) && CONFIG_HW_TEST_MODE
    extern void codex_hw_test_ui_create(lv_display_t *disp);
    codex_hw_test_ui_create(disp);
    return;
#endif
    (void)disp;
    s_saved_provider = load_saved_provider();
    s_active_provider = s_saved_provider;
    printf("🤖 Codex Pet 三平台大舞台 (1280x452) UI 构建开始，上次选择=%s\n",
           codex_provider_title(s_saved_provider));

    s_theme_applied = false;
    s_workspace_screen = build_workspace_screen();
#ifdef CONFIG_AI_LOCKED_PROVIDER
    codex_sound_start();
    sync_codex_link_ui();
    apply_provider_workspace(s_saved_provider);
    lv_screen_load(s_workspace_screen);
    codex_gpt_mjpg_play_override("wake", false);
    codex_link_start(&s_link_ui);
    lv_timer_create(codex_handshake_timer_cb, 1000, NULL);
#else
    s_launcher_screen = build_launcher_screen();
    s_boot_countdown = 5;
    refresh_launcher_cards(true);
    lv_screen_load(s_launcher_screen);
    printf("✅ 开机三平台选择页已加载（5 秒自动进入 %s）\n",
           codex_provider_title(s_saved_provider));
    codex_sound_start();
    sync_codex_link_ui();
    apply_provider_workspace(s_saved_provider);
    codex_link_start(&s_link_ui);
    s_boot_timer = lv_timer_create(boot_countdown_timer_cb, 1000, NULL);
    lv_timer_create(codex_handshake_timer_cb, 1000, NULL);
#endif
}

#endif
