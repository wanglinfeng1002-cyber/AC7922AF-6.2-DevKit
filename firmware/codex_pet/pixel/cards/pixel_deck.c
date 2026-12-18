#include "pixel_deck.h"
#include "pixel_mic_dsp.h"
#include "cards.h"
#include "device_settings.h"
#include "../desk_usb.h"
#include "../stb_image.h"
#include "src/misc/lv_area_private.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CONFIG_PIXEL_TARGET
#include "asm/dcache.h"
#include "codex_link.h"
#include "system/malloc.h"
#endif

typedef struct {
    const uint8_t *data;
    size_t size;
} pixel_skin_strip_t;

#include "../assets/pixel_deck_skin.inc"

enum {
    INK = 0x071413, DIM = 0x25403b, MINT = 0xa6ead1, AMBER = 0xffd838,
    LIME = 0xbbff27, CYAN = 0x19dbed, PINK = 0xff3198, PURPLE = 0xbb5bff,
    RED = 0xff6341, ART_SIDE = 272, ART_X = 171, ART_Y = 81, HISTORY = 48,
    COVER_R = 133, SKIN_R = 132, HOLE_R = 11, SPIN_PERIOD_MS = 20000,
    PAUSE_X = 893, PAUSE_Y = 352, PAUSE_W = 42, PAUSE_H = 44,
    SPECTRUM_COLUMNS = 39, FULL_SCALE = 10000, FRAME_MS = 33, ROLL_MS = 200,
    SPEC_FLOOR = 4500, SPEC_RELEASE = 220, PEAK_HOLD_MS = 260, DISSOLVE_MS = 180,
    MANUAL_OVERRIDE_MS = 10000, MUSIC_IDLE_MS = 30000, MIC_HOLD_MS = 220,
    PEAK_COLOR = 0xedf2ec
};
enum { MUSIC_PAGE, MONITOR_PAGE };
enum { QUEUE, PREVIOUS, TOGGLE, NEXT, VOLUME, QUIETER, LOUDER };

typedef struct {
    uint8_t *mask;
    uint16_t box_w, box_h, w, h;
    uint8_t sx, sy;
    bool bold, scroll;
    int offset, dir;
    uint32_t dwell_tick;
} pixel_label_t;

static pixel_label_t text_masks[10];
static unsigned text_mask_count;
static pixel_label_t popup_masks[4];
static unsigned popup_mask_count;
static lv_obj_t *font_probe;
static lv_obj_t *overlay, *pages[2], *record, *spectrum, *left_level, *right_level, *seek, *pause_icon;
static lv_obj_t *song_label, *artist_label, *lyric_labels[3], *time_labels[2], *keys[5], *options;
static lv_obj_t *temp_label, *temp_hint, *load_label[3], *memory_total, *net_label[2], *link_label;
static lv_obj_t *thermal_bar, *chart, *loads[2], *ram;
static lv_obj_t *volume_label, *volume_bar, *dissolve_overlay;
static lv_timer_t *clock_timer;
static uint16_t *record_pixels;
static lv_image_dsc_t record_image;
enum { SKIN_STRIPS = (DESK_H + PIXEL_SKIN_ROWS - 1) / PIXEL_SKIN_ROWS };
_Static_assert(sizeof(music_skin) / sizeof(music_skin[0]) == SKIN_STRIPS, "music skin height");
_Static_assert(sizeof(monitor_skin) / sizeof(monitor_skin[0]) == SKIN_STRIPS, "monitor skin height");
static lv_obj_t *skin[2][SKIN_STRIPS];
static lv_image_dsc_t skin_image[2][SKIN_STRIPS], pause_image, thermal_image;
static bool skin_seen[2];
static const uint16_t *cover_source;
static unsigned angle, art_revision, painted_revision;
static unsigned angle_ms;
static uint32_t spin_tick, manual_tick, idle_tick, dissolve_tick, dissolve_age;
static int pending_page;
static bool manual_override, play_switch_pending, dissolving;
static char song[384], artist[384], lyrics[3][481];
static bool playing, online, seeking, armed, sliding, standalone;
static unsigned controls, elapsed, duration, seek_position;
static uint8_t bands[PIXEL_BANDS];
static unsigned levels[2];
static uint8_t mic_bands[PIXEL_BANDS];
static unsigned mic_levels[2];
static uint32_t mic_tick;
#ifdef CONFIG_PIXEL_TARGET
static bool mic_listening;
#endif
typedef struct {
    int value, peak;
    uint32_t peak_tick;
} audio_meter_t;
static audio_meter_t band_meter[SPECTRUM_COLUMNS], vu_meter[2];
static int spec_env;
static int current, temperature = -1, usage[3] = {-1, -1, -1}, speed[2] = {-1, -1};
static int disp_temp, disp_load[3];
static unsigned used_mib, total_mib, temp_index, temp_count;
static uint8_t temp_history[HISTORY];
static lv_point_t press_start;
typedef struct {
    char prev_text[16];
    uint32_t roll_tick, roll_ms, prev_color;
    int base_cx, base_cy;
    bool odometer, split_unit;
    uint32_t unit_color;
} pixel_num_t;

static pixel_num_t temp_num, load_num[3], time_num[2];
static pixel_num_t mem_total_num, net_num[2];

static const char numeral_chars[] = "0123456789%-.:/GBMKs ";
static const uint8_t numeral_rows[][7] = {
    {0x1e, 0x33, 0x33, 0x33, 0x33, 0x33, 0x1e}, /* 0 */
    {0x0c, 0x1c, 0x0c, 0x0c, 0x0c, 0x0c, 0x1e}, /* 1 */
    {0x1e, 0x33, 0x03, 0x0e, 0x18, 0x30, 0x3f}, /* 2 */
    {0x1e, 0x33, 0x03, 0x0e, 0x03, 0x33, 0x1e}, /* 3 */
    {0x06, 0x0e, 0x1e, 0x36, 0x3f, 0x06, 0x06}, /* 4 */
    {0x3f, 0x30, 0x3e, 0x03, 0x03, 0x33, 0x1e}, /* 5 */
    {0x1e, 0x30, 0x3e, 0x33, 0x33, 0x33, 0x1e}, /* 6 */
    {0x3f, 0x03, 0x06, 0x0c, 0x0c, 0x0c, 0x0c}, /* 7 */
    {0x1e, 0x33, 0x33, 0x1e, 0x33, 0x33, 0x1e}, /* 8 */
    {0x1e, 0x33, 0x33, 0x1f, 0x03, 0x33, 0x1e}, /* 9 */
    {0x33, 0x36, 0x0c, 0x0c, 0x18, 0x1b, 0x33}, /* % */
    {0x00, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00}, /* - */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x03}, /* . */
    {0x00, 0x03, 0x03, 0x00, 0x03, 0x03, 0x00}, /* : */
    {0x03, 0x03, 0x06, 0x06, 0x0c, 0x18, 0x18}, /* / */
    {0x1e, 0x33, 0x30, 0x37, 0x33, 0x33, 0x1e}, /* G */
    {0x3e, 0x33, 0x33, 0x3e, 0x33, 0x33, 0x3e}, /* B */
    {0x63, 0x77, 0x7f, 0x6b, 0x63, 0x63, 0x63}, /* M */
    {0x33, 0x36, 0x3c, 0x38, 0x3c, 0x36, 0x33}, /* K */
    {0x00, 0x00, 0x0f, 0x18, 0x0e, 0x03, 0x1e}, /* s */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* space */
};

/* Keep the incoming context available across page changes. The approved
 * skins have no clock or weather slots. */
static struct {
    pixel_deck_ext_t ext;
    uint32_t local_epoch;
    int weather_temp, weather_code;
    bool ext_received;
} context;

static void rect_opa(lv_layer_t *layer, int x, int y, int w, int h, uint32_t color, lv_opa_t opacity)
{
    if (w <= 0 || h <= 0) return;
    const lv_area_t area = {x, y, x + w - 1, y + h - 1};
    lv_area_t clip;
    if (!lv_area_intersect(&clip, &area, &layer->_clip_area)) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opacity;
    lv_draw_rect(layer, &d, &area);
}

static void rect(lv_layer_t *layer, int x, int y, int w, int h, uint32_t color)
{
    rect_opa(layer, x, y, w, h, color, LV_OPA_COVER);
}

static lv_obj_t *drawing(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id)
{
    lv_obj_t *obj = card_box(parent, x, y, w, h, INK, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_DRAW_MAIN, (void *)id);
    return obj;
}

static lv_area_t draw_area(lv_event_t *event)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(event), &a);
    return a;
}

static void design_text(lv_obj_t *label, const char *value)
{
    if (!label) return;
    pixel_label_t *m = lv_obj_get_user_data(label);
    if (!strcmp(lv_label_get_text(label), value) && (m->mask || !value[0])) return;

    card_text(label, value);
    free(m->mask);
    m->mask = NULL;
    m->w = m->h = 0;
    m->offset = 0;
    m->dir = 1;
    m->dwell_tick = lv_tick_get();
    lv_obj_set_style_text_opa(label, LV_OPA_COVER, 0);
    if (!value[0] || !font_probe) return;

    lv_obj_set_style_text_font(font_probe, &card_text_14, 0);
    const int box_width = LV_MAX(1, m->box_w / m->sx);
    if (m->scroll) {
        lv_label_set_long_mode(font_probe, LV_LABEL_LONG_CLIP);
        lv_obj_set_size(font_probe, LV_SIZE_CONTENT, card_text_14.line_height);
        lv_label_set_text(font_probe, value);
        lv_obj_update_layout(font_probe);
        const int width = LV_MIN(512, LV_MAX(box_width, lv_obj_get_width(font_probe)));
        lv_obj_set_width(font_probe, width);
    } else {
        lv_label_set_long_mode(font_probe, LV_LABEL_LONG_DOT);
        lv_obj_set_size(font_probe, box_width, card_text_14.line_height);
        lv_label_set_text(font_probe, value);
    }
    lv_obj_update_layout(font_probe);

    lv_draw_buf_t *rendered = lv_snapshot_take(font_probe, LV_COLOR_FORMAT_RGB565);
    if (!rendered) return;
    const int width = rendered->header.w, height = rendered->header.h;
    const uint16_t threshold = 0x8410;
    int left = width, top = height, right = -1, bottom = -1;
    for (int y = 0; y < height; ++y) {
        const uint16_t *row = (const uint16_t *)(rendered->data + y * rendered->header.stride);
        for (int x = 0; x < width; ++x) {
            if (row[x] < threshold) continue;
            left = LV_MIN(left, x);
            right = LV_MAX(right, x);
            top = LV_MIN(top, y);
            bottom = y;
        }
    }
    if (right >= left && bottom >= top) {
        if (m->bold) right = LV_MIN(right + 1, width - 1);
        const int w = right - left + 1, h = bottom - top + 1;
        m->mask = malloc(w * h);
        if (m->mask) {
            for (int y = 0; y < h; ++y) {
                const uint16_t *row = (const uint16_t *)(rendered->data + (top + y) * rendered->header.stride) + left;
                for (int x = 0; x < w; ++x)
                    m->mask[y * w + x] = row[x] >= threshold || (m->bold && x && row[x - 1] >= threshold);
            }
            m->w = w;
            m->h = h;
            lv_obj_set_style_text_opa(label, LV_OPA_TRANSP, 0);
        }
    }
    lv_draw_buf_destroy(rendered);
    lv_obj_invalidate(label);
}

static void draw_pixel_label(lv_event_t *event)
{
    lv_obj_t *label = lv_event_get_target(event);
    const pixel_label_t *m = lv_obj_get_user_data(label);
    if (!m || !m->mask) return;
    const lv_area_t a = draw_area(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    const lv_area_t before = layer->_clip_area;
    lv_area_t clip;
    if (!lv_area_intersect(&clip, &a, &before)) return;
    layer->_clip_area = clip;

    const int natural_w = m->sx * m->w;
    const int draw_w = m->scroll ? natural_w : LV_MIN(m->box_w, natural_w);
    const int draw_h = LV_MIN(m->box_h, m->sy * m->h);
    const int y = a.y1 + (m->box_h - draw_h) / 2;
    int x = a.x1;
    if (m->scroll && natural_w > m->box_w) {
        x -= m->offset;
    } else {
        const lv_text_align_t align = lv_obj_get_style_text_align(label, 0);
        if (align == LV_TEXT_ALIGN_CENTER) x += (m->box_w - draw_w) / 2;
        else if (align == LV_TEXT_ALIGN_RIGHT) x += m->box_w - draw_w;
    }

    const uint32_t color = lv_color_to_u32(lv_obj_get_style_text_color(label, 0));
    for (int row = 0; row < m->h; ++row) {
        const int y0 = y + draw_h * row / m->h;
        const int y1 = y + draw_h * (row + 1) / m->h;
        if (y1 <= clip.y1 || y0 > clip.y2) continue;
        const uint8_t *mask_row = m->mask + row * m->w;
        int col = 0;
        while (col < m->w) {
            if (!mask_row[col]) {
                ++col;
                continue;
            }
            const int start = col++;
            while (col < m->w && mask_row[col]) ++col;
            const int begin = draw_w * start / m->w;
            const int end = draw_w * col / m->w;
            rect(layer, x + begin, y0, end - begin, y1 - y0, color);
        }
    }
    layer->_clip_area = before;
}

static lv_obj_t *make_pixel_label(lv_obj_t *p, int x, int y, int w, int h,
                                  const lv_font_t *fallback_font, uint32_t color, pixel_label_t *m)
{
    lv_obj_t *label = card_label(p, x, y, w, h, fallback_font, color, "");
    card_place(label, x, y, w, h);
    /* Keep the full value on the label; only the snapshot probe applies ellipsis. */
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    lv_obj_set_user_data(label, m);
    lv_obj_add_event_cb(label, draw_pixel_label, LV_EVENT_DRAW_POST, NULL);
    return label;
}

static lv_obj_t *pixel_label(lv_obj_t *p, int x, int y, int w, int h, const lv_font_t *fallback_font,
                             uint32_t color, int sx, int sy, bool bold, bool scroll)
{
    LV_ASSERT(text_mask_count < sizeof(text_masks) / sizeof(text_masks[0]));
    pixel_label_t *m = &text_masks[text_mask_count++];
    *m = (pixel_label_t){.box_w = w, .box_h = h, .sx = sx, .sy = sy, .bold = bold, .scroll = scroll};
    return make_pixel_label(p, x, y, w, h, fallback_font, color, m);
}

static lv_obj_t *popup_pixel_label(lv_obj_t *p, int x, int y, int w, int h, const lv_font_t *fallback_font,
                                   uint32_t color, int sx, int sy)
{
    LV_ASSERT(popup_mask_count < sizeof(popup_masks) / sizeof(popup_masks[0]));
    pixel_label_t *m = &popup_masks[popup_mask_count++];
    *m = (pixel_label_t){.box_w = w, .box_h = h, .sx = sx, .sy = sy};
    return make_pixel_label(p, x, y, w, h, fallback_font, color, m);
}

static void animate_marquee(lv_obj_t *label, uint32_t now)
{
    if (!label || !lv_obj_is_visible(label)) return;
    pixel_label_t *m = lv_obj_get_user_data(label);
    if (!m || !m->mask || !m->scroll || m->sx * m->w <= m->box_w) return;
    const int max_off = m->sx * m->w - m->box_w;
    if (now - m->dwell_tick < 800) return;

    m->offset += m->dir * 2;
    if (m->offset >= max_off) {
        m->offset = max_off;
        m->dir = -1;
        m->dwell_tick = now;
    } else if (m->offset <= 0) {
        m->offset = 0;
        m->dir = 1;
        m->dwell_tick = now;
    }
    lv_obj_invalidate(label);
}

static int numeral_width(char c)
{
    switch (c) {
    case '.': case ':': case ' ': return 2;
    case '/': case 's': return 5;
    case 'M': return 7;
    default: return 6;
    }
}

static int numeral_columns(const char *first, const char *end)
{
    if (first == end) return 0;
    int cols = numeral_width(*first);
    for (const char *c = first + 1; c < end; ++c) cols += 1 + numeral_width(*c);
    return cols;
}

static void draw_numeral_run(lv_layer_t *layer, const char *first, const char *end,
                             int x, int y, int cx, int cy, uint32_t color)
{
    for (const char *c = first; c < end; ++c) {
        const int width = numeral_width(*c);
        const char *glyph = strchr(numeral_chars, *c);
        if (glyph) {
            const uint8_t *rows = numeral_rows[glyph - numeral_chars];
            for (int row = 0; row < 7; ++row) {
                const int py = y + row * cy;
                int col = 0;
                while (col < width) {
                    if (!(rows[row] & (1u << (width - 1 - col)))) {
                        ++col;
                        continue;
                    }
                    const int start = col++;
                    while (col < width && (rows[row] & (1u << (width - 1 - col)))) ++col;
                    rect(layer, x + start * cx, py, (col - start) * cx, cy, color);
                }
            }
        }
        x += (width + 1) * cx;
    }
}

static void draw_numerals(lv_layer_t *layer, const pixel_num_t *num, const lv_area_t *box,
                          lv_text_align_t align, const char *text, uint32_t color, int dy)
{
    if (!text[0]) return;
    const char *end = text + strlen(text);
    const char *space = num->split_unit ? strchr(text, ' ') : NULL;
    const bool split = space && space > text && space + 1 < end;
    const char *value_end = split ? space : end;
    const int val_cols = numeral_columns(text, value_end);
    const int ucx = 2, ucy = 3, gap = 8;
    const int unit_w = split ? gap + numeral_columns(space + 1, end) * ucx : 0;
    const int box_w = lv_area_get_width(box), box_h = lv_area_get_height(box);
    const int cx = LV_MAX(1, LV_MIN(num->base_cx, (box_w - unit_w) / val_cols));
    const int cy = LV_MAX(1, LV_MIN(num->base_cy, box_h / 7));
    const int val_w = val_cols * cx;
    const int spare = box_w - val_w - unit_w;
    const int y = box->y1 + (box_h - 7 * cy) / 2 + dy;
    int x = box->x1;
    if (align == LV_TEXT_ALIGN_CENTER) x += spare / 2;
    else if (align == LV_TEXT_ALIGN_RIGHT) x += spare;
    draw_numeral_run(layer, text, value_end, x, y, cx, cy, color);
    if (split)
        draw_numeral_run(layer, space + 1, end, x + val_w + gap, y + 7 * (cy - ucy), ucx, ucy, num->unit_color);
}

static void draw_number(lv_event_t *event)
{
    lv_obj_t *label = lv_event_get_target(event);
    const pixel_num_t *num = lv_event_get_user_data(event);
    const lv_area_t box = draw_area(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    const lv_area_t before = layer->_clip_area;
    lv_area_t clip;
    if (!lv_area_intersect(&clip, &box, &before)) return;
    layer->_clip_area = clip;
    const lv_text_align_t align = lv_obj_get_style_text_align(label, 0);
    const uint32_t color = lv_color_to_u32(lv_obj_get_style_text_color(label, 0));
    const int height = lv_area_get_height(&box);
    int dy = 0;
    if (num->prev_text[0]) {
        const int travel = height * (int)num->roll_ms / ROLL_MS;
        draw_numerals(layer, num, &box, align, num->prev_text, num->prev_color, -travel);
        dy = height - travel;
    }
    draw_numerals(layer, num, &box, align, lv_label_get_text(label), color, dy);
    layer->_clip_area = before;
}

static lv_obj_t *number_label(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color,
                              int cx, int cy, lv_text_align_t align, pixel_num_t *num, bool odometer)
{
    lv_obj_t *label = card_label(parent, x, y, w, h, &card_text_18, color, "");
    card_place(label, x, y, w, h);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(label, align, 0);
    lv_obj_set_style_text_opa(label, LV_OPA_TRANSP, 0);
    *num = (pixel_num_t){.base_cx = cx, .base_cy = cy, .odometer = odometer};
    lv_obj_set_user_data(label, num);
    lv_obj_add_event_cb(label, draw_number, LV_EVENT_DRAW_POST, num);
    return label;
}

static void number_text(lv_obj_t *label, const char *value)
{
    const char *old = lv_label_get_text(label);
    if (!strcmp(old, value)) return;
    pixel_num_t *num = lv_obj_get_user_data(label);
    num->prev_text[0] = 0;
    if (num->odometer && old[0] && lv_obj_is_visible(label)) {
        snprintf(num->prev_text, sizeof(num->prev_text), "%s", old);
        num->prev_color = lv_color_to_u32(lv_obj_get_style_text_color(label, 0));
        num->roll_tick = lv_tick_get();
        num->roll_ms = 0;
    }
    card_text(label, value);
}

static void animate_number(lv_obj_t *label, pixel_num_t *num, uint32_t now)
{
    if (!num->prev_text[0]) return;
    num->roll_ms = now - num->roll_tick;
    if (num->roll_ms >= ROLL_MS) num->prev_text[0] = 0;
    lv_obj_invalidate(label);
}

static bool unpack_image(lv_image_dsc_t *image, const uint8_t *compressed, size_t size, int w, int h)
{
    if (image->data) return true;
    const int bytes = w * h * 2;
    uint8_t *pixels = malloc(bytes);
    if (!pixels) {
#ifdef CONFIG_PIXEL_TARGET
        printf("[PixelDeck] alloc failed bytes=%d heap=%d\n", bytes, get_malloc_remain_heap_size());
#endif
        return false;
    }
    if (stbi_zlib_decode_buffer((char *)pixels, bytes, (const char *)compressed, size) != bytes) {
        printf("[PixelDeck] inflate failed %dx%d\n", w, h);
        free(pixels);
        return false;
    }
#ifdef CONFIG_PIXEL_TARGET
    DcuFlushRegion((u32 *)pixels, bytes);
#endif
    *image = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                   .w = w, .h = h, .stride = w * 2},
        .data = pixels, .data_size = bytes,
    };
    return true;
}

static void release_image(lv_obj_t *object, lv_image_dsc_t *image)
{
    if (!image->data) return;
    if (object) lv_image_set_src(object, NULL);
    lv_image_cache_drop(image);
    free((void *)image->data);
    memset(image, 0, sizeof(*image));
}

static const uint16_t *skin_row(int page, int y)
{
    const uint16_t *strip = (const uint16_t *)skin_image[page][y / PIXEL_SKIN_ROWS].data;
    return strip ? strip + (y % PIXEL_SKIN_ROWS) * DESK_W : NULL;
}

static void render_record(void)
{
    if (!record_pixels || !skin_image[MUSIC_PAGE][0].data) return;
    int32_t sine = lv_trigo_sin(angle), cosine = lv_trigo_cos(angle);
    const int half = ART_SIDE / 2;
    const int radius = cover_source ? COVER_R : SKIN_R;
    for (int y = 0; y < ART_SIDE; ++y) {
        const int dy = y - half;
        int32_t source_x = -half * cosine + dy * sine;
        int32_t source_y = half * sine + dy * cosine;
        const uint16_t *art = skin_row(MUSIC_PAGE, ART_Y + y);
        for (int x = 0; x < ART_SIDE; ++x) {
            const int dx = x - half;
            const int rr = dx * dx + dy * dy;
            uint16_t pixel = art[ART_X + x];
            if (rr <= radius * radius && rr > HOLE_R * HOLE_R) {
                const int rx = source_x >> LV_TRIGO_SHIFT;
                const int ry = source_y >> LV_TRIGO_SHIFT;
                if (cover_source) {
                    const int sx = LV_CLAMP(0, (rx + COVER_R) * PIXEL_COVER_SIZE / (2 * COVER_R),
                                            PIXEL_COVER_SIZE - 1);
                    const int sy = LV_CLAMP(0, (ry + COVER_R) * PIXEL_COVER_SIZE / (2 * COVER_R),
                                            PIXEL_COVER_SIZE - 1);
                    pixel = cover_source[sy * PIXEL_COVER_SIZE + sx];
                } else {
                    const int sx = LV_CLAMP(0, rx + half, ART_SIDE - 1);
                    const int sy = LV_CLAMP(0, ry + half, ART_SIDE - 1);
                    pixel = skin_row(MUSIC_PAGE, ART_Y + sy)[ART_X + sx];
                }
            }
            record_pixels[y * ART_SIDE + x] = pixel;
            source_x += cosine;
            source_y -= sine;
        }
    }
#ifdef CONFIG_PIXEL_TARGET
    DcuFlushRegion((u32 *)record_pixels, record_image.data_size);
#endif
    lv_obj_invalidate(record);
    painted_revision = art_revision;
}

static void draw_audio(lv_event_t *event)
{
    const lv_area_t a = draw_area(event);
    lv_layer_t *l = lv_event_get_layer(event);
    const int side = (intptr_t)lv_event_get_user_data(event);
    if (side) {
        const audio_meter_t *m = &vu_meter[side > 0];
        const int lit = m->value < 300 ? 0 : LV_MIN(13, (m->value * 13 + FULL_SCALE / 2) / FULL_SCALE);
        for (int row = 0; row < lit; ++row) {
            const int top = LV_MAX(a.y1 + 2, a.y2 - 41 * row / 2 - 14);
            rect(l, a.x1, top, 26, a.y2 - 41 * row / 2 - top, side < 0 ? CYAN : PURPLE);
        }
        if (m->peak > 0) {
            const int row = LV_CLAMP(0, (m->peak * 13 - 1) / FULL_SCALE, 12);
            const int y = LV_MAX(a.y1, a.y2 - 41 * row / 2 - 17);
            rect(l, a.x1, y, 26, 2, PEAK_COLOR);
        }
        return;
    }
    const uint32_t colors[] = {0xb538f4, 0x18a8e5, 0xb5f949, 0xfce622, 0xffa731, 0xd75124, 0xb13827};
    for (int i = 0; i < SPECTRUM_COLUMNS; ++i) {
        const audio_meter_t *m = &band_meter[i];
        const int x = a.x1 + 619 * i / (SPECTRUM_COLUMNS - 1);
        const int lit = m->value < 400 ? 0 : LV_MIN(7, (m->value * 7 + FULL_SCALE / 2) / FULL_SCALE);
        for (int row = 0; row < lit; ++row)
            rect(l, x, a.y2 - 13 * row - 10, 12, 10, colors[row]);
        if (m->peak > 0) {
            const int row = LV_CLAMP(0, (m->peak * 7 - 1) / FULL_SCALE, 6);
            rect(l, x, a.y2 - 13 * row - 13, 12, 2, PEAK_COLOR);
        }
    }
}

static unsigned selected_time(void)
{
    return LV_MIN(seeking ? seek_position : elapsed, duration);
}

static void draw_seek(lv_event_t *event)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(event), &a);
    lv_layer_t *l = lv_event_get_layer(event);
    const unsigned filled = duration ? (uint64_t)selected_time() * 27 / duration : 0;
    for (unsigned i = 0; i < filled; ++i)
        rect(l, a.x1 + 461 * (int)i / 27, a.y1 + 17, 14, 7, AMBER);
}

static void time_text(lv_obj_t *obj, unsigned sec)
{
    char value[24];
    snprintf(value, sizeof(value), "%02u:%02u", sec / 60, sec % 60);
    number_text(obj, value);
}

static void show_time(void)
{
    time_text(time_labels[0], selected_time());
    time_text(time_labels[1], duration);
    lv_obj_invalidate(seek);
}

static void seek_touch(lv_event_t *event)
{
    lv_indev_t *input = lv_indev_active();
    if (!input || sliding || dissolving) return;
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESS_LOST) {
        seeking = false;
        show_time();
        return;
    }
    if (!(controls & PIXEL_SEEK) || !duration) return;
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING || (code == LV_EVENT_RELEASED && seeking)) {
        lv_area_t a;
        lv_point_t p;
        lv_obj_get_coords(seek, &a);
        lv_indev_get_point(input, &p);
        seeking = true;
        const int span = lv_area_get_width(&a) - 1;
        seek_position = (uint64_t)LV_CLAMP(0, p.x - a.x1, span) * duration / span;
        if (code == LV_EVENT_RELEASED) {
            char action[24];
            snprintf(action, sizeof(action), "seek:%u", seek_position);
            player_request(action);
            elapsed = seek_position;
            seeking = false;
        }
        show_time();
    }
}

static void draw_key(lv_event_t *event)
{
    static const uint8_t icons[][7] = {
        [QUEUE] = {0x00, 0x6f, 0x00, 0x6f, 0x00, 0x6f, 0x00},
        [PREVIOUS] = {0x44, 0x4c, 0x5c, 0x7c, 0x5c, 0x4c, 0x44},
        [TOGGLE] = {0x30, 0x38, 0x3c, 0x3e, 0x3c, 0x38, 0x30},
        [NEXT] = {0x11, 0x19, 0x1d, 0x1f, 0x1d, 0x19, 0x11},
        [VOLUME] = {0x09, 0x1a, 0x79, 0x7d, 0x79, 0x1a, 0x09},
        [QUIETER] = {0, 0, 0, 0x3e, 0, 0, 0},
        [LOUDER] = {0, 0x08, 0x08, 0x3e, 0x08, 0x08, 0},
    };
    const int id = (intptr_t)lv_event_get_user_data(event);
    lv_obj_t *target = lv_event_get_target(event);
    lv_area_t a;
    lv_obj_get_coords(target, &a);
    const unsigned bits[5] = {0, 1, 2, 4, PIXEL_VOLUME};
    const bool disabled = id >= PREVIOUS && id <= VOLUME && !(controls & bits[id]);
    const uint32_t col = disabled ? DIM : id == TOGGLE ? AMBER : MINT;
    const int x = (a.x1 + a.x2 - 27) / 2, y = (a.y1 + a.y2 - 27) / 2;
    lv_layer_t *l = lv_event_get_layer(event);
    const bool held = lv_obj_has_state(target, LV_STATE_PRESSED);
    if (!held && id <= VOLUME && skin_image[MUSIC_PAGE][0].data &&
        (id != TOGGLE || (playing && pause_image.data))) return;
    if (held) rect(l, a.x1, a.y1, lv_area_get_width(&a), lv_area_get_height(&a), DIM);
    for (int row = 0; row < 7; ++row) {
        const unsigned mask = id == TOGGLE && playing ? 0x36 : icons[id][row];
        for (int dot = 0; dot < 7; ++dot)
            if (mask & (0x40 >> dot)) rect(l, x + 4 * dot, y + 4 * row, 4, 4, col);
    }
}

static void key_action(lv_event_t *event);

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, int id)
{
    lv_obj_t *obj = drawing(parent, x, y, w, h, draw_key, id);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(obj, key_action, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    return obj;
}

static void close_options(lv_event_t *event)
{
    (void)event;
    if (!options) return;
    for (unsigned i = 0; i < popup_mask_count; ++i) free(popup_masks[i].mask);
    memset(popup_masks, 0, sizeof(popup_masks));
    popup_mask_count = 0;
    lv_obj_delete(options);
    options = volume_label = volume_bar = NULL;
}

static void draw_volume(lv_event_t *event)
{
    const lv_area_t a = draw_area(event);
    lv_layer_t *l = lv_event_get_layer(event);
    for (int i = 0; i < 20; ++i)
        rect(l, a.x1 + i * 20, a.y1, 16, 14, context.ext.volume_percent > 5 * i ? MINT : DIM);
}

static void paint_volume(void)
{
    if (!volume_label) return;
    const bool available = context.ext_received && context.ext.volume_percent >= 0;
    char value[40] = "电脑音量";
    if (available) snprintf(value, sizeof(value), "电脑音量 %d%%", context.ext.volume_percent);
    design_text(volume_label, value);
    card_visible(volume_bar, available);
    lv_obj_invalidate(volume_bar);
}

static void key_action(lv_event_t *event)
{
    static const char *const actions[] = {NULL, "prev", "toggle", "next", NULL, "vol_down", "vol_up"};
    static const unsigned required[] = {0, 1, 2, 4, PIXEL_VOLUME, PIXEL_VOLUME, PIXEL_VOLUME};
    const int id = (intptr_t)lv_event_get_user_data(event);
    if (sliding || dissolving || (required[id] && !(controls & required[id]))) return;
    if (actions[id]) {
        player_request(actions[id]);
        return;
    }
    if (options) {
        close_options(NULL);
        return;
    }
    options = card_box(pages[MUSIC_PAGE], 748, 221, 452, 132, 0x132726, 0);
    lv_obj_add_flag(options, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_color(options, lv_color_hex(CYAN), 0);
    lv_obj_set_style_border_width(options, 2, 0);
    lv_obj_t *close = desk_button(options, 354, 12, 82, 42, DIM, "", close_options, 0);
    lv_obj_delete(lv_obj_get_child(close, 0));
    lv_obj_t *close_label = popup_pixel_label(close, 0, 0, 82, 42, &card_text_26, 0xf4f6f9, 2, 2);
    lv_obj_set_style_text_align(close_label, LV_TEXT_ALIGN_CENTER, 0);
    design_text(close_label, "关闭");
    if (id == QUEUE) {
        design_text(popup_pixel_label(options, 18, 10, 312, 44, &card_text_26, AMBER, 2, 2), "当前播放");
        design_text(popup_pixel_label(options, 18, 63, 416, 48, &card_text_26, MINT, 2, 2), song[0] ? song : "等待播放");
    } else {
        volume_label = popup_pixel_label(options, 18, 8, 312, 40, &card_text_26, AMBER, 2, 2);
        volume_bar = drawing(options, 26, 50, 400, 14, draw_volume, 0);
        key(options, 68, 72, 110, 48, QUIETER);
        key(options, 256, 72, 110, 48, LOUDER);
        paint_volume();
    }
}

static void draw_thermal(lv_event_t *event)
{
    if (!thermal_image.data || disp_temp <= 0) return;
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(event), &a);
    lv_layer_t *l = lv_event_get_layer(event);
    lv_area_t before = l->_clip_area;
    lv_area_t lit = a;
    lit.x2 = a.x1 + lv_area_get_width(&a) * disp_temp / FULL_SCALE - 1;
    lv_area_t clipped;
    if (!lv_area_intersect(&clipped, &before, &lit)) return;
    lv_draw_image_dsc_t sample;
    lv_draw_image_dsc_init(&sample);
    sample.src = &thermal_image;
    l->_clip_area = clipped;
    lv_draw_image(l, &sample, &a);
    l->_clip_area = before;
}

static void draw_history(lv_event_t *event)
{
    if (!temp_count) return;
    const lv_area_t a = draw_area(event);
    lv_layer_t *l = lv_event_get_layer(event);
    const int w = lv_area_get_width(&a) - 1, h = lv_area_get_height(&a) - 1;
    const lv_opa_t opacity[] = {LV_OPA_40, LV_OPA_20, LV_OPA_10};
    for (unsigned i = 1; i < temp_count; ++i) {
        const unsigned idx = (temp_index + HISTORY - temp_count + i) % HISTORY;
        const unsigned last = (idx + HISTORY - 1) % HISTORY;
        const int x = a.x2 - (int)(temp_count - 1 - i) * w / (HISTORY - 1);
        const int prev = a.x2 - (int)(temp_count - i) * w / (HISTORY - 1);
        const int prev_y = a.y2 - temp_history[last] * h / 100;
        const int y = a.y2 - temp_history[idx] * h / 100;
        const int depth = a.y2 - prev_y;
        for (int tier = 0; tier < 3; ++tier) {
            const int top = prev_y + 1 + depth * tier / 3;
            const int bottom = prev_y + 1 + depth * (tier + 1) / 3;
            rect_opa(l, prev, top, x - prev, bottom - top, 0x0dda85, opacity[tier]);
        }
        rect(l, prev, prev_y, x - prev, LV_MIN(2, a.y2 - prev_y + 1), 0x21eda0);
        rect(l, x, LV_MIN(prev_y, y), 1, abs(prev_y - y) + 1, 0x21eda0);
    }
    const int latest = temp_history[(temp_index + HISTORY - 1) % HISTORY];
    const int y = a.y2 - latest * h / 100;
    const int phase = lv_tick_get() % 800;
    const lv_area_t dot = {a.x2 - 6, LV_MAX(a.y1, y - 3), a.x2, LV_MIN(a.y2, y + 3)};
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(PEAK_COLOR);
    d.bg_opa = 110 + LV_MIN(phase, 800 - phase) * 145 / 400;
    d.radius = LV_RADIUS_CIRCLE;
    lv_draw_rect(l, &d, &dot);
}

static void draw_load(lv_event_t *event)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(event), &a);
    lv_layer_t *l = lv_event_get_layer(event);
    const int id = (intptr_t)lv_event_get_user_data(event);
    if (id == 2) {
        const int filled = (disp_load[2] * 21 + FULL_SCALE / 2) / FULL_SCALE;
        for (int i = 0; i < filled; ++i)
            rect(l, a.x1 + 265 * i / 10, a.y1, 22, 23, PURPLE);
        return;
    }
    const int lit = (disp_load[id] * 40 + FULL_SCALE / 2) / FULL_SCALE;
    const uint32_t cpu_shade[] = {0x037886, 0x038794, 0x11a8bd, 0x17d3e3, 0x74f9ff};
    const uint32_t gpu_shade[] = {0x5b2a70, 0x8527a2, 0xae2493, PINK, 0xffaa5e};
    const uint32_t *colors = id ? gpu_shade : cpu_shade;
    for (int col = 0; col < 8; ++col)
        for (int row = 0; row < 5; ++row)
            if (row * 8 + col < lit)
                rect(l, a.x1 + (id ? 297 : 292) * col / 10, a.y2 - 18 * row - 12, 20, 13, colors[row]);
}

static bool remember_text(char *target, size_t capacity, const char *source)
{
    size_t n = strlen(source);
    if (n >= capacity) {
        n = capacity - 1;
        while (n && ((uint8_t)source[n] & 0xc0) == 0x80) --n;
    }
    bool changed = target[n] != 0;
    for (size_t i = 0; i < n; ++i) {
        const char c = source[i] == '\r' || source[i] == '\n' || source[i] == '\t' ? ' ' : source[i];
        changed |= target[i] != c;
        target[i] = c;
    }
    target[n] = 0;
    return changed;
}

static void paint_music(bool song_changed, bool state_changed, bool time_changed)
{
    if (song_changed) {
        design_text(song_label, song[0] ? song : "等待播放");
        design_text(artist_label, artist);
    }
    if (state_changed) {
        card_visible(pause_icon, playing && pause_image.data);
        for (int i = 0; i < 5; ++i) lv_obj_invalidate(keys[i]);
    }
    if ((song_changed || time_changed) && !seeking) show_time();
}

static void paint_monitor(void)
{
    char value[48];
    if (temperature >= 0) snprintf(value, sizeof(value), "%d", temperature);
    else strcpy(value, "--");
    number_text(temp_label, value);
    const uint32_t temp_color = temperature < 0 ? 0x7dafa2 : temperature < 55 ? LIME :
                                temperature < 75 ? AMBER : RED;
    lv_obj_set_style_text_color(temp_label, lv_color_hex(temp_color), 0);
    card_visible(temp_hint, temperature < 0);
    if (temperature < 0)
        design_text(temp_hint, online ? "未读取到 CPU 温度" : "等待电脑数据");
    for (int i = 0; i < 3; ++i) {
        if (i == 2 && total_mib) {
            const unsigned used = (used_mib * 10 + 512) / 1024;
            const unsigned total = (total_mib * 10 + 512) / 1024;
            snprintf(value, sizeof(value), "%u.%u", used / 10, used % 10);
            number_text(load_label[i], value);
            if (total % 10) snprintf(value, sizeof(value), "/ %u.%u GB", total / 10, total % 10);
            else snprintf(value, sizeof(value), "/ %u GB", total / 10);
            number_text(memory_total, value);
            continue;
        } else if (usage[i] >= 0) snprintf(value, sizeof(value), "%d%%", usage[i]);
        else strcpy(value, "--");
        number_text(load_label[i], value);
    }
    if (!total_mib) number_text(memory_total, "");
    for (int i = 0; i < 2; ++i) {
        if (speed[i] < 0) strcpy(value, "--");
        else if (speed[i] < 1024) snprintf(value, sizeof(value), "%d KB/s", speed[i]);
        else {
            const unsigned rate = ((uint32_t)speed[i] * 10 + 512) / 1024;
            snprintf(value, sizeof(value), "%u.%u MB/s", rate / 10, rate % 10);
        }
        number_text(net_label[i], value);
    }
    design_text(link_label, online ? "在线" : "未连接");
    lv_obj_set_style_text_color(link_label, lv_color_hex(online ? LIME : MINT), 0);
    lv_obj_invalidate(chart);
}

static void create_music(lv_obj_t *p)
{
    record = lv_image_create(p);
    lv_obj_set_pos(record, ART_X, ART_Y);
    left_level = drawing(p, 60, 92, 28, 262, draw_audio, -1);
    right_level = drawing(p, 528, 92, 28, 262, draw_audio, 1);
    song_label = pixel_label(p, 837, 6, 143, 48, &card_title_32, AMBER, 3, 3, false, true);
    artist_label = pixel_label(p, 831, 51, 155, 35, &card_text_22, MINT, 2, 2, false, true);
    lv_obj_set_style_text_align(song_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(artist_label, LV_TEXT_ALIGN_CENTER, 0);
    lyric_labels[0] = pixel_label(p, 707, 90, 523, 30, &card_text_22, MINT, 2, 2, false, false);
    lyric_labels[1] = pixel_label(p, 707, 121, 523, 40, &card_text_26, AMBER, 2, 2, true, false);
    lyric_labels[2] = pixel_label(p, 707, 160, 523, 31, &card_text_22, 0x518b79, 2, 2, false, false);
    spectrum = drawing(p, 608, 207, 634, 93, draw_audio, 0);
    time_labels[0] = number_label(p, 616, 311, 71, 32, MINT, 2, 3, LV_TEXT_ALIGN_LEFT, &time_num[0], false);
    time_labels[1] = number_label(p, 1172, 311, 67, 32, MINT, 2, 3, LV_TEXT_ALIGN_RIGHT, &time_num[1], false);
    seek = drawing(p, 695, 307, 463, 40, draw_seek, 0);
    lv_obj_add_flag(seek, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(seek, seek_touch, LV_EVENT_ALL, NULL);
    for (int i = 0; i < 5; ++i) keys[i] = key(p, 686 + 96 * i, 346, 68, 56, i);
    pause_icon = lv_image_create(p);
    lv_obj_set_pos(pause_icon, PAUSE_X, PAUSE_Y);
    lv_obj_remove_flag(pause_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(pause_icon, lv_obj_get_index(keys[TOGGLE]));
}

static void create_monitor(lv_obj_t *p)
{
    thermal_bar = drawing(p, 44, 66, 578, 53, draw_thermal, 0);
    temp_label = number_label(p, 218, 138, 154, 106, LIME, 11, 12, LV_TEXT_ALIGN_CENTER, &temp_num, true);
    chart = drawing(p, 89, 298, 534, 106, draw_history, 0);
    temp_hint = pixel_label(p, 89, 330, 534, 40, &card_text_22, 0x7dafa2, 2, 2, false, false);
    lv_obj_set_style_text_align(temp_hint, LV_TEXT_ALIGN_CENTER, 0);
    load_label[0] = number_label(p, 843, 35, 94, 60, CYAN, 4, 5, LV_TEXT_ALIGN_RIGHT, &load_num[0], true);
    load_label[1] = number_label(p, 1137, 35, 94, 60, PINK, 4, 5, LV_TEXT_ALIGN_RIGHT, &load_num[1], true);
    loads[0] = drawing(p, 689, 102, 232, 85, draw_load, 0);
    loads[1] = drawing(p, 993, 102, 232, 85, draw_load, 1);
    load_label[2] = number_label(p, 884, 208, 106, 48, PURPLE, 4, 4, LV_TEXT_ALIGN_RIGHT, &load_num[2], false);
    memory_total = number_label(p, 1008, 208, 180, 48, 0xf4f8f6, 4, 4, LV_TEXT_ALIGN_LEFT, &mem_total_num, false);
    ram = drawing(p, 680, 269, 556, 23, draw_load, 2);
    net_label[0] = number_label(p, 714, 337, 190, 64, CYAN, 4, 5, LV_TEXT_ALIGN_CENTER, &net_num[0], false);
    net_num[0].split_unit = true;
    net_num[0].unit_color = 0x78eeff;
    net_label[1] = number_label(p, 974, 337, 178, 64, RED, 4, 5, LV_TEXT_ALIGN_CENTER, &net_num[1], false);
    net_num[1].split_unit = true;
    net_num[1].unit_color = 0xff8d73;
    link_label = pixel_label(p, 1170, 368, 88, 34, &card_text_26, LIME, 2, 2, false, false);
    lv_obj_set_style_text_align(link_label, LV_TEXT_ALIGN_CENTER, 0);
}

static void draw_dissolve(lv_event_t *event)
{
    const lv_area_t a = draw_area(event);
    lv_layer_t *l = lv_event_get_layer(event);
    const int age = dissolve_age;
    const int half = DISSOLVE_MS / 2;
    const int front = (age < half ? age : age - half) * 23 / half;
    for (int row = 0; row < 6; ++row) {
        for (int col = 0; col < 16; ++col) {
            const int order = col + (row * 3 + col * 5) % 7;
            const int edge = front - order;
            if (age < half && edge < 0) continue;
            if (age >= half && edge > 1) continue;
            const uint32_t color = edge == 0 ? AMBER : edge == 1 ? MINT : INK;
            rect(l, a.x1 + col * 80, a.y1 + row * 80, 80, 80, color);
        }
    }
}

static void slide(void *obj, int32_t x)
{
    (void)obj;
    lv_obj_set_x(pages[MUSIC_PAGE], x);
    lv_obj_set_x(pages[MONITOR_PAGE], x + DESK_W);
}

static void slide_done(lv_anim_t *anim)
{
    (void)anim;
    card_visible(pages[1 - current], false);
    if (current == MUSIC_PAGE) {
        temp_num.prev_text[0] = 0;
        load_num[0].prev_text[0] = 0;
        load_num[1].prev_text[0] = 0;
    }
    sliding = false;
}

static void release_skin(int page)
{
    for (int i = 0; i < SKIN_STRIPS; ++i) release_image(skin[page][i], &skin_image[page][i]);
}

static bool prepare_skin(int page)
{
    if (skin_image[page][0].data) return true;
    const pixel_skin_strip_t *strips = page == MUSIC_PAGE ? music_skin : monitor_skin;
    for (int i = 0; i < SKIN_STRIPS; ++i) {
        int h = LV_MIN(PIXEL_SKIN_ROWS, DESK_H - i * PIXEL_SKIN_ROWS);
        lv_image_dsc_t *image = &skin_image[page][i];
        if (!unpack_image(image, strips[i].data, strips[i].size, DESK_W, h)) {
            printf("[PixelDeck] skin failed page=%d strip=%d\n", page, i);
            release_skin(page);
            return false;
        }
        lv_image_set_src(skin[page][i], image);
    }
    return true;
}

static bool prepare_page(int page)
{
    if (!prepare_skin(page)) return false;
    if (page == MONITOR_PAGE) {
        unpack_image(&thermal_image, thermal_scale_data, sizeof(thermal_scale_data), 578, 53);
        return true;
    }
    if (unpack_image(&pause_image, pause_icon_data, sizeof(pause_icon_data), PAUSE_W, PAUSE_H))
        lv_image_set_src(pause_icon, &pause_image);
    if (!record_pixels) {
        record_pixels = malloc(ART_SIDE * ART_SIDE * sizeof(*record_pixels));
        if (record_pixels) {
            record_image = (lv_image_dsc_t){
                .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                           .w = ART_SIDE, .h = ART_SIDE, .stride = ART_SIDE * 2},
                .data = (const uint8_t *)record_pixels, .data_size = ART_SIDE * ART_SIDE * 2,
            };
            render_record();
            lv_image_set_src(record, &record_image);
        }
    }
    return true;
}

static void reset_mic_audio(void)
{
    memset(mic_bands, 0, sizeof(mic_bands));
    mic_levels[0] = mic_levels[1] = 0;
    mic_tick = 0;
    pixel_mic_dsp_reset();
}

#ifdef CONFIG_PIXEL_TARGET
static bool spk_listening;

static void sync_ambient_mic(bool enable)
{
    const bool want_spk = enable && codex_usb_spk_is_playing();
    const bool want_mic = enable && !want_spk;
    if (want_spk == spk_listening && want_mic == mic_listening) return;

    /* 两个注销接口都要等在途回调退出，才能清空 FFT 并切到另一个生产者。 */
    if (spk_listening) codex_usb_spk_set_pcm_listener(NULL);
    if (mic_listening) codex_usb_mic_set_ambient_listener(NULL);
    reset_mic_audio();
    if (want_spk) codex_usb_spk_set_pcm_listener(pixel_mic_dsp_push_pcm);
    if (want_mic) codex_usb_mic_set_ambient_listener(pixel_mic_dsp_push_pcm);
    spk_listening = want_spk;
    mic_listening = want_mic;
}
#endif

static void select_page(int page, uint32_t now)
{
    close_options(NULL);
    seeking = false;
    current = page;
    if (page == MUSIC_PAGE) {
        idle_tick = spin_tick = now;
        if (art_revision != painted_revision) render_record();
        for (int i = 0; i < 3; ++i) design_text(lyric_labels[i], lyrics[i]);
        paint_music(true, true, true);
    } else {
#ifdef CONFIG_PIXEL_TARGET
        sync_ambient_mic(false);
#else
        reset_mic_audio();
#endif
        paint_monitor();
    }
}

static void change_page(int next, bool manual, uint32_t now)
{
    if (current == next || sliding || dissolving) return;
    if (!prepare_page(next)) return;
    if (manual) {
        const int old = current;
        manual_override = true;
        manual_tick = now;
        play_switch_pending = false;
        select_page(next, now);
        sliding = true;
        card_visible(pages[next], true);
        lv_anim_t anim;
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, overlay);
        lv_anim_set_exec_cb(&anim, slide);
        lv_anim_set_completed_cb(&anim, slide_done);
        lv_anim_set_values(&anim, -old * DESK_W, -next * DESK_W);
        lv_anim_set_duration(&anim, 215);
        lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
        lv_anim_start(&anim);
        return;
    }
    pending_page = next;
    dissolve_tick = now;
    dissolve_age = 0;
    dissolving = true;
    card_visible(dissolve_overlay, true);
    lv_obj_move_foreground(dissolve_overlay);
}

static void show_page(int page, uint32_t now)
{
    select_page(page, now);
    slide(NULL, -current * DESK_W);
    card_visible(pages[current], true);
    slide_done(NULL);
}

static bool smooth_gauge(int *value, int reading_percent)
{
    const int target = LV_CLAMP(0, reading_percent, 100) * 100;
    const int difference = target - *value;
    if (!difference) return false;
    *value += abs(difference) <= 50 ? difference : difference / 3;
    return true;
}

static bool tick_meter(audio_meter_t *m, int target, uint32_t now, uint32_t source_tick,
                       int decay, int peak_decay)
{
    const int old_value = m->value, old_peak = m->peak;
    if (target > m->value)
        m->value += LV_MAX(1, (target - m->value) * 3 / 4);
    else
        m->value = LV_MAX(target, m->value - decay);
    if (m->value && m->value >= m->peak) {
        m->peak = m->value;
        m->peak_tick = source_tick;
    } else if (now - m->peak_tick >= PEAK_HOLD_MS) {
        m->peak = LV_MAX(m->value, m->peak - peak_decay);
    }
    return old_value != m->value || old_peak != m->peak;
}

static int spectrum_target(int column, const uint8_t *effective_bands)
{
    const int pos = column * (PIXEL_BANDS - 1) * 256 / (SPECTRUM_COLUMNS - 1);
    const int first = pos / 256;
    const int second = LV_MIN(first + 1, PIXEL_BANDS - 1);
    const int mix = pos % 256;
    const int band = effective_bands[first] * (256 - mix) + effective_bands[second] * mix;
    /* Preserve silence and keep the interpolated sample in fixed point. */
    const int envelope = spec_env * 256 / (FULL_SCALE / 100);
    return LV_CLAMP(0, band * FULL_SCALE / envelope, FULL_SCALE);
}

static void animate_music(uint32_t now)
{
    uint8_t mb[PIXEL_BANDS];
    unsigned ml, mr;
    if (pixel_mic_dsp_analyze(mb, &ml, &mr)) {
        pixel_deck_mic_audio(mb, ml, mr);
        mic_tick = now;
    }
    const bool mic_fresh = mic_tick && now - mic_tick <= MIC_HOLD_MS;
    uint8_t eff_bands[PIXEL_BANDS];
    const unsigned eff_levels[2] = {
        LV_MAX(playing ? levels[0] : 0, mic_fresh ? mic_levels[0] : 0),
        LV_MAX(playing ? levels[1] : 0, mic_fresh ? mic_levels[1] : 0),
    };
    bool mic_has_sound = mic_fresh && (mic_levels[0] || mic_levels[1]);
    int max_band = 0;
    for (int i = 0; i < PIXEL_BANDS; ++i) {
        const uint8_t mic_band = mic_fresh ? mic_bands[i] : 0;
        eff_bands[i] = LV_MAX(playing ? bands[i] : 0, mic_band);
        max_band = LV_MAX(max_band, eff_bands[i]);
        mic_has_sound |= mic_band > 0;
    }
    if (!playing && mic_has_sound) idle_tick = now;

    animate_marquee(song_label, now);
    animate_marquee(artist_label, now);
    if (art_revision != painted_revision || (playing && now - spin_tick >= 2 * FRAME_MS)) {
        if (playing) {
            angle_ms = (angle_ms + (now - spin_tick)) % SPIN_PERIOD_MS;
            angle = angle_ms * 360u / SPIN_PERIOD_MS;
        }
        spin_tick = now;
        render_record();
    } else if (!playing) {
        spin_tick = now;
    }
    /* Follow stronger samples immediately and release gradually between beats. */
    spec_env = LV_MAX(SPEC_FLOOR, LV_MAX(max_band * 100, spec_env - SPEC_RELEASE));
    /* A held mic frame keeps its original peak timestamp through the PCM gap. */
    const uint32_t source_tick = !playing && mic_fresh ? mic_tick : now;
    const int vu_peak_decay = !playing && mic_tick ? 300 : 280;
    bool changed = false;
    for (int i = 0; i < SPECTRUM_COLUMNS; ++i)
        changed |= tick_meter(&band_meter[i], spectrum_target(i, eff_bands), now, source_tick, 760, 300);
    if (changed) lv_obj_invalidate(spectrum);
    if (tick_meter(&vu_meter[0], (int)eff_levels[0] * 100, now, source_tick, 700, vu_peak_decay))
        lv_obj_invalidate(left_level);
    if (tick_meter(&vu_meter[1], (int)eff_levels[1] * 100, now, source_tick, 700, vu_peak_decay))
        lv_obj_invalidate(right_level);
}

static void animate_monitor(uint32_t now)
{
    if (smooth_gauge(&disp_temp, temperature)) lv_obj_invalidate(thermal_bar);
    if (smooth_gauge(&disp_load[0], usage[0])) lv_obj_invalidate(loads[0]);
    if (smooth_gauge(&disp_load[1], usage[1])) lv_obj_invalidate(loads[1]);
    if (smooth_gauge(&disp_load[2], usage[2])) lv_obj_invalidate(ram);
    animate_number(temp_label, &temp_num, now);
    animate_number(load_label[0], &load_num[0], now);
    animate_number(load_label[1], &load_num[1], now);
    if (temp_count) {
        lv_area_t dirty;
        lv_obj_get_coords(chart, &dirty);
        const int latest = temp_history[(temp_index + HISTORY - 1) % HISTORY];
        const int y = dirty.y2 - latest * (lv_area_get_height(&dirty) - 1) / 100;
        dirty.x1 = dirty.x2 - 6;
        dirty.y1 = LV_MAX(dirty.y1, y - 3);
        dirty.y2 = LV_MIN(dirty.y2, y + 3);
        lv_obj_invalidate_area(chart, &dirty);
    }
}

static void clock_tick(lv_timer_t *timer)
{
    (void)timer;
    const uint32_t now = lv_tick_get();
    if (dissolving) {
        dissolve_age = now - dissolve_tick;
        if (dissolve_age >= DISSOLVE_MS / 2 && current != pending_page) show_page(pending_page, now);
        if (dissolve_age >= DISSOLVE_MS) {
            dissolving = false;
            card_visible(dissolve_overlay, false);
        } else lv_obj_invalidate(dissolve_overlay);
    }
#ifdef CONFIG_PIXEL_TARGET
    sync_ambient_mic(pixel_deck_active() && current == MUSIC_PAGE && skin_seen[MUSIC_PAGE]);
#endif
    const bool animate = !sliding && !desk_device_settings_open();
    if (animate && current == MUSIC_PAGE) animate_music(now);
    if (manual_override && now - manual_tick >= MANUAL_OVERRIDE_MS) manual_override = false;
    if (!sliding && !dissolving && !armed && !seeking && !desk_device_settings_open() && !manual_override) {
        if (current == MONITOR_PAGE && play_switch_pending && playing) {
            play_switch_pending = false;
            change_page(MUSIC_PAGE, false, now);
        } else if (current == MUSIC_PAGE && !playing && online && now - idle_tick >= MUSIC_IDLE_MS) {
            change_page(MONITOR_PAGE, false, now);
        }
    }

    if (animate && current == MONITOR_PAGE) animate_monitor(now);
}

static void deck_deleted(lv_event_t *event)
{
    (void)event;
#ifdef CONFIG_PIXEL_TARGET
    sync_ambient_mic(false);
#endif
    lv_anim_delete(overlay, slide);
    if (clock_timer) lv_timer_delete(clock_timer);
    clock_timer = NULL;
    close_options(NULL);
    for (unsigned i = 0; i < text_mask_count; ++i) free(text_masks[i].mask);
    memset(text_masks, 0, sizeof(text_masks));
    text_mask_count = 0;
    font_probe = NULL;
    for (int i = 0; i < 2; ++i) release_skin(i);
    release_image(pause_icon, &pause_image);
    release_image(NULL, &thermal_image);
    release_image(record, &record_image);
    record_pixels = NULL;
    overlay = options = volume_label = volume_bar = NULL;
}

static void swipe(lv_event_t *event)
{
    lv_indev_t *input = lv_indev_active();
    if (!input || sliding || dissolving) return;
    const lv_event_code_t code = lv_event_get_code(event);
    lv_point_t p;
    lv_indev_get_point(input, &p);
    if (code == LV_EVENT_PRESSED) {
        press_start = p;
        armed = true;
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        armed = false;
    } else if (code == LV_EVENT_PRESSING && armed) {
        const int dx = p.x - press_start.x, dy = p.y - press_start.y;
        if (dy >= 80 && dy > 2 * abs(dx)) {
            armed = false;
            lv_indev_wait_release(input);
            if (standalone) desk_device_settings_show();
            else lv_obj_delete(overlay);
        } else if (abs(dx) >= 74 && abs(dx) > 2 * abs(dy) &&
                   ((current == MUSIC_PAGE && dx < 0) || (current == MONITOR_PAGE && dx > 0))) {
            armed = false;
            lv_indev_wait_release(input);
            change_page(1 - current, true, lv_tick_get());
        }
    }
}

bool pixel_deck_active(void)
{
    return overlay && !lv_obj_has_flag(overlay, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_screen(overlay) == lv_screen_active();
}

static bool pixel_matches(uint16_t rendered, uint16_t source)
{
    return abs((rendered >> 11) - (source >> 11)) <= 1 &&
           abs(((rendered >> 5) & 63) - ((source >> 5) & 63)) <= 1 &&
           abs((rendered & 31) - (source & 31)) <= 1;
}

void pixel_deck_check_frame(const uint16_t *frame, unsigned stride, unsigned w, unsigned h)
{
    static const lv_point_t marks[2][3] = {
        {{66, 33}, {612, 59}, {1182, 405}},
        {{60, 41}, {724, 48}, {663, 415}},
    };

    if (skin_seen[current] || sliding || dissolving || !pixel_deck_active() ||
        !frame || w != DESK_W || h != DESK_H || stride < w) return;

    for (int i = 0; i < 3; ++i) {
        const lv_point_t p = marks[current][i];
        const uint16_t *row = skin_row(current, p.y);
        if (!row || !pixel_matches(frame[p.y * stride + p.x], row[p.x]))
            return;
    }
    skin_seen[current] = true;
    printf("[PixelDeck] skin frame %s\n", current == MUSIC_PAGE ? "music" : "monitor");
}

void pixel_deck_open(bool monitor)
{
    const int page = monitor ? MONITOR_PAGE : MUSIC_PAGE;
    const uint32_t now = lv_tick_get();
    if (pixel_deck_active()) {
        if (!sliding && !dissolving && prepare_page(page)) show_page(page, now);
        return;
    }
    if (overlay) lv_obj_delete(overlay);
    angle = angle_ms = 0;
    reset_mic_audio();
    overlay = card_box(lv_screen_active(), 0, 0, DESK_W, DESK_H, INK, 0);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(overlay, swipe, LV_EVENT_ALL, NULL);
    font_probe = lv_label_create(overlay);
    lv_obj_add_flag(font_probe, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(font_probe, lv_color_white(), 0);
    lv_obj_set_style_bg_color(font_probe, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(font_probe, LV_OPA_COVER, 0);
    for (int i = 0; i < 2; ++i) {
        pages[i] = card_box(overlay, i * DESK_W, 0, DESK_W, DESK_H, INK, 0);
        for (int strip = 0; strip < SKIN_STRIPS; ++strip) {
            lv_obj_t *tile = lv_image_create(pages[i]);
            skin[i][strip] = tile;
            lv_obj_set_pos(tile, 0, strip * PIXEL_SKIN_ROWS);
            lv_image_set_antialias(tile, false);
            lv_obj_remove_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    create_music(pages[MUSIC_PAGE]);
    create_monitor(pages[MONITOR_PAGE]);
    dissolve_overlay = drawing(overlay, 0, 0, DESK_W, DESK_H, draw_dissolve, 0);
    card_visible(dissolve_overlay, false);
    seeking = armed = sliding = dissolving = manual_override = play_switch_pending = false;
    memset(disp_load, 0, sizeof(disp_load));
    memset(band_meter, 0, sizeof(band_meter));
    memset(vu_meter, 0, sizeof(vu_meter));
    spec_env = SPEC_FLOOR;
    disp_temp = 0;
    prepare_page(page);
    show_page(page, now);
    clock_timer = lv_timer_create(clock_tick, FRAME_MS, NULL);
    lv_obj_add_event_cb(overlay, deck_deleted, LV_EVENT_DELETE, NULL);
    printf("[PixelDeck] open %s\n", monitor ? "monitor" : "music");
}

void pixel_deck_start(void)
{
    standalone = true;
    pixel_deck_open(false);
    /* Reserve both skins before the PC feed, TF assets and networking allocate memory. */
    prepare_page(MONITOR_PAGE);
    desk_installer_begin(false);
}

void pixel_deck_media(const char *title, const char *performer, const char *text,
                      bool active, unsigned mask, unsigned pos, unsigned length)
{
    const bool was_playing = playing;
    const bool title_changed = remember_text(song, sizeof(song), title);
    const bool artist_changed = remember_text(artist, sizeof(artist), performer);
    const bool song_changed = title_changed || artist_changed;
    const bool state_changed = was_playing != active || controls != mask;
    const bool time_changed = elapsed != pos || duration != length;
    if (song_changed) {
        seeking = false;
        lyrics[0][0] = lyrics[2][0] = 0;
        memset(bands, 0, sizeof(bands));
        levels[0] = levels[1] = 0;
        close_options(NULL);
    }
    const bool lyric_changed = remember_text(lyrics[1], sizeof(lyrics[1]), text);
    playing = active;
    controls = mask;
    elapsed = pos;
    duration = length;
    if (!playing) {
        if (was_playing) idle_tick = lv_tick_get();
        spec_env = SPEC_FLOOR;
        play_switch_pending = false;
    }
    if (!pixel_deck_active()) return;
    const bool monitor_requested = current == MONITOR_PAGE || (dissolving && pending_page == MONITOR_PAGE);
    if (playing && !was_playing && monitor_requested) play_switch_pending = true;
    if (current == MUSIC_PAGE || sliding) {
        if (song_changed) {
            design_text(lyric_labels[0], "");
            design_text(lyric_labels[2], "");
        }
        if (lyric_changed) design_text(lyric_labels[1], lyrics[1]);
        if (song_changed || state_changed || time_changed) paint_music(song_changed, state_changed, time_changed);
    }
}

void pixel_deck_media_detail(const char *previous, const char *next, const uint8_t *spectrum_bands,
                             unsigned left, unsigned right)
{
    const bool previous_changed = remember_text(lyrics[0], sizeof(lyrics[0]), previous);
    const bool next_changed = remember_text(lyrics[2], sizeof(lyrics[2]), next);
    if (spectrum_bands) {
        for (int i = 0; i < PIXEL_BANDS; ++i) bands[i] = LV_MIN(100u, spectrum_bands[i]);
    } else memset(bands, 0, sizeof(bands));
    levels[0] = LV_MIN(100u, left);
    levels[1] = LV_MIN(100u, right);
    if (pixel_deck_active() && (current == MUSIC_PAGE || sliding)) {
        if (previous_changed) design_text(lyric_labels[0], lyrics[0]);
        if (next_changed) design_text(lyric_labels[2], lyrics[2]);
    }
}

void pixel_deck_art(const uint16_t *pixels)
{
    cover_source = pixels;
    ++art_revision;
}

void pixel_deck_mic_audio(const uint8_t *mic_spectrum, unsigned left, unsigned right)
{
    if (mic_spectrum) {
        for (int i = 0; i < PIXEL_BANDS; ++i) mic_bands[i] = LV_MIN(100u, mic_spectrum[i]);
    } else memset(mic_bands, 0, sizeof(mic_bands));
    mic_levels[0] = LV_MIN(100u, left);
    mic_levels[1] = LV_MIN(100u, right);
    mic_tick = lv_tick_get();
}

void pixel_deck_load(const int values[3], bool connected)
{
    memcpy(usage, values, sizeof(usage));
    if (!online && connected && !playing) idle_tick = lv_tick_get();
    online = connected;
    if (!online) {
        context.ext_received = false;
        temperature = speed[0] = speed[1] = -1;
        used_mib = total_mib = temp_index = temp_count = 0;
    }
    if (pixel_deck_active()) {
        if (!online) paint_volume();
        if (current == MONITOR_PAGE || sliding) paint_monitor();
    }
}

void pixel_deck_telemetry(int temp, unsigned used, unsigned total, int down, int up)
{
    temperature = temp;
    used_mib = used;
    total_mib = total;
    speed[0] = down;
    speed[1] = up;
    if (temp >= 0) {
        temp_history[temp_index] = LV_MIN(temp, 100);
        temp_index = (temp_index + 1) % HISTORY;
        if (temp_count < HISTORY) ++temp_count;
    } else {
        temp_index = temp_count = 0;
    }
    if (pixel_deck_active() && (current == MONITOR_PAGE || sliding)) paint_monitor();
}

void pixel_deck_telemetry_ext(const pixel_deck_ext_t *readings)
{
    context.ext_received = readings != NULL;
    if (readings) context.ext = *readings;
    if (pixel_deck_active()) paint_volume();
}

void pixel_deck_clock(uint32_t epoch)
{
    context.local_epoch = epoch;
}

void pixel_deck_weather(int temp, int code)
{
    context.weather_temp = temp;
    context.weather_code = code;
}
