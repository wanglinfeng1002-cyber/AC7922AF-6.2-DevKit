/* PC 回归。在工程根目录编译，去掉 -DCONFIG_EVEREST 可复测纯 CPU 路径。
 * gcc -O3 -DCONFIG_EVEREST -Ifirmware/codex_pet/everest tests/everest_preview/pixel_test.c firmware/codex_pet/everest/everest_engine.c -lm -o .build/pixel_test
 */
#include "everest.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint16_t frame[EVEREST_H * EVEREST_W];

#ifdef CONFIG_EVEREST
static uint16_t *back;
static unsigned back_bytes;
static int pending;

uint32_t get_system_us(void) { return 0; }

void ev_prepare_back(uint16_t *src, unsigned bytes)
{
    back = src;
    back_bytes = bytes;
}

void ev_base_start(uint16_t *dst, uint16_t *src, int stride, int rows)
{
    assert(!pending && dst == frame && rows > 0 && rows <= EVEREST_H);
    assert(src >= back && stride >= EVEREST_W);
    assert((src - back + (rows-1)*stride + EVEREST_W) * sizeof(*src) <= back_bytes);
    pending = rows;
    memset(dst, 0xa5, rows * EVEREST_W * sizeof(*dst));
}

/* 故意延后到等待点才复制，检测两核是否提前写入 DMA2D 占用的行。 */
void ev_base_finish(uint16_t *dst, uint16_t *src, int stride, int rows)
{
    assert(pending == rows);
    for (int i = 0; i < rows * EVEREST_W; ++i) assert(dst[i] == 0xa5a5);
    for (int y = 0; y < rows; ++y)
        memcpy(dst + y*EVEREST_W, src + y*stride, EVEREST_W * sizeof(*dst));
    pending = 0;
}
#endif

static void odd_first(everest_lane_fn fn, void *ctx)
{
    fn(ctx, 1, 2);
    fn(ctx, 0, 2);
}

int main(void)
{
    everest_state_t *st = everest_engine_create();
    assert(st);
    everest_engine_set_dispatcher(st, odd_first);
    uint64_t hash = UINT64_C(14695981039346656037);
    /* 固定角度与漂移，涵盖四角、零位、左右伸缩和云层裁切。 */
    for (int n = 0; n < 360; ++n) {
        float yaw = n < 4 ? (n & 1 ? -16 : 16) : ((n * 37) % 129 - 64) * .25f;
        float pitch = n < 4 ? (n & 2 ? -8 : 10) : ((n * 13) % 73 - 32) * .25f;
        if (n == 4) yaw = pitch = 0;
        everest_engine_step(st, 33);
        everest_engine_set_camera(st, yaw, pitch, 0, 0);
        everest_engine_render(st, frame);
        for (int i = 0; i < EVEREST_W * EVEREST_H; ++i)
            hash = (hash ^ frame[i]) * UINT64_C(1099511628211);
    }
    everest_engine_destroy(st);
    printf("360 RGB565 frames: %016llx\n", (unsigned long long)hash);
    /* V5 三边景深、底部开放及越框云层，CPU 与 DMA2D 路径应一致。 */
    return hash != UINT64_C(0xf9bfdabd0623f33c);
}
