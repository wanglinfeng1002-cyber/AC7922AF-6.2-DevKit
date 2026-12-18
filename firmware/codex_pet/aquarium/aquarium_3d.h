#ifndef DEVKIT_AQUARIUM_3D_H
#define DEVKIT_AQUARIUM_3D_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef struct {
    int x, y;          /* Screen center in pixels */
    int z;             /* Depth in tank units: ~ -96 (near glass) .. +120 (far) */
    int yaw;           /* 0..1023 (1024 = 360 deg; 0=+X right, 256=+Z viewer, 512=-X left, 768=-Z away) */
    int pitch;         /* -256..+256 (nose up/down) */
    int roll;          /* -256..+256 (body bank angle during turns) */
    int scale;         /* Base pixel half-length (~ 26..64) */
    int kind;          /* Species index 0..29 (skips retired eel 20) */
    unsigned phase;    /* Swim phase 0..255 */
    int wag_amp;       /* Spine tail wave amplitude */
    int wave_mode;     /* 0=tail, 1=serpentine, 2=wing, 3=rigid */
    int swell;         /* Puffer 3D inflation 0..420 */
    int energy;        /* Reaction highlight energy 0..300 */
    int theme;         /* 0=day, 1=sunset, 2=night */
    int stretch_x;     /* Optional Q8 width modifier (0 = 1.0x) */
    int stretch_y;     /* Optional Q8 height modifier (0 = 1.0x) */
    int tail_boost;    /* Optional Q8 caudal wave amplitude boost (0 = 1.0x) */
    int cave_shade;    /* Optional 0..220 cave shadow darkening when inside a 3D cave */
} aquarium_3d_params_t;

typedef struct {
    int x0, y0, x1, y1;
    bool drawn;
} aquarium_3d_bounds_t;

enum { AQUARIUM_3D_SHARK_SLOT = 30 };

/* Synchronous, UI task only. Jobs may borrow the caller's stack until
 * return. Each lane owns a distinct set of rows and its own output. */
typedef void (*aquarium_rows_fn)(void *job, int lane, int stride);
void aquarium_3d_run_rows(aquarium_rows_fn render, void *job);
bool aquarium_3d_init(void);
bool aquarium_3d_prepare_reload(void);
void aquarium_3d_finish_reload(bool commit);
void aquarium_3d_destroy(void);
bool aquarium_3d_ready(void);
unsigned aquarium_3d_cache_stats(size_t *bytes);
void aquarium_3d_visible_species(uint32_t mask);
/* True only while the next fish needs another slice. */
bool aquarium_3d_prefetch(int kind);
int aquarium_3d_atlas_species(void);
bool aquarium_3d_has_species(int kind);
bool aquarium_3d_has_shark(void);
bool aquarium_3d_render_thumb_argb8888(int kind, uint8_t *dest, int tw, int th);
aquarium_3d_bounds_t aquarium_3d_draw_fish(uint16_t *frame, int fb_w, int fb_h,
                                           const aquarium_3d_params_t *p);
aquarium_3d_bounds_t aquarium_3d_draw_shark(uint16_t *frame, int fb_w, int fb_h,
                                            int x, int y, int z, int yaw, int pitch,
                                            int width_px, unsigned phase, int theme);

#endif
