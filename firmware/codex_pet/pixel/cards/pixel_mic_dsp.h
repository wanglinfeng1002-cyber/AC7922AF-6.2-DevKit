#pragma once

#include "pixel_deck.h"

/* Reset on the UI thread with the PCM listener detached. */
void pixel_mic_dsp_reset(void);
void pixel_mic_dsp_push_pcm(const int16_t *pcm, int samples, uint32_t sample_rate);
bool pixel_mic_dsp_analyze(uint8_t bands_out[PIXEL_BANDS], unsigned *left_out, unsigned *right_out);
