/* Host-side fault injection for the actual firmware presentation path.
 * test_mac_display.py extracts the target functions into frame_path.inc. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "smdp_parser.h"
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int OS_MUTEX, OS_SEM;
#define PANEL_W SMDP_PANEL_W
#define PANEL_H SMDP_PANEL_H
#define JLDMA2D_FORMAT_RGB565 0
#define local_irq_save(x) ((x) = 0)
#define local_irq_restore(x) ((void)(x))
#define os_mutex_pend(m,t) ((void)(m))
#define os_mutex_post(m) ((void)(m))
#define mac_display_cache_flush(p,n) ((void)(p))
#define mac_display_cache_flush_inv(p,n) ((void)(p))
#define board_set_backlight(p) ((void)(p))
#define board_get_backlight() 75u
#define mac_display_jpeg_decode_rect(...) (-7)
#define mac_display_draw_standby(...) ((void)0)
static u32 clock_ms, acks, resyncs, copies;
static int timeout;
static void *on_frame_end(void);
static u32 timer_get_ms(void) { return clock_ms; }
static void os_sem_post(OS_SEM *sem) { ++*sem; }
static int os_sem_pend(OS_SEM *sem, int ticks)
{
    if (ticks && timeout != 1) assert(on_frame_end());
    if (ticks && timeout) return 1;
    assert(*sem == 1);
    --*sem;
    return 0;
}
static void printer_write_data(u8 usb_id, u8 *bytes, unsigned n)
{
    assert(n == sizeof(smdp_evt_t));
    smdp_evt_t *evt = (smdp_evt_t *)bytes;
    acks += evt->type == SMDP_EVT_ACK;
    resyncs += evt->type == SMDP_EVT_RESYNC;
}
int jldma2d_copy(u8 *dest, u8 *src, u32 ds, u32 ss, u32 format, u32 w, u32 h)
{
    ++copies;
    memcpy(dest, src, w*h*2);
    return 0;
}
#include "frame_path.inc"

int main(void)
{
    s_usb_online = true;
    clock_ms = 10001;
    u16 pixels[] = {1,2,3,4};
    smdp_hdr_t h = {.magic=SMDP_MAGIC_HOST, .version=1, .cmd=SMDP_CMD_FRAME_RGB565,
                    .w=2, .h=2, .payload_len=sizeof(pixels)};
    h.flags = SMDP_FLAG_FULL_SYNC;
    assert(!smdp_header_is_valid(&h, sizeof(pixels)));
    h.flags = 0;
    handle_smdp_packet(&h, (u8 *)pixels, NULL);
    assert(acks == 0 && s_scanned_frames == 0);
    h.flags = SMDP_FLAG_COMMIT;
    h.x = PANEL_W - 2; h.y = PANEL_H - 2;
    handle_smdp_packet(&h, (u8 *)pixels, NULL);
    assert(acks == 1 && s_scanned_frames == 1 && s_frames_presented == 1);
    assert(s_fb[1][0][0] == 1 && s_fb[1][PANEL_H-1][PANEL_W-1] == 4);
    check_idle(10000);
    assert(s_streaming_active);
    h.x = h.y = 20;
    handle_smdp_packet(&h, (u8 *)pixels, NULL);
    assert(copies == 1 && s_fb[0][0][0] == 1 && s_fb[0][PANEL_H-1][PANEL_W-1] == 4);
    timeout = 1;
    pixels[0] = 42;
    handle_smdp_packet(&h, (u8 *)pixels, NULL);
    assert(acks == 2 && resyncs == 1 && s_frames_presented == 2 && !s_pending_frame);
    timeout = 2; /* VSYNC arrives exactly at the timeout boundary */
    h.x = 40;
    handle_smdp_packet(&h, (u8 *)pixels, NULL);
    assert(acks == 3 && s_frames_presented == 3 && s_frame_swapped == 0);
    assert(s_fb[1][20][20] == 1 && s_fb[1][20][40] == 42);
    h.cmd = SMDP_CMD_FRAME_JPEG;
    handle_smdp_packet(&h, (u8 *)pixels, NULL);
    assert(acks == 3 && resyncs == 2 && s_damage_count == 0);
    timeout = 0;
    s_last_frame_ms = UINT32_MAX - 5;
    clock_ms = 4;
    check_idle(clock_ms);
    assert(s_streaming_active);
    clock_ms = 7000;
    check_idle(clock_ms);
    assert(!s_streaming_active && s_frames_presented == 3);
    h.cmd = SMDP_CMD_PING;
    handle_smdp_packet(&h, NULL, NULL);
    assert(resyncs == 3);
    puts("FRAME_PATH_OK");
}
