#include "everest.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_JPEG
#define STBI_NO_PNG
#define STBI_NO_BMP
#define STBI_NO_PSD
#define STBI_NO_TGA
#define STBI_NO_GIF
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_SUPPORT_ZLIB
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "../everest/stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "assets/everest_fonts.inc"

/* -------------------------------------------------------------------------- */
/* Fast fixed-point helpers & RGB565 pixel math                               */
/* -------------------------------------------------------------------------- */

static inline int clamp_i(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float clamp_f(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint16_t pack565(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t blend565_rgb(uint16_t dst, int sr, int sg, int sb, int alpha)
{
    if (alpha <= 0) return dst;
    if (alpha >= 255) return pack565(sr, sg, sb);
    int dr = (dst >> 8) & 0xF8;
    int dg = (dst >> 3) & 0xFC;
    int db = (dst << 3) & 0xF8;
    int inv = 255 - alpha;
    int r = (dr * inv + sr * alpha + 127) >> 8;
    int g = (dg * inv + sg * alpha + 127) >> 8;
    int b = (db * inv + sb * alpha + 127) >> 8;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

enum {
    EV_DRAWER_W = 312, EV_DRAWER_Y = 78,
    EV_PARALLAX_Y = 90, EV_BRIGHTNESS_Y = 168, EV_WEATHER_Y = 234
};

typedef struct {
    uint16_t x, end;
    union {
        const uint16_t *solid;
        const uint32_t *tint;
    };
    const uint8_t *alpha; /* NULL 表示整段不透明 */
} v4_span_t;

struct everest_state {
    v4_span_t *spans;
    uint32_t *tints;
    uint8_t *span_inv;
    int nspan, ntint;
    int rows[336 + 160 + 1];
    uint16_t *back, *mist, *near_buf;
    uint32_t *peak_pk; /* bit0..15=rgb565, bit16..23=alpha, bit24..31=depth */
    uint8_t *depth;
    /* 原图各行的非透明范围，右端不含。 */
    struct { uint16_t lo, hi; } peak_bounds[416];
    uint8_t k_val[256];
    int16_t k_dx_q8[256], k_dy_q8[256];
    int max_depth;
    /* 双核按行复用的主峰深度缓冲（不占任务栈，供云山 Z 穿插读取） */
    uint8_t peak_z[2][EVEREST_W];
    /* Optional dual-core lane dispatcher */
    everest_dispatch_fn dispatch;

    /* 3D Camera & Parallax */
    bool auto_parallax;
    unsigned zero_count;
    unsigned steady_samples;
    float acc_x, acc_y, acc_z, zero_x, zero_y, zero_z, tilt_x, tilt_y;
    float cam_yaw;         /* degrees -16..+16 */
    float cam_pitch;       /* degrees -8..+10 */
    float cam_shift_x;     /* -0.22..+0.22 */
    float cam_shift_y;     /* -0.06..+0.06 */
    float user_yaw;
    float user_pitch;
    float user_shift_x;
    float user_shift_y;
    float vel_yaw;
    float vel_pitch;
    uint32_t anim_ms;
    uint32_t idle_since_touch_ms;

    /* Summit projected screen pos (updated each frame for snow plume) */
    int summit_sx;
    int summit_sy;

    /* HUD & Drawer UI state */
    bool hud_visible;
    int hud_alpha;         /* 0..255 smooth fade */
    bool drawer_open;
    int drawer_anim;       /* 0..255 smooth slide */
    int brightness;
    bool brightness_dirty;
    bool refresh_requested;
    uint32_t toast_ms;
    char toast_text[48];

    /* Touch gesture tracking */
    bool touching;
    bool dragging;
    bool drawer_drag;
    bool brightness_drag;
    int touch_start_x, touch_start_y;
    int touch_last_x, touch_last_y;
    uint32_t touch_down_ms;

    /* Live weather & clock */
    everest_weather_t weather;
};

/* -------------------------------------------------------------------------- */
/* 4-bit Anti-Aliased Xiaomi MiSans Text Renderer                             */
/* -------------------------------------------------------------------------- */

static uint32_t utf8_next(const char **p)
{
    const uint8_t *s = (const uint8_t *)(*p);
    if (!*s) return 0;
    if (s[0] < 0x80) { *p += 1; return s[0]; }
    if ((s[0] & 0xE0) == 0xC0 && s[1]) {
        *p += 2;
        return ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
    }
    if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2]) {
        *p += 3;
        return ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    }
    if ((s[0] & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) {
        *p += 4;
        return ((uint32_t)(s[0] & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
               ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    }
    *p += 1;
    return '?';
}

static const ev_glyph_t *find_glyph(const ev_font_t *f, uint32_t cp)
{
    int lo = 0, hi = (int)f->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint32_t mcp = f->glyphs[mid].cp;
        if (mcp == cp) return &f->glyphs[mid];
        if (mcp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static int text_measure(const ev_font_t *f, const char *s, int letter_sp)
{
    int w = 0, n = 0;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        const ev_glyph_t *g = find_glyph(f, cp);
        if (g) {
            w += g->adv + (n ? letter_sp : 0);
            n++;
        }
    }
    return w;
}

static void draw_text_raw(uint16_t *fb, const ev_font_t *f, int x, int baseline_y,
                          const char *s, int r, int g, int b, int alpha, int letter_sp)
{
    if (alpha <= 0) return;
    int pen_x = x;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        const ev_glyph_t *gl = find_glyph(f, cp);
        if (!gl) continue;
        int gx0 = pen_x + gl->ox;
        int gy0 = baseline_y + gl->oy;
        const uint8_t *bmp = f->bitmap + gl->offset;
        int gw = gl->w, gh = gl->h;
        for (int row = 0; row < gh; ++row) {
            int py = gy0 + row;
            if (py < 0 || py >= EVEREST_H) continue;
            uint16_t *dst_row = fb + py * EVEREST_W;
            int row_off = row * gw;
            for (int col = 0; col < gw; ++col) {
                int px = gx0 + col;
                if (px < 0 || px >= EVEREST_W) continue;
                int pix = row_off + col;
                uint8_t nib = (pix & 1) ? (bmp[pix >> 1] & 0x0F) : (bmp[pix >> 1] >> 4);
                if (!nib) continue;
                int a = (nib * 17 * alpha + 127) >> 8;
                dst_row[px] = blend565_rgb(dst_row[px], r, g, b, a);
            }
        }
        pen_x += gl->adv + letter_sp;
    }
}

static void draw_text_shadow(uint16_t *fb, const ev_font_t *f, int x, int baseline_y,
                             const char *s, int r, int g, int b, int alpha, int letter_sp)
{
    if (alpha <= 0) return;
    int sa = (alpha * 170) >> 8;
    draw_text_raw(fb, f, x + 1, baseline_y + 2, s, 4, 8, 18, sa, letter_sp);
    draw_text_raw(fb, f, x, baseline_y, s, r, g, b, alpha, letter_sp);
}

static void draw_text_center(uint16_t *fb, const ev_font_t *f, int cx, int baseline_y,
                             const char *s, int r, int g, int b, int alpha, int letter_sp)
{
    int w = text_measure(f, s, letter_sp);
    draw_text_shadow(fb, f, cx - (w >> 1), baseline_y, s, r, g, b, alpha, letter_sp);
}

static void fill_rrect_alpha(uint16_t *fb, int x0, int y0, int w, int h, int rad,
                             int r, int g, int b, int alpha, int border_a,
                             int br, int bg, int bb)
{
    if (alpha <= 0 && border_a <= 0) return;
    int x1 = x0 + w - 1;
    int y1 = y0 + h - 1;
    int cx0 = clamp_i(x0, 0, EVEREST_W - 1);
    int cx1 = clamp_i(x1, 0, EVEREST_W - 1);
    int cy0 = clamp_i(y0, 0, EVEREST_H - 1);
    int cy1 = clamp_i(y1, 0, EVEREST_H - 1);
    int r2 = rad * rad;
    int ri2 = (rad > 1) ? (rad - 1) * (rad - 1) : 0;

    for (int y = cy0; y <= cy1; ++y) {
        uint16_t *row = fb + y * EVEREST_W;
        int dy = 0;
        if (y < y0 + rad) dy = (y0 + rad) - y;
        else if (y > y1 - rad) dy = y - (y1 - rad);
        int dy2 = dy * dy;

        for (int x = cx0; x <= cx1; ++x) {
            int dx = 0;
            if (x < x0 + rad) dx = (x0 + rad) - x;
            else if (x > x1 - rad) dx = x - (x1 - rad);
            int d2 = dx * dx + dy2;
            if (d2 > r2) continue;

            bool is_border = (y == y0 || y == y1 || x == x0 || x == x1 || (dx && dy && d2 >= ri2));
            if (is_border && border_a > 0) {
                row[x] = blend565_rgb(row[x], br, bg, bb, border_a);
            } else if (alpha > 0) {
                row[x] = blend565_rgb(row[x], r, g, b, alpha);
            }
        }
    }
}

static void draw_hud(everest_state_t *st, uint16_t *fb)
{
    int alpha = st->hud_alpha;
    if (alpha <= 4) return;

    int cx = EVEREST_W / 2;
    /* Frame title & golden elevation cleanly in the upper cobalt sky above the summit peak */
    draw_text_center(fb, &ev_font_title, cx, 60, "— 珠穆朗玛峰 —",
                     236, 240, 248, (alpha * 238) >> 8, 2);

    /* Iconic pale-gold summit elevation */
    draw_text_center(fb, &ev_font_hero, cx, 108, "8,848.86 m",
                     248, 218, 138, alpha, 1);

    /* Lower translucent frosted telemetry card (3 columns: Temp | Pressure | Wind) */
    const int bar_w = 576;
    const int bar_h = 82;
    const int bar_x = cx - bar_w / 2;
    const int bar_y = EVEREST_H - 140;

    fill_rrect_alpha(fb, bar_x, bar_y, bar_w, bar_h, 16,
                     8, 14, 28, (alpha * 145) >> 8,
                     (alpha * 78) >> 8, 220, 200, 168);

    /* Two delicate vertical dividers */
    int div_a = (alpha * 52) >> 8;
    for (int d = 1; d <= 2; ++d) {
        int dx = bar_x + (bar_w * d) / 3;
        for (int y = bar_y + 18; y < bar_y + bar_h - 18; ++y) {
            fb[y * EVEREST_W + dx] = blend565_rgb(fb[y * EVEREST_W + dx], 210, 222, 240, div_a);
        }
    }

    char s_temp[24], s_pres[24], s_wind[24];
    snprintf(s_temp, sizeof(s_temp), "%.1f °C", st->weather.temp_c);
    snprintf(s_pres, sizeof(s_pres), "%.1f hPa", st->weather.pressure_hpa);
    snprintf(s_wind, sizeof(s_wind), "%.1f m/s", st->weather.wind_ms);

    int col_w = bar_w / 3;
    int lbl_y = bar_y + 30;
    int val_y = bar_y + 66;
    int lbl_a = (alpha * 185) >> 8;

    draw_text_center(fb, &ev_font_sub,    bar_x + col_w * 0 + col_w / 2, lbl_y, "气温", 190, 205, 228, lbl_a, 1);
    draw_text_center(fb, &ev_font_metric, bar_x + col_w * 0 + col_w / 2, val_y, s_temp, 248, 250, 255, alpha, 0);

    draw_text_center(fb, &ev_font_sub,    bar_x + col_w * 1 + col_w / 2, lbl_y, "气压", 190, 205, 228, lbl_a, 1);
    draw_text_center(fb, &ev_font_metric, bar_x + col_w * 1 + col_w / 2, val_y, s_pres, 248, 250, 255, alpha, 0);

    draw_text_center(fb, &ev_font_sub,    bar_x + col_w * 2 + col_w / 2, lbl_y, "风速", 190, 205, 228, lbl_a, 1);
    draw_text_center(fb, &ev_font_metric, bar_x + col_w * 2 + col_w / 2, val_y, s_wind, 248, 250, 255, alpha, 0);

    /* Footer: Beijing Time + Open-Meteo Summit Estimate */
    char footer[128];
    const char *src_tag = st->weather.syncing ? "Open-Meteo 刷新中..."
                        : st->weather.valid   ? "Open-Meteo 峰顶估算"
                        : st->weather.wifi_online ? "Open-Meteo 同步中"
                                                  : "待联网 · 峰顶估算";
    if (st->weather.clock_valid) {
        if (st->weather.valid && st->weather.updated_hm[0]) {
            snprintf(footer, sizeof(footer), "北京时间 %04d/%02d/%02d %02d:%02d:%02d   ·   %s %s",
                     st->weather.year, st->weather.month, st->weather.day,
                     st->weather.hour, st->weather.minute, st->weather.second,
                     src_tag, st->weather.updated_hm);
        } else {
            snprintf(footer, sizeof(footer), "北京时间 %04d/%02d/%02d %02d:%02d:%02d   ·   %s",
                     st->weather.year, st->weather.month, st->weather.day,
                     st->weather.hour, st->weather.minute, st->weather.second,
                     src_tag);
        }
    } else {
        snprintf(footer, sizeof(footer), "%s   ·   拖动旋转 3D 视角 · 轻点显隐数据 · 长按设置", src_tag);
    }
    int fw = text_measure(&ev_font_sub, footer, 0) + 32;
    fill_rrect_alpha(fb, cx - fw / 2, EVEREST_H - 54, fw, 26, 13,
                     6, 10, 22, (alpha * 118) >> 8, 0, 0, 0, 0);
    draw_text_center(fb, &ev_font_sub, cx, EVEREST_H - 35, footer,
                     232, 238, 248, (alpha * 228) >> 8, 0);
}

static void draw_drawer(everest_state_t *st, uint16_t *fb)
{
    if (st->drawer_anim <= 2) return;
    int slide = (EV_DRAWER_W + 24) * (255 - st->drawer_anim) / 255;
    int dx = 18 - slide;
    int dy = EV_DRAWER_Y;
    int dw = EV_DRAWER_W;
    int dh = EVEREST_H - 2 * EV_DRAWER_Y;
    int a = st->drawer_anim;

    fill_rrect_alpha(fb, dx, dy, dw, dh, 18,
                     10, 16, 30, (a * 228) >> 8,
                     (a * 110) >> 8, 170, 194, 224);

    draw_text_shadow(fb, &ev_font_title, dx + 22, dy + 42, "日照金山设置", 246, 224, 164, a, 1);

    /* Section 2: 3D Parallax & Reset */
    int s2y = dy + EV_PARALLAX_Y - 12;
    draw_text_shadow(fb, &ev_font_sub, dx + 22, s2y, "裸眼 3D 视差", 168, 186, 214, a, 0);
    int by2 = s2y + 12;
    fill_rrect_alpha(fb, dx + 20, by2, 130, 36, 10,
                     st->auto_parallax ? 46 : 28, st->auto_parallax ? 116 : 40, st->auto_parallax ? 186 : 66,
                     (a * 210) >> 8, (a * 110) >> 8, 160, 210, 255);
    draw_text_center(fb, &ev_font_sub, dx + 20 + 65, by2 + 24,
                     st->auto_parallax ? "自动视差:开" : "自动视差:关", 242, 248, 255, a, 0);

    fill_rrect_alpha(fb, dx + 160, by2, 130, 36, 10,
                     32, 46, 74, (a * 195) >> 8, (a * 90) >> 8, 180, 200, 230);
    draw_text_center(fb, &ev_font_sub, dx + 160 + 65, by2 + 24, "重置视角", 232, 240, 252, a, 0);

    /* Section 3: Brightness Slider */
    int s3y = dy + EV_BRIGHTNESS_Y - 14;
    char blbl[32];
    snprintf(blbl, sizeof(blbl), "亮度 %d%%", st->brightness);
    draw_text_shadow(fb, &ev_font_sub, dx + 22, s3y, blbl, 168, 186, 214, a, 0);
    int sl_x = dx + 20, sl_y = s3y + 14, sl_w = dw - 40, sl_h = 26;
    fill_rrect_alpha(fb, sl_x, sl_y, sl_w, sl_h, 13, 24, 34, 56, (a * 210) >> 8,
                     (a * 70) >> 8, 150, 175, 210);
    int fill_w = (sl_w * (st->brightness - EVEREST_MIN_BRIGHTNESS)) /
                 (EVEREST_MAX_BRIGHTNESS - EVEREST_MIN_BRIGHTNESS);
    fill_w = clamp_i(fill_w, 22, sl_w);
    fill_rrect_alpha(fb, sl_x, sl_y, fill_w, sl_h, 13, 235, 164, 72, (a * 225) >> 8, 0, 0, 0, 0);

    /* Section 4: Wi-Fi & Manual Weather Refresh */
    int s4y = dy + EV_WEATHER_Y - 14;
    char wline[64];
    if (st->weather.wifi_online) {
        snprintf(wline, sizeof(wline), "无线网络: 已联网");
    } else {
        snprintf(wline, sizeof(wline), "无线网络: 待联网");
    }
    draw_text_shadow(fb, &ev_font_sub, dx + 22, s4y, wline, 168, 186, 214, a, 0);

    fill_rrect_alpha(fb, dx + 20, s4y + 14, 130, 36, 10,
                     34, 56, 88, (a * 205) >> 8, (a * 110) >> 8, 165, 212, 255);
    draw_text_center(fb, &ev_font_sub, dx + 20 + 65, s4y + 38,
                     st->weather.syncing ? "刷新中..." : "刷新气象", 242, 248, 255, a, 0);

    fill_rrect_alpha(fb, dx + 160, s4y + 14, 130, 36, 10,
                     38, 46, 66, (a * 205) >> 8, (a * 90) >> 8, 180, 195, 220);
    draw_text_center(fb, &ev_font_sub, dx + 160 + 65, s4y + 38,
                     st->hud_visible ? "隐藏数据" : "显示数据", 232, 240, 252, a, 0);
}

static void draw_toast(everest_state_t *st, uint16_t *fb)
{
    if (!st->toast_ms || !st->toast_text[0]) return;
    int a = st->toast_ms > 400 ? 235 : (int)(st->toast_ms * 235 / 400);
    int w = text_measure(&ev_font_sub, st->toast_text, 0) + 36;
    int x = (EVEREST_W - w) / 2;
    int y = 26;
    fill_rrect_alpha(fb, x, y, w, 34, 17, 12, 18, 34, (a * 210) >> 8,
                     (a * 120) >> 8, 236, 196, 128);
    draw_text_center(fb, &ev_font_sub, EVEREST_W / 2, y + 23, st->toast_text, 248, 244, 232, a, 0);
}

static void show_toast(everest_state_t *st, const char *msg)
{
    snprintf(st->toast_text, sizeof(st->toast_text), "%s", msg);
    st->toast_ms = 1800;
}

/* -------------------------------------------------------------------------- */
/* Public Engine API                                                          */
/* -------------------------------------------------------------------------- */

#include "everest_v4.h"

everest_state_t *everest_engine_create(void)
{
    everest_state_t *st = (everest_state_t *)calloc(1, sizeof(*st));
    if (!st) return NULL;

    st->auto_parallax = false;
    st->hud_visible = false;
    st->hud_alpha = 0;
    st->brightness = EVEREST_MAX_BRIGHTNESS;

    /* Sensible Himalayan summit defaults until Open-Meteo responds */
    st->weather.temp_c = -43.4f;
    st->weather.pressure_hpa = 313.9f;
    st->weather.wind_ms = 3.1f;
    st->weather.cloud_pct = 32;

    if (!v4_load(st)) {
        everest_engine_destroy(st);
        return NULL;
    }
    return st;
}

void everest_engine_destroy(everest_state_t *st)
{
    if (!st) return;
    free(st->back);
    v4_free_spans(st->spans);
    free(st->tints);
    free(st->span_inv);
    free(st->peak_pk);
    free(st->depth);
    free(st->mist);
    free(st->near_buf);
    free(st);
}

void everest_engine_set_dispatcher(everest_state_t *st, everest_dispatch_fn fn)
{
    if (st) st->dispatch = fn;
}

void everest_engine_set_weather(everest_state_t *st, const everest_weather_t *w)
{
    if (!st || !w) return;
    st->weather = *w;
}

void everest_engine_set_hud(everest_state_t *st, bool visible)
{
    if (st) st->hud_visible = visible;
}

bool everest_engine_get_hud(const everest_state_t *st)
{
    return st ? st->hud_visible : false;
}

/* 以开机、重置或稳态自适应的重力方向为中心。绕屏幕长轴旋转时，
 * 平放主要看 Y，立放主要看 Z。用二者在零点切线上的投影连续过渡。 */
static float ev_tilt_axis(float v, float old)
{
    float m = fabsf(v);
    /* 0.012 (~0.7°) 死区滤除 MSA321 静置噪声，0.002 迟滞保持小角度跟手丝滑。 */
    const float dead = .012f;
    if (m <= dead) return 0;
    v = (v < 0 ? -1.f : 1.f) * (m - dead);
    return fabsf(v - old) < .002f ? old : v;
}

/* 无除零风险的平滑 S 曲线软限幅：小角度斜率 1.0，大角度柔和趋近 ±max_v。 */
static inline float ev_soft_limit(float v, float max_v)
{
    return (max_v * v) / sqrtf(max_v * max_v + v * v);
}

void everest_engine_gravity(everest_state_t *st, int x_mg, int y_mg, int z_mg)
{
    if (!st) return;
    float x = x_mg, y = y_mg, z = z_mg;
    float norm = x*x + y*y + z*z;
    if (norm < 700.f * 700.f || norm > 1300.f * 1300.f) return;
    float scale = 1.f / sqrtf(norm);
    x *= scale;
    y *= scale;
    z *= scale;
    if (!st->zero_count) {
        st->acc_x = x;
        st->acc_y = y;
        st->acc_z = z;
        st->steady_samples = 0;
    } else {
        float move = fabsf(x - st->acc_x) + fabsf(y - st->acc_y) + fabsf(z - st->acc_z);
        if (move > .018f) st->steady_samples = 0;
        else if (st->steady_samples < 2000u) st->steady_samples++;
        st->acc_x += (x - st->acc_x) * .45f;
        st->acc_y += (y - st->acc_y) * .45f;
        st->acc_z += (z - st->acc_z) * .45f;
    }
    if (st->zero_count < 8) {
        float weight = 1.f / (float)(st->zero_count + 1);
        st->zero_x += (x - st->zero_x) * weight;
        st->zero_y += (y - st->zero_y) * weight;
        st->zero_z += (z - st->zero_z) * weight;
        st->zero_count++;
        if (st->zero_count == 8) {
            float zn = st->zero_x * st->zero_x + st->zero_y * st->zero_y + st->zero_z * st->zero_z;
            if (zn > .01f) {
                float inv = 1.f / sqrtf(zn);
                st->zero_x *= inv;
                st->zero_y *= inv;
                st->zero_z *= inv;
            }
        }
        return;
    }
    float dx = st->acc_x - st->zero_x;
    float dy = st->acc_y * st->zero_z - st->acc_z * st->zero_y;
    if (st->zero_z < -.5f) dy = -dy;
    st->tilt_x = ev_tilt_axis(dx, st->tilt_x);
    st->tilt_y = ev_tilt_axis(dy, st->tilt_y);

    /* 换姿势拿稳超过 ~2.2 秒（110 次 50Hz 采样）且当前偏离零点时，
     * 缓慢把新持握姿态融为零点，避免从支架拿到手里后视角一直偏斜或顶死。 */
    if (st->steady_samples >= 110u && (st->tilt_x != 0.f || st->tilt_y != 0.f)) {
        const float drift_k = .025f;
        st->zero_x += (st->acc_x - st->zero_x) * drift_k;
        st->zero_y += (st->acc_y - st->zero_y) * drift_k;
        st->zero_z += (st->acc_z - st->zero_z) * drift_k;
        float zn = st->zero_x * st->zero_x + st->zero_y * st->zero_y + st->zero_z * st->zero_z;
        if (zn > .01f) {
            float inv = 1.f / sqrtf(zn);
            st->zero_x *= inv;
            st->zero_y *= inv;
            st->zero_z *= inv;
        }
    }
}

void everest_engine_view(const everest_state_t *st, int *yaw10, int *pitch10)
{
    *yaw10 = (int)(st->cam_yaw * 10.f);
    *pitch10 = (int)(st->cam_pitch * 10.f);
}

void everest_engine_set_auto_parallax(everest_state_t *st, bool enabled)
{
    if (st) st->auto_parallax = enabled;
}

bool everest_engine_get_auto_parallax(const everest_state_t *st)
{
    return st ? st->auto_parallax : false;
}

void everest_engine_set_camera(everest_state_t *st, float yaw, float pitch, float shift_x, float shift_y)
{
    if (!st) return;
    st->auto_parallax = false;
    st->zero_count = 0;
    st->steady_samples = 0;
    st->tilt_x = st->tilt_y = 0;
    st->user_yaw = clamp_f(yaw, -16.0f, 16.0f);
    st->user_pitch = clamp_f(pitch, -8.0f, 10.0f);
    st->user_shift_x = clamp_f(shift_x, -0.22f, 0.22f);
    st->user_shift_y = clamp_f(shift_y, -0.06f, 0.06f);
    st->cam_yaw = st->user_yaw;
    st->cam_pitch = st->user_pitch;
    st->cam_shift_x = st->user_shift_x;
    st->cam_shift_y = st->user_shift_y;
}

void everest_engine_set_brightness(everest_state_t *st, int pct)
{
    if (!st) return;
    pct = clamp_i(pct, EVEREST_MIN_BRIGHTNESS, EVEREST_MAX_BRIGHTNESS);
    if (pct != st->brightness) {
        st->brightness = pct;
        st->brightness_dirty = true;
    }
}

int everest_engine_get_brightness(const everest_state_t *st)
{
    return st ? st->brightness : EVEREST_MAX_BRIGHTNESS;
}

bool everest_engine_consume_brightness_dirty(everest_state_t *st)
{
    if (!st || !st->brightness_dirty) return false;
    st->brightness_dirty = false;
    return true;
}

bool everest_engine_consume_refresh_request(everest_state_t *st)
{
    if (!st || !st->refresh_requested) return false;
    st->refresh_requested = false;
    return true;
}

void everest_engine_step(everest_state_t *st, uint32_t dt_ms)
{
    if (!st) return;
    if (dt_ms > 100u) dt_ms = 100u;
    st->anim_ms += dt_ms;
    float dt = (float)dt_ms * 0.001f;

    /* Long-press detection opens Settings Drawer cleanly */
    if (st->touching && !st->dragging && !st->drawer_open && !st->drawer_drag &&
        (st->anim_ms - st->touch_down_ms) >= 520u) {
        st->drawer_open = true;
        st->dragging = true;
    }

    /* Smooth HUD fade & Drawer slide */
    int hud_target = st->hud_visible ? 255 : 0;
    int step_a = (int)(dt_ms * 9u / 10u) + 4;
    if (st->hud_alpha < hud_target) st->hud_alpha = clamp_i(st->hud_alpha + step_a, 0, hud_target);
    else if (st->hud_alpha > hud_target) st->hud_alpha = clamp_i(st->hud_alpha - step_a, hud_target, 255);

    int drw_target = st->drawer_open ? 255 : 0;
    int step_d = (int)(dt_ms * 12u / 10u) + 6;
    if (st->drawer_anim < drw_target) st->drawer_anim = clamp_i(st->drawer_anim + step_d, 0, drw_target);
    else if (st->drawer_anim > drw_target) st->drawer_anim = clamp_i(st->drawer_anim - step_d, drw_target, 255);

    if (st->toast_ms > dt_ms) st->toast_ms -= dt_ms;
    else st->toast_ms = 0;

    /* Camera physics: inertia + gentle naked-eye 3D living parallax */
    if (!st->touching) {
        st->idle_since_touch_ms += dt_ms;
        st->user_yaw = clamp_f(st->user_yaw + st->vel_yaw * dt, -16.0f, 16.0f);
        st->user_pitch = clamp_f(st->user_pitch + st->vel_pitch * dt, -8.0f, 10.0f);
        float damp = expf(-dt * 4.5f);
        st->vel_yaw *= damp;
        st->vel_pitch *= damp;

        /* Gently relax manual pose back toward center when auto-parallax is active */
        if (st->auto_parallax && st->idle_since_touch_ms > 2800u) {
            float relax = expf(-dt * 0.65f);
            st->user_yaw *= relax;
            st->user_pitch *= relax;
            st->user_shift_x *= relax;
            st->user_shift_y *= relax;
        }
    }

    float auto_yaw = 0.0f, auto_pitch = 0.0f, auto_sx = 0.0f, auto_sy = 0.0f;
    if (st->auto_parallax) {
        float t = (float)st->anim_ms * 0.001f;
        auto_yaw = -sinf(t * 0.51f) * 10.5f;
        auto_pitch = sinf(t * 0.83f) * 3.8f;
        auto_sx    = -sinf(t * 0.38f) * 0.135f;
        auto_sy    = cosf(t * 0.27f) * 0.022f;
    } else if (st->zero_count >= 8) {
        /* 左右高灵敏 S 曲线（约 6° 明显起效、12° 饱满视差、大倾角柔和缓入上限） */
        auto_yaw   = -ev_soft_limit(st->tilt_x * 78.f, 16.5f);
        auto_pitch =  ev_soft_limit(st->tilt_y * 36.f, 10.5f);
        auto_sx    = -ev_soft_limit(st->tilt_x * 0.48f, 0.22f);
        auto_sy    = -ev_soft_limit(st->tilt_y * 0.12f, 0.06f);
    }

    float tgt_yaw   = clamp_f(st->user_yaw   + auto_yaw,   -16.0f, 16.0f);
    float tgt_pitch = clamp_f(st->user_pitch + auto_pitch,  -8.0f, 10.0f);
    float tgt_sx    = clamp_f(st->user_shift_x + auto_sx,  -0.22f, 0.22f);
    float tgt_sy    = clamp_f(st->user_shift_y + auto_sy,  -0.06f, 0.06f);

    float follow = !st->auto_parallax && st->zero_count ? 26.f : 8.5f;
    float k = 1.0f - expf(-dt * follow);
    st->cam_yaw     += (tgt_yaw   - st->cam_yaw)     * k;
    st->cam_pitch   += (tgt_pitch - st->cam_pitch)   * k;
    st->cam_shift_x += (tgt_sx    - st->cam_shift_x) * k;
    st->cam_shift_y += (tgt_sy    - st->cam_shift_y) * k;
}

void everest_engine_render(everest_state_t *st, uint16_t *fb)
{
    if (!st || !fb) return;
    v4_render(st, fb);
    draw_hud(st, fb);
    draw_drawer(st, fb);
    draw_toast(st, fb);
}

static bool handle_drawer_tap(everest_state_t *st, int x, int y)
{
    int dx = 18, dy = EV_DRAWER_Y, dw = EV_DRAWER_W, dh = EVEREST_H - 2 * EV_DRAWER_Y;
    if (x < dx || x > dx + dw || y < dy || y > dy + dh) {
        st->drawer_open = false;
        return true;
    }
    /* Auto-parallax toggle & Reset view */
    int by2 = dy + EV_PARALLAX_Y;
    if (y >= by2 && y <= by2 + 36) {
        if (x >= dx + 20 && x <= dx + 150) {
            st->auto_parallax = !st->auto_parallax;
            show_toast(st, st->auto_parallax ? "自动裸眼 3D 已开启" : "自动视差已关闭");
            return true;
        }
        if (x >= dx + 160 && x <= dx + 290) {
            st->user_yaw = st->user_pitch = st->user_shift_x = st->user_shift_y = 0.0f;
            st->vel_yaw = st->vel_pitch = 0.0f;
            st->zero_count = 0;
            st->steady_samples = 0;
            st->tilt_x = st->tilt_y = 0;
            st->auto_parallax = false;
            show_toast(st, "已重置视角");
            return true;
        }
    }
    /* Brightness slider */
    int sl_x = dx + 20, sl_y = dy + EV_BRIGHTNESS_Y, sl_w = dw - 40, sl_h = 26;
    if (x >= sl_x - 8 && x <= sl_x + sl_w + 8 && y >= sl_y - 8 && y <= sl_y + sl_h + 8) {
        int pct = EVEREST_MIN_BRIGHTNESS +
                  ((x - sl_x) * (EVEREST_MAX_BRIGHTNESS - EVEREST_MIN_BRIGHTNESS)) / sl_w;
        everest_engine_set_brightness(st, pct);
        return true;
    }
    /* Refresh weather & Toggle HUD */
    int by4 = dy + EV_WEATHER_Y;
    if (y >= by4 && y <= by4 + 36) {
        if (x >= dx + 20 && x <= dx + 150) {
            st->refresh_requested = true;
            show_toast(st, "正在刷新 Open-Meteo 气象...");
            return true;
        }
        if (x >= dx + 160 && x <= dx + 290) {
            st->hud_visible = !st->hud_visible;
            return true;
        }
    }
    return true;
}

bool everest_engine_touch(everest_state_t *st, int x, int y, int event_type)
{
    if (!st) return false;
    x = clamp_i(x, 0, EVEREST_W - 1);
    y = clamp_i(y, 0, EVEREST_H - 1);

    if (event_type == EVEREST_TOUCH_DOWN) {
        st->touching = true;
        st->dragging = false;
        st->drawer_drag = (!st->drawer_open && x < 42);
        st->brightness_drag = false;
        st->touch_start_x = st->touch_last_x = x;
        st->touch_start_y = st->touch_last_y = y;
        st->touch_down_ms = st->anim_ms;
        st->idle_since_touch_ms = 0;

        if (st->drawer_open) {
            int sl_x = 18 + 20, sl_y = EV_DRAWER_Y + EV_BRIGHTNESS_Y, sl_w = EV_DRAWER_W - 40, sl_h = 26;
            if (x >= sl_x - 8 && x <= sl_x + sl_w + 8 && y >= sl_y - 8 && y <= sl_y + sl_h + 8) {
                st->brightness_drag = true;
                int pct = EVEREST_MIN_BRIGHTNESS +
                          ((x - sl_x) * (EVEREST_MAX_BRIGHTNESS - EVEREST_MIN_BRIGHTNESS)) / sl_w;
                everest_engine_set_brightness(st, pct);
            }
        }
        return true;
    }

    if (event_type == EVEREST_TOUCH_MOVE && st->touching) {
        int dx = x - st->touch_last_x;
        int dy = y - st->touch_last_y;
        int total_d = abs(x - st->touch_start_x) + abs(y - st->touch_start_y);
        st->touch_last_x = x;
        st->touch_last_y = y;
        st->idle_since_touch_ms = 0;

        if (st->brightness_drag) {
            int sl_x = 18 + 20, sl_w = EV_DRAWER_W - 40;
            int pct = EVEREST_MIN_BRIGHTNESS +
                      ((x - sl_x) * (EVEREST_MAX_BRIGHTNESS - EVEREST_MIN_BRIGHTNESS)) / sl_w;
            everest_engine_set_brightness(st, pct);
            return true;
        }
        if (st->drawer_drag && (x - st->touch_start_x) > 48) {
            st->drawer_open = true;
            st->dragging = true;
            return true;
        }
        if (st->drawer_open) {
            if ((st->touch_start_x - x) > 56) {
                st->drawer_open = false;
                st->dragging = true;
            }
            return true;
        }
        if (total_d > 10) {
            st->dragging = true;
            /* Direct 3D orbit & off-axis parallax control */
            float dyaw   = -(float)dx * 0.055f;
            float dpitch =  (float)dy * 0.042f;
            st->user_yaw     = clamp_f(st->user_yaw + dyaw, -16.0f, 16.0f);
            st->user_pitch   = clamp_f(st->user_pitch + dpitch, -8.0f, 10.0f);
            st->user_shift_x = clamp_f(st->user_shift_x + (float)dx * 0.00055f, -0.22f, 0.22f);
            st->user_shift_y = clamp_f(st->user_shift_y - (float)dy * 0.00018f, -0.06f, 0.06f);
            st->vel_yaw   = dyaw * 14.0f;
            st->vel_pitch = dpitch * 14.0f;
        }
        return true;
    }

    if (event_type == EVEREST_TOUCH_UP && st->touching) {
        st->touching = false;
        bool was_drag = st->dragging || st->brightness_drag;
        st->dragging = false;
        st->drawer_drag = false;
        st->brightness_drag = false;
        if (!was_drag) {
            if (st->drawer_open) {
                return handle_drawer_tap(st, x, y);
            }
            /* Light tap toggles the Everest real-time weather HUD */
            st->hud_visible = !st->hud_visible;
        }
        return true;
    }
    return false;
}
