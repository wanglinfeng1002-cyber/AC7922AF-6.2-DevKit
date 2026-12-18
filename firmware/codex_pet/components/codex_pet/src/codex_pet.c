/* SPDX-License-Identifier: Apache-2.0
 * 固定 GPT娘 (TF 卡 MJPEG 硬件解码) 宠物 widget 适配层。
 * 保持 codex_pet.h 全部对外 API 兼容 codex_link.c 协议处理，
 * 内部将状态变化路由到 codex_gpt_mjpg (storage/sd0/C/chipmoe/gpt/*.mjpg)。
 */

#include "codex_pet.h"
#include "codex_gpt_mjpg.h"
#include "codex_pet_storage.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "codex_pet";

lv_obj_t *codex_pet_create(lv_obj_t *parent)
{
    lv_obj_t *obj = codex_gpt_mjpg_create(parent);
    ESP_LOGI(TAG, "✅ 双角色动画舞台已创建 (TF 卡 400x400@24fps MJPEG)");
    return obj;
}

void codex_pet_set_display_size(lv_obj_t *pet, uint16_t width, uint16_t height)
{
    (void)pet;
    (void)width;
    (void)height;
    /* GPT娘使用 360x360 原生硬件解码尺寸，不做软件缩放。 */
}

void codex_pet_set_state(lv_obj_t *pet, codex_pet_state_t state)
{
    (void)pet;
    codex_gpt_mjpg_set_state(state);
}

codex_pet_state_t codex_pet_get_state(lv_obj_t *pet)
{
    (void)pet;
    return codex_gpt_mjpg_get_state();
}

bool codex_pet_set_avatar(lv_obj_t *pet, codex_pet_avatar_t avatar)
{
    (void)pet;
    (void)avatar;
    /* 宠物固定为 GPT娘，忽略像素宠物切换请求但返回 true 保持协议兼容。 */
    return true;
}

bool codex_pet_set_avatar_by_id(lv_obj_t *pet, const char *avatar_id)
{
    (void)pet;
    (void)avatar_id;
    return true;
}

void *codex_pet_prepare_external(void)
{
    /* 固定 GPT娘不需要展开 Flash 动态像素包，释放存储层映射后返回非空占位。 */
    codex_pet_storage_release_mapping();
    return NULL;
}

bool codex_pet_apply_external(lv_obj_t *pet, void *prepared)
{
    (void)pet;
    (void)prepared;
    return true;
}

void codex_pet_discard_external(void *prepared)
{
    (void)prepared;
}

bool codex_pet_reload_external(lv_obj_t *pet)
{
    (void)pet;
    return true;
}

bool codex_pet_showing_external(lv_obj_t *pet, const char *avatar_id)
{
    (void)pet;
    (void)avatar_id;
    /* 返回 true，避免上位机重复触发像素包重传。 */
    return true;
}

codex_pet_avatar_t codex_pet_get_avatar(lv_obj_t *pet)
{
    (void)pet;
    return CODEX_PET_AVATAR_CODEX;
}

const char *codex_pet_avatar_id(codex_pet_avatar_t avatar)
{
    (void)avatar;
    return "gpt";
}

const char *codex_pet_avatar_name(codex_pet_avatar_t avatar)
{
    (void)avatar;
    return "GPT娘";
}

bool codex_pet_avatar_from_id(const char *avatar_id, codex_pet_avatar_t *out)
{
    if (!avatar_id || !out) {
        return false;
    }
    *out = CODEX_PET_AVATAR_CODEX;
    return true;
}
