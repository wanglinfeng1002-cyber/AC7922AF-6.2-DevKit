#ifndef MAC_DISPLAY_WIFI_UI_H
#define MAC_DISPLAY_WIFI_UI_H

#include <stdbool.h>
#include <stdint.h>
#include "mac_display_wifi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MD_WIFI_UI_STANDBY = 0,
    MD_WIFI_UI_SCAN = 1,
    MD_WIFI_UI_PASSWORD = 2,
} md_wifi_ui_mode_t;

typedef enum {
    MD_WIFI_UI_ACT_NONE = 0,
    MD_WIFI_UI_ACT_SCAN = 1,
    MD_WIFI_UI_ACT_CONNECT = 2,
} md_wifi_ui_action_t;

typedef struct {
    md_wifi_ui_mode_t mode;
    uint8_t page;
    bool kb_shift;
    bool kb_sym;
    bool show_pwd;
    bool touch_down;
    int16_t touch_x;
    int16_t touch_y;
    bool dirty;
    bool selected_open;
    char selected_ssid[33];
    char password[65];
    uint8_t pwd_len;
    unsigned ap_count;
    mac_display_wifi_ap_t aps[MD_WIFI_MAX_APS];
} mac_display_wifi_ui_t;

/* Initialize UI in boot-time Wi-Fi scan popup mode. */
void mac_display_wifi_ui_init(mac_display_wifi_ui_t *ui);

/* Replace displayed AP scan list (keeps page clamped). */
void mac_display_wifi_ui_set_aps(mac_display_wifi_ui_t *ui,
                                 const mac_display_wifi_ap_t *aps,
                                 unsigned count);

/* Open the Wi-Fi scan popup programmatically (e.g., on boot or button press). */
void mac_display_wifi_ui_open_scan(mac_display_wifi_ui_t *ui);

/* Dismiss popup when host starts streaming over Wi-Fi. */
void mac_display_wifi_ui_dismiss(mac_display_wifi_ui_t *ui);

/*
 * Feed logical (0..1279, 0..451) touch state into the Wi-Fi UI.
 * Actions fire cleanly on touch release inside a valid target.
 */
md_wifi_ui_action_t mac_display_wifi_ui_touch(mac_display_wifi_ui_t *ui,
                                              uint16_t lx, uint16_t ly,
                                              bool pressed);

/* Render active standby screen or Wi-Fi scan/password modal into RGB565 fb. */
void mac_display_wifi_ui_render(const mac_display_wifi_ui_t *ui,
                                uint16_t *fb, uint8_t orientation,
                                const mac_display_wifi_status_t *wifi,
                                uint32_t tick);

#ifdef __cplusplus
}
#endif

#endif /* MAC_DISPLAY_WIFI_UI_H */
