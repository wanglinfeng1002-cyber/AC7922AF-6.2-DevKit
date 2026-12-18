#include "codex_theme.h"
#include "codex_gpt_mjpg.h"
#include <string.h>

const codex_theme_t codex_theme_gpt = {
    .stage_bg = CODEX_GPT_BG_RGB888, .stage_border = 0xE6D7C5, .panel_bg = 0xF8F2EA,
    .card_bg = 0xFFFDF9, .card_border = 0xE8DDD0, .card_shadow = 0x8C735B,
    .sep_col = 0xEAE0D3, .btn_bg = 0xFFF8F3, .btn_border = 0xDEC9B1,
    .btn_pressed = 0xF3E6D6, .btn_text = 0x4A3A2B, .text_primary = 0x2B2118,
    .text_strong = 0x3F3126, .text_sub = 0x6E5D4F, .text_muted = 0x8C7B6B,
    .text_faint = 0x9C8B7A, .pill_bg = 0xF4ECE1, .pill_border = 0xE3D5C3,
    .pill_pressed = 0xE8DAC8, .pill_text = 0x4A3728, .accent = 0xD97706,
};

const codex_theme_t codex_theme_gemini = {
    .stage_bg = CODEX_GEMINI_BG_RGB888, .stage_border = 0xCFD6F0, .panel_bg = 0xEEF1FC,
    .card_bg = 0xF9FAFF, .card_border = 0xD5DCF5, .card_shadow = 0x5B63A8,
    .sep_col = 0xD8DFF5, .btn_bg = 0xF2F5FF, .btn_border = 0xC7D0F0,
    .btn_pressed = 0xE0E6FF, .btn_text = 0x32386B, .text_primary = 0x1E224A,
    .text_strong = 0x222652, .text_sub = 0x53598A, .text_muted = 0x6F75A8,
    .text_faint = 0x7E85B5, .pill_bg = 0xEAEFFF, .pill_border = 0xCBD4F5,
    .pill_pressed = 0xDCE3FF, .pill_text = 0x383E80, .accent = 0x4F46E5,
};

static const codex_theme_t codex_theme_deepseek = {
    .stage_bg = 0xD8F0F8, .stage_border = 0xB2D5E8, .panel_bg = 0xE8F4FB,
    .card_bg = 0xFAFDFF, .card_border = 0xC4DEEC, .card_shadow = 0x62899F,
    .sep_col = 0xCFDDEB, .btn_bg = 0xF3FAFE, .btn_border = 0xBAD7E7,
    .btn_pressed = 0xD5EAF6, .btn_text = 0x254F70, .text_primary = 0x17374C,
    .text_strong = 0x20475F, .text_sub = 0x395D73, .text_muted = 0x496C81,
    .text_faint = 0x597B8E, .pill_bg = 0xD9ECF7, .pill_border = 0xABCEDF,
    .pill_pressed = 0xC6E2F1, .pill_text = 0x205779, .accent = 0x147DA8,
};

static const codex_theme_t codex_theme_glm = {
    .stage_bg = 0xE0E4E0, .stage_border = 0xC5C4C0, .panel_bg = 0xEEEDEA,
    .card_bg = 0xFAFAF8, .card_border = 0xD3D1CC, .card_shadow = 0x73716C,
    .sep_col = 0xDCD9D4, .btn_bg = 0xF7F6F3, .btn_border = 0xC8C6C0,
    .btn_pressed = 0xDDDAD4, .btn_text = 0x454441, .text_primary = 0x2E302E,
    .text_strong = 0x383A38, .text_sub = 0x545651, .text_muted = 0x666762,
    .text_faint = 0x747570, .pill_bg = 0xE3E2DD, .pill_border = 0xC6C5BD,
    .pill_pressed = 0xD8D6CF, .pill_text = 0x41433E, .accent = 0x55595B,
};

static const codex_theme_t codex_theme_kimi = {
    .stage_bg = 0xE8E4F0, .stage_border = 0xCFC8E2, .panel_bg = 0xF0EDF8,
    .card_bg = 0xFCFBFF, .card_border = 0xDBD5E9, .card_shadow = 0x777196,
    .sep_col = 0xDED9EB, .btn_bg = 0xF7F5FC, .btn_border = 0xD0CAE2,
    .btn_pressed = 0xE3DDF0, .btn_text = 0x494268, .text_primary = 0x2D2949,
    .text_strong = 0x3A345A, .text_sub = 0x585173, .text_muted = 0x676081,
    .text_faint = 0x79738E, .pill_bg = 0xE8E4F2, .pill_border = 0xCCC4E1,
    .pill_pressed = 0xDFD9ED, .pill_text = 0x494171, .accent = 0x7754A1,
};

static const codex_theme_t codex_theme_minimax = {
    .stage_bg = 0xF8E4D8, .stage_border = 0xE7C1B4, .panel_bg = 0xFBF0EB,
    .card_bg = 0xFFFAF7, .card_border = 0xEBD0C6, .card_shadow = 0x9F7468,
    .sep_col = 0xECD8CF, .btn_bg = 0xFFF7F2, .btn_border = 0xE8C2B3,
    .btn_pressed = 0xF2D8CA, .btn_text = 0x74423B, .text_primary = 0x402B2A,
    .text_strong = 0x50312D, .text_sub = 0x77534C, .text_muted = 0x805E57,
    .text_faint = 0x8F6B62, .pill_bg = 0xF6E2D8, .pill_border = 0xE3B9AE,
    .pill_pressed = 0xEDD1C5, .pill_text = 0x763F38, .accent = 0xD96944,
};

static const codex_theme_t codex_theme_hunyuan = {
    .stage_bg = 0xD8F0E8, .stage_border = 0xB2D5C5, .panel_bg = 0xEBF5F0,
    .card_bg = 0xFAFFFB, .card_border = 0xC5DED1, .card_shadow = 0x567C69,
    .sep_col = 0xCDDFD5, .btn_bg = 0xF4FBF6, .btn_border = 0xB6D4C1,
    .btn_pressed = 0xD3EADC, .btn_text = 0x235743, .text_primary = 0x1B392F,
    .text_strong = 0x25493B, .text_sub = 0x405F50, .text_muted = 0x506F5E,
    .text_faint = 0x607E6C, .pill_bg = 0xDDEEE3, .pill_border = 0xAFCEBA,
    .pill_pressed = 0xCCE4D4, .pill_text = 0x285640, .accent = 0x187653,
};

/* 舞台底色与 TF 卡混元视频的 RGB565 底色一致。 */
const codex_theme_t codex_theme_hunyuan_mint = {
    .stage_bg = 0xD8F0E8, .stage_border = 0xCDE5DB, .panel_bg = 0xFBFDFC,
    .card_bg = 0xFFFFFF, .card_border = 0xC7E0D4, .card_shadow = 0x91AE9F,
    .sep_col = 0xD1E4DA, .btn_bg = 0xF7FCF9, .btn_border = 0xB7DCCA,
    .btn_pressed = 0xCEEBDB, .btn_text = 0x14533E, .text_primary = 0x10372C,
    .text_strong = 0x0B4432, .text_sub = 0x254E40, .text_muted = 0x4F705F,
    .text_faint = 0x587667, .pill_bg = 0xE2F3E9, .pill_border = 0xB4DDC7,
    .pill_pressed = 0xC7EBD7, .pill_text = 0x17563E, .accent = 0x168357,
};

static const codex_theme_t codex_theme_buddy = {
    .stage_bg = 0xE0F4EC, .stage_border = 0xB8DBD1, .panel_bg = 0xEAF5F1,
    .card_bg = 0xFAFFFC, .card_border = 0xD1E6DD, .card_shadow = 0x598478,
    .sep_col = 0xD6E8E0, .btn_bg = 0xF5FCF9, .btn_border = 0xBEDDCF,
    .btn_pressed = 0xD7EDE3, .btn_text = 0x295F4E, .text_primary = 0x193F34,
    .text_strong = 0x234D40, .text_sub = 0x41685A, .text_muted = 0x557465,
    .text_faint = 0x658577, .pill_bg = 0xDDEFE7, .pill_border = 0xB6D9CB,
    .pill_pressed = 0xCFE7DB, .pill_text = 0x285D4B, .accent = 0x09856D,
};

const codex_theme_t *codex_theme_for_persona(const char *persona)
{
    if (!persona) return &codex_theme_buddy;
    if (strcmp(persona, "gpt") == 0) return &codex_theme_gpt;
    if (strcmp(persona, "gemini") == 0) return &codex_theme_gemini;
    if (strcmp(persona, "deepseek") == 0) return &codex_theme_deepseek;
    if (strcmp(persona, "glm") == 0) return &codex_theme_glm;
    if (strcmp(persona, "kimi") == 0) return &codex_theme_kimi;
    if (strcmp(persona, "minimax") == 0) return &codex_theme_minimax;
    if (strcmp(persona, "hunyuan") == 0) return &codex_theme_hunyuan;
    return &codex_theme_buddy;
}
