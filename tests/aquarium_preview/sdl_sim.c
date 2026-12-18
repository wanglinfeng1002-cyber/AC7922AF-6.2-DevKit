#define SDL_MAIN_HANDLED
#include "aquarium.h"
#include "aquarium_3d.h"
#include "aquarium_link.h"
#include "aquarium_sound.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t draw_buf[AQUARIUM_W * AQUARIUM_H];
static SDL_Texture *sdl_tex;
static SDL_Renderer *sdl_ren;
static SDL_Window *sdl_win;
static lv_point_t pointer_pt;
static lv_indev_state_t pointer_state = LV_INDEV_STATE_RELEASED;
static uint32_t frame_count;

static uint32_t vm_slots[2][41];
static uint16_t vm_sizes[2];

int aquarium_test_vm_read(uint16_t key, void *data, uint16_t size)
{
    int slot = (int)key - 32;
    if ((unsigned)slot >= 2u || !vm_sizes[slot] || vm_sizes[slot] > size) return -1;
    memcpy(data, vm_slots[slot], vm_sizes[slot]);
    return vm_sizes[slot];
}

int aquarium_test_vm_write(uint16_t key, const void *data, uint16_t size)
{
    int slot = (int)key - 32;
    if ((unsigned)slot >= 2u || size > sizeof(vm_slots[slot])) return -1;
    memcpy(vm_slots[slot], data, size);
    vm_sizes[slot] = size;
    return size;
}

static void sim_flush(lv_display_t *display, const lv_area_t *area, uint8_t *px_map)
{
    (void)area;
    SDL_UpdateTexture(sdl_tex, NULL, px_map, AQUARIUM_W * (int)sizeof(uint16_t));
    SDL_RenderClear(sdl_ren);
    SDL_RenderCopy(sdl_ren, sdl_tex, NULL, NULL);
    SDL_RenderPresent(sdl_ren);
    ++frame_count;
    lv_display_flush_ready(display);
}

static void sim_read_pointer(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = pointer_pt;
    data->state = pointer_state;
}

static void update_pointer(int mx, int my)
{
    int ww = AQUARIUM_W, wh = AQUARIUM_H;
    SDL_GetWindowSize(sdl_win, &ww, &wh);
    if (ww <= 0) ww = AQUARIUM_W;
    if (wh <= 0) wh = AQUARIUM_H;
    int sx = (mx * AQUARIUM_W) / ww;
    int sy = (my * AQUARIUM_H) / wh;
    if (sx < 0) sx = 0;
    if (sx >= AQUARIUM_W) sx = AQUARIUM_W - 1;
    if (sy < 0) sy = 0;
    if (sy >= AQUARIUM_H) sy = AQUARIUM_H - 1;
    pointer_pt = (lv_point_t){ sx, sy };
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    sdl_win = SDL_CreateWindow(
        "Cyber Aquarium 3D - LVGL Simulator (Click:Feed/Tap | Left/Top Swipe:Menu | T:Theme | S:Shark | Esc:Quit)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        AQUARIUM_W, AQUARIUM_H,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (!sdl_win) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    sdl_ren = SDL_CreateRenderer(sdl_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!sdl_ren) sdl_ren = SDL_CreateRenderer(sdl_win, -1, 0);
    if (!sdl_ren) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(sdl_win);
        SDL_Quit();
        return 1;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    sdl_tex = SDL_CreateTexture(sdl_ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING,
                                AQUARIUM_W, AQUARIUM_H);
    if (!sdl_tex) {
        fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        SDL_DestroyRenderer(sdl_ren);
        SDL_DestroyWindow(sdl_win);
        SDL_Quit();
        return 1;
    }

    lv_init();
    lv_display_t *display = lv_display_create(AQUARIUM_W, AQUARIUM_H);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, sim_flush);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, sim_read_pointer);

    if (!aquarium_create(lv_screen_active())) {
        fprintf(stderr, "aquarium_create failed\n");
        return 1;
    }
    printf("[AquariumSim] 3D engine=%s\n", aquarium_3d_ready() ? "ready" : "fallback");
    fflush(stdout);

    uint32_t last_ms = SDL_GetTicks();
    uint32_t fps_ms = last_ms;
    uint32_t fps_frames = 0;
    bool running = true;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_KEYDOWN) {
                if (ev.key.keysym.sym == SDLK_ESCAPE) running = false;
                else if (ev.key.keysym.sym == SDLK_t) aquarium_cycle_theme();
                else if (ev.key.keysym.sym == SDLK_s) aquarium_trigger_shark();
                else if (ev.key.keysym.sym == SDLK_f) aquarium_feed_at(AQUARIUM_W / 2, 80);
            } else if (ev.type == SDL_MOUSEMOTION) {
                update_pointer(ev.motion.x, ev.motion.y);
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                update_pointer(ev.button.x, ev.button.y);
                pointer_state = LV_INDEV_STATE_PRESSED;
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                update_pointer(ev.button.x, ev.button.y);
                pointer_state = LV_INDEV_STATE_RELEASED;
            }
        }

        uint32_t now_ms = SDL_GetTicks();
        uint32_t dt = now_ms - last_ms;
        last_ms = now_ms;
        if (dt > 100u) dt = 100u;
        if (dt > 0u) lv_tick_inc(dt);

        uint32_t before = frame_count;
        lv_timer_handler();
        if (frame_count != before) ++fps_frames;

        if (now_ms - fps_ms >= 5000u) {
            printf("[AquariumSim] %.1f FPS (%u frames in %u ms)\n",
                   (double)fps_frames * 1000.0 / (double)(now_ms - fps_ms),
                   fps_frames, now_ms - fps_ms);
            fflush(stdout);
            fps_frames = 0;
            fps_ms = now_ms;
        }
        SDL_Delay(4);
    }

    aquarium_destroy();
    lv_indev_delete(indev);
    lv_display_delete(display);
    SDL_DestroyTexture(sdl_tex);
    SDL_DestroyRenderer(sdl_ren);
    SDL_DestroyWindow(sdl_win);
    SDL_Quit();
    return 0;
}
