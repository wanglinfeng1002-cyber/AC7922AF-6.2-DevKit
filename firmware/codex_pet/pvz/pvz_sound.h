#ifndef DEVKIT_PVZ_SOUND_H
#define DEVKIT_PVZ_SOUND_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PVZ_SFX_PLANT = 0,
    PVZ_SFX_SUN,
    PVZ_SFX_SHOOT,
    PVZ_SFX_SPLAT,
    PVZ_SFX_ICE,
    PVZ_SFX_CHOMP,
    PVZ_SFX_SHOVEL,
    PVZ_SFX_BOOM,
    PVZ_SFX_MOWER,
    PVZ_SFX_WAVE,
    PVZ_SFX_GROAN,
    PVZ_SFX_WIN,
    PVZ_SFX_LOSE,
    PVZ_SFX_ARMOR_METAL,
    PVZ_SFX_ARMOR_PLASTIC,
    PVZ_SFX_NEWS_MAD,
    PVZ_SFX_BUZZER,
    PVZ_SFX_CLICK,
    PVZ_SFX_READY_SET,
    PVZ_SFX_COUNT
} pvz_sfx_t;

typedef enum {
    PVZ_BGM_MENU = 0,
    PVZ_BGM_DAY,
    PVZ_BGM_NIGHT,
    PVZ_BGM_COUNT,
    PVZ_BGM_NONE = PVZ_BGM_COUNT
} pvz_bgm_t;

void pvz_sound_init(bool muted);
void pvz_sound_shutdown(void);
void pvz_sound_set_muted(bool muted);
bool pvz_sound_is_muted(void);
void pvz_sound_play(pvz_sfx_t sfx);
void pvz_sound_play_id(unsigned sfx_id);
void pvz_sound_set_bgm(pvz_bgm_t track);
void pvz_sound_set_ducked(bool ducked);
void pvz_sound_unload_bgm(void);
bool pvz_sound_load_pack(const char *sd_rel, const char *pc_name);
bool pvz_sound_reload_bgm(void);
bool pvz_sound_bgm_ready(void);
void pvz_sound_poll(void);
void pvz_sound_get_counts(uint32_t out[PVZ_SFX_COUNT]);

/* Pull 16 kHz mono signed 16-bit PCM samples (for PC SDL2 audio callback). */
void pvz_sound_mix_pcm(int16_t *out, unsigned frames);

#endif
