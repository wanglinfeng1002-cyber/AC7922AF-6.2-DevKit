#include "mac_display_pwr_tuner.h"

#include <string.h>

#define MD_PWR_MIN_SAMPLES      6u
#define MD_PWR_GOOD_ERR_PCT     15u  /* Early-exit probe threshold */
#define MD_PWR_OK_ERR_PCT       18u  /* Healthy locked threshold */
#define MD_PWR_BAD_ERR_PCT      25u  /* Trigger re-probe after 2 consecutive windows */
#define MD_PWR_COOLDOWN_MS      30000u

static uint8_t clamp_pwr(uint8_t pwr)
{
    if (pwr < MD_PWR_MIN) return MD_PWR_MIN;
    if (pwr > MD_PWR_MAX) return MD_PWR_MAX;
    return pwr;
}

static unsigned slot_of(uint8_t pwr)
{
    return (unsigned)(clamp_pwr(pwr) - MD_PWR_MIN);
}

static void build_probe_order(md_pwr_tuner_t *t, uint8_t cur, int rssi)
{
    /* Directional hill-climb order:
     * - Medium/far (rssi == 0 or <= -48 dBm): try higher levels first, then lower.
     * - Close range (rssi > -48 dBm): try lower levels first, then higher.
     */
    static const uint8_t k_asc[MD_PWR_SLOTS]  = { 2u, 3u, 4u, 5u, 6u };
    static const uint8_t k_desc[MD_PWR_SLOTS] = { 6u, 5u, 4u, 3u, 2u };
    bool prefer_high = (rssi == 0 || rssi <= -48);

    uint8_t n = 0;
    if (prefer_high) {
        for (uint8_t p = (uint8_t)(cur + 1u); p <= MD_PWR_MAX; ++p) {
            t->probe_order[n++] = p;
        }
        for (int p = (int)cur - 1; p >= (int)MD_PWR_MIN; --p) {
            t->probe_order[n++] = (uint8_t)p;
        }
    } else {
        for (int p = (int)cur - 1; p >= (int)MD_PWR_MIN; --p) {
            t->probe_order[n++] = (uint8_t)p;
        }
        for (uint8_t p = (uint8_t)(cur + 1u); p <= MD_PWR_MAX; ++p) {
            t->probe_order[n++] = p;
        }
    }
    if (n == 0) {
        const uint8_t *fallback = prefer_high ? k_desc : k_asc;
        memcpy(t->probe_order, fallback, MD_PWR_SLOTS);
        n = MD_PWR_SLOTS;
    }
    t->probe_len = n;
    t->probe_idx = 0;
}

static uint8_t pick_best_probed(const md_pwr_tuner_t *t)
{
    uint8_t best_pwr = t->cur_pwr;
    uint16_t best_err = 0xFFFFu;
    /* Tie-break toward lower power (iterating 2 -> 6) to reduce heat & PA stress. */
    for (unsigned i = 0; i < MD_PWR_SLOTS; ++i) {
        if (t->probe_err[i] < best_err) {
            best_err = t->probe_err[i];
            best_pwr = (uint8_t)(MD_PWR_MIN + i);
        }
    }
    return best_pwr;
}

void md_pwr_tuner_init(md_pwr_tuner_t *t, uint8_t saved_pwr)
{
    if (!t) return;
    memset(t, 0, sizeof(*t));
    if (saved_pwr >= MD_PWR_MIN && saved_pwr <= MD_PWR_MAX) {
        t->saved_pwr = saved_pwr;
        t->cur_pwr = saved_pwr;
    } else {
        t->saved_pwr = 0;
        t->cur_pwr = MD_PWR_MIN;
    }
    t->state = MD_PWR_STATE_LOCKED;
}

uint8_t md_pwr_tuner_on_connect(md_pwr_tuner_t *t, int rssi, uint32_t now_ms)
{
    if (!t) return MD_PWR_MIN;
    t->manual_override = false;
    t->state = MD_PWR_STATE_LOCKED;
    t->bad_streak = 0;
    t->good_streak = 0;
    t->cooldown_until_ms = now_ms; /* Allow immediate probing if seed has high retries */

    if (t->saved_pwr >= MD_PWR_MIN && t->saved_pwr <= MD_PWR_MAX) {
        t->cur_pwr = t->saved_pwr;
    } else if (rssi != 0 && rssi > -45) {
        t->cur_pwr = 2u;
    } else if (rssi != 0 && rssi > -56) {
        t->cur_pwr = 4u;
    } else {
        t->cur_pwr = 5u;
    }
    return t->cur_pwr;
}

bool md_pwr_tuner_observe(md_pwr_tuner_t *t,
                          unsigned long total_count,
                          unsigned long err_ratio,
                          int rssi,
                          uint32_t now_ms,
                          uint8_t *out_new_pwr,
                          bool *out_should_save)
{
    if (out_should_save) *out_should_save = false;
    if (!t || t->manual_override || total_count < MD_PWR_MIN_SAMPLES) {
        return false;
    }

    uint16_t err16 = (err_ratio > 100u) ? 100u : (uint16_t)err_ratio;

    if (t->state == MD_PWR_STATE_LOCKED) {
        if (err16 < MD_PWR_OK_ERR_PCT) {
            t->bad_streak = 0;
            if (t->good_streak < 10u) {
                t->good_streak++;
            }
            if (t->good_streak == 2u && t->saved_pwr != t->cur_pwr) {
                t->saved_pwr = t->cur_pwr;
                if (out_should_save) *out_should_save = true;
            }
            return false;
        }

        t->good_streak = 0;
        if (err16 >= MD_PWR_BAD_ERR_PCT) {
            if ((int32_t)(now_ms - t->cooldown_until_ms) < 0) {
                return false;
            }
            t->bad_streak++;
            if (t->bad_streak >= 2u) {
                /* Enter directional hill-climbing probe */
                t->state = MD_PWR_STATE_PROBING;
                t->bad_streak = 0;
                for (unsigned i = 0; i < MD_PWR_SLOTS; ++i) {
                    t->probe_err[i] = 0xFFFFu;
                }
                t->probe_err[slot_of(t->cur_pwr)] = err16;
                build_probe_order(t, t->cur_pwr, rssi);
                uint8_t next = t->probe_order[t->probe_idx++];
                t->cur_pwr = next;
                if (out_new_pwr) *out_new_pwr = next;
                return true;
            }
        } else {
            t->bad_streak = 0;
        }
        return false;
    }

    /* MD_PWR_STATE_PROBING */
    t->probe_err[slot_of(t->cur_pwr)] = err16;

    /* Early-exit as soon as we discover a clean low-retry level */
    if (err16 < MD_PWR_GOOD_ERR_PCT) {
        t->state = MD_PWR_STATE_LOCKED;
        t->good_streak = 1u;
        t->bad_streak = 0;
        t->cooldown_until_ms = now_ms + MD_PWR_COOLDOWN_MS;
        return false;
    }

    /* Continue probing remaining candidates */
    if (t->probe_idx < t->probe_len) {
        uint8_t next = t->probe_order[t->probe_idx++];
        t->cur_pwr = next;
        if (out_new_pwr) *out_new_pwr = next;
        return true;
    }

    /* All levels tested: lock onto lowest measured error ratio */
    uint8_t winner = pick_best_probed(t);
    t->state = MD_PWR_STATE_LOCKED;
    t->bad_streak = 0;
    t->good_streak = (t->probe_err[slot_of(winner)] < MD_PWR_OK_ERR_PCT) ? 1u : 0u;
    t->cooldown_until_ms = now_ms + MD_PWR_COOLDOWN_MS;
    if (winner != t->cur_pwr) {
        t->cur_pwr = winner;
        if (out_new_pwr) *out_new_pwr = winner;
        return true;
    }
    return false;
}

void md_pwr_tuner_set_manual(md_pwr_tuner_t *t, uint8_t pwr, bool manual)
{
    if (!t) return;
    t->manual_override = manual;
    t->cur_pwr = clamp_pwr(pwr);
    t->state = MD_PWR_STATE_LOCKED;
    t->bad_streak = 0;
    t->good_streak = 0;
}
