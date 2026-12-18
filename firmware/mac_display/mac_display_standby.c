#include "mac_display_standby.h"
#include <string.h>

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static inline void put_px(uint16_t *fb, uint8_t orientation, int lx, int ly, uint16_t color)
{
    if (lx < 0 || lx >= (int)SMDP_LOGICAL_W || ly < 0 || ly >= (int)SMDP_LOGICAL_H) {
        return;
    }
    int px = orientation ? ly : ((int)SMDP_PANEL_W - 1 - ly);
    int py = orientation ? ((int)SMDP_PANEL_H - 1 - lx) : lx;
    fb[(uint32_t)py * SMDP_PANEL_W + (uint32_t)px] = color;
}

static void fill_rect(uint16_t *fb, uint8_t ori, int x, int y, int w, int h, uint16_t c)
{
    for (int dy = 0; dy < h; ++dy) {
        for (int dx = 0; dx < w; ++dx) {
            put_px(fb, ori, x + dx, y + dy, c);
        }
    }
}

static void stroke_rect(uint16_t *fb, uint8_t ori, int x, int y, int w, int h, int t, uint16_t c)
{
    fill_rect(fb, ori, x, y, w, t, c);
    fill_rect(fb, ori, x, y + h - t, w, t, c);
    fill_rect(fb, ori, x, y, t, h, c);
    fill_rect(fb, ori, x + w - t, y, t, h, c);
}

/* Compact 5x7 uppercase/digit glyphs for standby status text. */
static const uint8_t *glyph_for(char ch)
{
    static const struct { char ch; uint8_t rows[7]; } k_glyphs[] = {
        { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
        { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
        { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
        { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
        { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } },
        { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
        { 'G', { 0x0E, 0x11, 0x10, 0x13, 0x11, 0x11, 0x0E } },
        { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
        { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
        { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
        { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
        { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
        { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } },
        { 'N', { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 } },
        { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
        { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
        { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } },
        { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
        { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } },
        { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
        { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
        { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
        { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11 } },
        { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
        { 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } },
        { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
        { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } },
        { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
        { '2', { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F } },
        { '3', { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E } },
        { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } },
        { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
        { '6', { 0x0E, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E } },
        { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
        { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } },
        { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E } },
        { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
        { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } },
        { ':', { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 } },
        { '/', { 0x01, 0x02, 0x04, 0x04, 0x08, 0x10, 0x00 } },
    };
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 'A');
    }
    for (unsigned i = 0; i < sizeof(k_glyphs) / sizeof(k_glyphs[0]); ++i) {
        if (k_glyphs[i].ch == ch) {
            return k_glyphs[i].rows;
        }
    }
    return NULL;
}

static void draw_text(uint16_t *fb, uint8_t ori, int x, int y,
                      int scale, uint16_t color, const char *text)
{
    int cursor = x;
    while (*text) {
        const uint8_t *rows = glyph_for(*text++);
        if (rows) {
            for (int r = 0; r < 7; ++r) {
                uint8_t bits = rows[r];
                for (int c = 0; c < 5; ++c) {
                    if (bits & (1u << (4 - c))) {
                        fill_rect(fb, ori, cursor + c * scale, y + r * scale,
                                  scale, scale, color);
                    }
                }
            }
        }
        cursor += 6 * scale;
    }
}

void mac_display_draw_standby(uint16_t *fb, uint8_t orientation,
                              bool usb_online, uint32_t tick,
                              const char *wifi_line)
{
    bool has_wifi = (wifi_line && wifi_line[0] != '\0');
    uint16_t bg     = rgb565(12, 16, 24);
    uint16_t grid   = rgb565(22, 30, 44);
    uint16_t card   = rgb565(20, 26, 38);
    uint16_t border = (usb_online || has_wifi) ? rgb565(56, 189, 248) : rgb565(71, 85, 105);
    uint16_t title  = rgb565(241, 245, 249);
    uint16_t muted  = rgb565(148, 163, 184);
    uint16_t accent = usb_online ? rgb565(52, 211, 153) : rgb565(251, 191, 36);
    uint16_t wifi_c = rgb565(56, 189, 248);

    /* Clear physical framebuffer */
    for (uint32_t i = 0; i < SMDP_PANEL_W * SMDP_PANEL_H; ++i) {
        fb[i] = bg;
    }

    /* Subtle architectural grid */
    for (int gx = 0; gx < (int)SMDP_LOGICAL_W; gx += 64) {
        fill_rect(fb, orientation, gx, 0, 1, SMDP_LOGICAL_H, grid);
    }
    for (int gy = 0; gy < (int)SMDP_LOGICAL_H; gy += 64) {
        fill_rect(fb, orientation, 0, gy, SMDP_LOGICAL_W, 1, grid);
    }

    /* Center status card */
    int cx = 240, cy = 88, cw = 800, ch = 276;
    fill_rect(fb, orientation, cx, cy, cw, ch, card);
    stroke_rect(fb, orientation, cx, cy, cw, ch, 2, border);

    /* Accent bar on left edge */
    fill_rect(fb, orientation, cx + 2, cy + 2, 8, ch - 4, accent);

    /* Display bezel glyph */
    stroke_rect(fb, orientation, cx + 44, cy + 52, 132, 74, 4, title);
    fill_rect(fb, orientation, cx + 96, cy + 132, 28, 10, muted);
    fill_rect(fb, orientation, cx + 76, cy + 144, 68, 6, muted);
    fill_rect(fb, orientation, cx + 56, cy + 64, 108, 50,
              usb_online ? rgb565(14, 116, 144) : rgb565(30, 41, 59));

    /* Primary title & specs */
    draw_text(fb, orientation, cx + 210, cy + 44, 6, title, "MAC DISPLAY");
    draw_text(fb, orientation, cx + 210, cy + 106, 3, muted, "1280X452  USB + WIFI");

    const char *status = usb_online ? "USB ONLINE - WAITING HOST" : "USB DISCONNECTED";
    draw_text(fb, orientation, cx + 210, cy + 148, 3, accent, status);

    draw_text(fb, orientation, cx + 210, cy + 186, 3, has_wifi ? wifi_c : muted,
              has_wifi ? wifi_line : "WIFI NOT CONFIGURED");

    /* Subtle scanning progress indicator */
    int bar_x = cx + 210;
    int bar_y = cy + 232;
    int bar_w = 520;
    fill_rect(fb, orientation, bar_x, bar_y, bar_w, 6, rgb565(30, 41, 59));
    int seg_w = 120;
    int seg_x = bar_x + (int)((tick * 24u) % (uint32_t)(bar_w - seg_w));
    fill_rect(fb, orientation, seg_x, bar_y, seg_w, 6, accent);
}
