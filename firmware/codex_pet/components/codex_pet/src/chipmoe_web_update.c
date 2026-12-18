/* Runs on the CDC receive task. The vendor loader owns flash programming. */
#include "system/includes.h"
#include "app_config.h"
#include "cJSON.h"
#include "fs/fs.h"
#include "asm/sfc_norflash_api.h"
#include "chipmoe_web_update.h"
#if defined(CONFIG_CHIPMOE_TF_SYNC)
#include "../../../workspace/workspace_tf_sync.h"
extern uint32_t codex_sd0_generation(void);
extern bool codex_sd0_font_lock(uint32_t generation);
extern void codex_sd0_font_unlock(void);
#endif

static const char *web_string(const cJSON *root,const char *key) {
    const cJSON *item=cJSON_GetObjectItemCaseSensitive(root,key);
    return cJSON_IsString(item) ? item->valuestring : "";
}
#include "crypto_toolbox/sha256.h"

#define WEB_BOARD "chipmoe-62-ac7922af-sd0b"
#define WEB_MAX (12u * 1024u * 1024u)
#define WEB_CHUNK 4096
#define WEB_PATH CONFIG_ROOT_PATH "FX62USB.UFW"
#define WEB_STAGE CONFIG_ROOT_PATH "FX62USB.TMP"
/* 打包时用应用和随包资源的摘要原位填入等长字段。 */
static const char web_identity[] = "FRENIXUSB|" WEB_BOARD "|UNSTAMPED-DEVKIT-ID!|";
const char *chipmoe_web_build(void) { return web_identity; }
static FILE *web_output;
static unsigned web_size, web_offset;
static u8 web_buf[WEB_CHUNK], web_digest[32];
static bool web_ready;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
static bool web_binary;
static uint32_t web_sd_gen;
#define WEB_CAPS ",\"usbV2\":1"
#else
#define WEB_CAPS ""
#endif
static volatile int web_installing; /* 0 idle, 1 handed to SDK, -1 rejected */

extern int fs_update_check(const char *path);
void chipmoe_web_install_failed(void) { web_installing = -1; }

static bool web_abort_locked(void)
{
    FILE *stage = web_output ? web_output : fopen(WEB_STAGE, "r");
    web_output = NULL;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    web_sd_gen = 0;
    web_binary = false;
#endif
    web_ready = false;
    web_offset = web_size = 0;
    if (!stage) return true;
    if (fdelete(stage) != 0) {
        fclose(stage);
        return false;
    }
    return f_free_cache(CONFIG_ROOT_PATH) == 0;
}

#if defined(CONFIG_CHIPMOE_TF_SYNC)
bool workspace_web_sd_busy(void) { return web_installing == 1 || web_output || web_ready || web_binary; }

void web_on_sd_unmount(void)
{
    if (web_output) fclose(web_output);
    web_output = NULL;
    web_sd_gen = 0;
    web_ready = web_binary = false;
    web_offset = web_size = 0;
}

/* Resume requires a fresh verification of the complete staged file. */
static void web_disconnect_locked(void)
{
    bool flush = web_output != NULL;
    web_on_sd_unmount();
    if (flush) f_free_cache(CONFIG_ROOT_PATH);
}

static bool web_lock_sd(uint32_t gen)
{
    if (!codex_sd0_font_lock(gen)) return false;
    if ((!web_output && !web_ready) || web_sd_gen == gen) return true;
    /* Unmount already closes handles. A TF publish can also bump the
     * generation on the same mounted card and invalidate the session. */
    web_disconnect_locked();
    codex_sd0_font_unlock();
    return false;
}

void web_disconnect(void)
{
    if (!web_lock_sd(codex_sd0_generation())) return;
    web_disconnect_locked();
    codex_sd0_font_unlock();
}

static bool web_accept_binary_locked(unsigned offset, unsigned size)
{
    return web_binary && web_output && !web_installing && offset == web_offset &&
        size && size <= 16384 && size <= web_size-web_offset;
}

bool web_accept_binary(unsigned offset, unsigned size)
{
    if (workspace_tf_sync_busy() || !web_lock_sd(codex_sd0_generation())) return false;
    bool ok = web_accept_binary_locked(offset, size);
    codex_sd0_font_unlock();
    return ok;
}

bool web_write_binary(const void *bytes, unsigned size, unsigned *next)
{
    if (workspace_tf_sync_busy()) return false;
    if (!web_lock_sd(codex_sd0_generation())) {
        web_disconnect();
        return false;
    }
    bool ok = web_accept_binary_locked(web_offset, size) &&
              fwrite(bytes, 1, size, web_output) == size;
    if (ok) *next = (web_offset += size);
    codex_sd0_font_unlock();
    if (!ok) web_disconnect();
    return ok;
}
#endif

bool web_abort(void)
{
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    if (!web_lock_sd(codex_sd0_generation())) return false;
#endif
    bool ok = web_abort_locked();
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    codex_sd0_font_unlock();
#endif
    return ok;
}

static int web_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool web_decode(const char *hex, u8 *dst, unsigned len)
{
    if (strlen(hex) != len * 2) return false;
    for (unsigned i = 0; i < len; ++i) {
        int a = web_nibble(hex[2*i]), b = web_nibble(hex[2*i+1]);
        if (a < 0 || b < 0) return false;
        dst[i] = (a << 4) | b;
    }
    return true;
}

static bool web_verify(void)
{
    FILE *fp = fopen(WEB_STAGE, "r");
    if (!fp) return false;
    unsigned left = web_size;
    bool ok = flen(fp) == left;
    Sha256Context ctx;
    u8 hash[32];
    sha256Init(&ctx);
    while (ok && left) {
        unsigned n = left < sizeof(web_buf) ? left : sizeof(web_buf);
        ok = fread(web_buf, 1, n, fp) == n;
        if (ok) sha256Update(&ctx, web_buf, n);
        left -= n;
    }
    fclose(fp);
    sha256Final(&ctx, hash);
    return ok && !memcmp(web_digest, hash, sizeof(hash));
}

static bool web_promote(void)
{
    FILE *old = fopen(WEB_PATH, "r");
    if (old && fdelete(old)) { fclose(old); return false; }
    FILE *stage = fopen(WEB_STAGE, "r");
    if (!stage) return false;
    int rc = frename(stage, "FX62USB.UFW");
    int closed = fclose(stage);
    return rc == 0 && closed == 0 && f_free_cache(CONFIG_ROOT_PATH) == 0;
}

static void web_install(void *unused)
{
    if (fs_update_check(WEB_PATH) != 0) chipmoe_web_install_failed();
}

static int web_number(const cJSON *root, const char *key)
{
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsNumber(n) || n->valuedouble < 0 || n->valuedouble > WEB_MAX ||
        n->valuedouble != n->valueint) return -1;
    return n->valueint;
}

void web_command(const char *cmd, const cJSON *root)
{
    const int id = web_number(root, "id");
    const char *err = "";
    if (id < 1) return;
    bool install = false;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    bool sd_command = !strcmp(cmd, "fw_begin") || !strcmp(cmd, "fw_write") ||
                      !strcmp(cmd, "fw_verify") || !strcmp(cmd, "fw_install") ||
                      !strcmp(cmd, "fw_abort");
    bool sd_locked = false;
    uint32_t gen = 0;
#endif
    if (!strcmp(cmd, "fw_info")) {
        if (web_installing < 0) { err = "loader_rejected"; web_installing = 0; }
    } else if (web_installing == 1) {
        err = "busy";
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    } else if (sd_command && workspace_tf_sync_busy()) {
        err = "busy";
    } else if (sd_command && !(sd_locked = web_lock_sd(gen = codex_sd0_generation()))) {
        err = "sd_unavailable";
#endif
    } else if (!strcmp(cmd, "fw_begin")) {
        int size = web_number(root, "size");
        int offset = 0;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        web_disconnect_locked();
        const bool binary = web_number(root, "binary") == 1;
        if (binary && cJSON_GetObjectItemCaseSensitive(root, "offset") != NULL)
            offset = web_number(root, "offset");
#endif
        web_installing = 0;
        if (strcmp(web_string(root,"board"), WEB_BOARD) || size < 512 || offset < 0 || offset > size ||
            !web_decode(web_string(root,"sha256"),web_digest,32)) err = "package";
        else if (!offset && !web_abort_locked()) err = "sd_write";
        else {
            web_output = fopen(WEB_STAGE, offset ? "r+" : "w+");
            if (!web_output) err = "sd_unavailable";
            else if (offset && (flen(web_output) != offset || fseek(web_output,offset,SEEK_SET))) {
                fclose(web_output);
                web_output = NULL;
                err = "offset";
            } else {
#if defined(CONFIG_CHIPMOE_TF_SYNC)
                web_sd_gen = gen;
                web_binary = binary;
#endif
                web_size = size;
                web_offset = offset;
            }
        }
    } else if (!strcmp(cmd, "fw_write")) {
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        if (web_binary) { err = "chunk"; web_abort_locked(); }
        else
#endif
        {
            const char *data = web_string(root,"data");
            unsigned n = strlen(data)/2;
            if (!web_output || web_number(root,"offset") != (int)web_offset ||
                !n || n > WEB_CHUNK || n > web_size-web_offset || !web_decode(data,web_buf,n)) err = "chunk";
            else if (fwrite(web_buf,1,n,web_output) != n) err = "sd_write";
            else web_offset += n;
            if (*err) web_abort_locked();
        }
    } else if (!strcmp(cmd, "fw_verify")) {
        if (!web_output || web_offset != web_size) err = "incomplete";
        else {
            int rc = fclose(web_output);
            web_output = NULL;
            web_ready = rc == 0 && f_free_cache(CONFIG_ROOT_PATH) == 0 && web_verify();
            if (!web_ready) err = "checksum";
        }
        if (*err) web_abort_locked();
    } else if (!strcmp(cmd, "fw_install")) {
        if (!web_ready) err = "unverified";
        else if (!web_promote()) { web_abort_locked(); err = "sd_write"; }
        else {
            web_ready = false;
            web_installing = 1;
            install = true;
        }
    } else if (!strcmp(cmd, "fw_abort")) { if (!web_abort_locked()) err = "sd_write"; }
    else err = "unsupported";
    unsigned offset = web_offset;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    if (sd_locked) codex_sd0_font_unlock();
#endif
    if (install && thread_fork("web_fw",10,1536,0,NULL,web_install,NULL) != OS_NO_ERR) {
        web_installing = 0;
        err = "install_task";
    }
    char unit[33] = {0};
    const u8 *uid = get_norflash_uuid(0);
    static const char digits[] = "0123456789abcdef";
    if (uid) for (unsigned i = 0; i < 16; ++i) {
        unit[i * 2] = digits[uid[i] >> 4];
        unit[i * 2 + 1] = digits[uid[i] & 15];
    }
    char line[320];
    int n = snprintf(line,sizeof(line),"{\"type\":\"fw_ack\",\"id\":%d,\"board\":\"" WEB_BOARD
        "\",\"build\":\"%s\",\"unit\":\"%s\",\"offset\":%u,\"busy\":%d,\"error\":\"%s\"" WEB_CAPS "}\n",
        id,web_identity,unit,offset,web_installing==1,err);
    if (n>0 && n<sizeof(line)) chipmoe_web_reply(line,n);
}
