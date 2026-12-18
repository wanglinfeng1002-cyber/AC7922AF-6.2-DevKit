#ifndef SMDP_PROTOCOL_H
#define SMDP_PROTOCOL_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Sila Mac Display Protocol (SMDP v1)
 *
 * Transport: USB 2.0 High-Speed Vendor Bulk (EP1 OUT/IN, 512B MPS)
 * Device ID: VID=0x3654, PID=0x4D44 ("MD")
 *
 * Panel physical framebuffer is 452x1280 (RGB565 little-endian).
 * Logical landscape desktop is 1280x452.
 * Host pre-rotates frame pixels into physical panel coordinates (452x1280)
 * according to `orientation`:
 *   - orientation 0: standard landscape   (px = 451 - ly, py = lx)
 *   - orientation 1: 180-deg landscape    (px = ly,       py = 1279 - lx)
 */

#define SMDP_USB_VID                 0x3654u
#define SMDP_USB_PID                 0x4D44u

#define SMDP_PANEL_W                 452u
#define SMDP_PANEL_H                 1280u
#define SMDP_LOGICAL_W               1280u
#define SMDP_LOGICAL_H               452u

#define SMDP_MAGIC_HOST              0x50444D53u /* 'S','M','D','P' little-endian */
#define SMDP_MAGIC_EVT               0x54564553u /* 'S','E','V','T' little-endian */
#define SMDP_PROTO_VERSION           1u

/* Maximum single frame payload (supports full-frame RGB565 or high-Q JPEG) */
#define SMDP_MAX_PAYLOAD_BYTES       (SMDP_PANEL_W * SMDP_PANEL_H * 2u)

/* HELLO.x capabilities. Legacy firmware sends zero. */
#define SMDP_CAP_BATCH_RGB565        (1u << 0)
#define SMDP_CAP_WIFI                (1u << 1)

/* Wireless LAN ports (UDP discovery beacon + TCP SMDP v1 stream) */
#define SMDP_WIFI_UDP_PORT           45200u
#define SMDP_WIFI_TCP_PORT           45201u

/* Host -> Device commands */
enum smdp_cmd {
    SMDP_CMD_FRAME_JPEG   = 0x01,
    SMDP_CMD_FRAME_RGB565 = 0x02,
    SMDP_CMD_SET_CONFIG   = 0x03,
    SMDP_CMD_PING         = 0x04,
    SMDP_CMD_CLEAR        = 0x05,
    SMDP_CMD_SET_WIFI     = 0x06,
};

/* Frame command flags */
#define SMDP_FLAG_COMMIT             (1u << 0) /* Present back buffer on VSYNC */
#define SMDP_FLAG_FULL_SYNC          (1u << 1) /* Overwrites full frame; skip front->back copy */

/* Device -> Host event types */
enum smdp_evt_type {
    SMDP_EVT_TOUCH = 0x01,
    SMDP_EVT_ACK   = 0x02,
    SMDP_EVT_HELLO = 0x03,
    SMDP_EVT_KEY   = 0x04,
    SMDP_EVT_RESYNC = 0x05, /* Present failed or panel returned to standby. */
};

/* Touch event flags */
enum smdp_touch_action {
    SMDP_TOUCH_UP   = 0,
    SMDP_TOUCH_DOWN = 1,
    SMDP_TOUCH_MOVE = 2,
};

/* 20-byte fixed host command header */
typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t  version;
    uint8_t  cmd;
    uint16_t flags;
    uint16_t x;           /* Physical panel X [0..451] */
    uint16_t y;           /* Physical panel Y [0..1279] */
    uint16_t w;           /* Valid width in pixels [1..452] */
    uint16_t h;           /* Valid height in pixels [1..1280] */
    uint32_t payload_len; /* Payload byte count following header */
} smdp_hdr_t;

/* 8-byte payload for SMDP_CMD_SET_CONFIG */
typedef struct __attribute__((packed)) {
    uint8_t brightness;        /* 0..100 percent */
    uint8_t orientation;       /* 0=standard landscape, 1=reversed 180deg landscape */
    uint8_t standby_timeout_s; /* Seconds without frames before standby screen */
    uint8_t reserved[5];
} smdp_config_payload_t;

/* 96-byte payload for SMDP_CMD_SET_WIFI (NUL-padded UTF-8 strings; empty SSID clears Wi-Fi) */
typedef struct __attribute__((packed)) {
    char ssid[32];
    char password[64];
} smdp_wifi_config_t;

/* 16-byte fixed device event packet */
typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t  type;
    uint8_t  flags;
    uint16_t x;
    uint16_t y;
    uint16_t v1;
    uint16_t v2;
    uint16_t seq;
} smdp_evt_t;

_Static_assert(sizeof(smdp_hdr_t) == 20, "smdp_hdr_t must be 20 bytes");
_Static_assert(sizeof(smdp_config_payload_t) == 8, "smdp_config_payload_t must be 8 bytes");
_Static_assert(sizeof(smdp_wifi_config_t) == 96, "smdp_wifi_config_t must be 96 bytes");
_Static_assert(sizeof(smdp_evt_t) == 16, "smdp_evt_t must be 16 bytes");

/* Convert base orientation-0 landscape touch coordinates into active orientation. */
static inline void smdp_map_touch(uint16_t base_x, uint16_t base_y,
                                  uint8_t orientation,
                                  uint16_t *out_x, uint16_t *out_y)
{
    uint16_t x = base_x >= SMDP_LOGICAL_W ? (SMDP_LOGICAL_W - 1u) : base_x;
    uint16_t y = base_y >= SMDP_LOGICAL_H ? (SMDP_LOGICAL_H - 1u) : base_y;
    if (orientation == 1u) {
        x = (uint16_t)((SMDP_LOGICAL_W - 1u) - x);
        y = (uint16_t)((SMDP_LOGICAL_H - 1u) - y);
    }
    if (out_x) {
        *out_x = x;
    }
    if (out_y) {
        *out_y = y;
    }
}

#ifdef __cplusplus
}
#endif

#endif /* SMDP_PROTOCOL_H */
