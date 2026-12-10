#ifdef AUDIO_SUPPORT_MS_EXTENSIONS
#pragma bss_seg(".audio.data.bss")
#pragma data_seg(".audio.data")
#pragma const_seg(".audio.text.const")
#pragma code_seg(".audio.text")
#endif

#include "audio_voice_changer_api.h"
#include "app_config.h"

#if TCFG_VOICE_CHANGER_NODE_ENABLE

void audio_esco_ul_voice_change(u32 sound_mode)
{
    audio_voice_changer_mode_switch(NODE_UUID_VOICE_CHANGER, "esco_vchanger", sound_mode);
}

#endif
