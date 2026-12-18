/* 🔧 ESP-IDF esp_timer.h 兼容 shim - 桥接到杰理 timer_get_ms */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern unsigned int timer_get_ms(void);
void codex_clock_init(void);
int64_t esp_timer_get_time(void);
#ifdef __cplusplus
}
#endif
