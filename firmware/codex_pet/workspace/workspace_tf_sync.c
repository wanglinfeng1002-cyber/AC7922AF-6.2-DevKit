#include "workspace_tf_sync.h"
#include <string.h>
#include <stdlib.h>
#if defined(CONFIG_CHIPMOE_TF_SYNC)
#include "system/includes.h"
#include "fs/fs.h"
#include "generic/atomic.h"
#include "crypto_toolbox/sha256.h"
#else
/* Tests supply the same filesystem and SHA contract without the vendor runtime. */
#include <stdio.h>
#include "tf_sync_fixture.h"
#endif

extern uint32_t codex_sd0_generation(void);
extern bool codex_sd0_font_lock(uint32_t generation);
extern void codex_sd0_font_unlock(void);
extern const char *codex_sd_root_path(void);
extern void codex_sd0_bump_generation(void);
extern void chipmoe_web_reply(const char *line, unsigned len);
enum { MAX_BYTES = 16 * 1024 * 1024 };
static const char hex[] = "0123456789abcdef";
/* All file handles and transfer state are protected by the SD mount mutex. */
static struct {
    FILE *file;
    uint32_t generation;
    unsigned size, offset;
    bool resumable;
    bool direct;
    uint8_t sha[32];
    char dest[96], tmp[96];
} xfer;
static uint8_t scratch[32768];
static char result[112];
static struct {
    unsigned session;
    uint32_t generation;
    char path[61];
    bool changed;
    unsigned next_offset;
    uint8_t *chunk;
    size_t length;
    uint32_t crc;
} job;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
static int ready;
static OS_SEM wake;
static DEFINE_ATOMIC(state);
static DEFINE_ATOMIC(cancelled);
#else
static int ready, state, cancelled;
#define atomic_read(p) (*(p))
#define atomic_set(p,v) (*(p)=(v))
#endif
enum { IDLE, CARD_CHECK, CARD_FORMAT, STAT, PART, SPACE, COMMIT, WRITE_CHUNK, DELETE, DONE };
/* USB thread only. Never block the UI on the SD mutex for a chunk header.
 * The worker checks the live handle and generation again before writing. */
static struct { uint32_t generation; unsigned session, offset, size; } upload;

static void reply(const char *line) { chipmoe_web_reply(line, strlen(line)); }

#if defined(CONFIG_CHIPMOE_TF_SYNC)
extern u32 timer_get_ms(void);
static volatile u32 last_tf_activity_ms;
static void tf_touch_activity(void)
{
    u32 now = timer_get_ms();
    last_tf_activity_ms = now ? now : 1u;
}
#else
static void tf_touch_activity(void) {}
#endif

bool workspace_tf_sync_busy(void) { return atomic_read(&state) != IDLE; }

bool workspace_tf_sync_active(void)
{
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    if (atomic_read(&state) != IDLE || upload.generation != 0 || xfer.file != NULL)
        return true;
    u32 last = last_tf_activity_ms;
    return last != 0 && (timer_get_ms() - last) < 4000u;
#else
    return atomic_read(&state) != IDLE || upload.generation != 0;
#endif
}

static void wait_mjpg_idle(void)
{
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    extern bool codex_gpt_mjpg_sd_idle(void);
    for (int i = 0; i < 40 && !codex_gpt_mjpg_sd_idle(); ++i) msleep(5);
#endif
}

bool workspace_tf_sync_valid_path(const char *path)
{
    if (!path || strlen(path) > 60) return false;
    if (!strcmp(path,"chipmoe/font.otf") ||
        !strcmp(path,"chipmoe/OFL.txt")) return true;
    const char mjpg_root[] = "chipmoe/";
    if (strncmp(path, mjpg_root, sizeof(mjpg_root)-1)) return false;
    const char *rest = path + sizeof(mjpg_root)-1;
    const char *slash = strchr(rest, '/');
    if (!slash) return false;
    static const char *const personas[] = {
        "gpt", "gemini", "deepseek", "glm", "kimi", "minimax", "hunyuan"
    };
    bool ok_persona = false;
    size_t plen = (size_t)(slash - rest);
    for (unsigned i = 0; i < sizeof(personas)/sizeof(personas[0]); ++i) {
        if (strlen(personas[i]) == plen && !memcmp(rest, personas[i], plen)) {
            ok_persona = true;
            break;
        }
    }
    if (!ok_persona) return false;
    const char *clip = slash + 1;
    size_t n = strspn(clip, "abcdefghijklmnopqrstuvwxyz0123456789_");
    return n && n <= 24 && !strcmp(clip + n, ".mjpg");
}

static bool lock_card(uint32_t gen)
{
    if (!gen || !codex_sd0_font_lock(gen)) return false;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    if (strncmp(codex_sd_root_path(), "storage/sd0/", 12)) {
        codex_sd0_font_unlock();
        return false;
    }
#endif
    return true;
}

void workspace_tf_sync_on_unmount(void)
{
    if (xfer.file) fclose(xfer.file);
    memset(&xfer, 0, sizeof(xfer));
}

static void discard(void)
{
    if (xfer.file) fclose(xfer.file);
    if (xfer.tmp[0]) fdelete_by_name(xfer.tmp);
    memset(&xfer, 0, sizeof(xfer));
}

static bool digest(FILE *f, long size, uint8_t out[32])
{
    Sha256Context ctx;
    sha256Init(&ctx);
    for (long off = 0; off < size;) {
        if (atomic_read(&cancelled)) return false;
        unsigned n = (unsigned long)(size-off) < sizeof(scratch) ? (unsigned)(size-off) : sizeof(scratch);
        if ((size_t)fread(scratch, 1, n, f) != n) return false;
        sha256Update(&ctx, scratch, n);
        off += n;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        if (!(off % 524288)) msleep(1);
#endif
    }
    sha256Final(&ctx, out);
    return !atomic_read(&cancelled);
}

static bool is_83_name(const char *name)
{
    const char *dot = strchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name);
    if (!base || base > 8) return false;
    if (!dot) return true;
    const char *ext = dot + 1;
    if (strchr(ext, '.')) return false;
    size_t elen = strlen(ext);
    return elen >= 1 && elen <= 3;
}

static bool copy_close(FILE *src, const char *dest, const char *src_path, bool *moved)
{
    FILE *out = fopen(dest, "w+");
    if (!out) {
        fclose(src);
        snprintf(result, sizeof(result), "ERR copy_open\n");
        return false;
    }
    bool ok = true;
    long copied = 0;
    for (;;) {
        if (atomic_read(&cancelled)) { ok = false; break; }
        int n = fread(scratch, 1, sizeof(scratch), src);
        if (n <= 0) break;
        if ((int)fwrite(scratch, 1, (size_t)n, out) != n) { ok = false; break; }
        copied += n;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        if (!(copied % 524288)) msleep(1);
#endif
    }
    int c1 = fclose(src);
    int c2 = fclose(out);
    int synced = f_free_cache(codex_sd_root_path());
    *moved = ok && !c1 && !c2 && !synced;
    if (!*moved) {
        fdelete_by_name(dest);
        f_free_cache(codex_sd_root_path());
        snprintf(result, sizeof(result), "ERR copy %d %d %d\n", c1, c2, synced);
        return false;
    }
    if (src_path && src_path[0]) {
        fdelete_by_name(src_path);
        f_free_cache(codex_sd_root_path());
    }
    return true;
}

static bool rename_close(FILE *f, const char *name, bool *moved)
{
    int renamed = frename(f,name);
    *moved = renamed == 0;
    int closed = fclose(f);
    int synced = f_free_cache(codex_sd_root_path());
    if (renamed || closed || synced)
        snprintf(result, sizeof(result), "ERR rename %s %d %d %d\n", name, renamed, closed, synced);
    return *moved && !closed && !synced;
}

static bool publish_stage(FILE *stage, const char *dest, const char *src_path, bool *moved)
{
    const char *name = strrchr(dest, '/') + 1;
    if (is_83_name(name)) return rename_close(stage, name, moved);
    return copy_close(stage, dest, src_path, moved);
}

static bool matches_file(const char *path, uint32_t size, const uint8_t expected[32])
{
    FILE *file = fopen(path,"r");
    if (!file) return false;
    uint8_t actual[32];
    bool ok = flen(file) == size && digest(file,size,actual) && !memcmp(actual,expected,32);
    return fclose(file) == 0 && ok;
}

/* Keep recovery information per asset. The short FAT name is only an index:
 * always check the complete name and record CRC before acting on a backup.
 * A legacy CD_SYNC.BAK has no owner and is never touched. */
typedef struct {
    uint32_t magic, old_size, new_size;
    char name[32];
    uint8_t old_sha[32], new_sha[32];
    uint32_t crc;
} recovery_t;

typedef struct { char bak[96], txn[96]; } recovery_paths_t;

static void recovery_paths(const char *path, recovery_paths_t *p)
{
    const char *name = strrchr(path, '/') + 1;
    unsigned key = workspace_cdc_crc32(name, strlen(name));
    snprintf(p->bak, sizeof(p->bak), "%.*s%08x.BAK", (int)(name-path), path, key);
    snprintf(p->txn, sizeof(p->txn), "%.*s%08x.TXN", (int)(name-path), path, key);
}

static bool cleanup(const recovery_paths_t *p, bool backup)
{
    if ((backup && (fdelete_by_name(p->bak) || f_free_cache(codex_sd_root_path()))) ||
        fdelete_by_name(p->txn) || f_free_cache(codex_sd_root_path())) {
        strcpy(result, "ERR cleanup\n");
        return false;
    }
    return true;
}

static bool read_record(FILE *f, recovery_t *r)
{
    bool ok = flen(f) == sizeof(*r) && fread(r, 1, sizeof(*r), f) == sizeof(*r);
    return !fclose(f) && ok && r->magic == 0x43445431 &&
           r->crc == workspace_cdc_crc32(r, offsetof(recovery_t, crc)) &&
           r->name[sizeof(r->name)-1] == 0 &&
           r->old_size <= MAX_BYTES && r->new_size && r->new_size <= MAX_BYTES;
}

/* Infer the phase from verified contents, including a partially copied backup.
 * Unknown files stay intact. No deletion until a complete version is readable. */
static bool recover_previous(const char *path, const recovery_paths_t *p)
{
    FILE *bak = fopen(p->bak, "r");
    bool has_backup = bak != NULL;
    if (bak && fclose(bak)) return false;
    FILE *txn = fopen(p->txn, "r");
    if (!txn) return !has_backup;
    const char *name = strrchr(path, '/') + 1;
    recovery_t r;
    if (!read_record(txn, &r) || strcmp(name, r.name)) return false;
    FILE *dest = fopen(path, "r");
    if (dest) {
        if (fclose(dest)) return false;
        if (!matches_file(path, r.old_size, r.old_sha)) {
            if (!matches_file(path, r.new_size, r.new_sha)) return false;
            job.changed = true;
        }
        return cleanup(p, has_backup);
    }
    if (!has_backup || !matches_file(p->bak, r.old_size, r.old_sha)) return false;
    FILE *restore = fopen(p->bak, "r");
    bool moved;
    if (!restore || !publish_stage(restore, path, p->bak, &moved)) return false;
    job.changed = true;
    return matches_file(path, r.old_size, r.old_sha) && cleanup(p, false);
}

/* Flush and read back the intent before creating the backup. WL83 FAT cannot
 * always rename a published file, so verify the copy before removing the old one. */
static bool save_previous(FILE *old, const recovery_paths_t *p)
{
    recovery_t r = { .magic = 0x43445431, .new_size = xfer.size };
    strcpy(r.name, strrchr(xfer.dest, '/') + 1);
    memcpy(r.new_sha, xfer.sha, 32);
    long size = flen(old);
    bool ok = size >= 0 && size <= MAX_BYTES && digest(old, size, r.old_sha);
    if (fclose(old) || !ok) { strcpy(result, "ERR backup_read\n"); return false; }
    r.old_size = size;
    r.crc = workspace_cdc_crc32(&r, offsetof(recovery_t, crc));
    FILE *txn = fopen(p->txn, "w+");
    if (!txn) { strcpy(result, "ERR journal\n"); return false; }
    ok = fwrite(&r, 1, sizeof(r), txn) == sizeof(r);
    if (fclose(txn) || f_free_cache(codex_sd_root_path())) ok = false;
    recovery_t check;
    if (!ok || !(txn = fopen(p->txn, "r")) || !read_record(txn, &check) ||
        memcmp(&check, &r, sizeof(r))) {
        fdelete_by_name(p->txn);
        f_free_cache(codex_sd_root_path());
        strcpy(result, "ERR journal\n");
        return false;
    }

    old = fopen(xfer.dest, "r");
    if (!old) { strcpy(result, "ERR backup_read\n"); return false; }
    FILE *backup = fopen(p->bak, "w+");
    if (!backup) { fclose(old); strcpy(result, "ERR backup_open\n"); return false; }
    for (long left = size; left > 0; ) {
        unsigned n = left < (long)sizeof(scratch) ? (unsigned)left : sizeof(scratch);
        if (atomic_read(&cancelled) || (size_t)fread(scratch, 1, n, old) != n ||
            (size_t)fwrite(scratch, 1, n, backup) != n) {
            ok = false;
            break;
        }
        left -= n;
    }
    if (fclose(old)) ok = false;
    if (fclose(backup)) ok = false;
    if (f_free_cache(codex_sd_root_path()) || !ok || !matches_file(p->bak, size, r.old_sha)) {
        strcpy(result, "ERR backup_copy\n");
        return false;
    }
    if (fdelete_by_name(xfer.dest)) { strcpy(result, "ERR remove_old\n"); return false; }
    return true;
}

static void stage_path(char out[96], const char *rel)
{
    size_t parent = strrchr(rel,'/') - rel + 1;
    snprintf(out,96,"%s%.*sCD_SYNC.TMP",codex_sd_root_path(),(int)parent,rel);
}

static void stat_file(bool partial)
{
    char path[96];
    snprintf(path, sizeof(path), "%s%s", codex_sd_root_path(), job.path);
    if (partial) {
        if (!strcmp(job.path,"FW")) snprintf(path,sizeof(path),"%sFX62USB.TMP",codex_sd_root_path());
        else stage_path(path,job.path);
    } else {
        recovery_paths_t paths;
        recovery_paths(path, &paths);
        strcpy(result, "ERR backup_exists\n");
        if (!recover_previous(path, &paths)) return;
    }
    FILE *f = fopen(path, "r");
    if (!f) { strcpy(result, "TF STAT MISSING\n"); return; }
    long size = flen(f);
    uint8_t hash[32];
    bool ok = size >= 0 && size <= MAX_BYTES && digest(f, size, hash);
    if (fclose(f)) ok = false;
    if (!ok) { strcpy(result,"ERR io\n"); return; }
    unsigned off = snprintf(result, sizeof(result), "TF STAT OK %lu ", (unsigned long)size);
    for (unsigned i = 0; i < 32; ++i) {
        result[off++] = hex[hash[i] >> 4];
        result[off++] = hex[hash[i] & 15];
    }
    strcpy(result+off,"\n");
}

static void commit_file(void)
{
    strcpy(result,"ERR io\n");
    if (!xfer.file || xfer.generation != job.generation || xfer.offset != xfer.size) {
        strcpy(result,"ERR incomplete\n"); return;
    }
    int close_rc = fclose(xfer.file);
    xfer.file = NULL;
    if (close_rc || f_free_cache(codex_sd_root_path())) { strcpy(result,"ERR stage_flush\n"); return; }
    if (xfer.direct) {
        /* Missing long-filename target was streamed directly; verify once on SD card. */
        if (!matches_file(xfer.dest, xfer.size, xfer.sha)) {
            fdelete_by_name(xfer.dest);
            f_free_cache(codex_sd_root_path());
            xfer.tmp[0] = 0;
            strcpy(result, "ERR checksum\n");
            return;
        }
        xfer.tmp[0] = 0;
        job.changed = true;
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        msleep(1);
#endif
        strcpy(result, "TF COMMITTED\n");
        return;
    }
    FILE *stage = fopen(xfer.tmp,"r");
    if (!stage) { strcpy(result,"ERR stage_open\n"); return; }
    uint8_t hash[32];
    if (flen(stage) != xfer.size || !digest(stage,xfer.size,hash) || memcmp(hash,xfer.sha,32)) {
        fclose(stage); strcpy(result,"ERR checksum\n"); return;
    }
    if (fclose(stage)) { strcpy(result,"ERR stage_close\n"); return; }
    recovery_paths_t paths;
    recovery_paths(xfer.dest, &paths);
    strcpy(result, "ERR backup_exists\n");
    if (!recover_previous(xfer.dest, &paths)) return;
    FILE *old = fopen(xfer.dest,"r");
    bool saved = old != NULL, moved = false;
    if (old && !save_previous(old, &paths)) return;
    stage = fopen(xfer.tmp,"r");
    if (!stage) strcpy(result,"ERR stage_reopen\n");
    if (stage && publish_stage(stage,xfer.dest,xfer.tmp,&moved)) {
        job.changed = true;
        if (!matches_file(xfer.dest,xfer.size,xfer.sha)) {
            strcpy(result,saved ? "ERR backup_exists\n" : "ERR checksum\n");
            return;
        }
        if (saved && !cleanup(&paths, true)) return;
        strcpy(result,"TF COMMITTED\n");
        return;
    }
    if (moved) job.changed = true;
    if (saved && !moved) {
        if (!recover_previous(xfer.dest, &paths)) strcpy(result, "ERR backup_exists\n");
        else job.changed = false; /* rollback completed under the same lock */
    }
}

static void write_chunk(void)
{
    if (workspace_cdc_crc32(job.chunk, job.length) != job.crc) {
        strcpy(result, "ERR checksum\n");
        return;
    }
    if (!xfer.file || xfer.generation != job.generation ||
        job.length > xfer.size - xfer.offset ||
        (size_t)fwrite(job.chunk, 1, job.length, xfer.file) != job.length) {
        discard();
        strcpy(result, "ERR io\n");
        return;
    }
    xfer.offset += job.length;
    job.next_offset = xfer.offset;
    snprintf(result, sizeof(result), "TF OK %u\n", xfer.offset);
}

static void close_upload(bool keep)
{
    if (keep && xfer.resumable && !xfer.direct) {
        workspace_tf_sync_on_unmount();
        f_free_cache(codex_sd_root_path());
    } else discard();
}

static uint32_t format_key, offered_key, offered_session;
extern void workspace_sd0_card_job(char *, unsigned, uint32_t);
extern bool workspace_sd0_fat32_locked(void);
static void run_job(int kind)
{
    tf_touch_activity();
    wait_mjpg_idle();
    if (kind == CARD_CHECK || kind == CARD_FORMAT) {
        if (atomic_read(&cancelled)) strcpy(result,"TF ABORTED\n");
        else workspace_sd0_card_job(result,sizeof(result),kind == CARD_FORMAT ? format_key : 0);
        offered_key = 0;
        if (kind == CARD_CHECK && !strncmp(result,"TF CARD ",8)) {
            const char *token = strrchr(result,' ');
            if (token && strlen(token+1)==9 && sscanf(token+1,"%8x",&offered_key)==1)
                offered_session = job.session;
        }
        return;
    }
    if (!lock_card(job.generation)) { strcpy(result,"ERR no_sd\n"); return; }
    if (!workspace_sd0_fat32_locked()) {
        codex_sd0_font_unlock();
        strcpy(result,"ERR not_fat32\n");
        return;
    }
    if (kind == WRITE_CHUNK && !atomic_read(&cancelled)) write_chunk();
    if ((kind == STAT || kind == PART) && !atomic_read(&cancelled)) stat_file(kind == PART);
    if (kind == SPACE && !atomic_read(&cancelled)) {
        uint32_t kib = 0;
        if (fget_free_space(codex_sd_root_path(), &kib)) strcpy(result,"ERR space\n");
        else snprintf(result,sizeof(result),"TF SPACE %u\n",(unsigned)kib);
    }
    if (kind == COMMIT && !atomic_read(&cancelled)) commit_file();
    if (kind == DELETE && !atomic_read(&cancelled)) {
        char path[96];
        snprintf(path, sizeof(path), "%s%s", codex_sd_root_path(), job.path);
        FILE *f = fopen(path, "r");
        if (f) {
            fclose(f);
            if (fdelete_by_name(path) || f_free_cache(codex_sd_root_path())) strcpy(result, "ERR io\n");
            else { job.changed = true; strcpy(result, "TF DELETED\n"); }
        } else {
            strcpy(result, "TF DELETED\n");
        }
    }
    if ((kind == COMMIT || atomic_read(&cancelled)) && xfer.generation == job.generation)
        close_upload(kind != COMMIT && atomic_read(&cancelled) == 2);
    if (atomic_read(&cancelled)) strcpy(result,"TF ABORTED\n");
    codex_sd0_font_unlock();
    tf_touch_activity();
    if (job.changed) codex_sd0_bump_generation();
}

#if defined(CONFIG_CHIPMOE_TF_SYNC)
static void worker(void *unused)
{
    (void)unused;
    for (;;) {
        os_sem_pend(&wake,0);
        run_job(atomic_read(&state));
        atomic_set(&state,DONE);
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        extern void codex_link_handshake_tick(void);
        codex_link_handshake_tick();
#endif
    }
}
#endif

void workspace_tf_sync_start(void)
{
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    ready = !os_sem_create(&wake,0) && !thread_fork("workspace_tf_io",10,3072,0,NULL,worker,NULL);
#else
    ready = 1;
#endif
}

static void schedule(int kind, const char *path, unsigned session)
{
    job.next_offset = 0;
    job.changed = false;
    job.session = session;
    job.generation = codex_sd0_generation();
    if (path) strcpy(job.path,path);
    atomic_set(&cancelled,0);
    atomic_set(&state,kind);
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    os_sem_post(&wake);
#else
    run_job(kind);
    atomic_set(&state,DONE);
    workspace_tf_sync_poll(session);
#endif
}

bool workspace_tf_format_allowed(uint32_t key, unsigned session)
{
    return ready && key && !workspace_tf_sync_busy() && !upload.generation &&
           offered_session == session && offered_key == key;
}

void workspace_tf_confirm_format(uint32_t key, unsigned session)
{
    if (!workspace_tf_format_allowed(key,session)) { reply("ERR busy\n"); return; }
    offered_key = 0;
    format_key = key;
    schedule(CARD_FORMAT,NULL,session);
}

static void stop_upload(bool keep)
{
    int busy = atomic_read(&state);
    upload.generation = 0;
    if (busy != IDLE && busy != DONE) { atomic_set(&cancelled,keep ? 2 : 1); return; }
    uint32_t gen = codex_sd0_generation();
    if (lock_card(gen)) {
        if (xfer.generation == gen) close_upload(keep);
        codex_sd0_font_unlock();
    }
}

static void finish_abort(void)
{
    free(job.chunk);
    job.chunk = NULL;
    upload.generation = 0;
    atomic_set(&state,IDLE);
    stop_upload(false);
}

void workspace_tf_sync_poll(unsigned session)
{
    if (atomic_read(&state) != DONE) return;
    /* The worker may finish after ABORT reads state but before it sees cancellation. */
    if (atomic_read(&cancelled) == 1) {
        finish_abort();
        if (job.session == session) reply("TF ABORTED\n");
        return;
    }
    if (job.chunk) {
        free(job.chunk);
        job.chunk = NULL;
        if (job.next_offset && job.session == session) upload.offset = job.next_offset;
        else if (strcmp(result, "ERR checksum\n")) upload.generation = 0;
    }
    if (job.session == session) reply(result);
    atomic_set(&state,IDLE);
}

void workspace_tf_sync_abort(void) { stop_upload(false); }
void workspace_tf_sync_disconnect(void) { stop_upload(true); }

static void begin(const char *rel, unsigned size, const uint8_t sha[32], unsigned session,
                  bool resumable, unsigned offset)
{
    tf_touch_activity();
    wait_mjpg_idle();
    uint32_t gen = codex_sd0_generation();
    if (!lock_card(gen)) { reply("ERR no_sd\n"); return; }
    if (!workspace_sd0_fat32_locked()) {
        codex_sd0_font_unlock();
        reply("ERR not_fat32\n");
        return;
    }
    char tmp[sizeof(xfer.tmp)];
    stage_path(tmp,rel);
    if (offset && xfer.file && xfer.resumable && !strcmp(xfer.tmp,tmp))
        close_upload(true);
    else
        discard();
    const char *root = codex_sd_root_path();
    /* JL FAT fopen(w+) creates missing parents from the full path.
     * Repeated fmk_dir calls can create duplicate FAT root entries. */
    snprintf(xfer.dest,sizeof(xfer.dest),"%s%s",root,rel);
    strcpy(xfer.tmp,tmp);
    xfer.resumable = resumable;
    xfer.direct = false;
    if (offset) {
        xfer.file = fopen(xfer.tmp,"r+");
        if (!xfer.file || flen(xfer.file) != offset || fseek(xfer.file,offset,SEEK_SET)) {
            workspace_tf_sync_on_unmount();
            upload.generation = 0;
            codex_sd0_font_unlock();
            reply("ERR offset\n");
            return;
        }
    } else {
        const char *base = strrchr(xfer.dest, '/') + 1;
        if (!is_83_name(base)) {
            recovery_paths_t rp;
            recovery_paths(xfer.dest, &rp);
            FILE *ex = fopen(xfer.dest, "r");
            FILE *bk = ex ? NULL : fopen(rp.bak, "r");
            FILE *tx = (ex || bk) ? NULL : fopen(rp.txn, "r");
            if (!ex && !bk && !tx) {
                xfer.direct = true;
                strcpy(xfer.tmp, xfer.dest);
            }
            if (ex) fclose(ex);
            if (bk) fclose(bk);
            if (tx) fclose(tx);
        }
        fdelete_by_name(xfer.tmp);
        xfer.file = fopen(xfer.tmp,"w+");
    }
    xfer.offset = offset;
    xfer.size = size;
    xfer.generation = gen;
    memcpy(xfer.sha,sha,32);
    bool ok = xfer.file != NULL;
    upload.generation = ok ? gen : 0;
    upload.size = size;
    upload.offset = offset;
    upload.session = session;
    if (!ok) discard();
    codex_sd0_font_unlock();
    reply(ok ? "TF BEGIN OK\n" : "ERR io\n");
}

uint32_t workspace_cdc_crc32(const void *data, size_t length)
{
    static uint32_t table[256];
    static bool init;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (unsigned bit = 0; bit < 8; ++bit)
                c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
            table[i] = c;
        }
        init = true;
    }
    const uint8_t *p = data;
    uint32_t crc = ~0u;
    while (length--) crc = (crc >> 8) ^ table[(crc ^ *p++) & 0xffu];
    return ~crc;
}

/* Takes ownership of the USB staging buffer, including on errors. */
void workspace_tf_sync_submit_chunk(uint8_t *data, size_t length, uint32_t crc)
{
    if (atomic_read(&state) != IDLE || !data || !length || length > WORKSPACE_TF_CHUNK_MAX) {
        free(data);
        reply("ERR chunk\n");
        return;
    }
    job.chunk = data;
    job.length = length;
    job.crc = crc;
    schedule(WRITE_CHUNK, NULL, upload.session);
}

static bool number(const char *s, unsigned base, unsigned *value)
{
    unsigned n = 0, digits = 0;
    for (; *s; ++s) {
        const char *d = strchr(hex,*s);
        if (!d || ++digits > 10) return false;
        unsigned digit = (unsigned)(d - hex);
        if (digit >= base || n > (UINT32_MAX-digit)/base) return false;
        n = n*base + digit;
    }
    *value = n;
    return digits != 0;
}

size_t workspace_tf_sync_command(const char *cmd, unsigned session, uint32_t *crc)
{
    if (!ready) { reply("ERR unavailable\n"); return 0; }
    tf_touch_activity();
    int busy = atomic_read(&state);
    if (!strcmp(cmd,"TF ABORT")) {
        if (busy != IDLE && busy != DONE) {
            upload.generation = 0;
            atomic_set(&cancelled,1);
        } else {
            if (busy == DONE) finish_abort();
            else stop_upload(false);
            reply("TF ABORTED\n");
        }
    } else if (busy != IDLE) reply("ERR busy\n");
    else if (!strcmp(cmd,"TF CARD")) {
        if (upload.generation) reply("ERR busy\n");
        else schedule(CARD_CHECK,NULL,session);
    }
    else if (!strcmp(cmd,"TF INFO")) {
        bool mounted = lock_card(codex_sd0_generation());
        if (mounted) codex_sd0_font_unlock();
        char line[32];
        snprintf(line, sizeof(line), "TF INFO 1 %u %d\n", (unsigned)WORKSPACE_TF_CHUNK_MAX, mounted ? 1 : 0);
        reply(line);
    } else if (!strcmp(cmd,"TF SPACE")) {
        schedule(SPACE,NULL,session);
    } else if (!strncmp(cmd,"TF DEL ",7)) {
        if (upload.generation) reply("ERR busy\n");
        else if (workspace_tf_sync_valid_path(cmd+7)) schedule(DELETE,cmd+7,session);
        else reply("ERR path\n");
    } else if (!strncmp(cmd,"TF PART ",8)) {
        if (upload.generation) reply("ERR busy\n");
        else if (!strcmp(cmd+8,"FW") || workspace_tf_sync_valid_path(cmd+8)) schedule(PART,cmd+8,session);
        else reply("ERR path\n");
    } else if (!strncmp(cmd,"TF STAT ",8)) {
        if (workspace_tf_sync_valid_path(cmd+8)) schedule(STAT,cmd+8,session);
        else reply("ERR path\n");
    } else if (!strcmp(cmd,"TF COMMIT")) {
        upload.generation = 0;
        schedule(COMMIT,NULL,session);
    } else if (!strncmp(cmd,"TF BEGIN ",9) || !strncmp(cmd,"TF START ",9)) {
        bool resume = cmd[3] == 'S';
        char path[61], size_s[11], sha_s[65], offset_s[11], extra;
        unsigned size, offset = 0;
        uint8_t sha[32];
        int count = sscanf(cmd+9,"%60s %10s %64s %10s %c",path,size_s,sha_s,offset_s,&extra);
        if (count != (resume ? 4 : 3) || (resume && !number(offset_s,10,&offset)) ||
            !number(size_s,10,&size) || !size || size > MAX_BYTES || offset > size ||
            strlen(sha_s) != 64 || strspn(sha_s,hex) != 64) reply("ERR parameter\n");
        else if (!workspace_tf_sync_valid_path(path)) reply("ERR path\n");
        else {
            for (unsigned i=0;i<32;++i) sha[i]=(strchr(hex,sha_s[i*2])-hex)*16+(strchr(hex,sha_s[i*2+1])-hex);
            begin(path,size,sha,session,resume,offset);
        }
    } else if (!strncmp(cmd,"TF CHUNK ",9)) {
        char a[11], b[11], c[9], extra;
        unsigned off, len, checksum;
        if (sscanf(cmd+9,"%10s %10s %8s %c",a,b,c,&extra) == 3 && number(a,10,&off) &&
            number(b,10,&len) && number(c,16,&checksum) && len && len <= WORKSPACE_TF_CHUNK_MAX &&
            upload.generation && upload.generation == codex_sd0_generation() &&
            session == upload.session && off == upload.offset && len <= upload.size-off) {
            *crc = checksum;
            return len;
        }
        reply("ERR chunk\n");
    } else reply("ERR command or job\n");
    return 0;
}
