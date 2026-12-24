#include "setup_wifi.h"
#include "system/includes.h"
#include "wifi/wifi_connect.h"
#include "lwip.h"
#include <stdlib.h>
#include <string.h>

typedef struct { char ssid[33], password[64]; } credentials_t;
typedef enum { RADIO_OFF, RADIO_STARTING, RADIO_READY, RADIO_FAILED, RADIO_STOPPING } radio_phase_t;
typedef enum { JOIN_SAVED, JOIN_MANUAL, JOIN_SCAN } join_purpose_t;
typedef enum { SAVED_START, SAVED_WAIT, SAVED_RETRY, SAVED_RETRY_WAIT, SAVED_DONE } saved_phase_t;
enum { SAVED_JOIN_MS = 23000, RECONNECT_BASE_MS = 3000, RECONNECT_MAX_MS = 30000 };

/* Supplied by the Everest Wi-Fi port. */
extern void wifi_set_connection_cache_profile(const char *ssid, const char *password, int bypass_reads);
extern void wifi_set_connection_cache_validated(int validated);

static const char scan_ssid[] = "_SCAN_ONLY_7922_";
static OS_MUTEX lock;
static OS_SEM wake;
static bool running;
static everest_wifi_result_t current = {.revision = 1};
static credentials_t pending, startup_profile;
static radio_phase_t phase;
static bool init_seen, stop_seen, dhcp_seen, scan_pending, manual_radio, announce_saved;
static bool target_associated; /* Worker only. */
static join_purpose_t purpose;
static saved_phase_t saved_phase;
static uint32_t saved_started, offline_since, recovery_backoff;
static uint32_t link_id;

static uint32_t next_retry(uint32_t previous)
{
    if (!previous) return RECONNECT_BASE_MS;
    if (previous == RECONNECT_BASE_MS) return 5000;
    return previous < RECONNECT_MAX_MS / 2 ? previous * 2 : RECONNECT_MAX_MS;
}
static unsigned scans_finished, link_revision;
static uint32_t online_ip;
static char target_ssid[sizeof(startup_profile.ssid)];

static void clear_secret(void *data, size_t len)
{
    volatile unsigned char *p = data;
    while (len--) *p++ = 0;
}

static bool placeholder(const char *ssid)
{
    return !strcmp(ssid, scan_ssid) || !strcmp(ssid, "_SCAN_ONLY_7922_");
}

static bool read_saved(credentials_t *profile)
{
    struct wifi_mode_info saved = {.mode = STA_MODE};
    if (wifi_get_mode_stored_info(&saved) || saved.mode != STA_MODE ||
        !saved.ssid || !saved.ssid[0] || placeholder(saved.ssid)) return false;
    size_t ssid_len = strnlen(saved.ssid, sizeof(profile->ssid));
    size_t pwd_len = saved.pwd ? strnlen(saved.pwd, sizeof(profile->password)) : 0;
    if (ssid_len == sizeof(profile->ssid) || pwd_len == sizeof(profile->password)) return false;
    memcpy(profile->ssid, saved.ssid, ssid_len + 1);
    if (pwd_len) memcpy(profile->password, saved.pwd, pwd_len + 1);
    else profile->password[0] = '\0';
    return true;
}

static void invalidate_link_locked(void)
{
    bool had_ip = online_ip != 0;
    dhcp_seen = false;
    wifi_set_connection_cache_validated(0);
    online_ip = 0;
    ++link_revision;
    if (had_ip) {
        offline_since = timer_get_ms();
        recovery_backoff = RECONNECT_BASE_MS;
        current.rssi = 0;
        if (phase != RADIO_STOPPING) {
            ++current.drops;
            current.last_failure = EVEREST_WIFI_FAILURE_LINK_LOST;
        }
    }
    if (current.connected[0] || current.state == EVEREST_WIFI_ONLINE) {
        current.connected[0] = '\0';
        if (current.state == EVEREST_WIFI_ONLINE) current.state = EVEREST_WIFI_IDLE;
        ++current.revision;
    }
}

static void configure_station(void)
{
    struct wifi_store_info mode = {.mode = STA_MODE};
    os_mutex_pend(&lock, 0);
    if (phase != RADIO_STARTING || init_seen) {
        os_mutex_post(&lock);
        return;
    }
    init_seen = true;
    bool scan_only = placeholder(startup_profile.ssid);
    memcpy(mode.ssid[0], startup_profile.ssid, sizeof(mode.ssid[0]));
    memcpy(mode.pwd[0], startup_profile.password, sizeof(mode.pwd[0]));
    clear_secret(&startup_profile, sizeof(startup_profile));
    os_mutex_post(&lock);

    wifi_set_sta_connect_best_ssid(0);
    wifi_set_sta_connect_timeout(scan_only ? 5 : 15);
    /* Force precisely this STA profile, without fallback or a VM write. */
    int result = wifi_set_default_mode(&mode, 1, 0);
    clear_secret(&mode, sizeof(mode));
    if (result) {
        os_mutex_pend(&lock, 0);
        if (phase == RADIO_STARTING) phase = RADIO_FAILED;
        os_mutex_post(&lock);
        printf("[DeskWiFi] station configuration rejected: rc=%d\n", result);
    }
}

static int wifi_event(void *context, enum WIFI_EVENT event)
{
    (void)context;
    if (event == WIFI_EVENT_MODULE_INIT) {
        configure_station();
        return 0;
    }
    os_mutex_pend(&lock, 0);
    if (event == WIFI_EVENT_MODULE_STOP) {
        stop_seen = true;
        scan_pending = false;
        if (phase != RADIO_STOPPING) phase = RADIO_FAILED;
        invalidate_link_locked();
    } else if (phase == RADIO_STARTING || phase == RADIO_READY) {
        switch (event) {
        case WIFI_EVENT_MODULE_START:
            if (init_seen) phase = RADIO_READY;
            break;
        case WIFI_EVENT_MODULE_START_ERR:
            phase = RADIO_FAILED;
            invalidate_link_locked();
            break;
        case WIFI_EVENT_STA_SCAN_COMPLETED:
            ++scans_finished;
            scan_pending = false;
            break;
        case WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC:
            if (init_seen) dhcp_seen = true;
            break;
        case WIFI_EVENT_STA_STOP:
        case WIFI_EVENT_STA_DISCONNECT:
            invalidate_link_locked();
            break;
        default: break;
        }
    }
    os_mutex_post(&lock);
    return 0;
}

static radio_phase_t radio_phase(void)
{
    os_mutex_pend(&lock, 0);
    radio_phase_t result = phase;
    os_mutex_post(&lock);
    return result;
}

/* Only the worker controls the radio. Do not accept a new generation until
 * both the old driver stop event and wifi_is_on() confirm teardown. */
static bool stop_radio(void)
{
    bool was_on = wifi_is_on();
    os_mutex_pend(&lock, 0);
    if (phase == RADIO_OFF || phase == RADIO_FAILED) stop_seen = !was_on;
    phase = RADIO_STOPPING;
    invalidate_link_locked();
    os_mutex_post(&lock);

    if (wifi_is_on()) wifi_off();
    for (unsigned i = 0; i <= 50; ++i) {
        bool off = !wifi_is_on();
        os_mutex_pend(&lock, 0);
        bool stopped = stop_seen && off;
        if (stopped) {
            phase = RADIO_OFF;
            scan_pending = false;
        }
        os_mutex_post(&lock);
        if (stopped) {
            wifi_set_connection_cache_profile(NULL, NULL, 0);
            return true;
        }
        if (i < 50) os_time_dly(10);
    }
    return false;
}

static bool start_radio(const credentials_t *profile, join_purpose_t use, bool uncached)
{
    /* A fresh MODULE_INIT also avoids reusing the WL83 scan profile's auth state. */
    if (!stop_radio()) return false;
    wifi_set_connection_cache_profile(profile->ssid, profile->password, uncached);
    purpose = use;
    target_associated = false;
    if (use != JOIN_SCAN) printf("[DeskWiFi] radio start (%s)%s\n", use == JOIN_SAVED ? "saved" : "manual",
                                use == JOIN_SAVED && uncached ? " without cache" : "");
    os_mutex_pend(&lock, 0);
    manual_radio = use == JOIN_MANUAL;
    announce_saved = use == JOIN_SAVED;
    startup_profile = *profile;
    memcpy(target_ssid, profile->ssid, sizeof(target_ssid));
    init_seen = stop_seen = false;
    phase = RADIO_STARTING;
    os_mutex_post(&lock);
    wifi_set_event_callback(wifi_event);
    int result = wifi_on();
    if (result == 0) {
        for (unsigned i = 0; i < 80 && radio_phase() == RADIO_STARTING; ++i) os_time_dly(10);
    }
    bool off = !wifi_is_on();
    os_mutex_pend(&lock, 0);
    clear_secret(&startup_profile, sizeof(startup_profile));
    /* A synchronous rejection before MODULE_INIT never created a radio cycle. */
    if (result && !init_seen && off) stop_seen = true;
    bool ready = result == 0 && phase == RADIO_READY;
    if (!ready) phase = RADIO_FAILED;
    os_mutex_post(&lock);
    return ready;
}

static void publish(everest_wifi_state_t state, const everest_wifi_network_t *list, unsigned count)
{
    os_mutex_pend(&lock, 0);
    if (list) {
        current.count = count;
        memcpy(current.networks, list, count * sizeof(*list));
    }
    current.state = state;
    current.failure = EVEREST_WIFI_FAILURE_NONE;
    ++current.revision;
    os_mutex_post(&lock);
}

static bool supported(enum _WIFI_802_11_AUTH_MODE auth)
{
    return auth == WIFI_AUTH_MODE_OPEN ||
           (auth >= WIFI_AUTH_MODE_WPA && auth <= WIFI_AUTH_MODE_WPA3H2E);
}

static unsigned get_networks(everest_wifi_network_t list[EVEREST_WIFI_MAX])
{
    u32 found = 0;
    struct wifi_scan_ssid_info *results = wifi_get_scan_result(&found);
    unsigned count = 0;
    for (u32 i = 0; results && i < found; ++i) {
        const struct wifi_scan_ssid_info *ap = &results[i];
        size_t length = ap->ssid_len;
        if (!length || length >= sizeof(list[0].ssid) || memchr(ap->ssid, 0, length) ||
            !supported(ap->auth_mode)) continue;
        everest_wifi_network_t network = {.rssi = (int8_t)ap->rssi,
                                      .secured = ap->auth_mode != WIFI_AUTH_MODE_OPEN};
        memcpy(network.ssid, ap->ssid, length);
        unsigned pos = 0;
        while (pos < count && strcmp(list[pos].ssid, network.ssid)) ++pos;
        if (pos < count) {
            if (list[pos].rssi >= network.rssi) continue;
            memmove(list + pos, list + pos + 1, (--count - pos) * sizeof(*list));
        }
        pos = 0;
        while (pos < count && list[pos].rssi >= network.rssi) ++pos;
        if (pos >= EVEREST_WIFI_MAX) continue;
        if (count < EVEREST_WIFI_MAX) ++count;
        memmove(list + pos + 1, list + pos, (count - pos - 1) * sizeof(*list));
        list[pos] = network;
    }
    wifi_clear_scan_result();
    free(results);
    return count;
}

static bool active_target(void)
{
    struct wifi_mode_info active = {.mode = NONE_MODE};
    wifi_get_mode_cur_info(&active);
    return active.mode == STA_MODE && active.ssid && !strcmp(active.ssid, target_ssid);
}

/* Worker only: callbacks carry no attempt ID. A clean driver cycle, a fresh
 * DHCP event, live DHCP state, the exact STA target and a nonzero IP must agree. */
static uint32_t live_address(unsigned *revision)
{
    os_mutex_pend(&lock, 0);
    bool dhcp = phase == RADIO_READY && dhcp_seen;
    *revision = link_revision;
    os_mutex_post(&lock);
    if (!dhcp || placeholder(target_ssid) || !wifi_is_on() ||
        wifi_get_sta_connect_state() != WIFI_STA_NETWORK_STACK_DHCP_SUCC || !active_target()) return 0;
    struct netif_info net = {0};
    lwip_get_netif_info(WIFI_NETIF, &net);
    return net.ip;
}

static void update_connected(void)
{
    unsigned revision;
    uint32_t ip = live_address(&revision);
    int8_t rssi = ip ? (int8_t)wifi_get_rssi() : 0;
    bool announce = false;
    os_mutex_pend(&lock, 0);
    if (revision == link_revision) {
        if (!manual_radio) {
            wifi_set_connection_cache_validated(ip != 0);
            if (ip && announce_saved) {
                announce_saved = false;
                announce = true;
            }
        }
        if (ip && ip != online_ip) {
            if (++link_id == 0) ++link_id;
            recovery_backoff = RECONNECT_BASE_MS;
        } else if (!ip && online_ip) {
            /* Some drivers lose a lease before delivering a disconnect event. */
            offline_since = timer_get_ms();
            recovery_backoff = RECONNECT_BASE_MS;
            ++current.drops;
            current.last_failure = EVEREST_WIFI_FAILURE_LINK_LOST;
        }
        if (current.rssi != rssi) {
            current.rssi = rssi;
            ++current.revision;
        }
        online_ip = ip;
        const char *ssid = ip ? target_ssid : "";
        if (strcmp(current.connected, ssid)) {
            strcpy(current.connected, ssid);
            ++current.revision;
        }
        if (ip && current.state == EVEREST_WIFI_IDLE) {
            current.state = EVEREST_WIFI_ONLINE;
            ++current.revision;
        } else if (!ip && current.state == EVEREST_WIFI_ONLINE) {
            current.state = EVEREST_WIFI_IDLE;
            ++current.revision;
        }
    }
    os_mutex_post(&lock);
    if (announce) printf("[DeskWiFi] DHCP ready (saved)\n");
}

static bool scan_on_radio(void)
{
    if (radio_phase() != RADIO_READY) return false;
    os_mutex_pend(&lock, 0);
    unsigned before = scans_finished;
    bool awaiting = scan_pending;
    os_mutex_post(&lock);
    /* A previous accepted scan may still be in flight. Wait for its result
     * rather than issuing a second scan or clearing data it is producing. */
    for (unsigned i = 0; i <= 160; ++i) {
        os_mutex_pend(&lock, 0);
        bool complete = scans_finished != before;
        bool ready = phase == RADIO_READY;
        os_mutex_post(&lock);
        if (!ready) return false;
        if (complete) return true;
        if (!awaiting && wifi_scan_req() == 0) {
            awaiting = true;
            os_mutex_pend(&lock, 0);
            scan_pending = (scans_finished == before);
            os_mutex_post(&lock);
        }
        if (i < 160) os_time_dly(10);
    }
    return false;
}

static void scan(void)
{
    everest_wifi_network_t networks[EVEREST_WIFI_MAX];
    bool scanned = scan_on_radio();
    bool used_scan_profile = false;
    unsigned revision;
    if (!scanned && !live_address(&revision)) {
        /* A stale/busy offline STA must not prevent discovery. Never restart
         * a usable online link solely because a scan timed out. */
        const credentials_t scan_profile = {.ssid = "_SCAN_ONLY_7922_"};
        used_scan_profile = start_radio(&scan_profile, JOIN_SCAN, true);
        if (used_scan_profile) scanned = scan_on_radio();
        if (!scanned) stop_radio();
    }
    if (scanned) {
        unsigned count = get_networks(networks);
        if (used_scan_profile) stop_radio();
        printf("[DeskWiFi] scan complete: %u networks\n", count);
        publish(EVEREST_WIFI_LIST, networks, count);
    } else {
        printf("[DeskWiFi] scan failed or timed out\n");
        publish(EVEREST_WIFI_SCAN_ERROR, networks, 0);
    }
}

/* A terminal error is reported only for this live driver cycle and target. */
static everest_wifi_failure_t target_failure(void)
{
    if (radio_phase() != RADIO_READY || !wifi_is_on()) return EVEREST_WIFI_FAILURE_RADIO;
    if (!active_target()) return EVEREST_WIFI_FAILURE_NONE;
    int state = wifi_get_sta_connect_state();
    switch (state) {
    case WIFI_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID: return EVEREST_WIFI_FAILURE_NOT_FOUND;
    case WIFI_STA_CONNECT_ASSOCIAT_FAIL: return EVEREST_WIFI_FAILURE_ASSOC;
    case WIFI_STA_CONNECT_ASSOCIAT_TIMEOUT: return EVEREST_WIFI_FAILURE_ASSOC_TIMEOUT;
    case WIFI_STA_NETWORK_STACK_DHCP_TIMEOUT:
    case WIFI_STA_NETWORK_STACK_DHCP_SUCC:
    case WIFI_STA_CONNECT_SUCC:
        if (!target_associated) {
            target_associated = true;
            printf("[DeskWiFi] associated (%s)\n", purpose == JOIN_SAVED ? "saved" : "manual");
        }
        if (state == WIFI_STA_NETWORK_STACK_DHCP_TIMEOUT) return EVEREST_WIFI_FAILURE_DHCP;
        break;
    default: break;
    }
    return EVEREST_WIFI_FAILURE_NONE;
}

static bool verified_link(unsigned *revision)
{
    if (!live_address(revision)) return false;
    os_mutex_pend(&lock, 0);
    bool valid = *revision == link_revision;
    os_mutex_post(&lock);
    return valid;
}

static everest_wifi_failure_t join_timeout(void)
{
    return target_associated ? EVEREST_WIFI_FAILURE_DHCP : EVEREST_WIFI_FAILURE_ASSOC_TIMEOUT;
}

static everest_wifi_failure_t wait_for_target(unsigned *revision)
{
    for (unsigned i = 0; i <= 230; ++i) {
        everest_wifi_failure_t failure = target_failure();
        if (failure) return failure;
        if (verified_link(revision)) return EVEREST_WIFI_FAILURE_NONE;
        if (i < 230) os_time_dly(10);
    }
    return join_timeout();
}

static bool save_profile(credentials_t *profile)
{
    /* WL83 queues the write to the network task. A successful enqueue
     * is not a commit. Yield without holding the state lock, then check
     * the same record used for cold boot. Never enqueue a duplicate. */
    int rc = wifi_store_mode_info(STA_MODE, profile->ssid, profile->password);
    credentials_t saved = {0};
    bool confirmed = false;
    uint32_t start = timer_get_ms();
    if (rc >= 0) {
        do {
            if (read_saved(&saved) && !strcmp(profile->ssid, saved.ssid) &&
                !strcmp(profile->password, saved.password)) {
                confirmed = true;
                break;
            }
            if (timer_get_ms() - start >= 2000u) break;
            os_time_dly(5);
        } while (true);
    }
    printf("[DeskWiFi] profile write rc=%d verified=%u wait=%u ms\n", rc, (unsigned)confirmed,
           (unsigned)(timer_get_ms() - start));
    clear_secret(&saved, sizeof(saved));
    return confirmed;
}

static everest_wifi_failure_t associate(credentials_t *profile)
{
    credentials_t backup = {0};
    bool has_backup = read_saved(&backup);
    everest_wifi_failure_t reason;
    for (unsigned attempt = 0; ; ++attempt) {
        /* Even an already-online SSID may have a newly entered password. */
        unsigned joined, current_link;
        reason = start_radio(profile, JOIN_MANUAL, true) ? wait_for_target(&joined) : EVEREST_WIFI_FAILURE_RADIO;
        if (reason == EVEREST_WIFI_FAILURE_NONE) {
            /* Recheck before the SDK's VM call; it offers no atomic link/save API. */
            if (!verified_link(&current_link) || current_link != joined) {
                reason = EVEREST_WIFI_FAILURE_LINK_LOST;
            } else if (save_profile(profile)) {
                os_mutex_pend(&lock, 0);
                manual_radio = false;
                current.configured = true;
                recovery_backoff = RECONNECT_BASE_MS;
                os_mutex_post(&lock);
                break;
            } else {
                reason = EVEREST_WIFI_FAILURE_STORE;
            }
        }
        /* Do not retry router rejection (likely credentials/security) or VM errors. */
        if (attempt == 1 || reason == EVEREST_WIFI_FAILURE_ASSOC || reason == EVEREST_WIFI_FAILURE_STORE) break;
        printf("[DeskWiFi] retrying transient connection failure: %u\n", (unsigned)reason);
        os_time_dly(50);
    }
    if (reason != EVEREST_WIFI_FAILURE_NONE && stop_radio()) {
        /* Reconnect only the pre-attempt VM profile, never the failed request. */
        if (has_backup && !start_radio(&backup, JOIN_SAVED, false)) stop_radio();
    }
    if (reason != EVEREST_WIFI_FAILURE_NONE) {
        os_mutex_pend(&lock, 0);
        manual_radio = false;
        current.configured = has_backup;
        offline_since = timer_get_ms();
        recovery_backoff = has_backup ? RECONNECT_BASE_MS : 0;
        os_mutex_post(&lock);
    }
    clear_secret(&backup, sizeof(backup));
    return reason;
}

uint32_t everest_wifi_address(void)
{
    if (!running) return 0;
    os_mutex_pend(&lock, 0);
    uint32_t ip = online_ip;
    os_mutex_post(&lock);
    return ip;
}

uint32_t everest_wifi_link_id(void)
{
    if (!running) return 0;
    os_mutex_pend(&lock, 0);
    uint32_t id = online_ip ? link_id : 0;
    os_mutex_post(&lock);
    return id;
}

static const char *failure_stage(everest_wifi_failure_t failure)
{
    switch (failure) {
    case EVEREST_WIFI_FAILURE_RADIO: return "radio";
    case EVEREST_WIFI_FAILURE_NOT_FOUND: return "not-found";
    case EVEREST_WIFI_FAILURE_ASSOC: return "router-rejected";
    case EVEREST_WIFI_FAILURE_ASSOC_TIMEOUT: return "association-timeout";
    case EVEREST_WIFI_FAILURE_DHCP: return "dhcp-timeout";
    case EVEREST_WIFI_FAILURE_STORE: return "store";
    case EVEREST_WIFI_FAILURE_LINK_LOST: return "link-lost";
    default: return "unknown";
    }
}

static void finish_saved_attempt(saved_phase_t active, everest_wifi_failure_t failure)
{
    if (failure) printf("[DeskWiFi] failure (saved): %s\n", failure_stage(failure));
    os_mutex_pend(&lock, 0);
    if (saved_phase == active) {
        if (failure == EVEREST_WIFI_FAILURE_NONE) {
            recovery_backoff = RECONNECT_BASE_MS;
            saved_phase = SAVED_DONE;
        } else {
            current.last_failure = failure;
            ++current.revision;
            if (active == SAVED_WAIT && failure != EVEREST_WIFI_FAILURE_ASSOC) {
                saved_phase = SAVED_RETRY; /* one immediate uncached cold-boot retry */
            } else {
                offline_since = timer_get_ms();
                /* A refusal can be temporary. Never loop rapidly on rejected credentials. */
                recovery_backoff = failure == EVEREST_WIFI_FAILURE_ASSOC ?
                    RECONNECT_MAX_MS : next_retry(recovery_backoff);
                saved_phase = SAVED_DONE;
            }
        }
    }
    os_mutex_post(&lock);
}

/* Observe the join once per worker wake, so explicit input needn't wait for DHCP. */
static void saved_step(void)
{
    os_mutex_pend(&lock, 0);
    saved_phase_t state = saved_phase;
    if (state == SAVED_DONE && !online_ip && !manual_radio &&
        current.state != EVEREST_WIFI_SCANNING && current.state != EVEREST_WIFI_CONNECTING && recovery_backoff &&
        (uint32_t)(timer_get_ms() - offline_since) >= recovery_backoff) {
        state = saved_phase = SAVED_RETRY;
    }
    os_mutex_post(&lock);
    if (state == SAVED_DONE) return;

    unsigned revision;
    if (state != SAVED_START && verified_link(&revision)) {
        target_failure(); /* Also report association if DHCP arrived between worker ticks. */
        finish_saved_attempt(state, EVEREST_WIFI_FAILURE_NONE);
        return;
    }
    if (state == SAVED_WAIT || state == SAVED_RETRY_WAIT) {
        everest_wifi_failure_t failure = target_failure();
        if (!failure && (uint32_t)(timer_get_ms() - saved_started) >= SAVED_JOIN_MS) failure = join_timeout();
        if (failure) finish_saved_attempt(state, failure);
        return;
    }

    credentials_t profile = {0};
    bool have_profile = read_saved(&profile);
    bool retry = state == SAVED_RETRY;
    bool linked = retry && verified_link(&revision);
    saved_phase_t active = retry ? SAVED_RETRY_WAIT : SAVED_WAIT;
    os_mutex_pend(&lock, 0);
    /* Explicit scan/connect cancels recovery even if it arrived during the read. */
    bool eligible = saved_phase == state;
    if (eligible) {
        /* Retry one missed boot read even on a factory-fresh unit. A
         * previously confirmed profile warrants continued backoff. */
        if (!have_profile) {
            offline_since = timer_get_ms();
            recovery_backoff = current.configured ? next_retry(recovery_backoff) :
                               state == SAVED_START ? RECONNECT_BASE_MS : 0;
        } else {
            current.configured = true;
        }
        saved_phase = have_profile && !linked ? active : SAVED_DONE;
    }
    os_mutex_post(&lock);
    if (eligible && !have_profile) printf("[DeskWiFi] saved profile absent or unusable\n");
    if (eligible && have_profile && !linked) {
        if (start_radio(&profile, JOIN_SAVED, retry)) saved_started = timer_get_ms();
        else finish_saved_attempt(active, EVEREST_WIFI_FAILURE_RADIO);
    }
    clear_secret(&profile, sizeof(profile));
}

static void worker_step(void)
{
    os_mutex_pend(&lock, 0);
    everest_wifi_state_t state = current.state;
    credentials_t profile = pending;
    clear_secret(&pending, sizeof(pending));
    os_mutex_post(&lock);
    if (state == EVEREST_WIFI_SCANNING) scan();
    if (state == EVEREST_WIFI_CONNECTING) {
        everest_wifi_failure_t failure = associate(&profile);
        update_connected();
        os_mutex_pend(&lock, 0);
        if (!failure && !online_ip) failure = EVEREST_WIFI_FAILURE_LINK_LOST;
        current.state = failure ? EVEREST_WIFI_CONNECT_ERROR : EVEREST_WIFI_ONLINE;
        current.failure = failure;
        if (failure) current.last_failure = failure;
        ++current.revision;
        os_mutex_post(&lock);
        if (failure) {
            printf("[DeskWiFi] failure (manual): %s\n", failure_stage(failure));
        } else {
            printf("[DeskWiFi] DHCP ready (manual)\n");
        }
    }
    clear_secret(&profile, sizeof(profile));
    /* Reap a delayed stop when its event finally arrives. */
    os_mutex_pend(&lock, 0);
    bool tick_pending = phase == RADIO_STOPPING && stop_seen;
    os_mutex_post(&lock);
    if (tick_pending) stop_radio();
    saved_step();
    update_connected();
}

static void worker(void *unused)
{
    (void)unused;
    for (;;) {
        worker_step();
        os_sem_pend(&wake, 100);
    }
}

bool everest_wifi_start(void)
{
    if (running) {
        os_mutex_pend(&lock, 0);
        bool configured = current.configured;
        os_mutex_post(&lock);
        return configured;
    }
    /* Check local storage before the first frame. Never wait for radio/DHCP here. */
    credentials_t profile = {0};
    bool configured = read_saved(&profile);
    clear_secret(&profile, sizeof(profile));
    current.configured = configured;
    if (!os_mutex_create(&lock) && !os_sem_create(&wake, 0))
        running = thread_fork("everest_wifi", 13, 4096, 0, NULL, worker, NULL) == OS_NO_ERR;
    return configured;
}

static bool request(everest_wifi_state_t state, const char *ssid, const char *password)
{
    if (!running) return false;
    os_mutex_pend(&lock, 0);
    bool idle = current.state != EVEREST_WIFI_SCANNING && current.state != EVEREST_WIFI_CONNECTING;
    if (idle) {
        /* A scan can preempt the first join before it has armed a retry. */
        if (!ssid && saved_phase != SAVED_DONE && !recovery_backoff) {
            recovery_backoff = RECONNECT_BASE_MS;
            offline_since = timer_get_ms();
        }
        saved_phase = SAVED_DONE;
        if (ssid) {
            recovery_backoff = 0;
            strcpy(pending.ssid, ssid);
            strcpy(pending.password, password);
        }
        current.state = state;
        current.failure = EVEREST_WIFI_FAILURE_NONE;
        ++current.revision;
    }
    os_mutex_post(&lock);
    if (idle) os_sem_post(&wake);
    return idle;
}

bool everest_wifi_scan(void)
{
    return request(EVEREST_WIFI_SCANNING, NULL, NULL);
}

bool everest_wifi_connect(const char *ssid, const char *password)
{
    return ssid && password && ssid[0] && !placeholder(ssid) &&
        strnlen(ssid, sizeof(pending.ssid)) < sizeof(pending.ssid) &&
        strnlen(password, sizeof(pending.password)) < sizeof(pending.password) &&
        request(EVEREST_WIFI_CONNECTING, ssid, password);
}

bool everest_wifi_result(everest_wifi_result_t *result)
{
    if (!running) return false;
    os_mutex_pend(&lock, 0);
    bool changed = result->revision != current.revision;
    if (changed) *result = current;
    os_mutex_post(&lock);
    return changed;
}
