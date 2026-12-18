#ifdef CONFIG_AQUARIUM
#include "system/includes.h"
#include "fs/fs.h"
#include "app_config.h"
#include "usb/device/cdc.h"
#include "usb/otg.h"
#include "crypto_toolbox/sha256.h"
#include "aquarium.h"
#include "aquarium_dave.h"
#include "../components/codex_pet/src/chipmoe_web_update.h"
#include <string.h>
#include <stdlib.h>

extern int storage_device_ready(void);
extern const char *codex_sd_root_path(void);
extern uint32_t codex_sd0_generation(void);
extern bool codex_sd0_font_lock(uint32_t generation);
extern void codex_sd0_font_unlock(void);

static const usb_dev aq_usb_id = 1;

enum {
    AQ_USB_IDLE_MS = 80,
    AQ_USB_ACTIVE_MS = 4,
    /* fw_write carries up to 4096 bytes in hexadecimal plus the JSON header. */
    AQ_USB_LINE_CAP = 2 * 4096 + 512,
    AQ_USB_CHUNK = 32768,
    AQ_USB_MAX_FILE = 4 * 1024 * 1024,
    AQ_USB_TIMEOUT_MS = 12000
};

static const char *const k_allowed_names[] = {
    "day.565",
    "fish25d.bin",
    "species.bin",
    "benthic.bin",
    "shark.bin",
    "fish.bin",
    "dave.bin",
    "mermaid.bin",
    "dance.bin",
    "misans.ttf",
};

typedef struct {
    char line[AQ_USB_LINE_CAP];
    size_t line_len;
    bool discard_line;

    bool rx_active;
    char target_name[24];
    char target_path[96];
    char stage_path[96];
    char sd_root[32];
    uint32_t generation;
    uint32_t expected_size;
    uint32_t received;
    uint8_t expected_sha[32];
    uint8_t *buf;
    size_t buf_used;
    FILE *fp;
    uint32_t last_rx_ms;
} aq_usb_t;

static aq_usb_t g_usb;
static uint32_t fw_generation, fw_last_rx;

static void usb_reply(const char *text)
{
    size_t len = strlen(text);
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 512) chunk = 512;
        u32 sent = cdc_write_data(aq_usb_id, (u8 *)(text + off), (u32)chunk);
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

static bool name_allowed(const char *name, bool retired)
{
    /* Active scenes have left, right and solo variants. Retired pairs have no solo. */
    if (!strncmp(name, "scene", 5)) {
        const char *p = name + 5;
        if (*p < '0' || *p > '9') return false;
        unsigned index = *p++ - '0';
        if (*p >= '0' && *p <= '9') {
            if (!index) return false;
            index = index * 10u + (*p++ - '0');
        }
        bool in_range=retired ? index<AQUARIUM_SCENE_FILE_BASE :
                      (index>=AQUARIUM_SCENE_FILE_BASE && index<AQUARIUM_SCENE_FILE_BASE+AQUARIUM_SCENE_COUNT);
        return in_range && (!strcmp(p, ".bin") || !strcmp(p, "r.bin") ||
                            (!retired && !strcmp(p, "s.bin")));
    }
    if(retired) return false;
    for (size_t i = 0; i < sizeof(k_allowed_names) / sizeof(k_allowed_names[0]); ++i) {
        if (!strcmp(name, k_allowed_names[i])) return true;
    }
    return false;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decode_hex(const char *hex, uint8_t *dst, size_t bytes)
{
    if (strlen(hex) != bytes * 2) return false;
    for (size_t i = 0; i < bytes; ++i) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        dst[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static void encode_hex(const uint8_t *src, size_t bytes, char *out)
{
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < bytes; ++i) {
        out[i * 2] = digits[src[i] >> 4];
        out[i * 2 + 1] = digits[src[i] & 15u];
    }
    out[bytes * 2] = '\0';
}

static void abort_upload(void)
{
    if (g_usb.fp) {
        fclose(g_usb.fp);
        g_usb.fp = NULL;
    }
    if (g_usb.stage_path[0] && g_usb.generation==codex_sd0_generation()) {
        FILE *stale = fopen(g_usb.stage_path, "r");
        if (stale) {
            if (fdelete(stale) != 0) fclose(stale);
        }
        if (g_usb.sd_root[0]) f_free_cache(g_usb.sd_root);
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

static bool compute_file_sha256(const char *path, uint32_t *out_size, uint8_t out_hash[32])
{
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    u32 sz = flen(fp);
    if ((int)sz < 0) {
        fclose(fp);
        return false;
    }
    uint8_t *tmp = malloc(8192);
    if (!tmp) {
        fclose(fp);
        return false;
    }
    Sha256Context ctx;
    sha256Init(&ctx);
    uint32_t left = sz;
    unsigned chunks = 0;
    bool ok = true;
    while (left > 0) {
        size_t want = left < 8192u ? (size_t)left : 8192u;
        int got = fread(tmp, 1, (u32)want, fp);
        if (got <= 0 || (size_t)got > want) {
            ok = false;
            break;
        }
        sha256Update(&ctx, tmp, (unsigned)got);
        left -= (uint32_t)got;
        if ((++chunks & 3u) == 0u) msleep(1);
    }
    fclose(fp);
    free(tmp);
    if (!ok) return false;
    sha256Final(&ctx, out_hash);
    if (out_size) *out_size = sz;
    return true;
}

#include "aquarium_install.inc"

static bool finalize_upload(char *err_out, size_t err_cap)
{
    if (g_usb.buf_used > 0) {
        int wr = fwrite(g_usb.buf, 1, (u32)g_usb.buf_used, g_usb.fp);
        if (wr != (int)g_usb.buf_used) {
            snprintf(err_out, err_cap, "sd_write_tail");
            return false;
        }
        g_usb.buf_used = 0;
    }
    /* JieLi VFS/FATFS rule: always fclose + flush + free_cache before verifying and renaming via "r". */
    int rc_close = fclose(g_usb.fp);
    g_usb.fp = NULL;
    f_flush_wbuf(g_usb.sd_root);
    f_free_cache(g_usb.sd_root);
    if (rc_close != 0) {
        snprintf(err_out, err_cap, "sd_close");
        return false;
    }

    uint32_t actual_size = 0;
    uint8_t actual_sha[32];
    if (!compute_file_sha256(g_usb.stage_path, &actual_size, actual_sha)) {
        snprintf(err_out, err_cap, "verify_read");
        return false;
    }
    if (actual_size != g_usb.expected_size || memcmp(actual_sha, g_usb.expected_sha, 32) != 0) {
        snprintf(err_out, err_cap, "checksum");
        return false;
    }

    if(!codex_sd0_font_lock(g_usb.generation)) {
        snprintf(err_out,err_cap,"sd_changed");
        return false;
    }
    bool ok=commit_install(g_usb.sd_root,g_usb.target_path,g_usb.stage_path,
                           g_usb.target_name,actual_size,actual_sha);
    /* Once a journal may exist, abort_upload must not unlink the staging file. */
    g_usb.stage_path[0]='\0';
    if(!ok) (void)aquarium_recover_install(g_usb.sd_root);
    codex_sd0_font_unlock();
    if(!ok) {
        snprintf(err_out,err_cap,"install");
        return false;
    }
    free(g_usb.buf);
    g_usb.buf = NULL;
    g_usb.rx_active = false;
    return true;
}

/* AQSTAT is a read-only query, so it must not stop the animation timer.
 * Each slice reopens the same mount generation under the SD lock. */
static struct {
    Sha256Context hash;
    uint8_t *buf;
    uint32_t generation, size, offset;
    char name[24];
    bool prune;
    uint8_t expected[32];
} stat_job;

static unsigned file_limit(const char *name)
{
    return !strcmp(name,"misans.ttf") ? (unsigned)AQUARIUM_FONT_MAX_BYTES : (unsigned)AQ_USB_MAX_FILE;
}

static void cancel_stat(void)
{
    free(stat_job.buf);
    stat_job.buf=NULL;
}

static void poll_stat(void)
{
    if(!stat_job.buf) return;
    if(!codex_sd0_font_lock(stat_job.generation)) {
        cancel_stat();
        usb_reply("AQERR sd_changed\n");
        return;
    }
    char path[96];
    snprintf(path,sizeof(path),"%saquarium/%s",codex_sd_root_path(),stat_job.name);
    FILE *fp=fopen(path,"r");
    bool missing=fp==NULL;
    bool ok=!missing;
    if(fp) {
        uint32_t size=flen(fp);
        if(!stat_job.offset) stat_job.size=size;
        ok=size<=file_limit(stat_job.name) && size==stat_job.size &&
           (!stat_job.offset || fseek(fp,(long)stat_job.offset,SEEK_SET)==0);
        for(unsigned i=0;ok && i<4 && stat_job.offset<size;++i) {
            uint32_t want=size-stat_job.offset;
            if(want>8192u) want=8192u;
            int got=fread(stat_job.buf,1,want,fp);
            ok=got>0 && (uint32_t)got<=want;
            if(ok) {
                sha256Update(&stat_job.hash,stat_job.buf,(unsigned)got);
                stat_job.offset+=(uint32_t)got;
            }
        }
        /* Retired files only. Compare the previous package digest and delete
         * through this same handle while the mount generation is locked. */
        if(ok && stat_job.prune && stat_job.offset==size) {
            uint8_t digest[32];
            sha256Final(&stat_job.hash,digest);
            bool matches=!memcmp(digest,stat_job.expected,sizeof(digest));
            bool removed=matches && !fdelete(fp);
            if(!removed) fclose(fp);
            else {
                f_flush_wbuf(codex_sd_root_path());
                f_free_cache(codex_sd_root_path());
            }
            codex_sd0_font_unlock();
            cancel_stat();
            usb_reply(!matches ? "AQERR changed\n" : removed ? "AQPRUNED\n" : "AQERR delete\n");
            return;
        }
        fclose(fp);
    }
    codex_sd0_font_unlock();
    if(ok && stat_job.offset<stat_job.size) return;
    char resp[128];
    if(ok) {
        uint8_t hash[32];
        char hex[65];
        sha256Final(&stat_job.hash,hash);
        encode_hex(hash,32,hex);
        snprintf(resp,sizeof(resp),"AQSTAT %s %u %s\n",stat_job.name,(unsigned)stat_job.size,hex);
    } else if(missing && !stat_job.offset) {
        snprintf(resp,sizeof(resp),"AQSTAT %s 0 -\n",stat_job.name);
    } else {
        snprintf(resp,sizeof(resp),"AQERR stat_read\n");
    }
    cancel_stat();
    usb_reply(resp);
}

static void handle_firmware(const char *cmd)
{
    /* This protocol only uses flat objects. Bound recursion on the UI task. */
    if (strpbrk(cmd + 1, "{[")) { usb_reply("AQERR json\n"); return; }
    cJSON *root = cJSON_ParseWithOpts(cmd, NULL, 1);
    const cJSON *type = root ? cJSON_GetObjectItemCaseSensitive(root, "type") : NULL;
    const char *op = cJSON_IsString(type) ? type->valuestring : NULL;
    if (!op || strncmp(op, "fw_", 3)) {
        usb_reply("AQERR cmd\n");
    } else if (!strcmp(op, "fw_info") || chipmoe_web_installing()) {
        web_command(op, root);
    } else {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
        const char *err = NULL;
        if (stat_job.buf) err = "busy";
        else if (!storage_device_ready() || strcmp(codex_sd_root_path(), CONFIG_ROOT_PATH))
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

static void handle_command(const char *cmd)
{
    char resp[256];
    if (*cmd == '{') {
        handle_firmware(cmd);
        return;
    }
    if (chipmoe_web_staging() || chipmoe_web_installing()) {
        usb_reply("AQERR busy\n");
        return;
    }
    if (!strcmp(cmd, "AQLIGHT")) {
        extern uint8_t devkit_aquarium_applied_duty(void);
        snprintf(resp, sizeof(resp), "AQLIGHT pwm=%u theme=%d scene=%d edge=%06x target=%d\n",
                 devkit_aquarium_applied_duty(), aquarium_theme(), aquarium_scene(),
                 (unsigned)aquarium_edge_rgb(), aquarium_brightness());
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd, "AQSPECIES")) {
        snprintf(resp, sizeof(resp), "AQSPECIES %08x\n", (unsigned)aquarium_species_mask());
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd, "AQPING")) {
        unsigned sd_art = 0, total_art = 0, layers = 0;
        const char *font_src = "none";
        aquarium_get_asset_summary(&sd_art, &total_art, &font_src, &layers);
        int sd_ok = storage_device_ready() ? 1 : 0;
        const char *root = codex_sd_root_path();
        snprintf(resp, sizeof(resp),
                 "AQPONG sd=%d root=%s art=%u/%u font=%s scene=%d layers=%u font_bytes=%u\n",
                 sd_ok, root ? root : "", sd_art, total_art, font_src, aquarium_scene(), layers, aquarium_font_bytes());
        usb_reply(resp);
        return;
    }

    if (!strcmp(cmd, "AQABORT")) {
        cancel_stat();
        abort_upload();
        usb_reply("AQOK aborted\n");
        return;
    }

    if (stat_job.buf) {
        usb_reply("AQERR busy\n");
        return;
    }
    /* Use the same zero-based scene number as AQROLE and AQPING. */
    if (!strncmp(cmd, "AQSCENE ", 8)) {
        const char *arg=cmd+8;
        char *end;
        long selected=strtol(arg,&end,10);
        if (*arg<'0' || *arg>'9' || *end || selected<0 || selected>=AQUARIUM_SCENE_COUNT) {
            usb_reply("AQERR scene\n");
            return;
        }
        if (aquarium_role()==AQUARIUM_ROLE_RIGHT_ID && aquarium_is_linked()) {
            usb_reply("AQERR use_left\n");
            return;
        }
        aquarium_set_scene((int)selected);
        snprintf(resp,sizeof(resp),"AQSCENE %d\n",aquarium_scene());
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd,"AQMERMAID") || !strcmp(cmd,"AQMERMAID start") || !strcmp(cmd,"AQMERMAID stop")) {
        if(cmd[9] && !aquarium_is_linked() &&
           aquarium_mermaid_active()!=(!strcmp(cmd,"AQMERMAID start"))) aquarium_toggle_mermaid();
        int x,y;
        unsigned song,dancers;
        aquarium_mermaid_stats(&x,&y,&song,&dancers);
        snprintf(resp,sizeof(resp),"AQMERMAID active=%d x=%d y=%d song=%u dancers=%u pose=%d\n",
                 aquarium_mermaid_active(),x,y,song,dancers,aquarium_mermaid_pose());
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd,"AQSKILLS")) {
        unsigned cages,lifted,dashes,veils;
        aquarium_dave_moves(&cages,&lifted,&dashes,&veils);
        snprintf(resp,sizeof(resp),"AQSKILLS bubble=%u lifted=%u dash=%u stealth=%u\n",
                 cages,lifted,dashes,veils);
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd,"AQDAVE") || !strcmp(cmd,"AQDAVE start") || !strcmp(cmd,"AQDAVE stop") || !strcmp(cmd,"AQDAVE challenge")) {
        if (cmd[6] && !aquarium_is_linked()) {
            if (!aquarium_dave_enabled()) aquarium_dave_set_challenge(!strcmp(cmd,"AQDAVE challenge"));
            aquarium_set_dave(strcmp(cmd,"AQDAVE stop")!=0);
        }
        snprintf(resp,sizeof(resp),"AQDAVE active=%d visible=%d state=%d pose=%u frames=%u caught=%u\n",
                 aquarium_dave_enabled(),aquarium_dave_visible(),aquarium_dave_get_state(),
                 aquarium_dave_frame(),aquarium_dave_pose_count(),aquarium_dave_caught());
        usb_reply(resp);
        return;
    }
    /* Use the ordinary menu action for a repeatable live performance test. */
    if (!strcmp(cmd,"AQSHARK") || !strcmp(cmd,"AQSHARK start")) {
        if (cmd[7] && !aquarium_shark_active() && !aquarium_is_linked()) aquarium_trigger_shark();
        int catches, neon, zebra;
        aquarium_get_shark_stats(NULL,&catches,NULL);
        int live=aquarium_school_stats(&neon,&zebra);
        snprintf(resp,sizeof(resp),"AQSHARK state=%s catches=%d live=%d\n",
                 aquarium_shark_state(),catches,live);
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd, "AQSCHOOL")) {
        int neon, zebra;
        int live = aquarium_school_stats(&neon, &zebra);
        snprintf(resp, sizeof(resp), "AQSCHOOL neon=%d zebra=%d live=%d\n", neon, zebra, live);
        usb_reply(resp);
        return;
    }
    /* Use the menu's role transition and normal delayed profile save. */
    if (!strcmp(cmd, "AQROLE") || !strncmp(cmd, "AQROLE ", 7)) {
        static const char *const roles[] = {"solo", "left", "right"};
        if (cmd[6]) {
            unsigned i = 0;
            while (i < 3 && strcmp(cmd + 7, roles[i])) ++i;
            if (i == 3) {
                usb_reply("AQERR role\n");
                return;
            }
            aquarium_set_role((int)i);
        }
        int offset, count;
        bool wing;
        uint32_t seq = aquarium_link_snapshot(&offset, &wing);
        aquarium_get_stats(&count, NULL, NULL, NULL);
        snprintf(resp, sizeof(resp),
                 "AQROLE %s linked=%d scene=%d x=%d right_asset=%d fish=%d seq=%u\n",
                 roles[aquarium_role()], aquarium_is_linked(), aquarium_scene(),
                 offset, wing, count, (unsigned)seq);
        usb_reply(resp);
        return;
    }
    if (!strcmp(cmd, "AQRELOAD")) {
        abort_upload();
        if (!aquarium_reload_assets()) {
            usb_reply("AQERR reload\n");
            return;
        }
        unsigned sd_art = 0, total_art = 0, layers = 0;
        const char *font_src = "none";
        aquarium_get_asset_summary(&sd_art, &total_art, &font_src, &layers);
        snprintf(resp, sizeof(resp),
                 "AQRELOADED sd=%u/%u font=%s scene=%d layers=%u\n",
                 sd_art, total_art, font_src, aquarium_scene(), layers);
        usb_reply(resp);
        return;
    }

    bool prune=!strncmp(cmd,"AQPRUNE ",8);
    if (prune || !strncmp(cmd, "AQSTAT ", 7)) {
        char file[24], digest[65], extra;
        const char *name=cmd+7;
        if(prune) {
            if(sscanf(cmd+8,"%23s %64s %c",file,digest,&extra)!=2 ||
               !decode_hex(digest,stat_job.expected,32) || !name_allowed(file,true)) {
                usb_reply("AQERR prune\n");
                return;
            }
            name=file;
        }
        stat_job.prune=prune;
        if (!name_allowed(name,false) && !name_allowed(name,true)) {
            usb_reply("AQERR name\n");
            return;
        }
        if (!storage_device_ready()) {
            if(prune) { usb_reply("AQERR no_sd\n"); return; }
            snprintf(resp, sizeof(resp), "AQSTAT %s 0 -\n", name);
            usb_reply(resp);
            return;
        }
        stat_job.generation=codex_sd0_generation();
        stat_job.offset=stat_job.size=0;
        snprintf(stat_job.name,sizeof(stat_job.name),"%s",name);
        stat_job.buf=malloc(8192);
        if(!stat_job.buf) {
            usb_reply("AQERR stat_memory\n");
            return;
        }
        sha256Init(&stat_job.hash);
        return;
    }

    if (!strncmp(cmd, "AQPUT ", 6)) {
        char name[32] = {0};
        char sha_hex[72] = {0};
        unsigned size = 0;
        char extra = 0;
        if (sscanf(cmd + 6, "%31s %u %71s %c", name, &size, sha_hex, &extra) != 3) {
            usb_reply("AQERR syntax\n");
            return;
        }
        if (!name_allowed(name,false)) {
            usb_reply("AQERR name\n");
            return;
        }
        if (size < 4 || size > file_limit(name)) {
            usb_reply("AQERR size\n");
            return;
        }
        uint8_t sha[32];
        if (!decode_hex(sha_hex, sha, 32)) {
            usb_reply("AQERR sha\n");
            return;
        }
        if (!storage_device_ready()) {
            usb_reply("AQERR no_sd\n");
            return;
        }

        abort_upload();
        const char *root = codex_sd_root_path();
        if (!root || strncmp(root, "storage/sd0/", 12) != 0) {
            usb_reply("AQERR sd_root\n");
            return;
        }
        g_usb.generation=codex_sd0_generation();
        if(!codex_sd0_font_lock(g_usb.generation)) { usb_reply("AQERR sd_changed\n"); return; }
        bool recovered=aquarium_recover_install(root);
        codex_sd0_font_unlock();
        if(!recovered) { usb_reply("AQERR recovery\n"); return; }
        snprintf(g_usb.sd_root, sizeof(g_usb.sd_root), "%s", root);
        snprintf(g_usb.target_name, sizeof(g_usb.target_name), "%s", name);
        snprintf(g_usb.target_path, sizeof(g_usb.target_path), "%saquarium/%s", root, name);
        snprintf(g_usb.stage_path, sizeof(g_usb.stage_path), "%saquarium/AQSYNC.TMP", root);

        fmk_dir(root, "/aquarium", 0);
        FILE *stale = fopen(g_usb.stage_path, "r");
        if (stale) {
            if (fdelete(stale) != 0) fclose(stale);
        }
        g_usb.buf = malloc(AQ_USB_CHUNK);
        if (!g_usb.buf) {
            abort_upload();
            usb_reply("AQERR nomem\n");
            return;
        }
        g_usb.fp = fopen(g_usb.stage_path, "w+");
        if (!g_usb.fp) {
            abort_upload();
            usb_reply("AQERR sd_open\n");
            return;
        }
        g_usb.expected_size = size;
        g_usb.received = 0;
        g_usb.buf_used = 0;
        memcpy(g_usb.expected_sha, sha, 32);
        g_usb.rx_active = true;
        g_usb.last_rx_ms = lv_tick_get();
        snprintf(resp, sizeof(resp), "AQREADY %u\n", (unsigned)AQ_USB_CHUNK);
        usb_reply(resp);
        return;
    }

    usb_reply("AQERR cmd\n");
}

static void consume_bytes(const uint8_t *data, size_t len)
{
    while (len > 0) {
        if (g_usb.rx_active) {
            if(g_usb.generation!=codex_sd0_generation()) {
                abort_upload();
                usb_reply("AQERR sd_changed\n");
                return;
            }
            uint32_t remain = g_usb.expected_size - g_usb.received;
            size_t room = (size_t)AQ_USB_CHUNK - g_usb.buf_used;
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
                char err[32] = {0};
                char name_copy[24];
                uint32_t sz_copy = g_usb.expected_size;
                snprintf(name_copy, sizeof(name_copy), "%s", g_usb.target_name);
                if (finalize_upload(err, sizeof(err))) {
                    char msg[96];
                    snprintf(msg, sizeof(msg), "AQDONE %s %u\n", name_copy, (unsigned)sz_copy);
                    usb_reply(msg);
                    printf("[Aquarium USB] synced %s (%u B) to SD\n", name_copy, (unsigned)sz_copy);
                } else {
                    abort_upload();
                    char msg[96];
                    snprintf(msg, sizeof(msg), "AQERR %s\n", err[0] ? err : "finalize");
                    usb_reply(msg);
                    printf("[Aquarium USB] sync failed %s: %s\n", name_copy, err);
                }
            } else if (g_usb.buf_used == AQ_USB_CHUNK) {
                int wr = fwrite(g_usb.buf, 1, (u32)g_usb.buf_used, g_usb.fp);
                if (wr != (int)g_usb.buf_used) {
                    abort_upload();
                    usb_reply("AQERR sd_write\n");
                    return;
                }
                g_usb.buf_used = 0;
                char ack[48];
                snprintf(ack, sizeof(ack), "AQACK %u\n", (unsigned)g_usb.received);
                usb_reply(ack);
            }
        } else {
            uint8_t c = *data++;
            --len;
            if (c == '\n') {
                if (g_usb.discard_line) {
                    usb_reply("AQERR line\n");
                } else if (g_usb.line_len > 0) {
                    g_usb.line[g_usb.line_len] = '\0';
                    handle_command(g_usb.line);
                }
                g_usb.line_len = 0;
                g_usb.discard_line = false;
            } else if (c != '\r') {
                if (g_usb.discard_line) continue;
                if (c < 32 || c >= 127 || g_usb.line_len >= AQ_USB_LINE_CAP - 1) {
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
    static unsigned cur_period = AQ_USB_IDLE_MS;
    unsigned now_session = cdc_get_session(aq_usb_id);
    if (now_session != prev_session) {
        cancel_firmware();
        cancel_stat();
        abort_upload();
        g_usb.line_len = 0;
        g_usb.discard_line = false;
        prev_session = now_session;
    }

    if (chipmoe_web_staging() && (lv_tick_elaps(fw_last_rx) > 30000u ||
        fw_generation != codex_sd0_generation())) cancel_firmware();
    if (now_session & 1u) {
        uint8_t pkt[512];
        unsigned max_pkts = (g_usb.rx_active || chipmoe_web_staging()) ? 64u : 16u;
        for (unsigned i = 0; i < max_pkts; ++i) {
            u32 got = cdc_read_data(aq_usb_id, pkt, sizeof(pkt));
            if (!got) break;
            consume_bytes(pkt, got);
        }
        poll_stat();
        if (g_usb.rx_active && lv_tick_elaps(g_usb.last_rx_ms) > AQ_USB_TIMEOUT_MS) {
            abort_upload();
            usb_reply("AQERR timeout\n");
        }
    }

    unsigned next_period = ((now_session & 1u) || g_usb.rx_active) ? AQ_USB_ACTIVE_MS : AQ_USB_IDLE_MS;
    if (next_period != cur_period) {
        cur_period = next_period;
        lv_timer_set_period(timer, cur_period);
    }
}

bool aquarium_usb_busy(void)
{
    return g_usb.rx_active || chipmoe_web_staging() || chipmoe_web_installing();
}

void aquarium_usb_start(void)
{
    memset(&g_usb, 0, sizeof(g_usb));
    lv_timer_create(poll_usb, AQ_USB_IDLE_MS, NULL);
    printf("[Aquarium USB] CDC SD sync ready on HUSB1\n");
}
#endif
