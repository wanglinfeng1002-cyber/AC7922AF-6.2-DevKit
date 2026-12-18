/* SPDX-License-Identifier: Apache-2.0
 * Codex 像素宠物 LVGL widget.
 *
 * 单例 widget: 一个 lv_image 按照官方动画表自动切帧, 通过状态切换驱动.
 */
#pragma once

#include "codex_pet_assets.h"
#include "lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 创建宠物到 parent 下, 居中显示. 必须在 LVGL 锁内调用. */
lv_obj_t *codex_pet_create(lv_obj_t *parent);

/* 设置屏幕占位上限，按实际帧尺寸等比缩放，切换内置/动态素材时自动更新。 */
void codex_pet_set_display_size(lv_obj_t *pet, uint16_t width, uint16_t height);

/* 切换状态. 立即重启该状态的动画循环. */
void codex_pet_set_state(lv_obj_t *pet, codex_pet_state_t state);

codex_pet_state_t codex_pet_get_state(lv_obj_t *pet);

/* 切换宠物形象. id 与 Codex 客户端保持一致: codex/dewey/fireball/... */
bool codex_pet_set_avatar(lv_obj_t *pet, codex_pet_avatar_t avatar);
bool codex_pet_set_avatar_by_id(lv_obj_t *pet, const char *avatar_id);
/* 两段式热切换。素材展开要几 MB 的 malloc + 逐像素转换，放在 LVGL 锁内会把
 * 界面卡住，所以拆成"锁外准备 / 锁内应用"：
 *   prepare  —— 必须在 LVGL 锁外调用，返回句柄，失败返回 NULL；
 *   apply    —— 必须在 LVGL 锁内（或 LVGL 任务内）调用，只换指针 + 切帧；
 *   discard  —— apply 没成功时用它释放句柄。
 * apply 成功后句柄归模块所有，调用方不要再碰。 */
void *codex_pet_prepare_external(void);
bool codex_pet_apply_external(lv_obj_t *pet, void *prepared);
void codex_pet_discard_external(void *prepared);

/* prepare + apply 的便捷封装，供单线程上下文（上电初始化）使用。 */
bool codex_pet_reload_external(lv_obj_t *pet);

/* 当前显示的是否就是分区里 id 为 avatar_id 的动态素材。必须在 LVGL 锁内调用。 */
bool codex_pet_showing_external(lv_obj_t *pet, const char *avatar_id);

codex_pet_avatar_t codex_pet_get_avatar(lv_obj_t *pet);
const char *codex_pet_avatar_id(codex_pet_avatar_t avatar);
const char *codex_pet_avatar_name(codex_pet_avatar_t avatar);
bool codex_pet_avatar_from_id(const char *avatar_id, codex_pet_avatar_t *out);

#ifdef __cplusplus
}
#endif
