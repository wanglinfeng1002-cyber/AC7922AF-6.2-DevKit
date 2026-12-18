#include "lvgl.h"
#include <stdlib.h>

/* 杰理 SDK 的扩展入口由电脑端软件渲染适配。 */
lv_image_src_t lv_get_img_src_type(const char *path)
{
    (void)path;
    return LV_IMAGE_SRC_FILE;
}

uint32_t rand32(void)
{
    return ((uint32_t)rand() << 16) ^ (uint32_t)rand();
}

void lv_jl_bin_decoder_init(void) {}

void lv_port_refr_now(lv_display_t *display)
{
    lv_refr_now(display);
}
