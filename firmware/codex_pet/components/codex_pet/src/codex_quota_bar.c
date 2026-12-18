/* SPDX-License-Identifier: Apache-2.0 */

#include "codex_quota_bar.h"

#define QBAR_H 10
#define QBAR_SHINE_W 44
#define QBAR_FILL_ANIM_MS 700
#define QBAR_SHINE_ANIM_MS 900
#define QBAR_BOOST_SWEEP_DELAY_MS 1400
#define QBAR_DOT_COUNT 3
#define QBAR_DOT_SIZE 4
#define QBAR_FAST_STREAK_W 28
#define QBAR_FAST_SWEEP_MS 650
#define QBAR_ENERGY_MAX CODEX_QUOTA_BAR_ENERGY_MAX
/* AC792 全帧双缓冲路径：动效合并到一个 30 Hz 时钟，不再移动四个子对象。 */
#define QBAR_FRAME_MS 33

typedef struct {
    lv_timer_t *timer;
    int value;
    int32_t fill_from;
    uint32_t fill_started;
    uint32_t last_tick;
    uint32_t shine_phase;
    uint32_t fast_phase;
    uint32_t dot_phase[QBAR_DOT_COUNT];
    int level;
    bool fast;
    bool filling;
    bool one_shot;
    bool gemini_theme;
    const codex_theme_t *credit_theme;
} qbar_ctx_t;

static const uint32_t DOT_PERIOD_MS[QBAR_DOT_COUNT] = {2600, 3400, 4300};
static const int32_t DOT_Y[QBAR_DOT_COUNT] = {1, 5, 3};
/* 各档速度系数 (千分比): 时长 = 基准 × 系数 / 1000。0 表示不做常驻动效。
 * 前四档沿用原值; 极高/Max/Ultra 依次加快, Ultra 在原最高档 380 的观感上再快一点。 */
static const uint16_t LEVEL_SPEED_PERMILLE[QBAR_ENERGY_MAX + 1] = {0, 1600, 1000, 650, 480, 380, 300};

/* 用实际经过时间插值，掉帧后继续追上进度；新额度从当前显示值平滑接续。 */
static int32_t fill_at(const qbar_ctx_t *ctx, uint32_t now) {
    uint32_t elapsed = now - ctx->fill_started;
    int32_t target = ctx->value * 10;
    if (!ctx->filling || elapsed >= QBAR_FILL_ANIM_MS) return target;
    int32_t t = (int32_t)(elapsed * 1024 / QBAR_FILL_ANIM_MS);
    int32_t inverse = 1024 - t;
    int32_t eased = 1024 - (int32_t)((int64_t)inverse * inverse * inverse / (1024 * 1024));
    return ctx->fill_from + (target - ctx->fill_from) * eased / 1024;
}

static void advance_effects(qbar_ctx_t *ctx, uint32_t now) {
    uint32_t elapsed = now - ctx->last_tick;
    ctx->last_tick = now;
    if (ctx->level == 0 && !ctx->fast) return;
    uint32_t speed = ctx->level > 0 ? LEVEL_SPEED_PERMILLE[ctx->level] : 1000;
    if (ctx->fast) speed = speed * 3 / 4;
    uint32_t step = (uint32_t)((uint64_t)elapsed * 1000 / speed);
    ctx->shine_phase = (ctx->shine_phase + (uint64_t)step) %
                       (QBAR_SHINE_ANIM_MS + QBAR_BOOST_SWEEP_DELAY_MS);
    for (int i = 0; i < QBAR_DOT_COUNT; ++i) {
        ctx->dot_phase[i] = (ctx->dot_phase[i] + (uint64_t)step) % DOT_PERIOD_MS[i];
    }
    if (ctx->fast) {
        ctx->fast_phase = (ctx->fast_phase + elapsed) % QBAR_FAST_SWEEP_MS;
    }
}

static void bar_tick(lv_timer_t *timer) {
    lv_obj_t *bar = lv_timer_get_user_data(timer);
    qbar_ctx_t *ctx = lv_obj_get_user_data(bar);
    uint32_t now = lv_tick_get();
    advance_effects(ctx, now);
    int32_t value = fill_at(ctx, now);
    bool had_one_shot = ctx->one_shot;
    if (now - ctx->fill_started >= QBAR_FILL_ANIM_MS) ctx->filling = false;
    if (now - ctx->fill_started >= QBAR_FILL_ANIM_MS + QBAR_SHINE_ANIM_MS) ctx->one_shot = false;
    /* 隐藏的短窗口不请求重绘；恢复显示时按照经过时间直接追上。 */
    if (lv_obj_is_visible(bar)) {
        if (lv_bar_get_value(bar) != value) lv_bar_set_value(bar, value, LV_ANIM_OFF);
        if ((value > 0 && (ctx->level > 0 || ctx->fast || ctx->one_shot)) ||
            (had_one_shot && !ctx->one_shot)) lv_obj_invalidate(bar);
    }
    if (!ctx->filling && !ctx->one_shot &&
        ((ctx->level == 0 && !ctx->fast) || ctx->value == 0)) {
        /* 即使隐藏，也先保存终值，后续显示不依赖新的用量消息。 */
        if (lv_bar_get_value(bar) != value) lv_bar_set_value(bar, value, LV_ANIM_OFF);
        lv_timer_pause(timer);
    }
}

/* 使用 LVGL 公共绘图事件，将高光限制在当前填充区的圆角内侧。 */
static void draw_highlight(lv_layer_t *layer, const lv_area_t *track, int32_t fill_w,
                           int32_t x, int32_t y, int32_t w, int32_t h,
                           uint32_t color, lv_opa_t opa) {
    int32_t left = QBAR_H / 2;
    int32_t right = fill_w - QBAR_H / 2 - 1;
    lv_area_t area = {track->x1 + LV_MAX(x, left), track->y1 + y,
                      track->x1 + LV_MIN(x + w - 1, right), track->y1 + y + h - 1};
    if (area.x1 > area.x2) return;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_hex(color);
    dsc.bg_opa = opa;
    /* 边缘裁剪可能只剩一列像素，按实际宽高计算，避免零半径圆弧。 */
    dsc.radius = LV_MIN(h, lv_area_get_width(&area)) / 2;
    lv_draw_rect(layer, &dsc, &area);
}

static void bar_draw(lv_event_t *e) {
    lv_obj_t *bar = lv_event_get_target_obj(e);
    qbar_ctx_t *ctx = lv_obj_get_user_data(bar);
    if (ctx->level == 0 && !ctx->fast && !ctx->one_shot) return;
    lv_area_t track;
    lv_obj_get_content_coords(bar, &track);
    int32_t fill_w = lv_area_get_width(&track) * lv_bar_get_value(bar) / 1000;
    if (fill_w <= QBAR_H) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    bool draw_shine = true;
    uint32_t phase = ctx->shine_phase;
    if (ctx->level == 0) {
        if (!ctx->one_shot) {
            draw_shine = false;
        } else {
            uint32_t elapsed = lv_tick_get() - ctx->fill_started;
            if (elapsed < QBAR_FILL_ANIM_MS) {
                draw_shine = false;
            } else {
                phase = elapsed - QBAR_FILL_ANIM_MS;
            }
        }
    }
    if (draw_shine && phase < QBAR_SHINE_ANIM_MS) {
        int32_t t = (int32_t)(phase * 1024 / QBAR_SHINE_ANIM_MS);
        int32_t eased = t * t / 1024 * (3072 - 2 * t) / 1024;
        int32_t x = -QBAR_SHINE_W + (fill_w + QBAR_SHINE_W) * eased / 1024;
        draw_highlight(layer, &track, fill_w, x, 0, QBAR_SHINE_W, QBAR_H,
                       0xFFFFFF, LV_OPA_50);
    }
    /* 1.5 倍速叠加两道错位的琥珀色光轨；独立于思考档位，低档也清晰可见。 */
    if (ctx->fast) {
        int32_t x1 = -QBAR_FAST_STREAK_W +
                     (fill_w + QBAR_FAST_STREAK_W) * ctx->fast_phase / QBAR_FAST_SWEEP_MS;
        uint32_t phase2 = (ctx->fast_phase + QBAR_FAST_SWEEP_MS / 2) % QBAR_FAST_SWEEP_MS;
        int32_t x2 = -QBAR_FAST_STREAK_W +
                     (fill_w + QBAR_FAST_STREAK_W) * phase2 / QBAR_FAST_SWEEP_MS;
        draw_highlight(layer, &track, fill_w, x1, 1, QBAR_FAST_STREAK_W, 3,
                       0xFBBF24, LV_OPA_80);
        draw_highlight(layer, &track, fill_w, x2, 6, QBAR_FAST_STREAK_W, 3,
                       0xF59E0B, LV_OPA_80);
    }
    if (ctx->level == 0) return;
    for (int i = 0; i < QBAR_DOT_COUNT; ++i) {
        int32_t x = (int32_t)(ctx->dot_phase[i] * (uint32_t)(fill_w - QBAR_DOT_SIZE) / DOT_PERIOD_MS[i]);
        draw_highlight(layer, &track, fill_w, x, DOT_Y[i], QBAR_DOT_SIZE, QBAR_DOT_SIZE,
                       0xFFFFFF, LV_OPA_80);
    }
}

static void on_bar_delete(lv_event_t *e) {
    qbar_ctx_t *ctx = lv_obj_get_user_data(lv_event_get_target_obj(e));
    if (!ctx) return;
    lv_timer_delete(ctx->timer);
    lv_free(ctx);
}

/* 剩余量 >50 按平台主色（GPT 草绿 / Gemini 星光蓝紫）、20~50 琥珀、<=20 红；Ultra 保留红至品红配色。 */
static void apply_level_colors(lv_obj_t *bar, int value) {
    const qbar_ctx_t *ctx = lv_obj_get_user_data(bar);
    uint32_t start, end;
    if (ctx && ctx->credit_theme) {
        lv_color_t accent = lv_color_hex(ctx->credit_theme->accent);
        lv_obj_set_style_bg_color(bar, accent, LV_PART_INDICATOR);
        lv_obj_set_style_bg_grad_color(bar, lv_color_mix(lv_color_white(), accent, 68), LV_PART_INDICATOR);
        return;
    }
    if (ctx && ctx->level >= QBAR_ENERGY_MAX) {
        start = 0xEF4444; end = 0xD946EF;
    } else if (value <= 20) {
        start = 0xEF4444; end = 0xF87171;
    } else if (value <= 50) {
        start = 0xD49431; end = 0xDEAA52;
    } else if (ctx && ctx->gemini_theme) {
        start = 0x4285F4; end = 0x8B5CF6;
    } else {
        start = 0x839D68; end = 0xA3B989;
    }
    lv_obj_set_style_bg_color(bar, lv_color_hex(start), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(bar, lv_color_hex(end), LV_PART_INDICATOR);
}

lv_obj_t *codex_quota_bar_create(lv_obj_t *parent) {
    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_size(bar, LV_PCT(100), QBAR_H);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(0xE2D5C5), 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xEEE5DC), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar, QBAR_H / 2, 0);
    lv_obj_set_style_radius(bar, QBAR_H / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(bar, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_bar_set_range(bar, 0, 1000);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    qbar_ctx_t *ctx = lv_malloc_zeroed(sizeof(*ctx));
    if (!ctx) return bar;
    ctx->value = -1;
    ctx->last_tick = lv_tick_get();
    for (int i = 0; i < QBAR_DOT_COUNT; ++i) ctx->dot_phase[i] = (uint32_t)i * 500;
    lv_obj_set_user_data(bar, ctx);
    apply_level_colors(bar, 100);
    ctx->timer = lv_timer_create(bar_tick, QBAR_FRAME_MS, bar);
    if (!ctx->timer) {
        lv_obj_set_user_data(bar, NULL);
        lv_free(ctx);
        return bar;
    }
    lv_timer_pause(ctx->timer);
    lv_obj_add_event_cb(bar, bar_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(bar, on_bar_delete, LV_EVENT_DELETE, NULL);
    return bar;
}

void codex_quota_bar_set_value(lv_obj_t *bar, int value) {
    if (!bar) return;
    value = LV_CLAMP(0, value, 100);
    qbar_ctx_t *ctx = lv_obj_get_user_data(bar);
    if (!ctx) {
        lv_bar_set_value(bar, value * 10, LV_ANIM_OFF);
        return;
    }
    /* 心跳中的相同额度不重启动画；宽度由绘图时读取，无需强制布局。 */
    if (ctx->value == value) return;
    uint32_t now = lv_tick_get();
    ctx->fill_from = ctx->value < 0 ? 0 : fill_at(ctx, now);
    ctx->value = value;
    ctx->fill_started = now;
    ctx->last_tick = now;
    ctx->filling = true;
    ctx->one_shot = ctx->level == 0 && value > 0;
    apply_level_colors(bar, value);
    lv_timer_resume(ctx->timer);
}

void codex_quota_bar_set_energy(lv_obj_t *bar, int level, bool fast) {
    if (!bar) return;
    qbar_ctx_t *ctx = lv_obj_get_user_data(bar);
    if (!ctx) return;
    level = LV_CLAMP(0, level, QBAR_ENERGY_MAX);
    if (ctx->level == level && ctx->fast == fast) return;
    /* 切换快速模式只改变后续速度，保留光点位置，不从左端重新跳起。 */
    advance_effects(ctx, lv_tick_get());
    ctx->level = level;
    ctx->fast = fast;
    ctx->one_shot = false;
    apply_level_colors(bar, ctx->value < 0 ? 100 : ctx->value);
    lv_obj_invalidate(bar);
    if (ctx->value >= 0) lv_timer_resume(ctx->timer);
}

void codex_quota_bar_set_theme(lv_obj_t *bar, bool gemini_theme) {
    if (!bar) return;
    qbar_ctx_t *ctx = lv_obj_get_user_data(bar);
    if (!ctx) return;
    ctx->gemini_theme = gemini_theme;
    lv_obj_set_style_bg_color(bar, lv_color_hex(gemini_theme ? 0xE2E7FA : 0xEEE5DC), 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(gemini_theme ? 0xCBD4F5 : 0xE2D5C5), 0);
    apply_level_colors(bar, ctx->value < 0 ? 100 : ctx->value);
    lv_obj_invalidate(bar);
}

void codex_quota_bar_set_credit_theme(lv_obj_t *bar, const codex_theme_t *theme) {
    if (!bar) return;
    qbar_ctx_t *ctx = lv_obj_get_user_data(bar);
    if (ctx) ctx->credit_theme = theme;
    lv_obj_set_style_bg_color(bar, lv_color_hex(theme->pill_bg), 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(theme->pill_border), 0);
    apply_level_colors(bar, 100);
}
