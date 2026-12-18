/* SPDX-License-Identifier: Apache-2.0
 * Codex 数据链路: USB CDC-ACM JSONL 协议 (v5).
 *
 * 每行一个完整 JSON, 顶层可携带 "v":<int> 协议版本号 (当前 = 5).
 * 板端与 PC 双向通信, 字符集 UTF-8, 换行符 '\n' 或 '\r' 都视为帧边界.
 *
 * == PC -> 板 ==
 *   对话事件 (会创建消息卡 + 切换宠物状态 + 更新气泡):
 *     user_message     { type, text, time, project, project_icon, project_color }
 *     agent_message    { type, text, time, project, project_icon, project_color }
 *     reasoning        { type, text, time, project*, ... }
 *     function_call    { type, text, time, project*, ... }
 *     tool_result      { type, text, time, project*, ... }
 *     task_started     { type, time, project*, ... }
 *     task_complete    { type, time, project*, ... }
 *     failed           { type, text, time, project*, ... }
 *
 *   用量同步 (只更新左下 Token 卡, 不动状态):
 *     token_count      { type, total_tokens, primary_percent, secondary_percent,
 *                        primary_reset, secondary_reset, plan,
 *                        primary_window_minutes }
 *   一周额度优先取 secondary，secondary 未知时回退到 primary。
 *   Plus 等含 5 小时短窗口的套餐: primary=5小时, secondary=1周,
 *   两者同时有效时额度卡显示 5 小时格; 否则 5 小时格保持隐藏。
 *   plan 为订阅类型 (plus/pro/prolite/...), 空串或缺失时徽章不更新。
 *   任意事件可在顶层附带 total_tokens 字段, 板端会顺便刷一次用量.
 *
 *   伪打字机增量帧 (PC 端把完整 agent_message 拆成 N 帧, 只更新气泡):
 *     bubble           { type, role, text }
 *                      role = "agent"|"thinking"|"user"|"system" 决定文字颜色;
 *                      text 一般是累积截尾文本 (约 100 字符).
 *                      不创建消息卡, 不切宠物状态, 不刷用量.
 *
 *   会话状态 (只写日志, 不动屏幕控制态):
 *     session_status   { type, model, effort, tps_tenths, fast, config_effort }
 *                       model         = 当前会话模型名, 例如 "gpt-5.6-sol";
 *                       effort        = 当前 turn 的推理强度 (turn_context);
 *                       tps_tenths    = 输出 token/秒 ×10 (保留, 屏幕不再显示);
 *                       fast          = config.toml service_tier 是否为 priority
 *                                       (Desktop 的"倍速"开关), 缺失时不动;
 *                       config_effort = config.toml 里的默认强度。
 *
 *   桌面控制状态与应答 (额度卡顶行的模型/强度/闪电都由这两个事件驱动):
 *     control_status   { type, available, context, model, effort_label, fast }
 *                       context = 32 位十六进制会话指纹, 板端回请求时原样带回;
 *                       available=false 或 context 长度不足时标签显示"未就绪"。
 *     control_result   { type, ok, request_id, request_context, available,
 *                        context, model, effort_label, fast, error }
 *                       request_id / request_context 必须与板端请求一致, 否则
 *                       视为过期应答丢弃; 板端 15 秒未收到应答会回退待定态。
 *
 *   听写(语音对话)应答: 板端点 logo 后上位机点 Desktop 的"听写"/"转录并发送"
 *     dictation_set    { type, ok, on, error }   on=true 正在听写
 *
 *   宠物形象 (设备端本地内置或素材分区):
 *     pet_avatar       { type, avatar, source, ack }
 *                       avatar = "codex|dewey|fireball|rocky|seedy|stacky|bsod|null-signal"
 *                       source = "builtin" 用固件内置帧表, 否则优先用素材分区;
 *                       ack=true 时板端切换完成后回 avatar_selected。
 *
 *   动态素材下发 (JSON 控制帧 + 紧随其后的裸二进制数据):
 *     avatar_status    { type }                      -> 板端回 avatar_status 快照
 *     avatar_begin     { type, size, avatar, sha256 } -> 板端回 avatar_ready
 *                       之后 PC 直接连续发 size 字节素材包原始数据,
 *                       收满后板端回 avatar_received。
 *     avatar_commit    { type }                      -> 板端回 avatar_committed
 *     avatar_activate  { type, slot, avatar, sha256 } -> 板端回 avatar_activated
 *     avatar_abort     { type }                      -> 板端回 avatar_aborted
 *
 *   握手补救:
 *     hello            { type }   // 上位机没等到 hello 时显式索要一次, 板端原样重发 hello
 *
 * == 板 -> PC ==
 *     hello            { type, v, fw_ver, name, boot_id, avatar_proto,
 *                        avatar, avatar_sha256, avatar_size }
 *                      DTR/RTS 翻起时主动发; boot_id 每次上电随机生成,
 *                      上位机据此区分"设备真的重启了"和"只是重新打开串口",
 *                      只有 boot_id 变化才需要补发历史消息。
 *     version_mismatch { type, v, board_v, pc_v }    // 收到的事件 v 与本机不一致
 *     control_sync     { type }                      // 控制状态未确认, 请求刷新
 *     control_request  { type, request_id, context, action }
 *                       action = "cycle_effort" | "toggle_fast"
 *     set_dictation    { type, action }              // 用户点 logo: toggle = 空闲则开始听写, 听写中则转录并发送
 *     avatar_status / avatar_ready / avatar_received / avatar_committed /
 *     avatar_activated / avatar_aborted / avatar_timeout / avatar_selected
 *
 * 板端接收行上限 LINE_BUF_SIZE (32768), 超过会丢整行并打 warning.
 */
#pragma once

#include <stdbool.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CODEX_PROVIDER_CODEX = 0,
    CODEX_PROVIDER_GEMINI = 1,
    CODEX_PROVIDER_CODEBUDDY = 2,
} codex_provider_t;

static inline const char *codex_provider_id(codex_provider_t provider)
{
    switch (provider) {
    case CODEX_PROVIDER_CODEX: return "codex";
    case CODEX_PROVIDER_GEMINI: return "gemini";
    case CODEX_PROVIDER_CODEBUDDY: return "codebuddy";
    default: return "";
    }
}

static inline const char *codex_provider_title(codex_provider_t provider)
{
    switch (provider) {
    case CODEX_PROVIDER_CODEX: return "ChatGPT";
    case CODEX_PROVIDER_GEMINI: return "Gemini";
    case CODEX_PROVIDER_CODEBUDDY: return "CodeBuddy";
    default: return "";
    }
}

void codex_ui_set_voice_state(bool dictating, bool speaking);
void codex_ui_set_speaking(bool speaking);
void codex_link_notify_voice_activity(bool speaking);
void codex_ui_set_fast_state(bool enabled, bool pending);
void codex_ui_set_token_total(int64_t value);
void codex_ui_set_context_window(int window);

typedef struct {
    lv_obj_t *pet;
    lv_obj_t *feed;
    lv_obj_t *bubble;
    lv_obj_t *token_total_label;
    lv_obj_t *weekly_quota_bar;
    lv_obj_t *weekly_quota_label;
    lv_obj_t *weekly_reset_label;
    lv_obj_t *five_quota_cell;    /* 短窗口行容器, 无双窗口数据时隐藏 */
    lv_obj_t *five_caption_label; /* 短窗口行标题, 按 primary_window_minutes 命名 */
    lv_obj_t *five_quota_bar;
    lv_obj_t *five_quota_label;
    lv_obj_t *five_reset_label;
    lv_obj_t *plan_label;         /* 标题旁订阅徽章, 收到 plan 前隐藏 */
    void (*set_workbuddy_usage)(bool workbuddy, const char *credits, const char *balance, bool balance_pending);
    lv_obj_t *session_model_label;
    lv_obj_t *session_effort_label;
    lv_obj_t *fast_icon;          /* 倍速闪电图标 (lv_image), 可点击, recolor 表示状态 */
    lv_obj_t *logo_icon;          /* 左上角图标触摸区 */
    /* 短窗口行显示/隐藏时切换额度卡紧凑档并让宠物避让, 由 codex_main.c 实现。 */
    void (*set_dual_quota)(bool dual);
} codex_link_ui_t;

/* 横竖屏重建 UI 后刷新目标对象, 避免 USB 事件写到旧控件. */
void codex_link_update_ui(const codex_link_ui_t *ui);

/* 启动 USB CDC + RX 处理. 收到事件后会在 LVGL 上下文更新整组 UI. */
void codex_link_start(const codex_link_ui_t *ui);

/* 触摸强度标签: 请求上位机把 Desktop 的推理强度切到下一档, 标签先显示
 * 待定态, 收到 control_result 应答后定格. 必须在 LVGL 上下文调用. */
void codex_link_cycle_effort(void);

/* 触摸倍速标签: 请求上位机切换 service_tier, 收到应答后定格. */
void codex_link_toggle_fast(void);

/* 触摸左上角 logo 或人物: 切换语音听写并发送硬件 HID 快捷键. */
void codex_link_toggle_dictation(void);

/* USB 麦克风硬件启停回调（由 codex_usb_mic.c 调用，用于自动同步设备端倾听状态）。 */
void codex_link_notify_usb_mic(bool active);

/* codex_main.c 每秒调用一次的保活入口: 只唤醒收发任务, 让它复核 CDC 的 DTR
 * 与会话代次; hello 由收发任务在检测到连接后发送, 这里不发探针也不会停止。 */
void codex_link_handshake_tick(void);

/* 切换当前展示的 AI 平台 (CODEX / GEMINI)，并通知上位机切换推送源。 */
void codex_link_set_provider(codex_provider_t provider);
codex_provider_t codex_link_get_provider(void);
bool codex_link_uses_workbuddy(void);

/* 点击 Gemini 双额度区时，向主机请求刷新一次 Antigravity Usage 额度。 */
void codex_link_request_quota_refresh(void);

#ifdef __cplusplus
}
#endif
