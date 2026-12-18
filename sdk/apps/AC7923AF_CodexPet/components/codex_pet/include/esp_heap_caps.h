/* ESP32 内存接口在杰理的等效实现：工程堆由 SDK 管理并使用 SDRAM。 */
#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_8BIT 0
static inline void *heap_caps_malloc(size_t size, unsigned caps)
{
    (void)caps;
    return malloc(size);
}
static inline void heap_caps_free(void *ptr) { free(ptr); }
