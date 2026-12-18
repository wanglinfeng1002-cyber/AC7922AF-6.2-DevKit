/* SPDX-License-Identifier: Apache-2.0
 * Codex 消息流: 右侧可滚动卡片列表, 每条 = 图标 + 标题 + 正文 + 时间.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "codex_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CODEX_FEED_USER = 0,
    CODEX_FEED_AGENT,
    CODEX_FEED_TOOL,
    CODEX_FEED_TASK_START,
    CODEX_FEED_TASK_DONE,
    CODEX_FEED_FAILED,
    CODEX_FEED_PROGRESS,
} codex_feed_kind_t;

typedef enum {
    CODEX_LIVE_PHASE = 0,     /* 更新第 1 行：思考摘要 / 阶段提示 / 等待确认 / 完成 / 出错 */
    CODEX_LIVE_ACTION,        /* 更新第 2 行：当前执行的命令 / 编辑的文件 / 检索目标 */
    CODEX_LIVE_RESULT_OK,     /* 工具成功返回：状态点与第 2 行徽章切为柔和绿色 */
    CODEX_LIVE_RESULT_ERR,    /* 工具失败返回：切为珊瑚红并展示报错摘要 */
    CODEX_LIVE_CLEAR_ACTION,  /* 新回合开始时清空第 2 行旧命令 */
    CODEX_LIVE_HIDE,          /* 进入待机/休眠时自动收起实时进度条 */
} codex_live_op_t;

lv_obj_t *codex_feed_create(lv_obj_t *parent);

/* 更新消息中心顶部的「当前执行进度条」（两行：思考摘要 + 实时命令/动作）。 */
void codex_feed_set_live(lv_obj_t *feed, codex_live_op_t op,
                         const char *tag, const char *text, uint32_t accent_hex);

/* 在顶部插入一条新消息. title 可 NULL (自动按 kind 推断). */
void codex_feed_add(lv_obj_t *feed, codex_feed_kind_t kind,
                    const char *title, const char *body);

/* 在顶部插入一条新消息, 优先显示上位机传入的本地时间. */
void codex_feed_add_with_time(lv_obj_t *feed, codex_feed_kind_t kind,
                              const char *title, const char *body,
                              const char *time_text);

/* 在顶部插入一条新消息, 并允许上位机指定项目图标和颜色. */
void codex_feed_add_project(lv_obj_t *feed, codex_feed_kind_t kind,
                            const char *title, const char *body,
                            const char *time_text, const char *icon_text,
                            uint32_t icon_bg);

/* 清空所有历史消息卡片并收起实时进度条（切换 AI 助手时调用）。 */
void codex_feed_clear(lv_obj_t *feed);

/* 标记新一轮对话开始：后续的进度卡片不再原位覆盖上一轮进度记录。 */
void codex_feed_mark_new_turn(lv_obj_t *feed);

typedef enum { CODEX_TASK_ACTIVE, CODEX_TASK_DONE, CODEX_TASK_REMOVE, CODEX_TASK_RESET, CODEX_TASK_EDIT } codex_task_state_t;
void codex_feed_set_task_detail(lv_obj_t *feed, const char *key, const char *summary, const char *rows);
void codex_feed_project_task(lv_obj_t *feed, const char *key, codex_task_state_t state,
                             const char *project, const char *text, const char *time,
                             uint32_t color, uint32_t elapsed);

/* 切换平台主题：false=ChatGPT 暖香槟象牙，true=Gemini 星光淡紫雾。 */
void codex_feed_set_theme(lv_obj_t *feed, const codex_theme_t *theme, bool workbuddy);

/* 同步上位机在线状态，驱动空状态提示卡（「等待电脑端连接…」/「已连接 · 等待对话」）。 */
void codex_feed_set_online(lv_obj_t *feed, bool online);

/* 展示或收起消息流顶部的「正在思考 / 回复中…」三点呼吸占位卡。 */
void codex_feed_set_thinking(lv_obj_t *feed, bool active, const char *hint);

#ifdef __cplusplus
}
#endif
