/* 宠物界面字体与 LVGL 初始化：
 * 优先通过 FreeType 加载 TF 卡上的免费可商用字体思源黑体 (SourceHanSansSC-Medium, SIL OFL 1.1)，
 * 完整支持全部汉字、希腊字母 (Ω/μ/Φ 等)、数学及工程符号；未插卡时回退内置位图字体。 */

#include "app_config.h"

#ifdef USE_LVGL_V9_UI_DEMO

#include <stdint.h>
#include <stdio.h>
#include "lvgl.h"
#include "codex_pet_font.h"
#include "lv_port_disp.h"
#include "lv_port_indev.h"
#include "lv_port_fs.h"
#include "system/includes.h"
#include "os/os_api.h"

extern uint32_t timer_get_ms(void);
extern int storage_device_ready(void);
extern lv_display_t *lv_port_get_disp(uint8_t id);
extern void codex_pet_ui_create(lv_display_t *disp);

#define CODEX_SD_FONT_PATH CONFIG_ROOT_PATH "chipmoe/font.otf"

/* 🅰️ Codex UI 共享字体 (供 codex_main.c / codex_gpt_mjpg.c 通过 extern 引用) */
const lv_font_t *codex_font_small  = &font_dingtalk_20;
const lv_font_t *codex_font_normal = &font_dingtalk_20;
const lv_font_t *codex_font_big    = &font_dingtalk_40;

static void codex_load_commercial_font(void)
{
#if LV_USE_FREETYPE && !(defined(CONFIG_CODEX_USB_SD_TRANSFER) && CONFIG_CODEX_USB_SD_TRANSFER)
    /* 最多等待 1.5s 让 SD0 完成挂载，确保冷启动即加载思源黑体 */
    for (int i = 0; i < 30; ++i) {
        if (storage_device_ready()) {
            break;
        }
        os_time_dly(5);
    }

    FILE *fp = fopen(CODEX_SD_FONT_PATH, "rb");
    if (!fp) {
        printf("⚠️ 未找到 TF 卡商用字体 %s，暂用内置字体兜底\n", CODEX_SD_FONT_PATH);
        return;
    }
    fclose(fp);

    lv_font_t *f20 = lv_freetype_font_create(CODEX_SD_FONT_PATH,
                                             LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                             20,
                                             LV_FREETYPE_FONT_STYLE_NORMAL);
    lv_font_t *f36 = lv_freetype_font_create(CODEX_SD_FONT_PATH,
                                             LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                             36,
                                             LV_FREETYPE_FONT_STYLE_NORMAL);
    if (f20) {
        codex_font_small  = f20;
        codex_font_normal = f20;
        if (f36) {
            codex_font_big = f36;
        }
        printf("✅ 已加载 TF 卡可商用思源黑体 (SourceHanSansSC-Medium, 20px/36px)\n");
    } else {
        printf("⚠️ FreeType 加载 %s 失败，回退内置字体\n", CODEX_SD_FONT_PATH);
    }
#else
    printf("ℹ️ 使用内置字体兜底\n");
#endif
}

void lvgl_v9_gui_init(void)
{
    printf("🎨 LVGL v9 + Codex Pet 初始化开始\n");

    lv_init();
    lv_port_fs_init();
    lv_port_disp_init();
    lv_port_indev_init();
    lv_tick_set_cb(&timer_get_ms);

    codex_load_commercial_font();

    lv_display_t *main_disp = lv_port_get_disp(0);
    if (!main_disp) {
        printf("❌ LCD0 未创建, UI 无法显示\n");
        return;
    }
    codex_pet_ui_create(main_disp);
    printf("✅ Codex Pet UI 初始化完成\n");
}

#endif
