/*
 * 🔊 Codex Pet 音频兼容层 stub
 *
 * 杰理 SDK 音频框架默认假设有 a2dp/esco/le_audio/uac 等业务路径,
 * 但本工程只用 SD 卡 mp3 file_player 播放提示音。这里提供最小空实现,
 * 满足 media.a / clock.c 中的 weak 引用, 避免拉回完整音箱业务。
 *
 * 参考: apps/sd_video_player/components/sd_video_compat/sd_video_compat.c
 */
#include <stdbool.h>
#include "generic/typedef.h"
#include "device_event.h"

#ifndef CONFIG_BT_ENABLE
/* 🔇 TWS 关闭: media.a/audio_syncts.c 依赖此 const */
const int CONFIG_BTCTLER_TWS_ENABLE = 0;
#endif

void audio_adc_file_init(void)
{
}

void audio_all_adc_file_init(void)
{
}

bool le_audio_player_is_playing(void)
{
    return false;
}

bool esco_player_is_playing(u8 *btaddr)
{
    (void)btaddr;
    return false;
}

void a2dp_energy_detect_handler(int *arg)
{
    (void)arg;
}

int usb_audio_event_handler(struct device_event *event)
{
    (void)event;
    return 0;
}

int get_eff_default_param(int arg)
{
    (void)arg;
    return 0;
}

/* 🎤 杰理 SDK 拼写错误的函数名 musci_vocal_remover_*: media.a / clock.c 中有引用 */
void musci_vocal_remover_update_parm(void)
{
}
