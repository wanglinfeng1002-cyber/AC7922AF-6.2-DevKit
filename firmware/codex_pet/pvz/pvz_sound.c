#include "pvz_sound.h"
#include "pvz.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef CONFIG_PVZ
#include "system/includes.h"
#include "fs/fs.h"
extern int storage_device_ready(void);
extern const char *codex_sd_root_path(void);
extern uint32_t codex_sd0_generation(void);
extern bool codex_sd0_font_lock(uint32_t generation);
extern void codex_sd0_font_unlock(void);
#else
#include <stdio.h>
#endif

enum {
    PVZ_AUDIO_RATE = 16000,
    PVZ_AUDIO_HDR = 44,
    PVZ_AUDIO_DATA = PVZ_AUDIO_RATE * 2 * 60 * 60,
    PVZ_AUDIO_VOICES = 4,
    PVZ_MAX_BGM_TRACKS = 4,
    PVZ_MAX_SFX_TRACKS = 24
};

static const unsigned k_dur[PVZ_SFX_COUNT] = {
    2400,  /* PLANT */
    3200,  /* SUN */
    1440,  /* SHOOT */
    1280,  /* SPLAT */
    2560,  /* ICE */
    2080,  /* CHOMP */
    2240,  /* SHOVEL */
    6400,  /* BOOM */
    7200,  /* MOWER */
    7600,  /* WAVE */
    4800,  /* GROAN */
    11200, /* WIN */
    10400, /* LOSE */
    2800,  /* ARMOR_METAL */
    2200,  /* ARMOR_PLASTIC */
    4800,  /* NEWS_MAD */
    2600,  /* BUZZER */
    1400,  /* CLICK */
    9600   /* READY_SET */
};

static int16_t *g_pool;
static int16_t *g_sfx[PVZ_SFX_COUNT];
static bool g_muted, g_enabled;
static uint32_t g_counts[PVZ_SFX_COUNT];
static unsigned g_req[PVZ_AUDIO_VOICES];
static unsigned g_seen[PVZ_AUDIO_VOICES];
static unsigned g_play[PVZ_AUDIO_VOICES];
static unsigned g_cur[PVZ_AUDIO_VOICES];
static int g_vpred[PVZ_AUDIO_VOICES];
static int g_vstep[PVZ_AUDIO_VOICES];
static unsigned g_seq;

static inline int clamp16(int v)
{
    return v > 32767 ? 32767 : (v < -32768 ? -32768 : v);
}

/* 4-bit IMA-ADPCM BGM player (16 kHz mono, 3 tracks: Menu / Day / Night) */
typedef struct {
    uint32_t offset;
    uint32_t byte_len;
    uint32_t sample_cnt;
} pvz_bgm_track_t;

static const int8_t k_ima_idx[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};
static const uint16_t k_ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static uint8_t *g_bgm_raw;
static const uint8_t *g_bgm_payload;
static pvz_bgm_track_t g_bgm_tracks[PVZ_MAX_BGM_TRACKS];
static pvz_bgm_track_t g_sfx_tracks[PVZ_MAX_SFX_TRACKS];
static unsigned g_bgm_count;
static unsigned g_sfx_count;
static unsigned g_bgm_want = PVZ_BGM_NONE;
static unsigned g_bgm_duck;
static unsigned g_bgm_cur_track = PVZ_BGM_NONE;
static uint32_t g_bgm_pos;
static int g_bgm_pred;
static int g_bgm_step;
static unsigned g_bgm_fade;
static char g_pack_sd_rel[48] = "pvz/bgm.bin";
static char g_pack_pc_name[48] = "pvz_bgm.bin";

static inline int ima_decode_next(const uint8_t *data, uint32_t pos, int *pred, int *step_idx)
{
    uint8_t byte = data[pos >> 1];
    uint8_t nib = (pos & 1u) ? (byte >> 4) : (byte & 15u);
    int step = (int)k_ima_step[*step_idx];
    int diff = step >> 3;
    if (nib & 1u) diff += step >> 2;
    if (nib & 2u) diff += step >> 1;
    if (nib & 4u) diff += step;
    int p = *pred + ((nib & 8u) ? -diff : diff);
    p = clamp16(p);
    int si = *step_idx + k_ima_idx[nib];
    if (si < 0) si = 0;
    else if (si > 88) si = 88;
    *pred = p;
    *step_idx = si;
    return p;
}

static uint32_t bgm_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void clear_bgm_state(void)
{
    free(g_bgm_raw);
    g_bgm_raw = NULL;
    g_bgm_payload = NULL;
    memset(g_bgm_tracks, 0, sizeof(g_bgm_tracks));
    memset(g_sfx_tracks, 0, sizeof(g_sfx_tracks));
    g_bgm_count = 0;
    g_sfx_count = 0;
    g_bgm_cur_track = PVZ_BGM_NONE;
    g_bgm_pos = 0;
    g_bgm_pred = 0;
    g_bgm_step = 0;
    g_bgm_fade = 0;
    for (unsigned i = 0; i < PVZ_AUDIO_VOICES; ++i) {
        g_play[i] = PVZ_MAX_SFX_TRACKS;
        g_cur[i] = 0;
        g_vpred[i] = 0;
        g_vstep[i] = 0;
    }
}

static bool validate_pvzm_buf(const uint8_t *raw, size_t len)
{
    if (!raw || len < 52u || len > 1536u * 1024u || memcmp(raw, "PVZM", 4)) return false;
    uint32_t ver = bgm_rd32(raw + 4);
    uint32_t rate = bgm_rd32(raw + 8);
    uint32_t bcnt = bgm_rd32(raw + 12);
    if (rate != 16000u || !bcnt || bcnt > PVZ_MAX_BGM_TRACKS) return false;
    uint32_t scnt = 0;
    size_t hdr_base = 16u;
    if (ver == 2u) {
        scnt = bgm_rd32(raw + 16);
        if (scnt > PVZ_MAX_SFX_TRACKS) return false;
        hdr_base = 20u;
    } else if (ver != 1u) {
        return false;
    }
    uint32_t total = bcnt + scnt;
    size_t header = hdr_base + (size_t)total * 12u;
    if (len <= header) return false;
    size_t payload = len - header;
    const uint8_t *p = raw + hdr_base;
    for (uint32_t i = 0; i < total; ++i, p += 12) {
        size_t off = bgm_rd32(p), blen = bgm_rd32(p + 4), samples = bgm_rd32(p + 8);
        if (!blen || !samples || samples > blen * 2u || off > payload || blen > payload - off) return false;
    }
    return true;
}

static bool load_bgm_pack_path(const char *sd_rel, const char *pc_name)
{
    clear_bgm_state();

    FILE *fp = NULL;
#ifdef CONFIG_PVZ
    (void)pc_name;
    bool locked = false;
    if (storage_device_ready()) {
        uint32_t gen = codex_sd0_generation();
        if (codex_sd0_font_lock(gen)) {
            locked = true;
            char path[112];
            snprintf(path, sizeof(path), "%s%s", codex_sd_root_path(), sd_rel);
            fp = fopen(path, "r");
            if (!fp) { codex_sd0_font_unlock(); locked = false; }
        }
    }
    if (!fp) return false;
    long length = (long)flen(fp);
#else
    (void)sd_rel;
    char path[256];
    const char *prefixes[] = { "", "assets/", "firmware/codex_pet/pvz/assets/", "../../firmware/codex_pet/pvz/assets/" };
    for (unsigned i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
        snprintf(path, sizeof(path), "%s%s", prefixes[i], pc_name);
        fp = fopen(path, "rb");
        if (fp) break;
    }
    if (!fp) return false;
    long length = (fseek(fp, 0, SEEK_END) == 0) ? ftell(fp) : -1;
    if (length >= 0 && fseek(fp, 0, SEEK_SET) != 0) length = -1;
#endif

    uint8_t *raw = NULL;
    if (length >= 52 && (size_t)length <= 1536u * 1024u) {
        raw = (uint8_t *)malloc((size_t)length);
        if (raw) {
            size_t total = 0;
            bool ok = true;
            while (total < (size_t)length) {
                size_t want = (size_t)length - total;
#ifdef CONFIG_PVZ
                if (want > 32768u) want = 32768u;
                int got = fread(raw + total, 1, (u32)want, fp);
                if (got <= 0 || (size_t)got > want) { ok = false; break; }
                total += (size_t)got;
#else
                size_t got = fread(raw + total, 1, want, fp);
                if (got == 0 || got > want) { ok = false; break; }
                total += got;
#endif
            }
            if (!ok || !validate_pvzm_buf(raw, (size_t)length)) {
                free(raw);
                raw = NULL;
            }
        }
    }
    fclose(fp);
#ifdef CONFIG_PVZ
    if (locked) codex_sd0_font_unlock();
#endif
    if (!raw) return false;

    uint32_t ver = bgm_rd32(raw + 4);
    uint32_t bcnt = bgm_rd32(raw + 12);
    uint32_t scnt = (ver == 2u) ? bgm_rd32(raw + 16) : 0u;
    const uint8_t *p = raw + (ver == 2u ? 20u : 16u);
    for (unsigned i = 0; i < bcnt; ++i, p += 12) {
        g_bgm_tracks[i].offset = bgm_rd32(p);
        g_bgm_tracks[i].byte_len = bgm_rd32(p + 4);
        g_bgm_tracks[i].sample_cnt = bgm_rd32(p + 8);
    }
    for (unsigned i = 0; i < scnt; ++i, p += 12) {
        g_sfx_tracks[i].offset = bgm_rd32(p);
        g_sfx_tracks[i].byte_len = bgm_rd32(p + 4);
        g_sfx_tracks[i].sample_cnt = bgm_rd32(p + 8);
    }
    if (scnt > 0u) {
        /* Real ADPCM SFX pack loaded: release procedural fallback pool to save ~140 KB SDRAM. */
        free(g_pool);
        g_pool = NULL;
        memset(g_sfx, 0, sizeof(g_sfx));
    }
    g_bgm_count = bcnt;
    g_sfx_count = scnt;
    g_bgm_raw = raw;
    g_bgm_payload = p;
    return true;
}

static bool load_bgm_pack(void)
{
    return load_bgm_pack_path(g_pack_sd_rel, g_pack_pc_name);
}

static int next_bgm_sample(void)
{
    if (!g_bgm_payload || !g_bgm_count) return 0;
    unsigned want = __atomic_load_n(&g_bgm_want, __ATOMIC_ACQUIRE);
    if (want >= g_bgm_count) {
        g_bgm_cur_track = PVZ_BGM_NONE;
        return 0;
    }
    if (want != g_bgm_cur_track) {
        g_bgm_cur_track = want;
        g_bgm_pos = 0;
        g_bgm_pred = 0;
        g_bgm_step = 0;
        g_bgm_fade = 0;
    }
    const pvz_bgm_track_t *trk = &g_bgm_tracks[g_bgm_cur_track];
    if (!trk->sample_cnt || !trk->byte_len) return 0;

    int sample = ima_decode_next(g_bgm_payload + trk->offset, g_bgm_pos, &g_bgm_pred, &g_bgm_step);
    if (++g_bgm_pos >= trk->sample_cnt) {
        g_bgm_pos = 0;
        g_bgm_pred = 0;
        g_bgm_step = 0;
    }

    int gain = __atomic_load_n(&g_bgm_duck, __ATOMIC_ACQUIRE) ? 38 : 108;
    int s = (sample * gain) >> 8;
    if (g_bgm_fade < 64u) {
        s = (s * (int)g_bgm_fade) >> 6;
        ++g_bgm_fade;
    }
    return s;
}

static uint32_t g_noise_rng = 0x51a7c321u;
static float noise_unit(void)
{
    g_noise_rng = g_noise_rng * 1664525u + 1013904223u;
    return ((int32_t)(g_noise_rng >> 8) / 8388608.0f) - 1.0f;
}

static void add_tone(int16_t *buf, unsigned len, unsigned start_ms, unsigned dur_ms,
                     float f0, float f1, float amp, float decay, float harmonic, float noise_mix)
{
    const float tau = 6.28318530718f;
    unsigned s0 = start_ms * (PVZ_AUDIO_RATE / 1000u);
    unsigned d = dur_ms * (PVZ_AUDIO_RATE / 1000u);
    float phase = 0.0f;
    for (unsigned i = 0; i < d && s0 + i < len; ++i) {
        float u = (float)i / (float)(d ? d : 1u);
        float env = expf(-decay * u);
        if (i < 48u) env *= (float)i / 48.0f;
        if (d - 1u - i < 64u) env *= (float)(d - 1u - i) / 64.0f;
        float hz = f0 + (f1 - f0) * u;
        phase += tau * hz / (float)PVZ_AUDIO_RATE;
        if (phase >= tau) phase -= tau;
        float sig = sinf(phase);
        if (harmonic > 0.0f) sig += harmonic * sinf(2.0f * phase);
        if (noise_mix > 0.0f) sig = sig * (1.0f - noise_mix) + noise_unit() * noise_mix;
        buf[s0 + i] = (int16_t)clamp16(buf[s0 + i] + (int)(amp * env * sig));
    }
}

static void synthesize_all(void)
{
    unsigned total = 0;
    for (unsigned i = 0; i < PVZ_SFX_COUNT; ++i) total += k_dur[i];
    g_pool = (int16_t *)calloc(total, sizeof(int16_t));
    if (!g_pool) return;
    unsigned off = 0;
    for (unsigned i = 0; i < PVZ_SFX_COUNT; ++i) {
        g_sfx[i] = g_pool + off;
        off += k_dur[i];
    }

    /* PLANT: crisp earthen thump + leaf pop */
    add_tone(g_sfx[PVZ_SFX_PLANT], k_dur[PVZ_SFX_PLANT], 0, 95, 220, 95, 9000, 4.2f, 0.25f, 0.22f);
    add_tone(g_sfx[PVZ_SFX_PLANT], k_dur[PVZ_SFX_PLANT], 25, 110, 420, 680, 5200, 4.5f, 0.0f, 0.0f);

    /* SUN: bright twinkling rising chime */
    add_tone(g_sfx[PVZ_SFX_SUN], k_dur[PVZ_SFX_SUN], 0, 95, 784, 820, 8200, 3.6f, 0.18f, 0.0f);
    add_tone(g_sfx[PVZ_SFX_SUN], k_dur[PVZ_SFX_SUN], 65, 125, 1046, 1120, 8800, 3.2f, 0.22f, 0.0f);

    /* SHOOT: crisp pea pop */
    add_tone(g_sfx[PVZ_SFX_SHOOT], k_dur[PVZ_SFX_SHOOT], 0, 75, 520, 210, 7200, 5.2f, 0.15f, 0.08f);

    /* SPLAT: wet pea impact */
    add_tone(g_sfx[PVZ_SFX_SPLAT], k_dur[PVZ_SFX_SPLAT], 0, 68, 310, 130, 7600, 5.0f, 0.10f, 0.42f);

    /* ICE: crystalline frozen chime */
    add_tone(g_sfx[PVZ_SFX_ICE], k_dur[PVZ_SFX_ICE], 0, 110, 1480, 1980, 7400, 3.8f, 0.25f, 0.12f);
    add_tone(g_sfx[PVZ_SFX_ICE], k_dur[PVZ_SFX_ICE], 40, 110, 1174, 1568, 5600, 4.0f, 0.0f, 0.0f);

    /* CHOMP: crunchy zombie bite */
    add_tone(g_sfx[PVZ_SFX_CHOMP], k_dur[PVZ_SFX_CHOMP], 0, 65, 290, 110, 7400, 4.8f, 0.30f, 0.55f);
    add_tone(g_sfx[PVZ_SFX_CHOMP], k_dur[PVZ_SFX_CHOMP], 55, 65, 260, 100, 6800, 5.0f, 0.20f, 0.50f);

    /* SHOVEL: metallic scrape + dirt toss */
    add_tone(g_sfx[PVZ_SFX_SHOVEL], k_dur[PVZ_SFX_SHOVEL], 0, 120, 880, 340, 6800, 4.2f, 0.35f, 0.35f);

    /* BOOM: deep explosive cherry/potato/jalapeno blast */
    add_tone(g_sfx[PVZ_SFX_BOOM], k_dur[PVZ_SFX_BOOM], 0, 390, 150, 38, 14000, 3.0f, 0.35f, 0.65f);
    add_tone(g_sfx[PVZ_SFX_BOOM], k_dur[PVZ_SFX_BOOM], 0, 220, 420, 70, 9500, 4.5f, 0.20f, 0.55f);

    /* MOWER: revving lawnmower engine roar */
    add_tone(g_sfx[PVZ_SFX_MOWER], k_dur[PVZ_SFX_MOWER], 0, 430, 92, 168, 10500, 1.4f, 0.55f, 0.35f);
    add_tone(g_sfx[PVZ_SFX_MOWER], k_dur[PVZ_SFX_MOWER], 0, 430, 184, 336, 5800, 1.6f, 0.35f, 0.20f);

    /* WAVE: dramatic zombie siren horn */
    add_tone(g_sfx[PVZ_SFX_WAVE], k_dur[PVZ_SFX_WAVE], 0, 220, 220, 277, 9200, 1.8f, 0.40f, 0.05f);
    add_tone(g_sfx[PVZ_SFX_WAVE], k_dur[PVZ_SFX_WAVE], 180, 280, 277, 196, 9800, 2.2f, 0.45f, 0.08f);

    /* GROAN: low zombie groan */
    add_tone(g_sfx[PVZ_SFX_GROAN], k_dur[PVZ_SFX_GROAN], 0, 280, 148, 96, 7800, 2.4f, 0.50f, 0.22f);

    /* WIN: joyful 4-note victory arpeggio */
    add_tone(g_sfx[PVZ_SFX_WIN], k_dur[PVZ_SFX_WIN], 0, 170, 523, 525, 8600, 2.5f, 0.22f, 0.0f);
    add_tone(g_sfx[PVZ_SFX_WIN], k_dur[PVZ_SFX_WIN], 140, 170, 659, 662, 8600, 2.5f, 0.22f, 0.0f);
    add_tone(g_sfx[PVZ_SFX_WIN], k_dur[PVZ_SFX_WIN], 280, 180, 784, 788, 9000, 2.4f, 0.22f, 0.0f);
    add_tone(g_sfx[PVZ_SFX_WIN], k_dur[PVZ_SFX_WIN], 430, 260, 1046, 1052, 9800, 2.2f, 0.26f, 0.0f);

    /* LOSE: descending tragic trombone */
    add_tone(g_sfx[PVZ_SFX_LOSE], k_dur[PVZ_SFX_LOSE], 0, 210, 311, 293, 9200, 2.0f, 0.42f, 0.05f);
    add_tone(g_sfx[PVZ_SFX_LOSE], k_dur[PVZ_SFX_LOSE], 200, 210, 277, 261, 9200, 2.0f, 0.42f, 0.05f);
    add_tone(g_sfx[PVZ_SFX_LOSE], k_dur[PVZ_SFX_LOSE], 400, 240, 233, 185, 9600, 2.4f, 0.45f, 0.08f);

    /* ARMOR_METAL / PLASTIC / NEWS_MAD / BUZZER / CLICK / READY_SET fallbacks */
    add_tone(g_sfx[PVZ_SFX_ARMOR_METAL], k_dur[PVZ_SFX_ARMOR_METAL], 0, 140, 920, 880, 7600, 6.0f, 0.35f, 0.08f);
    add_tone(g_sfx[PVZ_SFX_ARMOR_METAL], k_dur[PVZ_SFX_ARMOR_METAL], 0, 110, 1480, 1420, 5200, 7.0f, 0.20f, 0.05f);
    add_tone(g_sfx[PVZ_SFX_ARMOR_PLASTIC], k_dur[PVZ_SFX_ARMOR_PLASTIC], 0, 110, 420, 210, 7800, 5.5f, 0.15f, 0.20f);
    add_tone(g_sfx[PVZ_SFX_NEWS_MAD], k_dur[PVZ_SFX_NEWS_MAD], 0, 260, 280, 420, 8400, 2.2f, 0.55f, 0.25f);
    add_tone(g_sfx[PVZ_SFX_BUZZER], k_dur[PVZ_SFX_BUZZER], 0, 140, 150, 130, 8200, 2.4f, 0.60f, 0.10f);
    add_tone(g_sfx[PVZ_SFX_CLICK], k_dur[PVZ_SFX_CLICK], 0, 60, 680, 320, 7000, 6.5f, 0.12f, 0.06f);
    add_tone(g_sfx[PVZ_SFX_READY_SET], k_dur[PVZ_SFX_READY_SET], 0, 150, 440, 442, 7400, 2.6f, 0.20f, 0.0f);
    add_tone(g_sfx[PVZ_SFX_READY_SET], k_dur[PVZ_SFX_READY_SET], 200, 150, 554, 556, 7600, 2.6f, 0.20f, 0.0f);
    add_tone(g_sfx[PVZ_SFX_READY_SET], k_dur[PVZ_SFX_READY_SET], 400, 200, 659, 664, 8800, 2.4f, 0.25f, 0.0f);
}

static int next_mixed_sample(void)
{
    int sum = 0;
    if ((!g_bgm_payload && !g_pool) || g_muted) return 0;
    sum += next_bgm_sample();
    for (unsigned i = 0; i < PVZ_AUDIO_VOICES; ++i) {
        unsigned cmd = __atomic_load_n(&g_req[i], __ATOMIC_ACQUIRE);
        if (cmd != g_seen[i]) {
            g_seen[i] = cmd;
            g_play[i] = cmd & 31u;
            g_cur[i] = 0;
            g_vpred[i] = 0;
            g_vstep[i] = 0;
        }
        unsigned k = g_play[i];
        if (k < g_sfx_count && g_bgm_payload && g_sfx_tracks[k].sample_cnt > 0u) {
            if (g_cur[i] < g_sfx_tracks[k].sample_cnt) {
                int s = ima_decode_next(g_bgm_payload + g_sfx_tracks[k].offset,
                                        g_cur[i]++, &g_vpred[i], &g_vstep[i]);
                sum += (s * 210) >> 8;
            }
        } else if (k < PVZ_SFX_COUNT && g_pool && g_cur[i] < k_dur[k]) {
            sum += g_sfx[k][g_cur[i]++];
        }
    }
    return clamp16(sum);
}

void pvz_sound_mix_pcm(int16_t *out, unsigned frames)
{
    if (!out || !frames) return;
    if (!g_enabled || g_muted || (!g_bgm_payload && !g_pool)) {
        memset(out, 0, frames * sizeof(int16_t));
        return;
    }
    for (unsigned i = 0; i < frames; ++i) {
        out[i] = (int16_t)next_mixed_sample();
    }
}

#ifdef CONFIG_PVZ
#include "lvgl.h"
#include "tone_player.h"
#include "jldemuxer.h"

static struct jlstream *g_stream;
static uint8_t g_hdr[PVZ_AUDIO_HDR];
static unsigned g_pos;
static int g_held;
static uint32_t g_attempted;
static unsigned g_interrupted;

static int wave_read(void *file, u8 *out, int len)
{
    (void)file;
    if (len <= 0) return 0;
    unsigned n = LV_MIN((unsigned)len, PVZ_AUDIO_HDR + PVZ_AUDIO_DATA - g_pos);
    for (unsigned i = 0; i < n; ++i, ++g_pos) {
        if (g_pos < PVZ_AUDIO_HDR) {
            out[i] = g_hdr[g_pos];
        } else if (!((g_pos - PVZ_AUDIO_HDR) & 1u)) {
            g_held = next_mixed_sample();
            out[i] = (u8)g_held;
        } else {
            out[i] = (u8)((uint16_t)g_held >> 8);
        }
    }
    return (int)n;
}

static int wave_seek(void *file, int offset, int whence)
{
    (void)file;
    int64_t next = offset;
    if (whence == SEEK_CUR) next += g_pos;
    else if (whence == SEEK_END) next += PVZ_AUDIO_HDR + PVZ_AUDIO_DATA;
    else if (whence != SEEK_SET) return -1;
    if (next < 0 || next > PVZ_AUDIO_HDR + PVZ_AUDIO_DATA) return -1;
    g_pos = (unsigned)next;
    if (g_pos >= PVZ_AUDIO_HDR && ((g_pos - PVZ_AUDIO_HDR) & 1u)) g_held = 0;
    return 0;
}

static int wave_close(void *file) { (void)file; return 0; }
static int wave_fmt(void *file, struct stream_fmt *fmt);
static const struct stream_file_ops g_ops = {
    .read = wave_read,
    .seek = wave_seek,
    .close = wave_close,
    .get_fmt = wave_fmt
};

static int wave_fmt(void *file, struct stream_fmt *fmt)
{
    struct stream_file_info info = { .file = file, .fname = "pvz.wav", .ops = &g_ops };
    return jldemuxer_get_tone_file_fmt(&info, fmt);
}

static void stream_event(void *priv, int code)
{
    (void)priv;
    if (code == STREAM_EVENT_END || code == STREAM_EVENT_STOP ||
        code == STREAM_EVENT_PREEMPTED || code == STREAM_EVENT_NEGOTIATE_FAILD) {
        __atomic_store_n(&g_interrupted, 1u, __ATOMIC_RELEASE);
    }
}

static void stream_stop(void)
{
    if (g_stream) {
        jlstream_stop(g_stream, 30);
        jlstream_release(g_stream);
        g_stream = NULL;
    }
    __atomic_store_n(&g_interrupted, 0u, __ATOMIC_RELEASE);
}

static void write_le32(uint8_t *out, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) out[i] = (uint8_t)(value >> (8u * i));
}

static void stream_start(void)
{
    static const uint8_t wav[] = {
        'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',
        16,0,0,0,1,0,1,0,128,62,0,0,0,125,0,0,2,0,16,0,'d','a','t','a',0,0,0,0
    };
    memcpy(g_hdr, wav, sizeof(g_hdr));
    write_le32(g_hdr + 4, PVZ_AUDIO_HDR + PVZ_AUDIO_DATA - 8u);
    write_le32(g_hdr + 40, PVZ_AUDIO_DATA);
    g_pos = 0;
    g_held = 0;
    for (unsigned i = 0; i < PVZ_AUDIO_VOICES; ++i) {
        g_seen[i] = __atomic_load_n(&g_req[i], __ATOMIC_ACQUIRE);
        g_play[i] = PVZ_MAX_SFX_TRACKS;
        g_cur[i] = 0;
        g_vpred[i] = 0;
        g_vstep[i] = 0;
    }
    uint16_t uuid = jlstream_event_notify(STREAM_EVENT_GET_PIPELINE_UUID, (int)"tone");
    g_stream = jlstream_pipeline_parse(uuid, NODE_UUID_TONE);
    if (!g_stream) return;
    jlstream_set_callback(g_stream, NULL, stream_event);
    jlstream_set_scene(g_stream, STREAM_SCENE_TONE);
    jlstream_set_coexist(g_stream, STREAM_COEXIST_AUTO);
    jlstream_node_ioctl(g_stream, NODE_UUID_DECODER, NODE_IOC_SET_FILE_LEN, PVZ_AUDIO_HDR + PVZ_AUDIO_DATA);
    jlstream_set_dec_file(g_stream, g_hdr, &g_ops);
    if (jlstream_start(g_stream)) stream_stop();
    else printf("[PvZAudio] started\n");
}
#endif

void pvz_sound_init(bool muted)
{
    pvz_sound_shutdown();
    memset(g_counts, 0, sizeof(g_counts));
    memset(g_req, 0, sizeof(g_req));
    memset(g_seen, 0, sizeof(g_seen));
    for (unsigned i = 0; i < PVZ_AUDIO_VOICES; ++i) {
        g_play[i] = PVZ_MAX_SFX_TRACKS;
        g_cur[i] = 0;
        g_vpred[i] = 0;
        g_vstep[i] = 0;
    }
    g_seq = 0;
    g_muted = muted;
    g_enabled = true;
    g_bgm_want = PVZ_BGM_NONE;
#ifdef CONFIG_PVZ
    g_attempted = lv_tick_get() - 1500u;
#endif
}

void pvz_sound_shutdown(void)
{
    g_enabled = false;
#ifdef CONFIG_PVZ
    stream_stop();
#endif
    clear_bgm_state();
    free(g_pool);
    g_pool = NULL;
    memset(g_sfx, 0, sizeof(g_sfx));
}

void pvz_sound_set_bgm(pvz_bgm_t track)
{
    __atomic_store_n(&g_bgm_want, (unsigned)track, __ATOMIC_RELEASE);
}

void pvz_sound_set_ducked(bool ducked)
{
    __atomic_store_n(&g_bgm_duck, ducked ? 1u : 0u, __ATOMIC_RELEASE);
}

bool pvz_sound_bgm_ready(void)
{
    return g_bgm_payload != NULL;
}

void pvz_sound_unload_bgm(void)
{
#ifdef CONFIG_PVZ
    stream_stop();
#endif
    clear_bgm_state();
    free(g_pool);
    g_pool = NULL;
    memset(g_sfx, 0, sizeof(g_sfx));
}

bool pvz_sound_load_pack(const char *sd_rel, const char *pc_name)
{
    if (sd_rel && sd_rel[0]) snprintf(g_pack_sd_rel, sizeof(g_pack_sd_rel), "%s", sd_rel);
    if (pc_name && pc_name[0]) snprintf(g_pack_pc_name, sizeof(g_pack_pc_name), "%s", pc_name);
    return pvz_sound_reload_bgm();
}

bool pvz_sound_reload_bgm(void)
{
    pvz_sound_unload_bgm();
    bool ok = load_bgm_pack();
    if ((!ok || !g_sfx_count) && !g_pool) {
        synthesize_all();
    }
#ifdef CONFIG_PVZ
    if (g_enabled && !g_muted) g_attempted = lv_tick_get() - 1500u;
#endif
    return ok;
}

void pvz_sound_set_muted(bool muted)
{
    if (g_muted == muted) return;
    g_muted = muted;
#ifdef CONFIG_PVZ
    if (g_muted) stream_stop();
    else g_attempted = lv_tick_get() - 1500u;
#endif
}

bool pvz_sound_is_muted(void) { return g_muted; }

void pvz_sound_play_id(unsigned sfx_id)
{
    if (!g_enabled || g_muted || sfx_id >= PVZ_MAX_SFX_TRACKS) return;
    if (sfx_id < PVZ_SFX_COUNT) ++g_counts[sfx_id];
    ++g_seq;
    __atomic_store_n(&g_req[g_seq & (PVZ_AUDIO_VOICES - 1u)], (g_seq << 5) | sfx_id, __ATOMIC_RELEASE);
}

void pvz_sound_play(pvz_sfx_t sfx)
{
    if ((unsigned)sfx >= PVZ_SFX_COUNT) return;
    pvz_sound_play_id((unsigned)sfx);
}

void pvz_sound_poll(void)
{
#ifdef CONFIG_PVZ
    if (!g_enabled || g_muted || (!g_bgm_payload && !g_pool)) return;
    if (__atomic_load_n(&g_interrupted, __ATOMIC_ACQUIRE)) {
        stream_stop();
        g_attempted = lv_tick_get();
    }
    if (!g_stream && lv_tick_elaps(g_attempted) >= 1500u) {
        g_attempted = lv_tick_get();
        stream_start();
    }
#endif
}

void pvz_sound_get_counts(uint32_t out[PVZ_SFX_COUNT])
{
    if (out) memcpy(out, g_counts, sizeof(g_counts));
}
