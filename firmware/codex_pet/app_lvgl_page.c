/* 宠物界面字体与 LVGL 初始化：
 * 优先通过 FreeType 加载 TF 卡上的免费可商用字体思源黑体 (SourceHanSansSC-Medium, SIL OFL 1.1)，
 * 完整支持全部汉字、希腊字母 (Ω/μ/Φ 等)、数学及工程符号；未插卡时回退内置位图字体。 */

#include "app_config.h"

#ifdef USE_LVGL_V9_UI_DEMO

#include <stdint.h>
#include <stdio.h>
#include "lvgl.h"
#include "codex_pet_font.h"
#include "codex_emoji_font.h"
#include "lv_port_disp.h"
#include "lv_port_indev.h"
#include "lv_port_fs.h"
#include "system/includes.h"
#include "os/os_api.h"
#if   defined(CONFIG_AQUARIUM)
#include "aquarium/aquarium.h"
#elif defined(CONFIG_PVZ)
#include "pvz/pvz.h"
#endif

extern uint32_t timer_get_ms(void);
extern int storage_device_ready(void);
extern const char *codex_sd_root_path(void);
extern lv_display_t *lv_port_get_disp(uint8_t id);
extern void codex_pet_ui_create(lv_display_t *disp);

#define CODEX_SD_FONT_REL "chipmoe/font.otf"

/* 🅰️ Codex UI 共享字体 (供 codex_main.c / codex_gpt_mjpg.c 通过 extern 引用) */
#if defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
const lv_font_t *codex_font_small  = NULL;
const lv_font_t *codex_font_normal = NULL;
const lv_font_t *codex_font_big    = NULL;
#else
const lv_font_t *codex_font_small  = &font_dingtalk_20;
const lv_font_t *codex_font_normal = &font_dingtalk_20;
const lv_font_t *codex_font_big    = &font_dingtalk_40;

static void log_squared_glyph(const char *role, const lv_font_t *font)
{
    lv_font_glyph_dsc_t g;
    if (lv_font_get_glyph_dsc(font, &g, 0x00b2, 'C') && !g.is_placeholder && g.box_w && g.box_h) {
        printf("[FONT] %s U+00B2 %ux%u ofs_y=%d\n", role, (unsigned)g.box_w, (unsigned)g.box_h, (int)g.ofs_y);
    } else {
        printf("[FONT] %s U+00B2 missing\n", role);
    }
}

static void codex_load_commercial_font(void)
{
    const lv_font_t *base_small  = &font_dingtalk_20;
    const lv_font_t *base_normal = &font_dingtalk_20;
    const lv_font_t *base_big    = &font_dingtalk_40;

#if LV_USE_FREETYPE && !(defined(CONFIG_CODEX_USB_SD_TRANSFER) && CONFIG_CODEX_USB_SD_TRANSFER)
    /* 在拉起 LCD 背光之前最多等待 3.0s 让 SD0 完成挂载，规避冷启功耗叠加并触发失败重挂载 */
    uint32_t t0 = timer_get_ms();
    int sd_ok = 0;
    for (int i = 0; i < 60; ++i) {
        if (storage_device_ready()) {
            sd_ok = 1;
            break;
        }
        os_time_dly(5);
    }
    const char *sd_root = codex_sd_root_path();
    char font_path[96];
    snprintf(font_path, sizeof(font_path), "%s%s", sd_root, CODEX_SD_FONT_REL);
    printf("[FONT] SD0 ready=%d root=%s elapsed=%u ms\n", sd_ok, sd_root, (unsigned)(timer_get_ms() - t0));

    FILE *fp = sd_ok ? fopen(font_path, "rb") : NULL;
    if (!fp) {
        printf("⚠️ 未找到 TF 卡商用字体 %s (sd_ok=%d)，暂用内置字体 + Emoji 层兜底\n",
               font_path, sd_ok);
    } else {
        fclose(fp);
        lv_font_t *f20 = lv_freetype_font_create(font_path,
                                                 LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                                 20,
                                                 LV_FREETYPE_FONT_STYLE_NORMAL);
        lv_font_t *f36 = lv_freetype_font_create(font_path,
                                                 LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                                 36,
                                                 LV_FREETYPE_FONT_STYLE_NORMAL);
        if (f20) {
            /* 精简版 TF 字体可能缺少 ²。LVGL 优先使用字体自带字形。 */
            f20->fallback = &font_superscript_two_20;
            base_small  = f20;
            base_normal = f20;
            if (f36) {
                f36->fallback = &font_superscript_two_36;
                base_big = f36;
            }
            printf("✅ 已加载 TF 卡可商用思源黑体 (SourceHanSansSC-Medium, 20px/36px) + 彩色 Emoji 层\n");
        } else {
            if (f36) {
                lv_freetype_font_delete(f36);
            }
            printf("⚠️ FreeType 加载 %s 失败，回退内置字体 + Emoji 层\n", font_path);
        }
    }
#else
    printf("ℹ️ 使用内置字体 + 彩色 Emoji 层兜底\n");
#endif

    codex_font_small  = codex_emoji_wrap_font(base_small);
    codex_font_normal = codex_emoji_wrap_font(base_normal);
    codex_font_big    = codex_emoji_wrap_font(base_big);
    log_squared_glyph("body", codex_font_normal);
    log_squared_glyph("title", codex_font_big);
}
#endif

void lvgl_v9_gui_init(void)
{
    printf("🎨 LVGL v9 + Codex Pet 初始化开始\n");

    lv_init();
    lv_tick_set_cb(&timer_get_ms);
    lv_port_fs_init();

    /* 先在背光未开启的干净电源环境下挂载 SD0 并加载思源黑体，再初始化 LCD 与触摸 */
#if !defined(CONFIG_AQUARIUM) && !defined(CONFIG_PVZ)
    codex_load_commercial_font();
#endif

    lv_port_disp_init();
    lv_port_indev_init();

    lv_display_t *main_disp = lv_port_get_disp(0);
    if (!main_disp) {
        printf("❌ LCD0 未创建, UI 无法显示\n");
        return;
    }
#if   defined(CONFIG_AQUARIUM)
    aquarium_start();
#elif defined(CONFIG_PVZ)
    pvz_start();
#else
    codex_pet_ui_create(main_disp);
    printf("✅ Codex Pet UI 初始化完成\n");
#endif
}

#endif
