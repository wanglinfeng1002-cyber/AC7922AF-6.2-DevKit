/* SPDX-License-Identifier: Apache-2.0
 * Codex 提示音: 非阻塞事件音效队列.
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CODEX_SOUND_CONNECT = 0,
    CODEX_SOUND_MESSAGE,
    CODEX_SOUND_WORKING,
    CODEX_SOUND_SUCCESS,
    CODEX_SOUND_ERROR,
    CODEX_SOUND_AVATAR,
    CODEX_SOUND_LOW_QUOTA,
    CODEX_SOUND_COUNT,
} codex_sound_id_t;

esp_err_t codex_sound_start(void);
void codex_sound_play(codex_sound_id_t sound);

/* 播放链路自检快照, 由 CDC 的 {"type":"diag"} 请求原样上报 (板子没有接调试串口)。 */
typedef struct {
    bool started;          /* 播放任务已创建 */
    bool enabled;          /* 未静音 */
    bool running;          /* 平台播放器当前有提示音在播 */
    unsigned queue;        /* 待播队列长度 */
    unsigned plays;        /* 累计成功启动的播放次数 */
    unsigned play_errors;  /* 累计启动失败次数 */
    unsigned finished;     /* 累计收到的结束/中止回调 */
    int last_error;        /* 最近一次启动失败的返回码 */
    int last_event;        /* 最近一次收到的播放器事件 */
    int last_play_ms;      /* 最近一次正常播完 (END) 距启动的毫秒数, 0 表示还没有 */
    int tone_pipeline;     /* "tone" 流程 UUID 查询结果, 0 表示没有 */
    int file_size;         /* 资源区 popup.mp3 的长度, 负值表示打不开 */
    int volume;            /* 提示音音量档位 */
    int volume_max;        /* 音量上限档位 */
    int pa_auto_mute;      /* DAC 是否负责功放静音 */
    int pa_port;           /* 功放控制引脚，-1 表示未配置 */
    int pa_level;          /* 引脚当前电平，-1 表示未配置 */
    int pa_mute_level;     /* 硬件静音电平 */
    char stream[240];      /* 当前数据流各节点状态的文本快照 */
} codex_sound_diag_t;
void codex_sound_get_diag(codex_sound_diag_t *out);
void codex_sound_set_enabled(bool enabled);
bool codex_sound_is_enabled(void);
bool codex_sound_toggle_enabled(void);
int codex_sound_get_volume_percent(void);
void codex_sound_set_volume_percent(int percent);
void codex_sound_save_volume_percent(void);

#ifdef __cplusplus
}
#endif
