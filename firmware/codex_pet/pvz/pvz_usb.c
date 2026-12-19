#ifdef CONFIG_PVZ
#include "system/includes.h"
#include "fs/fs.h"
#include "app_config.h"
#include "usb/device/cdc.h"
#include "crypto_toolbox/sha256.h"
#include "pvz.h"
#include "../components/codex_pet/src/chipmoe_web_update.h"
#include <stdlib.h>
#include <string.h>

extern int storage_device_ready(void);
extern const char *codex_sd_root_path(void);
extern uint32_t codex_sd0_generation(void);
extern bool codex_sd0_font_lock(uint32_t generation);
extern void codex_sd0_font_unlock(void);

static const usb_dev pvz_usb_id = 1;

enum {
    PVZ_USB_IDLE_MS = 60,
    PVZ_USB_ACTIVE_MS = 4,
    PVZ_USB_RX_MS = 1,
    /* fw_write carries up to 4096 bytes in hexadecimal plus the JSON header. */
    PVZ_USB_LINE_CAP = 2 * 4096 + 512,
    PVZ_USB_CHUNK = 32768,
    PVZ_SHA_CHUNK = 32768,
    PVZ_SHA_YIELD_BYTES = 524288,
    PVZ_USB_MAX_FILE = 12 * 1024 * 1024,
    PVZ_USB_TIMEOUT_MS = 15000
};

static const char *const k_allowed[] = {
    "bg.bin",
    "sprites.bin",
    "bgm.bin",
    "misans.ttf"
};

typedef struct {
    char line[PVZ_USB_LINE_CAP];
    size_t line_len;
    bool discard_line;

    bool rx_active;
    char target_name[32];
    char target_path[96];
    char stage_path[96];
    char sd_root[32];
    uint32_t generation;
    uint32_t expected_size;
    uint32_t received;
    uint8_t expected_sha[32];
    Sha256Context rx_sha;
    uint8_t *buf;
    size_t buf_used;
    FILE *fp;
    uint32_t last_rx_ms;
} pvz_usb_t;

static pvz_usb_t g_usb;
static uint32_t fw_generation, fw_last_rx;

static void usb_reply(const char *text)
{
    size_t len = strlen(text);
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 512u) chunk = 512u;
        u32 sent = cdc_write_data(pvz_usb_id, (u8 *)(text + off), (u32)chunk);
        if (!sent) break;
        off += sent;
    }
}

void chipmoe_web_reply(const char *line, unsigned len)
{
    if (len) usb_reply(line);
}

static void cancel_firmware(void)
{
    if (!chipmoe_web_staging()) return;
    if (!codex_sd0_font_lock(fw_generation)) {
        chipmoe_web_forget();
        return;
    }
    web_abort();
    codex_sd0_font_unlock();
}

static bool name_allowed(const char *name)
{
    for (size_t i = 0; i < sizeof(k_allowed) / sizeof(k_allowed[0]); ++i) {
        if (!strcmp(name, k_allowed[i])) return true;
    }
    return false;
}

static int hex_nib(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decode_hex(const char *hex, uint8_t *dst, size_t bytes)
{
    if (strlen(hex) != bytes * 2u) return false;
    for (size_t i = 0; i < bytes; ++i) {
        int hi = hex_nib(hex[i * 2u]);
        int lo = hex_nib(hex[i * 2u + 1u]);
        if (hi < 0 || lo < 0) return false;
        dst[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static void encode_hex(const uint8_t *src, size_t bytes, char *out)
{
    static const char dig[] = "0123456789abcdef";
    for (size_t i = 0; i < bytes; ++i) {
        out[i * 2u] = dig[src[i] >> 4];
        out[i * 2u + 1u] = dig[src[i] & 15u];
    }
    out[bytes * 2u] = '\0';
}

static void abort_upload(void)
{
    if (g_usb.fp) {
        fclose(g_usb.fp);
        g_usb.fp = NULL;
    }
    if (g_usb.stage_path[0] && codex_sd0_font_lock(g_usb.generation)) {
        FILE *stale = fopen(g_usb.stage_path, "r");
        if (stale) {
            if (fdelete(stale) != 0) fclose(stale);
        }
        if (g_usb.sd_root[0]) f_free_cache(g_usb.sd_root);
        codex_sd0_font_unlock();
    }
    free(g_usb.buf);
    g_usb.buf = NULL;
    g_usb.buf_used = 0;
    g_usb.rx_active = false;
    g_usb.received = 0;
    g_usb.expected_size = 0;
    g_usb.target_name[0] = '\0';
    g_usb.target_path[0] = '\0';
    g_usb.stage_path[0] = '\0';
}

static bool file_sha256(const char *path, uint32_t *out_size, uint8_t out_hash[32])
{
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    u32 sz = flen(fp);
    if ((int)sz < 0) {
        fclose(fp);
        return false;
    }
    size_t buf_sz = PVZ_SHA_CHUNK;
    uint8_t *tmp = (uint8_t *)malloc(buf_sz);
    if (!tmp) {
        buf_sz = 8192u;
        tmp = (uint8_t *)malloc(buf_sz);
        if (!tmp) {
            fclose(fp);
            return false;
        }
    }
    Sha256Context ctx;
    sha256Init(&ctx);
    uint32_t left = sz;
    uint32_t since_yield = 0;
    bool ok = true;
    while (left > 0) {
        size_t want = left < (uint32_t)buf_sz ? (size_t)left : buf_sz;
        int got = fread(tmp, 1, (u32)want, fp);
        if (got <= 0 || (size_t)got > want) {
            ok = false;
            break;
        }
        sha256Update(&ctx, tmp, (unsigned)got);
        left -= (uint32_t)got;
        since_yield += (uint32_t)got;
        if (since_yield >= PVZ_SHA_YIELD_BYTES) {
            since_yield = 0;
            msleep(1);
        }
    }
    fclose(fp);
    free(tmp);
    if (!ok) return false;
    sha256Final(&ctx, out_hash);
    if (out_size) *out_size = sz;
    return true;
}

#include "pvz_install.inc"

/* Runs before the first read after boot, and before reloading or updating a
 * card inserted later. Never apply a journal to a different mount. */
bool pvz_recover_assets(void)
{
    if (!codex_sd0_font_lock(codex_sd0_generation())) return false;
    const char *root = codex_sd_root_path();
    bool ok = root && !strncmp(root, "storage/sd0/", 12) && recover_install(root);
    codex_sd0_font_unlock();
    return ok;
}

static bool finalize_locked(char *err_out, size_t err_cap)
{
    if (g_usb.buf_used > 0) {
        sha256Update(&g_usb.rx_sha, g_usb.buf, (unsigned)g_usb.buf_used);
        int wr = fwrite(g_usb.buf, 1, (u32)g_usb.buf_used, g_usb.fp);
        if (wr != (int)g_usb.buf_used) {
            snprintf(err_out, err_cap, "sd_write_tail");
            return false;
        }
        g_usb.buf_used = 0;
    }
    /* JieLi VFS/FATFS rule: fclose + flush + free_cache before verify & "r" frename. */
    int rc = fclose(g_usb.fp);
    g_usb.fp = NULL;
    f_flush_wbuf(g_usb.sd_root);
    f_free_cache(g_usb.sd_root);
    if (rc != 0) {
        snprintf(err_out, err_cap, "sd_close");
        return false;
    }

    uint8_t rx_hash[32];
    sha256Final(&g_usb.rx_sha, rx_hash);
    if (memcmp(rx_hash, g_usb.expected_sha, 32) != 0) {
        snprintf(err_out, err_cap, "checksum");
        return false;
    }

    /* Confirm stage size & format header before renaming; full on-disk SD
     * readback SHA-256 runs once inside commit_install() right after rename. */
    FILE *fp = fopen(g_usb.stage_path, "r");
    if (!fp) {
        snprintf(err_out, err_cap, "verify_read");
        return false;
    }
    u32 actual_sz = flen(fp);
    if (actual_sz != g_usb.expected_size) {
        fclose(fp);
        snprintf(err_out, err_cap, "checksum");
        return false;
    }
    if (strcmp(g_usb.target_name, "misans.ttf")) {
        uint32_t n = actual_sz < PVZ_USB_CHUNK ? actual_sz : PVZ_USB_CHUNK;
        bool valid = fread(g_usb.buf, 1, n, fp) == (int)n &&
                     pvz_validate_art(g_usb.target_name, g_usb.buf, n, actual_sz);
        fclose(fp);
        if (!valid) {
            snprintf(err_out, err_cap, "format");
            return false;
        }
    } else {
        fclose(fp);
    }

    free(g_usb.buf);
    g_usb.buf = NULL;
    if (!commit_install(g_usb.sd_root, g_usb.target_path, g_usb.stage_path,
                        g_usb.target_name, actual_sz, g_usb.expected_sha)) {
        bool recovered = recover_install(g_usb.sd_root);
        snprintf(err_out, err_cap, "%s", recovered ? "install" : "recovery_pending");
        return false;
    }
    g_usb.rx_active = false;
    g_usb.stage_path[0] = '\0';
    return true;
}

static bool finalize_upload(char *err_out, size_t err_cap)
{
    if (!codex_sd0_font_lock(g_usb.generation)) {
        snprintf(err_out, err_cap, "sd_changed");
        return false;
    }
    bool ok = finalize_locked(err_out, err_cap);
    codex_sd0_font_unlock();
    return ok;
}

static void handle_firmware(const char *cmd)
{
    /* This protocol only uses flat objects. Bound recursion on the UI task. */
    if (strpbrk(cmd + 1, "{[")) { usb_reply("PVZERR json\n"); return; }
    cJSON *root = cJSON_ParseWithOpts(cmd, NULL, 1);
    const cJSON *type = root ? cJSON_GetObjectItemCaseSensitive(root, "type") : NULL;
    const char *op = cJSON_IsString(type) ? type->valuestring : NULL;
    if (!op || strncmp(op, "fw_", 3)) {
        usb_reply("PVZERR cmd\n");
    } else if (!strcmp(op, "fw_info") || chipmoe_web_installing()) {
        web_command(op, root);
    } else {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
        const char *err = NULL;
        if (g_usb.rx_active) err = "busy";
        else if (!storage_device_ready() || !codex_sd_root_path() || strcmp(codex_sd_root_path(), CONFIG_ROOT_PATH))
            err = "sd_unavailable";
        else {
            if (!chipmoe_web_staging()) fw_generation = codex_sd0_generation();
            if (codex_sd0_font_lock(fw_generation)) {
                web_command(op, root);
                codex_sd0_font_unlock();
                fw_last_rx = lv_tick_get();
            } else {
                chipmoe_web_forget();
                err = "sd_unavailable";
            }
        }
        if (err && cJSON_IsNumber(id) && id->valueint >= 1 && id->valuedouble == id->valueint) {
            chipmoe_web_send_ack(id->valueint, err);
        }
    }
    cJSON_Delete(root);
}

static void handle_cmd(const char *cmd)
{
    char resp[192];
    if (*cmd == '{') {
        handle_firmware(cmd);
        return;
    }
    if (chipmoe_web_staging() || chipmoe_web_installing()) {
        usb_reply("PVZERR busy\n");
        return;
    }
    if (!strcmp(cmd, "PVZPING")) {
        pvz_stats_t st;
        pvz_get_stats(&st);
        snprintf(resp, sizeof(resp),
                 "PVZPONG sd=%d bg=%d art=%d stage=%d sun=%d plants=%d zombies=%d killed=%d\n",
                 storage_device_ready() ? 1 : 0, (int)st.bg_ready, (int)st.art_ready,
                 st.stage, st.sun, st.plants_alive, st.zombies_alive, st.zombies_killed);
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd, "PVZABORT")) {
        abort_upload();
        usb_reply("PVZOK aborted\n");
        return;
    }
    if (!strcmp(cmd, "PVZRELOAD")) {
        abort_upload();
        bool ok = pvz_recover_assets() && pvz_reload_assets();
        pvz_stats_t st;
        pvz_get_stats(&st);
        snprintf(resp, sizeof(resp), "PVZRELOADED ok=%d bg=%d art=%d\n",
                 (int)ok, (int)st.bg_ready, (int)st.art_ready);
        usb_reply(resp);
        return;
    }
    if (!strncmp(cmd, "PVZSTAGE ", 9)) {
        int s = atoi(cmd + 9);
        pvz_set_stage(s);
        snprintf(resp, sizeof(resp), "PVZSTAGE %d\n", s);
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd, "PVZRESTART")) {
        pvz_restart_stage();
        usb_reply("PVZOK restart\n");
        return;
    }
    if (!strncmp(cmd, "PVZSTAT ", 8)) {
        const char *name = cmd + 8;
        if (!name_allowed(name)) {
            usb_reply("PVZERR name\n");
            return;
        }
        if (!storage_device_ready()) {
            snprintf(resp, sizeof(resp), "PVZSTAT %s 0 -\n", name);
            usb_reply(resp);
            return;
        }
        uint32_t gen = codex_sd0_generation();
        if (!codex_sd0_font_lock(gen)) {
            usb_reply("PVZERR sd_changed\n");
            return;
        }
        char path[96];
        const char *root = codex_sd_root_path();
        if (!root || strncmp(root, "storage/sd0/", 12) || !recover_install(root)) {
            codex_sd0_font_unlock();
            usb_reply("PVZERR recovery_pending\n");
            return;
        }
        snprintf(path, sizeof(path), "%spvz/%s", root, name);
        uint32_t sz = 0;
        uint8_t hash[32];
        if (!file_sha256(path, &sz, hash)) {
            snprintf(resp, sizeof(resp), "PVZSTAT %s 0 -\n", name);
        } else {
            char hex[65];
            encode_hex(hash, 32, hex);
            snprintf(resp, sizeof(resp), "PVZSTAT %s %u %s\n", name, (unsigned)sz, hex);
        }
        codex_sd0_font_unlock();
        usb_reply(resp);
        return;
    }
    if (!strncmp(cmd, "PVZDEL ", 7)) {
        const char *name = cmd + 7;
        if (!name_allowed(name)) {
            usb_reply("PVZERR name\n");
            return;
        }
        if (!storage_device_ready()) {
            usb_reply("PVZERR no_sd\n");
            return;
        }
        abort_upload();
        uint32_t gen = codex_sd0_generation();
        if (!codex_sd0_font_lock(gen)) {
            usb_reply("PVZERR sd_changed\n");
            return;
        }
        const char *root = codex_sd_root_path();
        if (!root || strncmp(root, "storage/sd0/", 12) || !recover_install(root)) {
            codex_sd0_font_unlock();
            usb_reply("PVZERR recovery_pending\n");
            return;
        }
        char path[96];
        snprintf(path, sizeof(path), "%spvz/%s", root, name);
        bool ok = !asset_exists(path) || remove_asset(root, path);
        codex_sd0_font_unlock();
        usb_reply(ok ? "PVZOK deleted\n" : "PVZERR delete\n");
        return;
    }
    if (!strncmp(cmd, "PVZPUT ", 7)) {
        char name[32] = {0}, sha_hex[72] = {0}, extra = 0;
        unsigned sz = 0;
        if (sscanf(cmd + 7, "%31s %u %71s %c", name, &sz, sha_hex, &extra) != 3) {
            usb_reply("PVZERR syntax\n");
            return;
        }
        if (!name_allowed(name)) {
            usb_reply("PVZERR name\n");
            return;
        }
        if (sz < 4 || sz > PVZ_USB_MAX_FILE) {
            usb_reply("PVZERR size\n");
            return;
        }
        uint8_t sha[32];
        if (!decode_hex(sha_hex, sha, 32)) {
            usb_reply("PVZERR sha\n");
            return;
        }
        if (!storage_device_ready()) {
            usb_reply("PVZERR no_sd\n");
            return;
        }
        abort_upload();
        g_usb.generation = codex_sd0_generation();
        if (!codex_sd0_font_lock(g_usb.generation)) {
            usb_reply("PVZERR sd_changed\n");
            return;
        }
        const char *root = codex_sd_root_path();
        if (!root || strncmp(root, "storage/sd0/", 12) != 0) {
            codex_sd0_font_unlock();
            usb_reply("PVZERR sd_root\n");
            return;
        }
        if (!recover_install(root)) {
            codex_sd0_font_unlock();
            usb_reply("PVZERR recovery_pending\n");
            return;
        }
        snprintf(g_usb.sd_root, sizeof(g_usb.sd_root), "%s", root);
        snprintf(g_usb.target_name, sizeof(g_usb.target_name), "%s", name);
        snprintf(g_usb.target_path, sizeof(g_usb.target_path), "%spvz/%s", root, name);
        snprintf(g_usb.stage_path, sizeof(g_usb.stage_path), "%spvz/PVZSYNC.TMP", root);

        fmk_dir(root, "/pvz", 0);
        FILE *stale = fopen(g_usb.stage_path, "r");
        if (stale) {
            if (fdelete(stale) != 0) fclose(stale);
        }
        g_usb.buf = (uint8_t *)malloc(PVZ_USB_CHUNK);
        if (!g_usb.buf) {
            codex_sd0_font_unlock();
            abort_upload();
            usb_reply("PVZERR nomem\n");
            return;
        }
        g_usb.fp = fopen(g_usb.stage_path, "w+");
        codex_sd0_font_unlock();
        if (!g_usb.fp) {
            abort_upload();
            usb_reply("PVZERR sd_open\n");
            return;
        }
        g_usb.expected_size = sz;
        g_usb.received = 0;
        g_usb.buf_used = 0;
        memcpy(g_usb.expected_sha, sha, 32);
        sha256Init(&g_usb.rx_sha);
        g_usb.rx_active = true;
        g_usb.last_rx_ms = lv_tick_get();
        snprintf(resp, sizeof(resp), "PVZREADY %u\n", (unsigned)PVZ_USB_CHUNK);
        usb_reply(resp);
        return;
    }
    usb_reply("PVZERR cmd\n");
}

static void consume_bytes(const uint8_t *data, size_t len)
{
    while (len > 0) {
        if (g_usb.rx_active) {
            if (g_usb.generation != codex_sd0_generation()) {
                abort_upload();
                usb_reply("PVZERR sd_changed\n");
                return;
            }
            uint32_t remain = g_usb.expected_size - g_usb.received;
            size_t room = (size_t)PVZ_USB_CHUNK - g_usb.buf_used;
            size_t take = len;
            if (take > (size_t)remain) take = (size_t)remain;
            if (take > room) take = room;
            memcpy(g_usb.buf + g_usb.buf_used, data, take);
            g_usb.buf_used += take;
            g_usb.received += (uint32_t)take;
            data += take;
            len -= take;
            g_usb.last_rx_ms = lv_tick_get();

            if (g_usb.received == g_usb.expected_size) {
                char err[32] = {0}, name_copy[32];
                uint32_t sz_copy = g_usb.expected_size;
                snprintf(name_copy, sizeof(name_copy), "%s", g_usb.target_name);
                if (finalize_upload(err, sizeof(err))) {
                    char msg[96];
                    snprintf(msg, sizeof(msg), "PVZDONE %s %u\n", name_copy, (unsigned)sz_copy);
                    usb_reply(msg);
                    printf("[PvZ USB] synced %s (%u B)\n", name_copy, (unsigned)sz_copy);
                } else {
                    abort_upload();
                    char msg[96];
                    snprintf(msg, sizeof(msg), "PVZERR %s\n", err[0] ? err : "finalize");
                    usb_reply(msg);
                    printf("[PvZ USB] sync failed %s: %s\n", name_copy, err);
                }
            } else if (g_usb.buf_used == PVZ_USB_CHUNK) {
                sha256Update(&g_usb.rx_sha, g_usb.buf, (unsigned)g_usb.buf_used);
                if (!codex_sd0_font_lock(g_usb.generation)) {
                    abort_upload();
                    usb_reply("PVZERR sd_changed\n");
                    return;
                }
                int wr = fwrite(g_usb.buf, 1, (u32)g_usb.buf_used, g_usb.fp);
                codex_sd0_font_unlock();
                if (wr != (int)g_usb.buf_used) {
                    abort_upload();
                    usb_reply("PVZERR sd_write\n");
                    return;
                }
                g_usb.buf_used = 0;
                char ack[48];
                snprintf(ack, sizeof(ack), "PVZACK %u\n", (unsigned)g_usb.received);
                usb_reply(ack);
            }
        } else {
            uint8_t c = *data++;
            --len;
            if (c == '\n') {
                if (g_usb.discard_line) {
                    usb_reply("PVZERR line\n");
                } else if (g_usb.line_len > 0) {
                    g_usb.line[g_usb.line_len] = '\0';
                    handle_cmd(g_usb.line);
                }
                g_usb.line_len = 0;
                g_usb.discard_line = false;
            } else if (c != '\r') {
                if (g_usb.discard_line) continue;
                if (c < 32 || c >= 127 || g_usb.line_len >= sizeof(g_usb.line) - 1u) {
                    g_usb.discard_line = true;
                } else {
                    g_usb.line[g_usb.line_len++] = (char)c;
                }
            }
        }
    }
}

static void poll_usb(lv_timer_t *timer)
{
    static unsigned prev_session = 0;
    static unsigned cur_period = PVZ_USB_IDLE_MS;
    unsigned now_session = cdc_get_session(pvz_usb_id);
    if (now_session != prev_session) {
        cancel_firmware();
        abort_upload();
        g_usb.line_len = 0;
        g_usb.discard_line = false;
        prev_session = now_session;
    }
    if (chipmoe_web_staging() && (lv_tick_elaps(fw_last_rx) > 30000u ||
        fw_generation != codex_sd0_generation())) {
        cancel_firmware();
    }
    if (now_session & 1u) {
        uint8_t pkt[512];
        unsigned max_pkts = (g_usb.rx_active || chipmoe_web_staging()) ? 128u : 16u;
        /* Binary memcpy drains the 2x512B USB double-buffer faster than the
         * host submits the next HS microframe or Win32 WriteFile IRP. Bridge
         * short inter-packet gaps mid-chunk with a bounded per-tick budget so
         * idle or stalled ports never spin. */
        unsigned gap_budget = 160u;
        for (unsigned i = 0; i < max_pkts; ++i) {
            u32 got = cdc_read_data(pvz_usb_id, pkt, sizeof(pkt));
            if (!got && g_usb.rx_active && g_usb.buf_used > 0 && gap_budget) {
                for (unsigned retry = 0; !got && retry < 16u && gap_budget; ++retry) {
                    if (cdc_get_session(pvz_usb_id) != now_session) break;
                    --gap_budget;
                    delay_us(50);
                    got = cdc_read_data(pvz_usb_id, pkt, sizeof(pkt));
                }
            }
            if (!got) break;
            bool mid_rx = g_usb.rx_active;
            consume_bytes(pkt, got);
            if (mid_rx && (!g_usb.rx_active || g_usb.buf_used == 0)) break;
        }
        if (g_usb.rx_active && lv_tick_elaps(g_usb.last_rx_ms) > PVZ_USB_TIMEOUT_MS) {
            abort_upload();
            usb_reply("PVZERR timeout\n");
        }
    }
    unsigned next_period = g_usb.rx_active ? PVZ_USB_RX_MS :
                           ((now_session & 1u) ? PVZ_USB_ACTIVE_MS : PVZ_USB_IDLE_MS);
    if (next_period != cur_period) {
        cur_period = next_period;
        lv_timer_set_period(timer, cur_period);
    }
}

bool pvz_usb_busy(void) { return g_usb.rx_active || chipmoe_web_staging() || chipmoe_web_installing(); }

void pvz_usb_start(void)
{
    memset(&g_usb, 0, sizeof(g_usb));
    lv_timer_create(poll_usb, PVZ_USB_IDLE_MS, NULL);
    printf("[PvZ USB] CDC SD sync ready on HUSB1\n");
}
#endif
