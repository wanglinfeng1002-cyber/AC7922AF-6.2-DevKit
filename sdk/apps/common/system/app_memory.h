#ifndef __APP_MEMORY_H__
#define __APP_MEMORY_H__

#include <stddef.h>

/*
 * 应用层动态内存接口(配套动态开关DDR低功耗方案, 实现见 apps/common/system/mem_mmu.c):
 * CONFIG_EXT_MEMORY_POWEROFF_ENABLE 使能时路由到外挂内存堆(sdram可下电区,
 * 避免占用内部RAM堆, DDR下电时整堆作废重建), 否则等价于普通malloc。
 * 注意: ext堆为独立dlmalloc实例, app_malloc分配的内存必须用app_free释放,
 * 不可与普通malloc/free跨堆混用; DDR下电期间存活的代码禁止使用本接口。
 */
void *app_malloc(size_t size);
void *app_zalloc(size_t size);
void *app_calloc(size_t nmemb, size_t size);
void *app_realloc(void *ptr, size_t size);
void app_free(void *ptr);
char *app_strdup(const char *s);

#endif
