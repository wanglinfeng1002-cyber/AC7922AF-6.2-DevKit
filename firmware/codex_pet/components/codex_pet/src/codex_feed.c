/* SPDX-License-Identifier: Apache-2.0 */

#include "codex_feed.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "codex_feed";
extern const lv_font_t *codex_font_small;

#define MAX_CARDS 16
#define GEMINI_HISTORY_LIMIT 64
#define DIFF_PLUS_HEX  0x1F7A54
#define DIFF_MINUS_HEX 0xB93B57
#define DONE_BG_HEX    0xECFDF5
#define DONE_BD_HEX    0xA7F3D0

typedef enum {
    CODEX_FILTER_ALL = 0,
    CODEX_FILTER_DIALOG,
    CODEX_FILTER_EDITS,
} feed_filter_t;

typedef struct {
    const char *title;
    const char *icon;       /* utf-8 字符串, 在卡片内显示 */
    uint32_t icon_bg;       /* 圆角背景色 */
    uint32_t title_color;
} kind_style_t;

static const kind_style_t k_styles[] = {
    [CODEX_FEED_USER]       = {"你",      "我", 0xD97706, 0x8C5A2B},
    [CODEX_FEED_AGENT]      = {"Codex",   "C",  0x4A3A2B, 0x3F3126},
    [CODEX_FEED_TOOL]       = {"工具",    "T",  0x6E5D4F, 0x5C4B3E},
    [CODEX_FEED_TASK_START] = {"任务",    ">",  0x10B981, 0x059669},
    [CODEX_FEED_TASK_DONE]  = {"完成",    "✓",  0x10B981, 0x059669},
    [CODEX_FEED_PROGRESS]   = {"Gemini 工作进度", "G", 0x4F46E5, 0x4F46E5},
    [CODEX_FEED_FAILED]     = {"出错",    "!",  0xEF4444, 0xDC2626},
};

typedef struct feed_card_s feed_card_t;

typedef struct {
    lv_obj_t *active_list;
    lv_obj_t *list;
    lv_obj_t *accent_bar;
    lv_obj_t *title_lbl;
    lv_obj_t *filter_bar;
    lv_obj_t *filter_btns[3];
    lv_obj_t *filter_lbls[3];
    lv_obj_t *live_bar;
    lv_obj_t *live_dot;
    lv_obj_t *live_phase_lbl;
    lv_obj_t *live_action_box;
    lv_obj_t *live_sep;
    lv_obj_t *live_action_badge;
    lv_obj_t *live_action_tag_lbl;
    lv_obj_t *live_action_lbl;
    lv_obj_t *summary_wrap;
    lv_obj_t *summary_pill;
    lv_obj_t *summary_dot;
    lv_obj_t *summary_lbl;
    lv_obj_t *summary_plus_lbl;
    lv_obj_t *summary_minus_lbl;
    lv_obj_t *thinking_dots[3];
    lv_obj_t *empty_box;
    lv_obj_t *empty_title;
    lv_obj_t *empty_sub;
    lv_obj_t *jump_btn;
    lv_obj_t *jump_lbl;
    lv_obj_t *reader_overlay;
    feed_card_t *reader_owner;
    feed_card_t *overlay_owner;
    const codex_theme_t *theme;
    feed_filter_t filter;
    uint32_t unread_count;
    bool workbuddy;
    bool project_tasks;
    bool host_online;
    bool live_status_visible;
    bool thinking_active;
    bool thinking_anim_on;
    uint32_t live_accent;
    codex_live_op_t live_action;
} feed_ctx_t;

/* 保留项目自带的图标颜色，已有消息与新消息一起换肤。 */
struct feed_card_s {
    lv_obj_t *icon, *title, *time, *body;
    lv_obj_t *bubble_card, *body_box, *expand_btn;
    lv_obj_t *edit_badge, *edit_badge_lbl;
    codex_feed_kind_t kind;
    uint32_t icon_bg;
    bool line_icon;
    bool current_progress;
    bool project_row, running, is_edit, is_done_task, folded;
    char *project_name;
    char *full_body;
    char *edit_file;
    char (*merged_edit_ids)[25];
    uint32_t edit_count, edit_plus, edit_minus;
    char task_id[25];
    char *detail_rows, file_key[13];
    lv_obj_t *feed, *arc, *footer_row, *detail_hint, *stage_label, *plus_label, *minus_label;
    lv_obj_t *overlay, *steps_view, *files_view, *detail_timer;
    uint32_t tick, elapsed, shown_seconds;
    lv_obj_t *step_track;
    unsigned step_count;
    uint32_t steps_done, steps_active;
};

static const codex_theme_t *feed_theme(const feed_ctx_t *ctx)
{
    return (ctx && ctx->theme) ? ctx->theme : &codex_theme_gemini;
}

static void update_jump_btn(feed_ctx_t *ctx);
static void update_empty_state(feed_ctx_t *ctx);
static void update_thinking_visibility(feed_ctx_t *ctx);
static void update_filter_bar_style(feed_ctx_t *ctx);
static void apply_filter_to_card(feed_ctx_t *ctx, lv_obj_t *card, const feed_card_t *row);

/* gemini_progress labels are the same per-step statuses shown in the card body. */
static void pulse_step_dot(void *obj, int32_t opacity)
{
    lv_obj_set_style_text_opa(obj, opacity, LV_PART_MAIN);
}

static void pulse_bg_opa(void *obj, int32_t opacity)
{
    lv_obj_set_style_bg_opa(obj, opacity, LV_PART_MAIN);
}

static void draw_step_track(lv_event_t *e)
{
    lv_obj_t *track = lv_event_get_target_obj(e);
    const feed_card_t *row = lv_event_get_user_data(e);
    lv_area_t area;
    lv_obj_get_coords(track, &area);
    if (!row->step_count) return;

    const int32_t width = lv_area_get_width(&area);
    const int32_t cy = (area.y1 + area.y2) / 2;
    const lv_color_t accent = lv_obj_get_style_text_color(track, LV_PART_MAIN);
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.radius = LV_RADIUS_CIRCLE;
    for (unsigned i = 0; i < row->step_count; ++i) {
        uint32_t bit = 1u << i;
        int32_t left = area.x1 + (int32_t)i * width / (int32_t)row->step_count;
        int32_t right = area.x1 + (int32_t)(i + 1) * width / (int32_t)row->step_count - 3;
        if (right < left) right = left;
        lv_area_t segment = {left, cy - 1, right, cy + 2};
        rect.bg_color = accent;
        rect.bg_opa = (row->steps_done & bit) ? LV_OPA_COVER :
                      (row->steps_active & bit) ? LV_OPA_40 : LV_OPA_20;
        lv_draw_rect(lv_event_get_layer(e), &rect, &segment);
        if (row->steps_active & bit) {
            int32_t cx = (left + right) / 2;
            int32_t radius = LV_MIN(3, (right - left) / 2);
            if (radius < 1) radius = 1;
            lv_area_t dot = {cx - radius, cy - radius, cx + radius, cy + radius};
            rect.bg_opa = lv_obj_get_style_text_opa(track, LV_PART_MAIN);
            lv_draw_rect(lv_event_get_layer(e), &rect, &dot);
        }
    }
}

static void apply_step_track_state(feed_card_t *row, unsigned count, uint32_t done, uint32_t active)
{
    if (!row || !row->step_track) return;
    if (count == row->step_count && done == row->steps_done && active == row->steps_active) return;

    lv_obj_t *track = row->step_track;
    if (active && !row->steps_active) {
        lv_anim_t pulse;
        lv_anim_init(&pulse);
        lv_anim_set_var(&pulse, track);
        lv_anim_set_exec_cb(&pulse, pulse_step_dot);
        lv_anim_set_values(&pulse, LV_OPA_50, LV_OPA_COVER);
        lv_anim_set_duration(&pulse, 850);
        lv_anim_set_playback_duration(&pulse, 850);
        lv_anim_set_path_cb(&pulse, lv_anim_path_ease_in_out);
        lv_anim_set_repeat_count(&pulse, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&pulse);
    } else if (!active && row->steps_active) {
        lv_anim_delete(track, pulse_step_dot);
        pulse_step_dot(track, LV_OPA_COVER);
    }
    row->step_count = count;
    row->steps_done = done;
    row->steps_active = active;
    lv_obj_set_flag(track, LV_OBJ_FLAG_HIDDEN, count == 0);
    lv_obj_invalidate(track);
}

static void update_step_track(feed_card_t *row, const char *body)
{
    unsigned count = 0;
    uint32_t done = 0, active = 0;
    for (const char *p = body; p && *p && count < 24; ) {
        const char *next = strchr(p, '\n');
        const char *end = *p == '[' ? strstr(p, "]  ") : NULL;
        if (end && (!next || end < next)) {
            uint32_t bit = 1u << count++;
            if (!strncmp(p, "[已完成]  ", sizeof("[已完成]  ") - 1)) done |= bit;
            if (!strncmp(p, "[进行中]  ", sizeof("[进行中]  ") - 1)) active |= bit;
        }
        p = next ? next + 1 : NULL;
    }
    if (count == row->step_count && done == row->steps_done && active == row->steps_active) return;
    apply_step_track_state(row, count, done, active);
    ESP_LOGI(TAG, "Gemini step line count=%u done=%x active=%x", count, (unsigned)done, (unsigned)active);
}

static void update_step_track_from_detail(feed_card_t *row, const char *rows)
{
    unsigned count = 0;
    uint32_t done = 0, active = 0;
    for (const char *p = rows; p && *p && count < 24; ) {
        const char *next = strchr(p, '\n');
        if (p[0] == 'S' && p[1] == '\t' && p[2] && p[3] == '\t') {
            uint32_t bit = 1u << count++;
            if (p[2] == 'D') done |= bit;
            else if (p[2] == 'A') active |= bit;
        }
        p = next ? next + 1 : NULL;
    }
    apply_step_track_state(row, count, done, active);
}

static feed_card_t *current_progress(lv_obj_t *list)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(list); ++i) {
        feed_card_t *row = lv_obj_get_user_data(lv_obj_get_child(list, i));
        if (row && row->current_progress) return row;
    }
    return NULL;
}

static void free_card(lv_event_t *e)
{
    feed_card_t *row = lv_obj_get_user_data(lv_event_get_target_obj(e));
    if (row) {
        if (row->step_track) lv_anim_delete(row->step_track, pulse_step_dot);
        if (row->feed) {
            feed_ctx_t *ctx = lv_obj_get_user_data(row->feed);
            if (ctx) {
                if (ctx->overlay_owner == row) ctx->overlay_owner = NULL;
                if (ctx->reader_owner == row) {
                    ctx->reader_owner = NULL;
                    if (ctx->reader_overlay) {
                        lv_obj_delete(ctx->reader_overlay);
                        ctx->reader_overlay = NULL;
                    }
                }
            }
        }
        if (row->overlay) lv_obj_delete(row->overlay);
        lv_free(row->detail_rows);
        lv_free(row->project_name);
        lv_free(row->full_body);
        lv_free(row->edit_file);
        lv_free(row->merged_edit_ids);
        lv_free(row);
    }
}

static void apply_card_theme(lv_obj_t *card, const codex_theme_t *theme, bool workbuddy)
{
    feed_card_t *row = lv_obj_get_user_data(card);
    if (!row || row->project_row) return;
    bool user = row->kind == CODEX_FEED_USER;
    uint32_t accent = row->icon_bg ? row->icon_bg : theme->accent;
    uint32_t title = row->kind <= CODEX_FEED_TOOL ? theme->text_strong : k_styles[row->kind].title_color;
    uint32_t icon = row->kind <= CODEX_FEED_TOOL ? theme->accent : k_styles[row->kind].icon_bg;
    if (row->icon_bg) title = icon = row->icon_bg;

    if (user && row->bubble_card) {
        lv_color_t tint = lv_color_mix(lv_color_hex(accent), lv_color_hex(0xFFFFFF), 24);
        lv_color_t tint_bd = lv_color_mix(lv_color_hex(accent), lv_color_hex(0xFFFFFF), 58);
        lv_obj_set_style_bg_color(row->bubble_card, tint, 0);
        lv_obj_set_style_border_color(row->bubble_card, tint_bd, 0);
        lv_obj_set_style_shadow_color(row->bubble_card, lv_color_hex(theme->card_shadow), 0);
        if (row->icon) {
            lv_obj_set_style_bg_color(row->icon, lv_color_hex(accent), 0);
            lv_obj_set_style_text_color(row->icon, lv_color_hex(0xFFFFFF), 0);
        }
        if (row->title) lv_obj_set_style_text_color(row->title, lv_color_hex(accent), 0);
        if (row->time) lv_obj_set_style_text_color(row->time, lv_color_hex(theme->text_faint), 0);
        return;
    }

    bool failed = row->kind == CODEX_FEED_FAILED;
    uint32_t background = failed ? 0xFFF7F7 : (workbuddy && row->kind == CODEX_FEED_AGENT ? theme->pill_bg : theme->card_bg);
    uint32_t border = failed ? 0xF5C2C2 : theme->card_border;
    if (workbuddy && row->kind == CODEX_FEED_AGENT) title = theme->text_strong;
    lv_obj_set_style_bg_color(card, lv_color_hex(background), 0);
    lv_obj_set_style_border_color(card, lv_color_hex(border), 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(theme->card_shadow), 0);
    if (row->title) lv_obj_set_style_text_color(row->title, lv_color_hex(title), 0);
    if (row->time) lv_obj_set_style_text_color(row->time, lv_color_hex(theme->text_faint), 0);
    if (row->step_track) lv_obj_set_style_text_color(row->step_track, lv_color_hex(theme->accent), 0);
    if (row->body && !row->body_box) lv_obj_set_style_text_color(row->body, lv_color_hex(theme->text_primary), 0);
    if (row->icon) {
        lv_obj_set_style_bg_color(row->icon, lv_color_hex(row->line_icon && !row->icon_bg ? theme->pill_bg : icon), 0);
        if (row->line_icon)
            lv_obj_set_style_text_color(row->icon, lv_color_hex(row->icon_bg ? 0xFFFFFF : title), 0);
    }
}

static void on_feed_delete(lv_event_t *e)
{
    lv_obj_t *col = lv_event_get_target_obj(e);
    feed_ctx_t *ctx = lv_obj_get_user_data(col);
    if (ctx) {
        for (int i = 0; i < 3; ++i) {
            if (ctx->thinking_dots[i]) lv_anim_delete(ctx->thinking_dots[i], pulse_bg_opa);
        }
        lv_free(ctx);
        lv_obj_set_user_data(col, NULL);
    }
}

/* 兜底时间戳: PC 端未传 time 字段时显示设备运行时长 HH:MM, 超 99h 显示 "99h+" 提示不再可靠. */
static void fmt_uptime(char *out, size_t n)
{
    int64_t us = esp_timer_get_time();
    unsigned sec = (unsigned)(us / 1000000);
    unsigned hh = sec / 3600;
    if (hh > 99u) {
        snprintf(out, n, "99h+");
        return;
    }
    snprintf(out, n, "%02u:%02u", hh, (sec / 60) % 60u);
}

static void sync_live_phase_layout(feed_ctx_t *ctx, bool action_visible)
{
    if (action_visible) {
        lv_obj_set_flex_grow(ctx->live_phase_lbl, 0);
        lv_obj_set_width(ctx->live_phase_lbl, LV_SIZE_CONTENT);
        lv_obj_set_style_max_width(ctx->live_phase_lbl, 220, 0);
    } else {
        lv_obj_set_style_max_width(ctx->live_phase_lbl, LV_COORD_MAX, 0);
        lv_obj_set_width(ctx->live_phase_lbl, 0);
        lv_obj_set_flex_grow(ctx->live_phase_lbl, 1);
    }
}

static void draw_icon_line(lv_layer_t *layer, lv_color_t color,
                           lv_point_precise_t start, lv_point_precise_t end)
{
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.p1 = start;
    line.p2 = end;
    line.color = color;
    line.width = 2;
    line.round_start = 1;
    line.round_end = 1;
    lv_draw_line(layer, &line);
}

static void draw_icon_outline(lv_layer_t *layer, const lv_area_t *area,
                              int32_t radius, lv_color_t color, lv_opa_t fill,
                              lv_color_t bg)
{
    lv_draw_rect_dsc_t outline;
    lv_draw_rect_dsc_init(&outline);
    outline.radius = radius;
    outline.bg_color = bg;
    outline.bg_opa = fill;
    outline.border_color = color;
    outline.border_width = 2;
    outline.border_opa = LV_OPA_COVER;
    outline.border_side = LV_BORDER_SIDE_FULL;
    lv_draw_rect(layer, &outline, area);
}

static void draw_feed_icon(lv_event_t *e)
{
    lv_obj_t *icon = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    codex_feed_kind_t kind = (codex_feed_kind_t)(uintptr_t)lv_event_get_user_data(e);
    lv_color_t color = lv_obj_get_style_text_color(icon, LV_PART_MAIN);
    lv_color_t bg = lv_obj_get_style_bg_color(icon, LV_PART_MAIN);
    lv_area_t tile;
    lv_obj_get_coords(icon, &tile);
    int32_t tw = lv_area_get_width(&tile);
    bool compact = tw <= 26;
    int32_t box = compact ? 16 : 22;
    int32_t x = tile.x1 + (tw - box) / 2;
    int32_t y = tile.y1 + (lv_area_get_height(&tile) - box) / 2;

    switch (kind) {
    case CODEX_FEED_TOOL: {
        if (compact) {
            lv_area_t lens = {x + 1, y + 1, x + 11, y + 11};
            draw_icon_outline(layer, &lens, LV_RADIUS_CIRCLE, color, LV_OPA_TRANSP, bg);
            draw_icon_line(layer, color, (lv_point_precise_t){x + 10, y + 10},
                           (lv_point_precise_t){x + 14, y + 14});
        } else {
            lv_area_t lens = {x + 2, y + 2, x + 15, y + 15};
            draw_icon_outline(layer, &lens, LV_RADIUS_CIRCLE, color, LV_OPA_TRANSP, bg);
            draw_icon_line(layer, color, (lv_point_precise_t){x + 13, y + 13},
                           (lv_point_precise_t){x + 20, y + 20});
        }
        break;
    }
    case CODEX_FEED_AGENT: {
        if (compact) {
            lv_area_t rear = {x + 1, y + 1, x + 10, y + 9};
            lv_area_t front = {x + 6, y + 6, x + 15, y + 13};
            draw_icon_outline(layer, &rear, 2, color, LV_OPA_COVER, bg);
            draw_icon_outline(layer, &front, 2, color, LV_OPA_COVER, bg);
        } else {
            lv_area_t rear = {x + 1, y + 2, x + 13, y + 12};
            lv_area_t front = {x + 8, y + 8, x + 20, y + 17};
            draw_icon_outline(layer, &rear, 3, color, LV_OPA_COVER, bg);
            draw_icon_line(layer, color, (lv_point_precise_t){x + 5, y + 10},
                           (lv_point_precise_t){x + 3, y + 15});
            draw_icon_outline(layer, &front, 3, color, LV_OPA_COVER, bg);
            draw_icon_line(layer, color, (lv_point_precise_t){x + 16, y + 16},
                           (lv_point_precise_t){x + 18, y + 20});
        }
        break;
    }
    case CODEX_FEED_USER: {
        if (compact) {
            lv_area_t head = {x + 4, y + 1, x + 11, y + 8};
            draw_icon_outline(layer, &head, LV_RADIUS_CIRCLE, color, LV_OPA_TRANSP, bg);
            lv_draw_arc_dsc_t shoulders;
            lv_draw_arc_dsc_init(&shoulders);
            shoulders.center = (lv_point_t){x + 8, y + 15};
            shoulders.radius = 6;
            shoulders.start_angle = 180;
            shoulders.end_angle = 360;
            shoulders.width = 2;
            shoulders.color = color;
            shoulders.rounded = 1;
            lv_draw_arc(layer, &shoulders);
        } else {
            lv_area_t head = {x + 6, y + 1, x + 15, y + 10};
            draw_icon_outline(layer, &head, LV_RADIUS_CIRCLE, color, LV_OPA_TRANSP, bg);
            lv_draw_arc_dsc_t shoulders;
            lv_draw_arc_dsc_init(&shoulders);
            shoulders.center = (lv_point_t){x + 10, y + 20};
            shoulders.radius = 9;
            shoulders.start_angle = 180;
            shoulders.end_angle = 360;
            shoulders.width = 2;
            shoulders.color = color;
            shoulders.rounded = 1;
            lv_draw_arc(layer, &shoulders);
            draw_icon_line(layer, color, (lv_point_precise_t){x + 2, y + 20},
                           (lv_point_precise_t){x + 18, y + 20});
        }
        break;
    }
    default:
        break;
    }
}

static lv_obj_t *project_label(lv_obj_t *parent, const char *text, int width, uint32_t ink)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, codex_font_small, 0);
    lv_obj_set_height(label, lv_font_get_line_height(codex_font_small));
    lv_obj_set_width(label, width);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(label, lv_color_hex(ink), 0);
    lv_label_set_text(label, text ? text : "");
    return label;
}

static void style_slim_scrollbar(lv_obj_t *obj, const codex_theme_t *theme)
{
    if (!obj || !theme) return;
    lv_obj_set_style_width(obj, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(obj, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(obj, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(obj, lv_color_hex(theme->card_border), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(obj, LV_OPA_80, LV_PART_SCROLLBAR);
}

static bool has_any_edit_rows(const feed_ctx_t *ctx)
{
    if (!ctx || !ctx->list) return false;
    uint32_t n = lv_obj_get_child_count(ctx->list);
    for (uint32_t i = 0; i < n; ++i) {
        feed_card_t *row = lv_obj_get_user_data(lv_obj_get_child(ctx->list, i));
        if (row && row->is_edit) return true;
    }
    return false;
}

static void update_filter_bar_style(feed_ctx_t *ctx)
{
    if (!ctx || !ctx->filter_bar) return;
    const codex_theme_t *theme = feed_theme(ctx);
    bool show = ctx->project_tasks || has_any_edit_rows(ctx);
    if (ctx->live_bar && !lv_obj_has_flag(ctx->live_bar, LV_OBJ_FLAG_HIDDEN)) {
        show = false;
    }
    lv_obj_set_flag(ctx->filter_bar, LV_OBJ_FLAG_HIDDEN, !show);
    lv_obj_set_style_bg_color(ctx->filter_bar, lv_color_hex(theme->btn_bg), 0);
    lv_obj_set_style_border_color(ctx->filter_bar, lv_color_hex(theme->card_border), 0);
    for (int i = 0; i < 3; ++i) {
        bool active = ((int)ctx->filter == i);
        lv_obj_set_style_bg_color(ctx->filter_btns[i], lv_color_hex(theme->card_bg), 0);
        lv_obj_set_style_bg_opa(ctx->filter_btns[i], active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(ctx->filter_lbls[i],
                                    lv_color_hex(active ? theme->accent : theme->text_sub), 0);
    }
}

static void apply_filter_to_card(feed_ctx_t *ctx, lv_obj_t *card, const feed_card_t *row)
{
    if (!ctx || !card || !row) return;
    bool hide = false;
    if (ctx->filter == CODEX_FILTER_DIALOG && row->is_edit) hide = true;
    else if (ctx->filter == CODEX_FILTER_EDITS && !row->is_edit) hide = true;
    lv_obj_set_flag(card, LV_OBJ_FLAG_HIDDEN, hide);
}

static void apply_feed_filter(feed_ctx_t *ctx)
{
    if (!ctx || !ctx->list) return;
    uint32_t n = lv_obj_get_child_count(ctx->list);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t *card = lv_obj_get_child(ctx->list, i);
        feed_card_t *row = lv_obj_get_user_data(card);
        if (row) apply_filter_to_card(ctx, card, row);
    }
    lv_obj_scroll_to_y(ctx->list, 0, LV_ANIM_OFF);
    ctx->unread_count = 0;
    update_filter_bar_style(ctx);
    update_empty_state(ctx);
    update_jump_btn(ctx);
}

static void on_filter_click(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target_obj(e);
    feed_ctx_t *ctx = lv_event_get_user_data(e);
    if (!ctx) return;
    for (int i = 0; i < 3; ++i) {
        if (ctx->filter_btns[i] == btn) {
            if (ctx->filter != (feed_filter_t)i) {
                ctx->filter = (feed_filter_t)i;
                apply_feed_filter(ctx);
            }
            return;
        }
    }
}

static void update_jump_btn(feed_ctx_t *ctx)
{
    if (!ctx || !ctx->jump_btn || !ctx->list) return;
    bool overlay_open = (ctx->overlay_owner && ctx->overlay_owner->overlay) || ctx->reader_overlay;
    int32_t scroll_y = lv_obj_get_scroll_y(ctx->list);
    if (overlay_open || scroll_y <= 24) {
        if (scroll_y <= 20) ctx->unread_count = 0;
        lv_obj_add_flag(ctx->jump_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (scroll_y <= 60 && ctx->unread_count == 0) {
        lv_obj_add_flag(ctx->jump_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const codex_theme_t *theme = feed_theme(ctx);
    if (ctx->unread_count > 0) {
        char buf[40];
        snprintf(buf, sizeof(buf), "↑ %u 条新消息", (unsigned)ctx->unread_count);
        lv_label_set_text(ctx->jump_lbl, buf);
        lv_obj_set_style_bg_color(ctx->jump_btn, lv_color_hex(theme->accent), 0);
        lv_obj_set_style_border_color(ctx->jump_btn, lv_color_hex(theme->accent), 0);
        lv_obj_set_style_text_color(ctx->jump_lbl, lv_color_hex(0xFFFFFF), 0);
    } else {
        lv_label_set_text(ctx->jump_lbl, "↑ 回到最新");
        lv_obj_set_style_bg_color(ctx->jump_btn, lv_color_hex(theme->card_bg), 0);
        lv_obj_set_style_border_color(ctx->jump_btn, lv_color_hex(theme->card_border), 0);
        lv_obj_set_style_text_color(ctx->jump_lbl, lv_color_hex(theme->accent), 0);
    }
    lv_obj_clear_flag(ctx->jump_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(ctx->jump_btn);
}

static void on_list_scroll(lv_event_t *e)
{
    feed_ctx_t *ctx = lv_event_get_user_data(e);
    if (ctx) update_jump_btn(ctx);
}

static void on_jump_top_click(lv_event_t *e)
{
    feed_ctx_t *ctx = lv_event_get_user_data(e);
    if (!ctx || !ctx->list) return;
    ctx->unread_count = 0;
    lv_obj_scroll_to_y(ctx->list, 0, LV_ANIM_ON);
    lv_obj_add_flag(ctx->jump_btn, LV_OBJ_FLAG_HIDDEN);
}

static void update_empty_state(feed_ctx_t *ctx)
{
    if (!ctx || !ctx->empty_box || !ctx->list) return;
    uint32_t visible = 0;
    uint32_t n = lv_obj_get_child_count(ctx->list);
    for (uint32_t i = 0; i < n; ++i) {
        if (!lv_obj_has_flag(lv_obj_get_child(ctx->list, i), LV_OBJ_FLAG_HIDDEN)) {
            ++visible;
            break;
        }
    }
    bool active_vis = ctx->active_list && !lv_obj_has_flag(ctx->active_list, LV_OBJ_FLAG_HIDDEN) &&
                      lv_obj_get_child_count(ctx->active_list) > 0;
    bool think_vis = ctx->thinking_anim_on;
    if (visible > 0 || active_vis || think_vis) {
        lv_obj_add_flag(ctx->empty_box, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const codex_theme_t *theme = feed_theme(ctx);
    lv_obj_set_style_bg_color(ctx->empty_box, lv_color_hex(theme->card_bg), 0);
    lv_obj_set_style_border_color(ctx->empty_box, lv_color_hex(theme->card_border), 0);
    lv_obj_set_style_text_color(ctx->empty_title, lv_color_hex(theme->text_strong), 0);
    lv_obj_set_style_text_color(ctx->empty_sub, lv_color_hex(theme->text_faint), 0);

    if (ctx->filter == CODEX_FILTER_EDITS) {
        lv_label_set_text(ctx->empty_title, "暂无文件改动记录");
        lv_label_set_text(ctx->empty_sub, "AI 修改文件后会自动合并展示在此处");
    } else if (ctx->filter == CODEX_FILTER_DIALOG) {
        lv_label_set_text(ctx->empty_title, "暂无对话消息");
        lv_label_set_text(ctx->empty_sub, "发送提问后将在此呈现一问一答");
    } else if (ctx->host_online) {
        lv_label_set_text(ctx->empty_title, "已连接 · 等待下一次对话");
        lv_label_set_text(ctx->empty_sub, "在电脑端发送提问或启动任务即可实时同步");
    } else {
        lv_label_set_text(ctx->empty_title, "等待电脑端连接…");
        lv_label_set_text(ctx->empty_sub, "连接 USB 并运行同步助手后自动展示实时消息");
    }
    lv_obj_clear_flag(ctx->empty_box, LV_OBJ_FLAG_HIDDEN);
}

static void update_thinking_visibility(feed_ctx_t *ctx)
{
    if (!ctx || !ctx->live_bar) return;
    bool has_active = ctx->active_list && lv_obj_get_child_count(ctx->active_list) > 0;
    bool show = ctx->thinking_active && !has_active;
    lv_obj_set_flag(ctx->live_bar, LV_OBJ_FLAG_HIDDEN, !show && !ctx->live_status_visible);
    lv_obj_set_flag(ctx->live_dot, LV_OBJ_FLAG_HIDDEN, show);
    if (ctx->summary_wrap)
        lv_obj_set_flag(ctx->summary_wrap, LV_OBJ_FLAG_HIDDEN, !ctx->project_tasks || show);
    for (int i = 0; i < 3; ++i)
        lv_obj_set_flag(ctx->thinking_dots[i], LV_OBJ_FLAG_HIDDEN, !show);
    update_filter_bar_style(ctx);
    if (show && !ctx->thinking_anim_on) {
        ctx->thinking_anim_on = true;
        for (int i = 0; i < 3; ++i) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, ctx->thinking_dots[i]);
            lv_anim_set_exec_cb(&a, pulse_bg_opa);
            lv_anim_set_values(&a, LV_OPA_30, LV_OPA_COVER);
            lv_anim_set_delay(&a, (uint32_t)(i * 180));
            lv_anim_set_duration(&a, 520);
            lv_anim_set_playback_duration(&a, 520);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&a);
        }
    } else if (!show && ctx->thinking_anim_on) {
        ctx->thinking_anim_on = false;
        for (int i = 0; i < 3; ++i) {
            lv_anim_delete(ctx->thinking_dots[i], pulse_bg_opa);
            lv_obj_set_style_bg_opa(ctx->thinking_dots[i], LV_OPA_COVER, 0);
        }
    }
    update_empty_state(ctx);
}

lv_obj_t *codex_feed_create(lv_obj_t *parent)
{
    feed_ctx_t *ctx = lv_malloc_zeroed(sizeof(*ctx));
    if (!ctx) return NULL;

    ctx->theme = &codex_theme_gpt;
    lv_obj_t *col = lv_obj_create(parent);
    lv_obj_set_user_data(col, ctx);
    lv_obj_add_event_cb(col, on_feed_delete, LV_EVENT_DELETE, NULL);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(col, 0, 0);
    lv_obj_set_style_pad_all(col, 0, 0);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    int32_t line_height = lv_font_get_line_height(codex_font_small);

    /* 顶部标题栏：强调竖条 + 消息中心 + [全部|对话|改动]筛选条 + 右侧实时进度条或汇总胶囊 */
    lv_obj_t *hdr = lv_obj_create(col);
    lv_obj_set_size(hdr, LV_PCT(100), 36);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hdr, 0, 0);
    lv_obj_set_style_pad_hor(hdr, 2, 0);
    lv_obj_set_style_pad_ver(hdr, 0, 0);
    lv_obj_set_style_pad_column(hdr, 8, 0);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *accent_bar = lv_obj_create(hdr);
    ctx->accent_bar = accent_bar;
    lv_obj_set_size(accent_bar, 4, 16);
    lv_obj_set_style_radius(accent_bar, 2, 0);
    lv_obj_set_style_bg_color(accent_bar, lv_color_hex(0xD97706), 0);
    lv_obj_set_style_bg_opa(accent_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(accent_bar, 0, 0);
    lv_obj_set_style_pad_all(accent_bar, 0, 0);
    lv_obj_clear_flag(accent_bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(hdr);
    ctx->title_lbl = title;
    lv_label_set_text(title, "消息中心");
    lv_obj_set_style_text_color(title, lv_color_hex(0x3F3126), 0);

    /* 紧凑三段筛选胶囊（全部 / 对话 / 改动），一键剥离编辑流水回归纯净对话 */
    lv_obj_t *fbar = lv_obj_create(hdr);
    ctx->filter_bar = fbar;
    lv_obj_remove_style_all(fbar);
    lv_obj_set_size(fbar, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_margin_left(fbar, 4, 0);
    lv_obj_set_style_radius(fbar, 15, 0);
    lv_obj_set_style_bg_color(fbar, lv_color_hex(0xF3F5FD), 0);
    lv_obj_set_style_bg_opa(fbar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(fbar, 1, 0);
    lv_obj_set_style_border_color(fbar, lv_color_hex(0xD5DCF5), 0);
    lv_obj_set_style_pad_all(fbar, 2, 0);
    lv_obj_set_style_pad_column(fbar, 2, 0);
    lv_obj_set_flex_flow(fbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fbar, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(fbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(fbar, LV_OBJ_FLAG_HIDDEN);

    static const char *const k_filter_names[3] = { "全部", "对话", "改动" };
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *b = lv_button_create(fbar);
        ctx->filter_btns[i] = b;
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, LV_SIZE_CONTENT, 24);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_pad_hor(b, 9, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(b, i == 0 ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(b, on_filter_click, LV_EVENT_CLICKED, ctx);

        ctx->filter_lbls[i] = project_label(b, k_filter_names[i], LV_SIZE_CONTENT,
                                            i == 0 ? 0x4F46E5 : 0x53598A);
    }

    /* 右侧同行实时执行进度胶囊（ChatGPT / CodeBuddy 模式） */
    lv_obj_t *live = lv_obj_create(hdr);
    ctx->live_bar = live;
    lv_obj_set_size(live, 0, 34);
    lv_obj_set_flex_grow(live, 1);
    lv_obj_set_style_margin_left(live, 6, 0);
    lv_obj_set_style_radius(live, 17, 0);
    lv_obj_set_style_bg_color(live, lv_color_hex(0xFFFDF9), 0);
    lv_obj_set_style_bg_opa(live, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(live, 1, 0);
    lv_obj_set_style_border_color(live, lv_color_hex(0xE6D7C5), 0);
    lv_obj_set_style_pad_hor(live, 10, 0);
    lv_obj_set_style_pad_ver(live, 0, 0);
    lv_obj_set_style_pad_column(live, 7, 0);
    lv_obj_set_flex_flow(live, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(live, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(live, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(live, LV_OBJ_FLAG_HIDDEN);

    ctx->live_dot = lv_obj_create(live);
    lv_obj_set_size(ctx->live_dot, 8, 8);
    lv_obj_set_style_radius(ctx->live_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ctx->live_dot, lv_color_hex(0xD97706), 0);
    lv_obj_set_style_bg_opa(ctx->live_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ctx->live_dot, 0, 0);
    lv_obj_set_style_pad_all(ctx->live_dot, 0, 0);
    lv_obj_clear_flag(ctx->live_dot, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 3; ++i) {
        lv_obj_t *d = lv_obj_create(live);
        ctx->thinking_dots[i] = d;
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 6, 6);
        lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(0xD97706), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    }

    ctx->live_phase_lbl = lv_label_create(live);
    lv_obj_set_height(ctx->live_phase_lbl, line_height);
    lv_label_set_long_mode(ctx->live_phase_lbl, LV_LABEL_LONG_DOT);
    lv_label_set_text(ctx->live_phase_lbl, "正在思考");
    lv_obj_set_style_text_color(ctx->live_phase_lbl, lv_color_hex(0x5C4B3E), 0);
    sync_live_phase_layout(ctx, false);

    lv_obj_t *act = lv_obj_create(live);
    ctx->live_action_box = act;
    lv_obj_set_size(act, 0, LV_MAX(line_height, 30));
    lv_obj_set_flex_grow(act, 1);
    lv_obj_set_style_bg_opa(act, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(act, 0, 0);
    lv_obj_set_style_pad_all(act, 0, 0);
    lv_obj_set_style_pad_column(act, 6, 0);
    lv_obj_set_flex_flow(act, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(act, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(act, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(act, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *sep = lv_obj_create(act);
    ctx->live_sep = sep;
    lv_obj_set_size(sep, 1, 14);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0xE2D6C7), 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sep, 0, 0);
    lv_obj_set_style_pad_all(sep, 0, 0);
    lv_obj_clear_flag(sep, LV_OBJ_FLAG_SCROLLABLE);

    ctx->live_action_badge = lv_obj_create(act);
    lv_obj_set_size(ctx->live_action_badge, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_min_width(ctx->live_action_badge, 30, 0);
    lv_obj_set_style_radius(ctx->live_action_badge, 7, 0);
    lv_obj_set_style_bg_color(ctx->live_action_badge, lv_color_hex(0xF4ECE1), 0);
    lv_obj_set_style_bg_opa(ctx->live_action_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ctx->live_action_badge, 1, 0);
    lv_obj_set_style_border_color(ctx->live_action_badge, lv_color_hex(0xDFD0BC), 0);
    lv_obj_set_style_pad_hor(ctx->live_action_badge, 6, 0);
    lv_obj_set_style_pad_ver(ctx->live_action_badge, 0, 0);
    lv_obj_clear_flag(ctx->live_action_badge, LV_OBJ_FLAG_SCROLLABLE);

    ctx->live_action_tag_lbl = lv_label_create(ctx->live_action_badge);
    lv_label_set_text(ctx->live_action_tag_lbl, ">_");
    lv_obj_set_style_text_color(ctx->live_action_tag_lbl, lv_color_hex(0x4A3728), 0);
    lv_obj_center(ctx->live_action_tag_lbl);

    ctx->live_action_lbl = lv_label_create(act);
    lv_obj_set_width(ctx->live_action_lbl, 0);
    lv_obj_set_height(ctx->live_action_lbl, line_height);
    lv_obj_set_flex_grow(ctx->live_action_lbl, 1);
    lv_label_set_long_mode(ctx->live_action_lbl, LV_LABEL_LONG_DOT);
    lv_label_set_text(ctx->live_action_lbl, "");
    lv_obj_set_style_text_color(ctx->live_action_lbl, lv_color_hex(0x2B2118), 0);

    /* Gemini 项目任务模式标题栏右侧汇总胶囊 */
    lv_obj_t *sum_wrap = lv_obj_create(hdr);
    ctx->summary_wrap = sum_wrap;
    lv_obj_remove_style_all(sum_wrap);
    lv_obj_set_size(sum_wrap, 0, 32);
    lv_obj_set_flex_grow(sum_wrap, 1);
    lv_obj_set_style_pad_right(sum_wrap, 8, 0);
    lv_obj_set_flex_flow(sum_wrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sum_wrap, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(sum_wrap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(sum_wrap, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *sum_pill = lv_obj_create(sum_wrap);
    ctx->summary_pill = sum_pill;
    lv_obj_remove_style_all(sum_pill);
    lv_obj_set_size(sum_pill, LV_SIZE_CONTENT, 32);
    lv_obj_set_style_radius(sum_pill, 16, 0);
    lv_obj_set_style_bg_color(sum_pill, lv_color_hex(0xF9FAFF), 0);
    lv_obj_set_style_bg_opa(sum_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sum_pill, 1, 0);
    lv_obj_set_style_border_color(sum_pill, lv_color_hex(0xD5DCF5), 0);
    lv_obj_set_style_pad_hor(sum_pill, 12, 0);
    lv_obj_set_style_pad_column(sum_pill, 7, 0);
    lv_obj_set_flex_flow(sum_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sum_pill, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(sum_pill, LV_OBJ_FLAG_SCROLLABLE);

    ctx->summary_dot = lv_obj_create(sum_pill);
    lv_obj_remove_style_all(ctx->summary_dot);
    lv_obj_set_size(ctx->summary_dot, 8, 8);
    lv_obj_set_style_radius(ctx->summary_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ctx->summary_dot, lv_color_hex(0x4F46E5), 0);
    lv_obj_set_style_bg_opa(ctx->summary_dot, LV_OPA_COVER, 0);

    ctx->summary_lbl = lv_label_create(sum_pill);
    lv_obj_set_height(ctx->summary_lbl, line_height);
    lv_label_set_text(ctx->summary_lbl, "");
    lv_obj_set_style_text_color(ctx->summary_lbl, lv_color_hex(0x53598A), 0);

    ctx->summary_plus_lbl = lv_label_create(sum_pill);
    lv_obj_set_height(ctx->summary_plus_lbl, line_height);
    lv_obj_set_style_margin_left(ctx->summary_plus_lbl, 4, 0);
    lv_label_set_text(ctx->summary_plus_lbl, "");
    lv_obj_set_style_text_color(ctx->summary_plus_lbl, lv_color_hex(DIFF_PLUS_HEX), 0);
    lv_obj_add_flag(ctx->summary_plus_lbl, LV_OBJ_FLAG_HIDDEN);

    ctx->summary_minus_lbl = lv_label_create(sum_pill);
    lv_obj_set_height(ctx->summary_minus_lbl, line_height);
    lv_label_set_text(ctx->summary_minus_lbl, "");
    lv_obj_set_style_text_color(ctx->summary_minus_lbl, lv_color_hex(DIFF_MINUS_HEX), 0);
    lv_obj_add_flag(ctx->summary_minus_lbl, LV_OBJ_FLAG_HIDDEN);

    /* 吸顶进行中任务区（仅 Gemini 项目任务模式显示，下划历史时始终固定可见） */
    lv_obj_t *active_list = lv_obj_create(col);
    ctx->active_list = active_list;
    lv_obj_remove_style_all(active_list);
    lv_obj_set_size(active_list, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(active_list, 204, 0);
    lv_obj_set_style_pad_left(active_list, 2, 0);
    lv_obj_set_style_pad_right(active_list, 10, 0);
    lv_obj_set_style_pad_ver(active_list, 0, 0);
    lv_obj_set_style_pad_row(active_list, 6, 0);
    lv_obj_set_flex_flow(active_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(active_list, LV_DIR_VER);
    lv_obj_set_style_width(active_list, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(active_list, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(active_list, 2, LV_PART_SCROLLBAR);
    lv_obj_add_flag(active_list, LV_OBJ_FLAG_HIDDEN);

    /* 列表区 (可滚动，右侧为滚动条预留安全距，避免压住时间戳) */
    lv_obj_t *list = lv_obj_create(col);
    ctx->list = list;
    lv_obj_set_size(list, LV_PCT(100), 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_style_pad_left(list, 2, 0);
    lv_obj_set_style_pad_ver(list, 2, 0);
    lv_obj_set_style_pad_right(list, 10, 0);
    lv_obj_set_style_width(list, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(list, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(list, 2, LV_PART_SCROLLBAR);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_add_event_cb(list, on_list_scroll, LV_EVENT_SCROLL, ctx);

    /* 空状态极简引导卡（悬浮居中于列表区，无消息时呈现，不拦截触控） */
    lv_obj_t *empty = lv_obj_create(col);
    ctx->empty_box = empty;
    lv_obj_remove_style_all(empty);
    lv_obj_remove_flag(empty, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(empty, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(empty, 420, LV_SIZE_CONTENT);
    lv_obj_align(empty, LV_ALIGN_CENTER, -4, 18);
    lv_obj_set_style_radius(empty, 14, 0);
    lv_obj_set_style_bg_color(empty, lv_color_hex(0xFFFDF9), 0);
    lv_obj_set_style_bg_opa(empty, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(empty, 1, 0);
    lv_obj_set_style_border_color(empty, lv_color_hex(0xE6D7C5), 0);
    lv_obj_set_style_pad_hor(empty, 20, 0);
    lv_obj_set_style_pad_ver(empty, 16, 0);
    lv_obj_set_style_pad_row(empty, 4, 0);
    lv_obj_set_flex_flow(empty, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    ctx->empty_title = project_label(empty, "等待电脑端连接…", LV_SIZE_CONTENT, 0x3F3126);
    ctx->empty_sub = project_label(empty, "连接 USB 并运行同步助手后自动展示实时消息", LV_SIZE_CONTENT, 0x9C8B7A);

    /* 右下角悬浮回顶 / 未读提示胶囊 */
    lv_obj_t *jbtn = lv_button_create(col);
    ctx->jump_btn = jbtn;
    lv_obj_remove_style_all(jbtn);
    lv_obj_remove_flag(jbtn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(jbtn, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(jbtn, LV_SIZE_CONTENT, 32);
    lv_obj_align(jbtn, LV_ALIGN_BOTTOM_RIGHT, -16, -10);
    lv_obj_set_style_radius(jbtn, 16, 0);
    lv_obj_set_style_pad_hor(jbtn, 13, 0);
    lv_obj_set_style_bg_color(jbtn, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(jbtn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(jbtn, 1, 0);
    lv_obj_set_style_border_color(jbtn, lv_color_hex(0xD5DCF5), 0);
    lv_obj_set_style_shadow_width(jbtn, 12, 0);
    lv_obj_set_style_shadow_ofs_y(jbtn, 3, 0);
    lv_obj_set_style_shadow_opa(jbtn, LV_OPA_20, 0);
    lv_obj_set_style_shadow_color(jbtn, lv_color_hex(0x1E293B), 0);
    lv_obj_set_flex_flow(jbtn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(jbtn, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(jbtn, on_jump_top_click, LV_EVENT_CLICKED, ctx);

    ctx->jump_lbl = project_label(jbtn, "↑ 回到最新", LV_SIZE_CONTENT, 0x4F46E5);

    /* col 自身竖排: hdr + active_list(吸顶) + list 撑满剩余 100% 高度 */
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(list, 1);

    update_empty_state(ctx);
    ESP_LOGI(TAG, "✅ 消息流与标题栏右侧实时进度条已创建");
    return col;
}

static void apply_live_theme(feed_ctx_t *ctx, uint32_t accent_hex)
{
    ctx->live_accent = accent_hex;
    uint32_t border_hex = ctx->theme->stage_border;
    uint32_t bg_hex = ctx->theme->card_bg;
    uint32_t phase_col = ctx->theme->btn_text;
    if (accent_hex == 0xEF4444) {
        border_hex = 0xF5C2C2;
        bg_hex = 0xFFF7F7;
        phase_col = 0x991B1B;
    } else if (accent_hex == 0x10B981) {
        border_hex = 0xB7E4C7;
        bg_hex = 0xF6FEF9;
        phase_col = 0x14532D;
    } else if (accent_hex == 0xD97706) {
        border_hex = 0xECD6B8;
        bg_hex = 0xFFFBF5;
        phase_col = 0x78350F;
    } else {
        if (!accent_hex || accent_hex == 0x2563EB) accent_hex = ctx->theme->accent;
    }
    lv_obj_set_style_bg_color(ctx->live_dot, lv_color_hex(accent_hex), 0);
    lv_obj_set_style_border_color(ctx->live_bar, lv_color_hex(border_hex), 0);
    lv_obj_set_style_bg_color(ctx->live_bar, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_text_color(ctx->live_phase_lbl, lv_color_hex(phase_col), 0);
}

void codex_feed_set_live(lv_obj_t *feed, codex_live_op_t op,
                         const char *tag, const char *text, uint32_t accent_hex)
{
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx || !ctx->live_bar || (ctx->project_tasks && op != CODEX_LIVE_HIDE)) return;

    if (op == CODEX_LIVE_ACTION && (ctx->thinking_active || !ctx->live_status_visible))
        lv_label_set_text(ctx->live_phase_lbl, "正在执行");
    ctx->thinking_active = false;
    if (op == CODEX_LIVE_HIDE) ctx->live_status_visible = false;
    else if (op != CODEX_LIVE_CLEAR_ACTION || (text && text[0])) ctx->live_status_visible = true;
    update_thinking_visibility(ctx);
    if (op != CODEX_LIVE_PHASE) ctx->live_action = op;
    if (op == CODEX_LIVE_HIDE) {
        lv_obj_add_flag(ctx->live_action_box, LV_OBJ_FLAG_HIDDEN);
        sync_live_phase_layout(ctx, false);
        return;
    }
    if (op == CODEX_LIVE_CLEAR_ACTION) {
        lv_obj_add_flag(ctx->live_action_box, LV_OBJ_FLAG_HIDDEN);
        sync_live_phase_layout(ctx, false);
        if (text && text[0]) {
            lv_label_set_text(ctx->live_phase_lbl, text);
            apply_live_theme(ctx, accent_hex);


        }
        return;
    }



    if (op == CODEX_LIVE_PHASE) {
        apply_live_theme(ctx, accent_hex);
        if (text && text[0]) {
            lv_label_set_text(ctx->live_phase_lbl, text);
        }
        return;
    }

    if (op == CODEX_LIVE_ACTION) {
        apply_live_theme(ctx, accent_hex);
        lv_label_set_text(ctx->live_action_tag_lbl, (tag && tag[0]) ? tag : ">_");
        lv_obj_set_style_bg_color(ctx->live_action_badge,
                                  lv_color_hex(ctx->theme->pill_bg), 0);
        lv_obj_set_style_border_color(ctx->live_action_badge,
                                      lv_color_hex(ctx->theme->pill_border), 0);
        lv_obj_set_style_text_color(ctx->live_action_tag_lbl,
                                    lv_color_hex(ctx->theme->pill_text), 0);
        lv_obj_set_style_text_color(ctx->live_action_lbl,
                                    lv_color_hex(ctx->theme->text_primary), 0);
        if (text && text[0]) {
            lv_label_set_text(ctx->live_action_lbl, text);
            lv_obj_remove_flag(ctx->live_action_box, LV_OBJ_FLAG_HIDDEN);
            sync_live_phase_layout(ctx, true);
        }
        return;
    }

    if (op == CODEX_LIVE_RESULT_OK) {
        apply_live_theme(ctx, 0x10B981);
        lv_label_set_text(ctx->live_action_tag_lbl, "✓");
        lv_obj_set_style_bg_color(ctx->live_action_badge, lv_color_hex(0xECFDF5), 0);
        lv_obj_set_style_border_color(ctx->live_action_badge, lv_color_hex(0xA7F3D0), 0);
        lv_obj_set_style_text_color(ctx->live_action_tag_lbl, lv_color_hex(0x059669), 0);
        return;
    }

    if (op == CODEX_LIVE_RESULT_ERR) {
        apply_live_theme(ctx, 0xEF4444);
        lv_label_set_text(ctx->live_action_tag_lbl, "!");
        lv_obj_set_style_bg_color(ctx->live_action_badge, lv_color_hex(0xFEF2F2), 0);
        lv_obj_set_style_border_color(ctx->live_action_badge, lv_color_hex(0xFECACA), 0);
        lv_obj_set_style_text_color(ctx->live_action_tag_lbl, lv_color_hex(0xDC2626), 0);
        lv_obj_set_style_text_color(ctx->live_action_lbl, lv_color_hex(0x991B1B), 0);
        if (text && text[0]) {
            lv_label_set_text(ctx->live_action_lbl, text);
            lv_obj_remove_flag(ctx->live_action_box, LV_OBJ_FLAG_HIDDEN);
            sync_live_phase_layout(ctx, true);
        }
    }
}

static uint32_t running_count(lv_obj_t *list)
{
    uint32_t n = lv_obj_get_child_count(list);
    for (uint32_t i = 0; i < n; ++i) {
        feed_card_t *row = lv_obj_get_user_data(lv_obj_get_child(list, i));
        if (!row || !row->running) return i;
    }
    return n;
}

static void trim_history(lv_obj_t *list, uint32_t active)
{
    feed_ctx_t *ctx = lv_obj_get_user_data(lv_obj_get_parent(list));
    uint32_t limit = (ctx && ctx->project_tasks) ? GEMINI_HISTORY_LIMIT : MAX_CARDS;
    while (lv_obj_get_child_count(list) >= active + limit)
        lv_obj_delete(lv_obj_get_child(list, -1));
}

static void update_project_summary(lv_obj_t *feed)
{
    feed_ctx_t *ctx = feed ? lv_obj_get_user_data(feed) : NULL;
    if (!ctx || !ctx->summary_wrap) return;
    if (!ctx->project_tasks) {
        lv_obj_add_flag(ctx->summary_wrap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ctx->active_list, LV_OBJ_FLAG_HIDDEN);
        update_filter_bar_style(ctx);
        update_thinking_visibility(ctx);
        return;
    }
    const codex_theme_t *theme = feed_theme(ctx);
    uint32_t active_cnt = lv_obj_get_child_count(ctx->active_list);
    uint32_t hist_cnt = lv_obj_get_child_count(ctx->list);
    lv_obj_set_flag(ctx->active_list, LV_OBJ_FLAG_HIDDEN, active_cnt == 0);
    lv_obj_clear_flag(ctx->summary_wrap, LV_OBJ_FLAG_HIDDEN);
    update_filter_bar_style(ctx);
    update_thinking_visibility(ctx);

    unsigned file_cnt = 0;
    unsigned total_plus = 0, total_minus = 0;
    bool has_diff = false;
    for (uint32_t i = 0; i < active_cnt; ++i) {
        feed_card_t *row = lv_obj_get_user_data(lv_obj_get_child(ctx->active_list, i));
        if (!row || !row->detail_rows) continue;
        const char *p = row->detail_rows;
        while (p && *p) {
            const char *nl = strchr(p, '\n');
            if (p[0] == 'F' && p[1] == '\t') {
                ++file_cnt;
                /* F \t key \t name \t count \t plus \t minus \t edits */
                const char *f = p + 2;
                int col = 0;
                while (f && (!nl || f < nl) && col < 3) {
                    const char *tab = strchr(f, '\t');
                    if (!tab || (nl && tab >= nl)) { f = NULL; break; }
                    f = tab + 1;
                    ++col;
                }
                if (f && (!nl || f < nl) && *f != '?') {
                    unsigned plus_v = (unsigned)strtoul(f, NULL, 10);
                    const char *tab = strchr(f, '\t');
                    if (tab && (!nl || tab < nl) && tab[1] != '?') {
                        unsigned minus_v = (unsigned)strtoul(tab + 1, NULL, 10);
                        total_plus += plus_v;
                        total_minus += minus_v;
                        has_diff = true;
                    }
                }
            }
            p = nl ? nl + 1 : NULL;
        }
    }

    lv_obj_set_style_bg_color(ctx->summary_dot,
                              lv_color_hex(active_cnt > 0 ? theme->accent : DIFF_PLUS_HEX), 0);
    char buf[72];
    if (active_cnt > 0 && file_cnt > 0) {
        snprintf(buf, sizeof(buf), "进行中 %u · %u 文件", (unsigned)active_cnt, file_cnt);
    } else if (active_cnt > 0 && hist_cnt > 0) {
        snprintf(buf, sizeof(buf), "进行中 %u · %u 条动态", (unsigned)active_cnt, (unsigned)hist_cnt);
    } else if (active_cnt > 0) {
        snprintf(buf, sizeof(buf), "%u 项任务进行中", (unsigned)active_cnt);
    } else if (hist_cnt > 0) {
        snprintf(buf, sizeof(buf), "已完成 · %u 条记录", (unsigned)hist_cnt);
    } else {
        snprintf(buf, sizeof(buf), "等待任务");
    }
    lv_label_set_text(ctx->summary_lbl, buf);

    if (active_cnt > 0 && has_diff && (total_plus > 0 || total_minus > 0)) {
        lv_label_set_text_fmt(ctx->summary_plus_lbl, "+%u", total_plus);
        lv_label_set_text_fmt(ctx->summary_minus_lbl, "−%u", total_minus);
        lv_obj_clear_flag(ctx->summary_plus_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ctx->summary_minus_lbl, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ctx->summary_plus_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ctx->summary_minus_lbl, LV_OBJ_FLAG_HIDDEN);
    }
}

#include "codex_task_detail.inc"
#include "codex_msg_reader.inc"

static void task_spin(void *obj, int32_t angle)
{
    lv_obj_t *arc = obj;
    lv_arc_set_rotation(arc, angle);
    feed_card_t *row = lv_obj_get_user_data(arc);
    uint32_t seconds = row->elapsed + lv_tick_elaps(row->tick) / 1000;
    if (seconds != row->shown_seconds) {
        row->shown_seconds = seconds;
        if (row->overlay && row->detail_timer)
            lv_label_set_text_fmt(row->detail_timer, "%02u:%02u", (unsigned)(seconds / 60), (unsigned)(seconds % 60));
        lv_label_set_text_fmt(row->time, "%02u:%02u", (unsigned)(seconds / 60), (unsigned)(seconds % 60));
    }
}

static lv_obj_t *project_card(lv_obj_t *list, feed_card_t *row, const codex_theme_t *theme)
{
    lv_obj_t *card = lv_obj_create(list);
    lv_obj_set_user_data(card, row);
    lv_obj_add_event_cb(card, free_card, LV_EVENT_DELETE, NULL);
    lv_obj_remove_style_all(card);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(theme->card_bg), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(theme->card_border), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    return card;
}

/* 解析编辑流水文本 "已编辑  <filename>    +<plus>  −<minus>"，提取文件名与增删行数 */
static bool parse_edit_line(const char *text, char *out_body, size_t body_sz,
                            char *out_file, size_t file_sz,
                            uint32_t *out_plus, uint32_t *out_minus,
                            bool *out_has_diff)
{
    if (out_has_diff) *out_has_diff = false;
    if (out_plus) *out_plus = 0;
    if (out_minus) *out_minus = 0;
    if (out_file && file_sz) out_file[0] = '\0';
    if (!text) {
        if (out_body && body_sz) out_body[0] = '\0';
        return false;
    }

    char *buf = lv_strdup(text);
    if (!buf) {
        snprintf(out_body, body_sz, "%s", text);
        return false;
    }

    char *p = strstr(buf, "   +");
    if (!p) p = strstr(buf, "  +");
    if (p) {
        char *m = strstr(p, "  −");
        size_t m_skip = 2 + strlen("−");
        if (!m) { m = strstr(p, "  -"); m_skip = 3; }
        if (m) {
            char *cut = p;
            while (cut > buf && cut[-1] == ' ') --cut;
            while (*p == ' ') ++p;
            *cut = '\0';
            *m = '\0';
            if (*p == '+') ++p;
            if (out_plus) *out_plus = (uint32_t)strtoul(p, NULL, 10);
            if (out_minus) *out_minus = (uint32_t)strtoul(m + m_skip, NULL, 10);
            if (out_has_diff) *out_has_diff = true;
        }
    }

    snprintf(out_body, body_sz, "%s", buf);
    const char *fname = buf;
    static const char k_prefix[] = "已编辑";
    if (strncmp(fname, k_prefix, sizeof(k_prefix) - 1) == 0) {
        fname += sizeof(k_prefix) - 1;
        while (*fname == ' ' || *fname == '\t') ++fname;
    }
    if (out_file && file_sz) snprintf(out_file, file_sz, "%s", fname);
    lv_free(buf);
    return out_file && out_file[0] != '\0';
}

/* 将当前连续编辑段内同项目、同文件的编辑流水原地合并为 1 行（×N 累计增删行），避免刷屏淹没对话 */
static bool try_merge_edit_row(lv_obj_t *list, uint32_t active, const char *key, const char *project,
                               const char *edit_file, uint32_t plus_v, uint32_t minus_v,
                               bool has_diff, const char *stamp)
{
    if (!project || !project[0] || !edit_file || !edit_file[0]) return false;
    uint32_t n = lv_obj_get_child_count(list);
    for (uint32_t i = active; i < n; ++i) {
        lv_obj_t *card = lv_obj_get_child(list, i);
        feed_card_t *row = lv_obj_get_user_data(card);
        if (!row || !row->is_edit) break; /* 遇到非编辑卡片停止，保留跨轮次时间线 */
        if (row->project_name && row->edit_file &&
            strcmp(row->project_name, project) == 0 &&
            strcmp(row->edit_file, edit_file) == 0) {
            /* 每段保留每一次编辑的 ID，达到上限后另起一行。 */
            if (row->edit_count >= GEMINI_HISTORY_LIMIT) return false;
            void *ids = lv_realloc(row->merged_edit_ids, row->edit_count * sizeof(*row->merged_edit_ids));
            if (!ids) return false;
            row->merged_edit_ids = ids;
            snprintf(row->merged_edit_ids[row->edit_count - 1], sizeof(*row->merged_edit_ids), "%s", key);
            int scroll = lv_obj_get_scroll_y(list);
            lv_obj_t *anchor = (scroll > 2 && i != active) ? lv_obj_get_child(list, active) : NULL;
            lv_area_t previous = {0}, current = {0};
            if (anchor) {
                lv_obj_update_layout(list);
                lv_obj_get_coords(anchor, &previous);
            }

            row->edit_count += 1;
            if (has_diff) {
                row->edit_plus += plus_v;
                row->edit_minus += minus_v;
            }
            if (row->edit_badge && row->edit_badge_lbl) {
                lv_label_set_text_fmt(row->edit_badge_lbl, "×%u", (unsigned)row->edit_count);
                lv_obj_clear_flag(row->edit_badge, LV_OBJ_FLAG_HIDDEN);
            }
            if (has_diff && row->plus_label && row->minus_label) {
                lv_obj_clear_flag(row->plus_label, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(row->minus_label, LV_OBJ_FLAG_HIDDEN);
                lv_label_set_text_fmt(row->plus_label, "+%u", (unsigned)row->edit_plus);
                lv_label_set_text_fmt(row->minus_label, "−%u", (unsigned)row->edit_minus);
            }
            if (stamp && stamp[0] && row->time) {
                lv_label_set_text(row->time, stamp);
            }
            if (i != active) {
                lv_obj_move_to_index(card, active);
                if (anchor) {
                    lv_obj_update_layout(list);
                    lv_obj_get_coords(anchor, &current);
                    lv_obj_scroll_to_y(list, scroll + current.y1 - previous.y1, LV_ANIM_OFF);
                }
            }
            return true;
        }
    }
    return false;
}

static feed_card_t *project_history(lv_obj_t *feed, lv_obj_t *list, const char *key,
                                    const char *project, const char *text,
                                    const char *stamp, uint32_t ink,
                                    bool edit, bool is_done_task)
{
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    const codex_theme_t *theme = feed_theme(ctx);
    uint32_t active = running_count(list);

    char clean_body[160] = {0};
    char edit_file[128] = {0};
    uint32_t plus_v = 0, minus_v = 0;
    bool has_diff = false;
    if (edit) {
        parse_edit_line(text, clean_body, sizeof(clean_body), edit_file, sizeof(edit_file),
                        &plus_v, &minus_v, &has_diff);
        if (try_merge_edit_row(list, active, key, project, edit_file, plus_v, minus_v, has_diff, stamp)) {
            return NULL;
        }
    }

    trim_history(list, active);
    int scroll = lv_obj_get_scroll_y(list);
    lv_obj_t *anchor = scroll > 2 ? lv_obj_get_child(list, active) : NULL;
    lv_area_t previous = {0}, current = {0};
    if (anchor) {
        lv_obj_update_layout(list);
        lv_obj_get_coords(anchor, &previous);
    }

    feed_card_t *row = lv_malloc_zeroed(sizeof(*row));
    if (!row) return NULL;
    row->project_row = true;
    row->kind = is_done_task ? CODEX_FEED_TASK_DONE : CODEX_FEED_AGENT;
    row->is_edit = edit;
    row->is_done_task = is_done_task;
    row->icon_bg = ink;
    row->feed = feed;
    row->project_name = project ? lv_strdup(project) : NULL;
    if (key) snprintf(row->task_id, sizeof(row->task_id), "%s", key);

    lv_obj_t *card = project_card(list, row, theme);
    int32_t lh = lv_font_get_line_height(codex_font_small);
    if (edit) {
        row->edit_file = edit_file[0] ? lv_strdup(edit_file) : NULL;
        row->edit_count = 1;
        row->edit_plus = plus_v;
        row->edit_minus = minus_v;

        /* 编辑历史行：单行 Flex 横排（圆角竖条 + 自适应项目名 + 文件名 + ×N合并徽标 + 绿红增删数 + 时间） */
        lv_obj_set_height(card, 40);
        lv_obj_set_style_radius(card, 10, 0);
        lv_obj_set_style_pad_hor(card, 14, 0);
        lv_obj_set_style_pad_ver(card, 0, 0);
        lv_obj_set_style_pad_column(card, 8, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *bar = lv_obj_create(card);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, 3, 16);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(ink), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);

        row->title = project_label(card, project, LV_SIZE_CONTENT, ink);
        lv_label_set_long_mode(row->title, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_max_width(row->title, 196, 0);

        project_label(card, "·", LV_SIZE_CONTENT, theme->text_faint);

        row->body = project_label(card, clean_body[0] ? clean_body : text, 0, theme->text_primary);
        lv_obj_set_flex_grow(row->body, 1);

        lv_color_t tint = lv_color_mix(lv_color_hex(ink), lv_color_hex(0xFFFFFF), 32);
        row->edit_badge = detail_container(card);
        lv_obj_set_size(row->edit_badge, LV_SIZE_CONTENT, 25);
        lv_obj_set_style_radius(row->edit_badge, 7, 0);
        lv_obj_set_style_pad_hor(row->edit_badge, 7, 0);
        lv_obj_set_style_bg_color(row->edit_badge, tint, 0);
        lv_obj_set_style_bg_opa(row->edit_badge, LV_OPA_COVER, 0);
        lv_obj_set_flex_flow(row->edit_badge, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row->edit_badge, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        row->edit_badge_lbl = project_label(row->edit_badge, "×1", LV_SIZE_CONTENT, ink);
        lv_obj_add_flag(row->edit_badge, LV_OBJ_FLAG_HIDDEN);

        {
            char pbuf[24], mbuf[24];
            snprintf(pbuf, sizeof(pbuf), "+%u", (unsigned)plus_v);
            snprintf(mbuf, sizeof(mbuf), "−%u", (unsigned)minus_v);
            row->plus_label = project_label(card, pbuf, LV_SIZE_CONTENT, DIFF_PLUS_HEX);
            lv_obj_set_style_min_width(row->plus_label, 48, 0);
            lv_obj_set_style_text_align(row->plus_label, LV_TEXT_ALIGN_RIGHT, 0);
            row->minus_label = project_label(card, mbuf, LV_SIZE_CONTENT, DIFF_MINUS_HEX);
            lv_obj_set_style_min_width(row->minus_label, 46, 0);
            lv_obj_set_style_text_align(row->minus_label, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_flag(row->plus_label, LV_OBJ_FLAG_HIDDEN, !has_diff);
            lv_obj_set_flag(row->minus_label, LV_OBJ_FLAG_HIDDEN, !has_diff);
        }

        row->time = project_label(card, stamp ? stamp : "", LV_SIZE_CONTENT, theme->text_faint);
        lv_obj_set_style_min_width(row->time, 56, 0);
        lv_obj_set_style_text_align(row->time, LV_TEXT_ALIGN_RIGHT, 0);
    } else {
        /* 历史消息 / 已完成任务卡：全 Flex 竖排 + 伪富文本分段 + 超过 4 行折叠并支持点击看全文 */
        row->full_body = text ? lv_strdup(text) : NULL;
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(card, 14, 0);
        lv_obj_set_style_pad_ver(card, 9, 0);
        lv_obj_set_style_pad_row(card, 5, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

        lv_obj_t *hdr = lv_obj_create(card);
        lv_obj_remove_style_all(hdr);
        lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(hdr, LV_PCT(100), lh);
        lv_obj_set_style_pad_column(hdr, 8, 0);
        lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *bar = lv_obj_create(hdr);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, 3, 16);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(is_done_task ? DIFF_PLUS_HEX : ink), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);

        if (is_done_task) {
            lv_obj_t *done_chip = detail_container(hdr);
            lv_obj_set_size(done_chip, LV_SIZE_CONTENT, 25);
            lv_obj_set_style_radius(done_chip, 7, 0);
            lv_obj_set_style_pad_hor(done_chip, 7, 0);
            lv_obj_set_style_bg_color(done_chip, lv_color_hex(DONE_BG_HEX), 0);
            lv_obj_set_style_bg_opa(done_chip, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(done_chip, 1, 0);
            lv_obj_set_style_border_color(done_chip, lv_color_hex(DONE_BD_HEX), 0);
            lv_obj_set_flex_flow(done_chip, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(done_chip, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            project_label(done_chip, "✓ 完成", LV_SIZE_CONTENT, DIFF_PLUS_HEX);
        }

        row->title = project_label(hdr, project, 0, ink);
        lv_obj_set_flex_grow(row->title, 1);

        row->time = project_label(hdr, stamp ? stamp : "", LV_SIZE_CONTENT, theme->text_faint);
        lv_obj_set_style_min_width(row->time, 56, 0);
        lv_obj_set_style_text_align(row->time, LV_TEXT_ALIGN_RIGHT, 0);

        row->body_box = detail_container(card);
        lv_obj_set_size(row->body_box, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_left(row->body_box, 11, 0);
        lv_obj_set_style_pad_row(row->body_box, 3, 0);
        lv_obj_set_flex_flow(row->body_box, LV_FLEX_FLOW_COLUMN);

        render_rich_body(row->body_box, text, theme, ink, 3, 66, false, &row->folded);
        if (lv_obj_get_child_count(row->body_box) > 0) {
            row->body = lv_obj_get_child(row->body_box, 0);
        }

        if (row->folded && !is_done_task) {
            add_fold_footer(card, row, theme, ink);
        }
        if (row->full_body && (row->folded || strlen(row->full_body) >= 72 || strchr(row->full_body, '\n'))) {
            lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(card, reader_open, LV_EVENT_CLICKED, row);
        }
    }

    apply_filter_to_card(ctx, card, row);
    lv_obj_move_to_index(card, active);
    if (anchor) {
        lv_obj_update_layout(list);
        lv_obj_get_coords(anchor, &current);
        lv_obj_scroll_to_y(list, scroll + current.y1 - previous.y1, LV_ANIM_OFF);
        if (scroll > 60 && !lv_obj_has_flag(card, LV_OBJ_FLAG_HIDDEN) && !edit) {
            ctx->unread_count += 1;
        }
    } else if (scroll <= 2) {
        lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    }
    update_empty_state(ctx);
    update_jump_btn(ctx);
    return row;
}

static lv_obj_t *find_task_card_in(lv_obj_t *container, const char *key)
{
    if (!container || !key || !*key) return NULL;
    uint32_t n = lv_obj_get_child_count(container);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t *card = lv_obj_get_child(container, i);
        feed_card_t *row = lv_obj_get_user_data(card);
        if (!row) continue;
        if (strcmp(row->task_id, key) == 0) return card;
        for (uint32_t j = 1; j < row->edit_count; ++j)
            if (strcmp(row->merged_edit_ids[j - 1], key) == 0) return card;
    }
    return NULL;
}

void codex_feed_project_task(lv_obj_t *feed, const char *key, codex_task_state_t state,
                             const char *project, const char *text, const char *stamp,
                             uint32_t ink, uint32_t elapsed)
{
    feed_ctx_t *ctx = feed ? lv_obj_get_user_data(feed) : NULL;
    if (!ctx) return;
    const codex_theme_t *theme = feed_theme(ctx);
    lv_obj_t *active_list = ctx->active_list;
    lv_obj_t *list = ctx->list;
    if (!ctx->project_tasks) {
        ctx->project_tasks = true;
        codex_feed_set_live(feed, CODEX_LIVE_HIDE, NULL, NULL, 0);
    }
    if (state == CODEX_TASK_RESET) {
        lv_obj_clean(active_list);
        update_project_summary(feed);
        return;
    }
    if (!key || !*key || (state != CODEX_TASK_REMOVE && (!project || !text))) return;
    if (!ink) ink = theme->accent;

    /* 若正在查看某进行中任务的详情页，完成切换为历史卡时无缝接管 overlay，绝不闪退关闭。 */
    lv_obj_t *saved_overlay = NULL;
    char *saved_detail_rows = NULL;
    char saved_file_key[13] = {0};
    int saved_left_scroll = 0, saved_right_scroll = 0;

    lv_obj_t *existing = find_task_card_in(active_list, key);
    if (!existing) existing = find_task_card_in(list, key);
    if (existing) {
        feed_card_t *row = lv_obj_get_user_data(existing);
        if (!row->running && state != CODEX_TASK_ACTIVE) return;
        if (row->running && state == CODEX_TASK_ACTIVE) {
            lv_label_set_text(row->body, text);
            row->tick = lv_tick_get();
            row->elapsed = elapsed;
            return;
        }
        if (row->running && state == CODEX_TASK_DONE && row->overlay) {
            saved_overlay = row->overlay;
            saved_detail_rows = row->detail_rows;
            snprintf(saved_file_key, sizeof(saved_file_key), "%s", row->file_key);
            if (row->steps_view) saved_left_scroll = lv_obj_get_scroll_y(row->steps_view);
            if (row->files_view) saved_right_scroll = lv_obj_get_scroll_y(row->files_view);
            row->overlay = NULL;
            row->detail_rows = NULL;
            if (ctx->overlay_owner == row) ctx->overlay_owner = NULL;
        }
        lv_obj_delete(existing);
    }
    if (state == CODEX_TASK_REMOVE) {
        update_project_summary(feed);
        return;
    }
    if (state == CODEX_TASK_DONE || state == CODEX_TASK_EDIT) {
        bool is_edit = (state == CODEX_TASK_EDIT);
        feed_card_t *hist_row = project_history(feed, list, key, project, text, stamp, ink,
                                                is_edit, state == CODEX_TASK_DONE);
        if (hist_row && saved_overlay) {
            hist_row->overlay = saved_overlay;
            hist_row->detail_rows = saved_detail_rows;
            snprintf(hist_row->file_key, sizeof(hist_row->file_key), "%s", saved_file_key);
            ctx->overlay_owner = hist_row;
            if (hist_row->detail_rows) {
                detail_render(hist_row, saved_left_scroll, saved_right_scroll);
            }
        } else {
            if (saved_overlay) lv_obj_delete(saved_overlay);
            lv_free(saved_detail_rows);
        }
        update_project_summary(feed);
        ESP_LOGI(TAG, "Gemini task %s id=%s rows=%u", is_edit ? "edit" : "history",
                 key, (unsigned)lv_obj_get_child_count(list));
        return;
    }

    uint32_t active = lv_obj_get_child_count(active_list);
    feed_card_t *row = lv_malloc_zeroed(sizeof(*row));
    if (!row) return;
    row->running = row->project_row = true;
    row->icon_bg = ink;
    row->feed = feed;
    row->project_name = lv_strdup(project);
    if (!row->project_name) {
        lv_free(row);
        return;
    }
    row->tick = lv_tick_get();
    row->elapsed = elapsed;
    row->shown_seconds = UINT32_MAX;
    uint32_t index = active;
    for (uint32_t i = 0; i < active; ++i) {
        feed_card_t *other = lv_obj_get_user_data(lv_obj_get_child(active_list, i));
        if (other && other->project_name && strcmp(other->project_name, project) == 0) index = i + 1;
    }
    snprintf(row->task_id, sizeof(row->task_id), "%s", key);

    /* 进行中活跃任务卡：全 Flex 竖排，贴左对齐、带分段步骤进度条、无详情→有详情零坐标跳变 */
    int32_t lh = lv_font_get_line_height(codex_font_small);
    lv_obj_t *card = project_card(active_list, row, theme);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(card, 14, 0);
    lv_obj_set_style_pad_ver(card, 7, 0);
    lv_obj_set_style_pad_row(card, 4, 0);
    lv_obj_set_style_shadow_width(card, 8, 0);
    lv_obj_set_style_shadow_ofs_y(card, 2, 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_10, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(theme->card_shadow), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *top_row = lv_obj_create(card);
    lv_obj_remove_style_all(top_row);
    lv_obj_remove_flag(top_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(top_row, LV_PCT(100), LV_MAX(lh, 29));
    lv_obj_set_style_pad_column(top_row, 8, 0);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_color_t tint = lv_color_mix(lv_color_hex(ink), lv_color_hex(0xffffff), 30);
    lv_color_t tint_border = lv_color_mix(lv_color_hex(ink), lv_color_hex(0xffffff), 64);
    lv_obj_t *tag = lv_obj_create(top_row);
    lv_obj_remove_style_all(tag);
    lv_obj_remove_flag(tag, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(tag, LV_SIZE_CONTENT, 28);
    lv_obj_set_style_pad_hor(tag, 10, 0);
    lv_obj_set_style_radius(tag, 7, 0);
    lv_obj_set_style_bg_color(tag, tint, 0);
    lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tag, 1, 0);
    lv_obj_set_style_border_color(tag, tint_border, 0);
    lv_obj_set_flex_flow(tag, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tag, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    row->title = project_label(tag, project, LV_SIZE_CONTENT, ink);
    lv_label_set_long_mode(row->title, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_max_width(row->title, 196, 0);

    lv_obj_t *arc = lv_arc_create(top_row);
    row->arc = arc;
    lv_obj_remove_style_all(arc);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(arc, row);
    lv_obj_set_size(arc, 18, 18);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 0, 105);
    lv_obj_set_style_arc_color(arc, tint_border, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 2, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(ink), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);

    row->stage_label = project_label(top_row, "", LV_SIZE_CONTENT, ink);
    lv_obj_add_flag(row->stage_label, LV_OBJ_FLAG_HIDDEN);

    row->step_track = lv_obj_create(top_row);
    lv_obj_remove_style_all(row->step_track);
    lv_obj_set_size(row->step_track, 112, 10);
    lv_obj_set_style_text_color(row->step_track, lv_color_hex(ink), LV_PART_MAIN);
    lv_obj_remove_flag(row->step_track, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(row->step_track, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(row->step_track, draw_step_track, LV_EVENT_DRAW_MAIN_END, row);

    lv_obj_t *spacer = lv_obj_create(top_row);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, 0, 1);
    lv_obj_set_flex_grow(spacer, 1);

    row->time = project_label(top_row, "", LV_SIZE_CONTENT, theme->text_muted);
    lv_obj_set_style_min_width(row->time, 58, 0);
    lv_obj_set_style_text_align(row->time, LV_TEXT_ALIGN_RIGHT, 0);

    row->body = project_label(card, text, LV_PCT(100), theme->text_strong);

    lv_anim_t spin;
    lv_anim_init(&spin);
    lv_anim_set_var(&spin, arc);
    lv_anim_set_exec_cb(&spin, task_spin);
    lv_anim_set_values(&spin, 0, 359);
    lv_anim_set_duration(&spin, 1150);
    lv_anim_set_repeat_count(&spin, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&spin);
    lv_obj_move_to_index(card, index);
    update_project_summary(feed);
    ESP_LOGI(TAG, "Gemini task active id=%s index=%u", key, (unsigned)index);
}

void codex_feed_add_project(lv_obj_t *feed, codex_feed_kind_t kind,
                            const char *title, const char *body,
                            const char *time_text, const char *icon_text,
                            uint32_t icon_bg)
{
    if (!feed) return;
    if ((unsigned)kind > CODEX_FEED_PROGRESS) kind = CODEX_FEED_AGENT;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    lv_obj_t *list = ctx ? ctx->list : NULL;
    if (!list) return;
    const codex_theme_t *theme = feed_theme(ctx);
    const kind_style_t *st = &k_styles[kind];
    bool custom_icon = icon_text && icon_text[0];
    bool line_icon = !custom_icon && kind <= CODEX_FEED_TOOL;
    bool gemini_reply = kind == CODEX_FEED_AGENT && ctx->theme == &codex_theme_gemini;
    const char *default_title = gemini_reply ? "Gemini" : st->title;
    const char *shown_icon = custom_icon ? icon_text : gemini_reply ? "G" : st->icon;
    char ts[8];
    const char *shown_time = time_text;
    if (!shown_time || !shown_time[0]) {
        fmt_uptime(ts, sizeof(ts));
        shown_time = ts;
    }

    if (kind == CODEX_FEED_PROGRESS) {
        if (!body || !body[0]) return;
        feed_card_t *row = current_progress(list);
        if (row) {
            lv_label_set_text(row->body, body);
            lv_label_set_text(row->time, shown_time);
            update_step_track(row, body);
            ESP_LOGI(TAG, "Gemini progress updated in place, bytes=%u", (unsigned)strlen(body));
            return;
        }
    }

    /* Gemini 项目模式下的 AI 回复走统一项目历史卡（带伪富文本 + 折叠阅读） */
    if (gemini_reply && ctx->project_tasks && title && body) {
        project_history(feed, list, NULL, title, body, shown_time,
                        icon_bg ? icon_bg : theme->accent, false, false);
        update_project_summary(feed);
        return;
    }
    if (kind == CODEX_FEED_USER) {
        codex_feed_mark_new_turn(feed);
    }

    uint32_t active = running_count(list);
    trim_history(list, active);

    int scroll = lv_obj_get_scroll_y(list);
    lv_obj_t *anchor = scroll > 2 ? lv_obj_get_child(list, active) : NULL;
    lv_area_t previous = {0}, current = {0};
    if (anchor) {
        lv_obj_update_layout(list);
        lv_obj_get_coords(anchor, &previous);
    }

    feed_card_t *row = lv_malloc_zeroed(sizeof(*row));
    if (!row) return;
    row->kind = kind;
    row->feed = feed;
    row->current_progress = (kind == CODEX_FEED_PROGRESS);
    row->icon_bg = icon_bg;
    row->line_icon = line_icon;
    row->full_body = body ? lv_strdup(body) : NULL;

    bool is_user = (kind == CODEX_FEED_USER);
    uint32_t accent = icon_bg ? icon_bg : theme->accent;
    int32_t lh = lv_font_get_line_height(codex_font_small);
    lv_obj_t *card = lv_obj_create(list);
    lv_obj_set_user_data(card, row);
    lv_obj_add_event_cb(card, free_card, LV_EVENT_DELETE, NULL);

    if (is_user) {
        /* 用户提问气泡：右侧轻偏移淡主题色气泡，与左侧 AI 白卡形成一眼可辨的对话节奏 */
        lv_obj_remove_style_all(card);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_left(card, 72, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_END,
                              LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

        /* 按正文长度动态估算精致气泡宽度（220..736px），避免 LV_SIZE_CONTENT 内套 LV_PCT(100) 测量失真 */
        size_t max_u = 0;
        if (body && body[0]) {
            const char *p = body;
            while (*p) {
                const char *nl = strchr(p, '\n');
                size_t l = nl ? (size_t)(nl - p) : strlen(p);
                size_t u = rich_line_halfwidth_units(p, l);
                if (u > max_u) max_u = u;
                p = nl ? nl + 1 : p + l;
            }
        }
        int32_t bubble_w = (int32_t)(max_u * 10 + 42);
        if (bubble_w < 220) bubble_w = 220;
        if (bubble_w > 736) bubble_w = 736;

        lv_obj_t *bubble = lv_obj_create(card);
        row->bubble_card = bubble;
        lv_obj_remove_style_all(bubble);
        lv_obj_remove_flag(bubble, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(bubble, bubble_w, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(bubble, 14, 0);
        lv_obj_set_style_bg_opa(bubble, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(bubble, 1, 0);
        lv_obj_set_style_shadow_width(bubble, 4, 0);
        lv_obj_set_style_shadow_ofs_y(bubble, 1, 0);
        lv_obj_set_style_shadow_opa(bubble, LV_OPA_10, 0);
        lv_obj_set_style_pad_hor(bubble, 13, 0);
        lv_obj_set_style_pad_ver(bubble, 7, 0);
        lv_obj_set_style_pad_row(bubble, 4, 0);
        lv_obj_set_flex_flow(bubble, LV_FLEX_FLOW_COLUMN);

        lv_obj_t *meta = detail_container(bubble);
        lv_obj_set_size(meta, LV_PCT(100), LV_MAX(lh, 22));
        lv_obj_set_style_pad_column(meta, 6, 0);
        lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(meta, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *icon = lv_obj_create(meta);
        row->icon = icon;
        lv_obj_remove_style_all(icon);
        lv_obj_remove_flag(icon, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(icon, 20, 20);
        lv_obj_set_style_radius(icon, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(icon, draw_feed_icon, LV_EVENT_DRAW_MAIN_END, (void *)(uintptr_t)CODEX_FEED_USER);

        row->title = project_label(meta, title && title[0] ? title : "你", 0, accent);
        lv_obj_set_flex_grow(row->title, 1);

        row->time = project_label(meta, shown_time, LV_SIZE_CONTENT, theme->text_faint);
        lv_obj_set_style_min_width(row->time, 52, 0);
        lv_obj_set_style_text_align(row->time, LV_TEXT_ALIGN_RIGHT, 0);

        if (body && body[0]) {
            row->body_box = detail_container(bubble);
            lv_obj_set_size(row->body_box, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_style_pad_row(row->body_box, 2, 0);
            lv_obj_set_flex_flow(row->body_box, LV_FLEX_FLOW_COLUMN);
            size_t u_per_line = (size_t)((bubble_w - 28) / 10);
            render_rich_body(row->body_box, body, theme, accent, 3, u_per_line, true, &row->folded);
            if (lv_obj_get_child_count(row->body_box) > 0) {
                row->body = lv_obj_get_child(row->body_box, 0);
            }
            if (row->folded) {
                add_fold_footer(bubble, row, theme, accent);
            }
            if (row->folded || strlen(body) >= 72) {
                lv_obj_add_flag(bubble, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(bubble, reader_open, LV_EVENT_CLICKED, row);
            }
        }
    } else {
        /* 紧凑顶行 + 全宽正文卡片：把 24x24 精致小徽标放进标题行，正文吃满 100% 宽度，立省 ~18% 高度 */
        lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_radius(card, 13, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_shadow_width(card, 8, 0);
        lv_obj_set_style_shadow_ofs_y(card, 2, 0);
        lv_obj_set_style_shadow_opa(card, LV_OPA_10, 0);
        lv_obj_set_style_pad_hor(card, 14, 0);
        lv_obj_set_style_pad_ver(card, ctx->workbuddy ? 8 : 10, 0);
        lv_obj_set_style_pad_row(card, 5, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *meta_row = detail_container(card);
        lv_obj_set_size(meta_row, LV_PCT(100), LV_MAX(lh, 24));
        lv_obj_set_style_pad_column(meta_row, 8, 0);
        lv_obj_set_flex_flow(meta_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(meta_row, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *icon = lv_obj_create(meta_row);
        row->icon = icon;
        lv_obj_set_size(icon, 24, 24);
        lv_obj_set_style_radius(icon, 7, 0);
        lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(icon, 0, 0);
        lv_obj_set_style_pad_all(icon, 0, 0);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        if (line_icon) {
            lv_obj_add_event_cb(icon, draw_feed_icon, LV_EVENT_DRAW_MAIN_END, (void *)(uintptr_t)kind);
        } else {
            lv_obj_t *icon_lbl = lv_label_create(icon);
            lv_label_set_text(icon_lbl, shown_icon);
            lv_obj_set_style_text_color(icon_lbl, lv_color_hex(0xFFFFFF), 0);
            lv_obj_center(icon_lbl);
        }

        lv_obj_t *t = lv_label_create(meta_row);
        lv_obj_set_width(t, 0);
        lv_obj_set_height(t, lh);
        lv_obj_set_flex_grow(t, 1);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_label_set_text(t, title && title[0] ? title : default_title);
        row->title = t;

        if (kind == CODEX_FEED_PROGRESS) {
            row->step_track = lv_obj_create(meta_row);
            lv_obj_remove_style_all(row->step_track);
            lv_obj_set_size(row->step_track, 162, 10);
            lv_obj_remove_flag(row->step_track, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_flag(row->step_track, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(row->step_track, draw_step_track, LV_EVENT_DRAW_MAIN_END, row);
            update_step_track(row, body);
        }

        lv_obj_t *time_lbl = lv_label_create(meta_row);
        lv_obj_set_size(time_lbl, 60, lh);
        lv_label_set_long_mode(time_lbl, LV_LABEL_LONG_CLIP);
        lv_label_set_text(time_lbl, shown_time);
        lv_obj_set_style_text_align(time_lbl, LV_TEXT_ALIGN_RIGHT, 0);
        row->time = time_lbl;

        if (body && body[0]) {
            if (kind == CODEX_FEED_PROGRESS) {
                /* 进度卡片保持单 label 以便原位刷新 */
                lv_obj_t *b = lv_label_create(card);
                lv_obj_set_style_text_font(b, codex_font_small, 0);
                lv_obj_set_width(b, LV_PCT(100));
                lv_label_set_long_mode(b, LV_LABEL_LONG_WRAP);
                lv_label_set_text(b, body);
                lv_obj_set_style_text_line_space(b, 4, 0);
                row->body = b;
            } else {
                row->body_box = detail_container(card);
                lv_obj_set_size(row->body_box, LV_PCT(100), LV_SIZE_CONTENT);
                lv_obj_set_style_pad_row(row->body_box, 3, 0);
                lv_obj_set_flex_flow(row->body_box, LV_FLEX_FLOW_COLUMN);
                render_rich_body(row->body_box, body, theme, accent, 3, 66, false, &row->folded);
                if (lv_obj_get_child_count(row->body_box) > 0) {
                    row->body = lv_obj_get_child(row->body_box, 0);
                }
                if (row->folded) {
                    add_fold_footer(card, row, theme, accent);
                }
                if (row->folded || strlen(body) >= 72 || strchr(body, '\n')) {
                    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_add_event_cb(card, reader_open, LV_EVENT_CLICKED, row);
                }
            }
        }
    }

    apply_card_theme(card, theme, ctx->workbuddy);
    apply_filter_to_card(ctx, card, row);

    /* 新卡片插到顶部，同时在用户翻看旧消息时稳住滚动视口并累加未读计数 */
    lv_obj_move_to_index(card, active);
    if (anchor) {
        lv_obj_update_layout(list);
        lv_obj_get_coords(anchor, &current);
        lv_obj_scroll_to_y(list, scroll + current.y1 - previous.y1, LV_ANIM_OFF);
        if (scroll > 60 && !lv_obj_has_flag(card, LV_OBJ_FLAG_HIDDEN)) {
            ctx->unread_count += 1;
        }
    } else if (scroll <= 2) {
        lv_obj_update_layout(list);
        lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    }

    if (ctx->project_tasks) update_project_summary(feed);
    update_empty_state(ctx);
    update_jump_btn(ctx);

    lv_area_t viewport, card_area;
    lv_obj_get_content_coords(list, &viewport);
    lv_obj_get_coords(card, &card_area);
    ESP_LOGI(TAG, "✅ 消息卡片已添加 kind=%d count=%" PRIu32
             " first_offset=%" PRId32 " time=%s icon=%s color=0x%06" PRIX32 " title=%s",
             (int)kind, (uint32_t)lv_obj_get_child_count(list),
             card_area.y1 - viewport.y1,
             shown_time, shown_icon,
             row->icon ? (lv_color_to_u32(lv_obj_get_style_bg_color(row->icon, 0)) & 0xFFFFFF) : 0,
             title && title[0] ? title : default_title);
}

void codex_feed_add_with_time(lv_obj_t *feed, codex_feed_kind_t kind,
                              const char *title, const char *body,
                              const char *time_text)
{
    codex_feed_add_project(feed, kind, title, body, time_text, NULL, 0);
}

void codex_feed_add(lv_obj_t *feed, codex_feed_kind_t kind,
                    const char *title, const char *body)
{
    codex_feed_add_with_time(feed, kind, title, body, NULL);
}

void codex_feed_clear(lv_obj_t *feed)
{
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx || !ctx->list) return;
    close_all_overlays(ctx);
    ctx->project_tasks = false;
    ctx->filter = CODEX_FILTER_ALL;
    ctx->unread_count = 0;
    ctx->thinking_active = false;
    if (ctx->active_list) {
        lv_obj_clean(ctx->active_list);
        lv_obj_add_flag(ctx->active_list, LV_OBJ_FLAG_HIDDEN);
    }
    if (ctx->summary_wrap) {
        lv_obj_add_flag(ctx->summary_wrap, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_clean(ctx->list);
    codex_feed_set_live(feed, CODEX_LIVE_HIDE, NULL, NULL, 0);
    update_filter_bar_style(ctx);
    update_thinking_visibility(ctx);
    update_jump_btn(ctx);
    update_empty_state(ctx);
}

void codex_feed_mark_new_turn(lv_obj_t *feed)
{
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx || !ctx->list) return;
    feed_card_t *row = current_progress(ctx->list);
    if (!row) return;
    row->current_progress = false;
    if (row->steps_active) {
        lv_anim_delete(row->step_track, pulse_step_dot);
        pulse_step_dot(row->step_track, LV_OPA_COVER);
    }
}

void codex_feed_set_online(lv_obj_t *feed, bool online)
{
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx) return;
    ctx->host_online = online;
    if (!online) {
        ctx->thinking_active = false;
        codex_feed_set_live(feed, CODEX_LIVE_HIDE, NULL, NULL, 0);
    }
    update_thinking_visibility(ctx);
}

void codex_feed_set_thinking(lv_obj_t *feed, bool active, const char *hint)
{
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx || !ctx->live_bar) return;
    ctx->thinking_active = active && ctx->host_online;
    if (ctx->thinking_active) {
        ctx->live_status_visible = false;
        lv_obj_add_flag(ctx->live_action_box, LV_OBJ_FLAG_HIDDEN);
        sync_live_phase_layout(ctx, false);
        apply_live_theme(ctx, feed_theme(ctx)->accent);
        lv_label_set_text(ctx->live_phase_lbl, (hint && hint[0]) ? hint : "正在思考");
    }
    update_thinking_visibility(ctx);
}

void codex_feed_set_theme(lv_obj_t *feed, const codex_theme_t *theme, bool workbuddy)
{
    if (!feed || !theme) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx) return;
    ctx->theme = theme;
    ctx->workbuddy = workbuddy;
    if (workbuddy) {
        lv_obj_set_style_pad_all(ctx->list, 0, 0);
    } else {
        lv_obj_set_style_pad_left(ctx->list, 2, 0);
        lv_obj_set_style_pad_ver(ctx->list, 2, 0);
        lv_obj_set_style_pad_right(ctx->list, 10, 0);
    }
    style_slim_scrollbar(ctx->list, theme);
    style_slim_scrollbar(ctx->active_list, theme);
    lv_obj_set_style_pad_row(ctx->list, workbuddy ? 10 : 8, 0);
    lv_obj_set_style_pad_row(feed, workbuddy ? 5 : 6, 0);
    if (ctx->summary_pill) {
        lv_obj_set_style_bg_color(ctx->summary_pill, lv_color_hex(theme->card_bg), 0);
        lv_obj_set_style_border_color(ctx->summary_pill, lv_color_hex(theme->card_border), 0);
    }
    if (ctx->summary_lbl) {
        lv_obj_set_style_text_color(ctx->summary_lbl, lv_color_hex(theme->text_sub), 0);
    }
    for (int i = 0; i < 3; ++i)
        lv_obj_set_style_bg_color(ctx->thinking_dots[i], lv_color_hex(theme->accent), 0);
    if (ctx->title_lbl)
        lv_label_set_text_static(ctx->title_lbl, workbuddy ? "消息列表" : "消息中心");
    for (uint32_t i = 0; i < lv_obj_get_child_count(ctx->list); ++i)
        apply_card_theme(lv_obj_get_child(ctx->list, i), theme, workbuddy);
    if (ctx->accent_bar) {
        lv_obj_set_style_bg_color(ctx->accent_bar, lv_color_hex(theme->accent), 0);
    }
    if (ctx->title_lbl) {
        lv_obj_set_style_text_color(ctx->title_lbl, lv_color_hex(theme->text_strong), 0);
    }
    update_filter_bar_style(ctx);
    update_empty_state(ctx);
    update_jump_btn(ctx);

    if (ctx->live_bar) apply_live_theme(ctx, ctx->live_accent);
    if (ctx->live_sep) {
        lv_obj_set_style_bg_color(ctx->live_sep, lv_color_hex(theme->sep_col), 0);
    }
    if (ctx->live_action == CODEX_LIVE_RESULT_OK || ctx->live_action == CODEX_LIVE_RESULT_ERR) return;
    if (ctx->live_action_badge) {
        lv_obj_set_style_bg_color(ctx->live_action_badge, lv_color_hex(theme->pill_bg), 0);
        lv_obj_set_style_border_color(ctx->live_action_badge, lv_color_hex(theme->pill_border), 0);
    }
    if (ctx->live_action_tag_lbl) {
        lv_obj_set_style_text_color(ctx->live_action_tag_lbl, lv_color_hex(theme->pill_text), 0);
    }
    if (ctx->live_action_lbl) {
        lv_obj_set_style_text_color(ctx->live_action_lbl, lv_color_hex(theme->text_primary), 0);
    }
}
