#pragma once
#include "system/includes.h"
enum WIFI_MODE { NONE_MODE, STA_MODE };
enum WIFI_EVENT { WIFI_EVENT_MODULE_INIT, WIFI_EVENT_MODULE_START, WIFI_EVENT_MODULE_START_ERR,
    WIFI_EVENT_MODULE_STOP, WIFI_EVENT_STA_SCAN_COMPLETED, WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC,
    WIFI_EVENT_STA_STOP, WIFI_EVENT_STA_DISCONNECT };
enum { WIFI_STA_CONNECTING, WIFI_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID, WIFI_STA_CONNECT_ASSOCIAT_FAIL,
    WIFI_STA_CONNECT_ASSOCIAT_TIMEOUT, WIFI_STA_NETWORK_STACK_DHCP_TIMEOUT,
    WIFI_STA_NETWORK_STACK_DHCP_SUCC, WIFI_STA_CONNECT_SUCC };
enum _WIFI_802_11_AUTH_MODE { WIFI_AUTH_MODE_OPEN, WIFI_AUTH_MODE_WPA, WIFI_AUTH_MODE_WPA3H2E };
struct wifi_scan_ssid_info { char ssid[33]; unsigned ssid_len; int rssi; enum _WIFI_802_11_AUTH_MODE auth_mode; };
struct wifi_mode_info { enum WIFI_MODE mode; const char *ssid, *pwd; };
struct wifi_store_info { enum WIFI_MODE mode; char ssid[3][33], pwd[2][64]; };
int wifi_get_mode_stored_info(struct wifi_mode_info *);
void wifi_get_mode_cur_info(struct wifi_mode_info *);
void wifi_set_sta_connect_best_ssid(int);
void wifi_set_sta_connect_timeout(int);
int wifi_set_default_mode(struct wifi_store_info *, char, char);
void wifi_set_event_callback(int (*)(void *, enum WIFI_EVENT));
int wifi_on(void);
void wifi_off(void);
int wifi_is_on(void);
char wifi_get_rssi(void);
int wifi_get_sta_connect_state(void);
int wifi_scan_req(void);
struct wifi_scan_ssid_info *wifi_get_scan_result(u32 *);
void wifi_clear_scan_result(void);
int wifi_store_mode_info(enum WIFI_MODE, char *, char *);
