/* SPDX-License-Identifier: Apache-2.0
 * GPT娘 TF 卡裸 MJPEG 硬件解码播放器 (AC7922AF / WL83)
 *
 * 复用 AC7922AF_5IN_ChipMoe 的 TF 卡素材 (chipmoe/gpt/*.mjpg, 360x360 @ 12fps):
 *   - 后台低优先级任务 (prio 11) 顺序读取裸 MJPEG 流 (FFD8..FFD9)
 *   - 调用硬件 JPEG 解码器 (jpeg_decode_one_image) 输出 YUV420
 *   - 查表法 YUV420 -> RGB565 写入 32 字节对齐双缓冲并刷回 DDR (DcuFlushRegion)
 *   - LVGL 10ms 定时器将就绪缓冲切换至 lv_image 并失效重绘
 *   - 支持待机 5 态自动轮播 + 拔卡/开机延迟挂载自动重试恢复
 */

#include "app_config.h"
#include "system/includes.h"
#include "system/spinlock.h"
#include "os/os_api.h"
#include "asm/jpeg_codec.h"
#include "asm/dcache.h"
#include "lvgl.h"
#include "codex_gpt_mjpg.h"
#include "codex_link.h"
#include "codex_theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GPT_LOG(fmt, ...)   printf("🎬[gpt_mjpg] " fmt "\n", ##__VA_ARGS__)

#define GPT_ANIM_BASE       CONFIG_ROOT_PATH "chipmoe/"
#define GPT_ANIM_DIR        CONFIG_ROOT_PATH "chipmoe/gpt/"
static char s_persona[16] = "gpt";
/* CodeBuddy 等候模型回报期间显示平台图标。人物仅由 TF 卡视频解码。 */
static bool s_waiting_for_model;

#define GPT_FRAME_MAX       (192 * 1024)
#define GPT_READ_CHUNK      (32 * 1024)
#define GPT_TASK_STACK      4096
#define GPT_TASK_PRIO       11
#define GPT_LV_TIMER_MS     8
#define GPT_RETRY_MS        1000
#define GPT_STAT_EVERY      120

extern u32 timer_get_ms(void);
extern int storage_device_ready(void);
extern const char *codex_sd_root_path(void);
extern const lv_font_t *codex_font_small;

static const char *const k_idle_clips[] = {
    "idle_calm",
    "idle_read",
    "idle_glance",
    "idle_tidy",
    "idle_stretch",
};
#define IDLE_CLIP_COUNT (sizeof(k_idle_clips) / sizeof(k_idle_clips[0]))

static DEFINE_SPINLOCK(s_req_lock);
static char              s_req_path[96];
static char              s_req_clip[32];
static volatile u8       s_req_loop = 1;
static volatile u32      s_req_seq = 0;
static volatile u32      s_end_seq = 0;
static volatile u8       s_has_frame = 0;
static volatile u8       s_missing = 0;
static volatile u8       s_sd_ready_at_miss = 0;
static volatile u8       s_wait_persona_frame = 0;
static volatile u32      s_wait_persona_seq = 0;

static lv_obj_t         *s_img = NULL;
static lv_obj_t         *s_hint_label = NULL;
static s8                s_hint_mode = -1;
static char              s_hint_persona[16];
static u32               s_stage_create_ms = 0;
static lv_image_dsc_t    s_dsc[2];
static lv_timer_t       *s_timer = NULL;
static u8               *s_rgb[2];
static u8               *s_rgb_raw[2];
static volatile s8       s_ready_idx = -1;
static volatile s8       s_shown_idx = -1;
static u32               s_notified_seq = 0;
static codex_pet_state_t s_state = CODEX_PET_STATE_IDLE;
static u8                s_idle_idx = 0;
static u8                s_task_started = 0;
static bool              s_listening = false;
static bool              s_online = false;
static bool              s_sleeping = false;
/* 休眠过渡结束后播放最新请求，避免连续消息打断睁眼动作。 */
static bool              s_closed_pose;
static char              s_after_bridge[32];
static int               s_after_bridge_loop;
static bool              s_awaiting_user = false;
static bool              s_override_once = false;
static bool              s_was_failed = false;
static u32               s_last_activity_ms = 0;
static u32               s_await_start_ms = 0;

#define GPT_SLEEP_IDLE_MS   (5u * 60u * 1000u)  /* 5 分钟无新动态自动进入 sleep */
#define GPT_AWAIT_USER_MS   (30u * 1000u)       /* await_user 保持 30 秒后回日常 idle 轮播 */

/* ---------------- 裸 MJPEG 切帧 ---------------- */
struct mjpg_reader {
    FILE *fp;
    u8   *buf;
    u32   len;
    u32   scan;
    u8    eof;
};

static int mjpg_next_frame(struct mjpg_reader *r)
{
    for (;;) {
        u32 i = 0;
        while (i + 1 < r->len && !(r->buf[i] == 0xFF && r->buf[i + 1] == 0xD8)) {
            i++;
        }
        if (i > 0) {
            memmove(r->buf, r->buf + i, r->len - i);
            r->len -= i;
            r->scan = 0;
        }
        u32 s = r->scan > 2 ? r->scan : 2;
        for (; s + 1 < r->len; s++) {
            if (r->buf[s] == 0xFF && r->buf[s + 1] == 0xD9) {
                r->scan = 0;
                return (int)(s + 2);
            }
        }
        r->scan = s;
        if (r->eof) {
            return 0;
        }
        if (r->len + GPT_READ_CHUNK > GPT_FRAME_MAX) {
            GPT_LOG("❌ 单帧超过 %dKB，跳过", GPT_FRAME_MAX / 1024);
            return -1;
        }
        size_t n = fread(r->buf + r->len, 1, GPT_READ_CHUNK, r->fp);
        if (n == 0) {
            r->eof = 1;
        } else {
            r->len += (u32)n;
        }
    }
}

static void mjpg_consume(struct mjpg_reader *r, u32 frame_len)
{
    if (frame_len >= r->len) {
        r->len = 0;
    } else {
        memmove(r->buf, r->buf + frame_len, r->len - frame_len);
        r->len -= frame_len;
    }
    r->scan = 0;
}

static void mjpg_rewind(struct mjpg_reader *r)
{
    fseek(r->fp, 0, SEEK_SET);
    r->len = 0;
    r->scan = 0;
    r->eof = 0;
}

/* ---------------- 查表版 YUV420 -> RGB565 ---------------- */
static s16 s_lut_rv[256], s_lut_gu[256], s_lut_gv[256], s_lut_bu[256];
static u16 s_lut_r[768], s_lut_g[768], s_lut_b[768];
static u8  s_lut_ready = 0;

static void yuv_lut_init(void)
{
    if (s_lut_ready) {
        return;
    }
    for (int i = 0; i < 256; i++) {
        int c = i - 128;
        s_lut_rv[i] = (s16)((359 * c) >> 8);
        s_lut_gu[i] = (s16)((88 * c) >> 8);
        s_lut_gv[i] = (s16)((183 * c) >> 8);
        s_lut_bu[i] = (s16)((454 * c) >> 8);
    }
    for (int i = 0; i < 768; i++) {
        int v = i - 256;
        v = v < 0 ? 0 : (v > 255 ? 255 : v);
        s_lut_r[i] = (u16)((v & 0xF8) << 8);
        s_lut_g[i] = (u16)((v & 0xFC) << 3);
        s_lut_b[i] = (u16)(v >> 3);
    }
    s_lut_ready = 1;
}

static void yuv420_to_rgb565(const u8 *restrict yp, const u8 *restrict up,
                             const u8 *restrict vp, int w, int h,
                             int src_stride, u16 *restrict dst, int dst_stride)
{
    int cw = src_stride >> 1;
    const u16 *LR = s_lut_r + 256;
    const u16 *LG = s_lut_g + 256;
    const u16 *LB = s_lut_b + 256;

    for (int y = 0; y < h; y += 2) {
        const u8 *y0 = yp + (u32)y * src_stride;
        const u8 *y1 = y0 + src_stride;
        const u8 *u = up + (u32)(y >> 1) * cw;
        const u8 *v = vp + (u32)(y >> 1) * cw;
        u16 *d0 = dst + (u32)y * dst_stride;
        u16 *d1 = d0 + dst_stride;
        for (int x = 0; x < w; x += 2) {
            int cu = u[x >> 1];
            int cv = v[x >> 1];
            const u16 *lr = LR + s_lut_rv[cv];
            const u16 *lg = LG - (s_lut_gu[cu] + s_lut_gv[cv]);
            const u16 *lb = LB + s_lut_bu[cu];
            int Y;
            u16 p00, p01, p10, p11;
            Y = y0[x];     p00 = lr[Y] | lg[Y] | lb[Y];
            Y = y0[x + 1]; p01 = lr[Y] | lg[Y] | lb[Y];
            Y = y1[x];     p10 = lr[Y] | lg[Y] | lb[Y];
            Y = y1[x + 1]; p11 = lr[Y] | lg[Y] | lb[Y];
            u32 top = (u32)p00 | ((u32)p01 << 16);
            u32 bot = (u32)p10 | ((u32)p11 << 16);
            memcpy(d0 + x, &top, 4);
            memcpy(d1 + x, &bot, 4);
        }
    }
}

/* 读取 SOF0 获取真实可见尺寸（硬件解码器会向上补齐到 16 的倍数，如 360 -> 368）。 */
static int jpeg_visible_size(const u8 *jpg, u32 len, u16 *width, u16 *height)
{
    if (len < 4 || jpg[0] != 0xFF || jpg[1] != 0xD8) {
        return -1;
    }
    u32 pos = 2;
    while (pos + 1 < len) {
        if (jpg[pos++] != 0xFF) {
            return -1;
        }
        while (pos < len && jpg[pos] == 0xFF) {
            pos++;
        }
        if (pos >= len) {
            return -1;
        }
        u8 marker = jpg[pos++];
        if (marker == 0xDA || marker == 0xD9) {
            return -1;
        }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            continue;
        }
        if (pos + 2 > len) {
            return -1;
        }
        u32 size = ((u32)jpg[pos] << 8) | jpg[pos + 1];
        if (size < 2 || size > len - pos) {
            return -1;
        }
        if (marker == 0xC0) {
            if (size < 8) {
                return -1;
            }
            *height = ((u16)jpg[pos + 3] << 8) | jpg[pos + 4];
            *width = ((u16)jpg[pos + 5] << 8) | jpg[pos + 6];
            return 0;
        }
        pos += size;
    }
    return -1;
}

static int decode_frame(const u8 *jpg, u32 len, u8 *yuv, u32 yuv_size, u8 *rgb)
{
    struct jpeg_image_info info = {0};
    struct jpeg_decode_req req = {0};

    info.input.data.buf = (u8 *)jpg;
    info.input.data.len = len;
    if (jpeg_decode_image_info(&info)) {
        return -1;
    }
    u16 w = 0, h = 0;
    if (jpeg_visible_size(jpg, len, &w, &h)) {
        return -1;
    }
    u16 buf_w = info.width;
    u16 buf_h = info.height;
    if (!w || !h || (w & 1) || (h & 1) || w > CODEX_GPT_W || h > CODEX_GPT_H ||
        w > buf_w || h > buf_h || buf_w - w >= 16 || buf_h - h >= 16) {
        return -1;
    }
    if (info.sample_fmt != JPG_SAMP_FMT_YUV420) {
        return -1;
    }
    u32 pix = (u32)buf_w * buf_h;
    if (pix + pix / 2 > yuv_size) {
        return -1;
    }

    req.input_type = JPEG_INPUT_TYPE_DATA;
    req.input.data.buf = (u8 *)jpg;
    req.input.data.len = len;
    req.buf_y = yuv;
    req.buf_u = yuv + pix;
    req.buf_v = yuv + pix + pix / 4;
    req.buf_width = buf_w;
    req.buf_height = buf_h;
    req.out_width = buf_w;
    req.out_height = buf_h;
    req.output_type = JPEG_DECODE_TYPE_DEFAULT;
    req.bits_mode = BITS_MODE_CACHE;

    DcuFlushRegion((u32 *)((u32)jpg & ~31u),
                   ((((u32)jpg + len + 31u) & ~31u) - ((u32)jpg & ~31u)));
    if (jpeg_decode_one_image(&req, JPEG_DEV_ID_0)) {
        return -1;
    }
    DcuFlushinvRegion((u32 *)((u32)yuv & ~31u),
                      ((((u32)yuv + pix + pix / 2 + 31u) & ~31u) - ((u32)yuv & ~31u)));

    int ox = (CODEX_GPT_W - w) / 2;
    int oy = (CODEX_GPT_H - h) / 2;
    if (w < CODEX_GPT_W || h < CODEX_GPT_H) {
        char persona[16];
        spin_lock(&s_req_lock);
        snprintf(persona, sizeof(persona), "%s", s_persona);
        spin_unlock(&s_req_lock);
        uint32_t bg888 = codex_theme_for_persona(persona)->stage_bg;
        u16 bg565 = (u16)((((bg888 >> 16) & 0xF8u) << 8) |
                          (((bg888 >> 8) & 0xFCu) << 3) |
                          ((bg888 & 0xF8u) >> 3));
        u16 *px = (u16 *)rgb;
        for (u32 k = 0; k < (u32)CODEX_GPT_W * CODEX_GPT_H; ++k) {
            px[k] = bg565;
        }
    }
    u16 *dst = (u16 *)rgb + (u32)oy * CODEX_GPT_W + ox;
    yuv420_to_rgb565(req.buf_y, req.buf_u, req.buf_v, w, h, buf_w, dst, CODEX_GPT_W);
    return 0;
}

static void format_clip_path(char *out, size_t out_sz, const char *persona, const char *clip_name)
{
    if (!persona || !persona[0] || strcmp(persona, "codebuddy") == 0 || !clip_name || !clip_name[0]) {
        if (out && out_sz) out[0] = '\0';
        return;
    }
    snprintf(out, out_sz, "%schipmoe/%s/%s.mjpg", codex_sd_root_path(), persona, clip_name);
}

static void make_clip_path(const char *clip_name)
{
    if (strcmp(s_persona, "codebuddy") == 0 || !clip_name || !clip_name[0]) {
        s_req_clip[0] = 0;
        s_req_path[0] = 0;
    } else {
        snprintf(s_req_clip, sizeof(s_req_clip), "%s", clip_name);
        format_clip_path(s_req_path, sizeof(s_req_path), s_persona, clip_name);
    }
}

static bool has_sleep_transitions(const char *persona)
{
    return persona && (!strcmp(persona, "deepseek") || !strcmp(persona, "glm") ||
           !strcmp(persona, "kimi") || !strcmp(persona, "minimax") || !strcmp(persona, "hunyuan"));
}

static void request_clip(const char *clip_name, int loop)
{
    if (has_sleep_transitions(s_persona)) {
        bool closed = strcmp(clip_name, "sleep") == 0;
        if (s_after_bridge[0] || s_closed_pose != closed) {
            bool playing_bridge = s_after_bridge[0] != 0;
            snprintf(s_after_bridge, sizeof(s_after_bridge), "%s", clip_name);
            s_after_bridge_loop = loop;
            if (playing_bridge) return;
            s_closed_pose = closed;
            clip_name = closed ? "sleep_in" : "sleep_out";
            loop = 0;
        }
    }
    spin_lock(&s_req_lock);
    make_clip_path(clip_name);
    s_req_loop = loop ? 1 : 0;
    s_req_seq++;
    spin_unlock(&s_req_lock);
}

static FILE *open_clip_with_fallback(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp) return fp;
    char persona[16];
    spin_lock(&s_req_lock);
    snprintf(persona, sizeof(persona), "%s", s_persona);
    spin_unlock(&s_req_lock);
    const char *root = codex_sd_root_path();
    char fallback[96];
    if (!strstr(path, "idle_calm.mjpg")) {
        snprintf(fallback, sizeof(fallback), "%schipmoe/%s/idle_calm.mjpg", root, persona);
        fp = fopen(fallback, "rb");
        if (fp) return fp;
    }
    /* 若目标角色目录尚未拷入 TF 卡，兜底回退到 gpt/idle_calm 避免空白 */
    if (strcmp(persona, "gemini") == 0) {
        snprintf(fallback, sizeof(fallback), "%schipmoe/gpt/idle_calm.mjpg", root);
        fp = fopen(fallback, "rb");
    }
    return fp;
}

static const char *state_to_clip(codex_pet_state_t state, int *out_loop)
{
    *out_loop = 1;
    switch (state) {
    case CODEX_PET_STATE_IDLE:
        *out_loop = 0; /* 播完当前待机片段后自动轮播下一个 idle_* */
        return k_idle_clips[s_idle_idx % IDLE_CLIP_COUNT];
    case CODEX_PET_STATE_WAITING:
        return "think";
    case CODEX_PET_STATE_RUNNING:
        return "execute";
    case CODEX_PET_STATE_RUNNING_RIGHT:
        return "progress";
    case CODEX_PET_STATE_RUNNING_LEFT:
        return "search";
    case CODEX_PET_STATE_REVIEW:
        *out_loop = 0; /* complete 播完 5 秒后自动衔接 await_user */
        return "complete";
    case CODEX_PET_STATE_WAVING:
        *out_loop = 0;
        return "wake";
    case CODEX_PET_STATE_JUMPING:
        *out_loop = 0;
        return "celebrate";
    case CODEX_PET_STATE_FAILED:
        return "blocked";
    default:
        return "idle_calm";
    }
}

/* ---------------- 后台解码任务 ---------------- */
#if defined(CONFIG_CHIPMOE_TF_SYNC)
static volatile u8 s_mjpg_sd_using = 0;
bool codex_gpt_mjpg_sd_idle(void) { return s_mjpg_sd_using == 0; }
#endif

static void gpt_decode_task(void *p)
{
    (void)p;
    struct mjpg_reader r = {0};
    /* 宽高向上 16 字节对齐 */
    const u32 aligned_w = (CODEX_GPT_W + 15u) & ~15u;
    const u32 aligned_h = (CODEX_GPT_H + 15u) & ~15u;
    const u32 yuv_size = aligned_w * aligned_h * 3 / 2;
    u8 *yuv_raw = (u8 *)malloc(yuv_size + 32);
    u8 *yuv = yuv_raw ? (u8 *)(((u32)yuv_raw + 31u) & ~31u) : NULL;
    u32 cur_seq = 0;
    u8 cur_loop = 1;
    u32 t0 = 0, frames = 0, dec_ms = 0, last_retry = 0;
    unsigned decoded = 0;
    char path[96] = {0};
    char clip[32] = {0};
    char persona[16] = {0};
    char last_warn[96] = {0};

    r.buf = (u8 *)malloc(GPT_FRAME_MAX);
    if (!r.buf || !yuv_raw) {
        GPT_LOG("❌ 解码缓冲申请失败");
        if (r.buf) free(r.buf);
        if (yuv_raw) free(yuv_raw);
        return;
    }
    yuv_lut_init();
    GPT_LOG("✅ 解码任务启动，素材目录：%schipmoe/gpt/", codex_sd_root_path());
#if defined(CONFIG_CHIPMOE_TF_SYNC)
    extern bool workspace_tf_sync_active(void);
    extern bool workspace_web_sd_busy(void);
    extern uint32_t codex_sd0_generation(void);
    uint32_t last_sd_gen = codex_sd0_generation();
#endif

    for (;;) {
#if defined(CONFIG_CHIPMOE_TF_SYNC)
        if (workspace_tf_sync_active() || workspace_web_sd_busy()) {
            if (r.fp) {
                fclose(r.fp);
                r.fp = NULL;
                r.len = r.scan = r.eof = 0;
            }
            s_mjpg_sd_using = 0;
            os_time_dly(5);
            continue;
        }
        uint32_t cur_sd_gen = codex_sd0_generation();
        if (cur_sd_gen != last_sd_gen) {
            last_sd_gen = cur_sd_gen;
            last_warn[0] = '\0';
            last_retry = 0;
        }
        s_mjpg_sd_using = 1;
        if (workspace_tf_sync_active() || workspace_web_sd_busy()) {
            s_mjpg_sd_using = 0;
            os_time_dly(5);
            continue;
        }
#endif
        if (cur_seq != s_req_seq) {
            spin_lock(&s_req_lock);
            cur_seq = s_req_seq;
            cur_loop = s_req_loop;
            memcpy(path, s_req_path, sizeof(path));
            memcpy(clip, s_req_clip, sizeof(clip));
            memcpy(persona, s_persona, sizeof(persona));
            spin_unlock(&s_req_lock);

            if (r.fp) {
                fclose(r.fp);
                r.fp = NULL;
            }
            r.len = 0;
            r.scan = 0;
            r.eof = 0;

            int sd_ok = 0;
            if (path[0]) {
                sd_ok = storage_device_ready() ? 1 : 0;
                if (sd_ok && clip[0]) {
                    format_clip_path(path, sizeof(path), persona, clip);
                }
                r.fp = sd_ok ? open_clip_with_fallback(path) : NULL;
            }
            s_sd_ready_at_miss = (u8)sd_ok;
            s_missing = r.fp ? 0 : 1;
            if (!r.fp && path[0] && strcmp(path, last_warn) != 0) {
                GPT_LOG("⚠️ 暂未打开素材：%s（sd_ready=%d，%s）", path, sd_ok,
                        sd_ok ? "TF 卡已挂载但目录缺少素材" : "未检测到 TF 卡或等待挂载");
                snprintf(last_warn, sizeof(last_warn), "%s", path);
            } else if (r.fp) {
                last_warn[0] = '\0';
            }
            t0 = timer_get_ms();
            last_retry = t0;
            frames = decoded = 0;
        }

        if (!r.fp) {
            u32 now = timer_get_ms();
            if (path[0] && (now - last_retry) >= GPT_RETRY_MS) {
                last_retry = now;
                int sd_ok = storage_device_ready() ? 1 : 0;
                if (sd_ok && clip[0]) {
                    format_clip_path(path, sizeof(path), persona, clip);
                }
                s_sd_ready_at_miss = (u8)sd_ok;
                r.fp = sd_ok ? open_clip_with_fallback(path) : NULL;
                if (r.fp) {
                    s_missing = 0;
                    last_warn[0] = '\0';
                    r.len = 0;
                    r.scan = 0;
                    r.eof = 0;
                    t0 = now;
                    frames = 0;
                    GPT_LOG("✅ TF 卡素材已就绪：%s", path);
                }
            }
            os_time_dly(5);
            continue;
        }

        int flen = mjpg_next_frame(&r);
        if (flen <= 0) {
            if (cur_loop && frames > 0) {
                mjpg_rewind(&r);
                t0 = timer_get_ms();
                frames = 0;
            } else {
                fclose(r.fp);
                r.fp = NULL;
                s_end_seq = cur_seq;
            }
            continue;
        }

        u32 target = t0 + frames * 1000u / CODEX_GPT_FPS;
        while (cur_seq == s_req_seq && (s32)(target - timer_get_ms()) > 0) {
            os_time_dly(1);
        }
        if (cur_seq != s_req_seq) {
            continue;
        }
        if ((s32)(timer_get_ms() - target) > (s32)(1000 / CODEX_GPT_FPS)) {
            mjpg_consume(&r, (u32)flen);
            frames++;
            continue;
        }
        while (cur_seq == s_req_seq && s_ready_idx >= 0) {
            os_time_dly(1);
        }
        if (cur_seq != s_req_seq) {
            continue;
        }

        s8 idx = (s_shown_idx == 0) ? 1 : 0;
        u32 t = timer_get_ms();
        if (decode_frame(r.buf, (u32)flen, yuv, yuv_size, s_rgb[idx]) == 0) {
            DcuFlushRegion((u32 *)s_rgb[idx], (u32)CODEX_GPT_W * CODEX_GPT_H * 2);
            spin_lock(&s_req_lock);
            bool still_cur = (cur_seq == s_req_seq);
            if (still_cur && s_wait_persona_frame && cur_seq >= s_wait_persona_seq) {
                s_wait_persona_frame = 0;
            }
            if (still_cur) {
                s_ready_idx = idx;
                s_has_frame = 1;
            }
            spin_unlock(&s_req_lock);
            if (still_cur && ++decoded == 12) {
                GPT_LOG("已连续解码 12 帧：%s", path);
            }
        }
        dec_ms += timer_get_ms() - t;
        mjpg_consume(&r, (u32)flen);
        frames++;
        if ((frames % GPT_STAT_EVERY) == 0) {
            GPT_LOG("📊 %s 第 %u 帧，平均硬解+转换 %u ms",
                    path, (unsigned)frames, (unsigned)(dec_ms / GPT_STAT_EVERY));
            dec_ms = 0;
        }
    }
}

/* ---------------- LVGL 定时器回调 ---------------- */
static void gpt_lv_timer_cb(lv_timer_t *t)
{
    (void)t;
    s8 idx = s_ready_idx;
    if (idx >= 0 && s_img) {
        if (!s_wait_persona_frame) {
            lv_image_set_src(s_img, &s_dsc[idx]);
            if (lv_obj_has_flag(s_img, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_clear_flag(s_img, LV_OBJ_FLAG_HIDDEN);
            }
            lv_obj_invalidate(s_img);
            s_shown_idx = idx;
            if (s_hint_label && !lv_obj_has_flag(s_hint_label, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_add_flag(s_hint_label, LV_OBJ_FLAG_HIDDEN);
            }
        }
        s_ready_idx = -1;
    } else if (!s_waiting_for_model && s_missing && !s_has_frame && s_hint_label) {
        u8 sd_ready = s_sd_ready_at_miss;
        /* 开机刚建舞台时若 TF 卡还在挂载宽限期（2s 内）先不闪提示，确认异常后再按状态准确显示 */
        if (sd_ready || (timer_get_ms() - s_stage_create_ms) >= 2000u) {
            s8 want_mode = sd_ready ? 1 : 0;
            if (want_mode != s_hint_mode ||
                (want_mode == 1 && strcmp(s_hint_persona, s_persona) != 0)) {
                s_hint_mode = want_mode;
                snprintf(s_hint_persona, sizeof(s_hint_persona), "%s", s_persona);
                if (want_mode == 0) {
                    lv_label_set_text(s_hint_label, "未检测到 TF 卡\n请检查卡槽或重新插卡");
                } else {
                    lv_label_set_text_fmt(s_hint_label, "TF 卡已挂载\n缺少 chipmoe/%s/*.mjpg", s_persona);
                }
            }
            if (lv_obj_has_flag(s_hint_label, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_remove_flag(s_hint_label, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    /* 单次片段播完后的自动衔接逻辑（覆盖全量 19 态） */
    if (s_end_seq == s_req_seq && s_notified_seq != s_end_seq) {
        s_notified_seq = s_end_seq;
        if (s_after_bridge[0]) {
            char next[sizeof(s_after_bridge)];
            memcpy(next, s_after_bridge, sizeof(next));
            s_after_bridge[0] = 0;
            request_clip(next, s_after_bridge_loop);
        } else if (s_listening) {
            request_clip("listen", 1);
        } else if (s_override_once) {
            s_override_once = false;
            if (!s_online) {
                request_clip("offline", 1);
            } else {
                int loop = 1;
                const char *clip = state_to_clip(s_state, &loop);
                request_clip(clip, loop);
            }
        } else if (!s_online) {
            request_clip("offline", 1);
        } else if ((s_state == CODEX_PET_STATE_REVIEW || s_state == CODEX_PET_STATE_JUMPING) &&
                   !s_awaiting_user) {
            /* complete / celebrate 播完 -> 自动衔接 await_user 等待用户回应 */
            s_awaiting_user = true;
            s_await_start_ms = timer_get_ms();
            request_clip("await_user", 1);
        } else if (s_state == CODEX_PET_STATE_WAVING) {
            s_state = CODEX_PET_STATE_IDLE;
            s_idle_idx = 0;
            request_clip(k_idle_clips[0], 0);
        } else if (s_state == CODEX_PET_STATE_IDLE && s_online && !s_sleeping) {
            s_idle_idx = (u8)((s_idle_idx + 1) % IDLE_CLIP_COUNT);
            request_clip(k_idle_clips[s_idle_idx], 0);
        }
    }

    /* await_user 保持 30 秒后切回日常 idle_* 轮播；空闲 5 分钟后进入 sleep 休眠 */
    u32 now = timer_get_ms();
    if (!s_listening && s_online) {
        if (s_awaiting_user && (now - s_await_start_ms) >= GPT_AWAIT_USER_MS) {
            s_awaiting_user = false;
            s_state = CODEX_PET_STATE_IDLE;
            s_idle_idx = 0;
            request_clip(k_idle_clips[0], 0);
        } else if (!s_sleeping && s_state == CODEX_PET_STATE_IDLE &&
                   s_last_activity_ms > 0 && (now - s_last_activity_ms) >= GPT_SLEEP_IDLE_MS) {
            s_sleeping = true;
            request_clip("sleep", 1);
        }
    }
}

lv_obj_t *codex_gpt_mjpg_create(lv_obj_t *parent)
{
    if (!parent) {
        parent = lv_screen_active();
    }
    const u32 size = (u32)CODEX_GPT_W * CODEX_GPT_H * 2;
    if (!s_rgb[0]) {
        for (int i = 0; i < 2; i++) {
            s_rgb_raw[i] = (u8 *)malloc(size + 31);
            s_rgb[i] = s_rgb_raw[i] ? (u8 *)(((u32)s_rgb_raw[i] + 31u) & ~31u) : NULL;
        }
    }
    if (!s_rgb[0] || !s_rgb[1]) {
        GPT_LOG("❌ RGB565 双缓冲申请失败 (%u x 2)", (unsigned)size);
        return NULL;
    }

    memset(s_dsc, 0, sizeof(s_dsc));
    for (int i = 0; i < 2; i++) {
        u16 *px = (u16 *)s_rgb[i];
        for (u32 k = 0; k < size / 2; k++) {
            px[k] = CODEX_GPT_BG_RGB565;
        }
        DcuFlushRegion((u32 *)s_rgb[i], size);
        s_dsc[i].header.magic = LV_IMAGE_HEADER_MAGIC;
        s_dsc[i].header.cf = LV_COLOR_FORMAT_RGB565;
        s_dsc[i].header.w = CODEX_GPT_W;
        s_dsc[i].header.h = CODEX_GPT_H;
        s_dsc[i].header.stride = (u32)CODEX_GPT_W * 2;
        s_dsc[i].data_size = size;
        s_dsc[i].data = s_rgb[i];
    }

    s_img = lv_image_create(parent);
    lv_obj_remove_style_all(s_img);
    lv_obj_set_size(s_img, CODEX_GPT_W, CODEX_GPT_H);
    lv_image_set_src(s_img, &s_dsc[0]);
    lv_obj_clear_flag(s_img, LV_OBJ_FLAG_CLICKABLE);

    /* 缺卡/缺素材提示默认隐藏，待解码任务确认异常且过开机宽限期后再按状态精确展示 */
    s_hint_label = lv_label_create(parent);
    lv_obj_add_flag(s_hint_label, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_clear_flag(s_hint_label, LV_OBJ_FLAG_CLICKABLE);
#if defined(CONFIG_CODEX_USB_SD_TRANSFER) && CONFIG_CODEX_USB_SD_TRANSFER
    lv_label_set_text(s_hint_label, "USB 读卡器模式\n正在传输 TF 卡素材...");
#else
    lv_label_set_text(s_hint_label, "");
    lv_obj_add_flag(s_hint_label, LV_OBJ_FLAG_HIDDEN);
#endif
    if (codex_font_small) {
        lv_obj_set_style_text_font(s_hint_label, codex_font_small, 0);
    }
    lv_obj_set_style_text_align(s_hint_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_hint_label, lv_color_hex(0x8C735B), 0);
    lv_obj_align(s_hint_label, LV_ALIGN_CENTER, 0, 20);
    s_hint_mode = -1;
    s_hint_persona[0] = '\0';
    s_missing = 0;
    s_sd_ready_at_miss = 0;
    s_stage_create_ms = timer_get_ms();

#if !(defined(CONFIG_CODEX_USB_SD_TRANSFER) && CONFIG_CODEX_USB_SD_TRANSFER)
    if (!s_task_started) {
        if (os_task_create(gpt_decode_task, NULL, GPT_TASK_PRIO,
                           GPT_TASK_STACK, 0, "gpt_mjpg") == 0) {
            s_task_started = 1;
        } else {
            GPT_LOG("❌ 解码任务创建失败");
        }
    }
    if (!s_timer) {
        s_timer = lv_timer_create(gpt_lv_timer_cb, GPT_LV_TIMER_MS, NULL);
    }
#endif

    s_state = CODEX_PET_STATE_IDLE;
    s_idle_idx = 0;
    s_online = false;
    s_sleeping = false;
    s_awaiting_user = false;
    s_last_activity_ms = timer_get_ms();
    request_clip("offline", 1);
    return s_img;
}

void codex_gpt_mjpg_notify_activity(void)
{
    s_last_activity_ms = timer_get_ms();
    if (s_sleeping) {
        s_sleeping = false;
        if (!s_listening && s_online) {
            s_override_once = true;
            request_clip("wake", 0);
        }
    }
}

void codex_gpt_mjpg_set_online(bool online)
{
    if (s_online == online && s_req_seq > 0) {
        return;
    }
    s_online = online;
    s_sleeping = false;
    s_awaiting_user = false;
    s_last_activity_ms = timer_get_ms();
    if (s_listening) {
        return;
    }
    if (!online) {
        request_clip("offline", 1);
    } else {
        s_override_once = true;
        request_clip("wake", 0);
    }
}

void codex_gpt_mjpg_set_listening(bool listening)
{
    s_listening = listening;
    s_sleeping = false;
    s_awaiting_user = false;
    s_last_activity_ms = timer_get_ms();
    if (listening) {
        s_override_once = false;
        request_clip("listen", 1);
    } else if (!s_online) {
        request_clip("offline", 1);
    } else {
        int loop = 1;
        const char *clip = state_to_clip(s_state, &loop);
        request_clip(clip, loop);
    }
}

void codex_gpt_mjpg_enter_await_user(void)
{
    if (s_listening || !s_online) {
        return;
    }
    s_sleeping = false;
    s_override_once = false;
    s_awaiting_user = true;
    s_await_start_ms = timer_get_ms();
    s_last_activity_ms = s_await_start_ms;
    s_state = CODEX_PET_STATE_REVIEW;
    request_clip("await_user", 1);
}

static bool is_protected_override_clip(void)
{
    bool active = false;
    if (!s_override_once) return false;
    spin_lock(&s_req_lock);
    active = (strcmp(s_req_clip, "create") == 0 || strcmp(s_req_clip, "retry") == 0);
    spin_unlock(&s_req_lock);
    return active;
}

void codex_gpt_mjpg_play_override(const char *clip_name, bool loop)
{
    if (!clip_name || !clip_name[0] || s_listening) {
        return;
    }
    /* 若刚进入 retry 或 create 单次播片，不要被同帧或紧邻的 create 重复打断重启 */
    if (!loop && strcmp(clip_name, "create") == 0 && is_protected_override_clip()) {
        return;
    }
    s_sleeping = false;
    s_awaiting_user = false;
    s_last_activity_ms = timer_get_ms();
    s_override_once = !loop;
    request_clip(clip_name, loop ? 1 : 0);
}

void codex_gpt_mjpg_set_state(codex_pet_state_t state)
{
    if (state >= CODEX_PET_STATE_COUNT) {
        state = CODEX_PET_STATE_IDLE;
    }
    bool prev_failed = s_was_failed;
    s_was_failed = (state == CODEX_PET_STATE_FAILED);
    s_last_activity_ms = timer_get_ms();
    s_sleeping = false;
    s_awaiting_user = false;

    if (s_listening) {
        s_state = state;
        return;
    }
    if (!s_online) {
        s_state = state;
        return;
    }

    /* 出错后无论同轮重试还是新轮次 task_started(WAVING) 重新开始，都先播一次 retry */
    if (prev_failed && (state == CODEX_PET_STATE_WAVING ||
                        state == CODEX_PET_STATE_RUNNING ||
                        state == CODEX_PET_STATE_RUNNING_LEFT ||
                        state == CODEX_PET_STATE_RUNNING_RIGHT ||
                        state == CODEX_PET_STATE_WAITING)) {
        s_state = (state == CODEX_PET_STATE_WAVING) ? CODEX_PET_STATE_WAITING : state;
        s_override_once = true;
        request_clip("retry", 0);
        return;
    }

    /* create / retry 单次关键动作播片期间，常规轮内思考/工具返回只更新后续状态而不立刻冲断；
     * 完成(REVIEW/JUMPING)、失败(FAILED)等高优终态仍立即打断切换。 */
    if (is_protected_override_clip() &&
        (state == CODEX_PET_STATE_WAITING ||
         state == CODEX_PET_STATE_RUNNING ||
         state == CODEX_PET_STATE_RUNNING_LEFT ||
         state == CODEX_PET_STATE_RUNNING_RIGHT)) {
        s_state = state;
        return;
    }

    if (state == s_state && s_req_seq > 0 && !s_override_once) {
        return;
    }
    s_state = state;
    s_override_once = false;
    if (state == CODEX_PET_STATE_IDLE) {
        s_idle_idx = 0;
    }
    int loop = 1;
    const char *clip = state_to_clip(state, &loop);
    request_clip(clip, loop);
}

codex_pet_state_t codex_gpt_mjpg_get_state(void)
{
    return s_state;
}

bool codex_gpt_mjpg_is_idle_or_sleep(void)
{
    return s_online && !s_listening && !s_awaiting_user && !s_override_once &&
           (s_sleeping || s_state == CODEX_PET_STATE_IDLE);
}

bool codex_gpt_mjpg_is_ready(void)
{
    return s_has_frame != 0;
}

void codex_gpt_mjpg_set_persona(const char *persona)
{
    const char *next = persona ? persona : "gpt";
    codex_ui_set_persona_theme(next);
    const lv_image_dsc_t *waiting_logo = codex_link_uses_workbuddy() ? &workbuddy_logo_112 : &codebuddy_logo_112;
    if (s_req_seq && strcmp(s_persona, next) == 0) {
        if (s_waiting_for_model && s_img && lv_image_get_src(s_img) != waiting_logo)
            lv_image_set_src(s_img, waiting_logo);
        return;
    }
    s_closed_pose = false;
    s_after_bridge[0] = 0;
    s_waiting_for_model = strcmp(next, "codebuddy") == 0;
    const codex_theme_t *theme = codex_theme_for_persona(next);
    spin_lock(&s_req_lock);
    bool changed = strcmp(s_persona, next) != 0;
    snprintf(s_persona, sizeof(s_persona), "%s", next);
    spin_unlock(&s_req_lock);
    if (s_hint_label) {
        lv_obj_set_style_text_color(s_hint_label,
                                    lv_color_hex(theme->card_shadow), 0);
#if !(defined(CONFIG_CODEX_USB_SD_TRANSFER) && CONFIG_CODEX_USB_SD_TRANSFER)
        s_hint_mode = -1;
        s_hint_persona[0] = '\0';
        if (changed) {
            lv_obj_add_flag(s_hint_label, LV_OBJ_FLAG_HIDDEN);
        }
#endif
    }
    s_sleeping = false;
    s_awaiting_user = false;
    s_last_activity_ms = timer_get_ms();
    if (changed || s_req_seq == 0) {
        GPT_LOG("🎭 切换角色素材目录：chipmoe/%s/", next);
        s_state = CODEX_PET_STATE_IDLE;
        s_override_once = !s_listening;
        if (changed && s_img) {
            /* 跨主题切换角色时先隐藏旧底色缓冲帧，待新角色首帧硬解出图后再显示，彻底消除异色闪烁 */
            lv_obj_set_flag(s_img, LV_OBJ_FLAG_HIDDEN, !s_waiting_for_model);
            if (s_waiting_for_model) {
                lv_image_set_src(s_img, waiting_logo);
                if (s_hint_label) lv_obj_add_flag(s_hint_label, LV_OBJ_FLAG_HIDDEN);
            }
        }
        /* 在同一把自旋锁内原子更新切帧请求与 s_wait_persona_seq，消除与解码任务的竞态 */
        spin_lock(&s_req_lock);
        make_clip_path(s_listening ? "listen" : "wake");
        s_ready_idx = -1;
        s_req_loop = s_listening ? 1 : 0;
        s_req_seq++;
        if (changed && s_img) {
            s_has_frame = 0;
            s_missing = 0;
            s_wait_persona_seq = s_req_seq;
            s_wait_persona_frame = 1;
        }
        spin_unlock(&s_req_lock);
    }
}

void codex_gpt_mjpg_set_codebuddy_model(const char *family)
{
    if (has_sleep_transitions(family)) {
        codex_gpt_mjpg_set_persona(family);
    } else {
        codex_gpt_mjpg_set_persona("codebuddy");
    }
}
