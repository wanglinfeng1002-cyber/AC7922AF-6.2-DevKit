#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { EVEREST_WIFI_MAX = 12 };

typedef enum {
    EVEREST_WIFI_IDLE, EVEREST_WIFI_SCANNING, EVEREST_WIFI_LIST, EVEREST_WIFI_SCAN_ERROR,
    EVEREST_WIFI_CONNECTING, EVEREST_WIFI_ONLINE, EVEREST_WIFI_CONNECT_ERROR
} everest_wifi_state_t;

typedef enum {
    EVEREST_WIFI_FAILURE_NONE, EVEREST_WIFI_FAILURE_RADIO, EVEREST_WIFI_FAILURE_NOT_FOUND,
    EVEREST_WIFI_FAILURE_ASSOC, EVEREST_WIFI_FAILURE_ASSOC_TIMEOUT, EVEREST_WIFI_FAILURE_DHCP,
    EVEREST_WIFI_FAILURE_STORE, EVEREST_WIFI_FAILURE_LINK_LOST
} everest_wifi_failure_t;

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secured;
} everest_wifi_network_t;

typedef struct {
    unsigned revision, count;
    uint32_t drops;
    int8_t rssi;
    bool configured;
    everest_wifi_failure_t last_failure;
    everest_wifi_state_t state;
    everest_wifi_failure_t failure;
    everest_wifi_network_t networks[EVEREST_WIFI_MAX];
    char connected[33];
} everest_wifi_result_t;

/* True when a usable saved profile exists, independent of connectivity. */
bool everest_wifi_start(void);
/* Nonzero only for a verified link. Reconnects get new IDs even with the same IP. */
uint32_t everest_wifi_link_id(void);
bool everest_wifi_scan(void);
bool everest_wifi_connect(const char *ssid, const char *password);
bool everest_wifi_result(everest_wifi_result_t *result);
/* Returns the last live DHCP IPv4; disconnect/driver-stop invalidates it immediately. */
uint32_t everest_wifi_address(void);
