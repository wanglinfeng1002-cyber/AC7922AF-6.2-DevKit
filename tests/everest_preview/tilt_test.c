/* gcc -O3 -Ifirmware/codex_pet/everest tests/everest_preview/tilt_test.c firmware/codex_pet/everest/everest_engine.c -lm -o .build/tilt_test */
#include "everest.h"
#include <assert.h>
#include <string.h>

static uint16_t still[EVEREST_W * EVEREST_H], frame[EVEREST_W * EVEREST_H];
static int yaw, pitch;

static void hold(everest_state_t *st, int x, int y, int z, int frames)
{
    while (frames--) {
        everest_engine_gravity(st, x, y, z);
        everest_engine_step(st, 33);
    }
    everest_engine_view(st, &yaw, &pitch);
}

static void tap(everest_state_t *st, int x, int y)
{
    everest_engine_touch(st, x, y, EVEREST_TOUCH_DOWN);
    everest_engine_touch(st, x, y, EVEREST_TOUCH_UP);
}

int main(void)
{
    everest_state_t *st = everest_engine_create();
    assert(st && !everest_engine_get_auto_parallax(st));
    hold(st, 0, 0, 1000, 20);
    everest_engine_render(st, still);
    hold(st, -5, 4, 999, 180);
    everest_engine_render(st, frame);
    assert(!memcmp(still, frame, sizeof(frame)));
    hold(st, 340, 0, 940, 20);
    assert(yaw < -110 && pitch == 0);
    hold(st, -340, 0, 940, 20);
    assert(yaw > 110 && pitch == 0);
    hold(st, 0, 310, 950, 20);
    assert(yaw == 0 && pitch > 65);
    hold(st, 0, -310, 950, 20);
    assert(yaw == 0 && pitch < -65);
    hold(st, 0, 0, 1000, 30);
    hold(st, 2000, 500, 0, 30);
    assert(yaw == 0 && pitch == 0);
    everest_engine_touch(st, 10, 220, EVEREST_TOUCH_DOWN);
    everest_engine_touch(st, 160, 220, EVEREST_TOUCH_MOVE);
    everest_engine_touch(st, 160, 220, EVEREST_TOUCH_UP);
    hold(st, 0, 1000, 0, 20);
    tap(st, 90, 184);
    assert(everest_engine_get_auto_parallax(st));
    tap(st, 240, 184);
    hold(st, 0, 1000, 0, 30);
    assert(!everest_engine_get_auto_parallax(st) && yaw == 0 && pitch == 0);
    hold(st, 0, 940, -340, 20);
    assert(pitch > 65);
    everest_engine_destroy(st);
    return 0;
}
