#ifndef DEVKIT_AQUARIUM_SOUND_H
#define DEVKIT_AQUARIUM_SOUND_H
#include <stdbool.h>
#include <stdint.h>
typedef enum {
    AQUARIUM_SFX_SPLASH,
    AQUARIUM_SFX_BUBBLE,
    AQUARIUM_SFX_PUFFER,
    AQUARIUM_SFX_SCARE,
    AQUARIUM_SFX_HARPOON,
    AQUARIUM_SFX_NET,
    AQUARIUM_SFX_TRANQ,
    AQUARIUM_SFX_CATCH,
    AQUARIUM_SFX_SONG,
    AQUARIUM_SFX_COUNT
} aquarium_sfx_t;
void aquarium_sound_init(bool muted);
void aquarium_sound_shutdown(void);
void aquarium_sound_set_muted(bool muted);
bool aquarium_sound_is_muted(void);
void aquarium_sound_play(aquarium_sfx_t sfx);
void aquarium_sound_poll(void);
void aquarium_sound_get_counts(uint32_t counts[AQUARIUM_SFX_COUNT]);
void aquarium_sound_pcm_check(int *quiet_pct, int *ambient_peak, int *sfx_peak);
#endif
