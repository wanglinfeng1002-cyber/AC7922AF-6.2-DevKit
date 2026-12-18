/* 🔧 ESP-IDF esp_err.h 兼容 shim
 *
 * 源工程 (ESP32-P4) 的 codex_pet 组件用 esp_err_t 回报错误, 素材传输协议还会
 * 把 esp_err_to_name() 的字符串原样发回上位机 ("error" 字段). 这里保持同名
 * 常量与同样的字符串, 上位机不需要区分板子平台.
 */
#pragma once

typedef int esp_err_t;

#define ESP_OK                   0
#define ESP_FAIL                -1

#define ESP_ERR_NO_MEM          -2
#define ESP_ERR_INVALID_ARG     -3
#define ESP_ERR_INVALID_STATE   -4
#define ESP_ERR_INVALID_SIZE    -5
#define ESP_ERR_NOT_FOUND       -6
#define ESP_ERR_NOT_SUPPORTED   -7
#define ESP_ERR_TIMEOUT         -8
#define ESP_ERR_INVALID_CRC     -9
#define ESP_ERR_NOT_FINISHED    -10

#ifdef __cplusplus
extern "C" {
#endif

/* 与 IDF 的名字保持一致, 便于上位机沿用既有错误文案. */
static inline const char *esp_err_to_name(esp_err_t err)
{
    switch (err) {
    case ESP_OK:                 return "ESP_OK";
    case ESP_FAIL:               return "ESP_FAIL";
    case ESP_ERR_NO_MEM:         return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG:    return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE:  return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE:   return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND:      return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED:  return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT:        return "ESP_ERR_TIMEOUT";
    case ESP_ERR_INVALID_CRC:    return "ESP_ERR_INVALID_CRC";
    case ESP_ERR_NOT_FINISHED:   return "ESP_ERR_NOT_FINISHED";
    default:                     return "ESP_ERR_UNKNOWN";
    }
}

#ifdef __cplusplus
}
#endif
