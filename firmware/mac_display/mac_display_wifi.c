#include "mac_display_wifi.h"
#include "mac_display_pwr_tuner.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "board.h"
#include "system/includes.h"
#include "asm/crc16.h"
#include "asm/sfc_norflash_api.h"
#include "syscfg/syscfg_id.h"
#include "wifi/wifi_connect.h"
#include "lwip.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"

/* WL83 default RF calibration table (shared with wl_rf_common.a / user_cfg.c) */
const struct wifi_calibration_param wifi_calibration_param = {
    .xosc_l = 0xb,
    .xosc_r = 0xb,
    .pa_trim_data = {1, 7, 4, 7, 11, 1, 7},
    .mcs_dgain = {
        43, 42, 42, 41,
        51, 50, 60, 51, 44, 44, 43, 38,
        50, 71, 52, 44, 44, 43, 38, 33,
    },
};

/* Derive a stable unique locally-administered MAC from NOR Flash UUID. */
int init_net_device_mac_addr(char *macaddr, char ap_mode)
{
    (void)ap_mode;
    const u8 *flash_uid = get_norflash_uuid(0);
    if (!flash_uid || !macaddr) {
        return -1;
    }
    u32 high = CRC32(flash_uid, 16);
    u16 low = CRC16(flash_uid, 16);
    u8 mac[6];
    memcpy(mac, &high, sizeof(high));
    memcpy(mac + sizeof(high), &low, sizeof(low));
    mac[0] = (mac[0] & 0xFCu) | 0x02u; /* locally administered, unicast */
    mac[5] &= 0xFEu;                   /* WL83 reserves bit 0 for P2P */
    memcpy(macaddr, mac, sizeof(mac));
    return 0;
}

#define CFG_MD_WIFI_INFO       (CFG_USER_DEFINE_BEGIN + 19u)
#define MD_WIFI_STORE_MAGIC    0x4D445746u /* "MDWF" */
#define MD_WIFI_STORE_V1       1u
#define MD_WIFI_STORE_VERSION  2u
#define MD_WIFI_IDLE_SSID      "_SCAN_ONLY_7922_"

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t crc16;
    char ssid[33];
    char password[65];
} md_wifi_store_v1_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t crc16;
    char ssid[33];
    char password[65];
    uint8_t best_pwr;
    uint8_t reserved[3];
} md_wifi_store_t;

static OS_MUTEX s_wifi_mutex;
static OS_MUTEX s_wifi_tx_mutex;
static OS_SEM   s_module_ready_sem;

static smdp_packet_cb_t           s_pkt_cb;
static mac_display_wifi_disc_cb_t s_disc_cb;
static mac_display_usb_state_fn_t s_usb_online_fn;

static volatile bool s_module_ready;
static volatile bool s_configured;
static volatile bool s_retry_vm; /* Protected by s_wifi_mutex after startup. */
static volatile bool s_connected;
static volatile bool s_reconnect_needed;
static volatile bool s_connect_requested;
static volatile bool s_scan_requested;
static volatile bool s_scanning;
static volatile bool s_connect_failed;
static volatile int  s_client_fd = -1;
static volatile u8   s_tx_pwr = 2;
static volatile bool s_save_pwr_pending;
static volatile u8   s_pending_save_pwr;
static volatile u8   s_saved_best_pwr;
static volatile u8   s_handshake_fail_cnt;
static volatile bool s_tcp_stall_flag;
static volatile u32  s_tcp_conn_ms;
static volatile u32  s_tcp_rx_bytes;
static md_pwr_tuner_t s_pwr_tuner;

static void apply_tx_pwr_hw(u8 pwr, const char *reason)
{
    if (pwr > 6u) pwr = 6u;
    s_tx_pwr = pwr;
    if (s_module_ready) {
        wifi_set_pwr(pwr);
    }
    if (reason) {
        printf("[MD_WIFI] tx_pwr=%u (%s)\n", (unsigned)pwr, reason);
    }
}

static void apply_link_tuning(bool enable)
{
    static const char zero_mac[6] = {0};
    if (enable) {
        u8 bssid[6] = {0};
        wifi_get_bssid(bssid);
        if (bssid[0] || bssid[1] || bssid[2] || bssid[3] || bssid[4] || bssid[5]) {
            wifi_set_target_mac_for_agc_recv((char *)bssid);
            wifi_rxfilter_cfg(3); /* Filter not_my_bssid while preserving router broadcasts */
            printf("[MD_WIFI] Link tuning ON bssid=%02x:%02x:%02x:%02x:%02x:%02x\n",
                   bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5]);
        }
    } else {
        wifi_set_target_mac_for_agc_recv((char *)zero_mac);
        wifi_rxfilter_cfg(0);
    }
}

void mac_display_wifi_observe_tx_stats(unsigned long total_count,
                                       unsigned long retransmit_count,
                                       unsigned long fail_count,
                                       unsigned long err_ratio)
{
    (void)retransmit_count;
    (void)fail_count;
    if (!s_module_ready || !s_connected) {
        return;
    }
    int rssi = (int)wifi_get_rssi();
    uint8_t new_pwr = s_tx_pwr;
    bool should_save = false;
    os_mutex_pend(&s_wifi_mutex, 0);
    bool changed = md_pwr_tuner_observe(&s_pwr_tuner, total_count, err_ratio,
                                        rssi, timer_get_ms(), &new_pwr, &should_save);
    os_mutex_post(&s_wifi_mutex);

    if (changed) {
        apply_tx_pwr_hw(new_pwr, "auto-tuner");
        printf("[MD_WIFI] Auto-tuner probe/lock -> pwr=%u (rssi=%d err=%lu%% total=%lu)\n",
               (unsigned)new_pwr, rssi, err_ratio, total_count);
    }
    if (should_save) {
        s_pending_save_pwr = s_tx_pwr;
        s_save_pwr_pending = true;
    }
}

static char s_ssid[33];
static char s_password[65];
static char s_ip[16] = "0.0.0.0";
static char s_serial_hex[17] = "0000000000000000";

static mac_display_wifi_ap_t s_ap_list[MD_WIFI_MAX_APS];
static unsigned s_ap_count;
static uint32_t s_scan_seq;

static smdp_parser_t s_wifi_parser;
static u8 s_wifi_rx_payload[SMDP_MAX_PAYLOAD_BYTES] __attribute__((aligned(32)));

static uint16_t store_checksum_v1(const char *ssid, const char *pwd)
{
    uint8_t buf[33 + 65];
    memcpy(buf, ssid, 33);
    memcpy(buf + 33, pwd, 65);
    return CRC16(buf, sizeof(buf));
}

static uint16_t store_checksum(const md_wifi_store_t *st)
{
    return CRC16(st->ssid, sizeof(st->ssid) + sizeof(st->password) + sizeof(st->best_pwr));
}

static bool load_credentials_from_vm(char *out_ssid, char *out_pwd, uint8_t *out_best_pwr)
{
    if (out_best_pwr) *out_best_pwr = 0;
    md_wifi_store_t st;
    memset(&st, 0, sizeof(st));
    int rd = syscfg_read(CFG_MD_WIFI_INFO, &st, sizeof(st));
    if (rd == (int)sizeof(st) &&
        st.magic == MD_WIFI_STORE_MAGIC &&
        st.version == MD_WIFI_STORE_VERSION &&
        st.crc16 == store_checksum(&st)) {
        st.ssid[sizeof(st.ssid) - 1u] = '\0';
        st.password[sizeof(st.password) - 1u] = '\0';
        if (st.ssid[0] == '\0') return false;
        memcpy(out_ssid, st.ssid, sizeof(st.ssid));
        memcpy(out_pwd, st.password, sizeof(st.password));
        if (out_best_pwr && st.best_pwr >= MD_PWR_MIN && st.best_pwr <= MD_PWR_MAX) {
            *out_best_pwr = st.best_pwr;
        }
        return true;
    }

    /* Backward-compatible v1 reader so existing saved Wi-Fi stays intact across upgrades */
    md_wifi_store_v1_t v1;
    memset(&v1, 0, sizeof(v1));
    if (syscfg_read(CFG_MD_WIFI_INFO, &v1, sizeof(v1)) == (int)sizeof(v1) &&
        v1.magic == MD_WIFI_STORE_MAGIC &&
        v1.version == MD_WIFI_STORE_V1 &&
        v1.crc16 == store_checksum_v1(v1.ssid, v1.password)) {
        v1.ssid[sizeof(v1.ssid) - 1u] = '\0';
        v1.password[sizeof(v1.password) - 1u] = '\0';
        if (v1.ssid[0] == '\0') return false;
        memcpy(out_ssid, v1.ssid, sizeof(v1.ssid));
        memcpy(out_pwd, v1.password, sizeof(v1.password));
        return true;
    }
    return false;
}

static int save_credentials_to_vm(const char *ssid, const char *pwd, uint8_t best_pwr)
{
    md_wifi_store_t st;
    memset(&st, 0, sizeof(st));
    st.magic = MD_WIFI_STORE_MAGIC;
    st.version = MD_WIFI_STORE_VERSION;
    if (ssid && ssid[0] != '\0') {
        snprintf(st.ssid, sizeof(st.ssid), "%s", ssid);
        if (pwd) {
            snprintf(st.password, sizeof(st.password), "%s", pwd);
        }
        if (best_pwr >= MD_PWR_MIN && best_pwr <= MD_PWR_MAX) {
            st.best_pwr = best_pwr;
        }
    }
    st.crc16 = store_checksum(&st);
    int w = syscfg_write(CFG_MD_WIFI_INFO, &st, sizeof(st));
    /* syscfg_write is synchronous. Confirm the exact boot record, including
     * an explicit clear and the learned power, before publishing success. */
    md_wifi_store_t check;
    bool ok = w == (int)sizeof(st) &&
              syscfg_read(CFG_MD_WIFI_INFO, &check, sizeof(check)) == (int)sizeof(check) &&
              !memcmp(&st, &check, sizeof(st));
    memset(&check, 0, sizeof(check));
    memset(&st, 0, sizeof(st));
    return ok ? 0 : -1;
}

static void init_serial_hex(void)
{
    const u8 *uid = get_norflash_uuid(0);
    if (uid) {
        snprintf(s_serial_hex, sizeof(s_serial_hex),
                 "%02X%02X%02X%02X%02X%02X%02X%02X",
                 uid[0], uid[1], uid[2], uid[3], uid[4], uid[5], uid[6], uid[7]);
    }
}

static void close_client_locked(void)
{
    if (s_client_fd >= 0) {
        int fd = s_client_fd;
        s_client_fd = -1;
        lwip_close(fd);
    }
}

static void collect_scan_results(void)
{
    u32 cnt = 0;
    struct wifi_scan_ssid_info *info = wifi_get_scan_result(&cnt);
    mac_display_wifi_ap_t tmp[MD_WIFI_MAX_APS];
    unsigned n = 0;

    if (info && cnt > 0) {
        for (u32 i = 0; i < cnt; ++i) {
            if (info[i].ssid_len == 0 || info[i].ssid[0] == '\0') {
                continue;
            }
            mac_display_wifi_ap_t item;
            memset(&item, 0, sizeof(item));
            size_t len = info[i].ssid_len;
            if (len >= sizeof(item.ssid)) {
                len = sizeof(item.ssid) - 1u;
            }
            memcpy(item.ssid, info[i].ssid, len);
            item.ssid[len] = '\0';
            item.rssi = (int8_t)info[i].rssi;
            item.channel = (uint8_t)info[i].channel_number;
            item.open = (info[i].auth_mode == WIFI_AUTH_MODE_OPEN);

            /* Deduplicate by SSID, keeping strongest signal */
            int dup = -1;
            for (unsigned j = 0; j < n; ++j) {
                if (strcmp(tmp[j].ssid, item.ssid) == 0) {
                    dup = (int)j;
                    break;
                }
            }
            if (dup >= 0) {
                if (item.rssi > tmp[dup].rssi) {
                    tmp[dup] = item;
                }
            } else if (n < MD_WIFI_MAX_APS) {
                tmp[n++] = item;
            } else {
                unsigned min_idx = 0;
                for (unsigned j = 1; j < n; ++j) {
                    if (tmp[j].rssi < tmp[min_idx].rssi) {
                        min_idx = j;
                    }
                }
                if (item.rssi > tmp[min_idx].rssi) {
                    tmp[min_idx] = item;
                }
            }
        }
        /* Sort strongest RSSI first */
        for (unsigned i = 0; i < n; ++i) {
            for (unsigned j = i + 1; j < n; ++j) {
                if (tmp[j].rssi > tmp[i].rssi) {
                    mac_display_wifi_ap_t sw = tmp[i];
                    tmp[i] = tmp[j];
                    tmp[j] = sw;
                }
            }
        }
    }
    wifi_clear_scan_result();
    free(info);

    os_mutex_pend(&s_wifi_mutex, 0);
    if (n > 0) {
        memcpy(s_ap_list, tmp, n * sizeof(mac_display_wifi_ap_t));
        s_ap_count = n;
        s_scan_requested = false;
    }
    s_scanning = false;
    s_scan_seq++;
    bool restore_tuning = s_connected;
    os_mutex_post(&s_wifi_mutex);

    if (restore_tuning) {
        apply_link_tuning(true);
    }

    printf("[MD_WIFI] Scan done: %u unique APs (raw=%u)\n", n, (unsigned)cnt);
}

static int md_wifi_event_cb(void *network_ctx, enum WIFI_EVENT event)
{
    (void)network_ctx;
    switch (event) {
    case WIFI_EVENT_MODULE_INIT: {
        struct wifi_store_info mode;
        memset(&mode, 0, sizeof(mode));
        mode.mode = STA_MODE;
        wifi_set_sta_connect_timeout(15);
        wifi_set_sta_connect_best_ssid(0);

        os_mutex_pend(&s_wifi_mutex, 0);
        if (s_configured && s_ssid[0] != '\0') {
            snprintf((char *)mode.ssid[0], sizeof(mode.ssid[0]), "%s", s_ssid);
            snprintf((char *)mode.pwd[0], sizeof(mode.pwd[0]), "%s", s_password);
            printf("[MD_WIFI] MODULE_INIT: STA auto-connect SSID='%s'\n", s_ssid);
        } else {
            snprintf((char *)mode.ssid[0], sizeof(mode.ssid[0]), "%s", MD_WIFI_IDLE_SSID);
            printf("[MD_WIFI] MODULE_INIT: idle (no Wi-Fi configured)\n");
        }
        os_mutex_post(&s_wifi_mutex);
        wifi_set_default_mode(&mode, 1, 0);
        break;
    }

    case WIFI_EVENT_MODULE_START: {
        /*
         * WL83 anti-PA-saturation rule: lock analog TX power to level 2
         * (default level 6 causes 84-95% TX retries at close range).
         */
        u32 tx_rates = 0;
        for (unsigned bit = 0; bit <= 19; ++bit) {
            tx_rates |= (1u << bit);
        }
        wifi_set_tx_rate_control_tab(tx_rates);
        s_tx_pwr = 2;
        wifi_set_pwr(2);
        s_module_ready = true;
        os_sem_post(&s_module_ready_sem);
        printf("[MD_WIFI] MODULE_START: RF ready, tx_pwr=2\n");
        break;
    }

    case WIFI_EVENT_MODULE_START_ERR:
    case WIFI_EVENT_MODULE_STOP:
        s_module_ready = false;
        s_connected = false;
        os_sem_post(&s_module_ready_sem);
        printf("[MD_WIFI] MODULE_STOP/ERR event=%d\n", (int)event);
        break;

    case WIFI_EVENT_STA_SCAN_COMPLETED:
        collect_scan_results();
        break;

    case WIFI_EVENT_STA_START: {
        /* If this SSID already has a learned optimal power in VM, start there directly;
         * otherwise alternate across 2 -> 4 -> 6 on handshake retries. */
        u8 start_pwr = s_saved_best_pwr;
        if (start_pwr < MD_PWR_MIN || start_pwr > MD_PWR_MAX) {
            static const u8 k_hs_seq[3] = { 2u, 4u, 6u };
            start_pwr = k_hs_seq[s_handshake_fail_cnt % 3u];
        }
        if (s_configured && s_tx_pwr != start_pwr) {
            apply_tx_pwr_hw(start_pwr, "sta-start");
        }
        break;
    }

    case WIFI_EVENT_STA_CONNECT_SUCC: {
        int rssi = (int)wifi_get_rssi();
        s_handshake_fail_cnt = 0;
        printf("[MD_WIFI] STA associated ch=%u rssi=%d\n",
               (unsigned)wifi_get_channel(), rssi);
        os_mutex_pend(&s_wifi_mutex, 0);
        uint8_t target_pwr = md_pwr_tuner_on_connect(&s_pwr_tuner, rssi, timer_get_ms());
        os_mutex_post(&s_wifi_mutex);
        apply_tx_pwr_hw(target_pwr, "tuner-seed");
        apply_link_tuning(true);
        break;
    }

    case WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC: {
        char ip_buf[16] = {0};
        Get_IPAddress(WIFI_NETIF, ip_buf);
        os_mutex_pend(&s_wifi_mutex, 0);
        snprintf(s_ip, sizeof(s_ip), "%s", ip_buf[0] ? ip_buf : "0.0.0.0");
        s_connected = (s_ip[0] != '\0' && strcmp(s_ip, "0.0.0.0") != 0);
        s_reconnect_needed = false;
        s_connect_failed = false;
        os_mutex_post(&s_wifi_mutex);
        printf("[MD_WIFI] DHCP OK ip=%s rssi=%d\n", s_ip, (int)wifi_get_rssi());
        break;
    }

    case WIFI_EVENT_STA_DISCONNECT:
    case WIFI_EVENT_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID:
    case WIFI_EVENT_STA_CONNECT_ASSOCIAT_FAIL:
    case WIFI_EVENT_STA_CONNECT_ASSOCIAT_TIMEOUT:
    case WIFI_EVENT_STA_NETWORK_STACK_DHCP_TIMEOUT:
        apply_link_tuning(false);
        os_mutex_pend(&s_wifi_mutex, 0);
        s_connected = false;
        snprintf(s_ip, sizeof(s_ip), "0.0.0.0");
        if (s_configured && s_ssid[0] != '\0') {
            s_reconnect_needed = true;
            if (event != WIFI_EVENT_STA_DISCONNECT) {
                s_connect_failed = true;
                s_handshake_fail_cnt++;
            }
        }
        os_mutex_post(&s_wifi_mutex);
        printf("[MD_WIFI] STA link event=%d (connected=0)\n", (int)event);
        break;

    default:
        break;
    }
    return 0;
}

static void format_beacon(char *buf, size_t cap)
{
    mac_display_wifi_status_t st;
    mac_display_wifi_get_status(&st);
    int usb_on = (s_usb_online_fn && s_usb_online_fn()) ? 1 : 0;
    snprintf(buf, cap,
             "SMDP_BEACON v1 serial=%s ip=%s port=%u w=%u h=%u rssi=%d usb=%d\n",
             s_serial_hex, st.ip, (unsigned)SMDP_WIFI_TCP_PORT,
             (unsigned)SMDP_LOGICAL_W, (unsigned)SMDP_LOGICAL_H,
             (int)st.rssi, usb_on);
}

/* The initial read precedes RF calibration. Retry from the service task so
 * neither the first frame nor an explicit scan has to wait for storage. */
static void retry_boot_credentials(void)
{
    os_mutex_pend(&s_wifi_mutex, 0);
    if (s_retry_vm && !s_scan_requested && !s_scanning) {
        s_retry_vm = false;
        uint8_t power = 0;
        if (!s_configured && !s_connect_requested &&
            load_credentials_from_vm(s_ssid, s_password, &power)) {
            s_configured = true;
            s_saved_best_pwr = power;
            md_pwr_tuner_init(&s_pwr_tuner, power);
            s_connect_requested = true;
        }
    }
    os_mutex_post(&s_wifi_mutex);
}

static void wifi_beacon_task(void *arg)
{
    (void)arg;
    int udp_fd = -1;
    u32 vm_start = timer_get_ms();
    u32 last_beacon_ms = 0;
    u32 last_reconn_ms = 0;
    u32 last_scan_try_ms = 0;
    u32 scan_start_ms = 0;
    char rx[64];
    char beacon[192];

    while (1) {
        u32 now = timer_get_ms();

        if (now - vm_start >= 3000u && s_retry_vm) retry_boot_credentials();

        /* Serialize learned-power writes with explicit replacement/clear.
         * Never save an old SSID snapshot after another request commits. */
        if (s_save_pwr_pending) {
            os_mutex_pend(&s_wifi_mutex, 0);
            if (s_save_pwr_pending && s_configured && s_connected) {
                s_save_pwr_pending = false;
                uint8_t learned = s_pending_save_pwr;
                if (s_ssid[0] && learned >= MD_PWR_MIN && learned <= MD_PWR_MAX &&
                    save_credentials_to_vm(s_ssid, s_password, learned) == 0) {
                    s_saved_best_pwr = learned;
                    printf("[MD_WIFI] Persisted optimal tx_pwr=%u\n", (unsigned)learned);
                }
            }
            os_mutex_post(&s_wifi_mutex);
        }

        /*
         * Clean wifi_off() -> wifi_on() cycle when user applies new Wi-Fi credentials.
         * Avoids reusing WL83's idle/scan OPEN WepStatus=1 state and clears any
         * default_mode=_SCAN_ONLY_7922_ fallback that would abort association.
         */
        if (s_connect_requested) {
            s_connect_requested = false;
            s_scan_requested = false;
            s_scanning = false;
            s_reconnect_needed = false;

            if (udp_fd >= 0) {
                lwip_close(udp_fd);
                udp_fd = -1;
            }
            os_mutex_pend(&s_wifi_tx_mutex, 0);
            close_client_locked();
            os_mutex_post(&s_wifi_tx_mutex);

            u8 saved_bl = board_get_backlight();
            if (saved_bl > 20u) {
                board_set_backlight(20u);
            }
            printf("[MD_WIFI] Restarting Wi-Fi radio for clean STA association...\n");
            s_module_ready = false;
            if (wifi_is_on()) {
                wifi_off();
                for (unsigned i = 0; i < 40 && wifi_is_on(); ++i) {
                    msleep(25);
                }
            }
            while (os_sem_pend(&s_module_ready_sem, 1) == 0) {
            }
            wifi_set_event_callback(md_wifi_event_cb);
            int rc = wifi_on();
            if (rc != 0) {
                printf("[MD_WIFI] wifi_on restart rc=%d\n", rc);
            }
            if (!s_module_ready) {
                os_sem_pend(&s_module_ready_sem, 250);
            }
            if (saved_bl > 20u) {
                board_set_backlight(saved_bl);
            }
            last_reconn_ms = timer_get_ms();
            continue;
        }

        /* Execute pending on-demand Wi-Fi scan request without blocking UI/touch */
        if (s_module_ready && s_scan_requested && (now - last_scan_try_ms) >= 1500u) {
            last_scan_try_ms = now;
            apply_link_tuning(false);
            int rc = wifi_scan_req();
            printf("[MD_WIFI] wifi_scan_req rc=%d\n", rc);
            if (rc == 0) {
                s_scan_requested = false;
                s_scanning = true;
                scan_start_ms = now;
            } else {
                /* Driver may already be scanning on boot; keep s_scanning true briefly */
                s_scanning = true;
                if (scan_start_ms == 0) {
                    scan_start_ms = now;
                }
            }
        }
        if (s_scanning && scan_start_ms != 0 && (now - scan_start_ms) >= 8000u) {
            s_scanning = false;
            s_scan_requested = false;
            scan_start_ms = 0;
        }

        /* Gentle reconnect if credentials exist and STA dropped */
        if (s_module_ready && s_configured && !s_connected && s_reconnect_needed && !s_scanning &&
            (now - last_reconn_ms) >= 6000u) {
            char ssid_copy[33];
            char pwd_copy[65];
            os_mutex_pend(&s_wifi_mutex, 0);
            memcpy(ssid_copy, s_ssid, sizeof(ssid_copy));
            memcpy(pwd_copy, s_password, sizeof(pwd_copy));
            s_reconnect_needed = false;
            os_mutex_post(&s_wifi_mutex);
            if (ssid_copy[0] != '\0') {
                last_reconn_ms = now;
                printf("[MD_WIFI] Reconnecting STA SSID='%s'\n", ssid_copy);
                wifi_enter_sta_mode(ssid_copy, pwd_copy);
            }
        }

        if (!s_connected) {
            if (udp_fd >= 0) {
                lwip_close(udp_fd);
                udp_fd = -1;
            }
            msleep(250);
            continue;
        }

        /*
         * Closed-loop TX power auto-tuning every 2s using WL83 MAC CQI
         * (50% RSSI + 30% TxPER + 20% RxPER) + TCP stall/early-disconnect signal.
         */
        static u32 s_last_cqi_ms = 0;
        if (s_module_ready && !s_scanning && (now - s_last_cqi_ms) >= 2000u) {
            s_last_cqi_ms = now;
            int rssi = (int)wifi_get_rssi();
            int cqi = (int)wifi_get_cqi();
            if (cqi < 0) cqi = 0;
            if (cqi > 100) cqi = 100;
            unsigned long eff_err = (unsigned long)(100 - cqi);
            bool stalled = s_tcp_stall_flag;
            s_tcp_stall_flag = false;
            if (stalled && eff_err < 60u) {
                eff_err = 60u;
            }
            uint8_t new_pwr = s_tx_pwr;
            bool should_save = false;
            os_mutex_pend(&s_wifi_mutex, 0);
            bool changed = md_pwr_tuner_observe(&s_pwr_tuner, 10u, eff_err,
                                                rssi, now, &new_pwr, &should_save);
            os_mutex_post(&s_wifi_mutex);
            if (changed) {
                printf("[MD_WIFI] Auto-tuner pwr %u -> %u (rssi=%d cqi=%d stall=%d)\n",
                       (unsigned)s_tx_pwr, (unsigned)new_pwr, rssi, cqi, stalled ? 1 : 0);
                apply_tx_pwr_hw(new_pwr, "auto-cqi");
            }
            if (should_save) {
                s_pending_save_pwr = s_tx_pwr;
                s_save_pwr_pending = true;
            }
        }

        if (udp_fd < 0) {
            udp_fd = lwip_socket(AF_INET, SOCK_DGRAM, 0);
            if (udp_fd < 0) {
                msleep(500);
                continue;
            }
            int yes = 1;
            lwip_setsockopt(udp_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
            lwip_setsockopt(udp_fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
            struct timeval tv = { .tv_sec = 0, .tv_usec = 400000 };
            lwip_setsockopt(udp_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

            struct sockaddr_in addr;
            memset(&addr, 0, sizeof(addr));
            addr.sin_family = AF_INET;
            addr.sin_port = htons(SMDP_WIFI_UDP_PORT);
            addr.sin_addr.s_addr = htonl(INADDR_ANY);
            if (lwip_bind(udp_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
                lwip_close(udp_fd);
                udp_fd = -1;
                msleep(500);
                continue;
            }
            printf("[MD_WIFI] UDP discovery listening on :%u\n", (unsigned)SMDP_WIFI_UDP_PORT);
        }

        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int n = lwip_recvfrom(udp_fd, rx, sizeof(rx) - 1u, 0,
                              (struct sockaddr *)&from, &from_len);
        if (n > 0) {
            rx[n] = '\0';
            if (strncmp(rx, "SMDP_DISCOVER", 13) == 0) {
                format_beacon(beacon, sizeof(beacon));
                lwip_sendto(udp_fd, beacon, (int)strlen(beacon), 0,
                            (struct sockaddr *)&from, from_len);
            }
        }

        now = timer_get_ms();
        if ((now - last_beacon_ms) >= 2000u) {
            last_beacon_ms = now;
            format_beacon(beacon, sizeof(beacon));
            struct sockaddr_in bcast;
            memset(&bcast, 0, sizeof(bcast));
            bcast.sin_family = AF_INET;
            bcast.sin_port = htons(SMDP_WIFI_UDP_PORT);
            bcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
            lwip_sendto(udp_fd, beacon, (int)strlen(beacon), 0,
                        (struct sockaddr *)&bcast, sizeof(bcast));
        }
    }
}

static void wifi_tcp_server_task(void *arg)
{
    (void)arg;
    static u8 rx_buf[16384] __attribute__((aligned(32)));
    int listen_fd = -1;

    smdp_parser_init(&s_wifi_parser, s_wifi_rx_payload, sizeof(s_wifi_rx_payload));

    while (1) {
        if (!s_connected) {
            bool had_client = false;
            os_mutex_pend(&s_wifi_tx_mutex, 0);
            if (s_client_fd >= 0) {
                close_client_locked();
                had_client = true;
            }
            os_mutex_post(&s_wifi_tx_mutex);
            if (had_client && s_disc_cb) {
                s_disc_cb();
            }
            if (listen_fd >= 0) {
                lwip_close(listen_fd);
                listen_fd = -1;
            }
            msleep(200);
            continue;
        }

        if (listen_fd < 0) {
            listen_fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
            if (listen_fd < 0) {
                msleep(500);
                continue;
            }
            int yes = 1;
            lwip_setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
            struct sockaddr_in addr;
            memset(&addr, 0, sizeof(addr));
            addr.sin_family = AF_INET;
            addr.sin_port = htons(SMDP_WIFI_TCP_PORT);
            addr.sin_addr.s_addr = htonl(INADDR_ANY);
            if (lwip_bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
                lwip_listen(listen_fd, 2) != 0) {
                lwip_close(listen_fd);
                listen_fd = -1;
                msleep(500);
                continue;
            }
            printf("[MD_WIFI] TCP SMDP server listening on :%u\n", (unsigned)SMDP_WIFI_TCP_PORT);
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(listen_fd, &rfds);
        int max_fd = listen_fd;
        int cur_fd = s_client_fd;
        if (cur_fd >= 0) {
            FD_SET(cur_fd, &rfds);
            if (cur_fd > max_fd) {
                max_fd = cur_fd;
            }
        }

        struct timeval tv = { .tv_sec = 0, .tv_usec = 200000 };
        int ready = lwip_select(max_fd + 1, &rfds, NULL, NULL, &tv);
        if (ready <= 0) {
            continue;
        }

        if (FD_ISSET(listen_fd, &rfds)) {
            struct sockaddr_in peer;
            socklen_t peer_len = sizeof(peer);
            int nfd = lwip_accept(listen_fd, (struct sockaddr *)&peer, &peer_len);
            if (nfd >= 0) {
                int nodelay = 1;
                lwip_setsockopt(nfd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
                struct timeval stv = { .tv_sec = 0, .tv_usec = 500000 };
                lwip_setsockopt(nfd, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof(stv));

                os_mutex_pend(&s_wifi_tx_mutex, 0);
                bool replaced = (s_client_fd >= 0);
                close_client_locked();
                s_client_fd = nfd;
                os_mutex_post(&s_wifi_tx_mutex);

                if (replaced && (timer_get_ms() - s_tcp_conn_ms) < 8000u && s_tcp_rx_bytes < 65536u) {
                    s_tcp_stall_flag = true;
                }
                s_tcp_conn_ms = timer_get_ms();
                s_tcp_rx_bytes = 0;

                smdp_parser_reset(&s_wifi_parser);
                if (replaced && s_disc_cb) {
                    s_disc_cb();
                }
                printf("[MD_WIFI] TCP client connected fd=%d\n", nfd);
                cur_fd = nfd;
            }
        }

        if (cur_fd >= 0 && cur_fd == s_client_fd && FD_ISSET(cur_fd, &rfds)) {
            int n = lwip_recv(cur_fd, rx_buf, sizeof(rx_buf), 0);
            if (n > 0) {
                s_tcp_rx_bytes += (u32)n;
                if (s_pkt_cb) {
                    smdp_parser_feed(&s_wifi_parser, rx_buf, (size_t)n,
                                     s_pkt_cb, (void *)(uintptr_t)MD_XPORT_WIFI);
                }
            } else {
                printf("[MD_WIFI] TCP client disconnected (n=%d)\n", n);
                if ((timer_get_ms() - s_tcp_conn_ms) < 8000u && s_tcp_rx_bytes < 65536u) {
                    s_tcp_stall_flag = true;
                }
                os_mutex_pend(&s_wifi_tx_mutex, 0);
                close_client_locked();
                os_mutex_post(&s_wifi_tx_mutex);
                smdp_parser_reset(&s_wifi_parser);
                if (s_disc_cb) {
                    s_disc_cb();
                }
            }
        }
    }
}

int mac_display_wifi_start(smdp_packet_cb_t pkt_cb,
                           mac_display_wifi_disc_cb_t disc_cb,
                           mac_display_usb_state_fn_t usb_online_fn)
{
    s_pkt_cb = pkt_cb;
    s_disc_cb = disc_cb;
    s_usb_online_fn = usb_online_fn;

    os_mutex_create(&s_wifi_mutex);
    os_mutex_create(&s_wifi_tx_mutex);
    os_sem_create(&s_module_ready_sem, 0);
    init_serial_hex();

    uint8_t saved_pwr = 0;
    if (load_credentials_from_vm(s_ssid, s_password, &saved_pwr)) {
        s_configured = true;
        s_saved_best_pwr = saved_pwr;
        md_pwr_tuner_init(&s_pwr_tuner, saved_pwr);
        printf("[MD_WIFI] Loaded saved Wi-Fi SSID='%s' (best_pwr=%u)\n",
               s_ssid, (unsigned)saved_pwr);
    } else {
        s_configured = false;
        s_saved_best_pwr = 0;
        md_pwr_tuner_init(&s_pwr_tuner, 0);
        s_ssid[0] = '\0';
        s_password[0] = '\0';
        printf("[MD_WIFI] No saved Wi-Fi in Flash VM\n");
    }

    s_retry_vm = !s_configured;
    wifi_set_event_callback(md_wifi_event_cb);
    int rc = wifi_on();
    if (rc != 0) {
        printf("[MD_WIFI] wifi_on returned %d\n", rc);
    }
    /* Wait for RF PA calibration (WIFI_EVENT_MODULE_START) before backlight ramp */
    if (!s_module_ready) {
        os_sem_pend(&s_module_ready_sem, 250);
    }

    /* Strict WL83 priority order:
     * RtmpMlmeTask/RtmpCmdQTask (20) > tcpip_thread/wl_rx_irq_thread (19) >
     * tasklet (16) > md_wifi_srv (15) > md_service (14) > md_wifi_bcn (13). */
    thread_fork("md_wifi_srv", 15, 6144, 0, NULL, wifi_tcp_server_task, NULL);
    thread_fork("md_wifi_bcn", 13, 3072, 0, NULL, wifi_beacon_task, NULL);
    return 0;
}

int mac_display_wifi_set_credentials(const char *ssid, const char *password)
{
    char clean_ssid[33] = {0};
    char clean_pwd[65] = {0};
    if (ssid && ssid[0] != '\0') {
        snprintf(clean_ssid, sizeof(clean_ssid), "%s", ssid);
        if (password) {
            snprintf(clean_pwd, sizeof(clean_pwd), "%s", password);
        }
    }

    /* New credentials start with fresh power auto-tuning (best_pwr = 0) */
    os_mutex_pend(&s_wifi_mutex, 0);
    s_retry_vm = false;
    if (save_credentials_to_vm(clean_ssid, clean_pwd, 0) != 0) {
        os_mutex_post(&s_wifi_mutex);
        printf("[MD_WIFI] Failed to persist Wi-Fi credentials to Flash VM\n");
        return -1;
    }

    memcpy(s_ssid, clean_ssid, sizeof(s_ssid));
    memcpy(s_password, clean_pwd, sizeof(s_password));
    s_configured = (clean_ssid[0] != '\0');
    s_connected = false;
    s_connect_failed = false;
    s_saved_best_pwr = 0;
    s_handshake_fail_cnt = 0;
    s_save_pwr_pending = false;
    md_pwr_tuner_init(&s_pwr_tuner, 0);
    snprintf(s_ip, sizeof(s_ip), "0.0.0.0");
    s_reconnect_needed = false;
    s_scan_requested = false;
    s_scanning = false;
    s_connect_requested = true;
    os_mutex_post(&s_wifi_mutex);

    printf("[MD_WIFI] Queued clean radio connect for SSID='%s'\n",
           clean_ssid[0] ? clean_ssid : "(cleared)");
    return 0;
}

bool mac_display_wifi_send_event(const smdp_evt_t *evt)
{
    if (!evt) {
        return false;
    }
    os_mutex_pend(&s_wifi_tx_mutex, 0);
    int fd = s_client_fd;
    bool ok = false;
    if (fd >= 0) {
        const u8 *p = (const u8 *)evt;
        int left = (int)sizeof(*evt);
        ok = true;
        while (left > 0) {
            int sent = lwip_send(fd, p, left, 0);
            if (sent <= 0) {
                ok = false;
                break;
            }
            p += sent;
            left -= sent;
        }
    }
    os_mutex_post(&s_wifi_tx_mutex);
    return ok;
}

void mac_display_wifi_get_status(mac_display_wifi_status_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    os_mutex_pend(&s_wifi_mutex, 0);
    out->configured = s_configured;
    out->module_ready = s_module_ready;
    out->connected = s_connected;
    out->client_active = (s_client_fd >= 0);
    out->scanning = s_scanning || s_scan_requested;
    out->connect_failed = s_connect_failed;
    out->rssi = s_connected ? (int8_t)wifi_get_rssi() : 0;
    out->tx_pwr = s_tx_pwr;
    out->cqi = s_connected ? (uint8_t)wifi_get_cqi() : 0;
    out->scan_seq = s_scan_seq;
    memcpy(out->ip, s_ip, sizeof(out->ip));
    memcpy(out->ssid, s_ssid, sizeof(out->ssid));
    os_mutex_post(&s_wifi_mutex);
}

bool mac_display_wifi_client_connected(void)
{
    return s_client_fd >= 0;
}

void mac_display_wifi_request_scan(void)
{
    s_scan_requested = true;
    s_scanning = true;
}

unsigned mac_display_wifi_get_scan_results(mac_display_wifi_ap_t *out, unsigned max_aps)
{
    if (!out || max_aps == 0) {
        return 0;
    }
    os_mutex_pend(&s_wifi_mutex, 0);
    unsigned n = s_ap_count < max_aps ? s_ap_count : max_aps;
    if (n > 0) {
        memcpy(out, s_ap_list, n * sizeof(mac_display_wifi_ap_t));
    }
    os_mutex_post(&s_wifi_mutex);
    return n;
}

void mac_display_wifi_set_tx_pwr(uint8_t pwr)
{
    if (pwr == 0xFFu) {
        os_mutex_pend(&s_wifi_mutex, 0);
        md_pwr_tuner_set_manual(&s_pwr_tuner, s_tx_pwr, false);
        os_mutex_post(&s_wifi_mutex);
        printf("[MD_WIFI] tx_pwr auto-tuner re-enabled\n");
        return;
    }
    if (pwr > 6u) {
        pwr = 6u;
    }
    os_mutex_pend(&s_wifi_mutex, 0);
    md_pwr_tuner_set_manual(&s_pwr_tuner, pwr, true);
    os_mutex_post(&s_wifi_mutex);
    apply_tx_pwr_hw(pwr, "manual");
}
