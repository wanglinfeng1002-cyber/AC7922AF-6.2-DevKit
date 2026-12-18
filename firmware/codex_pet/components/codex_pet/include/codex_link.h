#ifndef CODEX_LINK_H
#define CODEX_LINK_H

#include <stdbool.h>
#include <stdint.h>

/* Runs in the ADC callback. The samples remain valid only during the call. */
typedef void (*codex_mic_pcm_cb_t)(const int16_t *pcm, int samples, uint32_t sample_rate);
void codex_usb_mic_set_ambient_listener(codex_mic_pcm_cb_t cb);

static inline void codex_link_notify_usb_mic(bool active)
{
    (void)active;
}

static inline void codex_link_notify_voice_activity(bool active)
{
    (void)active;
}

#endif /* CODEX_LINK_H */
