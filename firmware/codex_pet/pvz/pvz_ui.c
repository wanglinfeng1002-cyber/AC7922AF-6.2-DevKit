#include "pvz.h"
#include "pvz_game.h"
#include "pvz_sound.h"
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
    PVZ_MAX_DIRTY_RECTS = 192,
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
    uint16_t guides[PVZ_ROWS]; /* Empty cells already outlined on this surface */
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

static pvz_game_t g_game;
static pvz_atlas_t g_atlas;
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
} pvz_persist_t;

static pvz_persist_t g_persist;
static bool g_victory_recorded;

static uint32_t persist_checksum(const pvz_persist_t *p)
{
    uint32_t h = 2166136261u;
    h = (h ^ p->magic) * 16777619u;
    h = (h ^ p->seq) * 16777619u;
    h = (h ^ ((uint32_t)p->muted | ((uint32_t)p->max_stage_cleared << 8) |
              ((uint32_t)p->best_endless_wave << 16))) * 16777619u;
    return h;
}

#ifdef CONFIG_PVZ
static bool persist_valid(const pvz_persist_t *p)
{
    return p && p->magic == 0x50565A31u && p->muted <= 1u &&
           p->max_stage_cleared <= PVZ_STAGE_COUNT &&
           p->checksum == persist_checksum(p);
}
#endif

static void persist_load(void)
{
    memset(&g_persist, 0, sizeof(g_persist));
    g_persist.magic = 0x50565A31u;
#ifdef CONFIG_PVZ
    static const uint16_t keys[2] = { CFG_PVZ_STATE_A, CFG_PVZ_STATE_B };
    pvz_persist_t best;
    bool have = false;
    for (int i = 0; i < 2; ++i) {
        pvz_persist_t tmp;
        if (syscfg_read(keys[i], &tmp, sizeof(tmp)) == (int)sizeof(tmp) && persist_valid(&tmp)) {
            if (!have || tmp.seq > best.seq) {
                best = tmp;
                have = true;
            }
        }
    }
    if (have) g_persist = best;
#endif
}

static void persist_save(void)
{
    g_persist.magic = 0x50565A31u;
    ++g_persist.seq;
    g_persist.checksum = persist_checksum(&g_persist);
#ifdef CONFIG_PVZ
    static const uint16_t keys[2] = { CFG_PVZ_STATE_A, CFG_PVZ_STATE_B };
    uint16_t key = keys[g_persist.seq & 1u];
    pvz_persist_t check;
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

static void restore_rect_from_bg(const pvz_rect_t *r)
{
    int x0 = r->x0, y0 = r->y0, x1 = r->x1, y1 = r->y1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PVZ_W) x1 = PVZ_W;
    if (y1 > PVZ_H) y1 = PVZ_H;
    if (x0 >= x1 || y0 >= y1) return;
    record_flush_y(y0, y1);
    size_t row_bytes = (size_t)(x1 - x0) * sizeof(uint16_t);
    for (int y = y0; y < y1; ++y) {
        memcpy(g_frame + y * PVZ_W + x0, g_bg + y * PVZ_W + x0, row_bytes);
    }
}

static void restore_rect_with_hud(const pvz_rect_t *r)
{
    int x0 = r->x0, y0 = r->y0, x1 = r->x1, y1 = r->y1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PVZ_W) x1 = PVZ_W;
    if (y1 > PVZ_H) y1 = PVZ_H;
    if (x0 >= x1 || y0 >= y1) return;
    record_flush_y(y0, y1);
    size_t row_bytes = (size_t)(x1 - x0) * sizeof(uint16_t);
    for (int y = y0; y < y1; ++y) {
        uint16_t *dst = g_frame + y * PVZ_W + x0;
        if (g_hud_cache_valid && g_top_hud && y < PVZ_TOP_HUD_H) {
            memcpy(dst, g_top_hud + y * PVZ_W + x0, row_bytes);
        } else {
            memcpy(dst, g_bg + y * PVZ_W + x0, row_bytes);
            if (g_hud_cache_valid && g_bot_hud && y >= PVZ_BOT_HUD_Y && x1 > PVZ_BOT_HUD_X) {
                int bx0 = x0 < PVZ_BOT_HUD_X ? PVZ_BOT_HUD_X : x0;
                memcpy(g_frame + y * PVZ_W + bx0,
                       g_bot_hud + (y - PVZ_BOT_HUD_Y) * PVZ_BOT_HUD_W + (bx0 - PVZ_BOT_HUD_X),
                       (size_t)(x1 - bx0) * sizeof(uint16_t));
            }
        }
    }
}

static void blit_hud_cache_to_frame(void)
{
    if (!g_hud_cache_valid || !g_top_hud || !g_bot_hud) return;
    memcpy(g_frame, g_top_hud, (size_t)PVZ_W * (size_t)PVZ_TOP_HUD_H * sizeof(uint16_t));
    record_flush_y(0, PVZ_TOP_HUD_H);
    size_t brow = (size_t)PVZ_BOT_HUD_W * sizeof(uint16_t);
    for (int y = 0; y < PVZ_BOT_HUD_H; ++y) {
        memcpy(g_frame + (PVZ_BOT_HUD_Y + y) * PVZ_W + PVZ_BOT_HUD_X,
               g_bot_hud + y * PVZ_BOT_HUD_W, brow);
    }
    record_flush_y(PVZ_BOT_HUD_Y, PVZ_H);
}

static void copy_top_hud_box(const pvz_rect_t *r, int bx0, int by0, int bx1, int by1)
{
    int x0 = r->x0 > bx0 ? r->x0 : bx0;
    int x1 = r->x1 < bx1 ? r->x1 : bx1;
    int y0 = r->y0 > by0 ? r->y0 : by0;
    int y1 = r->y1 < by1 ? r->y1 : by1;
    if (x0 >= x1 || y0 >= y1) return;
    size_t row_bytes = (size_t)(x1 - x0) * sizeof(uint16_t);
    for (int y = y0; y < y1; ++y) {
        memcpy(g_frame + y * PVZ_W + x0, g_top_hud + y * PVZ_W + x0, row_bytes);
    }
}

static void restore_top_hud_over_rect(const pvz_rect_t *r)
{
    if (!g_hud_cache_valid || !g_top_hud || r->y0 >= PVZ_TOP_HUD_H) return;
    copy_top_hud_box(r, PVZ_BANK_X, PVZ_BANK_Y, PVZ_BANK_X + PVZ_BANK_W, PVZ_BANK_Y + PVZ_BANK_H);
    copy_top_hud_box(r, PVZ_SHOVEL_X, PVZ_SHOVEL_Y, PVZ_SHOVEL_X + PVZ_SHOVEL_W, PVZ_SHOVEL_Y + PVZ_SHOVEL_H);
    copy_top_hud_box(r, PVZ_SPEED_BTN_X, PVZ_SPEED_BTN_Y, PVZ_SPEED_BTN_X + PVZ_STONE_BTN_W, PVZ_SPEED_BTN_Y + PVZ_STONE_BTN_H);
    copy_top_hud_box(r, PVZ_MENU_BTN_X, PVZ_MENU_BTN_Y, PVZ_MENU_BTN_X + PVZ_STONE_BTN_W, PVZ_MENU_BTN_Y + PVZ_STONE_BTN_H);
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

static void draw_carved_text(const lv_font_t *font, int x, int y, const char *text,
                             uint16_t fg, uint16_t bevel, bool center_in_w, int box_w)
{
    draw_font_raw(font, x + 1, y + 1, text, bevel, center_in_w, box_w);
    draw_font_raw(font, x + 2, y + 1, text, bevel, center_in_w, box_w);
    draw_font_raw(font, x, y, text, fg, center_in_w, box_w);
    draw_font_raw(font, x + 1, y, text, fg, center_in_w, box_w);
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

static bool valid_background_header(const uint8_t *hdr)
{
    return !memcmp(hdr, "PVZB", 4) && rd_le32(hdr + 4) == 1 && rd_le32(hdr + 8) == 3 &&
           rd_le32(hdr + 12) == PVZ_W && rd_le32(hdr + 16) == PVZ_H;
}

/* The largest metadata table fits in the existing USB chunk. Validate it
 * before replacing a live file, and again on load for manually copied cards. */
bool pvz_validate_art(const char *name, const uint8_t *raw, size_t available, size_t len)
{
    if (!raw || !name || available > len) return false;
    if (!strcmp(name, "bg.bin")) {
        return available >= 20 && len == 20u + 3u * PVZ_FRAME_BYTES && valid_background_header(raw);
    }
    if (!strcmp(name, "bgm.bin")) {
        if (available < 52 || len > 1536u * 1024u || memcmp(raw, "PVZM", 4) ||
            rd_le32(raw + 8) != 16000u || rd_le32(raw + 12) != PVZ_BGM_COUNT) {
            return false;
        }
        uint32_t ver = rd_le32(raw + 4);
        uint32_t total_tracks = PVZ_BGM_COUNT;
        size_t hdr_base = 16u;
        if (ver == 2u) {
            if (available < 20u || rd_le32(raw + 16) != PVZ_SFX_COUNT) return false;
            total_tracks = PVZ_BGM_COUNT + PVZ_SFX_COUNT;
            hdr_base = 20u;
        } else if (ver != 1u) {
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
    if (strcmp(name, "sprites.bin") || available < 16 || len > 5 * 1024 * 1024 ||
        memcmp(raw, "PVZS", 4) || rd_le32(raw + 4) != 1) return false;
    uint32_t anims = rd_le32(raw + 8), frames = rd_le32(raw + 12);
    if (anims != PVZ_ANIM_COUNT || !frames || frames > 1024) return false;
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

static void generate_fallback_bg(uint16_t *dst, int variant)
{
    bool night = (variant == 1);
    for (int y = 0; y < PVZ_H; ++y) {
        uint16_t *row = dst + y * PVZ_W;
        for (int x = 0; x < PVZ_W; ++x) {
            if (variant == 2) {
                row[x] = y < 220 ? rgb565(82, 168, 232) : rgb565(64, 148, 52);
            } else if (x < PVZ_LAWN_X0) {
                row[x] = night ? rgb565(34, 30, 44) : rgb565(126, 98, 72);
            } else if (x >= PVZ_LAWN_X1) {
                row[x] = night ? rgb565(42, 46, 70) : rgb565(122, 126, 134);
            } else if (y < PVZ_LAWN_Y0 || y >= PVZ_LAWN_Y1) {
                row[x] = night ? rgb565(26, 36, 56) : rgb565(118, 178, 224);
            } else {
                int r = (y - PVZ_LAWN_Y0) / PVZ_CELL_H;
                int c = (x - PVZ_LAWN_X0) / PVZ_CELL_W;
                bool dark = ((r + c) & 1) != 0;
                if (night) row[x] = dark ? rgb565(26, 78, 66) : rgb565(36, 96, 78);
                else row[x] = dark ? rgb565(42, 142, 44) : rgb565(64, 172, 54);
            }
        }
    }
}

static void load_background_variant(int want)
{
    if (!g_bg || (g_bg_variant == want && g_bg_loaded)) return;
    g_bg_loaded = false;
    g_bg_variant = want;
    mark_all_full_redraw();

    FILE *fp = NULL;
#ifdef CONFIG_PVZ
    wait_sd_ready_once();
    bool locked = false;
    if (storage_device_ready()) {
        uint32_t gen = codex_sd0_generation();
        if (codex_sd0_font_lock(gen)) {
            locked = true;
            char path[112];
            snprintf(path, sizeof(path), "%spvz/bg.bin", codex_sd_root_path());
            fp = fopen(path, "r");
            if (!fp) { codex_sd0_font_unlock(); locked = false; }
        }
    }
#else
    char path[256];
    const char *prefixes[] = { "", "assets/", "firmware/codex_pet/pvz/assets/", "../../firmware/codex_pet/pvz/assets/" };
    for (unsigned i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
        snprintf(path, sizeof(path), "%spvz_bg.bin", prefixes[i]);
        fp = fopen(path, "rb");
        if (fp) break;
    }
#endif
    if (fp) {
        uint8_t hdr[20];
        if (read_exact_file(fp, hdr, sizeof(hdr)) && valid_background_header(hdr)) {
            long off = 20L + (long)want * (long)PVZ_FRAME_BYTES;
            if (fseek(fp, off, SEEK_SET) == 0 && read_exact_file(fp, g_bg, PVZ_FRAME_BYTES)) {
                g_bg_loaded = true;
            }
        }
        fclose(fp);
    }
#ifdef CONFIG_PVZ
    if (locked) codex_sd0_font_unlock();
#endif
    if (!g_bg_loaded) generate_fallback_bg(g_bg, want);
}

static void free_atlas(void)
{
    free(g_atlas.raw);
    free(g_atlas.anims);
    free(g_atlas.frames);
    memset(&g_atlas, 0, sizeof(g_atlas));
}

static void load_sprites(void)
{
    free_atlas();
    size_t len = 0;
    uint8_t *raw = load_file_bytes("sprites.bin", "pvz_sprites.bin", 5 * 1024 * 1024, &len);
    if (!pvz_validate_art("sprites.bin", raw, len, len)) { free(raw); return; }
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

enum { BLIT_NORMAL = 0, BLIT_FLASH = 1, BLIT_CHILL = 2, BLIT_DIM = 3 };

static bool blit_anim_ex(pvz_anim_id_t anim_id, uint32_t anim_ms, bool loop,
                         int ax, int ay, int mode, uint8_t extra_alpha,
                         int clip_x0, int clip_x1, bool track_dirty)
{
    if (!g_atlas.raw || (uint32_t)anim_id >= g_atlas.anim_count) return false;
    const pvz_anim_meta_t *a = &g_atlas.anims[anim_id];
    if (!a->frame_count) return false;
    uint32_t step = (anim_ms * (uint32_t)(a->fps_x10 ? a->fps_x10 : 100u)) / 10000u;
    uint32_t idx = loop ? (step % a->frame_count) : (step >= a->frame_count ? a->frame_count - 1u : step);
    uint32_t fi = a->first_frame + idx;
    if (fi >= g_atlas.frame_count) return false;

    const pvz_frame_meta_t *fm = &g_atlas.frames[fi];
    const uint8_t *src = g_atlas.pixels + fm->data_offset;
    int dx0 = ax + fm->ox;
    int dy0 = ay + fm->oy;
    int w = fm->w, h = fm->h;

    int min_x = clip_x0 > 0 ? clip_x0 : 0;
    int max_x = clip_x1 < PVZ_W ? clip_x1 : PVZ_W;
    int sx0 = 0, sy0 = 0, sx1 = w, sy1 = h;
    if (dx0 < min_x) { sx0 = min_x - dx0; dx0 = min_x; }
    if (dy0 < 0) { sy0 = -dy0; dy0 = 0; }
    if (dx0 + (sx1 - sx0) > max_x) sx1 = sx0 + (max_x - dx0);
    if (dy0 + (sy1 - sy0) > PVZ_H) sy1 = sy0 + (PVZ_H - dy0);
    if (sx0 >= sx1 || sy0 >= sy1) return true;

    int span = sx1 - sx0;
    if (track_dirty) record_dirty(dx0, dy0, dx0 + span, dy0 + (sy1 - sy0));

    if (mode == BLIT_NORMAL && extra_alpha == 255) {
        /* Hot fast-path: skip transparent pixels and copy opaque interior pixels directly */
        for (int sy = sy0; sy < sy1; ++sy) {
            uint16_t *dst_row = g_frame + (dy0 + (sy - sy0)) * PVZ_W + dx0;
            const uint8_t *srow = src + ((size_t)sy * (size_t)w + (size_t)sx0) * 3u;
            for (int i = 0; i < span; ++i, srow += 3) {
                uint8_t al = srow[2];
                if (al == 0) continue;
                uint16_t c = (uint16_t)((uint16_t)srow[0] | ((uint16_t)srow[1] << 8));
                if (al >= 250) {
                    dst_row[i] = c;
                } else if (al > 6) {
                    dst_row[i] = blend565(dst_row[i], c, al);
                }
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
                if (mode == BLIT_FLASH) c = tint_flash(c);
                else if (mode == BLIT_CHILL) c = tint_chill(c);
                else if (mode == BLIT_DIM) c = darken565(c, 5, 11);
                if (extra_alpha < 255) al = (uint8_t)(((unsigned)al * extra_alpha) >> 8);
                dst_row[i] = blend565(dst_row[i], c, al);
            }
        }
    }
    return true;
}

static inline bool blit_anim(pvz_anim_id_t anim_id, uint32_t anim_ms, bool loop,
                             int ax, int ay, int mode, uint8_t extra_alpha, bool track_dirty)
{
    return blit_anim_ex(anim_id, anim_ms, loop, ax, ay, mode, extra_alpha, 0, PVZ_W, track_dirty);
}

/* ============================================================================
 * Official Main Menu + Official In-Game HUD + Tombstone Pause / Victory / Lose
 * ========================================================================== */

static void draw_stone_button(int x, int y, const char *label, bool highlight)
{
    if (!blit_anim(PVZ_ANIM_UI_STONE_BTN, 0, false, x, y, highlight ? BLIT_FLASH : BLIT_NORMAL, 255, false)) {
        fill_rect(x, y, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H, rgb565(126, 130, 146), 255);
        draw_rect_border(x, y, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H, 2, rgb565(56, 58, 70), 255);
    }
    uint16_t fg = highlight ? rgb565(255, 240, 108) : rgb565(168, 255, 128);
    draw_outlined_text(g_font_md ? g_font_md : g_font_sm, x, y + 9, label, fg, rgb565(26, 36, 20), true, PVZ_STONE_BTN_W);
}

static void render_main_menu_full(void)
{
    load_background_variant(2);
    memcpy(g_frame, g_bg, PVZ_FRAME_BYTES);

    /* Authentic PopCap Surface.jpg composition: open scenic sky + 3 stacked carved stone slabs + flower-pot mute */
    blit_anim(PVZ_ANIM_UI_TROPHY, 0, false, 850, 386, BLIT_NORMAL, 255, false);
    blit_anim(PVZ_ANIM_UI_ADVENTURE_BTN, 0, false, 1030, 148, BLIT_NORMAL, 255, false);

    blit_anim(PVZ_ANIM_UI_TOMB_SLAB, 0, false, 1028, 212, BLIT_NORMAL, 255, false);
    draw_carved_text(g_font_lg ? g_font_lg : g_font_md, 939, 198, "暗夜关卡",
                     rgb565(20, 24, 28), rgb565(180, 188, 198), true, 178);

    blit_anim(PVZ_ANIM_UI_TOMB_SLAB, 0, false, 1026, 266, BLIT_NORMAL, 255, false);
    draw_carved_text(g_font_lg ? g_font_lg : g_font_md, 937, 252, "无尽生存",
                     rgb565(20, 24, 28), rgb565(180, 188, 198), true, 178);
    if (g_persist.best_endless_wave > 0u) {
        char best_txt[32];
        snprintf(best_txt, sizeof(best_txt), "最高第 %u 波", (unsigned)g_persist.best_endless_wave);
        draw_outlined_text(g_font_sm, 937, 294, best_txt,
                           rgb565(255, 232, 132), rgb565(28, 22, 16), true, 178);
    }

    /* Flower-pot sound toggle matching official Surface.jpg 2-char ceramic pot labels */
    draw_carved_text(g_font_sm, 1084, 386, pvz_sound_is_muted() ? "静音" : "音效",
                     rgb565(48, 32, 20), rgb565(242, 234, 212), true, 56);
}

static unsigned cooldown_height(int slot)
{
    uint32_t total = pvz_plant_defs[slot].cooldown_ms;
    uint32_t remaining = g_game.card_cd_ms[slot];
    if (!total || !remaining) return 0;
    if (remaining >= total) return PVZ_CARD_H;
    /* Use the same 2-pixel steps for the key and the displayed height. */
    return 2u * (remaining * (PVZ_CARD_H / 2u) / total);
}

static uint32_t compute_hud_hash(void)
{
    uint32_t h = 2166136261u;
    h = (h ^ (uint32_t)g_game.sun) * 16777619u;
    h = (h ^ (uint32_t)(g_game.selected_card + 2)) * 16777619u;
    h = (h ^ (uint32_t)(g_game.shovel_armed ? 1u : 0u)) * 16777619u;
    h = (h ^ (uint32_t)g_game.speed_x) * 16777619u;
    h = (h ^ (uint32_t)g_game.stage) * 16777619u;
    h = (h ^ (uint32_t)g_game.wave_index) * 16777619u;
    h = (h ^ (uint32_t)pvz_game_progress_pct(&g_game)) * 16777619u;
    if (g_game.selected_card != PVZ_PLANT_NONE) {
        h = (h ^ ((g_game.clock_ms / 160u) & 1u)) * 16777619u;
    }
    for (int i = 0; i < PVZ_PLANT_COUNT; ++i) {
        uint32_t q = g_game.card_cd_ms[i] ? 1u + cooldown_height(i) : 0u;
        h = (h ^ (q + (uint32_t)(i << 8))) * 16777619u;
    }
    return h;
}

static void draw_bot_hud_overlay(void)
{
    /* 4. Bottom-Right Official FlagMeter (transparent alpha composite so Row-4 zombie legs remain visible!) */
    int fm_x = 1082, fm_y = 420, fm_w = 184;
    blit_anim(PVZ_ANIM_UI_FLAG_EMPTY, 0, false, fm_x, fm_y, BLIT_NORMAL, 255, false);
    int pct = pvz_game_progress_pct(&g_game);
    int fill_w = (fm_w * pct) / 100;
    if (fill_w > 0) {
        blit_anim_ex(PVZ_ANIM_UI_FLAG_FULL, 0, false, fm_x, fm_y, BLIT_NORMAL, 255,
                     fm_x + fm_w - fill_w, fm_x + fm_w, false);
    }
    blit_anim(PVZ_ANIM_UI_FLAG_RED, 0, false, fm_x + 12, fm_y + 2, BLIT_NORMAL, 255, false);
    if (g_game.wave_total >= 8) {
        blit_anim(PVZ_ANIM_UI_FLAG_RED, 0, false, fm_x + fm_w / 2, fm_y + 2, BLIT_NORMAL, 255, false);
    }
    int head_x = fm_x + fm_w - 6 - fill_w;
    if (head_x < fm_x + 8) head_x = fm_x + 8;
    blit_anim(PVZ_ANIM_UI_FLAG_HEAD, 0, false, head_x, fm_y + 12, BLIT_NORMAL, 255, false);
    blit_anim(PVZ_ANIM_UI_FLAG_LABEL, 0, false, fm_x + 46, fm_y + 17, BLIT_NORMAL, 255, false);

    char stg_txt[64];
    if (g_game.stage == PVZ_STAGE_ENDLESS) {
        snprintf(stg_txt, sizeof(stg_txt), "%s 第%d波", pvz_stage_title(g_game.stage), g_game.wave_index);
    } else {
        snprintf(stg_txt, sizeof(stg_txt), "关卡 %s", pvz_stage_title(g_game.stage));
    }
    int stg_w = measure_font_text(g_font_md, stg_txt);
    draw_outlined_text(g_font_md, fm_x - stg_w - 14, fm_y + 2, stg_txt,
                       rgb565(255, 240, 148), rgb565(24, 16, 8), false, 0);
}

static void draw_official_hud_regions(void)
{
    /* Restore top HUD strip & bottom-right FlagMeter background cleanly before repainting HUD */
    pvz_rect_t top_r = { 0, 0, PVZ_W, PVZ_TOP_HUD_H };
    pvz_rect_t bot_r = { PVZ_BOT_HUD_X, PVZ_BOT_HUD_Y, PVZ_W, PVZ_H };
    restore_rect_from_bg(&top_r);
    restore_rect_from_bg(&bot_r);

    /* 1. Official Top Horizontal Wooden SeedBank */
    if (!blit_anim(PVZ_ANIM_UI_SEEDBANK, 0, false, PVZ_BANK_X, PVZ_BANK_Y, BLIT_NORMAL, 255, false)) {
        fill_rect(PVZ_BANK_X, PVZ_BANK_Y, PVZ_BANK_W, PVZ_BANK_H, rgb565(132, 74, 34), 255);
    }
    {
        char sbuf[16];
        snprintf(sbuf, sizeof(sbuf), "%d", g_game.sun);
        draw_font_raw(g_font_sm, PVZ_BANK_X + 10, PVZ_BANK_Y + 46, sbuf, rgb565(24, 18, 12), true, 58);
    }
    for (int slot = 0; slot < PVZ_PLANT_COUNT; ++slot) {
        const pvz_plant_def_t *def = &pvz_plant_defs[slot];
        int cx = PVZ_CARD_X0 + slot * PVZ_CARD_STEP;
        int cy = PVZ_CARD_Y0;
        bool can_afford = g_game.sun >= def->cost;
        bool ready = (g_game.card_cd_ms[slot] == 0u);
        bool selected = (g_game.selected_card == slot);

        int mode = (can_afford && ready) ? BLIT_NORMAL : BLIT_DIM;
        if (!blit_anim(def->card_anim, 0, false, cx, cy, mode, 255, false)) {
            fill_rect(cx, cy, PVZ_CARD_W, PVZ_CARD_H, rgb565(168, 206, 132), 255);
        }
        if (!ready && def->cooldown_ms > 0u) {
            int mh = (int)cooldown_height(slot);
            if (mh > 0) {
                fill_rect(cx, cy, PVZ_CARD_W, mh, rgb565(16, 20, 28), 165);
                fill_rect(cx, cy + mh - 1, PVZ_CARD_W, 2, rgb565(192, 236, 255), 220);
            }
        }
        if (selected) {
            uint16_t glow = ((g_game.clock_ms / 160u) & 1u) ? rgb565(255, 242, 84) : rgb565(255, 178, 36);
            draw_rect_border(cx - 2, cy - 2, PVZ_CARD_W + 4, PVZ_CARD_H + 4, 2, glow, 255);
        }
    }

    /* 2. Official Wooden Shovel Slot + Shovel */
    if (!blit_anim(PVZ_ANIM_UI_SHOVEL_BACK, 0, false, PVZ_SHOVEL_X, PVZ_SHOVEL_Y,
                   g_game.shovel_armed ? BLIT_FLASH : BLIT_NORMAL, 255, false)) {
        fill_rect(PVZ_SHOVEL_X, PVZ_SHOVEL_Y, PVZ_SHOVEL_W, PVZ_SHOVEL_H, rgb565(108, 60, 26), 255);
    }
    int sh_y = PVZ_SHOVEL_Y + 21 - (g_game.shovel_armed ? 6 : 0);
    blit_anim(PVZ_ANIM_UI_SHOVEL, 0, false, PVZ_SHOVEL_X + 39, sh_y,
              g_game.shovel_armed ? BLIT_FLASH : BLIT_NORMAL, 255, false);
    if (g_game.shovel_armed) {
        draw_rect_border(PVZ_SHOVEL_X - 2, PVZ_SHOVEL_Y - 2, PVZ_SHOVEL_W + 4, PVZ_SHOVEL_H + 4,
                         2, rgb565(255, 234, 74), 255);
    }

    /* 3. Top-Right Carved Stone Buttons */
    draw_stone_button(PVZ_SPEED_BTN_X, PVZ_SPEED_BTN_Y, g_game.speed_x == 2 ? "2X加速" : "1X原速", g_game.speed_x == 2);
    draw_stone_button(PVZ_MENU_BTN_X, PVZ_MENU_BTN_Y, "菜单", false);

    draw_bot_hud_overlay();
}

static void draw_official_overlays(void)
{
    if (!g_game.paused && !g_game.victory && !g_game.game_over) return;
    /* Fast channel-clean 37.5% full-screen dim (replaces 578k-pixel blend565 -> ~30x faster) */
    uint16_t *px = g_frame;
    for (size_t i = 0; i < (size_t)PVZ_W * (size_t)PVZ_H; ++i) {
        uint16_t d = px[i];
        px[i] = (uint16_t)(((d & 0xE79Cu) >> 2) + ((d & 0xC718u) >> 3));
    }

    int cx = PVZ_W / 2, cy = PVZ_H / 2;
    if (g_game.paused) {
        blit_anim(PVZ_ANIM_UI_TOMBSTONE_MENU, 0, false, cx, cy, BLIT_NORMAL, 255, false);
        draw_stone_button(cx - 38, 142, pvz_sound_is_muted() ? "音效:关" : "音效:开", false);
        draw_stone_button(cx - 38, 188, "切换关卡", false);
        draw_stone_button(cx - 38, 234, "重新开始", false);
        draw_stone_button(cx - 38, 280, "返回主菜单", false);
        draw_outlined_text(g_font_lg, cx - 120, 344, "返回游戏",
                           rgb565(156, 255, 118), rgb565(20, 32, 16), true, 240);
    } else if (g_game.victory) {
        blit_anim(PVZ_ANIM_UI_VICTORY_CARD, 0, false, cx, cy - 10, BLIT_NORMAL, 255, false);
        blit_anim(PVZ_ANIM_UI_TROPHY, 0, false, cx - 92, cy + 4, BLIT_NORMAL, 255, false);
        char sub[64];
        snprintf(sub, sizeof(sub), "%s 守卫成功", pvz_stage_title(g_game.stage));
        draw_font_raw(g_font_md, cx - 30, cy - 28, sub, rgb565(72, 42, 16), false, 0);
        snprintf(sub, sizeof(sub), "共击退 %d 只僵尸", g_game.total_killed);
        draw_font_raw(g_font_sm, cx - 30, cy + 4, sub, rgb565(96, 62, 28), false, 0);
        draw_stone_button(cx - 118, cy + 56, "下一关", true);
        draw_stone_button(cx + 10, cy + 56, "返回主菜单", false);
    } else if (g_game.game_over) {
        blit_anim(PVZ_ANIM_UI_LOSE_CARD, 0, false, cx, cy - 6, BLIT_NORMAL, 255, false);
        char sub[64];
        if (g_game.stage == PVZ_STAGE_ENDLESS && g_persist.best_endless_wave > 0u) {
            snprintf(sub, sizeof(sub), "坚持至第 %d 波 · 历史最高 %u 波",
                     g_game.wave_index, (unsigned)g_persist.best_endless_wave);
        } else {
            snprintf(sub, sizeof(sub), "坚持至第 %d 波 · 击退 %d 只", g_game.wave_index, g_game.total_killed);
        }
        draw_outlined_text(g_font_md, cx - 150, cy - 12, sub, rgb565(255, 236, 178), rgb565(36, 18, 8), true, 300);
        draw_stone_button(cx - 118, cy + 48, "再来一局", true);
        draw_stone_button(cx + 10, cy + 48, "返回主菜单", false);
    }
}

static pvz_anim_id_t plant_idle_anim(pvz_plant_kind_t kind)
{
    switch (kind) {
    case PVZ_PLANT_SUNFLOWER:  return PVZ_ANIM_SUNFLOWER;
    case PVZ_PLANT_PEASHOOTER: return PVZ_ANIM_PEASHOOTER;
    case PVZ_PLANT_WALLNUT:    return PVZ_ANIM_WALLNUT;
    case PVZ_PLANT_SNOWPEA:    return PVZ_ANIM_SNOWPEA;
    case PVZ_PLANT_REPEATER:   return PVZ_ANIM_REPEATER;
    case PVZ_PLANT_POTATOMINE: return PVZ_ANIM_POTATO_ARMED;
    case PVZ_PLANT_CHERRYBOMB: return PVZ_ANIM_CHERRYBOMB;
    case PVZ_PLANT_JALAPENO:   return PVZ_ANIM_JALAPENO;
    case PVZ_PLANT_CHOMPER:    return PVZ_ANIM_CHOMPER_IDLE;
    case PVZ_PLANT_SQUASH:     return PVZ_ANIM_SQUASH_IDLE;
    default:                   return PVZ_ANIM_PEASHOOTER;
    }
}

static bool plant_anim_loops(const pvz_plant_t *p)
{
    if (p->kind == PVZ_PLANT_CHERRYBOMB || p->kind == PVZ_PLANT_JALAPENO) return false;
    if (p->kind == PVZ_PLANT_CHOMPER && p->state == 1) return false;
    if (p->kind == PVZ_PLANT_SQUASH && p->state == 1) return false;
    return true;
}

static pvz_anim_id_t plant_anim_for(const pvz_plant_t *p)
{
    switch (p->kind) {
    case PVZ_PLANT_SUNFLOWER:  return PVZ_ANIM_SUNFLOWER;
    case PVZ_PLANT_PEASHOOTER: return PVZ_ANIM_PEASHOOTER;
    case PVZ_PLANT_WALLNUT:
        if (p->hp * 3 < p->max_hp) return PVZ_ANIM_WALLNUT_CRACK2;
        if (p->hp * 3 < p->max_hp * 2) return PVZ_ANIM_WALLNUT_CRACK1;
        return PVZ_ANIM_WALLNUT;
    case PVZ_PLANT_SNOWPEA:    return PVZ_ANIM_SNOWPEA;
    case PVZ_PLANT_REPEATER:   return PVZ_ANIM_REPEATER;
    case PVZ_PLANT_POTATOMINE: return p->state == 0 ? PVZ_ANIM_POTATO_INIT : PVZ_ANIM_POTATO_ARMED;
    case PVZ_PLANT_CHERRYBOMB: return PVZ_ANIM_CHERRYBOMB;
    case PVZ_PLANT_JALAPENO:   return PVZ_ANIM_JALAPENO;
    case PVZ_PLANT_CHOMPER:
        if (p->state == 1) return PVZ_ANIM_CHOMPER_BITE;
        if (p->state == 2) return PVZ_ANIM_CHOMPER_DIGEST;
        return PVZ_ANIM_CHOMPER_IDLE;
    case PVZ_PLANT_SQUASH:
        return p->state == 1 ? PVZ_ANIM_SQUASH_ATTACK : PVZ_ANIM_SQUASH_IDLE;
    default: return PVZ_ANIM_PEASHOOTER;
    }
}

static pvz_anim_id_t zombie_anim_for(const pvz_zombie_t *z)
{
    if (z->state == PVZ_ZSTATE_BOOM) return PVZ_ANIM_ZOMBIE_BOOM;
    if (z->state == PVZ_ZSTATE_DIE)  return PVZ_ANIM_ZOMBIE_DIE;
    bool eating = (z->state == PVZ_ZSTATE_EAT);
    switch (z->kind) {
    case PVZ_ZOMBIE_CONE:
        if (z->armor_hp > 0) return eating ? PVZ_ANIM_CONE_EAT : PVZ_ANIM_CONE_WALK;
        return eating ? PVZ_ANIM_ZOMBIE_EAT : PVZ_ANIM_ZOMBIE_WALK;
    case PVZ_ZOMBIE_BUCKET:
        if (z->armor_hp > 0) return eating ? PVZ_ANIM_BUCKET_EAT : PVZ_ANIM_BUCKET_WALK;
        return eating ? PVZ_ANIM_ZOMBIE_EAT : PVZ_ANIM_ZOMBIE_WALK;
    case PVZ_ZOMBIE_FLAG:
        return eating ? PVZ_ANIM_FLAG_EAT : PVZ_ANIM_FLAG_WALK;
    case PVZ_ZOMBIE_NEWSPAPER:
        if (eating) return PVZ_ANIM_NEWS_EAT;
        return z->enraged ? PVZ_ANIM_NEWS_MAD : PVZ_ANIM_NEWS_WALK;
    default:
        return eating ? PVZ_ANIM_ZOMBIE_EAT : PVZ_ANIM_ZOMBIE_WALK;
    }
}

/* Only the border pixels need to be rebuilt after a moving sprite passes.
 * Sample the original background so overlapping dirty rects never compound
 * alpha. The bottom HUD is composited above the guide. */
static void draw_guide_edge(int x, int y, int dx, int dy, int count)
{
    for (int i = 0; i < count; ++i, x += dx, y += dy) {
        if (x >= PVZ_BOT_HUD_X && y >= PVZ_BOT_HUD_Y) continue;
        int pos = y * PVZ_W + x;
        g_frame[pos] = blend565(g_bg[pos], rgb565(235, 255, 160), 82);
    }
}

static void draw_guides(pvz_surface_t *surf)
{
    uint8_t pulse = (uint8_t)(42 + ((g_game.clock_ms / 18u) & 31u));
    for (int r = 0; r < PVZ_ROWS; ++r) {
        int y = PVZ_LAWN_Y0 + r * PVZ_CELL_H + 2;
        for (int c = 0; c < PVZ_COLS; ++c) {
            int x = PVZ_LAWN_X0 + c * PVZ_CELL_W + 2;
            int w = PVZ_CELL_W - 4, h = PVZ_CELL_H - 4;
            bool occ = g_game.grid[r][c].alive;
            if (g_game.shovel_armed && occ) {
                record_dirty(x, y, x + w, y + h);
                fill_rect(x + 1, y + 1, w - 2, h - 2, rgb565(255, 92, 52), pulse);
                draw_rect_border(x + 1, y + 1, w - 2, h - 2, 2, rgb565(255, 200, 90), 190);
            } else if (g_game.selected_card != PVZ_PLANT_NONE && !occ &&
                       !(surf->guides[r] & (1u << c))) {
                draw_guide_edge(x, y, 1, 0, w);
                draw_guide_edge(x, y + h - 1, 1, 0, w);
                draw_guide_edge(x, y + 1, 0, 1, h - 2);
                draw_guide_edge(x + w - 1, y + 1, 0, 1, h - 2);
                record_flush_y(y, y + h);
                surf->guides[r] |= (uint16_t)(1u << c);
            }
        }
    }
}

static void invalidate_guides(pvz_surface_t *surf, const pvz_rect_t *rect)
{
    if (rect->x1 <= PVZ_LAWN_X0 || rect->x0 >= PVZ_LAWN_X1 ||
        rect->y1 <= PVZ_LAWN_Y0 || rect->y0 >= PVZ_LAWN_Y1) return;
    int left = rect->x0 < PVZ_LAWN_X0 ? 0 : (rect->x0 - PVZ_LAWN_X0) / PVZ_CELL_W;
    int right = (rect->x1 - 1 - PVZ_LAWN_X0) / PVZ_CELL_W;
    if (right >= PVZ_COLS) right = PVZ_COLS - 1;
    uint16_t mask = (uint16_t)((2u << right) - (1u << left));
    for (int r = 0; r < PVZ_ROWS; ++r) {
        int y = PVZ_LAWN_Y0 + r * PVZ_CELL_H;
        if (rect->y1 > y && rect->y0 < y + PVZ_CELL_H) surf->guides[r] &= ~mask;
    }
}

static void render_scene_into(pvz_surface_t *surf)
{
    if (!surf || !surf->data || !g_bg) return;
    g_frame = surf->data;
    g_cur_rect_count = 0;
    g_cur_overflow = false;
    g_flush_y0 = PVZ_H;
    g_flush_y1 = 0;

    bool has_overlay = g_game.paused || g_game.victory || g_game.game_over;
    bool has_guide = (g_game.selected_card != PVZ_PLANT_NONE || g_game.shovel_armed);
    uint32_t scene_hash = (uint32_t)(g_in_menu ? 1u : 0u) |
                          ((uint32_t)(has_overlay ? 2u : 0u)) |
                          ((uint32_t)(g_game.shovel_armed ? 128u : (has_guide ? 4u : 0u))) |
                          ((uint32_t)(g_game.paused ? 8u : 0u)) |
                          ((uint32_t)(g_game.victory ? 16u : 0u)) |
                          ((uint32_t)(g_game.game_over ? 32u : 0u)) |
                          ((uint32_t)(pvz_sound_is_muted() ? 64u : 0u));
    if (scene_hash != g_last_scene_hash) {
        g_last_scene_hash = scene_hash;
        mark_all_full_redraw();
    }

    if (g_in_menu) {
        if (surf->need_full) {
            render_main_menu_full();
            surf->need_full = false;
            surf->prev_count = 0;
            record_flush_y(0, PVZ_H);
        }
        return;
    }

    int want_bg = g_game.is_night ? 1 : 0;
    if (g_bg_variant != want_bg) load_background_variant(want_bg);

    /* Static modal overlays (Pause / Victory / Lose) render once per surface, then O(1) idle */
    if (has_overlay && surf->overlay_drawn && !surf->need_full) {
        return;
    }
    if (has_overlay) {
        surf->need_full = true;
    }

    uint32_t hud_hash = compute_hud_hash();
    if (hud_hash != g_last_hud_hash) {
        g_last_hud_hash = hud_hash;
        mark_all_hud_dirty();
    }

    bool hud_fallback_needed = false;
    if (surf->need_full) {
        memset(surf->guides, 0, sizeof(surf->guides));
        memcpy(g_frame, g_bg, PVZ_FRAME_BYTES);
        record_flush_y(0, PVZ_H);
        surf->need_full = false;
        surf->prev_count = 0;
        surf->hud_dirty = true;
    } else {
        /* Fast Dirty-Rect Background+HUD Restore (typically restores only 8-18% of screen!) */
        for (int i = 0; i < surf->prev_count; ++i) {
            const pvz_rect_t *r = &surf->prev[i];
            restore_rect_with_hud(r);
            if (has_guide) invalidate_guides(surf, r);
            if (!g_hud_cache_valid && (r->y0 < PVZ_TOP_HUD_H || (r->x1 > PVZ_BOT_HUD_X && r->y1 > PVZ_BOT_HUD_Y))) {
                hud_fallback_needed = true;
            }
        }
    }

    /* Update cached static HUD strip only when HUD state actually changed */
    if (!g_hud_cache_valid && g_top_hud && g_bot_hud) {
        draw_official_hud_regions();
        memcpy(g_top_hud, g_frame, (size_t)PVZ_W * (size_t)PVZ_TOP_HUD_H * sizeof(uint16_t));
        size_t brow = (size_t)PVZ_BOT_HUD_W * sizeof(uint16_t);
        for (int y = 0; y < PVZ_BOT_HUD_H; ++y) {
            memcpy(g_bot_hud + y * PVZ_BOT_HUD_W,
                   g_frame + (PVZ_BOT_HUD_Y + y) * PVZ_W + PVZ_BOT_HUD_X, brow);
        }
        g_hud_cache_valid = true;
        surf->hud_dirty = false;
    } else if (surf->hud_dirty) {
        if (g_hud_cache_valid && g_top_hud && g_bot_hud) {
            blit_hud_cache_to_frame();
            surf->hud_dirty = false;
        } else {
            hud_fallback_needed = true;
        }
    }

    if (has_guide) draw_guides(surf);

    /* Row-ordered 2.5D entities (recording tight dirty rects) */
    for (int r = 0; r < PVZ_ROWS; ++r) {
        int fy = PVZ_LAWN_Y0 + r * PVZ_CELL_H + PVZ_CELL_H - 6;

        const pvz_mower_t *m = &g_game.mowers[r];
        if (m->present) {
            fill_ellipse((int)m->x, fy - 2, 24, 6, rgb565(12, 22, 10), 115, true);
            if (!blit_anim(PVZ_ANIM_LAWNMOWER, 0, false, (int)m->x, fy, BLIT_NORMAL, 255, true)) {
                fill_rect((int)m->x - 22, fy - 30, 44, 28, rgb565(212, 42, 42), 255);
                record_dirty((int)m->x - 22, fy - 30, (int)m->x + 22, fy - 2);
            }
        }

        for (int c = 0; c < PVZ_COLS; ++c) {
            const pvz_plant_t *p = &g_game.grid[r][c];
            if (!p->alive) continue;
            int px = PVZ_LAWN_X0 + c * PVZ_CELL_W + PVZ_CELL_W / 2;
            int py = fy;
            if (p->kind == PVZ_PLANT_SQUASH && p->state == 1) {
                float u = 1.0f - (float)p->action_ms / 560.0f;
                px = (int)((float)px + ((float)p->target_x - (float)px) * u);
                py += p->jump_y;
            }
            fill_ellipse(px, fy - 2, 23, 6, rgb565(10, 26, 10), 110, true);
            int mode = p->flash_ms ? BLIT_FLASH : BLIT_NORMAL;
            if (!blit_anim(plant_anim_for(p), p->anim_ms, plant_anim_loops(p), px, py, mode, 255, true)) {
                fill_ellipse(px, py - 24, 20, 20, rgb565(78, 212, 74), 255, true);
            }
            if (p->kind == PVZ_PLANT_POTATOMINE && p->state == 0) {
                int bw = 44, fill = bw - (int)((uint64_t)p->sub_ms * (uint64_t)bw / 9500u);
                if (fill < 0) fill = 0;
                fill_rect(px - bw / 2, fy - 4, bw, 5, rgb565(40, 28, 16), 210);
                fill_rect(px - bw / 2, fy - 4, fill, 5, rgb565(255, 198, 56), 255);
                record_dirty(px - bw / 2, fy - 4, px + bw / 2, fy + 1);
            }
        }

        for (int i = 0; i < (int)(sizeof(g_game.zombies) / sizeof(g_game.zombies[0])); ++i) {
            const pvz_zombie_t *z = &g_game.zombies[i];
            if (!z->alive || z->row != r) continue;
            int zx = (int)z->x;
            fill_ellipse(zx, fy - 2, 22, 6, rgb565(10, 18, 10), 118, true);
            bool loop = (z->state == PVZ_ZSTATE_WALK || z->state == PVZ_ZSTATE_EAT);
            int mode = z->flash_ms ? BLIT_FLASH : (z->chill_ms ? BLIT_CHILL : BLIT_NORMAL);
            uint8_t al = 255;
            uint32_t fade_start = (z->state == PVZ_ZSTATE_BOOM) ? 1280u : 1150u;
            if (!loop && z->state_ms > fade_start) {
                uint32_t over = z->state_ms - fade_start;
                al = over >= 300u ? 0u : (uint8_t)(255u - over * 255u / 300u);
            }
            if (!blit_anim(zombie_anim_for(z), z->anim_ms, loop, zx, fy + 2, mode, al, true)) {
                fill_rect(zx - 15, fy - 58, 30, 56, rgb565(126, 152, 118), al);
                record_dirty(zx - 15, fy - 58, zx + 15, fy - 2);
            }
            if (!g_hud_cache_valid && (r == 0 || (r == 4 && zx > 820))) hud_fallback_needed = true;
        }

        for (int i = 0; i < (int)(sizeof(g_game.bullets) / sizeof(g_game.bullets[0])); ++i) {
            const pvz_bullet_t *b = &g_game.bullets[i];
            if (!b->alive || b->row != r) continue;
            if (!blit_anim(b->ice ? PVZ_ANIM_PEA_ICE : PVZ_ANIM_PEA_NORMAL, 0, false, (int)b->x, (int)b->y, BLIT_NORMAL, 255, true)) {
                fill_ellipse((int)b->x, (int)b->y, 9, 9, b->ice ? rgb565(120, 224, 255) : rgb565(124, 232, 64), 255, true);
            }
        }

        for (int i = 0; i < (int)(sizeof(g_game.fx) / sizeof(g_game.fx[0])); ++i) {
            const pvz_fx_t *f = &g_game.fx[i];
            if (!f->alive || f->row != r) continue;
            uint8_t al = (uint8_t)(255u - (f->age_ms * 180u) / (f->duration_ms ? f->duration_ms : 1u));
            if (f->kind == PVZ_FX_PEA_SPLASH) {
                blit_anim(PVZ_ANIM_PEA_SPLASH, 0, false, (int)f->x, (int)f->y, BLIT_NORMAL, al, true);
            } else if (f->kind == PVZ_FX_BOOM) {
                blit_anim(PVZ_ANIM_BOOM, 0, false, (int)f->x, (int)f->y, BLIT_NORMAL, al, true);
            } else if (f->kind == PVZ_FX_SPUDOW) {
                blit_anim(PVZ_ANIM_POTATO_BOOM, 0, false, (int)f->x, (int)f->y, BLIT_NORMAL, al, true);
            } else if (f->kind == PVZ_FX_JALAPENO_FIRE) {
                blit_anim(PVZ_ANIM_JALAPENO_FIRE, f->age_ms, false, (int)f->x - 160, (int)f->y, BLIT_NORMAL, al, true);
                blit_anim(PVZ_ANIM_JALAPENO_FIRE, f->age_ms + 80u, false, (int)f->x + 170, (int)f->y, BLIT_NORMAL, al, true);
            } else if (f->kind == PVZ_FX_ZOMBIE_HEAD) {
                uint8_t hal = f->age_ms > 640u ? (uint8_t)(255u - (f->age_ms - 640u) * 255u / 280u) : 255u;
                blit_anim(PVZ_ANIM_ZOMBIE_HEAD, f->age_ms, false, (int)f->x, (int)f->y, BLIT_NORMAL, hal, true);
            } else if (f->kind == PVZ_FX_DIRT) {
                int sp = (int)(f->age_ms / 14u);
                fill_ellipse((int)f->x - sp, (int)f->y - sp / 2, 7, 5, rgb565(132, 94, 52), al, true);
                fill_ellipse((int)f->x + sp, (int)f->y - sp / 2, 7, 5, rgb565(112, 78, 42), al, true);
            }
        }
    }

    /* Layer top opaque widgets above row-0 heads without clipping open sky gaps,
     * and alpha-composite bottom-right FlagMeter so row-4 zombie legs stay 100% visible! */
    if (g_hud_cache_valid && g_top_hud && g_bot_hud) {
        bool bot_overlap = g_cur_overflow;
        if (g_cur_overflow) {
            pvz_rect_t top_all = { 0, 0, PVZ_W, PVZ_TOP_HUD_H };
            restore_top_hud_over_rect(&top_all);
        } else {
            for (int i = 0; i < g_cur_rect_count; ++i) {
                const pvz_rect_t *r = &g_cur_rects[i];
                restore_top_hud_over_rect(r);
                if (r->x1 > PVZ_BOT_HUD_X && r->y1 > PVZ_BOT_HUD_Y) {
                    bot_overlap = true;
                }
            }
        }
        if (bot_overlap) {
            draw_bot_hud_overlay();
            record_flush_y(PVZ_BOT_HUD_Y, PVZ_H);
        }
    } else if (hud_fallback_needed) {
        draw_official_hud_regions();
        surf->hud_dirty = false;
    }

    /* Official Wave & Ready-Set-Plant Banners (tracked in dirty rects so they vanish cleanly!) */
    if (g_game.banner_ms > 0u && !has_overlay) {
        int bx = (PVZ_LAWN_X0 + PVZ_LAWN_X1) / 2;
        int by = PVZ_H / 2;
        if (g_game.banner_kind == 3) {
            uint32_t elapsed = g_game.banner_ms >= 2200u ? 0u : (2200u - g_game.banner_ms);
            pvz_anim_id_t aid = elapsed < 700u ? PVZ_ANIM_UI_PREPARE_READY :
                                (elapsed < 1400u ? PVZ_ANIM_UI_PREPARE_SET : PVZ_ANIM_UI_PREPARE_PLANT);
            if (!blit_anim(aid, 0, false, bx, by, BLIT_NORMAL, 255, true)) {
                const char *txt = elapsed < 700u ? "准备…" : (elapsed < 1400u ? "安放…" : "植物！");
                draw_outlined_text(g_font_lg, PVZ_LAWN_X0, by - 14, txt,
                                   rgb565(255, 76, 48), rgb565(32, 8, 4), true, PVZ_LAWN_X1 - PVZ_LAWN_X0);
                record_dirty(PVZ_LAWN_X0 + 180, by - 22, PVZ_LAWN_X1 - 180, by + 26);
            }
        } else if (g_game.banner_kind == 1 && blit_anim(PVZ_ANIM_UI_LARGE_WAVE, 0, false, bx, by, BLIT_NORMAL, 255, true)) {
            /* LargeWave graphic */
        } else if (g_game.banner_kind == 2 && blit_anim(PVZ_ANIM_UI_FINAL_WAVE, 0, false, bx, by, BLIT_NORMAL, 255, true)) {
            /* FinalWave graphic */
        } else {
            draw_outlined_text(g_font_lg, PVZ_LAWN_X0, by - 14, g_game.banner_text,
                               rgb565(255, 236, 98), rgb565(32, 16, 8), true, PVZ_LAWN_X1 - PVZ_LAWN_X0);
            record_dirty(PVZ_LAWN_X0 + 180, by - 22, PVZ_LAWN_X1 - 180, by + 26);
        }
    }

    /* Collectible Suns float on top of HUD & lawn */
    for (int i = 0; i < (int)(sizeof(g_game.suns) / sizeof(g_game.suns[0])); ++i) {
        const pvz_sun_t *s = &g_game.suns[i];
        if (!s->alive) continue;
        uint8_t al = 255;
        if (!s->collecting && s->age_ms > 8200u) al = ((s->age_ms / 120u) & 1u) ? 255 : 120;
        fill_ellipse((int)s->x, (int)s->y, 28, 28, rgb565(255, 232, 92), (uint8_t)(al / 5), true);
        if (!blit_anim(PVZ_ANIM_SUN, s->anim_ms, true, (int)s->x, (int)s->y, BLIT_NORMAL, al, true)) {
            fill_ellipse((int)s->x, (int)s->y, 22, 22, rgb565(255, 224, 60), al, true);
        }
    }

    for (int i = 0; i < (int)(sizeof(g_game.fx) / sizeof(g_game.fx[0])); ++i) {
        const pvz_fx_t *f = &g_game.fx[i];
        if (!f->alive || f->kind != PVZ_FX_SUN_SPARK) continue;
        int rad = 16 + (int)(f->age_ms / 10u);
        uint8_t al = (uint8_t)(220u - (f->age_ms * 220u) / (f->duration_ms ? f->duration_ms : 1u));
        fill_ellipse((int)f->x, (int)f->y, rad, rad, rgb565(255, 246, 150), al / 2, true);
    }

    /* Live Drag-to-Plant / Drag-Shovel Ghost Preview & Floating Cursor (dirty-rect tracked!) */
    if (!has_overlay && g_touch.dragging && (g_touch.moved || g_touch.cur_y >= PVZ_LAWN_Y0)) {
        int tx = g_touch.cur_x, ty = g_touch.cur_y;
        if (tx >= PVZ_LAWN_X0 && tx < PVZ_LAWN_X1 && ty >= PVZ_LAWN_Y0 && ty < PVZ_H) {
            int col = (tx - PVZ_LAWN_X0) / PVZ_CELL_W;
            int row = ty >= PVZ_LAWN_Y1 ? (PVZ_ROWS - 1) : ((ty - PVZ_LAWN_Y0) / PVZ_CELL_H);
            int gx = PVZ_LAWN_X0 + col * PVZ_CELL_W;
            int gy = PVZ_LAWN_Y0 + row * PVZ_CELL_H;
            bool occ = g_game.grid[row][col].alive;
            record_dirty(gx, gy, gx + PVZ_CELL_W, gy + PVZ_CELL_H);
            if (g_touch.from_shovel) {
                uint16_t colr = occ ? rgb565(255, 92, 52) : rgb565(180, 180, 180);
                fill_rect(gx + 3, gy + 3, PVZ_CELL_W - 6, PVZ_CELL_H - 6, colr, occ ? 105 : 42);
                draw_rect_border(gx + 2, gy + 2, PVZ_CELL_W - 4, PVZ_CELL_H - 4, 2,
                                 occ ? rgb565(255, 224, 96) : rgb565(200, 200, 200), 220);
            } else if (g_touch.card_slot >= 0 && g_touch.card_slot < PVZ_PLANT_COUNT) {
                if (!occ) {
                    fill_rect(gx + 3, gy + 3, PVZ_CELL_W - 6, PVZ_CELL_H - 6, rgb565(140, 255, 110), 62);
                    draw_rect_border(gx + 2, gy + 2, PVZ_CELL_W - 4, PVZ_CELL_H - 4, 2, rgb565(235, 255, 128), 220);
                    blit_anim(plant_idle_anim((pvz_plant_kind_t)g_touch.card_slot), 0, false,
                              gx + PVZ_CELL_W / 2, gy + PVZ_CELL_H - 6, BLIT_NORMAL, 140, true);
                } else {
                    fill_rect(gx + 3, gy + 3, PVZ_CELL_W - 6, PVZ_CELL_H - 6, rgb565(240, 64, 52), 76);
                    draw_rect_border(gx + 2, gy + 2, PVZ_CELL_W - 4, PVZ_CELL_H - 4, 2, rgb565(255, 120, 100), 210);
                }
            }
        }
        if (g_touch.from_shovel) {
            blit_anim(PVZ_ANIM_UI_SHOVEL, 0, false, tx + 6, ty - 12, BLIT_FLASH, 240, true);
        } else if (g_touch.card_slot >= 0 && g_touch.card_slot < PVZ_PLANT_COUNT) {
            blit_anim(plant_idle_anim((pvz_plant_kind_t)g_touch.card_slot), g_game.clock_ms, true,
                      tx, ty + 6, BLIT_NORMAL, 230, true);
        }
    }

    if (has_overlay) {
        draw_official_overlays();
        surf->need_full = false;
        surf->overlay_drawn = true;
        surf->prev_count = 0;
        record_flush_y(0, PVZ_H);
    } else if (g_cur_overflow) {
        surf->need_full = true;
        surf->prev_count = 0;
    } else {
        memcpy(surf->prev, g_cur_rects, (size_t)g_cur_rect_count * sizeof(pvz_rect_t));
        surf->prev_count = g_cur_rect_count;
    }
}

/* ============================================================================
 * Touch Input Routing
 * ========================================================================== */

static bool in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static bool lawn_tile_at(int x, int y, int *out_row, int *out_col)
{
    if (x < PVZ_LAWN_X0 || x >= PVZ_LAWN_X1 || y < PVZ_LAWN_Y0 || y >= PVZ_H) return false;
    *out_col = (x - PVZ_LAWN_X0) / PVZ_CELL_W;
    *out_row = (y >= PVZ_LAWN_Y1) ? (PVZ_ROWS - 1) : ((y - PVZ_LAWN_Y0) / PVZ_CELL_H);
    return true;
}

void pvz_tap(int x, int y)
{
    if (x < 0 || x >= PVZ_W || y < 0 || y >= PVZ_H) return;

    if (g_in_menu) {
        if (in_rect(x, y, 932, 110, 196, 76)) {
            g_in_menu = false;
            pvz_set_stage(PVZ_STAGE_DAY_1);
        } else if (in_rect(x, y, 939, 189, 178, 46)) {
            g_in_menu = false;
            pvz_set_stage(PVZ_STAGE_NIGHT_1);
        } else if (in_rect(x, y, 937, 243, 178, 46)) {
            g_in_menu = false;
            pvz_set_stage(PVZ_STAGE_ENDLESS);
        } else if (in_rect(x, y, 1070, 356, 86, 68)) {
            pvz_toggle_mute();
            pvz_sound_play(PVZ_SFX_CLICK);
            mark_all_full_redraw();
        }
        return;
    }

    int cx = PVZ_W / 2, cy = PVZ_H / 2;
    if (g_game.paused) {
        if (in_rect(x, y, cx - 38, 142, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_toggle_mute();
            pvz_sound_play(PVZ_SFX_CLICK);
            mark_all_full_redraw();
        } else if (in_rect(x, y, cx - 38, 188, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            g_game.paused = false;
            pvz_set_stage((g_game.stage + 1) % PVZ_STAGE_COUNT);
        } else if (in_rect(x, y, cx - 38, 234, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            g_game.paused = false;
            pvz_restart_stage();
        } else if (in_rect(x, y, cx - 38, 280, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            g_game.paused = false;
            pvz_show_main_menu(true);
        } else if (in_rect(x, y, cx - 140, 330, 280, 68) || !in_rect(x, y, cx - 155, 45, 310, 360)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            g_game.paused = false;
            mark_all_full_redraw();
        }
        return;
    }
    if (g_game.victory) {
        if (in_rect(x, y, cx - 118, cy + 56, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_set_stage((g_game.stage + 1) % PVZ_STAGE_COUNT);
        } else if (in_rect(x, y, cx + 10, cy + 56, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            pvz_show_main_menu(true);
        }
        return;
    }
    if (g_game.game_over) {
        if (in_rect(x, y, cx - 118, cy + 48, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_restart_stage();
        } else if (in_rect(x, y, cx + 10, cy + 48, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            pvz_show_main_menu(true);
        }
        return;
    }

    if (pvz_game_collect_sun_at(&g_game, x, y)) return;

    if (y < PVZ_LAWN_Y0) {
        for (int slot = 0; slot < PVZ_PLANT_COUNT; ++slot) {
            int sx = PVZ_CARD_X0 + slot * PVZ_CARD_STEP;
            if (in_rect(x, y, sx - 2, PVZ_CARD_Y0 - 2, PVZ_CARD_W + 4, PVZ_CARD_H + 4)) {
                if (pvz_game_select_card(&g_game, (pvz_plant_kind_t)slot)) {
                    pvz_sound_play(PVZ_SFX_CLICK);
                }
                return;
            }
        }
        if (in_rect(x, y, PVZ_SHOVEL_X - 4, PVZ_SHOVEL_Y - 6, PVZ_SHOVEL_W + 8, PVZ_SHOVEL_H + 12)) {
            g_game.shovel_armed = !g_game.shovel_armed;
            if (g_game.shovel_armed) g_game.selected_card = PVZ_PLANT_NONE;
            pvz_sound_play(PVZ_SFX_SHOVEL);
            return;
        }
        if (in_rect(x, y, PVZ_SPEED_BTN_X, PVZ_SPEED_BTN_Y, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            pvz_toggle_speed();
            return;
        }
        if (in_rect(x, y, PVZ_MENU_BTN_X, PVZ_MENU_BTN_Y, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            pvz_toggle_pause();
            return;
        }
        pvz_game_cancel_tool(&g_game);
        return;
    }

    int row = 0, col = 0;
    if (lawn_tile_at(x, y, &row, &col)) {
        if (g_game.shovel_armed) pvz_game_shovel_at(&g_game, row, col);
        else if (g_game.selected_card != PVZ_PLANT_NONE) pvz_game_plant_at(&g_game, row, col);
        return;
    }

    pvz_game_cancel_tool(&g_game);
}

void pvz_pointer_down(int x, int y)
{
    if (x < 0 || x >= PVZ_W || y < 0 || y >= PVZ_H) return;
    memset(&g_touch, 0, sizeof(g_touch));
    g_touch.card_slot = -1;

    if (g_in_menu || g_game.paused || g_game.victory || g_game.game_over) {
        pvz_tap(x, y);
        return;
    }

    if (pvz_game_collect_sun_at(&g_game, x, y)) {
        g_touch.active = true;
        g_touch.down_x = g_touch.cur_x = x;
        g_touch.down_y = g_touch.cur_y = y;
        return;
    }

    if (y < PVZ_LAWN_Y0) {
        for (int slot = 0; slot < PVZ_PLANT_COUNT; ++slot) {
            int sx = PVZ_CARD_X0 + slot * PVZ_CARD_STEP;
            if (in_rect(x, y, sx - 2, PVZ_CARD_Y0 - 2, PVZ_CARD_W + 4, PVZ_CARD_H + 4)) {
                const pvz_plant_def_t *def = &pvz_plant_defs[slot];
                if (g_game.sun >= def->cost && g_game.card_cd_ms[slot] == 0u) {
                    bool was_same = (g_game.selected_card == slot);
                    g_game.shovel_armed = false;
                    g_game.selected_card = slot;
                    pvz_sound_play(PVZ_SFX_CLICK);
                    g_touch = (pvz_touch_t){
                        .active = true, .dragging = true, .moved = false,
                        .from_shovel = false, .was_same = was_same, .card_slot = slot,
                        .down_x = x, .down_y = y, .cur_x = x, .cur_y = y
                    };
                } else {
                    pvz_sound_play(PVZ_SFX_BUZZER);
                }
                return;
            }
        }
        if (in_rect(x, y, PVZ_SHOVEL_X - 4, PVZ_SHOVEL_Y - 6, PVZ_SHOVEL_W + 8, PVZ_SHOVEL_H + 12)) {
            bool was_armed = g_game.shovel_armed;
            g_game.shovel_armed = true;
            g_game.selected_card = PVZ_PLANT_NONE;
            pvz_sound_play(PVZ_SFX_SHOVEL);
            g_touch = (pvz_touch_t){
                .active = true, .dragging = true, .moved = false,
                .from_shovel = true, .was_same = was_armed, .card_slot = -1,
                .down_x = x, .down_y = y, .cur_x = x, .cur_y = y
            };
            return;
        }
        if (in_rect(x, y, PVZ_SPEED_BTN_X, PVZ_SPEED_BTN_Y, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            pvz_toggle_speed();
            return;
        }
        if (in_rect(x, y, PVZ_MENU_BTN_X, PVZ_MENU_BTN_Y, PVZ_STONE_BTN_W, PVZ_STONE_BTN_H)) {
            pvz_sound_play(PVZ_SFX_CLICK);
            pvz_toggle_pause();
            return;
        }
        pvz_game_cancel_tool(&g_game);
        return;
    }

    int row = 0, col = 0;
    if (lawn_tile_at(x, y, &row, &col)) {
        if (g_game.shovel_armed) pvz_game_shovel_at(&g_game, row, col);
        else if (g_game.selected_card != PVZ_PLANT_NONE) pvz_game_plant_at(&g_game, row, col);
        g_touch.active = true;
        g_touch.down_x = g_touch.cur_x = x;
        g_touch.down_y = g_touch.cur_y = y;
        return;
    }

    pvz_game_cancel_tool(&g_game);
}

void pvz_pointer_move(int x, int y)
{
    if (!g_touch.active) return;
    if (x < 0) x = 0; else if (x >= PVZ_W) x = PVZ_W - 1;
    if (y < 0) y = 0; else if (y >= PVZ_H) y = PVZ_H - 1;
    g_touch.cur_x = x;
    g_touch.cur_y = y;
    if (abs(x - g_touch.down_x) + abs(y - g_touch.down_y) >= 14) {
        g_touch.moved = true;
    }
    if (!g_in_menu && !g_game.paused && !g_game.victory && !g_game.game_over) {
        pvz_game_collect_sun_at(&g_game, x, y);
    }
}

void pvz_pointer_up(int x, int y)
{
    if (!g_touch.active) return;
    if (x < 0) x = 0; else if (x >= PVZ_W) x = PVZ_W - 1;
    if (y < 0) y = 0; else if (y >= PVZ_H) y = PVZ_H - 1;

    if (g_touch.dragging && !g_in_menu && !g_game.paused && !g_game.victory && !g_game.game_over) {
        if (g_touch.moved || y >= PVZ_LAWN_Y0) {
            int row = 0, col = 0;
            if (lawn_tile_at(x, y, &row, &col)) {
                if (g_touch.from_shovel) {
                    pvz_game_shovel_at(&g_game, row, col);
                } else if (!pvz_game_plant_at(&g_game, row, col)) {
                    pvz_game_cancel_tool(&g_game);
                }
            } else {
                pvz_game_cancel_tool(&g_game);
            }
        } else if (g_touch.was_same) {
            pvz_game_cancel_tool(&g_game);
        }
    }

    memset(&g_touch, 0, sizeof(g_touch));
    g_touch.card_slot = -1;
}

void pvz_pointer_cancel(void)
{
    if (g_touch.dragging && g_touch.moved) {
        pvz_game_cancel_tool(&g_game);
    }
    memset(&g_touch, 0, sizeof(g_touch));
    g_touch.card_slot = -1;
}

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

static void sync_bgm_state(void)
{
    if (g_in_menu) {
        pvz_sound_set_bgm(PVZ_BGM_MENU);
        pvz_sound_set_ducked(false);
    } else {
        pvz_bgm_t track = (g_game.is_night || g_game.stage == PVZ_STAGE_ENDLESS)
                          ? PVZ_BGM_NIGHT : PVZ_BGM_DAY;
        pvz_sound_set_bgm(track);
        pvz_sound_set_ducked(g_game.paused || g_game.victory || g_game.game_over);
    }
}

void pvz_step(uint32_t dt_ms)
{
    if (!g_in_menu) {
        pvz_game_step(&g_game, dt_ms);
        bool persist_dirty = false;
        if (g_game.victory && !g_victory_recorded) {
            g_victory_recorded = true;
            uint8_t cleared = (uint8_t)(g_game.stage + 1);
            if (cleared > g_persist.max_stage_cleared && cleared <= PVZ_STAGE_COUNT) {
                g_persist.max_stage_cleared = cleared;
                persist_dirty = true;
            }
        }
        if (g_game.stage == PVZ_STAGE_ENDLESS &&
            g_game.wave_index > (int)g_persist.best_endless_wave) {
            g_persist.best_endless_wave = (uint16_t)g_game.wave_index;
            persist_dirty = true;
        }
        if (persist_dirty) persist_save();
    }
    sync_bgm_state();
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
        printf("[PvZ] steady fps=%u.%u ren=%uus rot=%uus wait=%uus stg=%d art=%d/%d heap=%d alloc_fail=%u\n",
               fps10 / 10u, fps10 % 10u,
               (unsigned)(g_stat_render_us / f),
               (unsigned)(g_stat_rot_us / f),
               (unsigned)(g_stat_wait_us / f),
               g_game.stage, (int)g_bg_loaded, g_atlas.raw != NULL ? 1 : 0, get_malloc_remain_heap_size(), g_alloc_failures);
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
    /* Release both the 5 MiB atlas and the 1.2 MiB audio pack before reallocating
     * so hot USB PVZRELOAD never suffers SDRAM fragmentation. */
    free_atlas();
    pvz_sound_unload_bgm();
    g_bg_variant = -1;
    load_background_variant(g_in_menu ? 2 : (g_game.is_night ? 1 : 0));
    load_sprites();
    pvz_sound_reload_bgm();
    sync_bgm_state();
    mark_all_full_redraw();
    render_scene_into(&g_surfaces[0]);
    g_img_dsc.data = (const uint8_t *)g_surfaces[0].data;
    if (g_image) lv_obj_invalidate(g_image);
    return g_bg_loaded && g_atlas.raw != NULL;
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

void pvz_show_main_menu(bool show)
{
    g_in_menu = show;
    load_background_variant(show ? 2 : (g_game.is_night ? 1 : 0));
    sync_bgm_state();
    mark_all_full_redraw();
}

void pvz_set_stage(int stage)
{
    g_in_menu = false;
    g_victory_recorded = false;
    pvz_game_init(&g_game, stage);
    load_background_variant(g_game.is_night ? 1 : 0);
    sync_bgm_state();
    pvz_sound_play(PVZ_SFX_READY_SET);
    mark_all_full_redraw();
}

void pvz_restart_stage(void)
{
    g_in_menu = false;
    g_victory_recorded = false;
    pvz_game_init(&g_game, g_game.stage);
    sync_bgm_state();
    pvz_sound_play(PVZ_SFX_READY_SET);
    mark_all_full_redraw();
}

void pvz_toggle_speed(void) { g_game.speed_x = (g_game.speed_x == 2) ? 1 : 2; mark_all_hud_dirty(); }
void pvz_toggle_pause(void) { if (!g_in_menu && !g_game.victory && !g_game.game_over) { g_game.paused = !g_game.paused; sync_bgm_state(); mark_all_full_redraw(); } }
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
    *out = (pvz_stats_t){
        .stage = g_game.stage,
        .sun = g_game.sun,
        .plants_alive = pvz_game_count_plants(&g_game),
        .zombies_alive = pvz_game_count_zombies(&g_game),
        .zombies_killed = g_game.total_killed,
        .wave_current = g_game.wave_index,
        .wave_total = g_game.wave_total,
        .speed_x = g_game.speed_x,
        .in_menu = g_in_menu,
        .paused = g_game.paused,
        .muted = pvz_sound_is_muted(),
        .victory = g_game.victory,
        .game_over = g_game.game_over,
        .art_ready = g_atlas.raw != NULL,
        .bg_ready = g_bg_loaded
    };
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
    printf("[PvZ] pipeline=%s\n", g_surfaces[1].data ? "double-async" : "single-sync");
#endif

    g_frame = g_surfaces[0].data;
    g_surf_idx = 0;
    g_in_menu = true;
    g_last_hud_hash = 0;
    g_last_scene_hash = 0xFFFFFFFFu;
    mark_all_full_redraw();

    g_victory_recorded = false;
    persist_load();
    pvz_game_init(&g_game, PVZ_STAGE_DAY_1);
#ifdef CONFIG_PVZ
    wait_sd_ready_once();
    if (storage_device_ready() && !pvz_recover_assets()) printf("[PvZ] asset recovery pending\n");
#endif
    load_background_variant(2);
    load_sprites();
    load_fonts();
    pvz_sound_init(g_persist.muted != 0u);
    sync_bgm_state();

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
