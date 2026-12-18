/* 工作台、消息卡和状态胶囊共用的角色配色。 */
#pragma once

#include <stdint.h>

typedef struct {
    uint32_t stage_bg;
    uint32_t stage_border;
    uint32_t panel_bg;
    uint32_t card_bg;
    uint32_t card_border;
    uint32_t card_shadow;
    uint32_t sep_col;
    uint32_t btn_bg;
    uint32_t btn_border;
    uint32_t btn_pressed;
    uint32_t btn_text;
    uint32_t text_primary;
    uint32_t text_strong;
    uint32_t text_sub;
    uint32_t text_muted;
    uint32_t text_faint;
    uint32_t pill_bg;
    uint32_t pill_border;
    uint32_t pill_pressed;
    uint32_t pill_text;
    uint32_t accent;
} codex_theme_t;

extern const codex_theme_t codex_theme_hunyuan_mint;
extern const codex_theme_t codex_theme_gpt;
extern const codex_theme_t codex_theme_gemini;
const codex_theme_t *codex_theme_for_persona(const char *persona);
void codex_ui_set_persona_theme(const char *persona);
