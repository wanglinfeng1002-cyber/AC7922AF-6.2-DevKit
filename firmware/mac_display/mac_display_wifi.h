#ifndef MAC_DISPLAY_WIFI_H
#define MAC_DISPLAY_WIFI_H

#include <stdbool.h>
#include <stdint.h>
#include "smdp_protocol.h"
#include "smdp_parser.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MD_XPORT_NONE = 0,
    MD_XPORT_USB  = 1,
    MD_XPORT_WIFI = 2,
} md_transport_t;

typedef struct {
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    bool open;
} mac_display_wifi_ap_t;

#define MD_WIFI_MAX_APS 24u

typedef struct {
    bool configured;
    bool module_ready;
    bool connected;
    bool client_active;
    bool scanning;
    bool connect_failed;
    int8_t rssi;
    uint8_t tx_pwr;
    uint8_t cqi;
    char ip[16];
    char ssid[33];
    uint32_t scan_seq;
} mac_display_wifi_status_t;

typedef void (*mac_display_wifi_disc_cb_t)(void);
typedef bool (*mac_display_usb_state_fn_t)(void);

/*
 * Start Wi-Fi module (completes RF PA calibration before returning so caller can
 * safely ramp up LCD backlight without power-rail overlap), load saved Flash VM
 * credentials, and spawn the LAN UDP discovery + TCP SMDP server threads.
 */
int mac_display_wifi_start(smdp_packet_cb_t pkt_cb,
                           mac_display_wifi_disc_cb_t disc_cb,
                           mac_display_usb_state_fn_t usb_online_fn);

/* Save credentials to Flash VM and connect (empty ssid clears saved Wi-Fi). */
int mac_display_wifi_set_credentials(const char *ssid, const char *password);

/* Send a 16-byte SMDP event packet to the connected TCP client. */
bool mac_display_wifi_send_event(const smdp_evt_t *evt);

/* Snapshot current Wi-Fi state, IP, RSSI, and SSID. */
void mac_display_wifi_get_status(mac_display_wifi_status_t *out);

/* Return true when a wireless Mac host is currently connected on TCP 45201. */
bool mac_display_wifi_client_connected(void);

/* Request an asynchronous 2.4GHz Wi-Fi AP scan (safe to call from UI thread). */
void mac_display_wifi_request_scan(void);

/* Copy sorted/deduplicated scanned APs (returns count copied, up to max_aps). */
unsigned mac_display_wifi_get_scan_results(mac_display_wifi_ap_t *out, unsigned max_aps);

/* Set runtime analog TX power level (0..6). */
void mac_display_wifi_set_tx_pwr(uint8_t pwr);

#ifdef __cplusplus
}
#endif

#endif /* MAC_DISPLAY_WIFI_H */
