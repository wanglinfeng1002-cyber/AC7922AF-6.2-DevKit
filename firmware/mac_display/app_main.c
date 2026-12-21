#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "system/includes.h"
#include "device/device.h"
#include "device/gpio.h"
#include "event/device_event.h"
#include "asm/dcache.h"
#include "asm/irq.h"
#include "asm/sfc_norflash_api.h"
#include "asm/dsi_api.h"
#include "asm/jldma2d.h"
#include "dma2d_common_api.h"
#include "usb/device/usb_stack.h"
#include "usb/device/cdc.h"
#include "printer.h"

#include "board.h"
#include "lcd_config.h"
#include "lcd_driver.h"
#include "touch_axs15260.h"
#include "smdp_protocol.h"
#include "smdp_parser.h"
#include "mac_display_jpeg.h"
#include "mac_display_standby.h"
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
#include "mac_display_wifi.h"
#include "mac_display_wifi_ui.h"
#define MD_FORCE_WIFI_ONLY 1
#endif

extern int pc_device_event_handler(struct sys_event *e);
extern void go_mask_usb_updata(void);

const struct irq_info irq_info_table[] = {
    { -1, -1, -1 },
};

const struct task_info task_info_table[] = {
    { "app_core",         15, 2048, 1024 },
    { "sys_event",        29,  512,    0 },
    { "systimer",         14,  256,    0 },
    { "sys_timer",         9,  512,  128 },
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
    { "RtmpMlmeTask",     20,  900,    0 },
    { "RtmpCmdQTask",     20,  300,    0 },
    { "tcpip_thread",     19, 1024,    0 },
    { "wl_rx_irq_thread", 19,  384,    0 },
    { "tasklet",          16, 1400,    0 },
#endif
    { 0, 0, 0, 0 },
};

/* Dual 452x1280 RGB565 framebuffers (32-byte aligned for DMM & DMA2D). */
static u16 s_fb[2][PANEL_H][PANEL_W] __attribute__((aligned(32)));
static u8  s_rx_payload[SMDP_MAX_PAYLOAD_BYTES] __attribute__((aligned(32)));

static void *volatile s_pending_frame;
static volatile u32   s_scanned_frames;
static OS_SEM         s_frame_swapped;
static OS_MUTEX       s_fb_mutex;
static unsigned int   s_back_idx = 1;
static bool           s_back_synced;

/* After a swap these are the only regions where the two buffers differ.
 * While assembling a batch, accumulate its damage until the final COMMIT. */
typedef struct { uint16_t x, y, w, h; } damage_rect_t;
#define MAX_DAMAGE_RECTS 8
static damage_rect_t s_damage[MAX_DAMAGE_RECTS];
static unsigned s_damage_count; /* 0 means unknown or full screen */
static bool s_full_damage;

extern int jldma2d_copy(uint8_t *dest, uint8_t *src, uint32_t dest_stride,
                        uint32_t src_stride, uint32_t format, uint32_t w, uint32_t h);

/* USB Vendor Bulk wakeup state */
static OS_SEM         s_usb_rx_sem;
static volatile u8    s_active_usb_id = 1; /* HUSB1 on AC7922AF */
static volatile bool  s_usb_online;
static volatile bool  s_usb_need_reset;
static OS_MUTEX       s_usb_tx_mutex;
static volatile u8    s_active_xport = 1;  /* 1 = USB, 2 = Wi-Fi */

/* Runtime display configuration & telemetry */
static volatile uint8_t  s_orientation = 0; /* Default 0-deg upright landscape matching DevKit layout */
static volatile uint8_t  s_standby_timeout_s = 6;
static volatile bool     s_streaming_active;
static volatile u32      s_last_frame_ms;
static volatile uint16_t s_evt_seq;
static volatile u32      s_frames_presented;
static volatile u32      s_fps_window_ms;
static volatile u32      s_fps_window_frames;
static volatile uint16_t s_measured_fps_x10;

static smdp_parser_t s_parser;

/* ---------------- LCD VSYNC swap ---------------- */

static void *on_frame_end(void)
{
    ++s_scanned_frames;
    void *next = s_pending_frame;
    if (next) {
        s_pending_frame = NULL;
        os_sem_post(&s_frame_swapped);
    }
    return next;
}

static bool present_back_buffer_locked(bool flush_all)
{
    u16 *buf = &s_fb[s_back_idx][0][0];
    if (flush_all) {
        mac_display_cache_flush(buf, sizeof(s_fb[0]));
        s_damage_count = 0;
    }
    s_back_synced = false;
    s_pending_frame = buf;
    if (os_sem_pend(&s_frame_swapped, 12) != 0) {
        unsigned long flags;
        local_irq_save(flags);
        bool still_pending = (s_pending_frame != NULL);
        s_pending_frame = NULL;
        local_irq_restore(flags);
        if (still_pending) {
            s_damage_count = 0;
            return false;
        }
        /* ISR already took this frame at the timeout boundary. */
        os_sem_pend(&s_frame_swapped, 0);
    }
    s_back_idx ^= 1u;
    if (flush_all) {
        return true; /* Do not count standby animation as streamed video. */
    }

    ++s_frames_presented;
    ++s_fps_window_frames;
    u32 now = timer_get_ms();
    if (s_fps_window_ms == 0u) {
        s_fps_window_ms = now;
    } else if (now - s_fps_window_ms >= 1000u) {
        s_measured_fps_x10 = (uint16_t)((s_fps_window_frames * 10000u) / (now - s_fps_window_ms));
        s_fps_window_ms = now;
        s_fps_window_frames = 0u;
    }
    return true;
}

static void ensure_back_synced_locked(bool full_sync)
{
    if (s_back_synced && !full_sync) {
        return;
    }
    if (!full_sync) {
        unsigned front = s_back_idx ^ 1u;
        if (s_damage_count) {
            for (unsigned i = 0; i < s_damage_count; ++i) {
                damage_rect_t r = s_damage[i];
                for (unsigned y = r.y; y < r.y + r.h; ++y) {
                    u16 *dst = &s_fb[s_back_idx][y][r.x];
                    memcpy(dst, &s_fb[front][y][r.x], r.w * 2u);
                    mac_display_cache_flush(dst, r.w * 2u);
                }
            }
        } else {
            u8 *dst = (u8 *)s_fb[s_back_idx];
            u8 *src = (u8 *)s_fb[front];
            mac_display_cache_flush_inv(dst, sizeof(s_fb[0]));
            jldma2d_copy(dst, src, PANEL_W * 2u, PANEL_W * 2u,
                         JLDMA2D_FORMAT_RGB565, PANEL_W, PANEL_H);
            mac_display_cache_flush_inv(dst, sizeof(s_fb[0]));
        }
    }
    s_damage_count = 0;
    s_full_damage = full_sync;
    s_back_synced = true;
}

static void record_damage_locked(const smdp_hdr_t *hdr)
{
    if (s_full_damage) {
        return;
    }
    if (s_damage_count == MAX_DAMAGE_RECTS || (u32)hdr->w * hdr->h > 42000u) {
        s_damage_count = 0;
        s_full_damage = true;
        return;
    }
    s_damage[s_damage_count++] = (damage_rect_t){hdr->x, hdr->y, hdr->w, hdr->h};
}

/* ---------------- Transport event sender (USB Bulk IN or Wi-Fi TCP) ---------------- */

static void send_event_on(u8 xport, uint8_t type, uint8_t flags,
                          uint16_t x, uint16_t y,
                          uint16_t v1, uint16_t v2)
{
    smdp_evt_t evt;
    evt.magic = SMDP_MAGIC_EVT;
    evt.type  = type;
    evt.flags = flags;
    evt.x     = x;
    evt.y     = y;
    evt.v1    = v1;
    evt.v2    = v2;

#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
    if (xport == MD_XPORT_WIFI) {
        os_mutex_pend(&s_usb_tx_mutex, 0);
        evt.seq = ++s_evt_seq;
        os_mutex_post(&s_usb_tx_mutex);
        mac_display_wifi_send_event(&evt);
        return;
    }
#else
    (void)xport;
#endif

    if (!s_usb_online) {
        return;
    }
    os_mutex_pend(&s_usb_tx_mutex, 0);
    evt.seq   = ++s_evt_seq;
    if (s_usb_online) {
        printer_write_data(s_active_usb_id, (u8 *)&evt, sizeof(evt));
    }
    os_mutex_post(&s_usb_tx_mutex);
}

static void send_usb_event(uint8_t type, uint8_t flags,
                           uint16_t x, uint16_t y,
                           uint16_t v1, uint16_t v2)
{
    send_event_on(s_active_xport, type, flags, x, y, v1, v2);
}

static void send_hello_event_on(u8 xport)
{
    uint8_t flags = (uint8_t)((s_orientation & 0x01u) | ((board_get_backlight() & 0x7Fu) << 1));
    uint16_t caps = SMDP_CAP_BATCH_RGB565;
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
    caps |= SMDP_CAP_WIFI;
#endif
    send_event_on(xport, SMDP_EVT_HELLO, flags, caps, 0, SMDP_LOGICAL_W, SMDP_LOGICAL_H);
}

static const char *standby_wifi_line(void)
{
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
    static char line[48];
    mac_display_wifi_status_t st;
    mac_display_wifi_get_status(&st);
    if (st.connected) {
        snprintf(line, sizeof(line), "WIFI %s", st.ip);
        return line;
    }
    if (st.configured) {
        return "WIFI CONNECTING...";
    }
#endif
    return NULL;
}

/* ---------------- USB hooks called by firmware/port/usb/printer.c ---------------- */

void mac_display_usb_bulk_wakeup(const usb_dev usb_id)
{
    s_active_usb_id = (u8)usb_id;
    os_sem_post(&s_usb_rx_sem);
}

void mac_display_usb_reset_hook(const usb_dev usb_id)
{
    s_active_usb_id = (u8)usb_id;
    s_usb_need_reset = true;
    os_sem_post(&s_usb_rx_sem);
}

/* ---------------- OTG / PC device event handler ---------------- */

static int mac_display_sys_device_event(struct sys_event *e)
{
    if (e->from == DEVICE_EVENT_FROM_OTG) {
        return pc_device_event_handler(e);
    }
    if (e->from == DEVICE_EVENT_FROM_PC) {
        struct device_event *ev = (struct device_event *)e->payload;
        if (ev->event == DEVICE_EVENT_IN) {
            s_active_usb_id = (u8)ev->value;
            s_usb_online = true;
            s_usb_need_reset = true;
            os_sem_post(&s_usb_rx_sem);
            printf("[MD_USB] USB%u online (HS composite CDC + Vendor Bulk)\n", (unsigned)ev->value);
        } else if (ev->event == DEVICE_EVENT_OUT) {
            s_usb_online = false;
            s_streaming_active = false;
            s_usb_need_reset = true;
            printf("[MD_USB] USB%u offline\n", (unsigned)ev->value);
        }
        return true;
    }
    return false;
}

SYS_EVENT_STATIC_HANDLER_REGISTER(mac_display_dev_evt, 0) = {
    .event_type = SYS_DEVICE_EVENT,
    .prob_handler = mac_display_sys_device_event,
    .post_handler = NULL,
};

/* ---------------- SMDP packet execution ---------------- */

static void handle_smdp_packet(const smdp_hdr_t *hdr, const uint8_t *payload, void *user)
{
    u8 xport = (user != NULL) ? (u8)(uintptr_t)user : 1u;
    u32 t0 = timer_get_ms();

    switch (hdr->cmd) {
    case SMDP_CMD_FRAME_JPEG:
    case SMDP_CMD_FRAME_RGB565: {
        bool jpeg = hdr->cmd == SMDP_CMD_FRAME_JPEG;
        bool commit = (hdr->flags & SMDP_FLAG_COMMIT) != 0;
        bool full_sync = (hdr->flags & SMDP_FLAG_FULL_SYNC) != 0;
        int rc = 0;
        os_mutex_pend(&s_fb_mutex, 0);
        ensure_back_synced_locked(full_sync);
        if (jpeg) {
            rc = mac_display_jpeg_decode_rect(payload, hdr->payload_len,
                &s_fb[s_back_idx][0][0], PANEL_W, hdr->x, hdr->y, hdr->w, hdr->h);
            if (!rc) {
                mac_display_cache_flush(s_fb[s_back_idx][hdr->y], (u32)hdr->h * PANEL_W * 2u);
            }
        } else {
            for (unsigned row = 0; row < hdr->h; ++row) {
                u16 *dst = &s_fb[s_back_idx][hdr->y + row][hdr->x];
                memcpy(dst, payload + row * hdr->w * 2u, hdr->w * 2u);
                /* Earlier rectangles also need to reach DDR before the last COMMIT. */
                mac_display_cache_flush(dst, hdr->w * 2u);
            }
        }
        if (rc == 0) {
            record_damage_locked(hdr);
            if (commit && !present_back_buffer_locked(false)) {
                rc = -8;
            }
        }
        bool link_ready = (xport == 1u) ? s_usb_online : true;
        if (rc != 0) {
            s_back_synced = false;
            s_damage_count = 0;
        } else if (commit && link_ready) {
            s_active_xport = xport;
            s_last_frame_ms = timer_get_ms();
            s_streaming_active = true;
        }
        os_mutex_post(&s_fb_mutex);

        if (rc != 0) {
            printf("[MD_FRAME] failed rc=%d rect=(%u,%u %ux%u)\n",
                   rc, hdr->x, hdr->y, hdr->w, hdr->h);
            send_event_on(xport, SMDP_EVT_RESYNC, 0, 0, 0, 0, 0);
        } else if (commit) {
            u32 dt = timer_get_ms() - t0;
            send_event_on(xport, SMDP_EVT_ACK, jpeg ? 0 : 1, hdr->w, hdr->h,
                          (uint16_t)(dt > 65535u ? 65535u : dt), s_measured_fps_x10);
        }
        break;
    }

    case SMDP_CMD_SET_CONFIG: {
        smdp_config_payload_t cfg;
        memcpy(&cfg, payload, sizeof(cfg));
        board_set_backlight(cfg.brightness);
        s_orientation = (cfg.orientation != 0u) ? 1u : 0u;
        if (cfg.standby_timeout_s > 0u) {
            s_standby_timeout_s = cfg.standby_timeout_s;
        }
        printf("[MD_CFG] brightness=%u%% orientation=%u standby=%us xport=%u\n",
               cfg.brightness, s_orientation, s_standby_timeout_s, (unsigned)xport);
        send_hello_event_on(xport);
        break;
    }

    case SMDP_CMD_PING: {
        os_mutex_pend(&s_fb_mutex, 0);
        bool active = s_streaming_active;
        if (active) {
            s_last_frame_ms = timer_get_ms();
        }
        os_mutex_post(&s_fb_mutex);
        send_hello_event_on(xport);
        if (!active) {
            send_event_on(xport, SMDP_EVT_RESYNC, 0, 0, 0, 0, 0);
        }
        break;
    }

    case SMDP_CMD_CLEAR: {
        uint16_t color = hdr->flags;
        if (hdr->payload_len == 2u && payload) {
            memcpy(&color, payload, 2u);
        }
        os_mutex_pend(&s_fb_mutex, 0);
        u16 *dst = &s_fb[s_back_idx][0][0];
        for (uint32_t i = 0; i < PANEL_W * PANEL_H; ++i) {
            dst[i] = color;
        }
        bool shown = present_back_buffer_locked(true);
        os_mutex_post(&s_fb_mutex);
        send_event_on(xport, shown ? SMDP_EVT_ACK : SMDP_EVT_RESYNC, 2, 0, 0, 0, s_measured_fps_x10);
        break;
    }

    case SMDP_CMD_SET_WIFI: {
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
        smdp_wifi_config_t wcfg;
        memcpy(&wcfg, payload, sizeof(wcfg));
        char ssid[33];
        char pwd[65];
        memcpy(ssid, wcfg.ssid, 32);
        ssid[32] = '\0';
        memcpy(pwd, wcfg.password, 64);
        pwd[64] = '\0';
        int rc = mac_display_wifi_set_credentials(ssid, pwd);
        send_event_on(xport, SMDP_EVT_ACK, 3, 0, 0, (uint16_t)(rc == 0 ? 0 : 1), 0);
#else
        send_event_on(xport, SMDP_EVT_ACK, 3, 0, 0, 1, 0);
#endif
        break;
    }

    default:
        break;
    }
}

/* ---------------- High-priority USB Vendor Bulk RX task ---------------- */

static void handle_usb_bulk_packet(const smdp_hdr_t *hdr, const uint8_t *payload, void *user)
{
#if defined(MD_FORCE_WIFI_ONLY) && MD_FORCE_WIFI_ONLY
    /* Wireless-only mode: accept USB Wi-Fi provisioning but force video/touch over Wi-Fi. */
    if (hdr && hdr->cmd == SMDP_CMD_SET_WIFI) {
        handle_smdp_packet(hdr, payload, user);
    }
#else
    handle_smdp_packet(hdr, payload, user);
#endif
}

static void usb_rx_task(void *arg)
{
    (void)arg;
    static u8 chunk[512] __attribute__((aligned(32)));

    smdp_parser_init(&s_parser, s_rx_payload, sizeof(s_rx_payload));

    while (1) {
        os_sem_pend(&s_usb_rx_sem, 20);
        if (s_usb_need_reset) {
            s_usb_need_reset = false;
            smdp_parser_reset(&s_parser);
            os_mutex_pend(&s_fb_mutex, 0);
            s_back_synced = false;
            s_damage_count = 0;
            os_mutex_post(&s_fb_mutex);
        }
        if (!s_usb_online) {
            continue;
        }
        while (s_usb_online) {
            u32 n = printer_read_data(s_active_usb_id, chunk, sizeof(chunk));
            if (n == 0u) {
                break;
            }
            smdp_parser_feed(&s_parser, chunk, n, handle_usb_bulk_packet, (void *)(uintptr_t)1u);
        }
    }
}

/* ---------------- CDC control helper (auto-boot magic) ---------------- */

static void poll_cdc_commands(void)
{
    static char line[128];
    static unsigned pos;
    u8 buf[64];

    if (!s_usb_online) {
        pos = 0;
        return;
    }
    u32 n = cdc_read_data(s_active_usb_id, buf, sizeof(buf));
    for (u32 i = 0; i < n; ++i) {
        char c = (char)buf[i];
        if (c == '\r' || c == '\n') {
            if (pos > 0) {
                line[pos] = '\0';
                if (strcmp(line, "JL_AUTO_BOOT") == 0) {
                    printf("[MD_CDC] JL_AUTO_BOOT received, entering download mode\n");
                    msleep(20);
                    go_mask_usb_updata();
                } else if (strcmp(line, "MACDISPLAY?") == 0) {
                    char reply[64];
                    int rlen = snprintf(reply, sizeof(reply),
                                        "MACDISPLAY 1 %u %u %u %u\n",
                                        SMDP_LOGICAL_W, SMDP_LOGICAL_H,
                                        board_get_backlight(), s_orientation);
                    if (rlen > 0) {
                        cdc_write_data(s_active_usb_id, (u8 *)reply, (u32)rlen);
                    }
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
                } else if (strcmp(line, "WIFI?") == 0) {
                    mac_display_wifi_status_t st;
                    mac_display_wifi_get_status(&st);
                    const char *state = st.connected ? "CONNECTED"
                                      : (st.configured ? "CONNECTING" : "UNCONFIGURED");
                    char reply[128];
                    int rlen = snprintf(reply, sizeof(reply), "WIFI %s %s %d %s pwr=%u cqi=%u\n",
                                        state, st.ip, (int)st.rssi,
                                        st.ssid[0] ? st.ssid : "-",
                                        (unsigned)st.tx_pwr, (unsigned)st.cqi);
                    if (rlen > 0) {
                        cdc_write_data(s_active_usb_id, (u8 *)reply, (u32)rlen);
                    }
                } else if (strncmp(line, "WIFI_SET ", 9) == 0) {
                    char *ssid = line + 9;
                    char *tab = strchr(ssid, '\t');
                    const char *pwd = "";
                    if (tab) {
                        *tab = '\0';
                        pwd = tab + 1;
                    }
                    int rc = mac_display_wifi_set_credentials(ssid, pwd);
                    const char *reply = (rc == 0) ? "WIFI_OK\n" : "WIFI_ERR\n";
                    cdc_write_data(s_active_usb_id, (u8 *)reply, (u32)strlen(reply));
                } else if (strcmp(line, "WIFI_CLEAR") == 0) {
                    mac_display_wifi_set_credentials("", "");
                    const char *reply = "WIFI_CLEARED\n";
                    cdc_write_data(s_active_usb_id, (u8 *)reply, (u32)strlen(reply));
                } else if (strncmp(line, "WIFI_PWR ", 9) == 0) {
                    if (strcmp(line + 9, "auto") == 0) {
                        mac_display_wifi_set_tx_pwr(0xFFu);
                        const char *reply = "WIFI_PWR auto\n";
                        cdc_write_data(s_active_usb_id, (u8 *)reply, (u32)strlen(reply));
                    } else {
                        int pwr = atoi(line + 9);
                        if (pwr >= 0 && pwr <= 6) {
                            mac_display_wifi_set_tx_pwr((uint8_t)pwr);
                            char reply[32];
                            int rlen = snprintf(reply, sizeof(reply), "WIFI_PWR %d\n", pwr);
                            cdc_write_data(s_active_usb_id, (u8 *)reply, (u32)rlen);
                        }
                    }
#endif
                }
                pos = 0;
            }
        } else if (pos + 1u < sizeof(line)) {
            line[pos++] = c;
        }
    }
}

#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
static mac_display_wifi_ui_t s_wifi_ui;

static void on_wifi_client_disconnected(void)
{
    os_mutex_pend(&s_fb_mutex, 0);
    s_back_synced = false;
    s_damage_count = 0;
    if (s_active_xport == MD_XPORT_WIFI) {
        s_streaming_active = false;
    }
    os_mutex_post(&s_fb_mutex);
}

static bool is_usb_online_cb(void)
{
    return s_usb_online;
}
#endif

/* ---------------- Main display, touch & standby service task ---------------- */

static void display_service_task(void *arg)
{
    (void)arg;
    u32 boot_ms = timer_get_ms();
    bool boot_marked_stable = false;

    board_prepare_display_power();
    msleep(150);

    os_mutex_create(&s_fb_mutex);
    os_mutex_create(&s_usb_tx_mutex);
    os_sem_create(&s_frame_swapped, 0);
    os_sem_create(&s_usb_rx_sem, 0);

#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
    /* Complete Wi-Fi RF PA calibration strictly before LCD backlight boost ramp. */
    mac_display_wifi_start(handle_smdp_packet, on_wifi_client_disconnected, is_usb_online_cb);
    /* Open touchscreen Wi-Fi scan setup popup on boot; only auto-scan immediately
     * when unconfigured so saved STA credentials associate without scan contention. */
    mac_display_wifi_ui_init(&s_wifi_ui);
    {
        mac_display_wifi_status_t wst_boot;
        mac_display_wifi_get_status(&wst_boot);
        if (!wst_boot.configured) {
            mac_display_wifi_request_scan();
        }
    }
#endif

    mac_display_jpeg_init();
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
    {
        mac_display_wifi_status_t wst;
        mac_display_wifi_get_status(&wst);
        mac_display_wifi_ui_render(&s_wifi_ui, &s_fb[0][0][0], s_orientation, &wst, 0);
    }
#else
    mac_display_draw_standby(&s_fb[0][0][0], s_orientation, false, 0, standby_wifi_line());
#endif
    mac_display_cache_flush(s_fb[0], sizeof(s_fb[0]));

    void *lcd = dev_open("lcd", NULL);
    if (!lcd) {
        printf("[MD_LCD] Failed to open lcd device\n");
        return;
    }
    int ret = dev_ioctl(lcd, IOCTL_LCD_RGB_SET_ISR_CB, (u32)on_frame_end);
    if (!ret) {
        ret = dev_ioctl(lcd, IOCTL_LCD_RGB_START_DISPLAY, (u32)s_fb[0]);
    }
    for (unsigned i = 0; !ret && i < 20 && !s_scanned_frames; ++i) {
        msleep(10);
    }
    if (ret || !s_scanned_frames) {
        printf("[MD_LCD] First frame scan failed ret=%d\n", ret);
        dev_close(lcd);
        return;
    }
    printf("[MD_LCD] First frame scanned (452x1280 -> 1280x452 landscape)\n");

    if (touch_axs15260_init() != 0) {
        printf("[MD_TP] Touch init failed, continuing display-only\n");
    }

    msleep(250);
    board_start_backlight(100u);

    thread_fork("md_usb_rx", 12, 4096, 0, NULL, usb_rx_task, NULL);

    struct touch_sample prev_tp = {0};
    struct touch_sample cur_tp = {0};
    bool prev_key = false;
    u32 last_tp_send_ms = 0;
    u32 last_standby_ms = 0;
    u32 standby_tick = 0;
    u32 last_stat_ms = timer_get_ms();
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
    uint32_t last_scan_seq = 0;
    bool prev_streaming = false;
    bool prev_wifi_conn = false;
    bool prev_wifi_scan = false;
    bool prev_wifi_fail = false;
    bool prev_wifi_cfg  = false;
#endif

    while (1) {
        u32 now = timer_get_ms();

        if (!boot_marked_stable && (now - boot_ms) >= 6000u) {
            board_mark_boot_stable();
            boot_marked_stable = true;
        }

        poll_cdc_commands();

#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
        if (s_streaming_active && !prev_streaming) {
            mac_display_wifi_ui_dismiss(&s_wifi_ui);
        }
        prev_streaming = s_streaming_active;

        {
            mac_display_wifi_status_t wst;
            mac_display_wifi_get_status(&wst);
            if (wst.scan_seq != last_scan_seq) {
                last_scan_seq = wst.scan_seq;
                mac_display_wifi_ap_t aps[MD_WIFI_MAX_APS];
                unsigned cnt = mac_display_wifi_get_scan_results(aps, MD_WIFI_MAX_APS);
                mac_display_wifi_ui_set_aps(&s_wifi_ui, aps, cnt);
            }
            if (wst.connected != prev_wifi_conn || wst.scanning != prev_wifi_scan ||
                wst.connect_failed != prev_wifi_fail || wst.configured != prev_wifi_cfg) {
                prev_wifi_conn = wst.connected;
                prev_wifi_scan = wst.scanning;
                prev_wifi_fail = wst.connect_failed;
                prev_wifi_cfg  = wst.configured;
                s_wifi_ui.dirty = true;
            }
        }
#endif

        /* Touch polling -> Wi-Fi host event when streaming, or local Wi-Fi setup UI when idle */
        if (touch_axs15260_poll(&cur_tp)) {
            bool state_changed = (cur_tp.pressed != prev_tp.pressed);
            bool pos_changed = (cur_tp.x != prev_tp.x || cur_tp.y != prev_tp.y);
            if (state_changed || (cur_tp.pressed && pos_changed && (now - last_tp_send_ms) >= 8u)) {
                uint16_t mx = 0, my = 0;
                smdp_map_touch(cur_tp.x, cur_tp.y, s_orientation, &mx, &my);
                if (s_streaming_active) {
                    uint8_t action = cur_tp.pressed
                                     ? (state_changed ? SMDP_TOUCH_DOWN : SMDP_TOUCH_MOVE)
                                     : SMDP_TOUCH_UP;
                    send_usb_event(SMDP_EVT_TOUCH, action, mx, my, 0, 0);
                } else {
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
                    md_wifi_ui_action_t act = mac_display_wifi_ui_touch(&s_wifi_ui, mx, my, cur_tp.pressed);
                    if (act == MD_WIFI_UI_ACT_SCAN) {
                        mac_display_wifi_request_scan();
                    } else if (act == MD_WIFI_UI_ACT_CONNECT) {
                        mac_display_wifi_set_credentials(s_wifi_ui.selected_ssid, s_wifi_ui.password);
                    }
#endif
                }
                last_tp_send_ms = now;
                prev_tp = cur_tp;
            }
        }

        /* User button on PD0 */
        bool key_now = board_user_key_pressed() != 0;
        if (key_now != prev_key) {
            prev_key = key_now;
            if (s_streaming_active) {
                send_usb_event(SMDP_EVT_KEY, key_now ? 1u : 0u, 0, 0, 0, 0);
            } else if (key_now) {
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
                mac_display_wifi_ui_open_scan(&s_wifi_ui);
                mac_display_wifi_request_scan();
#endif
            }
        }

#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
        if (!s_streaming_active && s_wifi_ui.dirty) {
            os_mutex_pend(&s_fb_mutex, 0);
            if (!s_streaming_active) {
                mac_display_wifi_status_t wst;
                mac_display_wifi_get_status(&wst);
                mac_display_wifi_ui_render(&s_wifi_ui, &s_fb[s_back_idx][0][0],
                                           s_orientation, &wst, standby_tick);
                s_wifi_ui.dirty = false;
                last_standby_ms = timer_get_ms();
                present_back_buffer_locked(true);
            }
            os_mutex_post(&s_fb_mutex);
        }
#endif

        /* Fast path must not block touch polling on a pending VSYNC. */
        if ((!s_streaming_active && now - last_standby_ms >= 200u) ||
            (s_streaming_active && now - s_last_frame_ms > (u32)s_standby_timeout_s * 1000u)) {
            /* Read the clock after acquiring the same lock used by frame and PING writers. */
            os_mutex_pend(&s_fb_mutex, 0);
            now = timer_get_ms();
            if (s_streaming_active && (now - s_last_frame_ms) > ((u32)s_standby_timeout_s * 1000u)) {
                s_streaming_active = false;
            }
            if (!s_streaming_active && (now - last_standby_ms) >= 200u) {
#if defined(TCFG_WIFI_ENABLE) && TCFG_WIFI_ENABLE
                /* Avoid saturating CPU with full-screen software redraws while TCP client is connecting. */
                if (!mac_display_wifi_client_connected() && (now - last_standby_ms) >= 800u) {
                    last_standby_ms = now;
                    mac_display_wifi_status_t wst;
                    mac_display_wifi_get_status(&wst);
                    mac_display_wifi_ui_render(&s_wifi_ui, &s_fb[s_back_idx][0][0],
                                               s_orientation, &wst, standby_tick++);
                    s_wifi_ui.dirty = false;
                    present_back_buffer_locked(true);
                }
#else
                last_standby_ms = now;
                mac_display_draw_standby(&s_fb[s_back_idx][0][0], s_orientation,
                                         s_usb_online, standby_tick++, standby_wifi_line());
                present_back_buffer_locked(true);
#endif
            }
            os_mutex_post(&s_fb_mutex);
        }

        if (now - last_stat_ms >= 5000u) {
            last_stat_ms = now;
            printf("[MD_STAT] usb=%d stream=%d fps=%u.%u pkts=%u resync=%u\n",
                   s_usb_online ? 1 : 0,
                   s_streaming_active ? 1 : 0,
                   s_measured_fps_x10 / 10u,
                   s_measured_fps_x10 % 10u,
                   (unsigned)s_parser.packets_ok,
                   (unsigned)s_parser.resync_bytes);
        }

        msleep(4);
    }
}

void app_main(void)
{
    const u8 *uid = get_norflash_uuid(0);
    if (uid) {
        printf("MacDisplay UID=%02X%02X%02X%02X%02X%02X%02X%02X\n",
               uid[0], uid[1], uid[2], uid[3], uid[4], uid[5], uid[6], uid[7]);
    }
    printf("[MacDisplay v1.1] AXS15260D 1280x452 USB 2.0 HS + Wi-Fi Secondary Display\n");
    int ret = thread_fork("md_service", 14, 4096, 0, NULL, display_service_task, NULL);
    if (ret) {
        printf("[MacDisplay] Failed to start service thread: %d\n", ret);
    }
}
