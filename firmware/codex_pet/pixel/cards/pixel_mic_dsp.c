#include "pixel_mic_dsp.h"
#include <string.h>

enum {
    FFT_SIZE = 256, FFT_Q = 14, FFT_ONE = 1 << FFT_Q,
    SILENCE_FLOOR = 12, AGC_MIN = 192, NOISE_Q = 8
};

static const uint8_t band_edges[PIXEL_BANDS + 1] = {
    2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 16, 19,
    22, 26, 31, 37, 44, 52, 62, 73, 85, 97, 109, 121
};

static int16_t pcm_slots[2][FFT_SIZE];
static unsigned write_idx, write_count, decim_count;
static uint32_t input_rate;
/* 48 kHz → 16 kHz，31 个抽头按 Q14 归一化。
 * Hamming 窗，截止频率 6960 Hz。双写历史让卷积不需要逐点取模。 */
static const int16_t lowpass[31] = {
    25,6,-32,-73,-62,50,217,271,41,-432,-793,-532,629,2424,4078,4750,
    4078,2424,629,-532,-793,-432,41,271,217,50,-62,-73,-32,6,25
};
static int16_t history[62];
static unsigned head;

static int16_t filtered_sample(void)
{
    int32_t sum = 0;
    for (unsigned i = 0; i < 31; ++i) sum += (int32_t)history[head+i] * lowpass[i];
    sum = (sum + 8192) >> 14;
    return sum > 32767 ? 32767 : (sum < -32768 ? -32768 : (int16_t)sum);
}
static int ready_buf = -1;

static int16_t hann[FFT_SIZE], twiddle_re[FFT_SIZE / 2], twiddle_im[FFT_SIZE / 2];
static int32_t fft_re[FFT_SIZE], fft_im[FFT_SIZE];
static int32_t noise_floor[PIXEL_BANDS];
static int32_t agc_peak = AGC_MIN;
static bool tables_ready;

void pixel_mic_dsp_reset(void)
{
    write_idx = write_count = decim_count = input_rate = 0;
    __atomic_store_n(&ready_buf, -1, __ATOMIC_RELAXED);
    memset(noise_floor, 0, sizeof(noise_floor));
    agc_peak = AGC_MIN;
}

void pixel_mic_dsp_push_pcm(const int16_t *pcm, int samples, uint32_t sample_rate)
{
    if (!pcm || samples <= 0 || (sample_rate != 16000 && sample_rate != 48000)) return;
    if (sample_rate != input_rate) {
        input_rate = sample_rate;
        head = write_count = decim_count = 0;
        memset(history, 0, sizeof(history));
    }
    for (int i = 0; i < samples; ++i) {
        int16_t sample = pcm[i];
        if (sample_rate == 48000) {
            history[head] = history[head + 31] = sample;
            if (++head == 31) head = 0;
            if (++decim_count < 3) continue;
            decim_count = 0;
            sample = filtered_sample();
        }
        pcm_slots[write_idx][write_count++] = sample;
        if (write_count != FFT_SIZE) continue;
        write_count = 0;
        /* The reader releases its slot after copying. Drop a frame if it is still busy. */
        if (__atomic_load_n(&ready_buf, __ATOMIC_ACQUIRE) == -1) {
            __atomic_store_n(&ready_buf, (int)write_idx, __ATOMIC_RELEASE);
            write_idx ^= 1u;
        }
    }
}

/* LVGL uses integer degrees. Interpolate once when building the Q14 tables. */
static int32_t trig_q14(unsigned step, unsigned steps, int phase)
{
    const int angle = (int)(step * 360u / steps) + phase;
    const int frac = (int)(step * 360u % steps);
    const int32_t a = lv_trigo_cos(angle);
    const int32_t b = lv_trigo_cos(angle + 1);
    return (a + (b - a) * frac / (int)steps) / (LV_TRIGO_SIN_MAX / FFT_ONE);
}

static void init_tables(void)
{
    for (unsigned i = 0; i < FFT_SIZE; ++i)
        hann[i] = (FFT_ONE - trig_q14(i, FFT_SIZE - 1, 0)) / 2;
    for (unsigned i = 0; i < FFT_SIZE / 2; ++i) {
        twiddle_re[i] = trig_q14(i, FFT_SIZE, 0);
        twiddle_im[i] = trig_q14(i, FFT_SIZE, 90);
    }
    tables_ready = true;
}

static void transform(void)
{
    for (unsigned i = 1, rev = 0; i < FFT_SIZE; ++i) {
        unsigned bit = FFT_SIZE / 2;
        for (; rev & bit; bit >>= 1) rev ^= bit;
        rev ^= bit;
        if (i < rev) {
            const int32_t tmp = fft_re[i];
            fft_re[i] = fft_re[rev];
            fft_re[rev] = tmp;
        }
    }
    for (unsigned width = 2; width <= FFT_SIZE; width *= 2) {
        const unsigned half = width / 2;
        const unsigned step = FFT_SIZE / width;
        for (unsigned base = 0; base < FFT_SIZE; base += width) {
            for (unsigned j = 0; j < half; ++j) {
                const unsigned lo = base + j, hi = lo + half, w = j * step;
                const int32_t re = (fft_re[hi] * twiddle_re[w] - fft_im[hi] * twiddle_im[w]) >> FFT_Q;
                const int32_t im = (fft_re[hi] * twiddle_im[w] + fft_im[hi] * twiddle_re[w]) >> FFT_Q;
                fft_re[hi] = (fft_re[lo] - re) >> 1;
                fft_im[hi] = (fft_im[lo] - im) >> 1;
                fft_re[lo] = (fft_re[lo] + re) >> 1;
                fft_im[lo] = (fft_im[lo] + im) >> 1;
            }
        }
    }
}

static int32_t magnitude(unsigned bin)
{
    const int32_t re = fft_re[bin] < 0 ? -fft_re[bin] : fft_re[bin];
    const int32_t im = fft_im[bin] < 0 ? -fft_im[bin] : fft_im[bin];
    return LV_MAX(re, im) + LV_MIN(re, im) * 3 / 8;
}

static unsigned band_level(const uint8_t *values, unsigned lo, unsigned hi)
{
    unsigned sum = 0, weights = 0, peak = 0;
    for (unsigned i = lo; i < hi; ++i) {
        const unsigned weight = 1 + LV_MIN(i - lo, hi - 1 - i);
        sum += values[i] * weight;
        weights += weight;
        peak = LV_MAX(peak, values[i]);
    }
    return (peak + 2 * sum / weights + 1) / 3;
}

bool pixel_mic_dsp_analyze(uint8_t bands_out[PIXEL_BANDS], unsigned *left_out, unsigned *right_out)
{
    const int slot = __atomic_load_n(&ready_buf, __ATOMIC_ACQUIRE);
    if (slot < 0) return false;

    int32_t sum = 0;
    for (unsigned i = 0; i < FFT_SIZE; ++i) {
        fft_re[i] = pcm_slots[slot][i];
        sum += fft_re[i];
    }
    __atomic_store_n(&ready_buf, -1, __ATOMIC_RELEASE);

    if (!tables_ready) init_tables();
    const int32_t mean = sum / FFT_SIZE;
    for (unsigned i = 0; i < FFT_SIZE; ++i)
        fft_re[i] = ((fft_re[i] - mean) * hann[i]) >> FFT_Q;
    memset(fft_im, 0, sizeof(fft_im));
    transform();

    int32_t excess[PIXEL_BANDS];
    int32_t frame_peak = 0;
    for (unsigned i = 0; i < PIXEL_BANDS; ++i) {
        const unsigned lo = band_edges[i], hi = band_edges[i + 1];
        int32_t total = 0, peak = 0;
        for (unsigned bin = lo; bin < hi; ++bin) {
            const int32_t mag = magnitude(bin);
            total += mag;
            peak = LV_MAX(peak, mag);
        }
        const int32_t energy = (total / (int)(hi - lo) + peak) / 2;
        const int32_t floor = noise_floor[i] >> NOISE_Q;
        const int32_t threshold = LV_MAX(SILENCE_FLOOR, floor + LV_MAX(8, floor / 4));
        excess[i] = LV_MAX(0, energy - threshold);
        frame_peak = LV_MAX(frame_peak, excess[i]);

        /* Track quiet changes quickly and learn loud sustained noise much more slowly. */
        const int32_t delta = (energy << NOISE_Q) - noise_floor[i];
        noise_floor[i] += delta / (delta < 0 ? 4 : energy <= threshold + 20 ? 8 : 256);
    }
    agc_peak = LV_MAX(frame_peak, agc_peak - LV_MAX(1, agc_peak / 24));
    agc_peak = LV_MAX(AGC_MIN, agc_peak);
    for (unsigned i = 0; i < PIXEL_BANDS; ++i) {
        /* Compress gently at the top while leaving a linear slope near silence. */
        bands_out[i] = (uint8_t)(200 * excess[i] / (agc_peak + excess[i]));
    }
    *left_out = band_level(bands_out, 0, 14);
    *right_out = band_level(bands_out, 6, PIXEL_BANDS);
    return true;
}
