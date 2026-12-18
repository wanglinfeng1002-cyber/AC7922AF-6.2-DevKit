#ifndef CODEX_EMOJI_FONT_H
#define CODEX_EMOJI_FONT_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 为任意基础字体包装内联彩色 Emoji + 缺失符号兜底三层字体链：
 *   1. 彩色 Emoji 优先层（20x20 ARGB8888，含 ✅ ⚠️ ❌ 🚀 🔧 等，并零宽吸收 FE0F/ZWJ/肤色修饰符）
 *   2. 基础字体层（FreeType 思源黑体或内置位图字体，完整中英文零开销直通）
 *   3. 缺失单色符号 & 未知 Emoji 零宽防豆腐兜底层（补齐 ▸ 等符号，杜绝 □ 占位框） */
const lv_font_t *codex_emoji_wrap_font(const lv_font_t *base_font);

#ifdef __cplusplus
}
#endif

#endif /* CODEX_EMOJI_FONT_H */
