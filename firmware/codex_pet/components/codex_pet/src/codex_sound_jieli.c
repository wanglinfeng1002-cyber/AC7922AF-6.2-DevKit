/* 四项提示音队列和去重间隔与 ESP32 原版一致。
 *
 * 🔊 播放后端: 杰理 jlstream 的提示音播放器 (audio/interface/player/tone_player.c)。
 * 本 SDK 没有 "audio_server" 服务 (media.a 里不存在该字符串), 早先用
 * server_open("audio_server", "dec") 的写法永远拿不到解码器, 板子从未出过声;
 * stream.bin 里也没有 "music" 流程, music_file_play 同样走不通。资源区里的
 * MP3 由 play_tone_file_callback() 经 "tone" 流程 (PIPELINE_UUID_TONE_NORMAL,
 * stream.bin 中存在) 解码到 DAC, 文件路径相对 mnt/sdfile/res/。
 */
#include "codex_sound.h"
#include "system/includes.h"
#include "app_config.h"
#include "jlstream.h"
#include "tone_player.h"
#include "fs/resfile.h"
#include "audio_config.h"
#include "media/audio_def.h"
#include "esp_timer.h"
#include "device/gpio.h"
#include "syscfg/syscfg_id.h"
#include "user_cfg_id.h"

#define SOUND_QUEUE_DEPTH 4
/* tone_player 会自动加上 FLASH_RES_PATH ("mnt/sdfile/res/") 前缀。 */
#define SOUND_ROOT "cfg/"
static const char *const sound_files[CODEX_SOUND_COUNT] = {
    [CODEX_SOUND_CONNECT] = SOUND_ROOT "popup.mp3",
    [CODEX_SOUND_MESSAGE] = SOUND_ROOT "popup.mp3",
    [CODEX_SOUND_WORKING] = SOUND_ROOT "vibration.mp3",
    [CODEX_SOUND_SUCCESS] = SOUND_ROOT "success.mp3",
    [CODEX_SOUND_ERROR] = SOUND_ROOT "exclamation.mp3",
    [CODEX_SOUND_AVATAR] = SOUND_ROOT "popup.mp3",
    [CODEX_SOUND_LOW_QUOTA] = SOUND_ROOT "low_battery.mp3",
};
static OS_MUTEX sound_mutex;
static bool sound_started, stop_requested, player_finished;
static bool sound_enabled = true;
static int sound_volume_pct = -1;
static int saved_volume_pct = -1;
static unsigned sound_generation, queue_head, queue_count;
static codex_sound_id_t sound_queue[SOUND_QUEUE_DEPTH];
static int64_t last_play_us[CODEX_SOUND_COUNT];
static int sound_pid;
/* 自检计数, 只在 diag 里读 */
static unsigned stat_plays, stat_play_errors, stat_finished;
static int stat_last_error, stat_last_event;
static int64_t stat_play_started_us;
static int stat_last_play_ms;   /* 最近一次播放从启动到结束回调的毫秒数 */
static char stat_stream[240] = "no-player";

static size_t append_fmt(char *dst, size_t cap, size_t used, const char *fmt, ...)
{
    if (!dst || used >= cap) return used;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(dst + used, cap - used, fmt, args);
    va_end(args);
    if (n <= 0) return used;
    return (size_t)n >= cap - used ? cap - 1 : used + (size_t)n;
}

/* 仅在持有播放器生命周期的 sound_task 线程内采样流状态，避免跨线程遍历已销毁链表。 */
static void update_stream_snapshot(void)
{
    char buf[sizeof(stat_stream)];
    struct tone_player *player = tone_player_get_first();
    struct jlstream *stream = player ? player->stream : NULL;
    if (!stream) {
        strlcpy(buf, player ? "player-without-stream" : "no-player", sizeof(buf));
    } else {
        size_t used = append_fmt(buf, sizeof(buf), 0, "st=%u run=%u thr=%u:",
                                 (unsigned)stream->state, (unsigned)stream->thread_run,
                                 (unsigned)stream->thread_num);
        for (struct stream_thread *t = stream->thread; t && used + 1 < sizeof(buf); t = t->next) {
            used = append_fmt(buf, sizeof(buf), used, "[%s%s]",
                              t->name, t->start ? "+" : "-");
        }
        struct stream_node *node = stream->snode ? &stream->snode->node : NULL;
        for (int hop = 0; node && hop < 8 && used + 1 < sizeof(buf); ++hop) {
            used = append_fmt(buf, sizeof(buf), used, " %s(%04x)=%x",
                              node->adapter && node->adapter->name ? node->adapter->name : "?",
                              (unsigned)node->uuid, (unsigned)node->state);
            struct stream_iport *next = node->oport ? node->oport->next : NULL;
            node = next ? next->node : NULL;
        }
    }
    os_mutex_pend(&sound_mutex, 0);
    strlcpy(stat_stream, buf, sizeof(stat_stream));
    os_mutex_post(&sound_mutex);
}

static int64_t min_interval_us(codex_sound_id_t sound)
{
    switch (sound) {
    case CODEX_SOUND_WORKING: return 10000000LL;
    case CODEX_SOUND_LOW_QUOTA: return 60000000LL;
    case CODEX_SOUND_CONNECT: return 1500000LL;
    default: return 800000LL;
    }
}

/* 提示音播放器回调在创建播放器的任务消息队列中执行，不在这里排下一首。
 * 正常播完先收到 END、释放时再收到 STOP; 中止或失败只收到 STOP。两者都当作结束。 */
static int sound_event(void *priv, enum stream_event event)
{
    stat_last_event = (int)event;
    if (event != STREAM_EVENT_END && event != STREAM_EVENT_STOP) return 0;
    os_mutex_pend(&sound_mutex, 0);
    ++stat_finished;
    if ((unsigned)(uintptr_t)priv == sound_generation) {
        player_finished = true;
        if (event == STREAM_EVENT_END) {
            stat_last_play_ms = (int)((esp_timer_get_time() - stat_play_started_us) / 1000);
        }
    }
    os_mutex_post(&sound_mutex);
    return 0;
}

static void sound_task(void *priv)
{
    (void)priv;
    bool playing = false;
    int msg[16];
    for (;;) {
        /* jlstream_set_callback 绑定当前任务；必须消费 Q_CALLBACK，才能
         * 收到 START/END/STOP 并释放播放器。只等信号量会永久卡在 playing。 */
        os_taskq_pend_timeout(msg, ARRAY_SIZE(msg), 10);
        os_mutex_pend(&sound_mutex, 0);
        bool stop = stop_requested || !sound_enabled;
        bool finished = player_finished;
        stop_requested = player_finished = false;
        /* 静音或中止: 提升代次, 之后迟到的 END/STOP 回调一律作废 */
        if (stop && playing) ++sound_generation;
        os_mutex_post(&sound_mutex);
        if (stop && playing) {
            tone_player_stop();   /* 同步触发 STOP 回调, 不能持锁调用 */
            playing = false;
            update_stream_snapshot();
        }
        if (finished) {
            playing = false;
            update_stream_snapshot();
        }
        if (playing) {
            update_stream_snapshot();
            continue;
        }
        os_mutex_pend(&sound_mutex, 0);
        bool pending = sound_enabled && queue_count;
        codex_sound_id_t sound = CODEX_SOUND_MESSAGE;
        unsigned generation = sound_generation;
        if (pending) {
            sound = sound_queue[queue_head];
            queue_head = (queue_head + 1) % SOUND_QUEUE_DEPTH;
            --queue_count;
            generation = ++sound_generation;
        }
        os_mutex_post(&sound_mutex);
        if (!pending) continue;
        stat_play_started_us = esp_timer_get_time();
        int err = play_tone_file_callback(sound_files[sound], (void *)(uintptr_t)generation, sound_event);
        if (err) {
            ++stat_play_errors;
            stat_last_error = err;
            update_stream_snapshot();
            printf("[提示音] 启动播放失败：%s (%d)\n", sound_files[sound], err);
            continue;
        }
        ++stat_plays;
        playing = true;
        update_stream_snapshot();
    }
}

int codex_sound_start(void)
{
    if (sound_started) return 0;
    if (os_mutex_create(&sound_mutex)) return -1;
    uint8_t stored;
    if (syscfg_read(CFG_CODEX_PROMPT_VOLUME, &stored, sizeof(stored)) == (int)sizeof(stored) &&
        stored <= 100) {
        saved_volume_pct = stored;
        codex_sound_set_volume_percent(stored);
        printf("[提示音] 已恢复音量 %u%%\n", (unsigned)stored);
    }
    if (thread_fork("codex_sound", 21, 1536, 128, &sound_pid, sound_task, NULL)) return -1;
    sound_started = true;
    printf("[提示音] 播放任务已启动，队列四项，后端 tone_player\n");
    return 0;
}

void codex_sound_play(codex_sound_id_t sound)
{
    /* codex_sound_id_t 是无符号枚举, "sound < 0" 恒为假, 只能查上界。 */
    if (!sound_started || sound >= CODEX_SOUND_COUNT) return;
    int64_t now = esp_timer_get_time();
    os_mutex_pend(&sound_mutex, 0);
    if (sound_enabled && (!last_play_us[sound] || now - last_play_us[sound] >= min_interval_us(sound))) {
        last_play_us[sound] = now;
        if (queue_count < SOUND_QUEUE_DEPTH) {
            sound_queue[(queue_head + queue_count) % SOUND_QUEUE_DEPTH] = sound;
            ++queue_count;
        } else printf("[提示音] 队列已满，丢弃音效编号：%d\n", sound);
    }
    os_mutex_post(&sound_mutex);
    os_taskq_post_msg("codex_sound", 1, 0);
}

void codex_sound_get_diag(codex_sound_diag_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->started = sound_started;
    out->enabled = codex_sound_is_enabled();
    out->running = sound_started && tone_player_runing();
    if (sound_started) {
        os_mutex_pend(&sound_mutex, 0);
        out->queue = queue_count;
        os_mutex_post(&sound_mutex);
    }
    out->plays = stat_plays;
    out->play_errors = stat_play_errors;
    out->finished = stat_finished;
    out->last_error = stat_last_error;
    out->last_event = stat_last_event;
    out->last_play_ms = stat_last_play_ms;
    out->tone_pipeline = jlstream_event_notify(STREAM_EVENT_GET_PIPELINE_UUID, (int)"tone");
    out->file_size = -1;
    RESFILE *file = resfile_open("mnt/sdfile/res/" SOUND_ROOT "popup.mp3");
    if (file) {
        struct resfile_attrs attrs = {0};
        out->file_size = resfile_get_attrs(file, &attrs) == 0 ? (int)attrs.fsize : -2;
        resfile_close(file);
    }
    out->volume = app_audio_get_volume(APP_AUDIO_STATE_WTONE);
    /* 系统当前状态在空闲时给出 100，不能作为提示音音量的分母。 */
    out->volume_max = app_audio_volume_max_query(SysVol_TONE);
    out->pa_auto_mute = TCFG_AUDIO_DAC_PA_MUTE_EN;
    out->pa_port = TCFG_AUDIO_DAC_PA_MUTE_PORT;
    out->pa_mute_level = TCFG_AUDIO_DAC_PA_MUTE_LEVEL;
    out->pa_level = TCFG_AUDIO_DAC_PA_MUTE_PORT == -1 ? -1 :
                    gpio_read(TCFG_AUDIO_DAC_PA_MUTE_PORT);

    /* 从 sound_task 维护的快照中加锁读取流状态，避免跨线程无锁访问动态流链表。 */
    if (sound_started) {
        os_mutex_pend(&sound_mutex, 0);
        strlcpy(out->stream, stat_stream, sizeof(out->stream));
        os_mutex_post(&sound_mutex);
    } else {
        strlcpy(out->stream, "no-player", sizeof(out->stream));
    }
}

void codex_sound_set_enabled(bool enabled)
{
    if (!sound_started) { sound_enabled = enabled; return; }
    os_mutex_pend(&sound_mutex, 0);
    sound_enabled = enabled;
    if (!enabled) {
        queue_count = queue_head = 0;
        stop_requested = true;
    }
    os_mutex_post(&sound_mutex);
    os_taskq_post_msg("codex_sound", 1, 0);
}

bool codex_sound_is_enabled(void)
{
    if (!sound_started) return sound_enabled;
    os_mutex_pend(&sound_mutex, 0);
    bool enabled = sound_enabled;
    os_mutex_post(&sound_mutex);
    return enabled;
}

bool codex_sound_toggle_enabled(void)
{
    bool enabled = !codex_sound_is_enabled();
    codex_sound_set_enabled(enabled);
    return enabled;
}

int codex_sound_get_volume_percent(void)
{
    if (!codex_sound_is_enabled()) return 0;
    if (sound_volume_pct >= 0) return sound_volume_pct;
    int vmax = app_audio_volume_max_query(SysVol_TONE);
    int vcur = app_audio_get_volume(APP_AUDIO_STATE_WTONE);
    if (vmax <= 0) return 75;
    int pct = (vcur * 100 + vmax / 2) / vmax;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    sound_volume_pct = pct;
    return pct;
}

void codex_sound_set_volume_percent(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (percent == 0) {
        codex_sound_set_enabled(false);
        return;
    }
    sound_volume_pct = percent;
    int vmax = app_audio_volume_max_query(SysVol_TONE);
    if (vmax <= 0) vmax = 100;
    s16 target = (s16)((percent * vmax + 50) / 100);
    if (target < 1) target = 1;
    if (target > vmax) target = (s16)vmax;
    app_audio_set_volume(APP_AUDIO_STATE_WTONE, target, 1);
    codex_sound_set_enabled(true);
}

void codex_sound_save_volume_percent(void)
{
    uint8_t percent = (uint8_t)codex_sound_get_volume_percent();
    if (percent == saved_volume_pct) return;
    int ret = syscfg_write(CFG_CODEX_PROMPT_VOLUME, &percent, sizeof(percent));
    if (ret == (int)sizeof(percent)) {
        saved_volume_pct = percent;
        printf("[提示音] 已保存音量 %u%%\n", (unsigned)percent);
    } else {
        printf("[提示音] 音量保存失败 (%d)\n", ret);
    }
}
