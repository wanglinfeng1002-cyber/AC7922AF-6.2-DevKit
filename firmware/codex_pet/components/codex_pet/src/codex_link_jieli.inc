/* 杰理平台收发适配。仅由 codex_link.c 引入，业务协议保持 ESP32 原版。 */
static void reset_rx_session(const char *reason)
{
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    tf_cancel_staging();
    workspace_tf_sync_disconnect();
    web_disconnect();
#elif defined(CONFIG_CHIPMOE_WEB_UPDATE)
    web_abort();
#endif
    codex_pet_storage_abort();
    s_turn_active = false;
    s_turn_tool_calls = 0;
    memset(&s_rx_line_state, 0, sizeof(s_rx_line_state));
    s_binary_discard_remaining = 0;
    s_pending_tx.len = 0;
    s_pending_tx_offset = 0;
    os_mutex_pend(&s_tx_mutex, 0);
    s_tx_head = s_tx_count = 0;
    os_mutex_post(&s_tx_mutex);
    s_last_rx_us = esp_timer_get_time();
    ESP_LOGI(TAG, "CDC 接收状态已复位：原因=%s，会话=%u", reason, s_rx_epoch);
}

static void send_hello(void)
{
    codex_pet_storage_status_t status;
    codex_pet_storage_get_status(&status);
    char line[TX_LINE_MAX_LEN];
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "hello");
    cJSON_AddBoolToObject(root, "gemini_project_tasks", true);
    cJSON_AddBoolToObject(root, "codex_final_replies", true);
    cJSON_AddBoolToObject(root, "codex_progress_messages", true);
    cJSON_AddNumberToObject(root, "v", CODEX_LINK_PROTOCOL_VERSION);
    cJSON_AddStringToObject(root, "fw_ver", CODEX_LINK_FW_VERSION);
    cJSON_AddNumberToObject(root, "boot_id", s_boot_id);
    cJSON_AddStringToObject(root, "name", "Codex Pet CDC");
    cJSON_AddNumberToObject(root, "avatar_proto", CODEX_AVATAR_PROTOCOL_VERSION);
    cJSON_AddStringToObject(root, "avatar", status.avatar_id);
    cJSON_AddStringToObject(root, "avatar_sha256", status.sha256);
    cJSON_AddNumberToObject(root, "avatar_size", status.active_size);
    cJSON_AddStringToObject(root, "provider",
                            codex_provider_id(codex_link_get_provider()));
    bool printed = cJSON_PrintPreallocated(root, line, sizeof(line) - 2, false);
    cJSON_Delete(root);
    if (!printed) return;
    size_t n = strlen(line);
    line[n++] = '\n';
    line[n] = '\0';
    enqueue_tx_line(line, n);
}

static void drain_cdc_rx(rx_line_state_t *st)
{
    /* cdc_read_data() 一次最多交出一个 OUT 包, 多出的字节会被驱动静默丢弃,
     * 缓冲必须不小于高速模式的最大包长。 */
    uint8_t buf[MAXP_SIZE_CDC_BULKOUT_HS > MAXP_SIZE_CDC_BULKOUT_FS
                ? MAXP_SIZE_CDC_BULKOUT_HS : MAXP_SIZE_CDC_BULKOUT_FS];
    /* 每轮有界处理，避免持续上传饿死反向协议应答；高速素材收块时放宽预算一次收完 64 KiB。 */
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    unsigned max_budget = s_tf_staging ? 256u : 64u;
#else
    unsigned max_budget = 64u;
#endif
    for (unsigned budget = 0; budget < max_budget; ++budget) {
        if (s_rx_epoch != cdc_get_session(s_usb_id)) return;
        unsigned n = cdc_read_data(s_usb_id, buf, sizeof(buf));
        if (!n) return;
        s_last_rx_us = esp_timer_get_time();
        s_rx_stats.bytes += n;
        s_rx_stats.packets++;
        if (n > s_rx_stats.max_len) s_rx_stats.max_len = n;
        if (n == sizeof(buf)) {
            s_rx_stats.full++;
        } else {
            /* 连续数据流中段出现短包说明驱动截断或拆包, 记下位置供主机比对。 */
            s_rx_stats.short_pkts++;
            s_rx_stats.recent_at[s_rx_stats.recent_next] = s_rx_stats.bytes - n;
            s_rx_stats.recent_len[s_rx_stats.recent_next] = (uint16_t)n;
            s_rx_stats.recent_next = (s_rx_stats.recent_next + 1) % RX_STATS_RECENT;
        }
        process_rx_bytes(st, buf, n);
        s_last_rx_us = esp_timer_get_time();
    }
    s_rx_stats.budget_hits++;
    os_sem_post(&s_rx_wakeup);
}

static int codex_cdc_device_event(struct sys_event *event)
{
    if (event->from != DEVICE_EVENT_FROM_CFG_TOOL || !s_started) return 0;
    struct device_event *device = (struct device_event *)event->payload;
    if (device && device->value == s_usb_id) os_sem_post(&s_rx_wakeup);
    return 0;
}

SYS_EVENT_STATIC_HANDLER_REGISTER(codex_link_event, 1) = {
    .event_type = SYS_DEVICE_EVENT,
    .prob_handler = codex_cdc_device_event,
    .post_handler = NULL,
};

#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
static void send_pending_hid_voice(void)
{
    spin_lock(&s_provider_lock);
    bool requested = s_hid_voice_pending;
    unsigned epoch = s_hid_voice_epoch, provider = s_hid_voice_provider;
    u8 press[8] = {s_hid_voice_mod, 0, s_hid_voice_key};
    s_hid_voice_pending = false;
    spin_unlock(&s_provider_lock);
    if (!requested) return;

    static const u8 release[8] = {0};
    u32 pressed = 0, released = 0;
    if (epoch == cdc_get_session(s_usb_id) && provider == s_provider_epoch) {
        pressed = hid_tx_data(s_usb_id, press, sizeof(press));
        if (pressed == sizeof(press)) {
            os_time_dly(5);
            if (epoch == cdc_get_session(s_usb_id))
                released = hid_tx_data(s_usb_id, release, sizeof(release));
            if (released != sizeof(release) && epoch == cdc_get_session(s_usb_id)) {
                os_time_dly(1);
                if (epoch == cdc_get_session(s_usb_id))
                    released = hid_tx_data(s_usb_id, release, sizeof(release));
            }
        }
    }
    spin_lock(&s_provider_lock);
    if (provider == s_provider_epoch) {
        if (pressed == sizeof(press) && released == sizeof(release))
            s_hid_voice_done = true;
        else
            s_hid_voice_failed = true;
    }
    spin_unlock(&s_provider_lock);
    ESP_LOGI(TAG, "HID 语音快捷键按下=%u，释放=%u", (unsigned)pressed, (unsigned)released);
}
#endif

static void rx_task(void *arg)
{
    (void)arg;
    for (;;) {
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        os_sem_pend(&s_rx_wakeup, (s_tf_staging || workspace_tf_sync_busy()) ? 2 : 20);
#else
        os_sem_pend(&s_rx_wakeup, 20);
#endif
#if defined(CONFIG_CODEX_HID_KEYBOARD) && CONFIG_CODEX_HID_KEYBOARD
        send_pending_hid_voice();
#endif
        unsigned session = cdc_get_session(s_usb_id);
        if (session != s_rx_epoch) {
            s_session_epoch = session;
            s_rx_epoch = session;
            s_host_online = (session & 1u) != 0;
            reset_rx_session("DTR 或 USB 连接变化");
            if (s_host_online) {
                codex_sound_play(CODEX_SOUND_CONNECT);
                send_hello();
            } else if (s_host_data_online) {
                s_host_data_online = false;
                ++s_host_online_seq;
            }
        }
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        workspace_tf_sync_poll(s_rx_epoch);
        if (s_tf_staging && esp_timer_get_time() - s_tf_last_us > 10000000LL) {
            if (s_tf_is_fw) web_disconnect();
            else workspace_tf_sync_disconnect();
            tf_cancel_staging();
            chipmoe_web_reply("ERR timeout\n", 12);
        }
#endif
        if (!s_host_online) continue;
        if ((codex_pet_storage_is_receiving() || s_binary_discard_remaining) &&
            esp_timer_get_time() - s_last_rx_us >= AVATAR_RX_TIMEOUT_US) {
            reset_rx_session("素材传输连续 30 秒无进展");
            send_avatar_reply("avatar_timeout", false, ESP_ERR_TIMEOUT);
        }
        drain_tx_queue();
        drain_cdc_rx(&s_rx_line_state);
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        workspace_tf_sync_poll(s_rx_epoch);
#endif
        drain_tx_queue();
    }
}

/* 保留入口兼容；连接状态由收发任务读取真实 DTR，不再从 UI 发送探针。 */
void codex_link_handshake_tick(void)
{
    if (s_started) os_sem_post(&s_rx_wakeup);
}
