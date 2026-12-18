#ifndef MAC_DISPLAY_PWR_TUNER_H
#define MAC_DISPLAY_PWR_TUNER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MD_PWR_MIN  2u
#define MD_PWR_MAX  6u
#define MD_PWR_SLOTS 5u /* levels 2, 3, 4, 5, 6 */

typedef enum {
    MD_PWR_STATE_LOCKED = 0,
    MD_PWR_STATE_PROBING = 1,
} md_pwr_state_t;

typedef struct {
    md_pwr_state_t state;
    uint8_t cur_pwr;
    uint8_t saved_pwr;        /* Last persisted level (0 = none) */
    bool manual_override;     /* True if user explicitly forced via WIFI_PWR */
    uint8_t bad_streak;       /* Consecutive high-retry windows in LOCKED */
    uint8_t good_streak;      /* Consecutive healthy windows for persistence */
    uint32_t cooldown_until_ms;

    /* Probe table for levels 2..6 */
    uint8_t probe_order[MD_PWR_SLOTS];
    uint8_t probe_idx;
    uint8_t probe_len;
    uint16_t probe_err[MD_PWR_SLOTS]; /* Measured err_ratio per level (0xFFFF = untested) */
} md_pwr_tuner_t;

/* Initialize tuner with optional saved power (0 if none, else 2..6). */
void md_pwr_tuner_init(md_pwr_tuner_t *t, uint8_t saved_pwr);

/*
 * Choose initial TX power upon STA association (based on saved_pwr or RSSI seed)
 * and reset probe state. Returns target power (2..6).
 */
uint8_t md_pwr_tuner_on_connect(md_pwr_tuner_t *t, int rssi, uint32_t now_ms);

/*
 * Feed periodic MAC TX error telemetry (e.g., every 2s).
 * Returns true if caller should apply *out_new_pwr via wifi_set_pwr().
 * Sets *out_should_save = true when a stable winning level differs from saved_pwr.
 */
bool md_pwr_tuner_observe(md_pwr_tuner_t *t,
                          unsigned long total_count,
                          unsigned long err_ratio,
                          int rssi,
                          uint32_t now_ms,
                          uint8_t *out_new_pwr,
                          bool *out_should_save);

/* Override manually (disables auto-tuning until next connect or manual=false). */
void md_pwr_tuner_set_manual(md_pwr_tuner_t *t, uint8_t pwr, bool manual);

#ifdef __cplusplus
}
#endif

#endif /* MAC_DISPLAY_PWR_TUNER_H */
