#ifndef _SCENE_SWITCH_H_
#define _SCENE_SWITCH_H_

#include "generic/typedef.h"

/* Minimal stubs for audio effect scene switching (not used in this project) */
u8 get_current_scene(void);
void set_default_scene(u8 index);
u8 get_music_eq_preset_index(void);
void set_music_eq_preset_index(u8 index);
void effect_scene_set(u8 scene);
void effect_scene_switch(void);
u8 get_mic_current_scene(void);
void mic_effect_scene_set(u8 scene);
void mic_effect_scene_switch(void);
void musci_vocal_remover_update_parm(void);

#endif /* _SCENE_SWITCH_H_ */
