#include <assert.h>
#include "../../firmware/codex_pet/everest/setup_wifi.c"

struct attempt { int state; bool dhcp; uint32_t ip; bool wrong_target; };
static const struct attempt ok = {WIFI_STA_NETWORK_STACK_DHCP_SUCC, true, 0x12345678, false};
static struct attempt attempts[8], now;
static int (*callback)(void *, enum WIFI_EVENT);
static credentials_t saved, active;
static unsigned starts, stops, writes, reads_off, ticks;
static bool on, late_stop, store_works, cache_bypass, cache_validated;
static int store_return;
static unsigned write_delay, unreadable;
static credentials_t queued;
static unsigned ip_reads, disconnect_on_read;
static bool disconnect_on_store, fail_after_init;

void os_mutex_pend(OS_MUTEX *mutex, int unused) { (void)unused; assert(!*mutex); *mutex = 1; }
void os_mutex_post(OS_MUTEX *mutex) { assert(*mutex); *mutex = 0; }
int os_mutex_create(OS_MUTEX *mutex) { *mutex = 0; return 0; }
int os_sem_create(OS_SEM *sem, int count) { *sem = count; return 0; }
void os_sem_pend(OS_SEM *sem, int timeout) { (void)sem; (void)timeout; }
void os_sem_post(OS_SEM *sem) { ++*sem; }
void os_time_dly(int delay) { ticks += (unsigned)delay; }
u32 timer_get_ms(void) { return ticks * 10u; }
int thread_fork(const char *name, int prio, int stack, int queue, void *id, void (*fn)(void *), void *arg)
{ (void)name; (void)prio; (void)stack; (void)queue; (void)id; (void)fn; (void)arg; return 0; }
void wifi_set_connection_cache_profile(const char *ssid, const char *pw, int bypass)
{
    (void)pw;
    assert(!on);
    assert(!bypass || ssid);
    cache_bypass = !!bypass;
    cache_validated = false;
}
void wifi_set_connection_cache_validated(int valid) { cache_validated = !!valid; }
static void event(enum WIFI_EVENT value) { assert(callback); callback(NULL, value); }
int wifi_get_mode_stored_info(struct wifi_mode_info *info)
{
    if (!on) ++reads_off;
    if (unreadable) { --unreadable; return -1; }
    if (queued.ssid[0] && ticks >= write_delay) {
        saved = queued;
        queued = (credentials_t){0};
    }
    if (!saved.ssid[0]) return -1;
    info->mode = STA_MODE;
    info->ssid = saved.ssid;
    info->pwd = saved.password;
    return 0;
}
void wifi_get_mode_cur_info(struct wifi_mode_info *info)
{
    info->mode = on ? STA_MODE : NONE_MODE;
    info->ssid = now.wrong_target ? "other-target" : active.ssid;
    info->pwd = active.password;
}
void wifi_set_sta_connect_best_ssid(int flag) { assert(flag == 0); }
void wifi_set_sta_connect_timeout(int seconds) { assert(seconds == 15 || seconds == 5); }
int wifi_set_default_mode(struct wifi_store_info *info, char force, char store)
{
    assert(info->mode == STA_MODE && force == 1 && store == 0);
    strcpy(active.ssid, info->ssid[0]);
    strcpy(active.password, info->pwd[0]);
    return 0;
}
void wifi_set_event_callback(int (*fn)(void *, enum WIFI_EVENT)) { callback = fn; }
int wifi_on(void)
{
    assert(!on && starts < sizeof(attempts) / sizeof(*attempts));
    now = attempts[starts++];
    on = true;
    event(WIFI_EVENT_MODULE_INIT);
    if (fail_after_init) {
        on = false;
        event(WIFI_EVENT_MODULE_START_ERR);
        return -1;
    }
    event(WIFI_EVENT_MODULE_START);
    if (now.dhcp) event(WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC);
    return 0;
}
void wifi_off(void)
{
    assert(on);
    ++stops;
    on = false;
    if (!late_stop) event(WIFI_EVENT_MODULE_STOP);
}
int wifi_is_on(void) { return on; }
char wifi_get_rssi(void) { return (char)-63; }
int wifi_get_sta_connect_state(void) { return now.state; }
int wifi_scan_req(void) { event(WIFI_EVENT_STA_SCAN_COMPLETED); return 0; }
struct wifi_scan_ssid_info *wifi_get_scan_result(u32 *count) { *count = 0; return NULL; }
void wifi_clear_scan_result(void) { }
int wifi_store_mode_info(enum WIFI_MODE mode, char *ssid, char *pw)
{
    assert(mode == STA_MODE && on && now.ip && now.dhcp && !now.wrong_target && cache_bypass);
    assert(!placeholder(ssid) && now.state == WIFI_STA_NETWORK_STACK_DHCP_SUCC);
    ++writes;
    if (store_works && store_return >= 0) {
        credentials_t *dest = write_delay ? &queued : &saved;
        strcpy(dest->ssid, ssid);
        strcpy(dest->password, pw);
        write_delay += ticks;
    }
    if (disconnect_on_store) event(WIFI_EVENT_STA_DISCONNECT);
    return store_return;
}
void lwip_get_netif_info(int nif, struct netif_info *info)
{
    assert(nif == WIFI_NETIF);
    info->ip = now.ip;
    if (++ip_reads == disconnect_on_read) event(WIFI_EVENT_STA_DISCONNECT);
}

static const credentials_t original = {"office", "test-old-pass"};
static const credentials_t changed = {"office", "test-new-pass"};
static void reset(void)
{
    starts = stops = writes = reads_off = ticks = ip_reads = disconnect_on_read = 0;
    disconnect_on_store = fail_after_init = false;
    on = late_stop = cache_bypass = cache_validated = false;
    store_works = true;
    store_return = 0;
    write_delay = unreadable = 0;
    queued = (credentials_t){0};
    memset(attempts, 0, sizeof(attempts));
    saved = original;
    active = (credentials_t){0};
    callback = NULL;
    lock = wake = 0;
    running = true;
    current = (everest_wifi_result_t){.revision = 1};
    clear_secret(&pending, sizeof(pending));
    clear_secret(&startup_profile, sizeof(startup_profile));
    memset(target_ssid, 0, sizeof(target_ssid));
    phase = RADIO_OFF;
    purpose = JOIN_SAVED;
    saved_phase = SAVED_START;
    saved_started = offline_since = recovery_backoff = 0;
    link_id = 0;
    target_associated = false;
    init_seen = stop_seen = dhcp_seen = scan_pending = manual_radio = announce_saved = false;
    scans_finished = link_revision = online_ip = 0;
}

int main(void)
{
    reset();
    attempts[0] = ok;
    credentials_t profile = {0};
    assert(read_saved(&profile) && reads_off == 1);
    assert(start_radio(&profile, JOIN_SAVED, false));
    saved_phase = SAVED_DONE;
    update_connected();
    assert(cache_validated && everest_wifi_address() == ok.ip && !writes);
    event(WIFI_EVENT_STA_DISCONNECT);
    assert(everest_wifi_address() == 0 && !cache_validated && !current.connected[0]);
    update_connected();
    assert(everest_wifi_address() == 0);  /* Old stack state/IP alone isn't enough. */

    /* WL83 posts the write to its network task. Test both first setup and
     * a password change while reads still return the previous record. */
    for (unsigned old = 0; old < 2; ++old) {
        reset();
        if (!old) saved = (credentials_t){0};
        attempts[0] = ok;
        write_delay = 35;
        assert(everest_wifi_connect(changed.ssid, changed.password));
        worker_step();
        assert(writes == 1 && !queued.ssid[0] && current.configured);
        assert(current.state == EVEREST_WIFI_ONLINE && ticks >= write_delay);
        credentials_t vm = saved;
        reset(); /* Reboot with only the persistent record. */
        saved = vm;
        attempts[0] = ok;
        worker_step();
        worker_step();
        assert(starts == 1 && purpose == JOIN_SAVED && !writes && everest_wifi_address() == ok.ip);
        assert(!strcmp(active.ssid, changed.ssid) && !strcmp(active.password, changed.password));
    }

    reset();
    attempts[0] = ok;
    unreadable = 2;
    running = false;
    assert(!everest_wifi_start());
    worker_step();
    ticks += 300;
    worker_step();
    worker_step();
    assert(starts == 1 && !writes && everest_wifi_address() == ok.ip);

    reset();
    attempts[0] = attempts[1] = ok;
    store_return = -1;
    assert(associate(&profile) == EVEREST_WIFI_FAILURE_STORE && writes == 1);
    assert(!strcmp(active.password, original.password));

    reset();
    attempts[0] = ok;
    store_return = 97;  /* A valid positive return is not assumed to be a failure. */
    profile = changed;
    assert(associate(&profile) == EVEREST_WIFI_FAILURE_NONE);
    assert(starts == 1 && writes == 1 && !strcmp(saved.password, changed.password));

    reset();
    attempts[0] = ok;
    attempts[1].state = WIFI_STA_CONNECT_ASSOCIAT_FAIL;
    attempts[2] = ok;
    assert(start_radio(&original, JOIN_SAVED, false));
    update_connected();
    assert(associate(&profile) == EVEREST_WIFI_FAILURE_ASSOC);
    assert(starts == 3 && !writes && !strcmp(active.password, original.password));
    assert(!strcmp(saved.password, original.password));

    reset();
    attempts[0].state = WIFI_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID;
    attempts[1].state = WIFI_STA_NETWORK_STACK_DHCP_TIMEOUT;
    attempts[2] = ok;
    assert(associate(&profile) == EVEREST_WIFI_FAILURE_DHCP);
    assert(starts == 3 && stops == 2 && !writes && ticks >= 50);

    reset();
    attempts[0] = attempts[1] = ok;
    attempts[0].wrong_target = true;
    attempts[1].ip = 0;
    assert(associate(&profile) == EVEREST_WIFI_FAILURE_DHCP);
    assert(!writes && starts == 3);

    reset();
    attempts[0] = attempts[1] = ok;
    attempts[0].dhcp = attempts[1].dhcp = false;
    assert(associate(&profile) == EVEREST_WIFI_FAILURE_DHCP && !writes);

    reset();
    attempts[0] = attempts[1] = ok;
    store_works = false;
    assert(associate(&profile) == EVEREST_WIFI_FAILURE_STORE);
    assert(starts == 2 && writes == 1 && !strcmp(active.password, original.password));

    reset();
    attempts[0] = ok;
    assert(start_radio(&original, JOIN_SAVED, false));
    late_stop = true;
    assert(!start_radio(&changed, JOIN_MANUAL, true) && starts == 1);
    event(WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC); /* Stale success while stopping. */
    assert(!dhcp_seen && !everest_wifi_address());
    event(WIFI_EVENT_MODULE_STOP);
    assert(stop_radio() && !cache_bypass && !cache_validated);

    reset();
    memset(&saved, 0, sizeof(saved));
    attempts[0] = ok;  /* Even a synthetic success must not make the scan profile online. */
    scan();
    assert(current.state == EVEREST_WIFI_LIST && starts == 1 && placeholder(active.ssid));
    assert(stops == 1 && !on && phase == RADIO_OFF);
    assert(!everest_wifi_connect(scan_ssid, "") && !writes);
    update_connected();
    assert(!everest_wifi_address());
    reset();
    attempts[0].state = WIFI_STA_NETWORK_STACK_DHCP_TIMEOUT;
    attempts[1].state = WIFI_STA_CONNECT_SUCC;
    worker_step();
    assert(starts == 1 && saved_phase == SAVED_WAIT && !cache_bypass);
    worker_step();
    assert(saved_phase == SAVED_RETRY && starts == 1);
    worker_step();
    assert(starts == 2 && saved_phase == SAVED_RETRY_WAIT && cache_bypass);
    now = ok; /* DHCP arrives asynchronously after the retry has started. */
    event(WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC);
    worker_step();
    assert(saved_phase == SAVED_DONE && current.state == EVEREST_WIFI_ONLINE && cache_validated);
    assert(everest_wifi_address() == ok.ip && !writes);
    event(WIFI_EVENT_STA_DISCONNECT);
    ticks += 299;
    worker_step();
    assert(starts == 2 && current.state == EVEREST_WIFI_IDLE && !everest_wifi_address());
    attempts[2] = ok;
    ticks += 1;
    worker_step();
    worker_step();
    assert(starts == 3 && saved_phase == SAVED_DONE && current.state == EVEREST_WIFI_ONLINE && everest_wifi_address() == ok.ip);

    reset();
    attempts[0].state = WIFI_STA_CONNECT_ASSOCIAT_FAIL;
    worker_step();
    worker_step();
    worker_step();
    assert(starts == 1 && saved_phase == SAVED_DONE && !writes);

    reset();
    attempts[0].state = WIFI_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID;
    attempts[1] = ok;
    worker_step();
    worker_step();
    assert(saved_phase == SAVED_RETRY);
    assert(everest_wifi_connect(changed.ssid, changed.password));
    worker_step();
    assert(starts == 2 && writes == 1 && saved_phase == SAVED_DONE && purpose == JOIN_MANUAL);

    reset();
    attempts[0].state = WIFI_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID;
    worker_step();
    worker_step();
    assert(saved_phase == SAVED_RETRY && everest_wifi_scan());
    worker_step();
    assert(starts == 1 && !writes && saved_phase == SAVED_DONE && current.state == EVEREST_WIFI_LIST);

    reset();
    attempts[0].state = WIFI_STA_CONNECTING;
    attempts[1].state = WIFI_STA_CONNECT_SUCC;
    worker_step();
    ticks += SAVED_JOIN_MS / 10;
    worker_step();
    worker_step();
    ticks += SAVED_JOIN_MS / 10;
    worker_step();
    worker_step();
    assert(starts == 2 && saved_phase == SAVED_DONE && !writes);

    reset();
    memset(&saved, 0, sizeof(saved));
    worker_step();
    worker_step();
    assert(saved_phase == SAVED_DONE && starts == 0 && !writes);

    reset();
    attempts[0] = ok;
    attempts[1].state = WIFI_STA_CONNECT_ASSOCIAT_FAIL;
    attempts[2] = ok;
    disconnect_on_read = 2; /* Verified once, but detached during the pre-save recheck. */
    assert(everest_wifi_connect(changed.ssid, changed.password));
    worker_step();
    assert(!writes && starts == 3 && !strcmp(saved.password, original.password));
    assert(current.state == EVEREST_WIFI_CONNECT_ERROR);

    reset();
    attempts[0] = ok;
    disconnect_on_store = true;
    assert(everest_wifi_connect(changed.ssid, changed.password));
    worker_step();
    assert(writes == 1 && current.state == EVEREST_WIFI_CONNECT_ERROR);
    assert(current.failure == EVEREST_WIFI_FAILURE_LINK_LOST && !everest_wifi_address());
    reset();
    fail_after_init = true;
    assert(!start_radio(&original, JOIN_SAVED, false));
    assert(init_seen && phase == RADIO_FAILED && !on);
    fail_after_init = false;
    attempts[1] = ok;
    assert(start_radio(&original, JOIN_SAVED, false));

    reset();
    attempts[0] = attempts[1] = ok;
    worker_step();
    worker_step();
    assert(everest_wifi_address() == ok.ip && everest_wifi_scan());
    worker_step();
    assert(current.state == EVEREST_WIFI_LIST && starts == 1);
    event(WIFI_EVENT_STA_DISCONNECT);
    ticks += RECONNECT_BASE_MS / 10;
    worker_step();
    worker_step();
    assert(starts == 2 && everest_wifi_address() == ok.ip && !writes);

    /* Backoff is measured from the end of each failed join. */
    reset();
    attempts[0] = attempts[6] = ok;
    for (unsigned i = 1; i <= 5; ++i) attempts[i].state = WIFI_STA_NETWORK_STACK_DHCP_TIMEOUT;
    worker_step(); worker_step();
    uint32_t first_link = everest_wifi_link_id();
    assert(first_link && current.rssi == -63);
    event(WIFI_EVENT_STA_DISCONNECT);
    assert(!everest_wifi_link_id() && current.drops == 1);
    const unsigned waits[] = {3, 5, 10, 20, 30, 30};
    for (unsigned i = 0; i < 6; ++i) {
        ticks += waits[i] * 100 - 1;
        worker_step();
        assert(starts == i + 1);
        ++ticks;
        worker_step(); worker_step();
        assert(starts == i + 2);
    }
    assert(everest_wifi_address() == ok.ip && everest_wifi_link_id() != first_link && !writes);
    assert(current.drops == 1 && recovery_backoff == 3000);

    reset();
    attempts[0].state = WIFI_STA_CONNECT_ASSOCIAT_FAIL;
    attempts[1] = ok;
    worker_step(); worker_step();
    assert(current.last_failure == EVEREST_WIFI_FAILURE_ASSOC);
    ticks += 2999; worker_step(); assert(starts == 1);
    ++ticks; worker_step(); worker_step();
    assert(starts == 2 && !writes && everest_wifi_address() == ok.ip);

    reset();
    attempts[0] = attempts[2] = ok;
    attempts[1].state = WIFI_STA_CONNECT_ASSOCIAT_FAIL;
    worker_step(); worker_step();
    event(WIFI_EVENT_STA_DISCONNECT); ticks += 300;
    worker_step(); worker_step();
    assert(recovery_backoff == 30000);
    now = ok; event(WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC); worker_step();
    assert(recovery_backoff == 3000);
    event(WIFI_EVENT_STA_DISCONNECT); ticks += 300;
    worker_step(); worker_step();
    assert(starts == 3 && everest_wifi_address() && current.drops == 2);

    reset();
    attempts[0].state = WIFI_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID;
    attempts[1] = ok;
    worker_step(); worker_step(); assert(everest_wifi_scan()); worker_step();
    ticks += 300; worker_step(); worker_step();
    assert(starts == 2 && everest_wifi_address() && !writes);
    reset(); running = false;
    assert(everest_wifi_start() && !starts && !writes);
    reset(); running = false; memset(&saved, 0, sizeof(saved));
    assert(!everest_wifi_start() && !starts && !writes);
    puts("PASS reconnect 3/5/10/20/30/30, refusal, same IP, driver recovery, scan, boot");
    puts("Wi-Fi recovery scenarios passed");
    return 0;
}
