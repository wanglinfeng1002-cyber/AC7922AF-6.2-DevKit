#define SDL_MAIN_HANDLED
#include "pvz.h"
#include "pvz_sound.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>

static uint16_t g_draw_buf[PVZ_W * PVZ_H];
static SDL_Texture *g_tex;
static SDL_Renderer *g_ren;
static SDL_Window *g_win;
static lv_point_t g_ptr_pt;
static lv_indev_state_t g_ptr_state = LV_INDEV_STATE_RELEASED;
static uint32_t g_frames;

static void sim_flush(lv_display_t *display, const lv_area_t *area, uint8_t *px_map)
{
    (void)area;
    SDL_UpdateTexture(g_tex, NULL, px_map, PVZ_W * (int)sizeof(uint16_t));
    SDL_RenderClear(g_ren);
    SDL_RenderCopy(g_ren, g_tex, NULL, NULL);
    SDL_RenderPresent(g_ren);
    ++g_frames;
    lv_display_flush_ready(display);
}

static void sim_read_pointer(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = g_ptr_pt;
    data->state = g_ptr_state;
}

static void update_pointer(int mx, int my)
{
    int ww = PVZ_W, wh = PVZ_H;
    SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww <= 0) ww = PVZ_W;
    if (wh <= 0) wh = PVZ_H;
    int sx = (mx * PVZ_W) / ww;
    int sy = (my * PVZ_H) / wh;
    if (sx < 0) sx = 0; else if (sx >= PVZ_W) sx = PVZ_W - 1;
    if (sy < 0) sy = 0; else if (sy >= PVZ_H) sy = PVZ_H - 1;
    g_ptr_pt = (lv_point_t){ sx, sy };
}

static void audio_cb(void *userdata, Uint8 *stream, int len)
{
    (void)userdata;
    pvz_sound_mix_pcm((int16_t *)stream, (unsigned)len / sizeof(int16_t));
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    g_win = SDL_CreateWindow(
        "Plants vs. Zombies 6.2\" (1280x452) | Click: Sun/Card/Plant | 1-8:Card S:Shovel F:2X Space:Pause N:Stage R:Restart",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        PVZ_W, PVZ_H,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (!g_win) {
        SDL_Quit();
        return 1;
    }

    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g_ren) g_ren = SDL_CreateRenderer(g_win, -1, 0);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, PVZ_W, PVZ_H);

    lv_init();
    lv_display_t *display = lv_display_create(PVZ_W, PVZ_H);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, g_draw_buf, NULL, sizeof(g_draw_buf), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, sim_flush);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, sim_read_pointer);

    if (!pvz_create(lv_screen_active())) {
        fprintf(stderr, "pvz_create failed\n");
        return 1;
    }

    SDL_AudioSpec want = {0};
    want.freq = 16000;
    want.format = AUDIO_S16LSB;
    want.channels = 1;
    want.samples = 512;
    want.callback = audio_cb;
    SDL_AudioDeviceID audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (audio_dev) SDL_PauseAudioDevice(audio_dev, 0);

    uint32_t last_ms = SDL_GetTicks();
    bool running = true;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_KEYDOWN) {
                SDL_Keycode k = ev.key.keysym.sym;
                if (k == SDLK_ESCAPE) running = false;
                else if (k == SDLK_SPACE) pvz_toggle_pause();
                else if (k == SDLK_f) pvz_toggle_speed();
                else if (k == SDLK_m) pvz_toggle_mute();
                else if (k == SDLK_r) pvz_restart_stage();
                else if (k == SDLK_s) pvz_tap(PVZ_SHOVEL_X + 35, PVZ_SHOVEL_Y + 20);
                else if (k == SDLK_n) {
                    pvz_stats_t st;
                    pvz_get_stats(&st);
                    pvz_set_stage((st.stage + 1) % PVZ_STAGE_COUNT);
                } else if (k >= SDLK_1 && k <= SDLK_9) {
                    int slot = (int)(k - SDLK_1);
                    pvz_tap(PVZ_CARD_X0 + slot * PVZ_CARD_STEP + PVZ_CARD_W / 2, PVZ_CARD_Y0 + PVZ_CARD_H / 2);
                } else if (k == SDLK_0) {
                    pvz_tap(PVZ_CARD_X0 + 9 * PVZ_CARD_STEP + PVZ_CARD_W / 2, PVZ_CARD_Y0 + PVZ_CARD_H / 2);
                }
            } else if (ev.type == SDL_MOUSEMOTION) {
                update_pointer(ev.motion.x, ev.motion.y);
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                update_pointer(ev.button.x, ev.button.y);
                g_ptr_state = LV_INDEV_STATE_PRESSED;
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                update_pointer(ev.button.x, ev.button.y);
                g_ptr_state = LV_INDEV_STATE_RELEASED;
            }
        }

        uint32_t now = SDL_GetTicks();
        uint32_t dt = now - last_ms;
        last_ms = now;
        if (dt > 80u) dt = 80u;
        if (dt > 0u) lv_tick_inc(dt);
        lv_timer_handler();
        SDL_Delay(4);
    }

    if (audio_dev) SDL_CloseAudioDevice(audio_dev);
    pvz_destroy();
    lv_indev_delete(indev);
    lv_display_delete(display);
    SDL_DestroyTexture(g_tex);
    SDL_DestroyRenderer(g_ren);
    SDL_DestroyWindow(g_win);
    SDL_Quit();
    return 0;
}
