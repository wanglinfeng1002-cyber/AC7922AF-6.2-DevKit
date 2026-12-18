#include "aquarium_3d.h"
#include "aquarium_link.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef CONFIG_AQUARIUM
#include "system/includes.h"
#include "os/os_api.h"
#endif

enum {
    AQ3D_MAX_VTX = 240,
    AQ3D_MAX_TRI = 340,
    AQ3D_TEX_W = 128,
    AQ3D_TEX_H = 64,
    AQ3D_SPECIES_SLOTS = 30,
    AQ3D_RETIRED_EEL = 20,
    AQ3D_PUFFER_ID = 6,
    AQ3D_ZBUF_W = 240,
    AQ3D_ZBUF_H = 180,
    AQ3D_CAM_DIST = 440,
    AQ3D_FOCAL = 440
};

enum {
    AQ3D_PART_BODY = 0,
    AQ3D_PART_TAIL = 1,
    AQ3D_PART_PEC_L = 2,
    AQ3D_PART_PEC_R = 3,
    AQ3D_PART_DORSAL = 4,
    AQ3D_PART_VENTRAL = 5,
    AQ3D_PART_SPINE = 6
};

enum {
    AQ3D_TRI_DOUBLE = 1u << 0,
    AQ3D_TRI_FIN = 1u << 1,
    AQ3D_TRI_SPINE = 1u << 2
};

enum {
    AQ3D_SHAPE_KOI = 0,
    AQ3D_SHAPE_TANG,
    AQ3D_SHAPE_ANGEL,
    AQ3D_SHAPE_CLOWN,
    AQ3D_SHAPE_SLENDER,
    AQ3D_SHAPE_PUFFER,
    AQ3D_SHAPE_RAY,
    AQ3D_SHAPE_LION,
    AQ3D_SHAPE_SEAHORSE,
    AQ3D_SHAPE_SUNFISH,
    AQ3D_SHAPE_COUNT
};

typedef struct {
    int16_t x, y, z;     /* Q10 model coords (-1024..+1024) */
    int16_t nx, ny, nz;  /* Q12 unit normal (-4096..+4096) */
    uint8_t u, v;        /* Texture coords */
    uint8_t part;
    uint8_t pad;
} aq3d_vtx_t;

typedef struct {
    uint16_t i0, i1, i2;
    uint16_t flags;
} aq3d_tri_t;

typedef struct {
    aq3d_vtx_t v[AQ3D_MAX_VTX];
    aq3d_tri_t t[AQ3D_MAX_TRI];
    uint16_t vtx_count;
    uint16_t tri_count;
    int16_t pec_piv_x, pec_piv_y, pec_piv_z;
} aq3d_mesh_t;

typedef struct {
    int32_t sx, sy;      /* Screen integer coords */
    int32_t sz;          /* Depth key for Z-buffer */
    int32_t light;       /* 24..96 (64 = 1.0x) */
    uint8_t u, v;
} aq3d_xform_t;

static int16_t aq3d_sin_lut[1024]; /* Q14 (-16384..+16384) */
static aq3d_mesh_t *aq3d_meshes;
static uint16_t *aq3d_textures;
static uint16_t *aq3d_zbuf;
static aq3d_xform_t *aq3d_xform;
static int64_t *aq3d_norm_acc;
static bool aq3d_initialized;

enum {
    AQ25_MAX_SLOTS = 32,
    /* A full tank and the shark can all be visible in the same frame. */
    AQ25_CACHE_SLOTS = AQUARIUM_DUAL_FISH + 1,
    AQ25_CACHE_BUDGET = 2560 * 1024,
    AQ25_CROWDED_BUDGET = 3584 * 1024
};

typedef struct {
    uint16_t side_w;
    uint16_t flags;
    bool valid;
    uint32_t block_off;
    uint32_t block_len;
    const uint16_t *palette; /* 256 RGB565 entries pointing into aq25_index_buf */
} aq25_species_t;

typedef struct {
    uint16_t w, h;
    int16_t ax, ay;
    uint32_t file_off;       /* Absolute byte offset inside aq_fish25d.bin */
    uint32_t rel_off;        /* Byte offset relative to species block_off */
} aq25_frame_t;

typedef struct {
    int species_id;
    uint32_t last_used;
    uint8_t *data;
    size_t cap, loaded;
} aq25_cache_slot_t;

static uint8_t *aq25_index_buf;
static aq25_species_t *aq25_species;
static aq25_frame_t *aq25_frames;
static aq25_cache_slot_t aq25_cache[AQ25_CACHE_SLOTS];
static int8_t aq25_species_slot[AQ25_MAX_SLOTS];
static uint32_t aq25_lru_tick;
static size_t aq25_cache_bytes;
static size_t aq25_budget = AQ25_CACHE_BUDGET;
static uint32_t aq25_visible;
static unsigned aq25_block_reads;

unsigned aquarium_3d_cache_stats(size_t *bytes)
{
    *bytes = aq25_cache_bytes;
    return aq25_block_reads;
}
static int aq25_slot_n;
static int aq25_valid_fish_n;
static bool aq25_has_shark_flag;
static int aq25_yaw_n;

static uint16_t read_u16_le(const uint8_t *p)
{
    return (uint16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
}

static uint32_t read_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void drop_blocks(void)
{
    for (int i = 0; i < AQ25_CACHE_SLOTS; ++i) {
        free(aq25_cache[i].data);
        aq25_cache[i].data = NULL;
        aq25_cache[i].cap = 0;
        aq25_cache[i].species_id = -1;
        aq25_cache[i].last_used = 0;
    }
    for (int i = 0; i < AQ25_MAX_SLOTS; ++i) aq25_species_slot[i] = -1;
    aq25_cache_bytes=0;
    aq25_visible=0;
}

static void aq25_unload(void)
{
    drop_blocks();
    free(aq25_frames); aq25_frames = NULL;
    free(aq25_species); aq25_species = NULL;
    free(aq25_index_buf); aq25_index_buf = NULL;
    aq25_slot_n = 0;
    aq25_valid_fish_n = 0;
    aq25_has_shark_flag = false;
    aq25_yaw_n = 0;
    aq25_lru_tick = 0;
    aq25_budget = AQ25_CACHE_BUDGET;
    aq25_block_reads = 0;
}

static struct {
    uint8_t *index;
    aq25_species_t *species;
    aq25_frame_t *frames;
    int slots,valid,yaws;
    bool shark;
} pending;

static void read_index(bool strict)
{
    uint8_t hdr[16];
    bool from_sd = false;
    if (!aquarium_read_asset_slice("aq_fish25d.bin", 0u, hdr, sizeof(hdr), &from_sd)) {
        return;
    }
    if (memcmp(hdr, "AQ2P", 4) != 0) {
        return;
    }
    int sp_n = hdr[4];
    int yw_n = hdr[5];
    if (sp_n <= 0 || sp_n > AQ25_MAX_SLOTS || yw_n < 3 || yw_n > 32) {
        return;
    }
    size_t sp_table_bytes = (size_t)sp_n * 516u;
    size_t fr_table_bytes = (size_t)sp_n * (size_t)yw_n * 12u;
    size_t idx_bytes = sp_table_bytes + fr_table_bytes;
    uint8_t *idx_buf = (uint8_t *)malloc(idx_bytes);
    if (!idx_buf) return;
    if (!aquarium_read_asset_slice("aq_fish25d.bin", 16u, idx_buf, idx_bytes, &from_sd)) {
        free(idx_buf);
        return;
    }

    aq25_species_t *sps = (aq25_species_t *)calloc((size_t)sp_n, sizeof(aq25_species_t));
    aq25_frame_t *frs = (aq25_frame_t *)calloc((size_t)sp_n * (size_t)yw_n, sizeof(aq25_frame_t));
    if (!sps || !frs) {
        free(sps); free(frs); free(idx_buf);
        return;
    }

    const uint8_t *ftab = idx_buf + sp_table_bytes;
    uint32_t file_end=0;
    int valid_fish = 0;
    bool has_shark = false;
    for (int s = 0; s < sp_n; ++s) {
        const uint8_t *rec = idx_buf + (size_t)s * 516u;
        sps[s].side_w = read_u16_le(rec);
        sps[s].flags = read_u16_le(rec + 2);
        sps[s].palette = (const uint16_t *)(const void *)(rec + 4);
        sps[s].valid = false;
        if (sps[s].side_w < 16) continue;

        uint32_t min_off = UINT32_MAX;
        uint32_t max_end = 0;
        bool ok = true;
        for (int y = 0; y < yw_n; ++y) {
            const uint8_t *frec = ftab + (size_t)(s * yw_n + y) * 12u;
            uint16_t fw = read_u16_le(frec);
            uint16_t fh = read_u16_le(frec + 2);
            int16_t ax = (int16_t)read_u16_le(frec + 4);
            int16_t ay = (int16_t)read_u16_le(frec + 6);
            uint32_t off = read_u32_le(frec + 8);
            uint32_t need = (uint32_t)fw * (uint32_t)fh * 2u;
            if (!fw || !fh || fw>2048u || fh>2048u || off>UINT32_MAX-need || off < 16u + (uint32_t)idx_bytes) {
                ok = false;
                break;
            }
            frs[s * yw_n + y] = (aq25_frame_t){ fw, fh, ax, ay, off, 0u };
            if (off < min_off) min_off = off;
            if (off + need > max_end) max_end = off + need;
        }
        if (!ok || min_off >= max_end || (max_end - min_off) > 768u * 1024u) {
            continue;
        }
        if(max_end>file_end) file_end=max_end;
        sps[s].valid = true;
        sps[s].block_off = min_off;
        sps[s].block_len = max_end - min_off;
        for (int y = 0; y < yw_n; ++y) {
            frs[s * yw_n + y].rel_off = frs[s * yw_n + y].file_off - min_off;
        }
        if (s < AQ3D_SPECIES_SLOTS && s != AQ3D_RETIRED_EEL) ++valid_fish;
        else if (s == AQUARIUM_3D_SHARK_SLOT) has_shark = true;
    }

    if (valid_fish == 0 && !has_shark) {
        free(sps); free(frs); free(idx_buf);
        return;
    }
    uint8_t last;
    if(strict && (!from_sd || !has_shark || valid_fish!=AQUARIUM_SPECIES_COUNT ||
       !aquarium_read_asset_slice("aq_fish25d.bin",file_end-1,&last,1,&from_sd))) {
        free(sps); free(frs); free(idx_buf);
        return;
    }
    pending.index=idx_buf;
    pending.species=sps;
    pending.frames=frs;
    pending.slots=sp_n;
    pending.valid=valid_fish;
    pending.shark=has_shark;
    pending.yaws=yw_n;
}

bool aquarium_3d_prepare_reload(void)
{
    /* Discard regenerable blocks only. Keep the live index until commit. */
    drop_blocks();
    read_index(true);
    return pending.index!=NULL;
}

void aquarium_3d_finish_reload(bool commit)
{
    if(commit && pending.index) {
        aq25_unload();
        aq25_index_buf=pending.index;
        aq25_species=pending.species;
        aq25_frames=pending.frames;
        aq25_slot_n=pending.slots;
        aq25_valid_fish_n=pending.valid;
        aq25_has_shark_flag=pending.shark;
        aq25_yaw_n=pending.yaws;
    } else {
        free(pending.index); free(pending.species); free(pending.frames);
    }
    memset(&pending,0,sizeof(pending));
}

/* Only scan the LRU on a miss. Free old oversized blocks so rotating
 * through large species cannot leave every slot at its peak allocation. */
static int aq25_oldest_slot(bool allow_empty)
{
    int pick = -1;
    for (int i = 0; i < AQ25_CACHE_SLOTS; ++i) {
        if (aq25_cache[i].species_id < 0) {
            if (allow_empty) return i;
            continue;
        }
        if (pick >= 0) {
            bool current = (aq25_visible >> aq25_cache[i].species_id) & 1u;
            bool chosen = (aq25_visible >> aq25_cache[pick].species_id) & 1u;
            if (current != chosen) {
                if (!current) pick = i;
                continue;
            }
        }
        if (pick < 0 || aq25_lru_tick - aq25_cache[i].last_used >
            aq25_lru_tick - aq25_cache[pick].last_used) pick = i;
    }
    return pick;
}

static void aq25_release_slot(aq25_cache_slot_t *cs)
{
    if (cs->species_id >= 0) aq25_species_slot[cs->species_id] = -1;
    aq25_cache_bytes -= cs->cap;
    free(cs->data);
    *cs = (aq25_cache_slot_t){ .species_id = -1 };
}

/* Food or a lure can bring the entire panorama onto one panel. Avoid
 * evicting the next fish in the same draw, then return the extra memory. */
void aquarium_3d_visible_species(uint32_t mask)
{
    if (mask == aq25_visible) return;
    aq25_visible = mask;
    size_t bytes = 0;
    for (int i = 0; i < aq25_slot_n; ++i)
        if ((mask >> i) & 1u) bytes += aq25_species[i].block_len;
    aq25_budget = bytes > AQ25_CACHE_BUDGET ? AQ25_CROWDED_BUDGET : AQ25_CACHE_BUDGET;
    while (aq25_cache_bytes > aq25_budget) {
        int oldest = aq25_oldest_slot(false);
        if (oldest < 0) break;
        aq25_release_slot(&aq25_cache[oldest]);
    }
}

static aq25_cache_slot_t *aq25_reserve(int kind)
{
    if (!aq25_species || kind < 0 || kind >= aq25_slot_n || !aq25_species[kind].valid) {
        return NULL;
    }
    int slot = aq25_species_slot[kind];
    if (slot >= 0 && slot < AQ25_CACHE_SLOTS && aq25_cache[slot].data) {
        aq25_cache[slot].last_used = ++aq25_lru_tick;
        return &aq25_cache[slot];
    }
    const size_t need = aq25_species[kind].block_len;
    if (need > AQ25_CACHE_BUDGET) return NULL;
    int pick = aq25_oldest_slot(true);
    aq25_cache_slot_t *cs = &aq25_cache[pick];
    if (cs->cap >= need && cs->cap - need <= 4096u) {
        aq25_species_slot[cs->species_id] = -1;
        cs->species_id = -1;
    } else {
        aq25_release_slot(cs);
        /* Custom atlases or low heap may require temporarily fewer slots. */
        while (true) {
            if (aq25_cache_bytes + need <= aq25_budget) {
                cs->data = malloc(need);
                if (cs->data) break;
            }
            int oldest = aq25_oldest_slot(false);
            if (oldest < 0) return NULL;
            aq25_release_slot(&aq25_cache[oldest]);
        }
        cs->cap = need;
        aq25_cache_bytes += need;
    }
    cs->species_id = kind;
    cs->loaded = 0;
    cs->last_used = ++aq25_lru_tick;
    aq25_species_slot[kind] = (int8_t)pick;
    return cs;
}

/* A cold species can take several display frames to read. Fill its normal
 * LRU slot while the outgoing fish swims away. Never expose partial pixels. */
static const uint8_t *aq25_fetch(int kind, size_t limit)
{
    aq25_cache_slot_t *cs = aq25_reserve(kind);
    if (!cs) return NULL;
    const aq25_species_t *sp = &aq25_species[kind];
    if (cs->loaded < sp->block_len) {
        size_t n = sp->block_len - cs->loaded;
        if (n > limit) n = limit;
        if (!aquarium_read_asset_slice("aq_fish25d.bin", sp->block_off + cs->loaded,
                                       cs->data + cs->loaded, n, NULL)) {
            aq25_release_slot(cs);
            return NULL;
        }
        cs->loaded += n;
        if (cs->loaded < sp->block_len) return NULL;
        ++aq25_block_reads;
    }
    return cs->data;
}

bool aquarium_3d_prefetch(int kind)
{
    if (!aquarium_3d_has_species(kind)) return false;
    if (aq25_fetch(kind, 4096u)) return false;
    /* A failed read releases its slot. Avoid retrying on every UI tick. */
    return aq25_species_slot[kind] >= 0;
}

static inline int clamp_i(int val, int lo, int hi)
{
    return val < lo ? lo : (val > hi ? hi : val);
}

static inline int sin_q14(int angle1024)
{
    return aq3d_sin_lut[angle1024 & 1023];
}

static inline int cos_q14(int angle1024)
{
    return aq3d_sin_lut[(angle1024 + 256) & 1023];
}

static uint16_t rgb565_from_u32(uint32_t c)
{
    unsigned r = (c >> 16) & 255u;
    unsigned g = (c >> 8) & 255u;
    unsigned b = c & 255u;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static uint16_t lerp_rgb565(uint16_t a, uint16_t b, int t, int max_t)
{
    if (t <= 0) return a;
    if (t >= max_t) return b;
    int inv = max_t - t;
    unsigned ar = (a >> 11) & 31u, ag = (a >> 5) & 63u, ab = a & 31u;
    unsigned br = (b >> 11) & 31u, bg = (b >> 5) & 63u, bb = b & 31u;
    unsigned r = (ar * (unsigned)inv + br * (unsigned)t) / (unsigned)max_t;
    unsigned g = (ag * (unsigned)inv + bg * (unsigned)t) / (unsigned)max_t;
    unsigned bl = (ab * (unsigned)inv + bb * (unsigned)t) / (unsigned)max_t;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

static inline uint16_t shade_rgb565(uint16_t c, int light)
{
    unsigned r = (c >> 11) & 31u;
    unsigned g = (c >> 5) & 63u;
    unsigned b = c & 31u;
    if (light <= 64) {
        unsigned l = (unsigned)light;
        r = (r * l) >> 6;
        g = (g * l) >> 6;
        b = (b * l) >> 6;
    } else {
        unsigned boost = (unsigned)(light - 64); /* 0..32 */
        r = r + (((31u - r) * boost) >> 5);
        g = g + (((63u - g) * boost) >> 5);
        b = b + (((31u - b) * boost) >> 5);
    }
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t blend_rgb565(uint16_t dst, uint16_t src, int alpha32)
{
    int inv = 32 - alpha32;
    unsigned dr = (dst >> 11) & 31u, dg = (dst >> 5) & 63u, db = dst & 31u;
    unsigned sr = (src >> 11) & 31u, sg = (src >> 5) & 63u, sb = src & 31u;
    unsigned r = (dr * (unsigned)inv + sr * (unsigned)alpha32) >> 5;
    unsigned g = (dg * (unsigned)inv + sg * (unsigned)alpha32) >> 5;
    unsigned b = (db * (unsigned)inv + sb * (unsigned)alpha32) >> 5;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static int add_vtx(aq3d_mesh_t *m, int x, int y, int z, int u, int v, int part)
{
    if (m->vtx_count >= AQ3D_MAX_VTX) return m->vtx_count - 1;
    int idx = m->vtx_count++;
    m->v[idx] = (aq3d_vtx_t){
        .x = (int16_t)clamp_i(x, -1400, 1400),
        .y = (int16_t)clamp_i(y, -1400, 1400),
        .z = (int16_t)clamp_i(z, -1400, 1400),
        .u = (uint8_t)clamp_i(u, 0, AQ3D_TEX_W - 1),
        .v = (uint8_t)clamp_i(v, 0, AQ3D_TEX_H - 1),
        .part = (uint8_t)part
    };
    return idx;
}

static void add_tri(aq3d_mesh_t *m, int i0, int i1, int i2, uint16_t flags)
{
    if (m->tri_count >= AQ3D_MAX_TRI) return;
    m->t[m->tri_count++] = (aq3d_tri_t){
        .i0 = (uint16_t)i0,
        .i1 = (uint16_t)i1,
        .i2 = (uint16_t)i2,
        .flags = flags
    };
}

static void compute_normals(aq3d_mesh_t *m)
{
    memset(aq3d_norm_acc, 0, (size_t)m->vtx_count * 3u * sizeof(int64_t));
    for (int ti = 0; ti < m->tri_count; ++ti) {
        const aq3d_tri_t *tr = &m->t[ti];
        const aq3d_vtx_t *v0 = &m->v[tr->i0];
        const aq3d_vtx_t *v1 = &m->v[tr->i1];
        const aq3d_vtx_t *v2 = &m->v[tr->i2];
        int64_t ux = (int64_t)v1->x - v0->x;
        int64_t uy = (int64_t)v1->y - v0->y;
        int64_t uz = (int64_t)v1->z - v0->z;
        int64_t wx = (int64_t)v2->x - v0->x;
        int64_t wy = (int64_t)v2->y - v0->y;
        int64_t wz = (int64_t)v2->z - v0->z;
        int64_t fnx = uy * wz - uz * wy;
        int64_t fny = uz * wx - ux * wz;
        int64_t fnz = ux * wy - uy * wx;
        /* Body faces accumulate smooth outward normals; double-sided fins keep gentle upward bias. */
        if (tr->flags & AQ3D_TRI_DOUBLE) {
            if (fny < 0) { fnx = -fnx; fny = -fny; fnz = -fnz; }
            fnx /= 3; fny /= 3; fnz /= 3;
        }
        uint16_t ids[3] = { tr->i0, tr->i1, tr->i2 };
        for (int k = 0; k < 3; ++k) {
            aq3d_norm_acc[ids[k] * 3 + 0] += fnx;
            aq3d_norm_acc[ids[k] * 3 + 1] += fny;
            aq3d_norm_acc[ids[k] * 3 + 2] += fnz;
        }
    }
    for (int vi = 0; vi < m->vtx_count; ++vi) {
        double nx = (double)aq3d_norm_acc[vi * 3 + 0];
        double ny = (double)aq3d_norm_acc[vi * 3 + 1];
        double nz = (double)aq3d_norm_acc[vi * 3 + 2];
        double len = sqrt(nx * nx + ny * ny + nz * nz);
        if (len < 1e-3) {
            m->v[vi].nx = 0;
            m->v[vi].ny = 2896;
            m->v[vi].nz = 2896;
        } else {
            m->v[vi].nx = (int16_t)clamp_i((int)llround(nx * 4096.0 / len), -4096, 4096);
            m->v[vi].ny = (int16_t)clamp_i((int)llround(ny * 4096.0 / len), -4096, 4096);
            m->v[vi].nz = (int16_t)clamp_i((int)llround(nz * 4096.0 / len), -4096, 4096);
        }
    }
}

static double profile_envelope(int shape, double s)
{
    /* s in [0..1] from snout (0) to peduncle (1). */
    double base = sin(pow(s, 0.62) * 3.14159265) * (1.0 - 0.56 * s * s);
    switch (shape) {
    case AQ3D_SHAPE_TANG:
    case AQ3D_SHAPE_ANGEL:
    case AQ3D_SHAPE_SUNFISH:
        return sin(pow(s, 0.55) * 3.14159265) * (1.05 - 0.55 * s);
    case AQ3D_SHAPE_CLOWN:
    case AQ3D_SHAPE_PUFFER:
        return sin(pow(s, 0.52) * 3.14159265) * (1.08 - 0.42 * s);
    case AQ3D_SHAPE_SLENDER:
        return sin(pow(s, 0.58) * 3.14159265) * (0.95 - 0.35 * s);
    case AQ3D_SHAPE_RAY:
        return sin(pow(s, 0.68) * 3.14159265) * (1.15 - 0.65 * s * s);
    case AQ3D_SHAPE_SEAHORSE:
        return (0.45 + 0.55 * sin(s * 3.14159265)) * (1.0 - 0.62 * s);
    default:
        return base;
    }
}

static void build_mesh_archetype(aq3d_mesh_t *m, int shape)
{
    memset(m, 0, sizeof(*m));

    double ry_max = 380.0, rz_max = 230.0;
    double snout_x = 920.0, ped_x = -660.0;
    double tail_len = 360.0, tail_h = 330.0, tail_fork = 0.55;
    double dorsal_h = 240.0, dorsal_x0 = 240.0, dorsal_x1 = -440.0;
    double pec_x = 300.0, pec_len = 250.0, pec_span = 260.0;
    double vent_h = 150.0;

    switch (shape) {
    case AQ3D_SHAPE_KOI:
        ry_max = 360.0; rz_max = 245.0; tail_len = 370.0; tail_h = 340.0; tail_fork = 0.48;
        dorsal_h = 220.0; pec_len = 260.0; pec_span = 330.0;
        break;
    case AQ3D_SHAPE_TANG:
        ry_max = 560.0; rz_max = 175.0; snout_x = 860.0; ped_x = -620.0;
        tail_len = 310.0; tail_h = 310.0; tail_fork = 0.72;
        dorsal_h = 230.0; dorsal_x0 = 360.0; dorsal_x1 = -520.0;
        pec_len = 220.0; pec_span = 270.0; vent_h = 180.0;
        break;
    case AQ3D_SHAPE_ANGEL:
        ry_max = 540.0; rz_max = 165.0; snout_x = 820.0; ped_x = -560.0;
        tail_len = 340.0; tail_h = 340.0; tail_fork = 0.85;
        dorsal_h = 460.0; dorsal_x0 = 260.0; dorsal_x1 = -460.0;
        pec_len = 210.0; pec_span = 250.0; vent_h = 390.0;
        break;
    case AQ3D_SHAPE_CLOWN:
        ry_max = 420.0; rz_max = 250.0; snout_x = 840.0; ped_x = -620.0;
        tail_len = 290.0; tail_h = 290.0; tail_fork = 0.92;
        dorsal_h = 210.0; dorsal_x0 = 280.0; dorsal_x1 = -460.0;
        pec_len = 250.0; pec_span = 340.0; vent_h = 160.0;
        break;
    case AQ3D_SHAPE_SLENDER:
        ry_max = 250.0; rz_max = 175.0; snout_x = 960.0; ped_x = -700.0;
        tail_len = 330.0; tail_h = 270.0; tail_fork = 0.44;
        dorsal_h = 160.0; dorsal_x0 = 120.0; dorsal_x1 = -480.0;
        pec_len = 200.0; pec_span = 260.0; vent_h = 120.0;
        break;
    case AQ3D_SHAPE_PUFFER:
        ry_max = 440.0; rz_max = 360.0; snout_x = 780.0; ped_x = -580.0;
        tail_len = 260.0; tail_h = 230.0; tail_fork = 0.90;
        dorsal_h = 140.0; dorsal_x0 = -80.0; dorsal_x1 = -460.0;
        pec_x = 240.0; pec_len = 190.0; pec_span = 290.0; vent_h = 110.0;
        break;
    case AQ3D_SHAPE_RAY:
        ry_max = 125.0; rz_max = 720.0; snout_x = 820.0; ped_x = -420.0;
        tail_len = 620.0; tail_h = 65.0; tail_fork = 0.95;
        dorsal_h = 35.0; pec_x = 180.0; pec_len = 120.0; pec_span = 120.0; vent_h = 25.0;
        break;
    case AQ3D_SHAPE_LION:
        ry_max = 420.0; rz_max = 220.0; snout_x = 840.0; ped_x = -620.0;
        tail_len = 350.0; tail_h = 320.0; tail_fork = 0.88;
        dorsal_h = 410.0; dorsal_x0 = 360.0; dorsal_x1 = -460.0;
        pec_x = 280.0; pec_len = 350.0; pec_span = 420.0; vent_h = 250.0;
        break;
    case AQ3D_SHAPE_SEAHORSE:
        ry_max = 360.0; rz_max = 210.0; snout_x = 680.0; ped_x = -620.0;
        tail_len = 240.0; tail_h = 150.0; tail_fork = 0.90;
        dorsal_h = 210.0; dorsal_x0 = 140.0; dorsal_x1 = -320.0;
        pec_x = 200.0; pec_len = 140.0; pec_span = 160.0; vent_h = 60.0;
        break;
    case AQ3D_SHAPE_SUNFISH:
        ry_max = 600.0; rz_max = 190.0; snout_x = 740.0; ped_x = -560.0;
        tail_len = 190.0; tail_h = 440.0; tail_fork = 0.95;
        dorsal_h = 440.0; dorsal_x0 = 40.0; dorsal_x1 = -480.0;
        pec_x = 220.0; pec_len = 180.0; pec_span = 190.0; vent_h = 420.0;
        break;
    default:
        break;
    }

    enum { RINGS = 11, SEGS = 10 };
    const double two_pi = 6.28318530718;
    int nose_idx = add_vtx(m, (int)snout_x, (shape == AQ3D_SHAPE_SEAHORSE ? 240 : 0), 0, 0, 31, AQ3D_PART_BODY);

    int ring_start[RINGS];
    for (int r = 0; r < RINGS; ++r) {
        double s = 0.06 + 0.88 * ((double)r / (double)(RINGS - 1));
        double mx = snout_x + (ped_x - snout_x) * s;
        double env = profile_envelope(shape, s);
        double ry = ry_max * env;
        double rz = rz_max * (0.55 + 0.45 * env) * (1.0 - 0.35 * s * s);
        if (shape == AQ3D_SHAPE_RAY) {
            ry = ry_max * (0.45 + 0.55 * env);
            rz = rz_max * sin(pow(s, 0.72) * 3.14159265);
        }
        double y_off = 0.0;
        if (shape == AQ3D_SHAPE_SEAHORSE) {
            y_off = 220.0 * sin((0.5 - s) * 2.8);
        }
        int u = (int)(s * 94.0);
        ring_start[r] = m->vtx_count;
        for (int k = 0; k < SEGS; ++k) {
            double ang = two_pi * (double)k / (double)SEGS;
            double ca = cos(ang);
            double sa = sin(ang);
            /* Teardrop cross section: slightly fuller upper flank, sleeker belly keel. */
            double vy = y_off + ry * ca * (ca > 0 ? 1.03 : 0.94);
            double vz = rz * sa * (1.0 - 0.14 * fabs(ca));
            int v = 2 + (int)((1.0 - ca) * 29.5);
            add_vtx(m, (int)mx, (int)vy, (int)vz, u, v, AQ3D_PART_BODY);
        }
    }

    int tail_cap_idx = add_vtx(m, (int)(ped_x - 45.0),
                               (shape == AQ3D_SHAPE_SEAHORSE ? -240 : 0), 0, 95, 31, AQ3D_PART_BODY);

    /* Nose cap fan (outward CCW from snout). */
    for (int k = 0; k < SEGS; ++k) {
        int kn = (k + 1) % SEGS;
        add_tri(m, nose_idx, ring_start[0] + k, ring_start[0] + kn, 0);
    }
    /* Body rings (outward CCW). */
    for (int r = 0; r < RINGS - 1; ++r) {
        int a0 = ring_start[r];
        int b0 = ring_start[r + 1];
        for (int k = 0; k < SEGS; ++k) {
            int kn = (k + 1) % SEGS;
            add_tri(m, a0 + k, b0 + kn, a0 + kn, 0);
            add_tri(m, a0 + k, b0 + k, b0 + kn, 0);
        }
    }
    /* Tail peduncle cap (outward CCW). */
    int last_ring = ring_start[RINGS - 1];
    for (int k = 0; k < SEGS; ++k) {
        int kn = (k + 1) % SEGS;
        add_tri(m, tail_cap_idx, last_ring + kn, last_ring + k, 0);
    }

    /* Caudal (tail) fin: 2-column curved fan attached to peduncle. */
    double ped_y = (shape == AQ3D_SHAPE_SEAHORSE) ? -220.0 : 0.0;
    double tx_root = ped_x + 25.0;
    double tx_mid = ped_x - tail_len * 0.52;
    double tx_tip = ped_x - tail_len;
    int t_r0 = add_vtx(m, (int)tx_root, (int)(ped_y + tail_h * 0.22), 0, 97, 10, AQ3D_PART_TAIL);
    int t_r1 = add_vtx(m, (int)tx_root, (int)ped_y, 0, 97, 31, AQ3D_PART_TAIL);
    int t_r2 = add_vtx(m, (int)tx_root, (int)(ped_y - tail_h * 0.22), 0, 97, 52, AQ3D_PART_TAIL);
    int t_m0 = add_vtx(m, (int)tx_mid, (int)(ped_y + tail_h * 0.65), 0, 111, 5, AQ3D_PART_TAIL);
    int t_m1 = add_vtx(m, (int)tx_mid, (int)ped_y, 0, 111, 31, AQ3D_PART_TAIL);
    int t_m2 = add_vtx(m, (int)tx_mid, (int)(ped_y - tail_h * 0.62), 0, 111, 57, AQ3D_PART_TAIL);
    int t_t0 = add_vtx(m, (int)tx_tip, (int)(ped_y + tail_h), 0, 126, 2, AQ3D_PART_TAIL);
    int t_t1 = add_vtx(m, (int)(ped_x - tail_len * tail_fork), (int)ped_y, 0, 126, 31, AQ3D_PART_TAIL);
    int t_t2 = add_vtx(m, (int)tx_tip, (int)(ped_y - tail_h * 0.96), 0, 126, 60, AQ3D_PART_TAIL);
    uint16_t fin_flags = AQ3D_TRI_DOUBLE | AQ3D_TRI_FIN;
    add_tri(m, t_r0, t_r1, t_m1, fin_flags);
    add_tri(m, t_r0, t_m1, t_m0, fin_flags);
    add_tri(m, t_r1, t_r2, t_m2, fin_flags);
    add_tri(m, t_r1, t_m2, t_m1, fin_flags);
    add_tri(m, t_m0, t_m1, t_t1, fin_flags);
    add_tri(m, t_m0, t_t1, t_t0, fin_flags);
    add_tri(m, t_m1, t_m2, t_t2, fin_flags);
    add_tri(m, t_m1, t_t2, t_t1, fin_flags);

    /* Dorsal fin along spine top. */
    double ds0 = clamp_i((int)((snout_x - dorsal_x0) * 100.0 / (snout_x - ped_x)), 10, 80) / 100.0;
    double ds1 = clamp_i((int)((snout_x - dorsal_x1) * 100.0 / (snout_x - ped_x)), 20, 92) / 100.0;
    double dy0 = ry_max * profile_envelope(shape, ds0) * 0.92;
    double dy1 = ry_max * profile_envelope(shape, ds1) * 0.88;
    double dy_mid = ry_max * profile_envelope(shape, 0.5 * (ds0 + ds1)) * 0.94;
    if (shape == AQ3D_SHAPE_SEAHORSE) { dy0 += 80.0; dy_mid -= 20.0; dy1 -= 110.0; }
    int d_b0 = add_vtx(m, (int)dorsal_x0, (int)dy0, 0, 98, 22, AQ3D_PART_DORSAL);
    int d_b1 = add_vtx(m, (int)(0.5 * (dorsal_x0 + dorsal_x1)), (int)dy_mid, 0, 108, 22, AQ3D_PART_DORSAL);
    int d_b2 = add_vtx(m, (int)dorsal_x1, (int)dy1, 0, 118, 22, AQ3D_PART_DORSAL);
    int d_t0 = add_vtx(m, (int)(dorsal_x0 - 110.0), (int)(dy0 + dorsal_h * 0.78), 0, 104, 4, AQ3D_PART_DORSAL);
    int d_t1 = add_vtx(m, (int)(0.5 * (dorsal_x0 + dorsal_x1) - 130.0), (int)(dy_mid + dorsal_h), 0, 115, 2, AQ3D_PART_DORSAL);
    int d_t2 = add_vtx(m, (int)(dorsal_x1 - 120.0), (int)(dy1 + dorsal_h * 0.65), 0, 125, 6, AQ3D_PART_DORSAL);
    add_tri(m, d_b0, d_b1, d_t1, fin_flags);
    add_tri(m, d_b0, d_t1, d_t0, fin_flags);
    add_tri(m, d_b1, d_b2, d_t2, fin_flags);
    add_tri(m, d_b1, d_t2, d_t1, fin_flags);

    /* Ventral / anal fin. */
    double vx0 = dorsal_x0 - 220.0, vx1 = dorsal_x1 - 40.0;
    double vy0 = -ry_max * 0.68, vy1 = -ry_max * 0.42;
    int v_b0 = add_vtx(m, (int)vx0, (int)vy0, 0, 98, 42, AQ3D_PART_VENTRAL);
    int v_b1 = add_vtx(m, (int)vx1, (int)vy1, 0, 116, 42, AQ3D_PART_VENTRAL);
    int v_t0 = add_vtx(m, (int)(vx0 - 90.0), (int)(vy0 - vent_h * 0.85), 0, 108, 60, AQ3D_PART_VENTRAL);
    int v_t1 = add_vtx(m, (int)(vx1 - 110.0), (int)(vy1 - vent_h), 0, 124, 61, AQ3D_PART_VENTRAL);
    add_tri(m, v_b0, v_t1, v_b1, fin_flags);
    add_tri(m, v_b0, v_t0, v_t1, fin_flags);

    /* Symmetric left & right 3D pectoral fins (animated around shoulder pivot). */
    double ps = clamp_i((int)((snout_x - pec_x) * 100.0 / (snout_x - ped_x)), 15, 65) / 100.0;
    double penv = profile_envelope(shape, ps);
    double py_piv = -ry_max * penv * 0.14;
    double pz_piv = rz_max * (0.55 + 0.45 * penv) * 0.88;
    m->pec_piv_x = (int16_t)pec_x;
    m->pec_piv_y = (int16_t)py_piv;
    m->pec_piv_z = (int16_t)pz_piv;

    for (int side = -1; side <= 1; side += 2) {
        int part = side > 0 ? AQ3D_PART_PEC_R : AQ3D_PART_PEC_L;
        double sz = side * pz_piv;
        int p0 = add_vtx(m, (int)pec_x, (int)(py_piv + 45.0), (int)sz, 98, 28, part);
        int p1 = add_vtx(m, (int)(pec_x - 35.0), (int)(py_piv - 45.0), (int)sz, 98, 46, part);
        int p2 = add_vtx(m, (int)(pec_x - pec_len * 0.85), (int)(py_piv + pec_span * 0.28),
                         (int)(sz + side * pec_span), 124, 20, part);
        int p3 = add_vtx(m, (int)(pec_x - pec_len), (int)(py_piv - pec_span * 0.25),
                         (int)(sz + side * pec_span * 0.86), 125, 42, part);
        int p4 = add_vtx(m, (int)(pec_x - pec_len * 0.72), (int)(py_piv - pec_span * 0.55),
                         (int)(sz + side * pec_span * 0.65), 118, 56, part);
        add_tri(m, p0, p1, p3, fin_flags);
        add_tri(m, p0, p3, p2, fin_flags);
        add_tri(m, p1, p4, p3, fin_flags);
    }

    /* Radial 3D spines for Pufferfish (pop outward dynamically when inflated). */
    if (shape == AQ3D_SHAPE_PUFFER) {
        static const int8_t sp_dirs[10][3] = {
            {  4,  7,  4 }, {  4,  7, -4 }, { -2,  8,  0 },
            {  2, -7,  5 }, {  2, -7, -5 }, { -3, -7,  0 },
            {  3,  1,  8 }, { -3,  2,  8 }, {  3,  1, -8 }, { -3,  2, -8 }
        };
        for (int i = 0; i < 10; ++i) {
            int bx = sp_dirs[i][0] * 58;
            int by = sp_dirs[i][1] * 42;
            int bz = sp_dirs[i][2] * 34;
            int s0 = add_vtx(m, bx + 28, by, bz, 100, 12, AQ3D_PART_SPINE);
            int s1 = add_vtx(m, bx - 28, by + 22, bz - 18, 100, 12, AQ3D_PART_SPINE);
            int tip = add_vtx(m, bx + sp_dirs[i][0] * 14, by + sp_dirs[i][1] * 18,
                              bz + sp_dirs[i][2] * 16, 122, 6, AQ3D_PART_SPINE);
            add_tri(m, s0, s1, tip, AQ3D_TRI_DOUBLE | AQ3D_TRI_SPINE);
        }
    }

    compute_normals(m);
}

typedef struct {
    uint8_t shape;
    uint8_t pattern;
    uint32_t dorsal;
    uint32_t flank;
    uint32_t belly;
    uint32_t accent;
    uint32_t fin;
    uint32_t eye;
} aq3d_species_style_t;

enum {
    PAT_SOLID = 0,
    PAT_KOI_PATCH,
    PAT_NEON_STRIPE,
    PAT_BARS,
    PAT_CLOWN,
    PAT_TANG_PALETTE,
    PAT_SPOTS,
    PAT_HORIZ_STRIPE,
    PAT_TAIL_BLAZE,
    PAT_FIN_RAYS
};

static const aq3d_species_style_t aq3d_styles[AQ3D_SPECIES_SLOTS] = {
    [0]  = { AQ3D_SHAPE_KOI,      PAT_KOI_PATCH,    0xf15a24, 0xff8c42, 0xfff3dc, 0xffffff, 0xffc688, 0x161b22 }, /* 橙色锦鲤 */
    [1]  = { AQ3D_SHAPE_KOI,      PAT_KOI_PATCH,    0xf35c78, 0xff9db0, 0xfff0f3, 0xffffff, 0xffc4d2, 0x1b1520 }, /* 珊瑚粉锦鲤 */
    [2]  = { AQ3D_SHAPE_SLENDER,  PAT_NEON_STRIPE,  0x2894d8, 0x52d8ff, 0xe8f8ff, 0xff3b5c, 0x8aeaff, 0x0e1a28 }, /* 霓虹灯鱼 */
    [3]  = { AQ3D_SHAPE_TANG,     PAT_SOLID,        0xf4b400, 0xffe042, 0xfff199, 0xfff8d6, 0xffe970, 0x1e2018 }, /* 黄吊 */
    [4]  = { AQ3D_SHAPE_ANGEL,    PAT_BARS,         0xd2a84f, 0xf2e4c4, 0xfff8ea, 0x2f3542, 0xf6d896, 0x1b1e24 }, /* 条纹神仙鱼 */
    [5]  = { AQ3D_SHAPE_CLOWN,    PAT_TAIL_BLAZE,   0x129c8e, 0x2fd6bc, 0xcdfcf2, 0x9efcf0, 0x6cead5, 0x102224 }, /* 青绿礁鱼 */
    [6]  = { AQ3D_SHAPE_PUFFER,   PAT_SPOTS,        0xd29a3d, 0xf2be5c, 0xfff0c2, 0x8f5b24, 0xffe08e, 0x181b22 }, /* 河豚 */
    [7]  = { AQ3D_SHAPE_CLOWN,    PAT_CLOWN,        0xf2521d, 0xff7433, 0xffaa68, 0xffffff, 0xff9448, 0x181414 }, /* 小丑鱼 */
    [8]  = { AQ3D_SHAPE_TANG,     PAT_TANG_PALETTE, 0x1453c4, 0x2675f0, 0x6ea8ff, 0x121926, 0xffe44a, 0x101824 }, /* 蓝吊 */
    [9]  = { AQ3D_SHAPE_ANGEL,    PAT_FIN_RAYS,     0x8f1d4e, 0xd83268, 0x4b246e, 0x72e6ff, 0xf9699b, 0x181020 }, /* 斗鱼 */
    [10] = { AQ3D_SHAPE_SLENDER,  PAT_TAIL_BLAZE,   0x3880c8, 0x9bd2ff, 0xeef8ff, 0xff629a, 0xff78a6, 0x121b26 }, /* 孔雀鱼 */
    [11] = { AQ3D_SHAPE_LION,     PAT_BARS,         0xc94228, 0xf48b64, 0xffe5d4, 0x451812, 0xffbba0, 0x1e1414 }, /* 狮子鱼 */
    [12] = { AQ3D_SHAPE_SEAHORSE, PAT_SPOTS,        0xe6842c, 0xffb357, 0xffe8b8, 0x9c4614, 0xffd185, 0x1c140e }, /* 海马 */
    [13] = { AQ3D_SHAPE_PUFFER,   PAT_SPOTS,        0xd6a622, 0xf5d148, 0xfff4bc, 0x3b2d18, 0xffe885, 0x1a1814 }, /* 箱鲀 */
    [14] = { AQ3D_SHAPE_TANG,     PAT_BARS,         0xf2b71d, 0xfff2a8, 0xffffff, 0x222733, 0xffe670, 0x141820 }, /* 蝴蝶鱼 */
    [15] = { AQ3D_SHAPE_SLENDER,  PAT_HORIZ_STRIPE, 0x32589c, 0xc8def4, 0xf2f8ff, 0x1f3668, 0xa8ccf2, 0x101826 }, /* 斑马鱼 */
    [16] = { AQ3D_SHAPE_SLENDER,  PAT_SPOTS,        0x6e5a44, 0x9c8266, 0xd9ccb8, 0x3d3024, 0xbca486, 0x1e1a14 }, /* 弹涂鱼 */
    [17] = { AQ3D_SHAPE_CLOWN,    PAT_SPOTS,        0x4c94b8, 0x9bd8ee, 0xe8f9ff, 0xffffff, 0xb8ebfa, 0x12202a }, /* 珍珠马甲鱼 */
    [18] = { AQ3D_SHAPE_SLENDER,  PAT_TAIL_BLAZE,   0x232830, 0x3b424d, 0x626b78, 0xff3b30, 0xff4538, 0x14161a }, /* 红尾黑鲨 */
    [19] = { AQ3D_SHAPE_SLENDER,  PAT_NEON_STRIPE,  0x7eb8cc, 0xc5effa, 0xe8fbff, 0x7af4ff, 0xd8f6ff, 0x18242a }, /* 玻璃猫鱼 */
    [20] = { AQ3D_SHAPE_SLENDER,  PAT_SOLID,        0x4488aa, 0x77bbdd, 0xddeeff, 0xffffff, 0x99ddee, 0x142028 }, /* retired */
    [21] = { AQ3D_SHAPE_RAY,      PAT_SPOTS,        0xa8825a, 0xd4b084, 0xf2e4cc, 0x664a2e, 0xc8a478, 0x221a14 }, /* 鳎鱼 */
    [22] = { AQ3D_SHAPE_RAY,      PAT_SPOTS,        0x2e6e9c, 0x4ca2d4, 0xdcf4ff, 0x7de6ff, 0x64bce6, 0x10202e }, /* 蓝点魟 */
    [23] = { AQ3D_SHAPE_CLOWN,    PAT_KOI_PATCH,    0x1e9c8c, 0x4ad8a8, 0xff9a76, 0xffe46b, 0x6ee6c2, 0x102220 }, /* 鹦嘴鱼 */
    [24] = { AQ3D_SHAPE_SLENDER,  PAT_HORIZ_STRIPE, 0x249c6e, 0xf2647d, 0xffe08a, 0x48e8e0, 0x6cecc6, 0x162028 }, /* 彩虹隆头鱼 */
    [25] = { AQ3D_SHAPE_ANGEL,    PAT_BARS,         0xe03224, 0xff6233, 0xffa852, 0x201824, 0xff7e3a, 0x1c1414 }, /* 火焰神仙鱼 */
    [26] = { AQ3D_SHAPE_SUNFISH,  PAT_SPOTS,        0x5a738a, 0x98b2c7, 0xe4eff5, 0xc4dce8, 0x7e9cb5, 0x18222c }, /* 翻车鱼 */
    [27] = { AQ3D_SHAPE_TANG,     PAT_SOLID,        0x728ca3, 0xc6dae8, 0xf7fcff, 0xffffff, 0xd4e6f2, 0x141e26 }, /* 银鲳 */
    [28] = { AQ3D_SHAPE_LION,     PAT_NEON_STRIPE,  0x1d5ca8, 0x68b6eb, 0xeef8ff, 0xa8eaff, 0x9ee0ff, 0x101c2c }, /* 飞鱼 */
    [29] = { AQ3D_SHAPE_SLENDER,  PAT_FIN_RAYS,     0x7f9db5, 0xdcecf5, 0xffffff, 0xffb8d0, 0xeaf4fa, 0x18222a }, /* 银龙鱼 */
};

static void generate_species_texture(int kind, uint16_t *tex)
{
    const aq3d_species_style_t *st = &aq3d_styles[kind];
    uint16_t c_top = rgb565_from_u32(st->dorsal);
    uint16_t c_mid = rgb565_from_u32(st->flank);
    uint16_t c_bot = rgb565_from_u32(st->belly);
    uint16_t c_acc = rgb565_from_u32(st->accent);
    uint16_t c_fin = rgb565_from_u32(st->fin);
    uint16_t c_eye = rgb565_from_u32(st->eye);
    uint16_t c_sclera = rgb565_from_u32(0xfffbe8);
    uint16_t c_white = rgb565_from_u32(0xffffff);
    uint16_t c_dark = rgb565_from_u32(0x181c22);

    for (int v = 0; v < AQ3D_TEX_H; ++v) {
        for (int u = 0; u < AQ3D_TEX_W; ++u) {
            uint16_t col;
            if (u >= 96) {
                /* Fin area: soft gradient + delicate fin ray shimmer. */
                int fu = u - 96; /* 0..31 */
                col = lerp_rgb565(c_mid, c_fin, fu, 24);
                if (((v + fu / 4) & 3) == 0) {
                    col = lerp_rgb565(col, c_acc, 3, 16);
                }
                if (st->pattern == PAT_CLOWN && fu >= 25) {
                    col = c_dark;
                } else if (st->pattern == PAT_TANG_PALETTE && v >= 16 && v <= 46 && fu >= 10) {
                    col = c_fin; /* Bright yellow tail wedge for blue tang */
                } else if (kind == 18 && fu >= 8) {
                    col = c_fin; /* Vivid red tail for redtail shark */
                }
                tex[v * AQ3D_TEX_W + u] = col;
                continue;
            }

            /* Body area: dorsal -> flank -> belly countershading */
            if (v < 32) col = lerp_rgb565(c_top, c_mid, v, 31);
            else col = lerp_rgb565(c_mid, c_bot, v - 32, 31);

            /* Subtle diamond scale shimmer */
            if (((u * 3 + v * 5) & 15) == 0) {
                col = lerp_rgb565(col, c_white, 2, 16);
            }

            switch (st->pattern) {
            case PAT_KOI_PATCH: {
                int p1 = (u - 30) * (u - 30) + (v - 20) * (v - 20) * 2;
                int p2 = (u - 66) * (u - 66) + (v - 26) * (v - 26) * 2;
                if (p1 < 230 || p2 < 200) col = lerp_rgb565(col, c_acc, 13, 16);
                if ((u - 48) * (u - 48) + (v - 16) * (v - 16) < 95) col = c_top;
                break;
            }
            case PAT_NEON_STRIPE:
                if (v >= 23 && v <= 30 && u >= 18) col = c_acc;
                if (kind == 2 && v >= 33 && v <= 46 && u >= 46) col = c_acc;
                if (kind == 2 && v >= 22 && v <= 28 && u >= 16) col = rgb565_from_u32(0x36f2ff);
                break;
            case PAT_BARS:
                if ((u >= 25 && u <= 31) || (u >= 45 && u <= 51) || (u >= 66 && u <= 72)) {
                    col = lerp_rgb565(col, c_acc, 13, 16);
                }
                if (kind == 14 && (u - 68) * (u - 68) + (v - 22) * (v - 22) < 42) {
                    col = c_acc; /* Butterflyfish eye-spot */
                }
                break;
            case PAT_CLOWN:
                if ((u >= 22 && u <= 29) || (u >= 46 && u <= 54) || (u >= 74 && u <= 79)) {
                    col = c_acc;
                } else if (u == 21 || u == 30 || u == 45 || u == 55 || u == 73 || u == 80) {
                    col = c_dark;
                }
                break;
            case PAT_TANG_PALETTE:
                if (u >= 28 && u <= 78 && v >= 14 && v <= 30) {
                    int dy = v - 22;
                    if (u <= 44 || abs(dy) <= 4) col = c_acc;
                }
                if (u >= 76 && v >= 22 && v <= 40) col = c_fin;
                break;
            case PAT_SPOTS: {
                int gx = (u % 14) - 7;
                int gy = (v % 12) - 6;
                if (u >= 22 && v >= 8 && v <= 52 && gx * gx + gy * gy <= 9) {
                    col = lerp_rgb565(col, c_acc, 12, 16);
                }
                break;
            }
            case PAT_HORIZ_STRIPE:
                if ((v >= 18 && v <= 22) || (v >= 28 && v <= 32) || (v >= 38 && v <= 42)) {
                    if (u >= 24) col = lerp_rgb565(col, c_acc, 12, 16);
                }
                break;
            case PAT_TAIL_BLAZE:
                if (u >= 62) col = lerp_rgb565(col, c_acc, u - 62, 33);
                break;
            case PAT_FIN_RAYS:
                if (u >= 52 && ((v & 7) < 3)) col = lerp_rgb565(col, c_acc, 8, 16);
                break;
            default:
                break;
            }

            /* Subtle gill curve behind head */
            if (u >= 24 && u <= 26 && v >= 20 && v <= 44) {
                col = lerp_rgb565(col, c_dark, 5, 16);
            }

            /* Glossy eye on upper cheek */
            int ex = (st->shape == AQ3D_SHAPE_SEAHORSE) ? 14 : 15;
            int ey = (st->shape == AQ3D_SHAPE_RAY) ? 20 : 24;
            int edx = u - ex, edy = v - ey;
            int er2 = edx * edx + edy * edy;
            if (er2 <= 22) {
                if (er2 <= 8) col = c_eye;
                else col = c_sclera;
                if ((edx == -1 || edx == 0) && (edy == -2 || edy == -1)) col = c_white;
            }

            tex[v * AQ3D_TEX_W + u] = col;
        }
    }
}

#ifdef CONFIG_AQUARIUM
/* Keep atlas fetches, LVGL and the GPU on their original tasks. Only
 * software rasterization runs here. No outstanding job spans two draws. */
static struct {
    OS_SEM wake, done;
    aquarium_rows_fn render;
    void *job;
    bool ready;
} raster;

static void raster_worker(void *unused)
{
    (void)unused;
    for (;;) {
        if (os_sem_pend(&raster.wake, 0)) continue;
        raster.render(raster.job, 1, 2);
        os_sem_post(&raster.done);
    }
}

static void start_raster_worker(void)
{
    if (raster.ready || os_sem_create(&raster.wake, 0)) return;
    if (!os_sem_create(&raster.done, 0)) {
        /* The LVGL task can migrate during startup. Keep the second raster
         * lane on CPU 1 regardless of where initialization happened. */
        const unsigned core = 1u;
        if (!os_task_create_affinity_core(raster_worker, NULL, 17, 2048, 0, "aq_raster", core)) {
            raster.ready = true;
            printf("[Aquarium] raster worker cpu=%u\n", core);
            return;
        }
        os_sem_del(&raster.done, 0);
    }
    os_sem_del(&raster.wake, 0);
}
#endif

void aquarium_3d_run_rows(aquarium_rows_fn render, void *job)
{
#ifdef CONFIG_AQUARIUM
    if (raster.ready) {
        raster.render = render;
        raster.job = job;
        if (!os_sem_post(&raster.wake)) {
            render(job, 0, 2);
            while (os_sem_pend(&raster.done, 0)) {}
            return;
        }
    }
    render(job, 0, 1);
#else
    /* Exercise the same partition in desktop replay, in reverse order. */
    render(job, 1, 2);
    render(job, 0, 2);
#endif
}

bool aquarium_3d_init(void)
{
#ifdef CONFIG_AQUARIUM
    start_raster_worker();
#endif
    if (aq3d_initialized) return true;
    for (int i = 0; i < 1024; ++i) {
        double rad = (double)i * (6.28318530718 / 1024.0);
        aq3d_sin_lut[i] = (int16_t)llround(sin(rad) * 16384.0);
    }
    aq25_unload();
    read_index(false);
    aquarium_3d_finish_reload(true);
    /* Only allocate procedural 3D meshes/textures (~620 KiB) if some fish species lack AQ2P art */
    if (aq25_valid_fish_n < AQUARIUM_SPECIES_COUNT) {
        aq3d_meshes = (aq3d_mesh_t *)malloc(sizeof(aq3d_mesh_t) * AQ3D_SHAPE_COUNT);
        aq3d_textures = (uint16_t *)malloc(sizeof(uint16_t) * AQ3D_TEX_W * AQ3D_TEX_H * AQ3D_SPECIES_SLOTS);
        aq3d_zbuf = (uint16_t *)malloc(sizeof(uint16_t) * AQ3D_ZBUF_W * AQ3D_ZBUF_H);
        aq3d_xform = (aq3d_xform_t *)malloc(sizeof(aq3d_xform_t) * AQ3D_MAX_VTX);
        aq3d_norm_acc = (int64_t *)malloc(sizeof(int64_t) * AQ3D_MAX_VTX * 3u);
        if (!aq3d_meshes || !aq3d_textures || !aq3d_zbuf || !aq3d_xform || !aq3d_norm_acc) {
            aquarium_3d_destroy();
            return false;
        }
        for (int s = 0; s < AQ3D_SHAPE_COUNT; ++s) {
            build_mesh_archetype(&aq3d_meshes[s], s);
        }
        for (int k = 0; k < AQ3D_SPECIES_SLOTS; ++k) {
            generate_species_texture(k, aq3d_textures + (size_t)k * AQ3D_TEX_W * AQ3D_TEX_H);
        }
        free(aq3d_norm_acc);
        aq3d_norm_acc = NULL;
    }
    aq3d_initialized = true;
    return true;
}

void aquarium_3d_destroy(void)
{
    aq25_unload();
    free(aq3d_meshes); aq3d_meshes = NULL;
    free(aq3d_textures); aq3d_textures = NULL;
    free(aq3d_zbuf); aq3d_zbuf = NULL;
    free(aq3d_xform); aq3d_xform = NULL;
    free(aq3d_norm_acc); aq3d_norm_acc = NULL;
    aq3d_initialized = false;
}

bool aquarium_3d_ready(void)
{
    return aq3d_initialized;
}

int aquarium_3d_atlas_species(void)
{
    return aq25_valid_fish_n;
}

bool aquarium_3d_has_species(int kind)
{
    return aq25_species && kind >= 0 && kind < aq25_slot_n && aq25_species[kind].valid;
}

bool aquarium_3d_has_shark(void)
{
    return aq25_has_shark_flag;
}

bool aquarium_3d_render_thumb_argb8888(int kind, uint8_t *dest, int tw, int th)
{
    if (!dest || tw <= 0 || th <= 0 || !aquarium_3d_has_species(kind)) return false;
    const aq25_species_t *sp = &aq25_species[kind];
    const aq25_frame_t *fr = &aq25_frames[kind * aq25_yaw_n + (aq25_yaw_n / 2)];
    if (!fr->w || !fr->h) return false;
    size_t fbytes = (size_t)fr->w * (size_t)fr->h * 2u;

    /* Use cached block if already hot; otherwise read ONLY the 1 side-profile frame (~12 KiB) */
    const uint8_t *pix = NULL;
    uint8_t *tmp = NULL;
    int slot = aq25_species_slot[kind];
    if (slot >= 0 && slot < AQ25_CACHE_SLOTS && aq25_cache[slot].data &&
        aq25_cache[slot].loaded >= fr->rel_off + fbytes) {
        pix = aq25_cache[slot].data + fr->rel_off;
    } else {
        tmp = (uint8_t *)malloc(fbytes);
        if (!tmp) return false;
        if (!aquarium_read_asset_slice("aq_fish25d.bin", fr->file_off, tmp, fbytes, NULL)) {
            free(tmp);
            return false;
        }
        pix = tmp;
    }

    memset(dest, 0, (size_t)tw * (size_t)th * 4u);
    int w = tw, h = (int)fr->h * w / (int)fr->w;
    if (h > th) { h = th; w = (int)fr->w * h / (int)fr->h; }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    int ox = (tw - w) / 2, oy = (th - h) / 2;
    const uint16_t *pal = sp->palette;
    for (int y = 0; y < h; ++y) {
        int sy = y * (int)fr->h / h;
        for (int x = 0; x < w; ++x) {
            int sx = x * (int)fr->w / w;
            const uint8_t *tp = pix + ((size_t)sy * fr->w + (size_t)sx) * 2u;
            uint8_t a = tp[1];
            if (a < 8u) continue;
            uint16_t c = pal[tp[0]];
            uint8_t *px = dest + ((size_t)(oy + y) * (size_t)tw + (size_t)(ox + x)) * 4u;
            px[0] = (uint8_t)((c & 31u) * 255u / 31u);
            px[1] = (uint8_t)(((c >> 5) & 63u) * 255u / 63u);
            px[2] = (uint8_t)(((c >> 11) & 31u) * 255u / 31u);
            px[3] = a;
        }
    }
    free(tmp);
    return true;
}

static inline uint16_t blend_rgb565_fast(uint16_t dst, uint16_t src, unsigned a8)
{
    unsigned a5 = (a8 + 4u) >> 3; /* 0..32 */
    uint32_t d = ((uint32_t)dst | ((uint32_t)dst << 16)) & 0x07E0F81Fu;
    uint32_t s = ((uint32_t)src | ((uint32_t)src << 16)) & 0x07E0F81Fu;
    uint32_t r = (d + (((s - d) * a5) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

/* Intersect an inclusive screen span with 0 <= origin + x*step < limit.
 * Endpoint tests keep divisions off scanlines already inside the texture. */
static inline void clip_texel_span(int origin, int step, int limit, int *lo, int *hi)
{
    if (step < 0) {
        origin = limit - 1 - origin;
        step = -step;
    }
    int last = origin + *hi * step;
    if (last < 0 || origin + *lo * step >= limit) {
        *hi = -1;
        return;
    }
    /* A constant coordinate passed both tests, so neither division can
     * execute when step == 0. */
    if (origin + *lo * step < 0) *lo = (-origin + step - 1) / step;
    if (last >= limit) *hi = (limit - 1 - origin) / step;
}

typedef struct {
    uint16_t *frame;
    const uint16_t *palette;
    const uint8_t *pix;
    const int16_t *wave_u, *wave_v;
    int fb_w, fw, fh, bx0, bx1, by0, by1;
    int32_t su, sv, du_dx, dv_dx, du_dy, dv_dy;
    int min_v, max_v, tail;
    aquarium_3d_bounds_t bounds[2];
} atlas_rows_t;

static void raster_atlas_rows(void *job, int lane, int stride)
{
    atlas_rows_t *j = job;
    uint16_t *frame = j->frame;
    const uint16_t *active_pal = j->palette;
    const uint8_t *pix = j->pix;
    const int16_t *wave_u_lut = j->wave_u, *wave_v_lut = j->wave_v;
    int fb_w = j->fb_w, fw = j->fw, fh = j->fh, bx0 = j->bx0, bx1 = j->bx1;
    int32_t su_row = j->su + lane * j->du_dy, sv_row = j->sv + lane * j->dv_dy;
    int32_t du_dx = j->du_dx, dv_dx = j->dv_dx;
    int32_t du_dy = stride * j->du_dy, dv_dy = stride * j->dv_dy;
    int min_v = j->min_v, max_v = j->max_v, tail_thresh_u = j->tail;
    int min_x = fb_w, max_x = -1, min_y = j->by1 + 1, max_y = -1;
    const int32_t u_limit = fw << 10, v_limit = fh << 10;
    for (int py = j->by0 + lane; py <= j->by1; py += stride, su_row += du_dy, sv_row += dv_dy) {
        /* Clip the affine footprint once per row. Include every possible
         * vertical tail displacement, then check bent samples individually. */
        int lo = 0, hi = bx1 - bx0;
        clip_texel_span(sv_row - min_v, dv_dx, v_limit + max_v - min_v, &lo, &hi);
        if (lo > hi) continue;
        clip_texel_span(su_row, du_dx, u_limit, &lo, &hi);
        if (lo > hi) continue;

        int32_t su = su_row + lo * du_dx, sv = sv_row + lo * dv_dx;
        uint16_t *frow = frame + py * fb_w;
        int row_l = fb_w, row_r = -1;
        for (int px = bx0 + lo; px <= bx0 + hi; ++px, su += du_dx, sv += dv_dx) {
            int32_t u = su, v = sv;
            if (su < tail_thresh_u) {
                int rear = (tail_thresh_u - su) >> 10;
                if (rear > 95) rear = 95;
                u -= wave_u_lut[rear];
                v -= wave_v_lut[rear];
                if (u < 0) continue;
            }
            if ((unsigned)v >= (unsigned)v_limit) continue;
            const uint8_t *tp = pix + ((v >> 10) * fw + (u >> 10)) * 2;
            unsigned alpha = tp[1];
            if (alpha < 10u) continue;
            frow[px] = alpha >= 250u ? active_pal[tp[0]]
                                     : blend_rgb565_fast(frow[px], active_pal[tp[0]], alpha);
            if (row_r < 0) row_l = px;
            row_r = px;
        }
        if (row_r >= row_l) {
            if (row_l < min_x) min_x = row_l;
            if (row_r > max_x) max_x = row_r;
            if (py < min_y) min_y = py;
            max_y = py;
        }
    }
    if (max_x >= min_x)
        j->bounds[lane] = (aquarium_3d_bounds_t){ min_x, min_y, max_x, max_y, true };
}

static aquarium_3d_bounds_t draw_fish_atlas25d(uint16_t *frame, int fb_w, int fb_h,
                                               const aquarium_3d_params_t *p, int kind)
{
    aquarium_3d_bounds_t none = { 0, 0, 0, 0, false };
    const uint8_t *sp_block = aq25_fetch(kind, AQ25_CACHE_BUDGET);
    if (!sp_block) return none;
    const aq25_species_t *sp = &aq25_species[kind];
    const uint16_t *pal = sp->palette;

    /* Map 0..1023 yaw (0=right, 256=front viewer, 512=left, 768=rear away) to 0..yaw_n-1 + mirror */
    int y10 = p->yaw & 1023;
    bool mirror = (y10 > 256 && y10 < 768);
    int t = (y10 <= 256) ? (256 - y10) : ((y10 <= 768) ? (y10 - 256) : (1280 - y10));
    int yi = (t * (aq25_yaw_n - 1) + 256) / 512;
    yi = clamp_i(yi, 0, aq25_yaw_n - 1);
    const aq25_frame_t *fr = &aq25_frames[kind * aq25_yaw_n + yi];

    /* Exact continuous 3D ellipsoid width & height normalization across all 9 views:
     * eliminates sawtooth width pops and vertical bloat across frame boundaries. */
    const aq25_frame_t *front_fr = &aq25_frames[kind * aq25_yaw_n];
    const aq25_frame_t *side_fr  = &aq25_frames[kind * aq25_yaw_n + (aq25_yaw_n / 2)];
    const aq25_frame_t *rear_fr  = &aq25_frames[kind * aq25_yaw_n + (aq25_yaw_n - 1)];
    int hemi_ang = t - 256;
    int side_cos = cos_q14(hemi_ang);
    int end_w = (hemi_ang < 0) ? (int)front_fr->w : (int)rear_fr->w;
    int w_ideal = end_w + ((((int)sp->side_w - end_w) * side_cos) >> 14);
    if (w_ideal < 12) w_ideal = 12;
    int sx_q10 = clamp_i((w_ideal << 10) / (fr->w > 0 ? (int)fr->w : 1), 820, 1180);
    int sy_norm_q10 = clamp_i(((int)side_fr->h << 10) / (fr->h > 0 ? (int)fr->h : 1), 840, 1140);

    /* Authentic per-species aquarium size hierarchy across all 29 fish + Shark (slot 30) */
    static const uint16_t sp_scale_pct[31] = {
        222, /*  0: Orange Koi */
        218, /*  1: Pink Koi */
        140, /*  2: Neon Tetra */
        188, /*  3: Yellow Tang */
        186, /*  4: Striped Angelfish */
        184, /*  5: Teal Reef Fish */
        202, /*  6: Pufferfish */
        182, /*  7: Clownfish */
        192, /*  8: Blue Tang */
        184, /*  9: Betta */
        140, /* 10: Guppy */
        206, /* 11: Lionfish */
        162, /* 12: Seahorse */
        178, /* 13: Boxfish */
        186, /* 14: Butterflyfish */
        138, /* 15: Zebra Danio */
        184, /* 16: Mudskipper */
        194, /* 17: Pearl Gourami */
        200, /* 18: Redtail Black Shark */
        182, /* 19: Glass Catfish */
        180, /* 20: Retired Eel */
        196, /* 21: Sole */
        250, /* 22: Blue-spotted Stingray */
        204, /* 23: Parrotfish */
        196, /* 24: Rainbow Wrasse */
        184, /* 25: Flame Angelfish */
        196, /* 26: Ocean Sunfish */
        196, /* 27: Silver Pomfret */
        204, /* 28: Flying Fish */
        265, /* 29: Silver Arowana */
        100  /* 30: Great White Shark (scale = direct pixel width, e.g. 332) */
    };
    int scale_pct = (kind >= 0 && kind < 31) ? (int)sp_scale_pct[kind] : 190;
    int target_w = (p->scale * scale_pct) / 100;
    if (kind == AQ3D_PUFFER_ID && p->swell > 0) {
        target_w = target_w + (target_w * p->swell * 68) / (420 * 100);
    }
    int dist = clamp_i(AQ3D_CAM_DIST + p->z, 240, 700);
    int s_q10 = (int)(((int64_t)target_w * AQ3D_FOCAL * 1024) / ((int64_t)sp->side_w * dist));
    s_q10 = clamp_i(s_q10, 220, 2600);

    int stx = clamp_i(256 + p->stretch_x, 192, 340);
    int sty = clamp_i(256 + p->stretch_y, 192, 356);
    int sy_fwd_q10 = (int)(((int64_t)s_q10 * sy_norm_q10 * sty) >> 18);
    int sx_fwd_q10 = (int)(((int64_t)s_q10 * sx_q10 * stx) >> 18);
    if (sy_fwd_q10 < 160) sy_fwd_q10 = 160;
    if (sx_fwd_q10 < 160) sx_fwd_q10 = 160;

    int inv_sy_q10 = (1024 * 1024) / sy_fwd_q10;
    int inv_sx_q10 = (1024 * 1024) / sx_fwd_q10;

    int pitch_eff = (p->pitch * side_cos) >> 14;
    int rot_ang = mirror ? pitch_eff : -pitch_eff;
    int cr = cos_q14(rot_ang), sr = sin_q14(rot_ang);

    int fw = fr->w, fh = fr->h;
    int ax = fr->ax, ay = fr->ay;

    /* Tight screen bounding box by projecting the 4 sprite corners */
    int c_lx[4] = {
        mirror ? -(fw - ax) : -ax,
        mirror ? ax : (fw - ax),
        mirror ? -(fw - ax) : -ax,
        mirror ? ax : (fw - ax)
    };
    int c_ly[4] = { -ay, -ay, fh - ay, fh - ay };
    int bx0 = fb_w, bx1 = -1, by0 = fb_h, by1 = -1;
    for (int ci = 0; ci < 4; ++ci) {
        int wx = (c_lx[ci] * sx_fwd_q10) >> 10;
        int wy = (c_ly[ci] * sy_fwd_q10) >> 10;
        int sx_p = p->x + ((wx * cr + wy * sr) >> 14);
        int sy_p = p->y + ((-wx * sr + wy * cr) >> 14);
        if (sx_p < bx0) bx0 = sx_p;
        if (sx_p > bx1) bx1 = sx_p;
        if (sy_p < by0) by0 = sy_p;
        if (sy_p > by1) by1 = sy_p;
    }
    bool do_wave = (side_cos > 5500);
    int pad_y = do_wave ? 14 : 2;
    bx0 = clamp_i(bx0 - 3, 0, fb_w - 1);
    bx1 = clamp_i(bx1 + 3, 0, fb_w - 1);
    by0 = clamp_i(by0 - pad_y, 0, fb_h - 1);
    by1 = clamp_i(by1 + pad_y, 0, fb_h - 1);
    if (bx0 > bx1 || by0 > by1) return none;

    /* Pre-bake theme tint, depth fog, cave shadow, and species-specific reaction glow onto 256-entry palette */
    uint16_t fog_col = rgb565_from_u32(p->theme == 1 ? 0x3b5374u : (p->theme == 2 ? 0x0a1a32u : 0x0b5d80u));
    int cave_dim = clamp_i(p->cave_shade, 0, 232);
    int base_fog = p->z > 10 ? clamp_i((p->z - 10) * 11 / 8, 0, 126) : 0;
    int fog_a = (base_fog * (256 - cave_dim)) >> 8;
    int theme_dim = p->theme == 2 ? 44 : 0;
    uint16_t night_tint = rgb565_from_u32(0x0a1c36u);
    uint16_t cave_tint = rgb565_from_u32(0x030c14u);
    int glow_boost = (p->energy > 0) ? clamp_i(p->energy / 24, 0, 14) : 0;
    if (kind == AQ3D_PUFFER_ID && p->swell > 0) {
        int pb = p->swell / 40;
        if (pb > glow_boost) glow_boost = pb;
    }
    int neon_pulse = 0;
    if (kind == 2 && p->energy > 0) {
        int cyc = 176 + ((sin_q14((int)((p->phase & 255u) * 8u)) * 80) >> 14); /* 96..256 */
        neon_pulse = clamp_i((p->energy * cyc) >> 10, 0, 192);
    }
    uint16_t fish_pal[256];
    const uint16_t *active_pal = pal;
    if (glow_boost > 0 || neon_pulse > 0 || theme_dim > 0 || fog_a > 0 || cave_dim > 0) {
        uint16_t neon_col = rgb565_from_u32(0x78FFFFu);
        uint16_t blush_col = rgb565_from_u32(0xFFBAC8u);
        uint16_t gold_col = rgb565_from_u32(0xFFE8A6u);
        for (int i = 0; i < 256; ++i) {
            uint16_t c = pal[i];
            if (neon_pulse > 0) {
                unsigned cr5 = c >> 11, cg6 = (c >> 5) & 63u, cb5 = c & 31u;
                /* Selectively super-boost the cyan/blue iridescent stripe on Neon Tetra */
                if (cb5 >= 11u && cg6 >= 16u && cb5 + 2u >= cr5) {
                    c = blend_rgb565_fast(c, neon_col, (unsigned)neon_pulse);
                } else {
                    c = shade_rgb565(c, 64 + (glow_boost >> 1));
                }
            } else if (glow_boost > 0) {
                c = shade_rgb565(c, 64 + glow_boost);
                if (kind == 1 && p->energy > 40) {
                    c = blend_rgb565_fast(c, blush_col, (unsigned)clamp_i(p->energy / 7, 0, 44));
                } else if (kind == 4 && p->energy > 40) {
                    c = blend_rgb565_fast(c, gold_col, (unsigned)clamp_i(p->energy / 8, 0, 38));
                } else if (p->energy > 40 && kind >= 8 && kind < 30) {
                    uint32_t tint_hex = 0u;
                    if (kind == 8 || kind == 15) tint_hex = 0x80DCFFu;
                    else if (kind == 11 || kind == 14 || kind == 21) tint_hex = 0xFFDC98u;
                    else if (kind == 18 || kind == 25) tint_hex = 0xFF7852u;
                    else if (kind == 19) tint_hex = 0x90FFFFu;
                    else if (kind == 24) tint_hex = 0x80F5D0u;
                    else if (kind == 27 || kind == 29) tint_hex = 0xE8F8FFu;
                    if (tint_hex) {
                        uint16_t tcol = rgb565_from_u32(tint_hex);
                        unsigned amt = (unsigned)clamp_i(p->energy / (kind == 19 ? 5 : 7), 0, kind == 19 ? 68 : 46);
                        c = blend_rgb565_fast(c, tcol, amt);
                    }
                }
            }
            if (theme_dim > 0) c = blend_rgb565_fast(c, night_tint, (unsigned)theme_dim);
            if (fog_a > 0) c = blend_rgb565_fast(c, fog_col, (unsigned)fog_a);
            if (cave_dim > 0) c = blend_rgb565_fast(c, cave_tint, (unsigned)cave_dim);
            fish_pal[i] = c;
        }
        active_pal = fish_pal;
    }

    /* Authentic 2.5D lateral caudal swimming LUTs in Q10 (1024 = 1 texel):
     * - wave_u_lut: 3D lateral-wag horizontal foreshortening (tail swings into/out of Z)
     * - wave_v_lut: traveling S-curve fin undulation with phase lag toward the tail tip
     * Head & torso stay rock-solid; species-specific hinge preserves disc/puffer bodies. */
    static const uint8_t sp_hinge_pct[31] = {
        8,  8, 10, 17, 17, 10, 22, 10,  /* 0..7 */
        15, 6,  8, 18, 26, 24, 17,  7,  /* 8..15: Tang,Betta,Guppy,Lion,Seahorse,Box,Butterfly,Danio */
        14, 12, 9,  8, 12, 12,  4, 13,  /* 16..23: Mudskipper,Gourami,Redtail,GlassCat,-,Sole,Ray,Parrot */
        10, 16, 26, 17, 10,  4, 26      /* 24..30: Wrasse,Flame,Sunfish,Pomfret,Flying,Arowana,Shark */
    };
    static const uint8_t sp_wave_v_q4[31] = {
        112, 108,  84,  96,  94, 104,  92, 110, /* 0..7 */
        100, 124, 114,  88,  52,  64,  94, 116, /* 8..15 */
         86,  98, 110, 102,  96,  96, 122, 102, /* 16..23 */
        108,  96,  58,  98,  96, 128,  72       /* 24..30 */
    };
    static const uint8_t sp_foreshort_pct[31] = {
        24, 24, 22, 22, 22, 24, 24, 26, /* 0..7 */
        22, 26, 24, 20, 14, 16, 22, 25, /* 8..15 */
        20, 22, 24, 22, 22, 20, 22, 22, /* 16..23 */
        24, 22, 14, 22, 20, 26, 13      /* 24..30 */
    };
    int hinge_off = (kind >= 0 && kind < 31) ? (fw * (int)sp_hinge_pct[kind]) / 100 : (fw >> 3);
    int tail_u_px = clamp_i(ax - hinge_off, 10, ax);
    const int32_t tail_thresh_u = do_wave ? tail_u_px << 10 : 0;
    int min_v = 0, max_v = 0;

    int16_t wave_u_lut[96];
    int16_t wave_v_lut[96];
    if (do_wave) {
        int ph10 = (int)((p->phase & 255u) * 4u);
        int side_fade = clamp_i(((side_cos - 5500) * 256) / (16384 - 5500), 0, 256);
        int v_amp_q10 = ((kind >= 0 && kind < 31 ? (int)sp_wave_v_q4[kind] : 96) << 6); /* q4 -> Q10 */
        int fs_pct = (kind >= 0 && kind < 31) ? (int)sp_foreshort_pct[kind] : 22;
        if (kind == AQ3D_PUFFER_ID && p->swell > 80) {
            int damp = clamp_i(256 - (p->swell - 80) / 3, 140, 256);
            v_amp_q10 = (v_amp_q10 * damp) >> 8;
        }
        int wag_mul = clamp_i(256 + p->tail_boost, 160, 480);
        v_amp_q10 = (v_amp_q10 * side_fade) >> 8;
        v_amp_q10 = (v_amp_q10 * wag_mul) >> 8;
        int u_amp_q10 = (((tail_u_px * fs_pct) / 100) << 10);
        u_amp_q10 = (u_amp_q10 * side_fade) >> 8;
        u_amp_q10 = (u_amp_q10 * wag_mul) >> 8;

        /* Negative U never samples a texel, so rear cannot exceed tail_u_px. */
        for (int r = 0; r < 96 && r <= tail_u_px; ++r) {
            int rn = (r * 256) / tail_u_px;
            /* Smooth C1-ish envelope: zero at torso hinge, full expressive flex across tail blade */
            int env = (rn * (rn + 80)) / 336;
            if (env > 256) env = 256;
            /* Traveling caudal wave: phase lags backward toward tail tip */
            int s_v = sin_q14(ph10 - ((rn * 5) >> 2));
            int wv = (int)(((int64_t)s_v * env * v_amp_q10) >> 22);
            wave_v_lut[r] = (int16_t)clamp_i(wv, -12288, 12288);

            /* 3D lateral-wag foreshortening: tail shortens when angled out of side plane,
             * slightly stronger when swinging away from viewer for depth cue */
            int s_u = sin_q14(ph10 - ((rn * 3) >> 2));
            int bend_sq = (s_u * s_u) >> 14;         /* 0..16384 (2x per cycle) */
            int far_bias = (16384 - s_u) >> 1;       /* 0..16384 (deeper on far swing) */
            int shrink = (bend_sq * 3 + far_bias) >> 2;
            int wu = (int)(((int64_t)shrink * env * u_amp_q10) >> 22);
            int max_wu = (r * 380); /* Strictly < 0.37*r so mapping stays monotonic */
            if (wu > max_wu) wu = max_wu;
            wave_u_lut[r] = (int16_t)wu;
            if (wave_v_lut[r] < min_v) min_v = wave_v_lut[r];
            if (wave_v_lut[r] > max_v) max_v = wave_v_lut[r];
        }
    }

    /* 32-bit Q10 affine scanline steppers */
    int32_t lx_dx = (cr * inv_sx_q10) >> 14;
    int32_t lx_dy = (-sr * inv_sx_q10) >> 14;
    int32_t ly_dx = (sr * inv_sy_q10) >> 14;
    int32_t ly_dy = (cr * inv_sy_q10) >> 14;

    int32_t du_dx = mirror ? -lx_dx : lx_dx;
    int32_t du_dy = mirror ? -lx_dy : lx_dy;
    int32_t dv_dx = ly_dx;
    int32_t dv_dy = ly_dy;

    int dx0 = bx0 - p->x;
    int dy0 = by0 - p->y;
    int32_t su_row = (ax << 10) + dx0 * du_dx + dy0 * du_dy;
    int32_t sv_row = (ay << 10) + dx0 * dv_dx + dy0 * dv_dy;

    atlas_rows_t rows = {
        .frame = frame, .palette = active_pal, .pix = sp_block + fr->rel_off,
        .wave_u = wave_u_lut, .wave_v = wave_v_lut,
        .fb_w = fb_w, .fw = fw, .fh = fh, .bx0 = bx0, .bx1 = bx1, .by0 = by0, .by1 = by1,
        .su = su_row, .sv = sv_row, .du_dx = du_dx, .dv_dx = dv_dx, .du_dy = du_dy, .dv_dy = dv_dy,
        .min_v = min_v, .max_v = max_v, .tail = tail_thresh_u
    };
    /* A small fish costs less to draw locally than to wake another task. */
    if ((bx1 - bx0 + 1) * (by1 - by0 + 1) >= 3200)
        aquarium_3d_run_rows(raster_atlas_rows, &rows);
    else
        raster_atlas_rows(&rows, 0, 1);
    aquarium_3d_bounds_t a = rows.bounds[0], b = rows.bounds[1];
    if (!a.drawn) return b;
    if (!b.drawn) return a;
    if (b.x0 < a.x0) a.x0 = b.x0;
    if (b.x1 > a.x1) a.x1 = b.x1;
    if (b.y0 < a.y0) a.y0 = b.y0;
    if (b.y1 > a.y1) a.y1 = b.y1;
    return a;
}

static inline void edge_step_params(int32_t *z0, int32_t *u0, int32_t *v0, int32_t *l0,
                                    int32_t dz, int32_t du, int32_t dv, int32_t dl)
{
    *z0 += dz; *u0 += du; *v0 += dv; *l0 += dl;
}

/* Signed depth and decreasing attributes must not be left-shifted. */
static inline int32_t edge_lerp(int32_t a, int32_t b, int pos, int span, int scale)
{
    return (int32_t)((int64_t)a * scale + ((int64_t)b - a) * scale * pos / span);
}

static void rasterize_tri(uint16_t *frame, int fb_w, int bx0, int by0, int bw, int bh,
                          const aq3d_xform_t *a, const aq3d_xform_t *b, const aq3d_xform_t *c,
                          const uint16_t *tex, bool is_fin, uint16_t fog_color, int fog_alpha)
{
    if (a->sy > b->sy) { const aq3d_xform_t *tmp = a; a = b; b = tmp; }
    if (b->sy > c->sy) { const aq3d_xform_t *tmp = b; b = c; c = tmp; }
    if (a->sy > b->sy) { const aq3d_xform_t *tmp = a; a = b; b = tmp; }

    int total_h = c->sy - a->sy;
    if (total_h <= 0) return;

    int y_start = clamp_i(a->sy, by0, by0 + bh - 1);
    int y_end = clamp_i(c->sy, by0, by0 + bh - 1);
    if (y_start > y_end) return;

    for (int py = y_start; py <= y_end; ++py) {
        bool second_half = py > b->sy || b->sy == a->sy;
        int seg_h = second_half ? (c->sy - b->sy) : (b->sy - a->sy);
        if (seg_h <= 0) continue;

        /* Long edge A -> C */
        int num_ac = py - a->sy;
        int32_t x_ac = a->sx + ((c->sx - a->sx) * num_ac) / total_h;
        int32_t z_ac = edge_lerp(a->sz, c->sz, num_ac, total_h, 256);
        int32_t u_ac = edge_lerp(a->u, c->u, num_ac, total_h, 4096);
        int32_t v_ac = edge_lerp(a->v, c->v, num_ac, total_h, 4096);
        int32_t l_ac = edge_lerp(a->light, c->light, num_ac, total_h, 4096);

        /* Short edge A -> B or B -> C */
        const aq3d_xform_t *p0 = second_half ? b : a;
        const aq3d_xform_t *p1 = second_half ? c : b;
        int num_s = py - p0->sy;
        int32_t x_s = p0->sx + ((p1->sx - p0->sx) * num_s) / seg_h;
        int32_t z_s = edge_lerp(p0->sz, p1->sz, num_s, seg_h, 256);
        int32_t u_s = edge_lerp(p0->u, p1->u, num_s, seg_h, 4096);
        int32_t v_s = edge_lerp(p0->v, p1->v, num_s, seg_h, 4096);
        int32_t l_s = edge_lerp(p0->light, p1->light, num_s, seg_h, 4096);

        if (x_ac > x_s) {
            int32_t tmp;
            tmp = x_ac; x_ac = x_s; x_s = tmp;
            tmp = z_ac; z_ac = z_s; z_s = tmp;
            tmp = u_ac; u_ac = u_s; u_s = tmp;
            tmp = v_ac; v_ac = v_s; v_s = tmp;
            tmp = l_ac; l_ac = l_s; l_s = tmp;
        }

        int span = x_s - x_ac;
        int x_left = clamp_i(x_ac, bx0, bx0 + bw - 1);
        int x_right = clamp_i(x_s, bx0, bx0 + bw - 1);
        if (x_left > x_right) continue;

        int32_t dz = 0, du = 0, dv = 0, dl = 0;
        if (span > 0) {
            dz = (z_s - z_ac) / span;
            du = (u_s - u_ac) / span;
            dv = (v_s - v_ac) / span;
            dl = (l_s - l_ac) / span;
        }
        int skip = x_left - x_ac;
        int32_t cz = z_ac + dz * skip;
        int32_t cu = u_ac + du * skip;
        int32_t cv = v_ac + dv * skip;
        int32_t cl = l_ac + dl * skip;

        uint16_t *zrow = aq3d_zbuf + (py - by0) * bw + (x_left - bx0);
        uint16_t *frow = frame + py * fb_w + x_left;
        int count = x_right - x_left + 1;

        for (int i = 0; i < count; ++i) {
            uint16_t pz = (uint16_t)(cz >> 8);
            if (pz < zrow[i]) {
                zrow[i] = pz;
                unsigned tu = (unsigned)(cu >> 12) & (AQ3D_TEX_W - 1u);
                unsigned tv = (unsigned)(cv >> 12) & (AQ3D_TEX_H - 1u);
                int lit = clamp_i(cl >> 12, 20, 96);
                uint16_t col = shade_rgb565(tex[tv * AQ3D_TEX_W + tu], lit);
                if (fog_alpha > 0) col = blend_rgb565(col, fog_color, fog_alpha);
                frow[i] = is_fin ? blend_rgb565(frow[i], col, 25) : col;
            }
            edge_step_params(&cz, &cu, &cv, &cl, dz, du, dv, dl);
        }
    }
}

aquarium_3d_bounds_t aquarium_3d_draw_shark(uint16_t *frame, int fb_w, int fb_h,
                                            int x, int y, int z, int yaw, int pitch,
                                            int width_px, unsigned phase, int theme)
{
    aquarium_3d_bounds_t none = { 0, 0, 0, 0, false };
    if (!aq3d_initialized || !frame || !aq25_has_shark_flag || width_px <= 16) return none;
    aquarium_3d_params_t p = {
        .x = x, .y = y, .z = z,
        .yaw = yaw, .pitch = pitch, .roll = 0,
        .scale = width_px,
        .kind = AQUARIUM_3D_SHARK_SLOT,
        .phase = phase,
        .wag_amp = 0, .wave_mode = 0, .swell = 0, .energy = 0,
        .theme = theme, .stretch_x = 0, .stretch_y = 0, .tail_boost = 0, .cave_shade = 0
    };
    return draw_fish_atlas25d(frame, fb_w, fb_h, &p, AQUARIUM_3D_SHARK_SLOT);
}

aquarium_3d_bounds_t aquarium_3d_draw_fish(uint16_t *frame, int fb_w, int fb_h,
                                           const aquarium_3d_params_t *p)
{
    aquarium_3d_bounds_t none = { 0, 0, 0, 0, false };
    if (!aq3d_initialized || !frame || !p || p->scale <= 4) return none;
    int kind = (p->kind >= 0 && p->kind < AQ3D_SPECIES_SLOTS && p->kind != AQ3D_RETIRED_EEL) ? p->kind : 0;
    if (aquarium_3d_has_species(kind)) {
        return draw_fish_atlas25d(frame, fb_w, fb_h, p, kind);
    }
    if (!aq3d_meshes || !aq3d_textures || !aq3d_zbuf || !aq3d_xform) return none;
    const aq3d_mesh_t *m = &aq3d_meshes[aq3d_styles[kind].shape];
    const uint16_t *tex = aq3d_textures + (size_t)kind * AQ3D_TEX_W * AQ3D_TEX_H;

    /* 3D rotation matrix: Roll (around X) -> Pitch (around Z) -> Yaw (around Y) */
    int sy = sin_q14(p->yaw), cy = cos_q14(p->yaw);
    int sp = sin_q14(p->pitch), cp = cos_q14(p->pitch);
    int sr = sin_q14(p->roll), cr = cos_q14(p->roll);

    /* Combined matrix M = Ry(yaw) * Rz(pitch) * Rx(roll) in Q14. */
    int m00 = (cy * cp) >> 14;
    int m01 = ((((cy * -sp) >> 14) * cr) >> 14) + ((-sy * sr) >> 14);
    int m02 = ((((cy * -sp) >> 14) * -sr) >> 14) + ((-sy * cr) >> 14);

    int m10 = sp;
    int m11 = (cp * cr) >> 14;
    int m12 = (cp * -sr) >> 14;

    int m20 = (sy * cp) >> 14;
    int m21 = ((((sy * -sp) >> 14) * cr) >> 14) + ((cy * sr) >> 14);
    int m22 = ((((sy * -sp) >> 14) * -sr) >> 14) + ((cy * cr) >> 14);

    int pec_ang = (sin_q14((int)((p->phase & 255u) * 4u)) * 78) >> 14;
    int sp_pec = sin_q14(pec_ang), cp_pec = cos_q14(pec_ang);
    int wag_q10 = clamp_i(p->wag_amp * 28, -320, 320);
    int puff_x_q10 = (kind == AQ3D_PUFFER_ID && p->swell > 0) ? 1024 + (p->swell * 430) / 420 : 1024;
    int puff_q10 = (kind == AQ3D_PUFFER_ID && p->swell > 0) ? 1024 + (p->swell * 900) / 420 : 1024;
    int spine_ext = (kind == AQ3D_PUFFER_ID && p->swell > 60) ? (p->swell - 60) * 190 / 360 : 0;

    int min_x = fb_w, max_x = -1, min_y = fb_h, max_y = -1;
    for (int i = 0; i < m->vtx_count; ++i) {
        const aq3d_vtx_t *v = &m->v[i];
        int mx = v->x, my = v->y, mz = v->z;
        int nx = v->nx, ny = v->ny, nz = v->nz;

        /* Puffer radial inflation & spines */
        if (puff_q10 > 1024) {
            mx = (mx * puff_x_q10) >> 10;
            my = (my * puff_q10) >> 10;
            mz = (mz * puff_q10) >> 10;
            if (v->part == AQ3D_PART_SPINE && spine_ext > 0) {
                mx += (nx * spine_ext) >> 12;
                my += (ny * spine_ext) >> 12;
                mz += (nz * spine_ext) >> 12;
            }
        }

        /* Pectoral rowing animation around shoulder pivot */
        if (v->part == AQ3D_PART_PEC_L || v->part == AQ3D_PART_PEC_R) {
            int dx = mx - m->pec_piv_x;
            int dz = mz - (v->part == AQ3D_PART_PEC_R ? m->pec_piv_z : -m->pec_piv_z);
            int sa = v->part == AQ3D_PART_PEC_R ? sp_pec : -sp_pec;
            int rx = (dx * cp_pec - dz * sa) >> 14;
            int rz = (dx * sa + dz * cp_pec) >> 14;
            mx = m->pec_piv_x + rx;
            mz = (v->part == AQ3D_PART_PEC_R ? m->pec_piv_z : -m->pec_piv_z) + rz;
        }

        /* Spine & wing swim deformation in model space */
        if (p->wave_mode == 2) { /* Wing wave (ray / sole) */
            int wing = abs(mz) - 120;
            if (wing > 0) {
                int ph = (int)((p->phase & 255u) * 4u) - (wing >> 2);
                my += (sin_q14(ph) * p->wag_amp * wing) >> 18;
            }
        } else if (p->wave_mode != 3 && mx < 450) {
            int rear = 450 - mx; /* 0..1470 */
            int bend;
            if (p->wave_mode == 1) { /* Serpentine */
                int ph = (int)((p->phase & 255u) * 4u) - ((rear * 3) >> 2);
                bend = (sin_q14(ph) * p->wag_amp * rear) >> 17;
            } else { /* Tail sweep */
                int sq = (rear * rear) >> 10;
                bend = (wag_q10 * sq) >> 10;
            }
            mz += bend;
        }

        /* Scale model coords to world pixel units */
        int wx = (mx * p->scale) >> 10;
        int wy = (my * p->scale) >> 10;
        int wz = (mz * p->scale) >> 10;

        int vx = (wx * m00 + wy * m01 + wz * m02) >> 14;
        int vy = (wx * m10 + wy * m11 + wz * m12) >> 14;
        int vz = (wx * m20 + wy * m21 + wz * m22) >> 14;

        int dist = AQ3D_CAM_DIST + p->z - vz;
        if (dist < 80) dist = 80;
        int sx = p->x + (vx * AQ3D_FOCAL) / dist;
        int sy_px = p->y - (vy * AQ3D_FOCAL) / dist;

        /* Rotate normal for top-front sunlight Gouraud lighting */
        int rnx = (nx * m00 + ny * m01 + nz * m02) >> 14;
        int rny = (nx * m10 + ny * m11 + nz * m12) >> 14;
        int rnz = (nx * m20 + ny * m21 + nz * m22) >> 14;
        /* Light vector in camera space (+vx right, +vy up, +vz toward viewer): (0.20, +0.84, +0.50) */
        int dot = (rnx * 820 + rny * 3440 + rnz * 2048) >> 12; /* -4096..+4096 */
        int lit = 42 + (dot > 0 ? (dot * 44) >> 12 : (dot * 16) >> 12);
        if (p->theme == 2) lit = (lit * 56) >> 6;
        else if (p->theme == 1) lit += 3;
        if (p->energy > 0) lit += p->energy / 28;

        aq3d_xform[i] = (aq3d_xform_t){
            .sx = sx,
            .sy = sy_px,
            .sz = clamp_i(dist * 32, 1, 65534),
            .light = clamp_i(lit, 20, 96),
            .u = v->u,
            .v = v->v
        };
        if (sx < min_x) min_x = sx;
        if (sx > max_x) max_x = sx;
        if (sy_px < min_y) min_y = sy_px;
        if (sy_px > max_y) max_y = sy_px;
    }

    int bx0 = clamp_i(min_x, 0, fb_w - 1);
    int bx1 = clamp_i(max_x, 0, fb_w - 1);
    int by0 = clamp_i(min_y, 0, fb_h - 1);
    int by1 = clamp_i(max_y, 0, fb_h - 1);
    if (bx0 > bx1 || by0 > by1) return none;

    if (bx1 - bx0 + 1 > AQ3D_ZBUF_W) {
        int mid = (bx0 + bx1) / 2;
        bx0 = clamp_i(mid - AQ3D_ZBUF_W / 2, 0, fb_w - AQ3D_ZBUF_W);
        bx1 = bx0 + AQ3D_ZBUF_W - 1;
    }
    if (by1 - by0 + 1 > AQ3D_ZBUF_H) {
        int mid = (by0 + by1) / 2;
        by0 = clamp_i(mid - AQ3D_ZBUF_H / 2, 0, fb_h - AQ3D_ZBUF_H);
        by1 = by0 + AQ3D_ZBUF_H - 1;
    }

    int bw = bx1 - bx0 + 1;
    int bh = by1 - by0 + 1;
    memset(aq3d_zbuf, 0xFF, (size_t)bw * (size_t)bh * sizeof(uint16_t));

    static const uint32_t theme_water[3] = { 0x0b5e80, 0x385376, 0x0c2a4c };
    uint16_t fog_color = rgb565_from_u32(theme_water[clamp_i(p->theme, 0, 2)]);
    int fog_alpha = p->z > 16 ? clamp_i((p->z - 16) / 9, 0, 12) : 0;

    for (int ti = 0; ti < m->tri_count; ++ti) {
        const aq3d_tri_t *tr = &m->t[ti];
        if ((tr->flags & AQ3D_TRI_SPINE) && spine_ext <= 0) continue;
        const aq3d_xform_t *v0 = &aq3d_xform[tr->i0];
        const aq3d_xform_t *v1 = &aq3d_xform[tr->i1];
        const aq3d_xform_t *v2 = &aq3d_xform[tr->i2];
        int32_t cross = (v1->sx - v0->sx) * (v2->sy - v0->sy) - (v1->sy - v0->sy) * (v2->sx - v0->sx);
        if (!(tr->flags & AQ3D_TRI_DOUBLE) && cross >= 0) continue;
        if (cross == 0) continue;
        rasterize_tri(frame, fb_w, bx0, by0, bw, bh, v0, v1, v2, tex,
                      (tr->flags & AQ3D_TRI_FIN) != 0, fog_color, fog_alpha);
    }

    return (aquarium_3d_bounds_t){ bx0, by0, bx1, by1, true };
}
