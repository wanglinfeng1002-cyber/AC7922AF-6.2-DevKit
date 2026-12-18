#ifndef MAC_DISPLAY_NATIVE_H
#define MAC_DISPLAY_NATIVE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MD_USB_VID            0x3654u
#define MD_USB_PID            0x4D44u
#define MD_PANEL_W            452u
#define MD_PANEL_H            1280u
#define MD_LOGICAL_W          1280u
#define MD_LOGICAL_H          452u

#define MD_MAGIC_HOST         0x50444D53u /* 'S','M','D','P' */
#define MD_MAGIC_EVT          0x54564553u /* 'S','E','V','T' */
#define MD_PROTO_VERSION      1u

#define MD_CMD_FRAME_JPEG     0x01u
#define MD_CMD_FRAME_RGB565   0x02u
#define MD_CMD_SET_CONFIG     0x03u
#define MD_CMD_PING           0x04u
#define MD_CMD_CLEAR          0x05u
#define MD_CMD_SET_WIFI       0x06u

#define MD_FLAG_COMMIT        (1u << 0)
#define MD_FLAG_FULL_SYNC     (1u << 1)

#define MD_EVT_TOUCH          0x01u
#define MD_EVT_ACK            0x02u
#define MD_EVT_HELLO          0x03u
#define MD_EVT_KEY            0x04u
#define MD_EVT_RESYNC         0x05u
#define MD_CAP_BATCH_RGB565   (1u << 0)
#define MD_CAP_WIFI           (1u << 1)

#define MD_WIFI_UDP_PORT      45200u
#define MD_WIFI_TCP_PORT      45201u

#define MD_TOUCH_UP           0u
#define MD_TOUCH_DOWN         1u
#define MD_TOUCH_MOVE         2u

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t  version;
    uint8_t  cmd;
    uint16_t flags;
    uint16_t x;
    uint16_t y;
    uint16_t w;
    uint16_t h;
    uint32_t payload_len;
} md_smdp_hdr_t;

typedef struct __attribute__((packed)) {
    uint8_t brightness;
    uint8_t orientation;
    uint8_t standby_timeout_s;
    uint8_t reserved[5];
} md_smdp_config_t;

typedef struct __attribute__((packed)) {
    char ssid[32];
    char password[64];
} md_smdp_wifi_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t  type;
    uint8_t  flags;
    uint16_t x;
    uint16_t y;
    uint16_t v1;
    uint16_t v2;
    uint16_t seq;
} md_smdp_evt_t;

/* Virtual display handle (CoreGraphics private CGVirtualDisplay API) */
typedef struct MDVirtualDisplayHandle MDVirtualDisplayHandle;

#define MD_PLACEMENT_AUTO     0
#define MD_PLACEMENT_BELOW    1
#define MD_PLACEMENT_RIGHT    2
#define MD_PLACEMENT_LEFT     3

MDVirtualDisplayHandle *md_virtual_display_create(uint32_t width,
                                                  uint32_t height,
                                                  double refresh_hz,
                                                  bool hi_dpi,
                                                  const char *name);
uint32_t md_virtual_display_id(MDVirtualDisplayHandle *handle);
bool md_virtual_display_configure_extended(uint32_t display_id, int placement);
bool md_virtual_display_set_rotation(uint32_t display_id, int degrees);
void md_virtual_display_destroy(MDVirtualDisplayHandle *handle);

/* Frame rotation, dirty-rect differ, and hybrid RGB565/JPEG encoder */
typedef struct MDEncoder MDEncoder;

typedef struct {
    bool     has_update;
    uint8_t  cmd;       /* MD_CMD_FRAME_JPEG or MD_CMD_FRAME_RGB565 */
    uint16_t x;
    uint16_t y;
    uint16_t w;
    uint16_t h;
    uint32_t packet_bytes;
} md_encoded_frame_t;

MDEncoder *md_encoder_create(void);
void md_encoder_destroy(MDEncoder *enc);
void md_encoder_reset_history(MDEncoder *enc);
void md_encoder_set_batch(MDEncoder *enc, bool enabled);

/*
 * Rotate BGRA frame (src_w x src_h, e.g. 1280x452 or 2560x904 HiDPI downsampled
 * to 1280x452), compute dirty region against previous frame, and build one or more
 * SMDP packets (only the last carries COMMIT) (20-byte header + payload) inside encoder's internal buffer.
 * Returns pointer to packet bytes (valid until next call) or NULL if no change.
 */
const uint8_t *md_encoder_process_bgra(MDEncoder *enc,
                                       const uint8_t *bgra,
                                       uint32_t src_w,
                                       uint32_t src_h,
                                       uint32_t src_bytes_per_row,
                                       int rotation_deg,
                                       int jpeg_quality,
                                       bool force_full,
                                       bool allow_rgb565_dirty,
                                       md_encoded_frame_t *out_info);

/* libusb 2.0 High-Speed Vendor Bulk transport */
typedef struct MDUsbLink MDUsbLink;

typedef struct {
    uint16_t vid;
    uint16_t pid;
    uint8_t  bus;
    uint8_t  address;
    char     serial[64];
    char     product[64];
} md_usb_device_info_t;

typedef struct {
    char     serial[64];
    char     ip[46];
    uint16_t port;
    int16_t  rssi;
    bool     usb_online;
} md_wifi_device_info_t;

int md_usb_list_devices(md_usb_device_info_t *out_list, int max_count);
int md_wifi_discover(md_wifi_device_info_t *out_list, int max_count, int timeout_ms);
MDUsbLink *md_usb_open(const char *preferred_serial, char *connected_serial, size_t serial_cap);
MDUsbLink *md_tcp_open(const char *ip, uint16_t port, unsigned int timeout_ms);
bool md_usb_is_wifi(MDUsbLink *link);
void md_usb_close(MDUsbLink *link);
bool md_usb_send_bulk(MDUsbLink *link, const uint8_t *data, uint32_t len, unsigned int timeout_ms);
bool md_usb_send_config(MDUsbLink *link, uint8_t brightness, uint8_t orientation, uint8_t standby_s);
bool md_usb_send_wifi(MDUsbLink *link, const char *ssid, const char *password);
bool md_usb_send_ping(MDUsbLink *link);
bool md_usb_send_clear(MDUsbLink *link, uint16_t rgb565_color);

/* Returns: 1 = event read, 0 = timeout (no data), -1 = disconnected/error */
int md_usb_read_event(MDUsbLink *link, md_smdp_evt_t *out_evt, unsigned int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* MAC_DISPLAY_NATIVE_H */
