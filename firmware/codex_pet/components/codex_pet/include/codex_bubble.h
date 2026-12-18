/* SPDX-License-Identifier: Apache-2.0
 * Codex 状态气泡: 宠物旁的紧凑圆角卡片, 显示后持续保留当前状态.
 */
#pragma once

#include <stdbool.h>
#include "lvgl.h"
#include "codex_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 在 parent 内创建气泡 (默认隐藏), 调用方负责按宠物位置对齐. */
lv_obj_t *codex_bubble_create(lv_obj_t *parent);

/* 显示一段状态文本, 自动淡入并替换旧内容. role: "thinking" / "system" 决定配色. */
void codex_bubble_show(lv_obj_t *bubble, const char *role, const char *text);

void codex_bubble_hide(lv_obj_t *bubble);

/* 切换平台主题：false=ChatGPT 暖象牙，true=Gemini 星光淡紫白。 */
void codex_bubble_set_theme(lv_obj_t *bubble, const codex_theme_t *theme);

#ifdef __cplusplus
}
#endif
