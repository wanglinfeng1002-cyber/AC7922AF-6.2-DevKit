/* SPDX-License-Identifier: Apache-2.0 */

#include "codex_bubble.h"

#include <stdbool.h>
#include <string.h>

#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "codex_bubble";

/* 暖奶油半透悬浮状态胶囊：居中贴底悬浮，不遮挡人物头顶与表情 */
#define BUBBLE_MIN_BODY_W      112
#define BUBBLE_MAX_BODY_W      368
#define BUBBLE_BODY_H          38
#define BUBBLE_PAD_LEFT        12
#define BUBBLE_PAD_RIGHT       14
#define BUBBLE_DOT_SIZE        8
#define BUBBLE_DOT_GAP         8
#define BUBBLE_LABEL_H         24
#define BUBBLE_TEXT_MAX_BYTES  384
/* 文本超出胶囊上限宽度时左右平移的速度与两端停顿 */
#define BUBBLE_SCROLL_PX_PER_S 42
#define BUBBLE_SCROLL_PAUSE_MS 800

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static size_t utf8_char_len(const char *s) {
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0 && s[1]) return 2;
    if ((c & 0xF0) == 0xE0 && s[1] && s[2]) return 3;
    if ((c & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) return 4;
    return 1;
}

static char *dup_single_line_text(const char *text) {
    if (!text || !text[0]) return NULL;

    char *out = lv_malloc(BUBBLE_TEXT_MAX_BYTES + 1);
    if (!out) return NULL;

    size_t j = 0;
    bool prev_space = false;
    for (size_t i = 0; text[i] && j < BUBBLE_TEXT_MAX_BYTES;) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\r' || c == '\n' || c == '\t') {
            if (!prev_space && j < BUBBLE_TEXT_MAX_BYTES) {
                out[j++] = ' ';
                prev_space = true;
            }
            i++;
            continue;
        }
        if (c < 0x20) {
            i++;
            continue;
        }

        size_t n = utf8_char_len(&text[i]);
        if (j + n > BUBBLE_TEXT_MAX_BYTES) break;
        memcpy(&out[j], &text[i], n);
        j += n;
        i += n;
        prev_space = false;
    }

    while (j > 0 && out[j - 1] == ' ') j--;
    out[j] = '\0';
    return out;
}

typedef struct {
    lv_obj_t *dot;
    lv_obj_t *text_clip;
    lv_obj_t *label;
    bool gemini_theme;
} bubble_ctx_t;

static void anim_opa_cb(void *var, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t *)var, v, 0);
}

static void anim_hide_ready_cb(lv_anim_t *a) {
    lv_obj_t *obj = (lv_obj_t *)a->var;
    if (obj) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void anim_label_x_cb(void *var, int32_t v) {
    lv_obj_set_x((lv_obj_t *)var, v);
}

static void on_delete(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_anim_delete(obj, anim_opa_cb);
    bubble_ctx_t *ctx = lv_obj_get_user_data(obj);
    if (ctx) {
        if (ctx->label) lv_anim_delete(ctx->label, anim_label_x_cb);
        lv_free(ctx);
    }
}

static int32_t bubble_label_height(lv_obj_t *label) {
    const lv_font_t *font = label ? lv_obj_get_style_text_font(label, 0) : NULL;
    int32_t h = font ? lv_font_get_line_height(font) : BUBBLE_LABEL_H;
    return h > BUBBLE_LABEL_H ? h : BUBBLE_LABEL_H;
}

lv_obj_t *codex_bubble_create(lv_obj_t *parent) {
    if (!parent) parent = lv_screen_active();

    bubble_ctx_t *ctx = lv_malloc_zeroed(sizeof(*ctx));
    if (!ctx) return NULL;

    /* 暖白微透药丸胶囊：无粗黑边、无旋转尖角，与暖奶油舞台及右侧卡片风格一致 */
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_user_data(root, ctx);
    lv_obj_add_event_cb(root, on_delete, LV_EVENT_DELETE, NULL);
    lv_obj_set_size(root, BUBBLE_MIN_BODY_W, BUBBLE_BODY_H);
    lv_obj_set_style_radius(root, BUBBLE_BODY_H / 2, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0xFFFDF9), 0);
    lv_obj_set_style_bg_opa(root, 236, 0);
    lv_obj_set_style_border_width(root, 1, 0);
    lv_obj_set_style_border_color(root, lv_color_hex(0xE6D7C5), 0);
    lv_obj_set_style_shadow_width(root, 12, 0);
    lv_obj_set_style_shadow_ofs_y(root, 4, 0);
    lv_obj_set_style_shadow_opa(root, LV_OPA_10, 0);
    lv_obj_set_style_shadow_color(root, lv_color_hex(0x8C735B), 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_CLICKABLE);

    /* 左侧状态小圆点（随 role 变色：思考蓝 / 倾听绿 / 提示琥珀 / 出错红） */
    ctx->dot = lv_obj_create(root);
    lv_obj_set_size(ctx->dot, BUBBLE_DOT_SIZE, BUBBLE_DOT_SIZE);
    lv_obj_align(ctx->dot, LV_ALIGN_LEFT_MID, BUBBLE_PAD_LEFT, 0);
    lv_obj_set_style_radius(ctx->dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ctx->dot, lv_color_hex(0x2563EB), 0);
    lv_obj_set_style_bg_opa(ctx->dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ctx->dot, 0, 0);
    lv_obj_set_style_pad_all(ctx->dot, 0, 0);
    lv_obj_clear_flag(ctx->dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(ctx->dot, LV_OBJ_FLAG_CLICKABLE);

    /* 独立文本裁切区：按实际字体行高居中对齐，不裁切字底且与左侧圆点严格共中线 */
    int32_t clip_x = BUBBLE_PAD_LEFT + BUBBLE_DOT_SIZE + BUBBLE_DOT_GAP;
    ctx->text_clip = lv_obj_create(root);
    lv_obj_set_size(ctx->text_clip, 64, BUBBLE_LABEL_H);
    lv_obj_set_style_bg_opa(ctx->text_clip, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ctx->text_clip, 0, 0);
    lv_obj_set_style_pad_all(ctx->text_clip, 0, 0);
    lv_obj_set_style_clip_corner(ctx->text_clip, true, 0);
    lv_obj_set_style_radius(ctx->text_clip, 0, 0);
    lv_obj_clear_flag(ctx->text_clip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(ctx->text_clip, LV_OBJ_FLAG_CLICKABLE);

    ctx->label = lv_label_create(ctx->text_clip);
    int32_t label_h = bubble_label_height(ctx->label);
    lv_obj_set_size(ctx->text_clip, 64, label_h);
    lv_obj_align(ctx->text_clip, LV_ALIGN_LEFT_MID, clip_x, 0);
    lv_obj_set_size(ctx->label, LV_SIZE_CONTENT, label_h);
    lv_label_set_long_mode(ctx->label, LV_LABEL_LONG_CLIP);
    lv_obj_add_flag(ctx->label, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_label_set_text(ctx->label, "");
    lv_obj_set_style_text_color(ctx->label, lv_color_hex(0x2B2118), 0);

    lv_obj_set_style_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);

    ESP_LOGI(TAG, "✅ 悬浮状态胶囊已创建");
    return root;
}

static void resize_bubble(lv_obj_t *bubble, bubble_ctx_t *ctx) {
    lv_anim_delete(ctx->label, anim_label_x_cb);
    int32_t label_h = bubble_label_height(ctx->label);
    lv_obj_set_size(ctx->label, LV_SIZE_CONTENT, label_h);
    lv_obj_update_layout(ctx->label);
    int32_t text_w = lv_obj_get_width(ctx->label);

    int32_t max_body_w = BUBBLE_MAX_BODY_W;
    lv_obj_t *parent = lv_obj_get_parent(bubble);
    if (parent) {
        int32_t parent_w = lv_obj_get_width(parent);
        if (parent_w > 0) {
            int32_t parent_max = parent_w - 32;
            max_body_w = clamp_i32(parent_max, BUBBLE_MIN_BODY_W, BUBBLE_MAX_BODY_W);
        }
    }

    int32_t chrome_w = BUBBLE_PAD_LEFT + BUBBLE_DOT_SIZE + BUBBLE_DOT_GAP + BUBBLE_PAD_RIGHT;
    int32_t body_w = clamp_i32(text_w + chrome_w, BUBBLE_MIN_BODY_W, max_body_w);
    int32_t visible_w = body_w - chrome_w;
    if (visible_w < 24) visible_w = 24;

    lv_obj_set_size(bubble, body_w, BUBBLE_BODY_H);
    lv_obj_align(ctx->dot, LV_ALIGN_LEFT_MID, BUBBLE_PAD_LEFT, 0);
    lv_obj_set_size(ctx->text_clip, visible_w, label_h);
    lv_obj_align(ctx->text_clip, LV_ALIGN_LEFT_MID,
                 BUBBLE_PAD_LEFT + BUBBLE_DOT_SIZE + BUBBLE_DOT_GAP, 0);

    if (text_w <= visible_w) {
        lv_obj_set_pos(ctx->label, 0, 0);
    } else {
        int32_t travel = text_w - visible_w;
        uint32_t duration = (uint32_t)travel * 1000u / BUBBLE_SCROLL_PX_PER_S;
        if (duration < 900) duration = 900;
        lv_obj_set_pos(ctx->label, 0, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, ctx->label);
        lv_anim_set_exec_cb(&a, anim_label_x_cb);
        lv_anim_set_values(&a, 0, -travel);
        lv_anim_set_duration(&a, duration);
        lv_anim_set_playback_duration(&a, duration);
        lv_anim_set_delay(&a, BUBBLE_SCROLL_PAUSE_MS);
        lv_anim_set_playback_delay(&a, BUBBLE_SCROLL_PAUSE_MS);
        lv_anim_set_repeat_delay(&a, BUBBLE_SCROLL_PAUSE_MS);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }
}

void codex_bubble_show(lv_obj_t *bubble, const char *role, const char *text) {
    if (!bubble || !text) return;
    bubble_ctx_t *ctx = lv_obj_get_user_data(bubble);
    if (!ctx) return;
    bool was_hidden = lv_obj_has_flag(bubble, LV_OBJ_FLAG_HIDDEN);

    /* AXS15260D 屏暗色保护：所有字色 RGB 通道均 >= 0x18 */
    lv_color_t dot_col = lv_color_hex(ctx->gemini_theme ? 0x6366F1 : 0x4F46E5);
    lv_color_t text_col = lv_color_hex(ctx->gemini_theme ? 0x222652 : 0x2B2118);
    lv_color_t border_col = lv_color_hex(ctx->gemini_theme ? 0xC6CEF0 : 0xE6D7C5);
    lv_color_t bg_col = lv_color_hex(ctx->gemini_theme ? 0xF9FAFF : 0xFFFDF9);

    if (role && (strcmp(role, "user") == 0 || strcmp(role, "listen") == 0)) {
        dot_col = lv_color_hex(0x10B981);
        text_col = lv_color_hex(0x14532D);
        border_col = lv_color_hex(0xB7E4C7);
        bg_col = lv_color_hex(0xF6FEF9);
    } else if (role && strcmp(role, "thinking") == 0) {
        dot_col = lv_color_hex(ctx->gemini_theme ? 0x6366F1 : 0x2563EB);
        text_col = lv_color_hex(ctx->gemini_theme ? 0x312E81 : 0x1E3A8A);
        border_col = lv_color_hex(ctx->gemini_theme ? 0xC7D2FE : 0xCFE0FA);
        bg_col = lv_color_hex(ctx->gemini_theme ? 0xF5F7FF : 0xF8FBFF);
    } else if (role && strcmp(role, "error") == 0) {
        dot_col = lv_color_hex(0xEF4444);
        text_col = lv_color_hex(0x991B1B);
        border_col = lv_color_hex(0xF5C2C2);
        bg_col = lv_color_hex(0xFFF7F7);
    } else if (role && strcmp(role, "system") == 0) {
        if (ctx->gemini_theme) {
            dot_col = lv_color_hex(0x4F46E5);
            text_col = lv_color_hex(0x312E81);
            border_col = lv_color_hex(0xC7D2FE);
            bg_col = lv_color_hex(0xF5F7FF);
        } else {
            dot_col = lv_color_hex(0xD97706);
            text_col = lv_color_hex(0x78350F);
            border_col = lv_color_hex(0xECD6B8);
            bg_col = lv_color_hex(0xFFFBF5);
        }
    }

    char *single_line = dup_single_line_text(text);
    if (!single_line) return;

    lv_label_set_text(ctx->label, single_line);
    lv_free(single_line);
    lv_obj_set_style_bg_color(ctx->dot, dot_col, 0);
    lv_obj_set_style_text_color(ctx->label, text_col, 0);
    lv_obj_set_style_border_color(bubble, border_col, 0);
    lv_obj_set_style_bg_color(bubble, bg_col, 0);
    lv_obj_remove_flag(bubble, LV_OBJ_FLAG_HIDDEN);
    resize_bubble(bubble, ctx);
    ESP_LOGD(TAG, "✅ 状态胶囊已更新");

    lv_anim_delete(bubble, anim_opa_cb);
    if (!was_hidden) {
        lv_obj_set_style_opa(bubble, LV_OPA_COVER, 0);
        return;
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bubble);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&a, 180);
    lv_anim_start(&a);
}

void codex_bubble_hide(lv_obj_t *bubble) {
    if (!bubble || lv_obj_has_flag(bubble, LV_OBJ_FLAG_HIDDEN)) return;
    lv_anim_delete(bubble, anim_opa_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bubble);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_set_values(&a, lv_obj_get_style_opa(bubble, 0), LV_OPA_TRANSP);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_completed_cb(&a, anim_hide_ready_cb);
    lv_anim_start(&a);
    ESP_LOGI(TAG, "✅ 状态胶囊淡出隐藏");
}

void codex_bubble_set_theme(lv_obj_t *bubble, bool gemini_theme) {
    if (!bubble) return;
    bubble_ctx_t *ctx = lv_obj_get_user_data(bubble);
    if (!ctx) return;
    ctx->gemini_theme = gemini_theme;
    lv_obj_set_style_bg_color(bubble, lv_color_hex(gemini_theme ? 0xF9FAFF : 0xFFFDF9), 0);
    lv_obj_set_style_border_color(bubble, lv_color_hex(gemini_theme ? 0xC6CEF0 : 0xE6D7C5), 0);
    lv_obj_set_style_shadow_color(bubble, lv_color_hex(gemini_theme ? 0x5B63A8 : 0x8C735B), 0);
    if (ctx->label) {
        lv_obj_set_style_text_color(ctx->label, lv_color_hex(gemini_theme ? 0x222652 : 0x2B2118), 0);
    }
}
