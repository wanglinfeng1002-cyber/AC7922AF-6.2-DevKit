/* SPDX-License-Identifier: Apache-2.0 */

#include "codex_feed.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "codex_feed";

#define MAX_CARDS 12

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
    [CODEX_FEED_FAILED]     = {"出错",    "!",  0xEF4444, 0xDC2626},
};

typedef struct {
    lv_obj_t *list;
    lv_obj_t *accent_bar;
    lv_obj_t *title_lbl;
    lv_obj_t *live_bar;
    lv_obj_t *live_dot;
    lv_obj_t *live_phase_lbl;
    lv_obj_t *live_action_box;
    lv_obj_t *live_sep;
    lv_obj_t *live_action_badge;
    lv_obj_t *live_action_tag_lbl;
    lv_obj_t *live_action_lbl;
    bool gemini_theme;
} feed_ctx_t;

static void on_feed_delete(lv_event_t *e) {
    lv_obj_t *col = lv_event_get_target_obj(e);
    feed_ctx_t *ctx = lv_obj_get_user_data(col);
    if (ctx) {
        lv_free(ctx);
        lv_obj_set_user_data(col, NULL);
    }
}

/* 兜底时间戳: PC 端未传 time 字段时显示设备运行时长 HH:MM, 超 99h 显示 "99h+" 提示不再可靠. */
static void fmt_uptime(char *out, size_t n) {
    int64_t us = esp_timer_get_time();
    unsigned sec = (unsigned)(us / 1000000);
    unsigned hh = sec / 3600;
    if (hh > 99u) {
        snprintf(out, n, "99h+");
        return;
    }
    snprintf(out, n, "%02u:%02u", hh, (sec / 60) % 60u);
}

static void sync_live_phase_layout(feed_ctx_t *ctx, bool action_visible) {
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
                           lv_point_precise_t start, lv_point_precise_t end) {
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
                              lv_color_t bg) {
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

static void draw_feed_icon(lv_event_t *e) {
    lv_obj_t *icon = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    codex_feed_kind_t kind = (codex_feed_kind_t)(uintptr_t)lv_event_get_user_data(e);
    lv_color_t color = lv_obj_get_style_text_color(icon, LV_PART_MAIN);
    lv_color_t bg = lv_obj_get_style_bg_color(icon, LV_PART_MAIN);
    lv_area_t tile;
    lv_obj_get_coords(icon, &tile);
    int32_t x = tile.x1 + (lv_area_get_width(&tile) - 22) / 2;
    int32_t y = tile.y1 + (lv_area_get_height(&tile) - 22) / 2;

    switch (kind) {
    case CODEX_FEED_TOOL: {
        lv_area_t lens = {x + 2, y + 2, x + 15, y + 15};
        draw_icon_outline(layer, &lens, LV_RADIUS_CIRCLE, color, LV_OPA_TRANSP, bg);
        draw_icon_line(layer, color, (lv_point_precise_t){x + 13, y + 13},
                       (lv_point_precise_t){x + 20, y + 20});
        break;
    }
    case CODEX_FEED_AGENT: {
        lv_area_t rear = {x + 1, y + 2, x + 13, y + 12};
        lv_area_t front = {x + 8, y + 8, x + 20, y + 17};
        draw_icon_outline(layer, &rear, 3, color, LV_OPA_COVER, bg);
        draw_icon_line(layer, color, (lv_point_precise_t){x + 5, y + 10},
                       (lv_point_precise_t){x + 3, y + 15});
        draw_icon_outline(layer, &front, 3, color, LV_OPA_COVER, bg);
        draw_icon_line(layer, color, (lv_point_precise_t){x + 16, y + 16},
                       (lv_point_precise_t){x + 18, y + 20});
        break;
    }
    case CODEX_FEED_USER: {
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
        break;
    }
    default:
        break;
    }
}

lv_obj_t *codex_feed_create(lv_obj_t *parent) {
    feed_ctx_t *ctx = lv_malloc_zeroed(sizeof(*ctx));
    if (!ctx) return NULL;

    lv_obj_t *col = lv_obj_create(parent);
    lv_obj_set_user_data(col, ctx);
    lv_obj_add_event_cb(col, on_feed_delete, LV_EVENT_DELETE, NULL);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(col, 0, 0);
    lv_obj_set_style_pad_all(col, 0, 0);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    int32_t line_height = lv_font_get_line_height(lv_obj_get_style_text_font(col, 0));

    /* 顶部标题栏：暖琥珀小竖条 + 消息中心 + 右侧同行暖象牙实时进度胶囊 */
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

    /* 右侧同行实时执行进度胶囊：内高 32px >= 29px 字体行高，绝不裁底且与标题严格共中线 */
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

    ctx->live_phase_lbl = lv_label_create(live);
    lv_obj_set_height(ctx->live_phase_lbl, line_height);
    lv_label_set_long_mode(ctx->live_phase_lbl, LV_LABEL_LONG_DOT);
    lv_label_set_text(ctx->live_phase_lbl, "正在思考");
    lv_obj_set_style_text_color(ctx->live_phase_lbl, lv_color_hex(0x5C4B3E), 0);
    sync_live_phase_layout(ctx, false);

    /* 同行后半段：竖分割线 + 暖沙 [>_] 徽章 + 实际执行的命令/编辑的文件 */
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

    /* 列表区 (可滚动) */
    lv_obj_t *list = lv_obj_create(col);
    ctx->list = list;
    lv_obj_set_size(list, LV_PCT(100), 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_style_pad_all(list, 2, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);

    /* col 自身竖排: hdr(含右侧实时进度条) + list 撑满剩余 100% 高度 */
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(list, 1);

    ESP_LOGI(TAG, "✅ 消息流与标题栏右侧实时进度条已创建");
    return col;
}

static void apply_live_theme(feed_ctx_t *ctx, uint32_t accent_hex) {
    uint32_t border_hex = ctx->gemini_theme ? 0xCED7F5 : 0xE6D7C5;
    uint32_t bg_hex = ctx->gemini_theme ? 0xF6F8FF : 0xFFFDF9;
    uint32_t phase_col = ctx->gemini_theme ? 0x43489B : 0x5C4B3E;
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
        accent_hex = accent_hex ? accent_hex : (ctx->gemini_theme ? 0x4F46E5 : 0x2563EB);
    }
    lv_obj_set_style_bg_color(ctx->live_dot, lv_color_hex(accent_hex), 0);
    lv_obj_set_style_border_color(ctx->live_bar, lv_color_hex(border_hex), 0);
    lv_obj_set_style_bg_color(ctx->live_bar, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_text_color(ctx->live_phase_lbl, lv_color_hex(phase_col), 0);
}

void codex_feed_set_live(lv_obj_t *feed, codex_live_op_t op,
                         const char *tag, const char *text, uint32_t accent_hex) {
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx || !ctx->live_bar) return;

    if (op == CODEX_LIVE_HIDE) {
        lv_obj_add_flag(ctx->live_bar, LV_OBJ_FLAG_HIDDEN);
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
            lv_obj_remove_flag(ctx->live_bar, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    lv_obj_remove_flag(ctx->live_bar, LV_OBJ_FLAG_HIDDEN);

    if (op == CODEX_LIVE_PHASE) {
        apply_live_theme(ctx, accent_hex);
        if (text && text[0]) {
            lv_label_set_text(ctx->live_phase_lbl, text);
        }
        return;
    }

    if (op == CODEX_LIVE_ACTION) {
        apply_live_theme(ctx, accent_hex ? accent_hex : (ctx->gemini_theme ? 0x4F46E5 : 0x2563EB));
        lv_label_set_text(ctx->live_action_tag_lbl, (tag && tag[0]) ? tag : ">_");
        lv_obj_set_style_bg_color(ctx->live_action_badge,
                                  lv_color_hex(ctx->gemini_theme ? 0xEAEFFF : 0xF4ECE1), 0);
        lv_obj_set_style_border_color(ctx->live_action_badge,
                                      lv_color_hex(ctx->gemini_theme ? 0xC7D0F0 : 0xDFD0BC), 0);
        lv_obj_set_style_text_color(ctx->live_action_tag_lbl,
                                    lv_color_hex(ctx->gemini_theme ? 0x383E80 : 0x4A3728), 0);
        lv_obj_set_style_text_color(ctx->live_action_lbl,
                                    lv_color_hex(ctx->gemini_theme ? 0x1E224A : 0x2B2118), 0);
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

void codex_feed_add_project(lv_obj_t *feed, codex_feed_kind_t kind,
                            const char *title, const char *body,
                            const char *time_text, const char *icon_text,
                            uint32_t icon_bg) {
    if (!feed) return;
    if ((unsigned)kind > CODEX_FEED_FAILED) kind = CODEX_FEED_AGENT;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    lv_obj_t *list = ctx ? ctx->list : NULL;
    if (!list) return;
    const kind_style_t *st = &k_styles[kind];
    bool gemini = ctx->gemini_theme;
    bool custom_icon = icon_text && icon_text[0];
    bool line_icon = !custom_icon && kind <= CODEX_FEED_TOOL;
    const char *default_title = st->title;
    const char *default_icon = st->icon;
    uint32_t default_icon_bg = st->icon_bg;
    uint32_t default_title_color = st->title_color;
    if (gemini) {
        if (kind == CODEX_FEED_USER) {
            default_icon_bg = 0x4F46E5;
            default_title_color = 0x383E80;
        } else if (kind == CODEX_FEED_AGENT) {
            default_title = "Gemini";
            default_icon = "G";
            default_icon_bg = 0x43489B;
            default_title_color = 0x222652;
        } else if (kind == CODEX_FEED_TOOL) {
            default_icon_bg = 0x5B63A8;
            default_title_color = 0x43489B;
        }
    }
    const char *shown_icon = custom_icon ? icon_text : default_icon;
    uint32_t shown_icon_bg = icon_bg ? icon_bg : default_icon_bg;
    uint32_t shown_title_color = icon_bg ? icon_bg : default_title_color;
    char ts[8];
    const char *shown_time = time_text;
    if (!shown_time || !shown_time[0]) {
        fmt_uptime(ts, sizeof(ts));
        shown_time = ts;
    }

    /* 超过上限就先删最老 */
    while (lv_obj_get_child_count(list) >= MAX_CARDS) {
        lv_obj_delete(lv_obj_get_child(list, (int32_t)lv_obj_get_child_count(list) - 1));
    }

    lv_obj_t *card = lv_obj_create(list);
    bool is_user = (kind == CODEX_FEED_USER);
    uint32_t card_bg = gemini ? (is_user ? 0xECEFFF : 0xF9FAFF)
                              : (is_user ? 0xF5EDE2 : 0xFFFDF9);
    uint32_t card_border = gemini ? (is_user ? 0xCED7F5 : 0xD8DFF5)
                                  : (is_user ? 0xE6D7C5 : 0xEAE0D3);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(card_bg), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(card_border), 0);
    lv_obj_set_style_shadow_width(card, is_user ? 4 : 8, 0);
    lv_obj_set_style_shadow_ofs_y(card, 2, 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_10, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(gemini ? 0x5B63A8 : 0x8C735B), 0);
    lv_obj_set_style_pad_hor(card, 14, 0);
    lv_obj_set_style_pad_ver(card, is_user ? 9 : 11, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(card, 10, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    /* 内置消息类型保留精致线描图标，按平台底色区分；项目自带徽标走文本路径。 */
    lv_obj_t *icon = lv_obj_create(card);
    lv_obj_set_size(icon, 32, 32);
    lv_obj_set_style_radius(icon, is_user ? 16 : 9, 0);
    lv_obj_set_style_bg_color(icon,
                              lv_color_hex(line_icon && !icon_bg
                                           ? (gemini ? 0xE3E8FF : 0xEDE2D4)
                                           : shown_icon_bg), 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(icon, 0, 0);
    lv_obj_set_style_pad_all(icon, 0, 0);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_SCROLLABLE);
    if (line_icon) {
        uint32_t user_ink = gemini ? 0x4F46E5 : 0x8C5A2B;
        lv_obj_set_style_text_color(icon, lv_color_hex(icon_bg ? 0xFFFFFF : (is_user ? user_ink : shown_title_color)), 0);
        lv_obj_add_event_cb(icon, draw_feed_icon, LV_EVENT_DRAW_MAIN_END, (void *)(uintptr_t)kind);
    } else {
        lv_obj_t *icon_lbl = lv_label_create(icon);
        lv_label_set_text(icon_lbl, shown_icon);
        lv_obj_set_style_text_color(icon_lbl, lv_color_hex(0xFFFFFF), 0);
        lv_obj_center(icon_lbl);
    }

    /* 中间文本列 (撑满剩余宽度) */
    lv_obj_t *text_col = lv_obj_create(card);
    lv_obj_set_style_bg_opa(text_col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(text_col, 0, 0);
    lv_obj_set_style_pad_all(text_col, 0, 0);
    lv_obj_set_height(text_col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(text_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text_col, 2, 0);
    lv_obj_set_flex_grow(text_col, 1);
    lv_obj_clear_flag(text_col, LV_OBJ_FLAG_SCROLLABLE);

    /* 首行: 高度对齐左侧 32×32 图标，项目名与时间戳与图标严格共中线 */
    lv_obj_t *meta_row = lv_obj_create(text_col);
    int32_t line_height = lv_font_get_line_height(lv_obj_get_style_text_font(meta_row, 0));
    lv_obj_set_width(meta_row, LV_PCT(100));
    lv_obj_set_height(meta_row, LV_MAX(line_height, 32));
    lv_obj_set_style_bg_opa(meta_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(meta_row, 0, 0);
    lv_obj_set_style_pad_all(meta_row, 0, 0);
    lv_obj_set_style_pad_column(meta_row, 10, 0);
    lv_obj_set_flex_flow(meta_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(meta_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(meta_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(meta_row);
    lv_obj_set_width(t, 0);
    lv_obj_set_height(t, line_height);
    lv_obj_set_flex_grow(t, 1);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_label_set_text(t, title && title[0] ? title : default_title);
    lv_obj_set_style_text_color(t, lv_color_hex(shown_title_color), 0);

    lv_obj_t *time_lbl = lv_label_create(meta_row);
    lv_obj_set_size(time_lbl, 62, line_height);
    lv_label_set_long_mode(time_lbl, LV_LABEL_LONG_CLIP);
    lv_label_set_text(time_lbl, shown_time);
    lv_obj_set_style_text_align(time_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(time_lbl, lv_color_hex(gemini ? 0x7E85B5 : 0x9C8B7A), 0);

    if (body && body[0]) {
        lv_obj_t *body_box = lv_obj_create(text_col);
        lv_obj_set_width(body_box, LV_PCT(100));
        lv_obj_set_height(body_box, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(body_box, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(body_box, 0, 0);
        lv_obj_set_style_pad_top(body_box, 2, 0);
        lv_obj_set_style_pad_bottom(body_box, 0, 0);
        lv_obj_set_style_pad_right(body_box, 0, 0);
        lv_obj_set_style_pad_left(body_box, 0, 0);
        lv_obj_clear_flag(body_box, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *b = lv_label_create(body_box);
        lv_obj_set_width(b, LV_PCT(100));
        lv_label_set_long_mode(b, LV_LABEL_LONG_WRAP);
        lv_label_set_text(b, body);
        lv_obj_set_style_text_line_space(b, 5, 0);
        uint32_t body_col = gemini ? (is_user ? 0x222652 : 0x262B54)
                                   : (is_user ? 0x3F3126 : 0x332B24);
        lv_obj_set_style_text_color(b, lv_color_hex(body_col), 0);
    }

    /* 新卡片插到顶部 */
    lv_obj_move_to_index(card, 0);
    lv_obj_scroll_to_view(card, LV_ANIM_ON);
    ESP_LOGI(TAG, "✅ 消息卡片已添加 kind=%d count=%" PRIu32
             " time=%s icon=%s color=0x%06" PRIX32 " title=%s",
             (int)kind, (uint32_t)lv_obj_get_child_count(list),
             shown_time, shown_icon, shown_icon_bg,
             title && title[0] ? title : default_title);
}

void codex_feed_add_with_time(lv_obj_t *feed, codex_feed_kind_t kind,
                              const char *title, const char *body,
                              const char *time_text) {
    codex_feed_add_project(feed, kind, title, body, time_text, NULL, 0);
}

void codex_feed_add(lv_obj_t *feed, codex_feed_kind_t kind,
                    const char *title, const char *body) {
    codex_feed_add_with_time(feed, kind, title, body, NULL);
}

void codex_feed_clear(lv_obj_t *feed) {
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx || !ctx->list) return;
    lv_obj_clean(ctx->list);
    codex_feed_set_live(feed, CODEX_LIVE_HIDE, NULL, NULL, 0);
}

void codex_feed_set_theme(lv_obj_t *feed, bool gemini_theme) {
    if (!feed) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(feed);
    if (!ctx) return;
    ctx->gemini_theme = gemini_theme;
    if (ctx->accent_bar) {
        lv_obj_set_style_bg_color(ctx->accent_bar,
                                  lv_color_hex(gemini_theme ? 0x4F46E5 : 0xD97706), 0);
    }
    if (ctx->title_lbl) {
        lv_obj_set_style_text_color(ctx->title_lbl,
                                    lv_color_hex(gemini_theme ? 0x222652 : 0x3F3126), 0);
    }
    if (ctx->live_bar) {
        lv_obj_set_style_bg_color(ctx->live_bar,
                                  lv_color_hex(gemini_theme ? 0xF6F8FF : 0xFFFDF9), 0);
        lv_obj_set_style_border_color(ctx->live_bar,
                                      lv_color_hex(gemini_theme ? 0xCED7F5 : 0xE6D7C5), 0);
    }
    if (ctx->live_dot) {
        lv_obj_set_style_bg_color(ctx->live_dot,
                                  lv_color_hex(gemini_theme ? 0x4F46E5 : 0xD97706), 0);
    }
    if (ctx->live_phase_lbl) {
        lv_obj_set_style_text_color(ctx->live_phase_lbl,
                                    lv_color_hex(gemini_theme ? 0x43489B : 0x5C4B3E), 0);
    }
    if (ctx->live_sep) {
        lv_obj_set_style_bg_color(ctx->live_sep,
                                  lv_color_hex(gemini_theme ? 0xD0D8F5 : 0xE2D6C7), 0);
    }
    if (ctx->live_action_badge) {
        lv_obj_set_style_bg_color(ctx->live_action_badge,
                                  lv_color_hex(gemini_theme ? 0xEAEFFF : 0xF4ECE1), 0);
        lv_obj_set_style_border_color(ctx->live_action_badge,
                                      lv_color_hex(gemini_theme ? 0xC7D0F0 : 0xDFD0BC), 0);
    }
    if (ctx->live_action_tag_lbl) {
        lv_obj_set_style_text_color(ctx->live_action_tag_lbl,
                                    lv_color_hex(gemini_theme ? 0x383E80 : 0x4A3728), 0);
    }
    if (ctx->live_action_lbl) {
        lv_obj_set_style_text_color(ctx->live_action_lbl,
                                    lv_color_hex(gemini_theme ? 0x1E224A : 0x2B2118), 0);
    }
}
