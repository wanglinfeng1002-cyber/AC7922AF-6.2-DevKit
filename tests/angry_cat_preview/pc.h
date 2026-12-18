#pragma once
#include <stdint.h>
#define ui_malloc malloc
#define ui_realloc realloc
#define ui_free free
#ifdef PREVIEW_IMAGE
#include "src/draw/lv_image_decoder.h"
lv_image_src_t lv_get_img_src_type(const char *);
#endif
uint32_t rand32(void);
