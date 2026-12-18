/* 将杰理 32 位毫秒时钟扩展为原版使用的 64 位单调微秒时钟。 */
#include "system/includes.h"
#include "esp_timer.h"

static OS_MUTEX clock_mutex;
static uint32_t previous_ms;
static uint64_t elapsed_ms;
static bool clock_ready;

void codex_clock_init(void)
{
    if (clock_ready) return;
    os_mutex_create(&clock_mutex);
    previous_ms = timer_get_ms();
    elapsed_ms = previous_ms;
    clock_ready = true;
}

int64_t esp_timer_get_time(void)
{
    /* codex_clock_init() 之前 clock_mutex 还是全零, pend 它会踩坏调度器。
     * 这种情况下直接退回 32 位毫秒时钟: 精度一样, 只是不做回绕扩展。 */
    if (!clock_ready) return (int64_t)timer_get_ms() * 1000;
    os_mutex_pend(&clock_mutex, 0);
    uint32_t current = timer_get_ms();
    elapsed_ms += (uint32_t)(current - previous_ms);
    previous_ms = current;
    int64_t result = (int64_t)elapsed_ms * 1000;
    os_mutex_post(&clock_mutex);
    return result;
}
