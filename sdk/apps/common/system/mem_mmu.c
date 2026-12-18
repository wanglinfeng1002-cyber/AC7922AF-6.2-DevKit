#include "app_config.h"
#include "generic/typedef.h"
#include "system/malloc.h"
#include "system/init.h"

#if defined CONFIG_MMU_ENABLE && defined CONFIG_NO_SDRAM_ENABLE

void *malloc(unsigned long size)
{
    return mmu_malloc(size);
}

void *calloc(unsigned long count, unsigned long size)
{
    return mmu_calloc(count, size);
}

void *zalloc(unsigned long size)
{
    return mmu_calloc(1, size);
}

void *realloc(void *rmem, unsigned long newsize)
{
    return mmu_realloc(rmem, newsize);
}

void free(void *p)
{
    mmu_free(p);
}

void *pvPortMalloc(unsigned long size)
{
    return mmu_malloc(size);
}

void vPortFree(void *pv)
{
    mmu_free(pv);
}

void *kmalloc(unsigned long size, int flags)
{
    return mmu_malloc(size);
}

void *vmalloc(unsigned long size)
{
    return mmu_malloc(size);
}

void vfree(void *addr)
{
    mmu_free(addr);
}

void *kzalloc(unsigned int len, int a)
{
    return mmu_calloc(1, len);
}

void kfree(void *p)
{
    mmu_free(p);
}

void memory_init(void)
{
    mmu_memory_init();
}

void malloc_dump(void)
{

}

void malloc_stats(void)
{
    mmu_stats();
}

#endif



#if defined CONFIG_MMU_ENABLE

void *ram_malloc(unsigned long size)
{
    return mmu_malloc(size);
}

void ram_free(void *rmem)
{
    mmu_free(rmem);
}

void *ram_calloc(unsigned long count, unsigned long size)
{
    return mmu_calloc(count, size);
}

void *ram_realloc(void *rmem, unsigned long newsize)
{
    return mmu_realloc(rmem, newsize);
}

void *ram_zalloc(unsigned long size)
{
    return mmu_calloc(1, size);
}

void ram_malloc_stats(void)
{
    mmu_stats();
}

#if !defined CONFIG_NO_SDRAM_ENABLE
static int ram_memory_init(void)
{
    mmu_memory_init();
    return 0;
}
early_initcall(ram_memory_init);
#endif

#endif



#if !defined CONFIG_MMU_ENABLE && defined CONFIG_NO_SDRAM_ENABLE

void *ram_malloc(unsigned long size)
{
    return malloc(size);
}

void ram_free(void *rmem)
{
    free(rmem);
}

void *ram_calloc(unsigned long count, unsigned long size)
{
    return calloc(count, size);
}

void *ram_realloc(void *rmem, unsigned long newsize)
{
    return realloc(rmem, newsize);
}

void *ram_zalloc(unsigned long size)
{
    return zalloc(size);
}

void ram_malloc_stats(void)
{
    malloc_stats();
}

#endif

extern u32 HEAP_BEGIN;
extern u32 HEAP_END;

u32 get_memory_heap_total_size(void)
{
    return (u32)&HEAP_END - (u32)&HEAP_BEGIN;
}

extern const int config_ext_memory_manager_enable;

__attribute__((always_inline))
void *app_malloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_malloc(size);
    } else {
        return malloc(size);
    }
}

__attribute__((always_inline))
void *app_zalloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_zalloc(size);
    } else {
        return zalloc(size);
    }
}

__attribute__((always_inline))
void *app_calloc(size_t nmemb, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_calloc(nmemb, size);
    } else {
        return calloc(nmemb, size);
    }
}

__attribute__((always_inline))
void *app_realloc(void *ptr, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_realloc(ptr, size);
    } else {
        return realloc(ptr, size);
    }
}

__attribute__((always_inline))
void app_free(void *ptr)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_free(ptr);
    } else {
        free(ptr);
    }
}

char *app_strdup(const char *s)
{
    if (!s) {
        return NULL;
    }

    size_t len = strlen(s) + 1;
    char *p = app_malloc(len);
    if (p) {
        memcpy(p, s, len);
    }
    return p;
}

__attribute__((always_inline))
void *fs_malloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_malloc(size);
    } else {
        return malloc(size);
    }
}

__attribute__((always_inline))
void *fs_zalloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_zalloc(size);
    } else {
        return zalloc(size);
    }
}

__attribute__((always_inline))
void fs_free(void *mem)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_free(mem);
    } else {
        free(mem);
    }
}

__attribute__((always_inline))
void *video_malloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_malloc(size);
    } else {
        return malloc(size);
    }
}

__attribute__((always_inline))
void *video_zalloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_zalloc(size);
    } else {
        return zalloc(size);
    }
}

__attribute__((always_inline))
void *video_calloc(size_t nmemb, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_calloc(nmemb, size);
    } else {
        return calloc(nmemb, size);
    }
}

__attribute__((always_inline))
void *video_realloc(void *ptr, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_realloc(ptr, size);
    } else {
        return realloc(ptr, size);
    }
}

__attribute__((always_inline))
void video_free(void *ptr)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_free(ptr);
    } else {
        free(ptr);
    }
}

__attribute__((always_inline))
void *ui_malloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_malloc(size);
    } else {
        return malloc(size);
    }
}

__attribute__((always_inline))
void *ui_zalloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_zalloc(size);
    } else {
        return zalloc(size);
    }
}

__attribute__((always_inline))
void *ui_calloc(size_t nmemb, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_calloc(nmemb, size);
    } else {
        return calloc(nmemb, size);
    }
}

__attribute__((always_inline))
void *ui_realloc(void *ptr, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_realloc(ptr, size);
    } else {
        return realloc(ptr, size);
    }
}

__attribute__((always_inline))
void ui_free(void *ptr)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_free(ptr);
    } else {
        free(ptr);
    }
}

char *ui_strdup(const char *s)
{
    if (!s) {
        return NULL;
    }

    size_t len = strlen(s) + 1;
    char *p = ui_malloc(len);
    if (p) {
        memcpy(p, s, len);
    }
    return p;
}

__attribute__((always_inline))
void *media_malloc(int module, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_malloc(size);
    } else {
        return malloc(size);
    }
}

__attribute__((always_inline))
void *media_zalloc(int module, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_zalloc(size);
    } else {
        return zalloc(size);
    }
}

__attribute__((always_inline))
void media_free(void *pv)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_free(pv);
    } else {
        free(pv);
    }
}

__attribute__((always_inline))
void *net_malloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_malloc(size);
    } else {
#if defined CONFIG_NO_SDRAM_ENABLE
        void *ptr = video_ram_malloc(size);
        if (ptr) {
            return ptr;
        }
#endif
        return malloc(size);
    }
}

__attribute__((always_inline))
void *net_calloc(size_t nmemb, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_calloc(nmemb, size);
    } else {
#if defined CONFIG_NO_SDRAM_ENABLE
        void *ptr = video_ram_calloc(nmemb, size);
        if (ptr) {
            return ptr;
        }
#endif
        return calloc(nmemb, size);
    }
}

__attribute__((always_inline))
void *net_realloc(void *rmem, size_t newsize)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_realloc(rmem, newsize);
    } else {
#if defined CONFIG_NO_SDRAM_ENABLE
        if ((u32)rmem > (u32)&HEAP_END) {
            return video_ram_realloc(rmem, newsize);
        }
#endif
        return realloc(rmem, newsize);
    }
}

__attribute__((always_inline))
void *net_zalloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_zalloc(size);
    } else {
#if defined CONFIG_NO_SDRAM_ENABLE
        void *ptr = video_ram_zalloc(size);
        if (ptr) {
            return ptr;
        }
#endif
        return zalloc(size);
    }
}

__attribute__((always_inline))
void net_free(void *ptr)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_free(ptr);
    } else {
#if defined CONFIG_NO_SDRAM_ENABLE
        if ((u32)ptr > (u32)&HEAP_END) {
            return video_ram_free(ptr);
        }
#endif
        free(ptr);
    }
}

char *net_strdup(const char *s)
{
    if (!s) {
        return NULL;
    }

    size_t len = strlen(s) + 1;
    char *p = net_malloc(len);
    if (p) {
        memcpy(p, s, len);
    }
    return p;
}

int vsnprintf(char *buf, unsigned long size, const char *fmt, va_list args);

int net_asprintf(char **ret, const char *format, ...)
{
    va_list ap;

    *ret = NULL;

    va_start(ap, format);
    int count = vsnprintf(NULL, 0, format, ap);
    va_end(ap);

    if (count >= 0) {
        char *buffer = net_malloc(count + 1);
        if (buffer == NULL) {
            *ret = NULL;
            return -1;
        }

        va_start(ap, format);
        count = vsnprintf(buffer, count + 1, format, ap);
        va_end(ap);

        if (count < 0) {
            net_free(buffer);
        } else {
            *ret = buffer;
        }
    }

    return count;
}

int ui_asprintf(char **ret, const char *format, ...)
{
    va_list ap;

    *ret = NULL;

    va_start(ap, format);
    int count = vsnprintf(NULL, 0, format, ap);
    va_end(ap);

    if (count >= 0) {
        char *buffer = ui_malloc(count + 1);
        if (buffer == NULL) {
            *ret = NULL;
            return -1;
        }

        va_start(ap, format);
        count = vsnprintf(buffer, count + 1, format, ap);
        va_end(ap);

        if (count < 0) {
            ui_free(buffer);
        } else {
            *ret = buffer;
        }
    }

    return count;
}

__attribute__((always_inline))
void *update_malloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_malloc(size);
    } else {
        return malloc(size);
    }
}

__attribute__((always_inline))
void *update_calloc(size_t nmemb, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_calloc(nmemb, size);
    } else {
        return calloc(nmemb, size);
    }
}

__attribute__((always_inline))
void *update_zalloc(size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_zalloc(size);
    } else {
        return zalloc(size);
    }
}

__attribute__((always_inline))
void *update_realloc(void *ptr, size_t size)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_realloc(ptr, size);
    } else {
        return realloc(ptr, size);
    }
}

__attribute__((always_inline))
void update_free(void *ptr)
{
    if (config_ext_memory_manager_enable) {
        return ext_memory_free(ptr);
    } else {
        free(ptr);
    }
}


#define WIFI_MAX_MEM_POOL_SIZE   (512 * 1024) //允许wifi使用的内存大小
static u8 wifi_mem_pool[WIFI_MAX_MEM_POOL_SIZE] sec(.wifi_mem_pool);

void *wifi_mem_pool_get_size(u32 *size)
{
    if (size) {
        *size = sizeof(wifi_mem_pool);
    }

    return wifi_mem_pool;
}

