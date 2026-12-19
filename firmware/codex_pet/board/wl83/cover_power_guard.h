#ifndef DEVKIT_POWER_GUARD_H
#define DEVKIT_POWER_GUARD_H

#include <stdbool.h>
#include <stdint.h>

enum { COVER_POWER_SAFE_DUTY = 30, COVER_POWER_MAX_DUTY = 100 };

typedef struct {
    uint32_t stable_since, raised_at;
    uint8_t duty_limit;
    bool stable;
} cover_power_guard_t;

static inline void cover_power_guard_update(cover_power_guard_t *guard, uint32_t now,
                                             bool weak, bool healthy)
{
    if (weak) guard->duty_limit = COVER_POWER_SAFE_DUTY;
    if (weak || !healthy) {
        guard->stable = false;
        return;
    }
    if (!guard->stable) {
        guard->stable = true;
        guard->stable_since = now;
        guard->raised_at = now;
        return;
    }
    if (guard->duty_limit < COVER_POWER_MAX_DUTY &&
        now - guard->stable_since >= 20000u && now - guard->raised_at >= 4000u) {
        guard->duty_limit += 5;
        guard->raised_at = now;
    }
}

#endif
