/* Runs on the CDC receive task. The vendor loader owns flash programming. */
#include "system/includes.h"
#include "app_config.h"
#include "cJSON.h"
#include "fs/fs.h"
#include "asm/sfc_norflash_api.h"
#include "chipmoe_web_update.h"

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
static volatile int web_installing; /* 0 idle, 1 handed to SDK, -1 rejected */

extern int fs_update_check(const char *path);
void chipmoe_web_install_failed(void) { web_installing = -1; }

bool chipmoe_web_staging(void) { return web_output != NULL || web_ready; }
bool chipmoe_web_installing(void) { return web_installing == 1; }

/* An unmounted volume must never be replaced by a new card mid-transfer. */
void chipmoe_web_forget(void)
{
    if (web_output) fclose(web_output);
    web_output = NULL;
    web_ready = false;
    web_offset = web_size = 0;
}

bool web_abort(void)
{
    FILE *stage = web_output ? web_output : fopen(WEB_STAGE, "r");
    web_output = NULL;
    web_ready = false;
    web_offset = web_size = 0;
    if (!stage) return true;
    if (fdelete(stage) != 0) {
        fclose(stage);
        return false;
    }
    return f_free_cache(CONFIG_ROOT_PATH) == 0;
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

void chipmoe_web_send_ack(int id, const char *err)
{
    char unit[33] = {0};
    const u8 *uid = get_norflash_uuid(0);
    static const char digits[] = "0123456789abcdef";
    if (uid) for (unsigned i = 0; i < 16; ++i) {
        unit[i * 2] = digits[uid[i] >> 4];
        unit[i * 2 + 1] = digits[uid[i] & 15];
    }
    char line[320];
    int n = snprintf(line,sizeof(line),"{\"type\":\"fw_ack\",\"id\":%d,\"board\":\"" WEB_BOARD
        "\",\"build\":\"%s\",\"unit\":\"%s\",\"offset\":%u,\"busy\":%d,\"error\":\"%s\"}\n",
        id,web_identity,unit,web_offset,web_installing==1,err ? err : "");
    if (n>0 && n<sizeof(line)) chipmoe_web_reply(line,n);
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
    if (!strcmp(cmd, "fw_info")) {
        if (web_installing < 0) { err = "loader_rejected"; web_installing = 0; }
    } else if (web_installing == 1) {
        err = "busy";
    } else if (!strcmp(cmd, "fw_begin")) {
        int size = web_number(root, "size");
        bool cleared = web_abort();
        web_installing = 0;
        if (!cleared) err = "sd_write";
        else if (strcmp(web_string(root,"board"), WEB_BOARD) || size < 512 ||
            !web_decode(web_string(root,"sha256"),web_digest,32)) err = "package";
        else {
            web_output = fopen(WEB_STAGE, "w+");
            if (web_output) web_size = size;
            else err = "sd_unavailable";
        }
    } else if (!strcmp(cmd, "fw_write")) {
        const char *data = web_string(root,"data");
        unsigned n = strlen(data)/2;
        if (!web_output || web_number(root,"offset") != (int)web_offset ||
            !n || n > WEB_CHUNK || n > web_size-web_offset || !web_decode(data,web_buf,n)) err = "chunk";
        else if (fwrite(web_buf,1,n,web_output) != n) err = "sd_write";
        else web_offset += n;
        if (*err) web_abort();
    } else if (!strcmp(cmd, "fw_verify")) {
        if (!web_output || web_offset != web_size) err = "incomplete";
        else {
            int rc = fclose(web_output);
            web_output = NULL;
            web_ready = rc == 0 && f_free_cache(CONFIG_ROOT_PATH) == 0 && web_verify();
            if (!web_ready) err = "checksum";
        }
        if (*err) web_abort();
    } else if (!strcmp(cmd, "fw_install")) {
        if (!web_ready) err = "unverified";
        else if (!web_promote()) { web_abort(); err = "sd_write"; }
        else {
            web_ready = false;
            web_installing = 1;
            if (thread_fork("web_fw",10,1536,0,NULL,web_install,NULL) != OS_NO_ERR) {
                web_installing = 0;
                err = "install_task";
            }
        }
    } else if (!strcmp(cmd, "fw_abort")) { if (!web_abort()) err = "sd_write"; }
    else err = "unsupported";
    chipmoe_web_send_ack(id, err);
}
