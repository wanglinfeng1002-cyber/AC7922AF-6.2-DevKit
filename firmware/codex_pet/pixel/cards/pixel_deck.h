#pragma once

#include "lvgl.h"

enum { PIXEL_BANDS = 24, PIXEL_COVER_SIZE = 158 };
enum { PIXEL_SEEK = 8, PIXEL_VOLUME = 16 };

void pixel_deck_start(void);
void pixel_deck_open(bool monitor);
bool pixel_deck_active(void);
void pixel_deck_check_frame(const uint16_t *frame, unsigned stride, unsigned w, unsigned h);
void pixel_deck_media(const char *title, const char *artist, const char *line,
                      bool playing, unsigned controls, unsigned elapsed, unsigned length);
void pixel_deck_media_detail(const char *previous, const char *next, const uint8_t *bands,
                             unsigned left, unsigned right);
void pixel_deck_mic_audio(const uint8_t *bands, unsigned left, unsigned right);
void pixel_deck_art(const uint16_t *pixels);
void pixel_deck_load(const int values[3], bool online);
void pixel_deck_telemetry(int temperature, unsigned used_mib, unsigned total_mib,
                          int down_kib, int up_kib);

/* Each reading is optional. An absent reading is represented by -1. */
typedef struct {
    int gpu_temp;
    int gpu_clock_mhz;
    int gpu_power_w;
    int gpu_fan_percent;
    int gpu_vram_used_mib;
    int gpu_vram_total_mib;
    int cpu_clock_mhz;
    int cpu_power_w;
    int cpu_fan_rpm;
    int pump_rpm;
    int hdd_temp;
    int drive_percent;
    int volume_percent;
    int fps;
} pixel_deck_ext_t;

void pixel_deck_telemetry_ext(const pixel_deck_ext_t *ext);
void pixel_deck_clock(uint32_t local_epoch);
void pixel_deck_weather(int temperature, int code);

/* Track-scoped actions use the same pending command and track-id check as the card. */
void player_request(const char *action);
