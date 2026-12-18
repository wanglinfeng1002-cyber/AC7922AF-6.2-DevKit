#include "mac_display_wifi_ui.h"

#include <stdio.h>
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
    if (w <= 0 || h <= 0) {
        return;
    }
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > (int)SMDP_LOGICAL_W) x1 = (int)SMDP_LOGICAL_W;
    if (y1 > (int)SMDP_LOGICAL_H) y1 = (int)SMDP_LOGICAL_H;
    for (int ly = y0; ly < y1; ++ly) {
        for (int lx = x0; lx < x1; ++lx) {
            put_px(fb, ori, lx, ly, c);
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

/* Complete printable ASCII 32..126 5x7 font (row-major, bit 4 = left column). */
static const uint8_t k_ascii_5x7[95][7] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* 32 ' ' */
    { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 }, /* 33 '!' */
    { 0x0A, 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00 }, /* 34 '"' */
    { 0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A }, /* 35 '#' */
    { 0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04 }, /* 36 '$' */
    { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 }, /* 37 '%' */
    { 0x08, 0x14, 0x14, 0x08, 0x15, 0x12, 0x0D }, /* 38 '&' */
    { 0x06, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00 }, /* 39 ''' */
    { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 }, /* 40 '(' */
    { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 }, /* 41 ')' */
    { 0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00 }, /* 42 '*' */
    { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 }, /* 43 '+' */
    { 0x00, 0x00, 0x00, 0x00, 0x06, 0x04, 0x08 }, /* 44 ',' */
    { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 }, /* 45 '-' */
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C }, /* 46 '.' */
    { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 }, /* 47 '/' */
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, /* 48 '0' */
    { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* 49 '1' */
    { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F }, /* 50 '2' */
    { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E }, /* 51 '3' */
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, /* 52 '4' */
    { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E }, /* 53 '5' */
    { 0x0E, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E }, /* 54 '6' */
    { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, /* 55 '7' */
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, /* 56 '8' */
    { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E }, /* 57 '9' */
    { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 }, /* 58 ':' */
    { 0x00, 0x06, 0x06, 0x00, 0x06, 0x04, 0x08 }, /* 59 ';' */
    { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 }, /* 60 '<' */
    { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 }, /* 61 '=' */
    { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 }, /* 62 '>' */
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 }, /* 63 '?' */
    { 0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E }, /* 64 '@' */
    { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, /* 65 'A' */
    { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E }, /* 66 'B' */
    { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E }, /* 67 'C' */
    { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E }, /* 68 'D' */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F }, /* 69 'E' */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 }, /* 70 'F' */
    { 0x0E, 0x11, 0x10, 0x13, 0x11, 0x11, 0x0E }, /* 71 'G' */
    { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, /* 72 'H' */
    { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* 73 'I' */
    { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C }, /* 74 'J' */
    { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 }, /* 75 'K' */
    { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F }, /* 76 'L' */
    { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 }, /* 77 'M' */
    { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 }, /* 78 'N' */
    { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, /* 79 'O' */
    { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 }, /* 80 'P' */
    { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D }, /* 81 'Q' */
    { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 }, /* 82 'R' */
    { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E }, /* 83 'S' */
    { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, /* 84 'T' */
    { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, /* 85 'U' */
    { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 }, /* 86 'V' */
    { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11 }, /* 87 'W' */
    { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 }, /* 88 'X' */
    { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 }, /* 89 'Y' */
    { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F }, /* 90 'Z' */
    { 0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E }, /* 91 '[' */
    { 0x10, 0x10, 0x08, 0x04, 0x02, 0x01, 0x01 }, /* 92 '\' */
    { 0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E }, /* 93 ']' */
    { 0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00 }, /* 94 '^' */
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F }, /* 95 '_' */
    { 0x08, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00 }, /* 96 '`' */
    { 0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F }, /* 97 'a' */
    { 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x1E }, /* 98 'b' */
    { 0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E }, /* 99 'c' */
    { 0x01, 0x01, 0x0F, 0x11, 0x11, 0x11, 0x0F }, /* 100 'd' */
    { 0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E }, /* 101 'e' */
    { 0x06, 0x08, 0x1E, 0x08, 0x08, 0x08, 0x08 }, /* 102 'f' */
    { 0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x0E }, /* 103 'g' */
    { 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11 }, /* 104 'h' */
    { 0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E }, /* 105 'i' */
    { 0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0C }, /* 106 'j' */
    { 0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12 }, /* 107 'k' */
    { 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* 108 'l' */
    { 0x00, 0x00, 0x1A, 0x15, 0x15, 0x15, 0x15 }, /* 109 'm' */
    { 0x00, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x11 }, /* 110 'n' */
    { 0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E }, /* 111 'o' */
    { 0x00, 0x00, 0x1E, 0x11, 0x1E, 0x10, 0x10 }, /* 112 'p' */
    { 0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x01 }, /* 113 'q' */
    { 0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10 }, /* 114 'r' */
    { 0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E }, /* 115 's' */
    { 0x08, 0x08, 0x1E, 0x08, 0x08, 0x09, 0x06 }, /* 116 't' */
    { 0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D }, /* 117 'u' */
    { 0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04 }, /* 118 'v' */
    { 0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A }, /* 119 'w' */
    { 0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11 }, /* 120 'x' */
    { 0x00, 0x00, 0x11, 0x11, 0x0F, 0x01, 0x0E }, /* 121 'y' */
    { 0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F }, /* 122 'z' */
    { 0x02, 0x04, 0x04, 0x08, 0x04, 0x04, 0x02 }, /* 123 '{' */
    { 0x04, 0x04, 0x04, 0x00, 0x04, 0x04, 0x04 }, /* 124 '|' */
    { 0x08, 0x04, 0x04, 0x02, 0x04, 0x04, 0x08 }, /* 125 '}' */
    { 0x00, 0x00, 0x08, 0x15, 0x02, 0x00, 0x00 }, /* 126 '~' */
};

static void draw_char(uint16_t *fb, uint8_t ori, int x, int y,
                      int scale, uint16_t color, char ch)
{
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) {
        u = (unsigned char)'?';
    }
    const uint8_t *rows = k_ascii_5x7[u - 32u];
    for (int r = 0; r < 7; ++r) {
        uint8_t bits = rows[r];
        for (int c = 0; c < 5; ++c) {
            if (bits & (1u << (4 - c))) {
                fill_rect(fb, ori, x + c * scale, y + r * scale, scale, scale, color);
            }
        }
    }
}

static void draw_text_n(uint16_t *fb, uint8_t ori, int x, int y,
                        int scale, uint16_t color, const char *text, unsigned max_chars)
{
    int cursor = x;
    unsigned count = 0;
    while (*text && count < max_chars) {
        draw_char(fb, ori, cursor, y, scale, color, *text++);
        cursor += 6 * scale;
        count++;
    }
}

static void draw_text_centered(uint16_t *fb, uint8_t ori,
                               int bx, int by, int bw, int bh,
                               int scale, uint16_t color, const char *text)
{
    int len = (int)strlen(text);
    int tw = len > 0 ? (len * 6 * scale - scale) : 0;
    int th = 7 * scale;
    int tx = bx + (bw - tw) / 2;
    int ty = by + (bh - th) / 2;
    draw_text_n(fb, ori, tx, ty, scale, color, text, (unsigned)len);
}

typedef struct {
    int x, y, w, h;
} ui_rect_t;

static bool rect_hit(const ui_rect_t *r, int x, int y)
{
    return x >= r->x && x < (r->x + r->w) && y >= r->y && y < (r->y + r->h);
}

static void draw_button(uint16_t *fb, uint8_t ori, const ui_rect_t *r,
                        uint16_t fill, uint16_t border, uint16_t fg,
                        int scale, const char *label, bool active)
{
    uint16_t bg = active ? rgb565(14, 165, 233) : fill;
    uint16_t bd = active ? rgb565(224, 242, 254) : border;
    fill_rect(fb, ori, r->x, r->y, r->w, r->h, bg);
    stroke_rect(fb, ori, r->x, r->y, r->w, r->h, 2, bd);
    draw_text_centered(fb, ori, r->x, r->y, r->w, r->h, scale, fg, label);
}

static void draw_signal_bars(uint16_t *fb, uint8_t ori, int x, int y, int8_t rssi)
{
    int bars = 1;
    uint16_t lit = rgb565(248, 113, 113);
    if (rssi >= -55) {
        bars = 4;
        lit = rgb565(52, 211, 153);
    } else if (rssi >= -67) {
        bars = 3;
        lit = rgb565(52, 211, 153);
    } else if (rssi >= -78) {
        bars = 2;
        lit = rgb565(251, 191, 36);
    }
    uint16_t dim = rgb565(51, 65, 85);
    static const int heights[4] = { 7, 13, 19, 25 };
    for (int i = 0; i < 4; ++i) {
        int h = heights[i];
        fill_rect(fb, ori, x + i * 7, y + (25 - h), 5, h, (i < bars) ? lit : dim);
    }
}

/* ---------------- Layout geometry constants (1280 x 452) ---------------- */

/* Standby screen */
static const ui_rect_t k_btn_standby_wifi = { 392, 308, 280, 56 };

/* Scan modal */
static const ui_rect_t k_btn_rescan = { 874, 24, 172, 48 };
static const ui_rect_t k_btn_close  = { 1062, 24, 172, 48 };
static const ui_rect_t k_btn_prev   = { 894, 382, 160, 44 };
static const ui_rect_t k_btn_next   = { 1070, 382, 164, 44 };

static ui_rect_t ap_card_rect(unsigned slot)
{
    unsigned col = slot & 1u;
    unsigned row = slot >> 1u;
    ui_rect_t r = {
        .x = (int)(48u + col * 600u),
        .y = (int)(94u + row * 70u),
        .w = 584,
        .h = 62,
    };
    return r;
}

/* Password modal */
static const ui_rect_t k_btn_back  = { 36, 18, 140, 44 };
static const ui_rect_t k_btn_show  = { 916, 18, 152, 44 };
static const ui_rect_t k_btn_clear = { 1084, 18, 160, 44 };

static const char k_row0_norm[10] = { '1','2','3','4','5','6','7','8','9','0' };
static const char k_row0_sym[10]  = { '!','@','#','$','%','^','&','*','(',')' };

static const char k_row1_lo[10]   = { 'q','w','e','r','t','y','u','i','o','p' };
static const char k_row1_hi[10]   = { 'Q','W','E','R','T','Y','U','I','O','P' };
static const char k_row1_sym[10]  = { '-','_','=','+','[',']','{','}','\\','|' };

static const char k_row2_lo[9]    = { 'a','s','d','f','g','h','j','k','l' };
static const char k_row2_hi[9]    = { 'A','S','D','F','G','H','J','K','L' };
static const char k_row2_sym[9]   = { ';',':','\'','"','.',',','/','?','~' };

static const char k_row3_lo[7]    = { 'z','x','c','v','b','n','m' };
static const char k_row3_hi[7]    = { 'Z','X','C','V','B','N','M' };
static const char k_row3_sym[7]   = { '`','<','>','.','_','-','@' };

static ui_rect_t kb_top_rect(unsigned row, unsigned col)
{
    ui_rect_t r = {
        .x = (int)(34u + col * 122u),
        .y = (int)(140u + row * 72u),
        .w = 114,
        .h = 62,
    };
    return r;
}

static const ui_rect_t k_kb_shift   = { 34, 356, 132, 68 };
static const ui_rect_t k_kb_sym     = { 174, 356, 132, 68 };
static const ui_rect_t k_kb_space   = { 916, 356, 118, 68 };
static const ui_rect_t k_kb_connect = { 1042, 356, 204, 68 };

static ui_rect_t kb_row3_char_rect(unsigned idx)
{
    ui_rect_t r = {
        .x = (int)(314u + idx * 86u),
        .y = 356,
        .w = 78,
        .h = 68,
    };
    return r;
}

static void kb_append_char(mac_display_wifi_ui_t *ui, char c)
{
    if (ui->pwd_len < 63u) {
        ui->password[ui->pwd_len++] = c;
        ui->password[ui->pwd_len] = '\0';
    }
}

/* ---------------- Public state machine API ---------------- */

void mac_display_wifi_ui_init(mac_display_wifi_ui_t *ui)
{
    memset(ui, 0, sizeof(*ui));
    ui->mode = MD_WIFI_UI_SCAN;
    ui->show_pwd = true;
    ui->dirty = true;
}

void mac_display_wifi_ui_set_aps(mac_display_wifi_ui_t *ui,
                                 const mac_display_wifi_ap_t *aps,
                                 unsigned count)
{
    if (count > MD_WIFI_MAX_APS) {
        count = MD_WIFI_MAX_APS;
    }
    if (count > 0 && aps) {
        memcpy(ui->aps, aps, count * sizeof(mac_display_wifi_ap_t));
    }
    ui->ap_count = count;
    unsigned max_page = (count > 0) ? ((count - 1u) / 8u) : 0u;
    if (ui->page > max_page) {
        ui->page = (uint8_t)max_page;
    }
    ui->dirty = true;
}

void mac_display_wifi_ui_open_scan(mac_display_wifi_ui_t *ui)
{
    ui->mode = MD_WIFI_UI_SCAN;
    ui->touch_down = false;
    ui->dirty = true;
}

void mac_display_wifi_ui_dismiss(mac_display_wifi_ui_t *ui)
{
    ui->mode = MD_WIFI_UI_STANDBY;
    ui->touch_down = false;
    ui->dirty = true;
}

md_wifi_ui_action_t mac_display_wifi_ui_touch(mac_display_wifi_ui_t *ui,
                                              uint16_t lx, uint16_t ly,
                                              bool pressed)
{
    int x = (int)lx;
    int y = (int)ly;

    if (pressed) {
        if (!ui->touch_down || ui->touch_x != x || ui->touch_y != y) {
            ui->touch_down = true;
            ui->touch_x = (int16_t)x;
            ui->touch_y = (int16_t)y;
            ui->dirty = true;
        }
        return MD_WIFI_UI_ACT_NONE;
    }

    if (!ui->touch_down) {
        return MD_WIFI_UI_ACT_NONE;
    }
    int rx = ui->touch_x;
    int ry = ui->touch_y;
    ui->touch_down = false;
    ui->dirty = true;

    if (ui->mode == MD_WIFI_UI_STANDBY) {
        if (rect_hit(&k_btn_standby_wifi, rx, ry)) {
            ui->mode = MD_WIFI_UI_SCAN;
            return MD_WIFI_UI_ACT_SCAN;
        }
        return MD_WIFI_UI_ACT_NONE;
    }

    if (ui->mode == MD_WIFI_UI_SCAN) {
        if (rect_hit(&k_btn_rescan, rx, ry)) {
            return MD_WIFI_UI_ACT_SCAN;
        }
        if (rect_hit(&k_btn_close, rx, ry)) {
            ui->mode = MD_WIFI_UI_STANDBY;
            return MD_WIFI_UI_ACT_NONE;
        }
        unsigned pages = (ui->ap_count > 0) ? ((ui->ap_count + 7u) / 8u) : 1u;
        if (pages > 1u) {
            if (rect_hit(&k_btn_prev, rx, ry) && ui->page > 0) {
                ui->page--;
                return MD_WIFI_UI_ACT_NONE;
            }
            if (rect_hit(&k_btn_next, rx, ry) && (unsigned)(ui->page + 1u) < pages) {
                ui->page++;
                return MD_WIFI_UI_ACT_NONE;
            }
        }
        unsigned base = (unsigned)ui->page * 8u;
        for (unsigned slot = 0; slot < 8u && (base + slot) < ui->ap_count; ++slot) {
            ui_rect_t r = ap_card_rect(slot);
            if (rect_hit(&r, rx, ry)) {
                const mac_display_wifi_ap_t *ap = &ui->aps[base + slot];
                snprintf(ui->selected_ssid, sizeof(ui->selected_ssid), "%s", ap->ssid);
                ui->selected_open = ap->open;
                ui->password[0] = '\0';
                ui->pwd_len = 0;
                ui->kb_shift = false;
                ui->kb_sym = false;
                ui->mode = MD_WIFI_UI_PASSWORD;
                return MD_WIFI_UI_ACT_NONE;
            }
        }
        return MD_WIFI_UI_ACT_NONE;
    }

    /* MD_WIFI_UI_PASSWORD */
    if (rect_hit(&k_btn_back, rx, ry)) {
        ui->mode = MD_WIFI_UI_SCAN;
        return MD_WIFI_UI_ACT_NONE;
    }
    if (rect_hit(&k_btn_show, rx, ry)) {
        ui->show_pwd = !ui->show_pwd;
        return MD_WIFI_UI_ACT_NONE;
    }
    if (rect_hit(&k_btn_clear, rx, ry)) {
        ui->password[0] = '\0';
        ui->pwd_len = 0;
        return MD_WIFI_UI_ACT_NONE;
    }

    for (unsigned col = 0; col < 10u; ++col) {
        ui_rect_t r0 = kb_top_rect(0, col);
        if (rect_hit(&r0, rx, ry)) {
            kb_append_char(ui, ui->kb_sym ? k_row0_sym[col] : k_row0_norm[col]);
            return MD_WIFI_UI_ACT_NONE;
        }
        ui_rect_t r1 = kb_top_rect(1, col);
        if (rect_hit(&r1, rx, ry)) {
            char ch = ui->kb_sym ? k_row1_sym[col] : (ui->kb_shift ? k_row1_hi[col] : k_row1_lo[col]);
            kb_append_char(ui, ch);
            return MD_WIFI_UI_ACT_NONE;
        }
        ui_rect_t r2 = kb_top_rect(2, col);
        if (rect_hit(&r2, rx, ry)) {
            if (col == 9u) {
                if (ui->pwd_len > 0) {
                    ui->pwd_len--;
                    ui->password[ui->pwd_len] = '\0';
                }
            } else {
                char ch = ui->kb_sym ? k_row2_sym[col] : (ui->kb_shift ? k_row2_hi[col] : k_row2_lo[col]);
                kb_append_char(ui, ch);
            }
            return MD_WIFI_UI_ACT_NONE;
        }
    }

    if (rect_hit(&k_kb_shift, rx, ry)) {
        ui->kb_sym = false;
        ui->kb_shift = !ui->kb_shift;
        return MD_WIFI_UI_ACT_NONE;
    }
    if (rect_hit(&k_kb_sym, rx, ry)) {
        ui->kb_sym = !ui->kb_sym;
        return MD_WIFI_UI_ACT_NONE;
    }
    for (unsigned i = 0; i < 7u; ++i) {
        ui_rect_t r3 = kb_row3_char_rect(i);
        if (rect_hit(&r3, rx, ry)) {
            char ch = ui->kb_sym ? k_row3_sym[i] : (ui->kb_shift ? k_row3_hi[i] : k_row3_lo[i]);
            kb_append_char(ui, ch);
            return MD_WIFI_UI_ACT_NONE;
        }
    }
    if (rect_hit(&k_kb_space, rx, ry)) {
        kb_append_char(ui, ' ');
        return MD_WIFI_UI_ACT_NONE;
    }
    if (rect_hit(&k_kb_connect, rx, ry)) {
        if (ui->selected_ssid[0] != '\0') {
            ui->mode = MD_WIFI_UI_SCAN;
            return MD_WIFI_UI_ACT_CONNECT;
        }
    }
    return MD_WIFI_UI_ACT_NONE;
}

/* ---------------- Renderers ---------------- */

static void draw_backdrop(uint16_t *fb, uint8_t ori, uint16_t bg, uint16_t grid)
{
    for (uint32_t i = 0; i < SMDP_PANEL_W * SMDP_PANEL_H; ++i) {
        fb[i] = bg;
    }
    for (int gx = 0; gx < (int)SMDP_LOGICAL_W; gx += 64) {
        fill_rect(fb, ori, gx, 0, 1, SMDP_LOGICAL_H, grid);
    }
    for (int gy = 0; gy < (int)SMDP_LOGICAL_H; gy += 64) {
        fill_rect(fb, ori, 0, gy, SMDP_LOGICAL_W, 1, grid);
    }
}

static void render_standby(const mac_display_wifi_ui_t *ui,
                           uint16_t *fb, uint8_t ori,
                           const mac_display_wifi_status_t *wifi,
                           uint32_t tick)
{
    bool connected = wifi && wifi->connected;
    bool configured = wifi && wifi->configured;
    uint16_t bg     = rgb565(12, 16, 24);
    uint16_t grid   = rgb565(22, 30, 44);
    uint16_t card   = rgb565(20, 26, 38);
    uint16_t border = connected ? rgb565(56, 189, 248) : rgb565(71, 85, 105);
    uint16_t title  = rgb565(241, 245, 249);
    uint16_t muted  = rgb565(148, 163, 184);
    uint16_t accent = connected ? rgb565(52, 211, 153) : rgb565(251, 191, 36);
    uint16_t cyan   = rgb565(56, 189, 248);

    draw_backdrop(fb, ori, bg, grid);

    int cx = 180, cy = 68, cw = 920, ch = 316;
    fill_rect(fb, ori, cx, cy, cw, ch, card);
    stroke_rect(fb, ori, cx, cy, cw, ch, 2, border);
    fill_rect(fb, ori, cx + 2, cy + 2, 8, ch - 4, accent);

    /* Display bezel glyph */
    stroke_rect(fb, ori, cx + 44, cy + 66, 132, 74, 4, title);
    fill_rect(fb, ori, cx + 96, cy + 146, 28, 10, muted);
    fill_rect(fb, ori, cx + 76, cy + 158, 68, 6, muted);
    fill_rect(fb, ori, cx + 56, cy + 78, 108, 50,
              connected ? rgb565(14, 116, 144) : rgb565(30, 41, 59));

    draw_text_n(fb, ori, cx + 212, cy + 34, 6, title, "MAC DISPLAY", 16);
    draw_text_n(fb, ori, cx + 212, cy + 96, 3, cyan, "1280x452  WIRELESS WIFI", 32);

    char line1[64];
    if (connected) {
        snprintf(line1, sizeof(line1), "WIFI %s (%ddBm)", wifi->ip, (int)wifi->rssi);
    } else if (configured) {
        snprintf(line1, sizeof(line1), "CONNECTING %s...", wifi->ssid);
    } else {
        snprintf(line1, sizeof(line1), "WIFI NOT CONFIGURED");
    }
    draw_text_n(fb, ori, cx + 212, cy + 136, 3, accent, line1, 36);
    draw_text_n(fb, ori, cx + 212, cy + 174, 2, muted,
                connected ? "WAITING FOR MAC HOST ON TCP :45201"
                          : "TAP WIFI SETUP TO SCAN 2.4G NETWORKS", 46);

    int bar_x = cx + 212, bar_y = cy + 210, bar_w = 560;
    fill_rect(fb, ori, bar_x, bar_y, bar_w, 6, rgb565(30, 41, 59));
    int seg_w = 120;
    int seg_x = bar_x + (int)((tick * 24u) % (uint32_t)(bar_w - seg_w));
    fill_rect(fb, ori, seg_x, bar_y, seg_w, 6, accent);

    bool hit = ui->touch_down && rect_hit(&k_btn_standby_wifi, ui->touch_x, ui->touch_y);
    draw_button(fb, ori, &k_btn_standby_wifi,
                rgb565(3, 105, 161), cyan, title, 3, "WIFI SETUP", hit);
}

static void render_scan_modal(const mac_display_wifi_ui_t *ui,
                              uint16_t *fb, uint8_t ori,
                              const mac_display_wifi_status_t *wifi)
{
    uint16_t bg     = rgb565(8, 12, 20);
    uint16_t grid   = rgb565(18, 25, 38);
    uint16_t modal  = rgb565(20, 26, 38);
    uint16_t cyan   = rgb565(56, 189, 248);
    uint16_t green  = rgb565(52, 211, 153);
    uint16_t amber  = rgb565(251, 191, 36);
    uint16_t red    = rgb565(248, 113, 113);
    uint16_t title  = rgb565(241, 245, 249);
    uint16_t muted  = rgb565(148, 163, 184);

    draw_backdrop(fb, ori, bg, grid);

    fill_rect(fb, ori, 28, 14, 1224, 424, modal);
    stroke_rect(fb, ori, 28, 14, 1224, 424, 2, cyan);

    /* Header */
    draw_text_n(fb, ori, 50, 34, 4, title, "WIFI SETUP", 12);

    char st_txt[sizeof("CONNECTED:  ()") + sizeof(wifi->ssid) + sizeof(wifi->ip)];
    uint16_t st_col = muted;
    if (wifi && wifi->connected) {
        snprintf(st_txt, sizeof(st_txt), "CONNECTED: %s (%s)", wifi->ssid, wifi->ip);
        st_col = green;
    } else if (wifi && wifi->connect_failed) {
        snprintf(st_txt, sizeof(st_txt), "CONNECT FAILED - CHECK PASSWORD");
        st_col = red;
    } else if (wifi && wifi->configured) {
        snprintf(st_txt, sizeof(st_txt), "CONNECTING: %s...", wifi->ssid);
        st_col = amber;
    } else if (wifi && wifi->scanning) {
        snprintf(st_txt, sizeof(st_txt), "SCANNING 2.4G WIFI...");
        st_col = cyan;
    } else {
        snprintf(st_txt, sizeof(st_txt), "TAP A 2.4G WIFI NETWORK (%u FOUND)", ui->ap_count);
        st_col = muted;
    }
    draw_text_n(fb, ori, 316, 41, 2, st_col, st_txt, 45);

    bool hit_rescan = ui->touch_down && rect_hit(&k_btn_rescan, ui->touch_x, ui->touch_y);
    bool hit_close  = ui->touch_down && rect_hit(&k_btn_close, ui->touch_x, ui->touch_y);
    draw_button(fb, ori, &k_btn_rescan, rgb565(3, 105, 161), cyan, title, 2,
                (wifi && wifi->scanning) ? "SCANNING" : "RESCAN", hit_rescan);
    draw_button(fb, ori, &k_btn_close, rgb565(51, 65, 85), rgb565(100, 116, 139),
                title, 2, "CLOSE", hit_close);

    fill_rect(fb, ori, 44, 82, 1192, 2, rgb565(30, 41, 59));

    /* AP List (2 cols x 4 rows) */
    if (ui->ap_count == 0) {
        const char *msg = (wifi && wifi->scanning)
                          ? "SCANNING NEARBY 2.4GHz WIFI..."
                          : "NO 2.4GHz WIFI FOUND - TAP RESCAN";
        draw_text_centered(fb, ori, 48, 120, 1184, 220, 3,
                           (wifi && wifi->scanning) ? cyan : amber, msg);
    } else {
        unsigned base = (unsigned)ui->page * 8u;
        for (unsigned slot = 0; slot < 8u && (base + slot) < ui->ap_count; ++slot) {
            const mac_display_wifi_ap_t *ap = &ui->aps[base + slot];
            ui_rect_t r = ap_card_rect(slot);
            bool is_cur = (wifi && wifi->connected && strcmp(wifi->ssid, ap->ssid) == 0);
            bool pressed = ui->touch_down && rect_hit(&r, ui->touch_x, ui->touch_y);

            uint16_t cbg = pressed ? rgb565(3, 105, 161)
                         : (is_cur ? rgb565(15, 58, 56) : rgb565(30, 41, 59));
            uint16_t cbd = pressed ? rgb565(224, 242, 254)
                         : (is_cur ? green : rgb565(51, 65, 85));

            fill_rect(fb, ori, r.x, r.y, r.w, r.h, cbg);
            stroke_rect(fb, ori, r.x, r.y, r.w, r.h, 2, cbd);
            draw_signal_bars(fb, ori, r.x + 16, r.y + 18, ap->rssi);

            draw_text_n(fb, ori, r.x + 56, r.y + 12, 3, title, ap->ssid, 20);

            char meta[36];
            if (is_cur) {
                snprintf(meta, sizeof(meta), "CONNECTED  CH %u", (unsigned)ap->channel);
            } else {
                snprintf(meta, sizeof(meta), "CH %u  %s",
                         (unsigned)ap->channel, ap->open ? "OPEN" : "WPA/WPA2");
            }
            draw_text_n(fb, ori, r.x + 56, r.y + 40, 2, is_cur ? green : muted, meta, 28);

            char rssi_txt[16];
            snprintf(rssi_txt, sizeof(rssi_txt), "%ddBm", (int)ap->rssi);
            uint16_t rcol = (ap->rssi >= -67) ? green : ((ap->rssi >= -78) ? amber : red);
            draw_text_n(fb, ori, r.x + 482, r.y + 23, 2, rcol, rssi_txt, 8);
        }
    }

    /* Footer */
    unsigned pages = (ui->ap_count > 0) ? ((ui->ap_count + 7u) / 8u) : 1u;
    char foot[64];
    if (wifi && wifi->connected) {
        snprintf(foot, sizeof(foot), "IP: %s  TCP:45201  READY FOR WIRELESS MAC", wifi->ip);
        draw_text_n(fb, ori, 50, 397, 2, green, foot, 56);
    } else {
        snprintf(foot, sizeof(foot), "PAGE %u/%u  |  WIRELESS MODE (2.4GHz ONLY)",
                 (unsigned)ui->page + 1u, pages);
        draw_text_n(fb, ori, 50, 397, 2, muted, foot, 56);
    }

    if (pages > 1u) {
        bool hit_prev = ui->touch_down && rect_hit(&k_btn_prev, ui->touch_x, ui->touch_y);
        bool hit_next = ui->touch_down && rect_hit(&k_btn_next, ui->touch_x, ui->touch_y);
        draw_button(fb, ori, &k_btn_prev,
                    ui->page > 0 ? rgb565(30, 41, 59) : rgb565(20, 26, 38),
                    ui->page > 0 ? cyan : rgb565(51, 65, 85),
                    ui->page > 0 ? title : muted, 2, "< PREV", hit_prev && ui->page > 0);
        bool can_next = (unsigned)(ui->page + 1u) < pages;
        draw_button(fb, ori, &k_btn_next,
                    can_next ? rgb565(30, 41, 59) : rgb565(20, 26, 38),
                    can_next ? cyan : rgb565(51, 65, 85),
                    can_next ? title : muted, 2, "NEXT >", hit_next && can_next);
    }
}

static void render_password_modal(const mac_display_wifi_ui_t *ui,
                                  uint16_t *fb, uint8_t ori,
                                  uint32_t tick)
{
    uint16_t bg     = rgb565(8, 12, 20);
    uint16_t modal  = rgb565(20, 26, 38);
    uint16_t cyan   = rgb565(56, 189, 248);
    uint16_t green  = rgb565(52, 211, 153);
    uint16_t title  = rgb565(241, 245, 249);
    uint16_t muted  = rgb565(148, 163, 184);
    uint16_t kfill  = rgb565(30, 41, 59);
    uint16_t kbd    = rgb565(71, 85, 105);

    for (uint32_t i = 0; i < SMDP_PANEL_W * SMDP_PANEL_H; ++i) {
        fb[i] = bg;
    }
    fill_rect(fb, ori, 20, 10, 1240, 432, modal);
    stroke_rect(fb, ori, 20, 10, 1240, 432, 2, cyan);

    /* Top bar */
    bool hit_back  = ui->touch_down && rect_hit(&k_btn_back, ui->touch_x, ui->touch_y);
    bool hit_show  = ui->touch_down && rect_hit(&k_btn_show, ui->touch_x, ui->touch_y);
    bool hit_clear = ui->touch_down && rect_hit(&k_btn_clear, ui->touch_x, ui->touch_y);
    draw_button(fb, ori, &k_btn_back, rgb565(51, 65, 85), rgb565(100, 116, 139), title, 2, "< BACK", hit_back);
    draw_button(fb, ori, &k_btn_show, kfill, cyan, title, 2, ui->show_pwd ? "HIDE" : "SHOW", hit_show);
    draw_button(fb, ori, &k_btn_clear, rgb565(71, 85, 105), rgb565(148, 163, 184), title, 2, "CLEAR", hit_clear);

    char hdr[48];
    snprintf(hdr, sizeof(hdr), "WIFI: %s", ui->selected_ssid);
    draw_text_n(fb, ori, 194, 29, 3, title, hdr, 38);

    /* Input box */
    fill_rect(fb, ori, 36, 72, 1208, 54, rgb565(11, 17, 32));
    stroke_rect(fb, ori, 36, 72, 1208, 54, 2, cyan);

    char vis[65];
    unsigned start = 0;
    if (ui->pwd_len > 54u) {
        start = (unsigned)ui->pwd_len - 54u;
    }
    unsigned show_n = (unsigned)ui->pwd_len - start;
    for (unsigned i = 0; i < show_n; ++i) {
        vis[i] = ui->show_pwd ? ui->password[start + i] : '*';
    }
    vis[show_n] = '\0';

    if (show_n > 0) {
        draw_text_n(fb, ori, 52, 88, 3, title, vis, 54);
    } else {
        draw_text_n(fb, ori, 52, 92, 2, muted,
                    ui->selected_open ? "OPEN NETWORK - TAP CONNECT DIRECTLY"
                                      : "ENTER WIFI PASSWORD...", 40);
    }
    if ((tick & 2u) == 0u) {
        int cur_x = 52 + (int)show_n * 18;
        if (cur_x < 1100) {
            fill_rect(fb, ori, cur_x, 84, 3, 28, cyan);
        }
    }

    char len_txt[16];
    snprintf(len_txt, sizeof(len_txt), "LEN:%u", (unsigned)ui->pwd_len);
    draw_text_n(fb, ori, 1142, 92, 2, muted, len_txt, 8);

    /* Keyboard rows 0..2 */
    for (unsigned col = 0; col < 10u; ++col) {
        char lbl[2] = { 0, 0 };

        ui_rect_t r0 = kb_top_rect(0, col);
        lbl[0] = ui->kb_sym ? k_row0_sym[col] : k_row0_norm[col];
        draw_button(fb, ori, &r0, kfill, kbd, title, 3, lbl,
                    ui->touch_down && rect_hit(&r0, ui->touch_x, ui->touch_y));

        ui_rect_t r1 = kb_top_rect(1, col);
        lbl[0] = ui->kb_sym ? k_row1_sym[col] : (ui->kb_shift ? k_row1_hi[col] : k_row1_lo[col]);
        draw_button(fb, ori, &r1, kfill, kbd, title, 3, lbl,
                    ui->touch_down && rect_hit(&r1, ui->touch_x, ui->touch_y));

        ui_rect_t r2 = kb_top_rect(2, col);
        bool hit2 = ui->touch_down && rect_hit(&r2, ui->touch_x, ui->touch_y);
        if (col == 9u) {
            draw_button(fb, ori, &r2, rgb565(127, 29, 29), rgb565(248, 113, 113), title, 2, "DEL", hit2);
        } else {
            lbl[0] = ui->kb_sym ? k_row2_sym[col] : (ui->kb_shift ? k_row2_hi[col] : k_row2_lo[col]);
            draw_button(fb, ori, &r2, kfill, kbd, title, 3, lbl, hit2);
        }
    }

    /* Keyboard row 3 */
    bool hit_shift = ui->touch_down && rect_hit(&k_kb_shift, ui->touch_x, ui->touch_y);
    bool hit_sym   = ui->touch_down && rect_hit(&k_kb_sym, ui->touch_x, ui->touch_y);
    draw_button(fb, ori, &k_kb_shift,
                (!ui->kb_sym && ui->kb_shift) ? rgb565(3, 105, 161) : rgb565(51, 65, 85),
                (!ui->kb_sym && ui->kb_shift) ? cyan : kbd,
                title, 2, ui->kb_shift ? "ABC" : "abc", hit_shift);
    draw_button(fb, ori, &k_kb_sym,
                ui->kb_sym ? rgb565(3, 105, 161) : rgb565(51, 65, 85),
                ui->kb_sym ? cyan : kbd,
                title, 2, ui->kb_sym ? "ABC" : "#@!", hit_sym);

    for (unsigned i = 0; i < 7u; ++i) {
        char lbl[2] = { ui->kb_sym ? k_row3_sym[i] : (ui->kb_shift ? k_row3_hi[i] : k_row3_lo[i]), 0 };
        ui_rect_t r3 = kb_row3_char_rect(i);
        draw_button(fb, ori, &r3, kfill, kbd, title, 3, lbl,
                    ui->touch_down && rect_hit(&r3, ui->touch_x, ui->touch_y));
    }

    bool hit_spc  = ui->touch_down && rect_hit(&k_kb_space, ui->touch_x, ui->touch_y);
    bool hit_conn = ui->touch_down && rect_hit(&k_kb_connect, ui->touch_x, ui->touch_y);
    draw_button(fb, ori, &k_kb_space, kfill, kbd, title, 2, "SPACE", hit_spc);
    draw_button(fb, ori, &k_kb_connect, rgb565(5, 150, 105), green, title, 3, "CONNECT", hit_conn);
}

void mac_display_wifi_ui_render(const mac_display_wifi_ui_t *ui,
                                uint16_t *fb, uint8_t orientation,
                                const mac_display_wifi_status_t *wifi,
                                uint32_t tick)
{
    if (!ui || !fb) {
        return;
    }
    switch (ui->mode) {
    case MD_WIFI_UI_SCAN:
        render_scan_modal(ui, fb, orientation, wifi);
        break;
    case MD_WIFI_UI_PASSWORD:
        render_password_modal(ui, fb, orientation, tick);
        break;
    case MD_WIFI_UI_STANDBY:
    default:
        render_standby(ui, fb, orientation, wifi, tick);
        break;
    }
}
