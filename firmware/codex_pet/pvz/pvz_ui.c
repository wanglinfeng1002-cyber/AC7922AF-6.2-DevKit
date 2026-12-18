#include "pvz.h"
#include "pvz_sound.h"
#include "arcade_runtime.h"
#ifndef PVZ_BOOT_APP
#define PVZ_BOOT_APP 3
#endif
#include "angry_birds.h"
#include "ab_assets_ids.h"
#define PVZ_LAWN_Y0 68
#define PVZ_STAGE_COUNT 14
#define FN_BLADE_COUNT 8
#include "src/libs/tiny_ttf/lv_tiny_ttf.h"
#include <stdlib.h>
#include <string.h>

#ifdef CONFIG_PVZ
#include "system/includes.h"
#include "system/malloc.h"
#include "perf_counter/perf_counter.h"
#include "fs/fs.h"
#include "asm/dcache.h"
#include "os/os_api.h"
#include "syscfg/syscfg_id.h"
#include "user_cfg_id.h"
extern void devkit_backlight_set_percent(uint8_t percent);
extern int storage_device_ready(void);
extern const char *codex_sd_root_path(void);
extern uint32_t codex_sd0_generation(void);
extern bool codex_sd0_font_lock(uint32_t generation);
extern void codex_sd0_font_unlock(void);
extern void fb_lcd_arm_boot_frame(void);
extern int fb_lcd_pvz_finish_present(void);
extern uint32_t fb_lcd_aquarium_confirmed(void);
extern int fb_lcd_present_rgb565(u8 id, const uint8_t *src, u16 w, u16 h,
                                 u32 *rotate_us_out, u32 *swap_us_out);
#else
#include <stdio.h>
#endif

#define PVZ_FRAME_BYTES ((size_t)PVZ_W * (size_t)PVZ_H * sizeof(uint16_t))

enum {
    PVZ_MAX_DIRTY_RECTS = 384,
    PVZ_TOP_HUD_H = PVZ_LAWN_Y0,
    PVZ_BOT_HUD_X = 840,
    PVZ_BOT_HUD_Y = 412, /* flag center 422 minus its 10 px half-height */
    PVZ_BOT_HUD_W = PVZ_W - PVZ_BOT_HUD_X,
    PVZ_BOT_HUD_H = PVZ_H - PVZ_BOT_HUD_Y
};

typedef struct {
    int16_t x0, y0, x1, y1;
} pvz_rect_t;

typedef struct {
    uint8_t *storage;
    uint16_t *data;
    pvz_rect_t prev[PVZ_MAX_DIRTY_RECTS];
    int prev_count;
    bool need_full;
    bool hud_dirty;
    bool overlay_drawn;
} pvz_surface_t;

typedef struct {
    uint16_t first_frame;
    uint16_t frame_count;
    uint16_t fps_x10;
    uint16_t flags;
} pvz_anim_meta_t;

typedef struct {
    uint32_t data_offset;
    uint16_t w, h;
    int16_t ox, oy;
} pvz_frame_meta_t;

typedef struct {
    uint8_t *raw;
    size_t raw_size;
    uint32_t anim_count;
    uint32_t frame_count;
    pvz_anim_meta_t *anims;
    pvz_frame_meta_t *frames;
    const uint8_t *pixels;
    size_t pixels_size;
} pvz_atlas_t;

static pvz_atlas_t g_atlas;
static arcade_app_t g_app = ARCADE_APP_AB;
static uint16_t *g_bg;
static int g_bg_variant = -1; /* 0=day, 1=night, 2=main_menu */
static bool g_bg_loaded;
static bool g_in_menu;

static pvz_surface_t g_surfaces[2];
static int g_surf_idx;
static uint16_t *g_frame; /* Active render target (= g_surfaces[g_surf_idx].data) */
static uint16_t *g_top_hud;
static uint16_t *g_bot_hud;
static bool g_hud_cache_valid;
static pvz_rect_t g_cur_rects[PVZ_MAX_DIRTY_RECTS];
static int g_cur_rect_count;
static bool g_cur_overflow;
static int g_flush_y0, g_flush_y1;

static uint32_t g_last_hud_hash;
static uint32_t g_last_scene_hash;

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint8_t muted;
    uint8_t max_stage_cleared;
    uint16_t best_endless_wave;
    uint32_t checksum;
} pvz_persist_v1_t;

static arcade_persist_t g_persist;

static uint32_t persist_checksum(const arcade_persist_t *p)
{
    uint32_t h = 2166136261u;
    const uint8_t *b = (const uint8_t *)p;
    size_t n = offsetof(arcade_persist_t, checksum);
    for (size_t i = 0; i < n; ++i) {
        h = (h ^ b[i]) * 16777619u;
    }
    return h;
}

#ifdef CONFIG_PVZ
static uint32_t persist_checksum_v1(const pvz_persist_v1_t *p)
{
    uint32_t h = 2166136261u;
    h = (h ^ p->magic) * 16777619u;
    h = (h ^ p->seq) * 16777619u;
    h = (h ^ ((uint32_t)p->muted | ((uint32_t)p->max_stage_cleared << 8) |
              ((uint32_t)p->best_endless_wave << 16))) * 16777619u;
    return h;
}

static bool persist_valid_v1(const pvz_persist_v1_t *p)
{
    return p && p->magic == 0x50565A31u && p->muted <= 1u &&
           p->max_stage_cleared <= PVZ_STAGE_COUNT &&
           p->checksum == persist_checksum_v1(p);
}

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint8_t  muted;
    uint8_t  max_stage_cleared;
    uint16_t best_endless_wave;
    uint16_t fn_best_classic;
    uint16_t fn_best_zen;
    uint16_t fn_best_arcade;
    uint8_t  ab_stars[6];
    uint32_t ab_best_score;
    uint32_t checksum;
} arcade_persist_v2_t;

static uint32_t persist_checksum_v2(const arcade_persist_v2_t *p)
{
    uint32_t h = 2166136261u;
    const uint8_t *b = (const uint8_t *)p;
    size_t n = offsetof(arcade_persist_v2_t, checksum);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 16777619u;
    return h;
}

static bool persist_valid_v2(const arcade_persist_v2_t *p)
{
    if (!p || p->magic != 0x50565A32u || p->muted > 1u ||
        p->max_stage_cleared > PVZ_STAGE_COUNT) return false;
    for (int i = 0; i < 6; ++i) if (p->ab_stars[i] > 3u) return false;
    return p->checksum == persist_checksum_v2(p);
}

static bool persist_valid(const arcade_persist_t *p)
{
    if (!p || p->magic != 0x50565A33u || p->muted > 1u ||
        p->max_stage_cleared > PVZ_STAGE_COUNT || p->fn_blade_style >= FN_BLADE_COUNT) return false;
    for (int i = 0; i < 18; ++i) {
        if (p->ab_stars[i] > 3u) return false;
    }
    return p->checksum == persist_checksum(p);
}
#endif

static void persist_load(void)
{
    memset(&g_persist, 0, sizeof(g_persist));
    g_persist.magic = 0x50565A33u;
#ifdef CONFIG_PVZ
    static const uint16_t keys[2] = { CFG_PVZ_STATE_A, CFG_PVZ_STATE_B };
    arcade_persist_t best;
    bool have = false;
    for (int i = 0; i < 2; ++i) {
        arcade_persist_t tmp;
        if (syscfg_read(keys[i], &tmp, sizeof(tmp)) == (int)sizeof(tmp) && persist_valid(&tmp)) {
            if (!have || tmp.seq > best.seq) {
                best = tmp;
                have = true;
            }
        }
    }
    if (have) {
        g_persist = best;
        return;
    }
    arcade_persist_v2_t best2;
    bool have2 = false;
    for (int i = 0; i < 2; ++i) {
        arcade_persist_v2_t tmp2;
        if (syscfg_read(keys[i], &tmp2, sizeof(tmp2)) == (int)sizeof(tmp2) && persist_valid_v2(&tmp2)) {
            if (!have2 || tmp2.seq > best2.seq) {
                best2 = tmp2;
                have2 = true;
            }
        }
    }
    if (have2) {
        g_persist.seq = best2.seq;
        g_persist.muted = best2.muted;
        g_persist.max_stage_cleared = best2.max_stage_cleared;
        g_persist.best_endless_wave = best2.best_endless_wave;
        g_persist.fn_best_classic = best2.fn_best_classic;
        g_persist.fn_best_zen = best2.fn_best_zen;
        g_persist.fn_best_arcade = best2.fn_best_arcade;
        memcpy(g_persist.ab_stars, best2.ab_stars, 6);
        g_persist.ab_best_score = best2.ab_best_score;
        return;
    }
    pvz_persist_v1_t best1;
    bool have1 = false;
    for (int i = 0; i < 2; ++i) {
        pvz_persist_v1_t tmp1;
        if (syscfg_read(keys[i], &tmp1, sizeof(tmp1)) == (int)sizeof(tmp1) && persist_valid_v1(&tmp1)) {
            if (!have1 || tmp1.seq > best1.seq) {
                best1 = tmp1;
                have1 = true;
            }
        }
    }
    if (have1) {
        g_persist.seq = best1.seq;
        g_persist.muted = best1.muted;
        g_persist.max_stage_cleared = best1.max_stage_cleared;
        g_persist.best_endless_wave = best1.best_endless_wave;
    }
#endif
}

static void persist_save(void)
{
    g_persist.magic = 0x50565A33u;
    ++g_persist.seq;
    g_persist.checksum = persist_checksum(&g_persist);
#ifdef CONFIG_PVZ
    static const uint16_t keys[2] = { CFG_PVZ_STATE_A, CFG_PVZ_STATE_B };
    uint16_t key = keys[g_persist.seq & 1u];
    arcade_persist_t check;
    if (syscfg_write(key, &g_persist, sizeof(g_persist)) != (int)sizeof(g_persist) ||
        syscfg_read(key, &check, sizeof(check)) != (int)sizeof(check) ||
        memcmp(&check, &g_persist, sizeof(g_persist)) != 0) {
        printf("[PvZ] vm save failed key=%u\n", (unsigned)key);
    }
#endif
}

typedef struct {
    bool active;
    bool dragging;
    bool moved;
    bool from_shovel;
    bool was_same;
    int card_slot;
    int down_x, down_y;
    int cur_x, cur_y;
} pvz_touch_t;

static pvz_touch_t g_touch;

static lv_image_dsc_t g_img_dsc;
static lv_obj_t *g_root;
static lv_obj_t *g_image;
static lv_timer_t *g_timer;
static uint32_t g_last_tick;

static uint8_t *g_font_data;
static lv_font_t *g_font_sm;
static lv_font_t *g_font_md;
static lv_font_t *g_font_lg;

#ifdef CONFIG_PVZ
static bool g_boot_frame_done;
static uint32_t g_stat_start_ms;
static uint32_t g_stat_frames, g_stat_confirmed;
static unsigned g_alloc_failures;
static void *pvz_alloc(size_t size)
{
    void *ptr = malloc(size);
    if (!ptr) {
        ++g_alloc_failures;
        printf("[PvZ] alloc failed bytes=%u heap=%d\n", (unsigned)size, get_malloc_remain_heap_size());
    }
    return ptr;
}
static uint32_t g_stat_render_us;
static uint32_t g_stat_rot_us;
static uint32_t g_stat_wait_us;

static struct {
    OS_SEM wake, done;
    const uint16_t *src;
    uint32_t rot, wait;
    bool started, inflight, ok;
} g_presenter;

static void pvz_rotate_worker(void *arg)
{
    (void)arg;
    for (;;) {
        if (os_sem_pend(&g_presenter.wake, 0)) continue;
        g_presenter.rot = g_presenter.wait = 0;
        g_presenter.ok = fb_lcd_present_rgb565(0, (const uint8_t *)g_presenter.src,
                                               PVZ_W, PVZ_H,
                                               &g_presenter.rot, &g_presenter.wait) != 0;
        os_sem_post(&g_presenter.done);
    }
}

static bool start_presenter(void)
{
    if (g_presenter.started) return true;
    if (os_sem_create(&g_presenter.wake, 0)) return false;
    if (!os_sem_create(&g_presenter.done, 0)) {
        if (!thread_fork("pvz_rotate", 19, 2048, 0, NULL, pvz_rotate_worker, NULL)) {
            g_presenter.started = true;
            return true;
        }
        os_sem_del(&g_presenter.done, 0);
    }
    os_sem_del(&g_presenter.wake, 0);
    return false;
}

static bool drain_presenter(void)
{
    if (!g_presenter.inflight) return true;
    while (os_sem_pend(&g_presenter.done, 0)) {}
    g_presenter.inflight = false;
    g_stat_rot_us += g_presenter.rot;
    g_stat_wait_us += g_presenter.wait;
    return g_presenter.ok;
}

static bool submit_present(const uint16_t *src)
{
    if (g_surfaces[1].data && g_presenter.started) {
        g_presenter.src = src;
        if (!os_sem_post(&g_presenter.wake)) {
            g_presenter.inflight = true;
            return true;
        }
    }
    uint32_t rot = 0, wait = 0;
    bool ok = fb_lcd_present_rgb565(0, (const uint8_t *)src, PVZ_W, PVZ_H, &rot, &wait) != 0;
    g_stat_rot_us += rot;
    g_stat_wait_us += wait;
    return ok;
}
#else
#define pvz_alloc malloc
#endif

/* ============================================================================
 * Dirty-Rect Tracking & Fast RGB565 Primitives
 * ========================================================================== */

static inline void mark_all_full_redraw(void)
{
    g_surfaces[0].need_full = true;
    g_surfaces[1].need_full = true;
    g_surfaces[0].hud_dirty = true;
    g_surfaces[1].hud_dirty = true;
    g_surfaces[0].overlay_drawn = false;
    g_surfaces[1].overlay_drawn = false;
    g_hud_cache_valid = false;
}

static inline void mark_all_hud_dirty(void)
{
    g_surfaces[0].hud_dirty = true;
    g_surfaces[1].hud_dirty = true;
    g_hud_cache_valid = false;
}

static inline void record_flush_y(int y0, int y1)
{
    if (y0 < 0) y0 = 0;
    if (y1 > PVZ_H) y1 = PVZ_H;
    if (y0 < g_flush_y0) g_flush_y0 = y0;
    if (y1 > g_flush_y1) g_flush_y1 = y1;
}

static inline void record_dirty(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PVZ_W) x1 = PVZ_W;
    if (y1 > PVZ_H) y1 = PVZ_H;
    if (x0 >= x1 || y0 >= y1) return;
    record_flush_y(y0, y1);
    if (g_cur_rect_count < PVZ_MAX_DIRTY_RECTS) {
        g_cur_rects[g_cur_rect_count++] = (pvz_rect_t){
            (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1
        };
    } else {
        g_cur_overflow = true;
    }
}

static inline uint16_t rgb565(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t blend565(uint16_t dst, uint16_t src, uint8_t a)
{
    if (a >= 250) return src;
    if (a <= 4) return dst;
    unsigned inv = 255u - a;
    unsigned sr = (src >> 11) & 31u, sg = (src >> 5) & 63u, sb = src & 31u;
    unsigned dr = (dst >> 11) & 31u, dg = (dst >> 5) & 63u, db = dst & 31u;
    unsigned r = (sr * a + dr * inv + 127u) >> 8;
    unsigned g = (sg * a + dg * inv + 127u) >> 8;
    unsigned b = (sb * a + db * inv + 127u) >> 8;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t tint_flash(uint16_t c) { return blend565(c, 0xFFFFu, 130); }
static inline uint16_t tint_chill(uint16_t c) { return blend565(c, rgb565(90, 195, 255), 115); }
static inline uint16_t darken565(uint16_t c, unsigned num, unsigned den)
{
    unsigned r = (((c >> 11) & 31u) * num) / den;
    unsigned g = (((c >> 5) & 63u) * num) / den;
    unsigned b = ((c & 31u) * num) / den;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void fill_rect(int x, int y, int w, int h, uint16_t color, uint8_t alpha)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > PVZ_W ? PVZ_W : x + w;
    int y1 = y + h > PVZ_H ? PVZ_H : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    for (int py = y0; py < y1; ++py) {
        uint16_t *row = g_frame + py * PVZ_W;
        if (alpha >= 250) {
            for (int px = x0; px < x1; ++px) row[px] = color;
        } else {
            for (int px = x0; px < x1; ++px) row[px] = blend565(row[px], color, alpha);
        }
    }
}

static void draw_rect_border(int x, int y, int w, int h, int t, uint16_t color, uint8_t alpha)
{
    fill_rect(x, y, w, t, color, alpha);
    fill_rect(x, y + h - t, w, t, color, alpha);
    fill_rect(x, y + t, t, h - 2 * t, color, alpha);
    fill_rect(x + w - t, y + t, t, h - 2 * t, color, alpha);
}

/* Pure integer ellipse (zero sqrtf() per scanline!) */
static void fill_ellipse(int cx, int cy, int rx, int ry, uint16_t color, uint8_t alpha, bool track_dirty)
{
    if (rx <= 0 || ry <= 0) return;
    if (track_dirty) record_dirty(cx - rx, cy - ry, cx + rx + 1, cy + ry + 1);
    int y0 = cy - ry < 0 ? 0 : cy - ry;
    int y1 = cy + ry >= PVZ_H ? PVZ_H - 1 : cy + ry;
    int rx2 = rx * rx, ry2 = ry * ry;
    int64_t rhs = (int64_t)rx2 * (int64_t)ry2;
    int span = rx;
    for (int y = y0; y <= y1; ++y) {
        int dy = y - cy;
        int64_t rem = rhs - (int64_t)dy * (int64_t)dy * (int64_t)rx2;
        if (rem < 0) continue;
        int64_t lim = rem / (int64_t)ry2;
        while (span > 0 && (int64_t)span * span > lim) --span;
        while ((int64_t)(span + 1) * (span + 1) <= lim) ++span;
        int x0 = cx - span < 0 ? 0 : cx - span;
        int x1 = cx + span >= PVZ_W ? PVZ_W - 1 : cx + span;
        uint16_t *row = g_frame + y * PVZ_W;
        if (alpha == 112 || alpha == 115 || alpha == 110 || alpha == 118) {
            /* Ultra-fast 62.5% channel-clean darken shadow (0xC718 masks 3 LSBs per RGB565 channel) */
            for (int x = x0; x <= x1; ++x) {
                uint16_t d = row[x];
                row[x] = (uint16_t)(((d & 0xF7DEu) >> 1) + ((d & 0xC718u) >> 3));
            }
        } else {
            for (int x = x0; x <= x1; ++x) row[x] = blend565(row[x], color, alpha);
        }
    }
}

/* ============================================================================
 * Outlined MiSans Direct Renderer
 * ========================================================================== */

static uint32_t utf8_next(const char **p)
{
    const uint8_t *s = (const uint8_t *)(*p);
    if (!*s) return 0;
    uint32_t cp;
    if (s[0] < 0x80u) { cp = s[0]; *p += 1; }
    else if ((s[0] & 0xE0u) == 0xC0u && s[1]) {
        cp = ((uint32_t)(s[0] & 0x1Fu) << 6) | (s[1] & 0x3Fu); *p += 2;
    } else if ((s[0] & 0xF0u) == 0xE0u && s[1] && s[2]) {
        cp = ((uint32_t)(s[0] & 0x0Fu) << 12) | ((uint32_t)(s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu); *p += 3;
    } else if ((s[0] & 0xF8u) == 0xF0u && s[1] && s[2] && s[3]) {
        cp = ((uint32_t)(s[0] & 0x07u) << 18) | ((uint32_t)(s[1] & 0x3Fu) << 12) |
             ((uint32_t)(s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu); *p += 4;
    } else { cp = s[0]; *p += 1; }
    return cp;
}

static int measure_font_text(const lv_font_t *font, const char *text)
{
    if (!font || !text) return 0;
    int w = 0;
    const char *p = text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        const char *peek = p;
        uint32_t next = utf8_next(&peek);
        lv_font_glyph_dsc_t dsc;
        if (lv_font_get_glyph_dsc(font, &dsc, cp, next)) w += dsc.adv_w;
    }
    return w;
}

static void draw_font_raw(const lv_font_t *font, int x, int y, const char *text,
                          uint16_t color, bool center_in_w, int box_w)
{
    if (!font || !text || !g_frame) return;
    int pen_x = x;
    if (center_in_w) {
        int tw = measure_font_text(font, text);
        pen_x = x + (box_w - tw) / 2;
    }
    int base_y = y + font->line_height - font->base_line;
    const char *p = text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        const char *peek = p;
        uint32_t next = utf8_next(&peek);
        lv_font_glyph_dsc_t dsc;
        if (!lv_font_get_glyph_dsc(font, &dsc, cp, next)) continue;
        if (dsc.box_w > 0 && dsc.box_h > 0) {
            const lv_draw_buf_t *db = (const lv_draw_buf_t *)lv_font_get_glyph_bitmap(&dsc, NULL);
            if (db && db->data) {
                int gx0 = pen_x + dsc.ofs_x;
                int gy0 = base_y - dsc.box_h - dsc.ofs_y;
                uint32_t stride = db->header.stride ? db->header.stride : (uint32_t)dsc.box_w;
                for (int gy = 0; gy < dsc.box_h; ++gy) {
                    int dy = gy0 + gy;
                    if (dy < 0 || dy >= PVZ_H) continue;
                    const uint8_t *src = db->data + (size_t)gy * stride;
                    uint16_t *dst = g_frame + dy * PVZ_W;
                    for (int gx = 0; gx < dsc.box_w; ++gx) {
                        int dx = gx0 + gx;
                        if (dx < 0 || dx >= PVZ_W) continue;
                        uint8_t a = src[gx];
                        if (a > 8) dst[dx] = blend565(dst[dx], color, a);
                    }
                }
            }
            lv_font_glyph_release_draw_data(&dsc);
        }
        pen_x += dsc.adv_w;
    }
}

static void draw_outlined_text(const lv_font_t *font, int x, int y, const char *text,
                               uint16_t fg, uint16_t outline, bool center_in_w, int box_w)
{
    draw_font_raw(font, x - 1, y, text, outline, center_in_w, box_w);
    draw_font_raw(font, x + 1, y, text, outline, center_in_w, box_w);
    draw_font_raw(font, x, y - 1, text, outline, center_in_w, box_w);
    draw_font_raw(font, x, y + 1, text, outline, center_in_w, box_w);
    draw_font_raw(font, x + 1, y + 2, text, outline, center_in_w, box_w);
    draw_font_raw(font, x, y, text, fg, center_in_w, box_w);
}


/* ============================================================================
 * Asset Loader (8.3 SD filenames on WL83 + local dir on PC)
 * ========================================================================== */

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static bool valid_background_header(const uint8_t *hdr, uint32_t expect_scenes)
{
    return !memcmp(hdr, "PVZB", 4) && rd_le32(hdr + 4) == 1 && rd_le32(hdr + 8) == expect_scenes &&
           rd_le32(hdr + 12) == PVZ_W && rd_le32(hdr + 16) == PVZ_H;
}

static bool validate_pvzm_file(const uint8_t *raw, size_t available, size_t len,
                               uint32_t expect_bgm, uint32_t expect_sfx, bool allow_v1)
{
    if (available < 52 || len > 1536u * 1024u || memcmp(raw, "PVZM", 4) ||
        rd_le32(raw + 8) != 16000u || rd_le32(raw + 12) != expect_bgm) {
        return false;
    }
    uint32_t ver = rd_le32(raw + 4);
    uint32_t total_tracks = expect_bgm;
    size_t hdr_base = 16u;
    if (ver == 2u) {
        if (available < 20u || rd_le32(raw + 16) != expect_sfx) return false;
        total_tracks = expect_bgm + expect_sfx;
        hdr_base = 20u;
    } else if (!allow_v1 || ver != 1u) {
        return false;
    }
    size_t header = hdr_base + (size_t)total_tracks * 12u;
    if (available < header || len <= header) return false;
    size_t payload = len - header;
    const uint8_t *p = raw + hdr_base;
    for (uint32_t i = 0; i < total_tracks; ++i, p += 12) {
        size_t off = rd_le32(p), blen = rd_le32(p + 4), scnt = rd_le32(p + 8);
        if (!blen || !scnt || scnt > blen * 2u || off > payload || blen > payload - off) return false;
    }
    return true;
}

static bool validate_pvzs_file(const uint8_t *raw, size_t available, size_t len, uint32_t expect_anims)
{
    if (available < 16 || len > 5 * 1024 * 1024 ||
        memcmp(raw, "PVZS", 4) || rd_le32(raw + 4) != 1) return false;
    uint32_t anims = rd_le32(raw + 8), frames = rd_le32(raw + 12);
    if (anims != expect_anims || !frames || frames > 1024) return false;
    size_t header = 16u + anims * 8u + frames * 12u;
    if (header > available || header >= len) return false;
    const uint8_t *p = raw + 16;
    for (uint32_t i = 0; i < anims; ++i, p += 8) {
        unsigned count = rd_le16(p + 2);
        if (!count || rd_le16(p) + count > frames) return false;
    }
    size_t payload = len - header;
    for (uint32_t i = 0; i < frames; ++i, p += 12) {
        size_t offset = rd_le32(p), w = rd_le16(p + 4), h = rd_le16(p + 6);
        if (!w || !h || offset > payload || w * h > (payload - offset) / 3u) return false;
    }
    return true;
}

/* The largest metadata table fits in the existing USB chunk. Validate it
 * before replacing a live file, and again on load for manually copied cards. */
bool pvz_validate_art(const char *name, const uint8_t *raw, size_t available, size_t len)
{
    if (!raw || !name || available > len) return false;
    if (!strcmp(name, "ab_bg.bin")) {
        return available >= 20 && len == 20u + PVZ_FRAME_BYTES && valid_background_header(raw, 1u);
    }
    if (!strcmp(name, "ab_bgm.bin")) {
        return validate_pvzm_file(raw, available, len, 1u, 12u, false);
    }
    if (!strcmp(name, "ab_spr.bin")) {
        return validate_pvzs_file(raw, available, len, AB_ANIM_COUNT);
    }
    return false;
}

static bool read_exact_file(FILE *fp, void *dst, size_t len)
{
    uint8_t *out = (uint8_t *)dst;
    size_t total = 0;
    while (total < len) {
        size_t want = len - total;
#ifdef CONFIG_PVZ
        if (want > 32768u) want = 32768u;
        int got = fread(out + total, 1, (u32)want, fp);
        if (got <= 0 || (size_t)got > want) return false;
        total += (size_t)got;
#else
        size_t got = fread(out + total, 1, want, fp);
        if (got == 0 || got > want) return false;
        total += got;
#endif
    }
    return true;
}

#ifdef CONFIG_PVZ
static void wait_sd_ready_once(void)
{
    static bool waited = false;
    if (waited || storage_device_ready()) { waited = true; return; }
    for (int i = 0; i < 60; ++i) {
        if (storage_device_ready()) break;
        os_time_dly(3);
    }
    waited = true;
}
#endif

static uint8_t *load_file_bytes(const char *sd_name, const char *pc_name, size_t max_bytes, size_t *out_len)
{
    FILE *fp = NULL;
#ifdef CONFIG_PVZ
    (void)pc_name;
    wait_sd_ready_once();
    bool locked = false;
    if (storage_device_ready()) {
        uint32_t gen = codex_sd0_generation();
        if (codex_sd0_font_lock(gen)) {
            locked = true;
            char path[112];
            snprintf(path, sizeof(path), "%spvz/%s", codex_sd_root_path(), sd_name);
            fp = fopen(path, "r");
            if (!fp) { codex_sd0_font_unlock(); locked = false; }
        }
    }
    if (!fp) {
        char flash_path[96];
        snprintf(flash_path, sizeof(flash_path), "mnt/sdfile/res/cfg/%s", sd_name);
        fp = fopen(flash_path, "r");
    }
    if (!fp) return NULL;
    long length = (long)flen(fp);
#else
    char path[256];
    const char *names[2] = { sd_name, pc_name ? pc_name : sd_name };
    const char *prefixes[] = { "", "assets/", "firmware/codex_pet/pvz/assets/", "../../firmware/codex_pet/pvz/assets/" };
    for (unsigned n = 0; n < 2 && !fp; ++n) {
        for (unsigned i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
            snprintf(path, sizeof(path), "%s%s", prefixes[i], names[n]);
            fp = fopen(path, "rb");
            if (fp) break;
        }
    }
    if (!fp) return NULL;
    long length = (fseek(fp, 0, SEEK_END) == 0) ? ftell(fp) : -1;
    if (length >= 0 && fseek(fp, 0, SEEK_SET) != 0) length = -1;
#endif
    uint8_t *buf = NULL;
    if (length >= 8 && (size_t)length <= max_bytes) {
        buf = (uint8_t *)pvz_alloc((size_t)length);
        if (buf && !read_exact_file(fp, buf, (size_t)length)) {
            free(buf);
            buf = NULL;
        }
    }
    fclose(fp);
#ifdef CONFIG_PVZ
    if (locked) codex_sd0_font_unlock();
#endif
    if (buf && out_len) *out_len = (size_t)length;
    return buf;
}


static void load_single_bg(const char *sd_name, const char *pc_name, uint16_t fallback_c)
{
    if (!g_bg) return;
    g_bg_loaded = false;
    g_bg_variant = -1;
    mark_all_full_redraw();

    FILE *fp = NULL;
#ifdef CONFIG_PVZ
    (void)pc_name;
    wait_sd_ready_once();
    bool locked = false;
    if (storage_device_ready()) {
        uint32_t gen = codex_sd0_generation();
        if (codex_sd0_font_lock(gen)) {
            locked = true;
            char path[112];
            snprintf(path, sizeof(path), "%spvz/%s", codex_sd_root_path(), sd_name);
            fp = fopen(path, "r");
            if (!fp) { codex_sd0_font_unlock(); locked = false; }
        }
    }
#else
    char path[256];
    const char *names[2] = { sd_name, pc_name ? pc_name : sd_name };
    const char *prefixes[] = { "", "assets/", "firmware/codex_pet/pvz/assets/", "../../firmware/codex_pet/pvz/assets/" };
    for (unsigned n = 0; n < 2 && !fp; ++n) {
        for (unsigned i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
            snprintf(path, sizeof(path), "%s%s", prefixes[i], names[n]);
            fp = fopen(path, "rb");
            if (fp) break;
        }
    }
#endif
    if (fp) {
        uint8_t hdr[20];
        if (read_exact_file(fp, hdr, sizeof(hdr)) && valid_background_header(hdr, 1u) &&
            read_exact_file(fp, g_bg, PVZ_FRAME_BYTES)) {
            g_bg_loaded = true;
        }
        fclose(fp);
    }
#ifdef CONFIG_PVZ
    if (locked) codex_sd0_font_unlock();
#endif
    if (!g_bg_loaded) {
        for (size_t i = 0; i < (size_t)PVZ_W * (size_t)PVZ_H; ++i) g_bg[i] = fallback_c;
    }
}

static void free_atlas(void)
{
    free(g_atlas.raw);
    free(g_atlas.anims);
    free(g_atlas.frames);
    memset(&g_atlas, 0, sizeof(g_atlas));
}

static void load_sprites_from(const char *sd_name, const char *pc_name, const char *val_name)
{
    free_atlas();
    size_t len = 0;
    uint8_t *raw = load_file_bytes(sd_name, pc_name, 5 * 1024 * 1024, &len);
    if (!pvz_validate_art(val_name, raw, len, len)) { free(raw); return; }
    uint32_t anim_cnt = rd_le32(raw + 8);
    uint32_t frame_cnt = rd_le32(raw + 12);
    size_t hdr_bytes = 16u + (size_t)anim_cnt * 8u + (size_t)frame_cnt * 12u;
    pvz_anim_meta_t *anims = (pvz_anim_meta_t *)pvz_alloc(anim_cnt * sizeof(*anims));
    pvz_frame_meta_t *frames = (pvz_frame_meta_t *)pvz_alloc(frame_cnt * sizeof(*frames));
    if (!anims || !frames) { free(anims); free(frames); free(raw); return; }
    const uint8_t *p = raw + 16;
    for (uint32_t i = 0; i < anim_cnt; ++i, p += 8) {
        anims[i].first_frame = rd_le16(p);
        anims[i].frame_count = rd_le16(p + 2);
        anims[i].fps_x10 = rd_le16(p + 4);
        anims[i].flags = rd_le16(p + 6);
    }
    size_t payload_sz = len - hdr_bytes;
    for (uint32_t i = 0; i < frame_cnt; ++i, p += 12) {
        frames[i].data_offset = rd_le32(p);
        frames[i].w = rd_le16(p + 4);
        frames[i].h = rd_le16(p + 6);
        frames[i].ox = (int16_t)rd_le16(p + 8);
        frames[i].oy = (int16_t)rd_le16(p + 10);
    }
    g_atlas.raw = raw;
    g_atlas.raw_size = len;
    g_atlas.anim_count = anim_cnt;
    g_atlas.frame_count = frame_cnt;
    g_atlas.anims = anims;
    g_atlas.frames = frames;
    g_atlas.pixels = raw + hdr_bytes;
    g_atlas.pixels_size = payload_sz;
}

static void load_fonts(void)
{
    size_t len = 0;
    uint8_t *data = load_file_bytes("pvz_misans.ttf", "misans.ttf", 2 * 1024 * 1024, &len);
    if (!data) data = load_file_bytes("misans.ttf", "misans.ttf", 12 * 1024 * 1024, &len);
#ifndef CONFIG_PVZ
    if (!data) {
        const char *cands[] = {
            "misans.ttf",
            "../../output/aquarium_sd/aquarium/misans.ttf",
            "../../output/ID-studio/MiSans-Medium.ttf",
            "/System/Library/Fonts/Supplemental/Arial Unicode.ttf"
        };
        for (unsigned i = 0; i < sizeof(cands) / sizeof(cands[0]); ++i) {
            FILE *fp = fopen(cands[i], "rb");
            if (!fp) continue;
            fseek(fp, 0, SEEK_END);
            long sz = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            if (sz > 1000 && sz < 16 * 1024 * 1024) {
                data = (uint8_t *)pvz_alloc((size_t)sz);
                if (data && fread(data, 1, (size_t)sz, fp) == (size_t)sz) {
                    len = (size_t)sz;
                    fclose(fp);
                    break;
                }
                free(data);
                data = NULL;
            }
            fclose(fp);
        }
    }
#endif
    if (data && len > 0) {
        g_font_data = data;
        g_font_sm = lv_tiny_ttf_create_data(data, len, 15);
        g_font_md = lv_tiny_ttf_create_data(data, len, 19);
        g_font_lg = lv_tiny_ttf_create_data(data, len, 26);
    }
}

/* ============================================================================
 * Fast-Path RGB565 + A8 Sprite Blitter
 * ========================================================================== */

enum { BLIT_NORMAL = 0, BLIT_FLASH = 1, BLIT_CHILL = 2, BLIT_DIM = 3, BLIT_RED = 4 };

uint16_t *arcade_frame(void) { return g_frame; }
uint16_t *arcade_bg(void) { return g_bg; }
void arcade_record_dirty(int x0, int y0, int x1, int y1) { record_dirty(x0, y0, x1, y1); }
void arcade_record_flush_y(int y0, int y1) { record_flush_y(y0, y1); }
void arcade_mark_full_redraw(void) { mark_all_full_redraw(); }
uint16_t arcade_rgb565(int r, int g, int b) { return rgb565(r, g, b); }
uint16_t arcade_blend565(uint16_t dst, uint16_t src, uint8_t alpha) { return blend565(dst, src, alpha); }
void arcade_fill_rect(int x, int y, int w, int h, uint16_t color, uint8_t alpha) { fill_rect(x, y, w, h, color, alpha); }
void arcade_draw_rect_border(int x, int y, int w, int h, int t, uint16_t color, uint8_t alpha) { draw_rect_border(x, y, w, h, t, color, alpha); }
void arcade_fill_ellipse(int cx, int cy, int rx, int ry, uint16_t color, uint8_t alpha, bool track_dirty) { fill_ellipse(cx, cy, rx, ry, color, alpha, track_dirty); }

void arcade_fill_round_rect(int x, int y, int w, int h, int rad, uint16_t color, uint8_t alpha)
{
    if (!g_frame || w <= 0 || h <= 0) return;
    if (rad < 0) rad = 0;
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;
    int r2 = rad * rad;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h > PVZ_H ? PVZ_H : y + h;
    for (int py = y0; py < y1; ++py) {
        int ly = py - y;
        int dy = (ly < rad) ? (rad - 1 - ly) : (ly >= h - rad ? (ly - (h - rad)) : 0);
        int inset = 0;
        if (dy > 0) {
            int dy2 = dy * dy;
            while (inset < rad) {
                int dx = rad - 1 - inset;
                if (dx * dx + dy2 <= r2) break;
                ++inset;
            }
        }
        int x0 = x + inset;
        int x1 = x + w - inset;
        if (x0 < 0) x0 = 0;
        if (x1 > PVZ_W) x1 = PVZ_W;
        if (x0 >= x1) continue;
        uint16_t *row = g_frame + py * PVZ_W;
        if (alpha >= 250) {
            for (int px = x0; px < x1; ++px) row[px] = color;
        } else {
            for (int px = x0; px < x1; ++px) row[px] = blend565(row[px], color, alpha);
        }
    }
}

void arcade_draw_round_rect_border(int x, int y, int w, int h, int rad, int t, uint16_t color, uint8_t alpha)
{
    if (!g_frame || w <= 0 || h <= 0 || t <= 0) return;
    if (rad < 0) rad = 0;
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;
    int irad = rad > t ? (rad - t) : 0;
    int r2 = rad * rad;
    int ir2 = irad * irad;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h > PVZ_H ? PVZ_H : y + h;
    for (int py = y0; py < y1; ++py) {
        int ly = py - y;
        int ody = (ly < rad) ? (rad - 1 - ly) : (ly >= h - rad ? (ly - (h - rad)) : 0);
        int oin = 0;
        if (ody > 0) {
            int ody2 = ody * ody;
            while (oin < rad && (rad - 1 - oin) * (rad - 1 - oin) + ody2 > r2) ++oin;
        }
        int ox0 = x + oin;
        int ox1 = x + w - oin;
        bool in_band = (ly >= t && ly < h - t);
        int ix0 = ox1, ix1 = ox0;
        if (in_band) {
            int ily = ly - t;
            int ih = h - 2 * t;
            int idy = (ily < irad) ? (irad - 1 - ily) : (ily >= ih - irad ? (ily - (ih - irad)) : 0);
            int iin = 0;
            if (idy > 0) {
                int idy2 = idy * idy;
                while (iin < irad && (irad - 1 - iin) * (irad - 1 - iin) + idy2 > ir2) ++iin;
            }
            ix0 = x + t + iin;
            ix1 = x + w - t - iin;
        }
        uint16_t *row = g_frame + py * PVZ_W;
        if (!in_band || ix0 >= ix1) {
            int a = ox0 < 0 ? 0 : ox0;
            int b = ox1 > PVZ_W ? PVZ_W : ox1;
            for (int px = a; px < b; ++px) {
                row[px] = (alpha >= 250) ? color : blend565(row[px], color, alpha);
            }
        } else {
            int a0 = ox0 < 0 ? 0 : ox0;
            int b0 = ix0 > PVZ_W ? PVZ_W : ix0;
            for (int px = a0; px < b0; ++px) {
                row[px] = (alpha >= 250) ? color : blend565(row[px], color, alpha);
            }
            int a1 = ix1 < 0 ? 0 : ix1;
            int b1 = ox1 > PVZ_W ? PVZ_W : ox1;
            for (int px = a1; px < b1; ++px) {
                row[px] = (alpha >= 250) ? color : blend565(row[px], color, alpha);
            }
        }
    }
}

void arcade_draw_line_thick(int x0, int y0, int x1, int y1, int rad, uint16_t color, uint8_t alpha, bool track_dirty)
{
    if (!g_frame) return;
    if (rad < 1) rad = 1;
    int minx = (x0 < x1 ? x0 : x1) - rad;
    int maxx = (x0 > x1 ? x0 : x1) + rad;
    int miny = (y0 < y1 ? y0 : y1) - rad;
    int maxy = (y0 > y1 ? y0 : y1) + rad;
    if (track_dirty) record_dirty(minx, miny, maxx + 1, maxy + 1);

    if (rad <= 1) {
        int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        int cx = x0, cy = y0;
        for (;;) {
            if (cx >= 0 && cx < PVZ_W && cy >= 0 && cy < PVZ_H) {
                uint16_t *p = &g_frame[cy * PVZ_W + cx];
                *p = (alpha >= 250) ? color : blend565(*p, color, alpha);
            }
            if (cx == x1 && cy == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; cx += sx; }
            if (e2 <= dx) { err += dx; cy += sy; }
        }
        return;
    }

    int cy0 = miny < 0 ? 0 : miny;
    int cy1 = maxy >= PVZ_H ? PVZ_H - 1 : maxy;
    int cx0 = minx < 0 ? 0 : minx;
    int cx1 = maxx >= PVZ_W ? PVZ_W - 1 : maxx;
    if (cx0 > cx1 || cy0 > cy1) return;

    int64_t vx = (int64_t)(x1 - x0);
    int64_t vy = (int64_t)(y1 - y0);
    int64_t len2 = vx * vx + vy * vy;
    int64_t r2 = (int64_t)rad * (int64_t)rad;

    for (int py = cy0; py <= cy1; ++py) {
        /* Narrow horizontal span around line x(py) for speed on diagonal blades */
        int sx0 = cx0, sx1 = cx1;
        if (vy != 0) {
            int x_at = x0 + (int)(((int64_t)(py - y0) * vx) / vy);
            int margin = rad + (int)((abs((int)vx) * (rad + 2)) / (abs((int)vy) + 1)) + 2;
            if (x_at - margin > sx0) sx0 = x_at - margin;
            if (x_at + margin < sx1) sx1 = x_at + margin;
        }
        if (sx0 > sx1) continue;
        uint16_t *row = g_frame + py * PVZ_W;
        int64_t wy = (int64_t)(py - y0);
        for (int px = sx0; px <= sx1; ++px) {
            int64_t wx = (int64_t)(px - x0);
            int64_t d2;
            if (len2 == 0) {
                d2 = wx * wx + wy * wy;
            } else {
                int64_t dot = wx * vx + wy * vy;
                if (dot <= 0) {
                    d2 = wx * wx + wy * wy;
                } else if (dot >= len2) {
                    int64_t ux = (int64_t)(px - x1), uy = (int64_t)(py - y1);
                    d2 = ux * ux + uy * uy;
                } else {
                    /* Perpendicular distance squared: (wx*vy - wy*vx)^2 / len2 */
                    int64_t cross = wx * vy - wy * vx;
                    d2 = (cross * cross) / len2;
                }
            }
            if (d2 <= r2) {
                row[px] = (alpha >= 250) ? color : blend565(row[px], color, alpha);
            }
        }
    }
}

void arcade_draw_filled_poly4(const int xs[4], const int ys[4], uint16_t color, uint8_t alpha, bool track_dirty)
{
    if (!g_frame) return;
    int minx = xs[0], maxx = xs[0], miny = ys[0], maxy = ys[0];
    for (int k = 1; k < 4; ++k) {
        if (xs[k] < minx) minx = xs[k];
        if (xs[k] > maxx) maxx = xs[k];
        if (ys[k] < miny) miny = ys[k];
        if (ys[k] > maxy) maxy = ys[k];
    }
    if (track_dirty) record_dirty(minx, miny, maxx + 1, maxy + 1);
    int y0 = miny < 0 ? 0 : miny;
    int y1 = maxy >= PVZ_H ? PVZ_H - 1 : maxy;
    for (int py = y0; py <= y1; ++py) {
        int lx = PVZ_W, rx = -1;
        for (int k = 0; k < 4; ++k) {
            int n = (k + 1) & 3;
            int ya = ys[k], yb = ys[n];
            if ((ya <= py && yb >= py) || (yb <= py && ya >= py)) {
                int xa = xs[k], xb = xs[n];
                int ix;
                if (ya == yb) {
                    if (xa < lx) lx = xa;
                    if (xb < lx) lx = xb;
                    if (xa > rx) rx = xa;
                    if (xb > rx) rx = xb;
                    continue;
                }
                ix = xa + (int)(((int64_t)(py - ya) * (int64_t)(xb - xa)) / (int64_t)(yb - ya));
                if (ix < lx) lx = ix;
                if (ix > rx) rx = ix;
            }
        }
        if (lx < 0) lx = 0;
        if (rx >= PVZ_W) rx = PVZ_W - 1;
        if (lx > rx) continue;
        uint16_t *row = g_frame + py * PVZ_W;
        if (alpha >= 250) {
            for (int px = lx; px <= rx; ++px) row[px] = color;
        } else {
            for (int px = lx; px <= rx; ++px) row[px] = blend565(row[px], color, alpha);
        }
    }
}

bool arcade_blit_frame(int anim_id, int frame_idx, int ax, int ay, uint8_t extra_alpha, bool track_dirty)
{
    if (!g_atlas.raw || anim_id < 0 || (uint32_t)anim_id >= g_atlas.anim_count) return false;
    const pvz_anim_meta_t *a = &g_atlas.anims[anim_id];
    if (!a->frame_count) return false;
    int idx = frame_idx % (int)a->frame_count;
    if (idx < 0) idx += (int)a->frame_count;
    uint32_t fi = a->first_frame + (uint32_t)idx;
    if (fi >= g_atlas.frame_count) return false;

    const pvz_frame_meta_t *fm = &g_atlas.frames[fi];
    const uint8_t *src = g_atlas.pixels + fm->data_offset;
    int dx0 = ax + fm->ox;
    int dy0 = ay + fm->oy;
    int w = fm->w, h = fm->h;

    int sx0 = 0, sy0 = 0, sx1 = w, sy1 = h;
    if (dx0 < 0) { sx0 = -dx0; dx0 = 0; }
    if (dy0 < 0) { sy0 = -dy0; dy0 = 0; }
    if (dx0 + (sx1 - sx0) > PVZ_W) sx1 = sx0 + (PVZ_W - dx0);
    if (dy0 + (sy1 - sy0) > PVZ_H) sy1 = sy0 + (PVZ_H - dy0);
    if (sx0 >= sx1 || sy0 >= sy1) return true;

    int span = sx1 - sx0;
    if (track_dirty) record_dirty(dx0, dy0, dx0 + span, dy0 + (sy1 - sy0));

    if (extra_alpha == 255) {
        for (int sy = sy0; sy < sy1; ++sy) {
            uint16_t *dst_row = g_frame + (dy0 + (sy - sy0)) * PVZ_W + dx0;
            const uint8_t *srow = src + ((size_t)sy * (size_t)w + (size_t)sx0) * 3u;
            for (int i = 0; i < span; ++i, srow += 3) {
                uint8_t al = srow[2];
                if (al == 0) continue;
                uint16_t c = (uint16_t)((uint16_t)srow[0] | ((uint16_t)srow[1] << 8));
                if (al >= 250) dst_row[i] = c;
                else if (al > 6) dst_row[i] = blend565(dst_row[i], c, al);
            }
        }
    } else {
        for (int sy = sy0; sy < sy1; ++sy) {
            uint16_t *dst_row = g_frame + (dy0 + (sy - sy0)) * PVZ_W + dx0;
            const uint8_t *srow = src + ((size_t)sy * (size_t)w + (size_t)sx0) * 3u;
            for (int i = 0; i < span; ++i, srow += 3) {
                uint8_t al = srow[2];
                if (al <= 6) continue;
                uint16_t c = (uint16_t)((uint16_t)srow[0] | ((uint16_t)srow[1] << 8));
                al = (uint8_t)(((unsigned)al * extra_alpha) >> 8);
                dst_row[i] = blend565(dst_row[i], c, al);
            }
        }
    }
    return true;
}

static const lv_font_t *arcade_font_tier(int tier)
{
    if (tier >= 2) return g_font_lg ? g_font_lg : (g_font_md ? g_font_md : g_font_sm);
    if (tier == 1) return g_font_md ? g_font_md : g_font_sm;
    return g_font_sm ? g_font_sm : g_font_md;
}

void arcade_draw_text(int tier, int x, int y, const char *text, uint16_t fg, uint16_t outline, bool center, int box_w)
{
    draw_outlined_text(arcade_font_tier(tier), x, y, text, fg, outline, center, box_w);
}

void arcade_draw_text_raw(int tier, int x, int y, const char *text, uint16_t color, bool center, int box_w)
{
    draw_font_raw(arcade_font_tier(tier), x, y, text, color, center, box_w);
}

uint8_t *arcade_load_asset_bytes(const char *sd_rel, const char *pc_name, size_t max_bytes, size_t *out_len)
{
    return load_file_bytes(sd_rel, pc_name, max_bytes, out_len);
}

arcade_persist_t *arcade_persist(void) { return &g_persist; }
void arcade_persist_save(void) { persist_save(); }
void arcade_toggle_mute(void) { pvz_toggle_mute(); }
arcade_app_t arcade_current_app(void) { return g_app; }

/* ============================================================================
 * Official Main Menu + Official In-Game HUD + Tombstone Pause / Victory / Lose
 * ========================================================================== */


static void render_scene_into(pvz_surface_t *surf)
{
    if (!surf || !surf->data || !g_bg) return;
    g_frame = surf->data;
    g_cur_rect_count = 0;
    g_cur_overflow = false;
    g_flush_y0 = PVZ_H;
    g_flush_y1 = 0;

    if (ab_is_static_idle()) {
        if (surf->overlay_drawn && !surf->need_full) return;
        memcpy(g_frame, g_bg, PVZ_FRAME_BYTES);
        ab_render(true);
        surf->need_full = false;
        surf->overlay_drawn = true;
        surf->prev_count = 0;
        record_flush_y(0, PVZ_H);
        return;
    }
    uint32_t hud_hash = ab_hud_hash();
    if (hud_hash != g_last_hud_hash) {
        g_last_hud_hash = hud_hash;
        mark_all_hud_dirty();
    }
    if (surf->need_full || surf->overlay_drawn) {
        memcpy(g_frame, g_bg, PVZ_FRAME_BYTES);
        record_flush_y(0, PVZ_H);
        surf->need_full = false;
        surf->overlay_drawn = false;
        surf->prev_count = 0;
        surf->hud_dirty = true;
    } else {
        for (int i = 0; i < surf->prev_count; ++i) {
            const pvz_rect_t *r = &surf->prev[i];
            int x0 = r->x0 < 0 ? 0 : r->x0;
            int y0 = r->y0 < 0 ? 0 : r->y0;
            int x1 = r->x1 > PVZ_W ? PVZ_W : r->x1;
            int y1 = r->y1 > PVZ_H ? PVZ_H : r->y1;
            if (x1 <= x0 || y1 <= y0) continue;
            record_flush_y(y0, y1);
            size_t row_bytes = (size_t)(x1 - x0) * sizeof(uint16_t);
            for (int y = y0; y < y1; ++y) {
                const uint16_t *src = (g_hud_cache_valid && g_top_hud && y < PVZ_TOP_HUD_H) ? g_top_hud : g_bg;
                memcpy(g_frame + y * PVZ_W + x0, src + y * PVZ_W + x0, row_bytes);
            }
        }
    }
    if (!g_hud_cache_valid && g_top_hud) {
        memcpy(g_frame, g_bg, (size_t)PVZ_W * (size_t)PVZ_TOP_HUD_H * sizeof(uint16_t));
        ab_render_hud();
        memcpy(g_top_hud, g_frame, (size_t)PVZ_W * (size_t)PVZ_TOP_HUD_H * sizeof(uint16_t));
        g_hud_cache_valid = true;
        surf->hud_dirty = false;
        record_flush_y(0, PVZ_TOP_HUD_H);
    } else if (surf->hud_dirty && g_hud_cache_valid && g_top_hud) {
        memcpy(g_frame, g_top_hud, (size_t)PVZ_W * (size_t)PVZ_TOP_HUD_H * sizeof(uint16_t));
        surf->hud_dirty = false;
        record_flush_y(0, PVZ_TOP_HUD_H);
    }
    ab_render(false);
    if (g_cur_overflow) {
        surf->need_full = true;
        surf->prev_count = 0;
    } else {
        memcpy(surf->prev, g_cur_rects, (size_t)g_cur_rect_count * sizeof(pvz_rect_t));
        surf->prev_count = g_cur_rect_count;
    }
}

void pvz_tap(int x, int y)
{
    ab_pointer_down(x, y);
    ab_pointer_up(x, y);
}

void pvz_pointer_down(int x, int y) { ab_pointer_down(x, y); }
void pvz_pointer_move(int x, int y) { ab_pointer_move(x, y); }
void pvz_pointer_up(int x, int y) { ab_pointer_up(x, y); }
void pvz_pointer_cancel(void) { ab_pointer_cancel(); }
static void on_canvas_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESS_LOST) {
        pvz_pointer_cancel();
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt = {0, 0};
    lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED) pvz_pointer_down((int)pt.x, (int)pt.y);
    else if (code == LV_EVENT_PRESSING) pvz_pointer_move((int)pt.x, (int)pt.y);
    else if (code == LV_EVENT_RELEASED) pvz_pointer_up((int)pt.x, (int)pt.y);
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
#ifdef CONFIG_PVZ
    if (pvz_usb_busy()) {
        g_last_tick = lv_tick_get();
        return;
    }
#endif
    uint32_t now = lv_tick_get();
    uint32_t dt = now - g_last_tick;
    g_last_tick = now;
    if (dt > 80u) dt = 80u;
    pvz_step(dt);
}

/* ============================================================================
 * Public Lifecycle API
 * ========================================================================== */


void arcade_switch_app(arcade_app_t next)
{
    (void)next;
#ifdef CONFIG_PVZ
    drain_presenter();
#endif
    memset(&g_touch, 0, sizeof(g_touch));
    g_touch.card_slot = -1;
    ab_leave();
    free_atlas();
    pvz_sound_unload_bgm();

    g_app = ARCADE_APP_AB;
    g_bg_variant = -1;
    g_bg_loaded = false;
    g_last_hud_hash = 0;
    g_last_scene_hash = 0xFFFFFFFFu;

    load_single_bg("ab_bg.bin", "ab_bg.bin", rgb565(92, 168, 228));
    load_sprites_from("ab_spr.bin", "ab_sprites.bin", "ab_spr.bin");
    pvz_sound_load_pack("pvz/ab_bgm.bin", "ab_bgm.bin");
    ab_enter();
    mark_all_full_redraw();
#ifdef CONFIG_PVZ
    printf("[AngryBirds] enter bg=%d atlas=%u/%u heap=%d\n",
           (int)g_bg_loaded, (unsigned)g_atlas.anim_count,
           (unsigned)g_atlas.frame_count, get_malloc_remain_heap_size());
#endif
}

void pvz_step(uint32_t dt_ms)
{
    ab_step(dt_ms);
    pvz_sound_poll();
#ifdef CONFIG_PVZ
    int idx = g_surfaces[1].data ? g_surf_idx : 0;
    pvz_surface_t *surf = &g_surfaces[idx];
    uint32_t t0 = get_system_us();
    render_scene_into(surf);
    uint32_t ren_us = get_system_us() - t0;

    bool changed = g_flush_y0 < g_flush_y1;
    if (changed) {
        g_stat_render_us += ren_us;
        uint8_t *beg = (uint8_t *)(surf->data + g_flush_y0 * PVZ_W);
        uint32_t len = (uint32_t)(g_flush_y1 - g_flush_y0) * (uint32_t)PVZ_W * 2u;
        DcuFlushRegion((u32 *)beg, len);
    }

    bool presented = false;
    bool previous_ok = drain_presenter();
    /* Snapshot while the worker is idle. An in-flight swap can be counted
     * in the following interval without racing the display task. */
    uint32_t confirmed = fb_lcd_aquarium_confirmed();
    if (g_boot_frame_done) {
        if (!changed && previous_ok) {
            /* Confirm the last pending swap without rotating another frame. */
            fb_lcd_pvz_finish_present();
            presented = true;
        } else {
            ++g_stat_frames;
            presented = submit_present(surf->data);
            if (g_surfaces[1].data && presented) g_surf_idx ^= 1;
            if (!presented) {
                surf->need_full = true;
                g_img_dsc.data = (const uint8_t *)surf->data;
            }
        }
    } else {
        g_img_dsc.data = (const uint8_t *)surf->data;
    }

    uint32_t now_ms = lv_tick_get();
    if (now_ms - g_stat_start_ms >= 5000u) {
        uint32_t span = now_ms - g_stat_start_ms;
        unsigned f = g_stat_frames ? g_stat_frames : 1u;
        unsigned fps10 = (unsigned)((uint64_t)(confirmed - g_stat_confirmed) * 10000u / span);
        g_stat_confirmed = confirmed;
        printf("[PvZ] steady fps=%u.%u ren=%uus rot=%uus wait=%uus app=%d art=%d/%d heap=%d alloc_fail=%u\n",
               fps10 / 10u, fps10 % 10u,
               (unsigned)(g_stat_render_us / f),
               (unsigned)(g_stat_rot_us / f),
               (unsigned)(g_stat_wait_us / f),
               (int)g_app, (int)g_bg_loaded,
               (g_atlas.raw != NULL ? 1 : 0),
               get_malloc_remain_heap_size(), g_alloc_failures);
        g_stat_start_ms = now_ms;
        g_stat_frames = 0;
        g_stat_render_us = g_stat_rot_us = g_stat_wait_us = 0;
    }
    if (!presented && g_image) lv_obj_invalidate(g_image);
#else
    render_scene_into(&g_surfaces[0]);
    g_img_dsc.data = (const uint8_t *)g_surfaces[0].data;
    if (g_image && g_flush_y0 < g_flush_y1) lv_obj_invalidate(g_image);
#endif
}


bool pvz_reload_assets(void)
{
    if (!g_bg) return false;
#ifdef CONFIG_PVZ
    drain_presenter();
#endif
    free_atlas();
    pvz_sound_unload_bgm();
    load_single_bg("ab_bg.bin", "ab_bg.bin", rgb565(92, 168, 228));
    load_sprites_from("ab_spr.bin", "ab_sprites.bin", "ab_spr.bin");
    pvz_sound_load_pack("pvz/ab_bgm.bin", "ab_bgm.bin");
    bool ok = g_bg_loaded && g_atlas.raw != NULL;
    mark_all_full_redraw();
    render_scene_into(&g_surfaces[0]);
    g_img_dsc.data = (const uint8_t *)g_surfaces[0].data;
    if (g_image) lv_obj_invalidate(g_image);
    return ok;
}

void pvz_render_now(void)
{
#ifdef CONFIG_PVZ
    drain_presenter();
#endif
    render_scene_into(&g_surfaces[0]);
    g_img_dsc.data = (const uint8_t *)g_surfaces[0].data;
    if (g_image) lv_obj_invalidate(g_image);
}

const uint16_t *pvz_framebuffer(void) { return g_frame; }
void pvz_show_main_menu(bool show) { (void)show; }
void pvz_set_stage(int stage) { (void)stage; }
void pvz_restart_stage(void) {}
void pvz_toggle_speed(void) {}
void pvz_toggle_pause(void) {}
void pvz_toggle_mute(void)
{
    bool next = !pvz_sound_is_muted();
    pvz_sound_set_muted(next);
    g_persist.muted = next ? 1u : 0u;
    persist_save();
    mark_all_hud_dirty();
}
void pvz_toggle_deck_page(void) {}

void pvz_get_stats(pvz_stats_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->in_menu = g_in_menu;
    out->muted = pvz_sound_is_muted();
    out->art_ready = (g_atlas.raw != NULL);
    out->bg_ready = g_bg_loaded;
}
static void on_root_delete(lv_event_t *e)
{
    (void)e;
    if (g_timer) { lv_timer_delete(g_timer); g_timer = NULL; }
    g_root = g_image = NULL;
}


void pvz_destroy(void)
{
#ifdef CONFIG_PVZ
    drain_presenter();
#endif
    if (g_timer) { lv_timer_delete(g_timer); g_timer = NULL; }
    if (g_root) { lv_obj_delete(g_root); g_root = NULL; }
    ab_leave();
    g_app = ARCADE_APP_AB;
    pvz_sound_shutdown();
    free_atlas();
    free(g_bg); g_bg = NULL; g_bg_variant = -1; g_bg_loaded = false;
    free(g_top_hud); g_top_hud = NULL;
    free(g_bot_hud); g_bot_hud = NULL;
    g_hud_cache_valid = false;
    for (int i = 0; i < 2; ++i) {
        free(g_surfaces[i].storage);
        memset(&g_surfaces[i], 0, sizeof(g_surfaces[i]));
    }
    g_frame = NULL;
    g_surf_idx = 0;
    if (g_font_sm) { lv_tiny_ttf_destroy(g_font_sm); g_font_sm = NULL; }
    if (g_font_md) { lv_tiny_ttf_destroy(g_font_md); g_font_md = NULL; }
    if (g_font_lg) { lv_tiny_ttf_destroy(g_font_lg); g_font_lg = NULL; }
    free(g_font_data); g_font_data = NULL;
    g_in_menu = false;
    memset(&g_touch, 0, sizeof(g_touch));
    g_touch.card_slot = -1;
}

lv_obj_t *pvz_create(lv_obj_t *parent)
{
    if (!parent) return NULL;
    pvz_destroy();
#ifdef CONFIG_PVZ
    g_boot_frame_done = false;
#endif
    g_bg = (uint16_t *)pvz_alloc(PVZ_FRAME_BYTES);
    g_top_hud = (uint16_t *)pvz_alloc((size_t)PVZ_W * (size_t)PVZ_TOP_HUD_H * sizeof(uint16_t));
    g_bot_hud = (uint16_t *)pvz_alloc((size_t)PVZ_BOT_HUD_W * (size_t)PVZ_BOT_HUD_H * sizeof(uint16_t));
    g_hud_cache_valid = false;
    g_surfaces[0].storage = (uint8_t *)pvz_alloc(PVZ_FRAME_BYTES + 32u);
    g_surfaces[0].data = g_surfaces[0].storage
        ? (uint16_t *)(((uintptr_t)g_surfaces[0].storage + 31u) & ~(uintptr_t)31u) : NULL;
    if (!g_bg || !g_surfaces[0].data) { pvz_destroy(); return NULL; }
#ifdef CONFIG_PVZ
    g_surfaces[1].storage = (uint8_t *)pvz_alloc(PVZ_FRAME_BYTES + 32u);
    if (g_surfaces[1].storage && start_presenter()) {
        g_surfaces[1].data = (uint16_t *)(((uintptr_t)g_surfaces[1].storage + 31u) & ~(uintptr_t)31u);
    } else {
        free(g_surfaces[1].storage);
        g_surfaces[1].storage = NULL;
    }
    printf("[AngryBirds] pipeline=%s\n", g_surfaces[1].data ? "double-async" : "single-sync");
#endif
    g_frame = g_surfaces[0].data;
    g_surf_idx = 0;
    g_in_menu = true;
    g_last_hud_hash = 0;
    g_last_scene_hash = 0xFFFFFFFFu;
    mark_all_full_redraw();

    persist_load();
#ifdef CONFIG_PVZ
    wait_sd_ready_once();
    if (storage_device_ready() && !pvz_recover_assets()) printf("[AngryBirds] asset recovery pending\n");
#endif
    load_fonts();
    pvz_sound_init(g_persist.muted != 0u);
    arcade_switch_app(ARCADE_APP_AB);

    g_root = lv_obj_create(parent);
    lv_obj_remove_style_all(g_root);
    lv_obj_set_size(g_root, PVZ_W, PVZ_H);
    lv_obj_set_pos(g_root, 0, 0);
    lv_obj_remove_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_root, on_root_delete, LV_EVENT_DELETE, NULL);

    g_image = lv_image_create(g_root);
    g_img_dsc = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .w = PVZ_W,
            .h = PVZ_H,
            .stride = PVZ_W * 2
        },
        .data_size = (uint32_t)PVZ_FRAME_BYTES,
        .data = (const uint8_t *)g_surfaces[0].data
    };
    lv_image_set_src(g_image, &g_img_dsc);
    lv_obj_remove_flag(g_image, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_image, on_canvas_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_image, on_canvas_event, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_image, on_canvas_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_image, on_canvas_event, LV_EVENT_PRESS_LOST, NULL);

    render_scene_into(&g_surfaces[0]);
    g_last_tick = lv_tick_get();
#ifdef CONFIG_PVZ
    g_stat_confirmed = fb_lcd_aquarium_confirmed();
    g_stat_start_ms = g_last_tick;
    g_stat_frames = 0;
    g_stat_render_us = g_stat_rot_us = g_stat_wait_us = 0;
#endif
    g_timer = lv_timer_create(tick_cb, 10, NULL);
    return g_root;
}

#ifdef CONFIG_PVZ
static void start_backlight(lv_timer_t *t)
{
    extern void devkit_display_power_apply(void);
    extern uint8_t devkit_aquarium_applied_duty(void);
    devkit_display_power_apply();
    if (devkit_aquarium_applied_duty()) lv_timer_delete(t);
}

static void first_frame_cb(lv_event_t *e)
{
    lv_display_t *disp = lv_event_get_current_target(e);
    if (!lv_display_flush_is_last(disp)) return;
    lv_display_remove_event_cb_with_user_data(disp, first_frame_cb, NULL);
    g_boot_frame_done = true;
    printf("[PvZ] first frame submitted\n");
}

void pvz_start(void)
{
    if (!pvz_create(lv_screen_active())) {
        printf("[PvZ] framebuffer allocation failed\n");
        return;
    }
    fb_lcd_arm_boot_frame();
    lv_display_add_event_cb(lv_display_get_default(), first_frame_cb, LV_EVENT_FLUSH_FINISH, NULL);
    devkit_backlight_set_percent(100);
    lv_timer_create(start_backlight, 100, NULL);
    pvz_usb_start();
    printf("[PvZ] ready 1280x452 bg=%d atlas=%u/%u font=%d\n",
           (int)g_bg_loaded, (unsigned)g_atlas.anim_count, (unsigned)g_atlas.frame_count,
           g_font_sm != NULL ? 1 : 0);
}
#endif
