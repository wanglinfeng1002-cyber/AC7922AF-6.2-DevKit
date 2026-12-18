#ifndef TOUCH_AXS15260_H
#define TOUCH_AXS15260_H

#include "generic/typedef.h"

struct touch_sample {
    u16 x;
    u16 y;
    bool pressed;
};

int touch_axs15260_init(void);
bool touch_axs15260_poll(struct touch_sample *sample);

#endif
