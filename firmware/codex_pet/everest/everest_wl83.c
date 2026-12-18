#include "everest.h"

#ifdef CONFIG_EVEREST

/* lwIP 会重定义 _IOW/_IOR。必须先按 WL83 的设备 ABI 展开 IIC 命令。 */
#include "system/includes.h"
#include "os/os_api.h"
#include <string.h>
#include "everest_motion_wl83.h"

#include "lvgl.h"
#include "asm/dcache.h"
#include "system/malloc.h"
#include "sys_time.h"
#include "ntp/ntp.h"
#include "curl/curl.h"
#include "cJSON.h"
#include "../everest/setup_wifi.h"
#include "../everest/linear_trust.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "asm/dma2d_driver.h"
#include "asm/jldma2d.h"
extern unsigned ev_blit_us;
extern u32 fb_lcd_get_vsync_cnt(u8);
extern u32 fb_lcd_get_frame_period_us(u8);
static int ev_dma_failed, ev_dma_verified;
static bool ev_dma_clean;
void ev_prepare_back(uint16_t *src, unsigned size)
{
    DcuFlushRegion((u32 *)src, size);
}
void ev_base_start(uint16_t *fb, uint16_t *src, int stride, int count)
{
    if (ev_dma_failed) return;
    /* 目标缓冲在上次提交前已写回。只允许 DMA 和 CPU 写入互不相交的整行。 */
    dma2d_reset_all_regs();
    dma2d_create_task();
    dma2d_copy((u8 *)fb,EVEREST_W*2,(u8 *)src,stride*2,JLDMA2D_FORMAT_RGB565,EVEREST_W,count);
    dma2d_run();
}
void ev_base_finish(uint16_t *fb, uint16_t *src, int stride, int count)
{
    if (!ev_dma_failed) {
        dma2d_wait_done();
        if (!ev_dma_clean) DcuInvalidRegion((u32 *)fb, EVEREST_W * count * 2);
        int bit = 1 << (((uintptr_t)src >> 1) & 15);
        if (!(ev_dma_verified & bit)) {
            for (int y=0; y<count; ++y) {
                if (memcmp(fb+y*EVEREST_W, src+y*stride, EVEREST_W*2)) {ev_dma_failed=1; break;}
            }
            ev_dma_verified |= bit;
            printf("[Everest] DMA verified=%x failed=%d\n",ev_dma_verified,ev_dma_failed);
        }
    }
    if (ev_dma_failed) for(int y=0;y<count;++y) memcpy(fb+y*EVEREST_W,src+y*stride,EVEREST_W*2);
}
extern uint32_t timer_get_ms(void);
extern uint32_t get_system_us(void);
extern int everest_present_rgb565(u8 *pixels, u16 width, u16 height);
extern u32 everest_rotate_us, everest_wait_us, everest_latched, everest_swap_timeouts;
static bool s_first_frame;
static u32 s_draw_us, s_cache_us, s_present_us, s_direct;
static u32 s_lane_us[2];
extern void devkit_backlight_set_percent(u8 pct);

#include "network_config.h"

enum {
    EV_MIN_EPOCH      = 1704067200u,
    EV_REFRESH_MS     = 15u * 60u * 1000u,
    EV_RETRY_MS       = 20u * 1000u,
    EV_HTTP_CAP       = 4096u,
    EV_FRAME_BYTES    = EVEREST_W * EVEREST_H * 2u,
};

/* -------------------------------------------------------------------------- */
/* Dual-Core SMP Row Render Worker                                         */
/* -------------------------------------------------------------------------- */

static OS_SEM s_worker_start;
static OS_SEM s_worker_done;
static volatile everest_lane_fn s_job_fn;
static void *volatile s_job_ctx;
static volatile bool s_worker_ready;

static void everest_render_worker(void *arg)
{
    (void)arg;
    for (;;) {
        os_sem_pend(&s_worker_start, 0);
        everest_lane_fn fn = s_job_fn;
        void *ctx = s_job_ctx;
        if (fn) {
            u32 start = get_system_us();
            fn(ctx, 1, 2);
            s_lane_us[1] += get_system_us() - start;
        }
        os_sem_post(&s_worker_done);
    }
}

static void everest_dual_core_dispatch(everest_lane_fn fn, void *ctx)
{
    if (!s_worker_ready) {
        fn(ctx, 0, 1);
        return;
    }
    s_job_fn = fn;
    s_job_ctx = ctx;
    os_sem_post(&s_worker_start);
    u32 start = get_system_us();
    fn(ctx, 0, 2);
    s_lane_us[0] += get_system_us() - start;
    os_sem_pend(&s_worker_done, 0);
}

/* -------------------------------------------------------------------------- */
/* Open-Meteo Summit Weather + Beijing NTP Clock Cloud Task                   */
/* -------------------------------------------------------------------------- */

typedef struct {
    size_t len, cap;
    char buf[];
} ev_http_buf_t;

static OS_MUTEX s_cloud_lock;
static OS_SEM   s_cloud_wake;
static everest_weather_t s_shared_weather;
static volatile bool s_force_refresh;
static uint32_t s_clock_base_epoch;
static uint32_t s_clock_base_ms;

static size_t ev_curl_write(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    ev_http_buf_t *hb = (ev_http_buf_t *)userdata;
    size_t avail = hb->cap - hb->len;
    if (size && nmemb > avail / size) return 0;
    size_t bytes = size * nmemb;
    memcpy(hb->buf + hb->len, ptr, bytes);
    hb->len += bytes;
    hb->buf[hb->len] = '\0';
    return bytes;
}

static bool ev_sync_ntp(void)
{
    if (!DEVICE_NTP_HOST[0]) return false;
    static const char *const servers[] = {
        DEVICE_NTP_HOST
    };
    for (unsigned i = 0; i < ARRAY_SIZE(servers); ++i) {
        struct tm utc;
        memset(&utc, 0, sizeof(utc));
        if (ntp_client_get_time_once(servers[i], &utc, 1800) || utc.tm_year < 124) {
            continue;
        }
        time_t stamp = mktime(&utc);
        if (stamp < (time_t)EV_MIN_EPOCH) continue;

        set_sys_source_timer(stamp);
        set_time_compensate_sec(timer_get_sec());
        set_time_compensate_ms(timer_get_ms());
        set_rtc_time_base_on_unix_timestamp(stamp);

        os_mutex_pend(&s_cloud_lock, 0);
        s_clock_base_epoch = (uint32_t)stamp;
        s_clock_base_ms = timer_get_ms();
        os_mutex_post(&s_cloud_lock);

        time_t bj = stamp + 8 * 3600;
        struct tm bjt;
        gmtime_r(&bj, &bjt);
        printf("[EverestCloud] NTP time ready %04d/%02d/%02d %02d:%02d:%02d (%s)\n",
               bjt.tm_year + 1900, bjt.tm_mon + 1, bjt.tm_mday,
               bjt.tm_hour, bjt.tm_min, bjt.tm_sec, servers[i]);
        return true;
    }
    printf("[EverestCloud] NTP sync failed\n");
    return false;
}

static bool ev_fetch_open_meteo(CURL **handle)
{
    if (!*handle) {
        CURL *c = curl_easy_init();
        if (!c) return false;
        struct curl_blob roots = { (void *)trust_pem, sizeof(trust_pem) - 1, CURL_BLOB_NOCOPY };
        if (curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &roots) ||
            curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L) ||
            curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L) ||
            curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 CyberEverest/1.0") ||
            curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L) ||
            curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L) ||
            curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 5000L) ||
            curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, 10000L) ||
            curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, ev_curl_write)) {
            curl_easy_cleanup(c);
            return false;
        }
        *handle = c;
    }

    ev_http_buf_t *hb = (ev_http_buf_t *)calloc(1, sizeof(*hb) + EV_HTTP_CAP + 1);
    if (!hb) return false;
    hb->cap = EV_HTTP_CAP;

    uint32_t t0 = timer_get_ms();
    curl_easy_setopt(*handle, CURLOPT_URL, EVEREST_OPEN_METEO_URL);
    curl_easy_setopt(*handle, CURLOPT_WRITEDATA, hb);
    CURLcode err = curl_easy_perform(*handle);
    long status = 0;
    curl_easy_getinfo(*handle, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_setopt(*handle, CURLOPT_WRITEDATA, NULL);

    printf("[EverestCloud] Open-Meteo curl=%d HTTP=%ld bytes=%u ms=%u\n",
           (int)err, status, (unsigned)hb->len, (unsigned)(timer_get_ms() - t0));

    bool ok = false;
    if (err == CURLE_OK && status == 200 && hb->len > 0) {
        cJSON *root = cJSON_ParseWithLengthOpts(hb->buf, hb->len + 1, NULL, true);
        if (root) {
            const cJSON *cur = cJSON_GetObjectItemCaseSensitive(root, "current");
            const cJSON *j_temp = cJSON_GetObjectItemCaseSensitive(cur, "temperature_2m");
            const cJSON *j_pres = cJSON_GetObjectItemCaseSensitive(cur, "surface_pressure");
            const cJSON *j_wind = cJSON_GetObjectItemCaseSensitive(cur, "wind_speed_10m");
            const cJSON *j_cld  = cJSON_GetObjectItemCaseSensitive(cur, "cloud_cover");
            const cJSON *j_time = cJSON_GetObjectItemCaseSensitive(cur, "time");

            if (cJSON_IsNumber(j_temp) && cJSON_IsNumber(j_pres) && cJSON_IsNumber(j_wind)) {
                os_mutex_pend(&s_cloud_lock, 0);
                s_shared_weather.valid = true;
                s_shared_weather.temp_c = (float)j_temp->valuedouble;
                s_shared_weather.pressure_hpa = (float)j_pres->valuedouble;
                s_shared_weather.wind_ms = (float)j_wind->valuedouble;
                if (cJSON_IsNumber(j_cld)) {
                    int cp = j_cld->valueint;
                    s_shared_weather.cloud_pct = cp < 0 ? 0 : (cp > 100 ? 100 : cp);
                }
                if (cJSON_IsString(j_time) && j_time->valuestring) {
                    const char *t_sep = strchr(j_time->valuestring, 'T');
                    if (t_sep && strlen(t_sep + 1) >= 5) {
                        memcpy(s_shared_weather.updated_hm, t_sep + 1, 5);
                        s_shared_weather.updated_hm[5] = '\0';
                    }
                }
                os_mutex_post(&s_cloud_lock);
                printf("[EverestCloud] Open-Meteo ready temp=%.1fC pressure=%.1fhPa wind=%.1fm/s cloud=%d%%\n",
                       j_temp->valuedouble, j_pres->valuedouble, j_wind->valuedouble,
                       cJSON_IsNumber(j_cld) ? j_cld->valueint : -1);
                ok = true;
            }
            cJSON_Delete(root);
        }
    } else if (err != CURLE_OK) {
        curl_easy_cleanup(*handle);
        *handle = NULL;
    }

    free(hb);
    return ok;
}

static void everest_cloud_task(void *arg)
{
    (void)arg;
    CURL *curl = NULL;
    uint32_t last_link = 0;
    uint32_t last_fetch_ms = 0;
    bool have_ntp = false;
    bool have_meteo = false;

    for (;;) {
        uint32_t link = everest_wifi_link_id();
        bool online = (link != 0);

        os_mutex_pend(&s_cloud_lock, 0);
        s_shared_weather.wifi_online = online;
        os_mutex_post(&s_cloud_lock);

        if (!online) {
            if (curl) {
                curl_easy_cleanup(curl);
                curl = NULL;
            }
            last_link = 0;
            os_sem_pend(&s_cloud_wake, 100); /* 1s tick wait */
            continue;
        }

        if (link != last_link) {
            last_link = link;
            have_ntp = false;
            have_meteo = false;
            last_fetch_ms = 0;
            printf("[EverestCloud] Wi-Fi online link=%u\n", (unsigned)link);
        }

        uint32_t now = timer_get_ms();
        bool due = DEVICE_NTP_HOST[0] && (s_force_refresh || !last_fetch_ms ||
            (now - last_fetch_ms) >= (have_meteo ? EV_REFRESH_MS : EV_RETRY_MS));

        if (due) {
            s_force_refresh = false;
            os_mutex_pend(&s_cloud_lock, 0);
            s_shared_weather.syncing = true;
            os_mutex_post(&s_cloud_lock);

            if (!have_ntp) {
                have_ntp = ev_sync_ntp();
            }
            if (have_ntp && EVEREST_OPEN_METEO_URL[0]) {
                if (ev_fetch_open_meteo(&curl)) {
                    have_meteo = true;
                }
            }
            last_fetch_ms = timer_get_ms();

            os_mutex_pend(&s_cloud_lock, 0);
            s_shared_weather.syncing = false;
            os_mutex_post(&s_cloud_lock);
        }

        os_sem_pend(&s_cloud_wake, 100); /* 1s */
    }
}

/* -------------------------------------------------------------------------- */
/* LVGL Surface, Touch & Main Render Timer                                    */
/* -------------------------------------------------------------------------- */

static everest_state_t *s_engine;
static uint8_t         *s_fb_raw;
static uint16_t        *s_fb;
static uint16_t *s_spare;
static OS_SEM s_rotate_start, s_rotate_done;
static int s_rotate_ok;
static uint16_t *s_rotate_src;
static bool s_queued;
static bool s_lvgl_read;

static void everest_image_draw(lv_event_t *event)
{
    (void)event;
    s_lvgl_read = true;
}

/* 只在 LVGL 定时器内部并行执行，避免旋转和其它 LVGL 绘制争用 GPU。
 * 交换两块源缓冲之前必须收到完成信号。 */
static void everest_rotate_task(void *arg)
{
    (void)arg;
    for (;;) {
        os_sem_pend(&s_rotate_start, 0);
        u32 start = get_system_us();
        s_rotate_ok = everest_present_rgb565((u8 *)s_rotate_src, EVEREST_W, EVEREST_H);
        s_present_us += get_system_us() - start;
        os_sem_post(&s_rotate_done);
    }
}
static lv_image_dsc_t   s_img_dsc;
static lv_obj_t        *s_img_obj;
static uint32_t         s_last_tick_ms;
static uint32_t         s_fps_start_ms;
static uint32_t         s_fps_frames;

static void fill_current_weather(everest_weather_t *out)
{
    os_mutex_pend(&s_cloud_lock, 0);
    *out = s_shared_weather;
    uint32_t base_epoch = s_clock_base_epoch;
    uint32_t base_ms = s_clock_base_ms;
    os_mutex_post(&s_cloud_lock);

    if (base_epoch >= EV_MIN_EPOCH) {
        uint32_t elapsed_s = (timer_get_ms() - base_ms) / 1000u;
        time_t bj = (time_t)(base_epoch + elapsed_s) + 8 * 3600;
        struct tm bjt;
        gmtime_r(&bj, &bjt);
        out->clock_valid = true;
        out->year   = bjt.tm_year + 1900;
        out->month  = bjt.tm_mon + 1;
        out->day    = bjt.tm_mday;
        out->hour   = bjt.tm_hour;
        out->minute = bjt.tm_min;
        out->second = bjt.tm_sec;
    } else {
        out->clock_valid = false;
    }
}

static void everest_touch_cb(lv_event_t *e)
{
    if (!s_engine) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;

    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    int ev = -1;
    if (code == LV_EVENT_PRESSED)       ev = EVEREST_TOUCH_DOWN;
    else if (code == LV_EVENT_PRESSING) ev = EVEREST_TOUCH_MOVE;
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) ev = EVEREST_TOUCH_UP;

    if (ev >= 0) {
        everest_engine_touch(s_engine, (int)pt.x, (int)pt.y, ev);
    }
}

static void everest_report_first_frame(lv_event_t *e)
{
    lv_display_t *disp = lv_event_get_current_target(e);
    if (!lv_display_flush_is_last(disp)) return;
    lv_display_remove_event_cb_with_user_data(disp, everest_report_first_frame, NULL);
    s_first_frame = true;
    printf("[Everest] first frame submitted\n");
}

static void everest_frame_timer(lv_timer_t *timer)
{
    (void)timer;
    if (!s_engine || !s_fb || !s_img_obj) return;

    uint32_t now = timer_get_ms();
    uint32_t dt = now - s_last_tick_ms;
    s_last_tick_ms = now;

    everest_weather_t w;
    fill_current_weather(&w);
    everest_engine_set_weather(s_engine, &w);

    if (everest_engine_consume_refresh_request(s_engine)) {
        s_force_refresh = true;
        os_sem_post(&s_cloud_wake);
    }
    if (everest_engine_consume_brightness_dirty(s_engine)) {
        devkit_backlight_set_percent((u8)everest_engine_get_brightness(s_engine));
    }

    bool direct = s_first_frame && lv_obj_get_child_count(lv_screen_active()) == 1;
    bool overlap = direct && s_spare && s_queued;
    if (overlap) {
        s_rotate_src = s_fb;
        os_sem_post(&s_rotate_start);
    }
    uint16_t *dest = overlap ? s_spare : s_fb;
    /* 只对完整经历过一次交接的备用缓冲省略第二次失效。
     * LVGL 首刷、回退、直送重新启动时，按可能被 CPU 读过处理。 */
    static bool spare_clean;
    ev_dma_clean = overlap && spare_clean;
    u32 t0 = get_system_us();
    ev_accel_t acc = ev_motion_poll(s_engine);
    everest_engine_step(s_engine, dt);
    int yaw, pitch;
    everest_engine_view(s_engine, &yaw, &pitch);
    static int min_x, max_x, min_y, max_y;
    if (!s_fps_frames) {
        min_x = max_x = yaw;
        min_y = max_y = pitch;
    }
    if (yaw < min_x) min_x = yaw;
    if (yaw > max_x) max_x = yaw;
    if (pitch < min_y) min_y = pitch;
    if (pitch > max_y) max_y = pitch;
    everest_engine_render(s_engine, dest);
    u32 t1 = get_system_us();
    uint16_t center = dest[170 * EVEREST_W + 610];
    DcuFlushinvRegion((u32 *)dest, EV_FRAME_BYTES);
    u32 t2 = get_system_us();
    s_draw_us += t1 - t0;
    s_cache_us += t2 - t1;
    if (overlap) {
        os_sem_pend(&s_rotate_done, 0);
        s_spare = s_fb;
        s_fb = dest;
        s_img_dsc.data = (const uint8_t *)dest;
        spare_clean = s_rotate_ok && !s_lvgl_read;
        if (s_rotate_ok) ++s_direct;
        else {
            lv_obj_invalidate(s_img_obj);
            s_queued = false;
        }
    } else if (direct && s_spare) {
        spare_clean = false;
        s_queued = true;
    } else {
        s_queued = false;
        if (direct && everest_present_rgb565((u8 *)dest, EVEREST_W, EVEREST_H))
            ++s_direct;
        else lv_obj_invalidate(s_img_obj);
        s_present_us += get_system_us() - t2;
    }
    s_lvgl_read = false;
    now = timer_get_ms();

    s_fps_frames++;
    if (now - s_fps_start_ms >= 5000u) {
        uint32_t span = now - s_fps_start_ms;
        uint32_t fps10 = span ? (s_fps_frames * 10000u) / span : 0u;
        printf("[Everest] fps=%u.%u heap=%d wifi=%d meteo=%d center=%04x\n",
               (unsigned)(fps10 / 10u), (unsigned)(fps10 % 10u),
               get_malloc_remain_heap_size(),
               w.wifi_online ? 1 : 0, w.valid ? 1 : 0,
               (unsigned)center);
        printf("[Everest] motion online=%d auto=%d samples=%u err=%u mg=%d,%d,%d yaw10=%d..%d pitch10=%d..%d\n",
               acc.online, everest_engine_get_auto_parallax(s_engine), acc.seq, acc.errors,
               acc.mg[0], acc.mg[1], acc.mg[2], min_x, max_x, min_y, max_y);
        u32 n = s_fps_frames;
        printf("[Everest] perf frames=%u direct=%u latched=%u ms=%u draw=%u lanes=%u/%u cache=%u present=%u rotate=%u wait=%u us\n",
               n, s_direct, everest_latched, span, s_draw_us/n, s_lane_us[0]/n, s_lane_us[1]/n,
               s_cache_us/n, s_present_us/n, everest_rotate_us/n, everest_wait_us/n);
        static u32 prev;
        u32 v = fb_lcd_get_vsync_cnt(0);
        printf("[Everest] scan=%u vsync_us=%u dma_wait_us=%u swap_to=%u\n",
               v-prev, fb_lcd_get_frame_period_us(0), ev_blit_us/n, everest_swap_timeouts);
        prev = v;
        ev_blit_us = 0;
        s_lane_us[0] = s_lane_us[1] = s_draw_us = s_cache_us = s_present_us = s_direct = 0;
        everest_rotate_us = everest_wait_us = everest_latched = 0;
        s_fps_start_ms = now;
        s_fps_frames = 0;
    }
}

void everest_start(void)
{
    printf("[Everest] starting 3D Cyber Everest 1280x452...\n");

    os_mutex_create(&s_cloud_lock);
    os_sem_create(&s_cloud_wake, 0);
    memset(&s_shared_weather, 0, sizeof(s_shared_weather));
    s_shared_weather.temp_c = -43.4f;
    s_shared_weather.pressure_hpa = 313.9f;
    s_shared_weather.wind_ms = 3.1f;
    s_shared_weather.cloud_pct = 34;

    /* Allocate 32-byte aligned full-screen RGB565 surface */
    s_fb_raw = (uint8_t *)malloc(EV_FRAME_BYTES + 32u);
    ASSERT(s_fb_raw, "[Everest] framebuffer alloc failed");
    s_fb = (uint16_t *)(((uintptr_t)s_fb_raw + 31u) & ~(uintptr_t)31u);
    DcuFlushinvRegion((u32 *)s_fb, EV_FRAME_BYTES);

    s_engine = everest_engine_create();
    ASSERT(s_engine, "[Everest] engine init failed");

    printf("[Everest] V5 DoF + 3D frustum alpenglow layers ready 1280x452 RGB565\n");

    os_mutex_create(&s_accel_lock);
    s_accel_started = thread_fork("ev_accel", 5, 1024, 0, NULL, ev_accel_task, NULL) == 0;
    if (!s_accel_started) puts("[Everest] motion worker unavailable\n");

    /* Spawn dual-core secondary render worker */
    os_sem_create(&s_worker_start, 0);
    os_sem_create(&s_worker_done, 0);
    /* 与 LVGL 同优先级，避免持续绘制阻塞 Wi-Fi 接收线程。 */
    if (thread_fork("ev_render_w", 4, 2048, 0, NULL, everest_render_worker, NULL) == 0) {
        s_worker_ready = true;
        everest_engine_set_dispatcher(s_engine, everest_dual_core_dispatch);
        printf("[Everest] dual-core SMP renderer enabled\n");
    }

    uint8_t *extra = (uint8_t *)malloc(EV_FRAME_BYTES + 32u);
    if (extra) {
        os_sem_create(&s_rotate_start, 0);
        os_sem_create(&s_rotate_done, 0);
        if (thread_fork("ev_rotate", 8, 2048, 0, NULL, everest_rotate_task, NULL) == 0) {
            s_spare = (uint16_t *)(((uintptr_t)extra + 31u) & ~(uintptr_t)31u);
            DcuFlushinvRegion((u32 *)s_spare, EV_FRAME_BYTES);
            printf("[Everest] rotation overlap ready\n");
        } else {
            free(extra);
        }
    }

    /* Render initial hero frame immediately before first LVGL flush */
    everest_engine_set_weather(s_engine, &s_shared_weather);
    everest_engine_step(s_engine, 16);
    everest_engine_render(s_engine, s_fb);
    DcuFlushRegion((u32 *)s_fb, EV_FRAME_BYTES);

    memset(&s_img_dsc, 0, sizeof(s_img_dsc));
    s_img_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_img_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_img_dsc.header.w = EVEREST_W;
    s_img_dsc.header.h = EVEREST_H;
    s_img_dsc.header.stride = EVEREST_W * 2u;
    s_img_dsc.data_size = EV_FRAME_BYTES;
    s_img_dsc.data = (const uint8_t *)s_fb;

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_img_obj = lv_image_create(scr);
    lv_image_set_src(s_img_obj, &s_img_dsc);
    lv_obj_add_event_cb(s_img_obj, everest_image_draw, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    lv_obj_set_pos(s_img_obj, 0, 0);
    lv_obj_set_size(s_img_obj, EVEREST_W, EVEREST_H);
    lv_obj_add_flag(s_img_obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_img_obj, everest_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_img_obj, everest_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_img_obj, everest_touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_img_obj, everest_touch_cb, LV_EVENT_PRESS_LOST, NULL);

    lv_display_add_event_cb(lv_display_get_default(), everest_report_first_frame, LV_EVENT_FLUSH_FINISH, NULL);

    /* Start saved Wi-Fi auto-connect & Open-Meteo summit telemetry thread */
    bool wifi_saved = everest_wifi_start();
    printf("[Everest] Wi-Fi started (saved_profile=%d)\n", wifi_saved ? 1 : 0);
    thread_fork("ev_cloud", 14, 2560, 0, NULL, everest_cloud_task, NULL);

    s_lane_us[0] = s_lane_us[1] = 0;
    s_last_tick_ms = timer_get_ms();
    s_fps_start_ms = s_last_tick_ms;
    s_fps_frames = 0;
    lv_timer_create(everest_frame_timer, 16, NULL);
    printf("[Everest] ready free_heap=%d\n", get_malloc_remain_heap_size());
}

#endif /* CONFIG_EVEREST */
