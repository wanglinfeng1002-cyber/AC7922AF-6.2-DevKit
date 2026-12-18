/* SPDX-License-Identifier: Apache-2.0
 * GPT娘 TF 卡裸 MJPEG 硬件解码播放器 (320x400 @ 12fps，全量 19 态支持)
 * 复用 TF 卡素材目录: storage/sd0/C/chipmoe/gpt/<state>.mjpg
 */
#pragma once

#include "codex_pet_assets.h"
#include "lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 与 400x400 专属高清 GPT娘 / Gemini娘 MJPEG 硬件解码后的底色像素级一致 */
#define CODEX_GPT_BG_RGB888    0xFFEFDE
#define CODEX_GPT_BG_RGB565    0xFF7B
#define CODEX_GEMINI_BG_RGB888 0xE7EBFF
#define CODEX_GEMINI_BG_RGB565 0xE75F
#define CODEX_GPT_W            400
#define CODEX_GPT_H            400
#define CODEX_GPT_FPS          24

/* 在 parent 下创建 320x400 的 GPT娘动画对象并启动后台硬件解码任务。 */
lv_obj_t *codex_gpt_mjpg_create(lv_obj_t *parent);

/* 切换 Codex Pet 状态，自动映射到对应的 GPT娘 MJPEG 片段。 */
void codex_gpt_mjpg_set_state(codex_pet_state_t state);

/* 直接播放指定名称的扩展动画（如 "listen" / "create" / "retry" / "await_user" / "offline" / "sleep"）。 */
void codex_gpt_mjpg_play_override(const char *clip_name, bool loop);

/* 直接进入 await_user 等待用户确认态（30 秒无新动态后自动切回待机轮播）。 */
void codex_gpt_mjpg_enter_await_user(void);

/* 语音听写开关（开启时锁定播放 listen 动画，关闭后自动恢复常规状态）。 */
void codex_gpt_mjpg_set_listening(bool listening);

/* 通知上位机连接状态（离线时自动切 offline，重连时唤醒）。 */
void codex_gpt_mjpg_set_online(bool online);

/* 通知有新的活跃事件（重置 5 分钟自动休眠计时器）。 */
void codex_gpt_mjpg_notify_activity(void);

/* 获取当前状态。 */
codex_pet_state_t codex_gpt_mjpg_get_state(void);

/* 当前是否处于日常待机或休眠态（用于自动淡出隐藏状态胶囊）。 */
bool codex_gpt_mjpg_is_idle_or_sleep(void);

/* 当前是否已成功从 TF 卡解码出画面。 */
bool codex_gpt_mjpg_is_ready(void);

/* 切换角色素材目录（如 "gpt" 或 "gemini" -> chipmoe/<persona>/*.mjpg），并触发一次 wake 登场动画。 */
void codex_gpt_mjpg_set_persona(const char *persona);
void codex_gpt_mjpg_set_codebuddy_model(const char *family);

#ifdef __cplusplus
}
#endif
