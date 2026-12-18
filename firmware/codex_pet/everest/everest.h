#ifndef DEVKIT_EVEREST_H
#define DEVKIT_EVEREST_H

#include <stdbool.h>
#include <stdint.h>

enum {
    EVEREST_W = 1280,
    EVEREST_H = 452,
    EVEREST_MIN_BRIGHTNESS = 15,
    EVEREST_MAX_BRIGHTNESS = 100,
};

enum {
    EVEREST_TOUCH_DOWN = 0,
    EVEREST_TOUCH_MOVE = 1,
    EVEREST_TOUCH_UP   = 2,
};

typedef struct {
    bool valid;          /* True once live Open-Meteo data has been fetched */
    bool syncing;        /* True while an HTTPS refresh is in progress */
    bool wifi_online;    /* True when Wi-Fi has DHCP IP */
    float temp_c;        /* e.g. -43.4 */
    float pressure_hpa;  /* e.g. 313.9 */
    float wind_ms;       /* e.g. 3.1 */
    int cloud_pct;       /* 0..100 */
    char updated_hm[8];  /* e.g. "20:15" */
    char wifi_ssid[33];
    /* Beijing wall clock (UTC+8) */
    bool clock_valid;
    int year, month, day, hour, minute, second;
} everest_weather_t;

/* Optional multi-core lane callback (lane in 0..lanes-1). */
typedef void (*everest_lane_fn)(void *ctx, int lane, int lanes);
typedef void (*everest_dispatch_fn)(everest_lane_fn fn, void *ctx);

typedef struct everest_state everest_state_t;

everest_state_t *everest_engine_create(void);
void everest_engine_destroy(everest_state_t *st);

void everest_engine_set_dispatcher(everest_state_t *st, everest_dispatch_fn fn);
void everest_engine_set_weather(everest_state_t *st, const everest_weather_t *w);
void everest_engine_set_hud(everest_state_t *st, bool visible);
bool everest_engine_get_hud(const everest_state_t *st);
void everest_engine_set_auto_parallax(everest_state_t *st, bool enabled);
bool everest_engine_get_auto_parallax(const everest_state_t *st);
void everest_engine_gravity(everest_state_t *st, int x_mg, int y_mg, int z_mg);
void everest_engine_view(const everest_state_t *st, int *yaw10, int *pitch10);
void everest_engine_set_camera(everest_state_t *st, float yaw, float pitch, float shift_x, float shift_y);
void everest_engine_set_brightness(everest_state_t *st, int pct);
int  everest_engine_get_brightness(const everest_state_t *st);
bool everest_engine_consume_brightness_dirty(everest_state_t *st);
bool everest_engine_consume_refresh_request(everest_state_t *st);

void everest_engine_step(everest_state_t *st, uint32_t dt_ms);
void everest_engine_render(everest_state_t *st, uint16_t *fb_rgb565);
bool everest_engine_touch(everest_state_t *st, int x, int y, int event_type);

#ifdef CONFIG_EVEREST
void everest_start(void);
#endif

#endif /* DEVKIT_EVEREST_H */
