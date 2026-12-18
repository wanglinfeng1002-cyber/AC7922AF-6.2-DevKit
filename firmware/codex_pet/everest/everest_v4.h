/* V6 日照金山：小红书级「开放式无底深凹画框 + 顶部暖光射灯 + 云海破框出屏」裸眼 3D 景深引擎。
 * 三面缎面金属凹框（顶/左/右，底部 100% 开放）+ 4px 光学虚化内口 + 破框前景云投射阴影到侧壁
 * + 亚像素双线性主峰与云山 Z 穿插。全热路径零整数除法，适配 WL83 双核 + DMA2D 直出。 */
#include "assets/everest_v5.inc"

enum {
    V5_BACK_W = 1504, V5_BACK_H = 580,
    V5_PEAK_W = 544,  V5_PEAK_H = 416, V5_PEAK_N = V5_PEAK_W * V5_PEAK_H,
    V5_MIST_W = 1120, V5_MIST_H = 336, V5_MIST_N = V5_MIST_W * V5_MIST_H,
    V5_NEAR_W = 640,  V5_NEAR_H = 160, V5_NEAR_N = V5_NEAR_W * V5_NEAR_H,
    V5_DMA_ROWS = 220, /* 倾斜时顶部 220 行高空/远脊由 DMA2D 并发搬运 */
    V5_BEZEL = 5,      /* 顶/左/右 5px 精致外沿金属玻璃框（底部完全开放） */
};

static uint16_t *v4_unpack(const unsigned char *data, int size, int n)
{
    uint16_t *p = (uint16_t *)malloc((size_t)n);
    if (p && stbi_zlib_decode_buffer((char *)p, n, (const char *)data, size) != n) {
        free(p);
        return NULL;
    }
    return p;
}

static void v4_add_strip(everest_state_t *st, const uint16_t *rgb, const uint8_t *a,
                         int x, int len, uint8_t min_a)
{
    for (int u = 0; u < len; ) {
        if (a[u] < min_a) { ++u; continue; }
        int start = u;
        bool solid = a[u] >= 252;
        while (u < len && a[u] >= min_a && (a[u] >= 252) == solid) ++u;
        if (st->spans) {
            v4_span_t *r = &st->spans[st->nspan];
            r->x = (uint16_t)(x + start);
            r->end = (uint16_t)(x + u);
            if (solid) {
                r->solid = rgb + start;
                r->alpha = NULL;
            } else {
                r->alpha = a + start;
                r->tint = st->tints + st->ntint;
                for (int k = start; k < u; ++k) {
                    uint32_t p = rgb[k];
                    uint32_t t = (a[k] + 4u) >> 3;
                    st->tints[st->ntint + k - start] =
                        ((p | (p << 16)) & 0x07e0f81fu) * t + 0x02008010u;
                }
            }
        }
        ++st->nspan;
        if (!solid) st->ntint += u - start;
    }
}

static void v4_build_spans(everest_state_t *st)
{
    st->ntint = st->nspan = 0;
    const uint8_t *ma = (const uint8_t *)(st->mist + V5_MIST_N);
    for (int y = 0; y < V5_MIST_H; ++y) {
        st->rows[y] = st->nspan;
        v4_add_strip(st, st->mist + y * V5_MIST_W, ma + y * V5_MIST_W, 0, V5_MIST_W, 4);
    }
    const uint8_t *na = (const uint8_t *)(st->near_buf + V5_NEAR_N);
    for (int y = 0; y < V5_NEAR_H; ++y) {
        st->rows[V5_MIST_H + y] = st->nspan;
        v4_add_strip(st, st->near_buf + y * V5_NEAR_W, na + y * V5_NEAR_W, 0, V5_NEAR_W, 10);
    }
    st->rows[V5_MIST_H + V5_NEAR_H] = st->nspan;
}

#ifdef CONFIG_EVEREST
static v4_span_t v4_span_cache[2560] __attribute__((section(".sram"), aligned(32)));
static bool v4_span_used;
#endif

static v4_span_t *v4_alloc_spans(int count)
{
#ifdef CONFIG_EVEREST
    if (!v4_span_used && (unsigned)count <= sizeof(v4_span_cache) / sizeof(v4_span_cache[0])) {
        v4_span_used = true;
        return v4_span_cache;
    }
#endif
    return (v4_span_t *)malloc((size_t)count * sizeof(v4_span_t));
}

static void v4_free_spans(v4_span_t *spans)
{
#ifdef CONFIG_EVEREST
    if (spans == v4_span_cache) {
        v4_span_used = false;
        return;
    }
#endif
    free(spans);
}

/* 预计算缎面画廊凹框光学查找表（丝滑纵深渐变、柔光内棱、四周软内投影，零热路径浮点/除法） */
static uint8_t s_v5_conc_lut[65];       /* 0..64 -> 0..255 缎面凹陷光照衰减 */
static uint8_t s_v5_rim_lut[65];        /* 0..64 -> 0..255 柔和内口漫反射光晕（非硬 1px 线） */
static uint8_t s_v5_cast_lut[36];       /* 0..35 -> 0..120 凹框内侧柔和投射阴影 */
static uint8_t s_v5_floor_k[EVEREST_H]; /* 每行云海透视视差系数 245 -> 120 */
static uint8_t s_v5_warm_y[EVEREST_H];  /* 侧壁下段暖粉云海漫反射权重 0..255 */
static uint8_t s_v5_bot_fade[EVEREST_H];/* 侧壁最底部平滑融入厚云（y=325..438），防底角竖影 */
static bool    s_v5_luts_ready;

static void v5_init_luts(void)
{
    if (s_v5_luts_ready) return;
    for (int i = 0; i <= 64; ++i) {
        float t = (float)i / 64.0f;
        /* WL83 FPU 开启除零陷阱：严禁对 0.0f 调用 powf() */
        float c_fall = (i == 0) ? 1.0f : (1.0f - 0.60f * powf(t, 0.74f));
        float f_t = clamp_f(t / 0.13f, 0.0f, 1.0f);
        float front_ch = 0.75f + 0.25f * (f_t * f_t * (3.0f - 2.0f * f_t));
        s_v5_conc_lut[i] = (uint8_t)clamp_i((int)(c_fall * front_ch * 255.0f + 0.5f), 0, 255);

        float dr = (t - 0.88f) / 0.12f;
        float rim = expf(-dr * dr) * 0.45f;
        s_v5_rim_lut[i] = (uint8_t)clamp_i((int)(rim * 255.0f + 0.5f), 0, 255);
    }
    for (int d = 0; d < 36; ++d) {
        float sh = expf(-(float)d / 20.0f) * 0.46f;
        s_v5_cast_lut[d] = (uint8_t)clamp_i((int)(sh * 255.0f + 0.5f), 0, 122);
    }
    for (int y = 0; y < EVEREST_H; ++y) {
        float tf = clamp_f(((float)y - (float)V5_DMA_ROWS) / (float)(EVEREST_H - 1 - V5_DMA_ROWS), 0.0f, 1.0f);
        tf = tf * tf * (3.0f - 2.0f * tf);
        s_v5_floor_k[y] = (uint8_t)(245.0f * (1.0f - tf) + 120.0f * tf + 0.5f);

        float wt = clamp_f(((float)y - 185.0f) / 160.0f, 0.0f, 1.0f);
        wt = wt * wt * (3.0f - 2.0f * wt);
        s_v5_warm_y[y] = (uint8_t)(wt * 255.0f + 0.5f);

        float bf = clamp_f((438.0f - (float)y) / 113.0f, 0.0f, 1.0f);
        bf = bf * bf * (3.0f - 2.0f * bf);
        s_v5_bot_fade[y] = (uint8_t)(bf * 255.0f + 0.5f);
    }
    s_v5_luts_ready = true;
}

static bool v4_load(everest_state_t *st)
{
    v5_init_luts();
    st->back     = v4_unpack(v5_back_z, (int)sizeof(v5_back_z), 2 * V5_BACK_W * V5_BACK_H);
    st->peak_pk  = (uint32_t *)malloc(4u * V5_PEAK_N);
    st->depth    = (uint8_t *)malloc(V5_PEAK_N);
    st->mist     = v4_unpack(v5_mist_z, (int)sizeof(v5_mist_z), 3 * V5_MIST_N);
    st->near_buf = v4_unpack(v5_near_z, (int)sizeof(v5_near_z), 3 * V5_NEAR_N);
    if (!st->back || !st->peak_pk || !st->depth || !st->mist || !st->near_buf)
        return false;

    uint16_t *raw = v4_unpack(v5_peak_z, (int)sizeof(v5_peak_z), 4 * V5_PEAK_N);
    if (!raw) return false;
    const uint8_t *pa = (const uint8_t *)(raw + V5_PEAK_N);
    const uint8_t *pd = pa + V5_PEAK_N;
    memcpy(st->depth, pd, V5_PEAK_N);
    st->max_depth = 0;
    for (int y = 0; y < V5_PEAK_H; ++y) {
        int lo = V5_PEAK_W, hi = 0;
        int base = y * V5_PEAK_W;
        for (int x = 0; x < V5_PEAK_W; ++x) {
            int i = base + x;
            uint8_t a = pa[i], d = pd[i];
            st->peak_pk[i] = (uint32_t)raw[i] | ((uint32_t)a << 16) | ((uint32_t)d << 24);
            if (a >= 4) {
                if (x < lo) lo = x;
                hi = x + 1;
            }
            if (d > st->max_depth) st->max_depth = d;
        }
        st->peak_bounds[y].lo = (uint16_t)lo;
        st->peak_bounds[y].hi = (uint16_t)hi;
    }
    free(raw);

    /* 主峰深度重映射：72..220，严格深于凹框内口（116）且峰体立体雕塑感显著 */
    for (int d = 0; d < 256; ++d) {
        float t = clamp_f(((float)d - 11.0f) / 155.0f, 0.0f, 1.0f);
        st->k_val[d] = (uint8_t)(72.0f + 148.0f * t + 0.5f);
    }

#ifdef CONFIG_EVEREST
    extern void ev_prepare_back(uint16_t *, unsigned);
    ev_prepare_back(st->back, 2 * V5_BACK_W * V5_BACK_H);
#endif
    v4_build_spans(st);
    st->spans    = v4_alloc_spans(st->nspan);
    st->tints    = (uint32_t *)malloc((size_t)st->ntint * sizeof(uint32_t));
    st->span_inv = (uint8_t *)malloc((size_t)st->ntint);
    if (!st->spans || !st->tints || !st->span_inv) return false;
    v4_build_spans(st);

    int pos = 0;
    for (int i = 0; i < st->nspan; ++i) {
        v4_span_t *r = &st->spans[i];
        if (r->alpha) {
            int len = r->end - r->x;
            uint8_t *dst_inv = st->span_inv + pos;
            for (int k = 0; k < len; ++k) dst_inv[k] = (uint8_t)(32u - ((r->alpha[k] + 4u) >> 3));
            r->alpha = dst_inv;
            pos += len;
        }
    }
    return true;
}

static inline __attribute__((always_inline)) uint16_t v5_mix5(uint16_t dst, uint16_t src, uint32_t t5)
{
    if (t5 == 0) return dst;
    if (t5 >= 32u) return src;
    const uint32_t mask = 0x07e0f81fu;
    uint32_t u = (dst | ((uint32_t)dst << 16)) & mask;
    uint32_t v = (src | ((uint32_t)src << 16)) & mask;
    uint32_t c = ((u * (32u - t5) + v * t5 + 0x02008010u) >> 5) & mask;
    return (uint16_t)(c | (c >> 16));
}

static inline __attribute__((always_inline)) uint16_t v5_mix8(uint16_t dst, uint16_t src, uint32_t alpha)
{
    return v5_mix5(dst, src, (alpha + 4u) >> 3);
}

static inline __attribute__((always_inline)) uint16_t v5_scale565(uint16_t px, uint32_t scale5)
{
    const uint32_t mask = 0x07e0f81fu;
    uint32_t u = (px | ((uint32_t)px << 16)) & mask;
    uint32_t c = ((u * scale5 + 0x02008010u) >> 5) & mask;
    return (uint16_t)(c | (c >> 16));
}

static inline __attribute__((always_inline)) uint16_t v5_add_rgb565(uint16_t dst, int ar, int ag, int ab)
{
    int r = ((dst >> 8) & 0xF8) + ar;
    int g = ((dst >> 3) & 0xFC) + ag;
    int b = ((dst << 3) & 0xF8) + ab;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline __attribute__((always_inline)) uint16_t v5_bilerp565(
    uint16_t p00, uint16_t p10, uint16_t p01, uint16_t p11, uint32_t fx, uint32_t fy)
{
    const uint32_t mask = 0x07e0f81fu;
    uint32_t ifx = 16u - fx, ify = 16u - fy;
    uint32_t t0 = (((((p00 | ((uint32_t)p00 << 16)) & mask) * ifx +
                     ((p10 | ((uint32_t)p10 << 16)) & mask) * fx + 0x01004008u) >> 4) & mask);
    uint32_t t1 = (((((p01 | ((uint32_t)p01 << 16)) & mask) * ifx +
                     ((p11 | ((uint32_t)p11 << 16)) & mask) * fx + 0x01004008u) >> 4) & mask);
    uint32_t c  = ((t0 * ify + t1 * fy + 0x01004008u) >> 4) & mask;
    return (uint16_t)(c | (c >> 16));
}

typedef struct {
    everest_state_t *st;
    uint16_t *fb;
    int gx_q8, gy_q8;
    int bx_sky, by_base;
    int mx, my;
    int near_x, near_y;
    int sh_dx, sh_dy; /* 破框云投射到侧壁的偏移阴影 */
    int dx_init_q8, dy_init_q8;
    int peak_xmin, peak_xmax, peak_ymin, peak_ymax;
    int sheen_q8;
    /* 三面缎面深凹画框几何与光影参数（底部 100% 开放） */
    int in_L, in_R, in_T;
    uint32_t inv_wL_q10, inv_wR_q10, inv_spanT_q10;
    int spot_cx, sheen_cx;
    int left_lit_q8, right_lit_q8, top_lit_q8;
    uint16_t side_cool_L[65], side_cool_R[65]; /* 上段冷蓝天空反光侧壁表 */
    uint16_t side_warm_L[65], side_warm_R[65]; /* 下段暖粉云海反光侧壁表 */
    /* 峰顶屏幕坐标与旗云 */
    int summit_sx, summit_sy;
    int plume_len, plume_phase;
    uint32_t inv_plume_q16;
    int first, end, copy;
} v4_job_t;

static __attribute__((noinline)) void v4_blend_run(uint16_t *restrict d,
    const uint32_t *restrict fg, const uint8_t *restrict inv, int count)
{
    const uint32_t mask = 0x07e0f81fu;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    do {
        uint32_t p = *d;
        uint32_t b = (p | (p << 16)) & mask;
        uint32_t c = ((b * *inv++ + *fg++) >> 5) & mask;
        *d++ = (uint16_t)(c | (c >> 16));
    } while (--count);
}

static __attribute__((noinline)) void v5_blend_run_2x(uint16_t *restrict d,
    const uint32_t *restrict fg, const uint8_t *restrict inv, int pairs)
{
    const uint32_t mask = 0x07e0f81fu;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    do {
        uint32_t f = *fg++;
        uint32_t iv = *inv++;
        uint32_t p0 = d[0], p1 = d[1];
        uint32_t c0 = ((((p0 | (p0 << 16)) & mask) * iv + f) >> 5) & mask;
        uint32_t c1 = ((((p1 | (p1 << 16)) & mask) * iv + f) >> 5) & mask;
        d[0] = (uint16_t)(c0 | (c0 >> 16));
        d[1] = (uint16_t)(c1 | (c1 >> 16));
        d += 2;
    } while (--pairs);
}

static void v5_peak_row(const v4_job_t *j, uint16_t *dst, uint8_t *pz_row, int y,
                        int *p_x0, int *p_x1)
{
    *p_x0 = EVEREST_W;
    *p_x1 = 0;
    const everest_state_t *st = j->st;
    int row = y - 56;
    int y0 = row - j->peak_ymax;
    int y1 = row - j->peak_ymin;
    if (y1 < 0 || y0 >= V5_PEAK_H) return;
    if (y0 < 0) y0 = 0;
    if (y1 >= V5_PEAK_H) y1 = V5_PEAK_H - 1;

    int lo = V5_PEAK_W, hi = 0;
    for (int v = y0; v <= y1; ++v) {
        if (st->peak_bounds[v].lo < lo) lo = st->peak_bounds[v].lo;
        if (st->peak_bounds[v].hi > hi) hi = st->peak_bounds[v].hi;
    }
    if (lo >= hi) return;

    lo = clamp_i(lo + j->peak_xmin - 1, -100, V5_PEAK_W + 100);
    hi = clamp_i(hi + j->peak_xmax + 1, -100, V5_PEAK_W + 100);
    int sx_lo = clamp_i(lo + 360, j->in_L - 2, j->in_R + 3);
    int sx_hi = clamp_i(hi + 360, j->in_L - 2, j->in_R + 3);
    if (sx_lo >= sx_hi) return;
    *p_x0 = sx_lo;
    *p_x1 = sx_hi;
    memset(pz_row + sx_lo, 255, (size_t)(sx_hi - sx_lo));

    const uint32_t *ppk  = st->peak_pk;
    const uint8_t  *pd   = st->depth;
    const int16_t  *kdx  = st->k_dx_q8;
    const int16_t  *kdy  = st->k_dy_q8;
    const uint8_t  *kval = st->k_val;
    int sheen = j->sheen_q8;

    if (j->gx_q8 == 0 && j->gy_q8 == 0) {
        if ((unsigned)row >= V5_PEAK_H) return;
        const uint32_t *pk_r = ppk + row * V5_PEAK_W;
        for (int sx = sx_lo; sx < sx_hi; ++sx) {
            int col = sx - 360;
            if ((unsigned)col >= V5_PEAK_W) continue;
            uint32_t pk = pk_r[col];
            uint32_t a = (pk >> 16) & 255u;
            if (a < 4u) continue;
            uint16_t px = (uint16_t)pk;
            if (sheen > 0) {
                int r5 = (px >> 11) & 31, b5 = px & 31;
                if (r5 > b5 + 6 && r5 > 16) {
                    int w = ((r5 - b5 - 6) * sheen) >> 6;
                    px = v5_add_rgb565(px, w * 4, w * 2, w >> 1);
                }
            }
            dst[sx] = (a >= 252u) ? px : v5_mix8(dst[sx], px, a);
            if (a >= 115u) pz_row[sx] = kval[pk >> 24];
        }
        return;
    }

    int row_q8 = row << 8;
    int dx_init = j->dx_init_q8;
    int dy_init = j->dy_init_q8;
    int v_init = clamp_i((row_q8 - dy_init + 128) >> 8, 0, V5_PEAK_H - 1);
    const uint8_t *pd_init_row = pd + v_init * V5_PEAK_W;

    for (int sx = sx_lo; sx < sx_hi; ++sx) {
        int col = sx - 360;
        int col_q8 = col << 8;
        int ui = clamp_i((col_q8 - dx_init + 128) >> 8, 0, V5_PEAK_W - 1);
        uint8_t d1 = pd_init_row[ui];
        int uq = col_q8 - kdx[d1];
        int vq = row_q8 - kdy[d1];
        ui = clamp_i((uq + 128) >> 8, 0, V5_PEAK_W - 1);
        int vi = clamp_i((vq + 128) >> 8, 0, V5_PEAK_H - 1);
        uint8_t d2 = pd[vi * V5_PEAK_W + ui];
        uq = col_q8 - kdx[d2];
        vq = row_q8 - kdy[d2];

        int v0 = (vq + 128) >> 8;
        if ((unsigned)uq >= (unsigned)((V5_PEAK_W - 1) << 8) || (unsigned)v0 >= V5_PEAK_H) {
            continue;
        }
        int u0 = uq >> 8;
        int idx = v0 * V5_PEAK_W + u0;
        /* 单缓存行打包读取相邻 2 像素（RGB565+Alpha+Depth），5-bit 水平亚像素平滑，3.5x 提速 */
        uint32_t pk0 = ppk[idx];
        uint32_t pk1 = ppk[idx + 1];
        uint32_t a0 = (pk0 >> 16) & 255u;
        uint32_t a1 = (pk1 >> 16) & 255u;
        if ((a0 | a1) < 4u) continue;

        uint32_t fx5 = (uint32_t)((uq >> 3) & 31);
        uint16_t px;
        if (a0 >= 250u && a1 >= 250u) {
            px = v5_mix5((uint16_t)pk0, (uint16_t)pk1, fx5);
            if (sheen > 0) {
                int r5 = (px >> 11) & 31, b5 = px & 31;
                if (r5 > b5 + 6 && r5 > 16) {
                    int w = ((r5 - b5 - 6) * sheen) >> 6;
                    px = v5_add_rgb565(px, w * 4, w * 2, w >> 1);
                }
            }
            dst[sx] = px;
            pz_row[sx] = kval[pk0 >> 24];
            continue;
        }
        uint32_t a = (a0 * (32u - fx5) + a1 * fx5 + 16u) >> 5;
        if (a < 4u) continue;
        uint16_t p0 = (a0 >= 8u) ? (uint16_t)pk0 : (uint16_t)pk1;
        uint16_t p1 = (a1 >= 8u) ? (uint16_t)pk1 : p0;
        px = v5_mix5(p0, p1, fx5);
        dst[sx] = (a >= 252u) ? px : v5_mix8(dst[sx], px, a);
        if (a >= 115u) pz_row[sx] = kval[pk0 >> 24];
    }
}

static void v5_summit_fx_row(const v4_job_t *j, uint16_t *dst, int y)
{
    int dy = y - j->summit_sy;
    if (dy > -92 && dy < 92) {
        int dy2 = (dy * dy * 1982) >> 16;
        int x0 = clamp_i(j->summit_sx - 132, j->in_L, j->in_R - 1) & ~1;
        int x1 = clamp_i(j->summit_sx + 132, j->in_L, j->in_R - 1);
        for (int x = x0; x <= x1; x += 2) {
            int dx = x - j->summit_sx;
            int d2 = ((dx * dx * 963) >> 16) + dy2;
            if (d2 >= 256) continue;
            int t = 256 - d2;
            int w = (t * t) >> 12;
            if (w > 0) {
                int ar = w * 2, ag = (w * 5) >> 2, ab = w >> 1;
                dst[x]     = v5_add_rgb565(dst[x],     ar, ag, ab);
                dst[x + 1] = v5_add_rgb565(dst[x + 1], ar, ag, ab);
            }
        }
    }

    int py = y - (j->summit_sy - 4);
    if (py >= -6 && py <= 24 && j->plume_len > 16) {
        int x0 = clamp_i(j->summit_sx + 2, j->in_L, j->in_R);
        int x1 = clamp_i(j->summit_sx + j->plume_len, j->in_L, j->in_R);
        uint32_t inv_p = j->inv_plume_q16;
        for (int x = x0; x < x1; ++x) {
            int u = x - j->summit_sx;
            int u256 = (int)(((uint32_t)u * inv_p) >> 8);
            int spread = 4 + ((14 * u256) >> 8);
            int wave = ((u * 5 + j->plume_phase) & 31) - 16;
            int cy = ((5 * u256) >> 8) + ((wave * u256) >> 11);
            int d = py - cy;
            if (d < 0) d = -d;
            if (d >= spread) continue;
            int env = ((spread - d) * 64) >> (spread > 11 ? 2 : (spread > 7 ? 1 : 0));
            if (env > 255) env = 255;
            int fade = 256 - u256;
            int a = (env * fade * 34) >> 16;
            if (a > 2) {
                dst[x] = v5_add_rgb565(dst[x], a, (a * 212) >> 8, (a * 170) >> 8);
            }
        }
    }
}

static void v5_mist_row(const v4_job_t *j, uint16_t *dst, const uint8_t *pz_row,
                        int y, int p_x0, int p_x1)
{
    int v = y - j->my;
    if ((unsigned)v >= V5_MIST_H) return;
    const everest_state_t *st = j->st;
    int shift = j->mx;

    int z_cloud = 94;
    if (y > 285) {
        int t = clamp_i(((y - 285) * 423) >> 8, 0, 256);
        z_cloud = 94 - ((18 * t) >> 8);
    }
    int z_thresh = z_cloud + 8;
    int z_lo = z_cloud - 16;
    bool check_z = (y >= 290 && p_x0 < p_x1);
    const uint16_t *m_rgb = st->mist + v * V5_MIST_W;
    const uint8_t  *m_a   = (const uint8_t *)(st->mist + V5_MIST_N) + v * V5_MIST_W;

    for (int i = st->rows[v]; i < st->rows[v + 1]; ++i) {
        const v4_span_t *r = st->spans + i;
        int x = (int)r->x + shift;
        int skip = x < 0 ? -x : 0;
        int end = (int)r->end + shift;
        if (end > EVEREST_W) end = EVEREST_W;
        int sx0 = x + skip;
        int len = end - sx0;
        if (len <= 0) continue;

        if (!check_z || end <= p_x0 || sx0 >= p_x1) {
            uint16_t *restrict d = dst + sx0;
            if (!r->alpha) memcpy(d, r->solid + skip, (size_t)len * 2u);
            else v4_blend_run(d, r->tint + skip, r->alpha + skip, len);
            continue;
        }

        int ov0 = sx0 < p_x0 ? p_x0 : sx0;
        int ov1 = end > p_x1 ? p_x1 : end;
        if (ov0 > sx0) {
            int n = ov0 - sx0;
            if (!r->alpha) memcpy(dst + sx0, r->solid + skip, (size_t)n * 2u);
            else v4_blend_run(dst + sx0, r->tint + skip, r->alpha + skip, n);
        }
        int mid_skip = skip + (ov0 - sx0);
        int mid_len = ov1 - ov0;
        int u_base = ov0 - shift;
        const uint32_t mask = 0x07e0f81fu;
        for (int k = 0; k < mid_len; ++k) {
            int sx = ov0 + k;
            int pz = pz_row[sx];
            if (pz >= z_thresh) {
                if (!r->alpha) {
                    dst[sx] = r->solid[mid_skip + k];
                } else {
                    uint32_t p = dst[sx];
                    uint32_t b = (p | (p << 16)) & mask;
                    uint32_t c = ((b * r->alpha[mid_skip + k] + r->tint[mid_skip + k]) >> 5) & mask;
                    dst[sx] = (uint16_t)(c | (c >> 16));
                }
            } else {
                uint32_t a = m_a[u_base + k];
                if (a < 4u) continue;
                int diff = pz - z_lo;
                int z_vis = clamp_i(diff * 11, 0, 256);
                a = (a * (uint32_t)(90 + ((166 * z_vis) >> 8))) >> 8;
                dst[sx] = (a >= 252u) ? m_rgb[u_base + k] : v5_mix8(dst[sx], m_rgb[u_base + k], a);
            }
        }
        if (end > ov1) {
            int tail_skip = skip + (ov1 - sx0);
            int n = end - ov1;
            if (!r->alpha) memcpy(dst + ov1, r->solid + tail_skip, (size_t)n * 2u);
            else v4_blend_run(dst + ov1, r->tint + tail_skip, r->alpha + tail_skip, n);
        }
    }
}

/* 三面缎面画廊深凹框（顶/左/右，底部 100% 开放）：
 * - 顶部暖白画廊射灯光斑 + 柔滑纵深阴影 + 4px 光学虚化内口（无生硬 UI 细线）
 * - 左右缎面随视角受光分化 + 天空冷蓝/云海暖粉真实环境反光 + 顶部斜角柔和角影
 * - 内侧投射柔和深邃 AO 阴影到深蓝天空与云海上 */
static void v5_frame_row(const v4_job_t *j, uint16_t *dst, int y)
{
    if (y < V5_BEZEL) return;
    int in_L = j->in_L;
    int in_R = j->in_R;
    int in_T = j->in_T;

    /* 1. 内侧深邃 AO 投射阴影（顶部 + 左右，底段随云海涌出自然消退） */
    if (y >= in_T) {
        int dt = y - in_T;
        if (dt < 34) {
            uint32_t s5 = (uint32_t)(32 - ((s_v5_cast_lut[dt] + 4) >> 3));
            if (s5 < 32u) {
                for (int x = in_L; x <= in_R; ++x) dst[x] = v5_scale565(dst[x], s5);
            }
        }
        if (y < 438) {
            int yf = s_v5_bot_fade[y];
            for (int d = 0; d < 30; ++d) {
                int sh = (s_v5_cast_lut[d] * yf) >> 8;
                uint32_t s5 = (uint32_t)(32 - ((sh + 4) >> 3));
                if (s5 >= 32u) break;
                int xl = in_L + d;
                int xr = in_R - d;
                if (xl <= in_R) dst[xl] = v5_scale565(dst[xl], s5);
                if (xr >= in_L && xr != xl) dst[xr] = v5_scale565(dst[xr], s5);
            }
        }
    }

    int left_end, right_start;
    if (y < in_T + 3) {
        /* 顶部画廊深凹天花板 + 4px 光学虚化下沿 + 中央暖光射灯光斑 */
        int dy_t = y - V5_BEZEL;
        int ty64 = (int)(((uint32_t)dy_t * j->inv_spanT_q10) >> 10);
        if (ty64 > 64) ty64 = 64;
        int x_a = clamp_i(V5_BEZEL + (((in_L - V5_BEZEL) * ty64) >> 6), V5_BEZEL, EVEREST_W - V5_BEZEL - 1);
        int x_b = clamp_i((EVEREST_W - 1 - V5_BEZEL) - ((((EVEREST_W - 1 - V5_BEZEL) - in_R) * ty64) >> 6),
                          V5_BEZEL, EVEREST_W - V5_BEZEL - 1);
        /* 光学景深软边：in_T-1..in_T+2 平滑羽化过渡 */
        uint32_t top_t5 = (y < in_T) ? 32u : (uint32_t)((in_T + 3 - y) * 9);
        if (top_t5 > 32u) top_t5 = 32u;

        int conc = ((int)s_v5_conc_lut[ty64] * j->top_lit_q8) >> 8;
        int rim  = s_v5_rim_lut[ty64];
        int base_r = ((62 * conc) >> 8) + ((72 * rim) >> 8);
        int base_g = ((70 * conc) >> 8) + ((84 * rim) >> 8);
        int base_b = ((92 * conc) >> 8) + ((112 * rim) >> 8);

        /* 顶部暖白画廊射灯纵向衰减（中心在 ty ≈ 38/64） */
        int dy_sp = ty64 - 38;
        int sp_y = 256 - ((dy_sp * dy_sp * 256) / (28 * 28));
        if (sp_y < 0) sp_y = 0;
        int spot_cx = j->spot_cx;
        int sh_cx   = j->sheen_cx;
        int sh_scale = 76 - ((38 * ty64) >> 6); /* 76..38 */

        for (int x = x_a; x <= x_b; ++x) {
            int spot = 0;
            if (sp_y > 0) {
                int dx = x - spot_cx;
                if (dx < 0) dx = -dx;
                if (dx < 160) {
                    int u = 160 - dx;
                    /* u^2 / 160^2 ≈ (u*u * 655) >> 24 -> 用 >>16: (u*u * 655) >> 16 为 0..256 */
                    int sx = (u * u * 655) >> 16;
                    spot = (sx * sp_y) >> 8;
                }
            }
            int sheen = 0;
            int dxs = x - sh_cx;
            if (dxs < 0) dxs = -dxs;
            if (dxs < 280) {
                int u = 280 - dxs;
                sheen = (((u * u * 214) >> 16) * sh_scale) >> 8;
            }
            int cr = base_r + ((135 * spot) >> 8) + ((42 * sheen) >> 8);
            int cg = base_g + ((118 * spot) >> 8) + ((48 * sheen) >> 8);
            int cb = base_b + ((86  * spot) >> 8) + ((62 * sheen) >> 8);

            /* 斜角接缝柔和角影（9px 平滑压暗，无生硬黑线） */
            int dm = (x - x_a < x_b - x) ? (x - x_a) : (x_b - x);
            if (dm < 9) {
                int ms = 148 + dm * 12; /* 148..244 / 256 */
                cr = (cr * ms) >> 8;
                cg = (cg * ms) >> 8;
                cb = (cb * ms) >> 8;
            }
            uint16_t tc = pack565(cr, cg, cb);
            dst[x] = (top_t5 >= 32u) ? tc : v5_mix5(dst[x], tc, top_t5);
        }
        left_end = x_a;
        right_start = x_b + 1;
    } else {
        left_end = in_L + 3;
        right_start = in_R - 2;
    }

    int bf = s_v5_bot_fade[y];
    if (bf < 4) return;
    uint32_t warm_t5 = (uint32_t)((s_v5_warm_y[y] + 4) >> 3); /* 0..32 冷蓝到暖粉反光混合 */
    uint32_t invL = j->inv_wL_q10;
    uint32_t invR = j->inv_wR_q10;

    /* 2. 左缎面凹壁（冷蓝→暖粉环境反光 + 4px 光学虚化内口 + 连续斜角角影） */
    int xl_hi = clamp_i(left_end, V5_BEZEL, EVEREST_W - V5_BEZEL);
    for (int x = V5_BEZEL; x < xl_hi; ++x) {
        int t64 = (int)(((uint32_t)(x - V5_BEZEL) * invL) >> 10);
        if (t64 > 64) t64 = 64;
        /* 光学虚化内沿（in_L-1 .. in_L+2 平滑柔边） */
        int wa = bf;
        if (y >= in_T && x >= in_L - 1) {
            int ew = (in_L + 3 - x) * 64; /* 256, 192, 128, 64 */
            wa = (wa * clamp_i(ew, 0, 256)) >> 8;
        }
        if (wa < 4) continue;
        uint16_t wc = (warm_t5 == 0) ? j->side_cool_L[t64]
                    : (warm_t5 >= 32u) ? j->side_warm_L[t64]
                    : v5_mix5(j->side_cool_L[t64], j->side_warm_L[t64], warm_t5);
        /* 连续斜角角影：计算到 45° 斜接缝的垂直距离 */
        int miter_y = V5_BEZEL + (((in_T - V5_BEZEL) * t64) >> 6);
        int dy_m = y - miter_y;
        if (dy_m < 0) dy_m = -dy_m;
        if (dy_m < 14) {
            uint32_t ms5 = (uint32_t)(22 + ((dy_m * 183) >> 8));
            wc = v5_scale565(wc, ms5);
        }
        dst[x] = (wa >= 252) ? wc : v5_mix8(dst[x], wc, (uint32_t)wa);
    }

    /* 3. 右缎面凹壁 */
    int xr_lo = clamp_i(right_start, V5_BEZEL, EVEREST_W - V5_BEZEL);
    for (int x = xr_lo; x < EVEREST_W - V5_BEZEL; ++x) {
        int t64 = (int)(((uint32_t)((EVEREST_W - 1 - V5_BEZEL) - x) * invR) >> 10);
        if (t64 > 64) t64 = 64;
        int wa = bf;
        if (y >= in_T && x <= in_R + 1) {
            int ew = (x - (in_R - 3)) * 64;
            wa = (wa * clamp_i(ew, 0, 256)) >> 8;
        }
        if (wa < 4) continue;
        uint16_t wc = (warm_t5 == 0) ? j->side_cool_R[t64]
                    : (warm_t5 >= 32u) ? j->side_warm_R[t64]
                    : v5_mix5(j->side_cool_R[t64], j->side_warm_R[t64], warm_t5);
        int miter_y = V5_BEZEL + (((in_T - V5_BEZEL) * t64) >> 6);
        int dy_m = y - miter_y;
        if (dy_m < 0) dy_m = -dy_m;
        if (dy_m < 14) {
            uint32_t ms5 = (uint32_t)(22 + ((dy_m * 183) >> 8));
            wc = v5_scale565(wc, ms5);
        }
        dst[x] = (wa >= 252) ? wc : v5_mix8(dst[x], wc, (uint32_t)wa);
    }
}

/* 「云海破框出屏」：先将破框前景云的柔和阴影投射到左右侧壁上，再将厚实立体前景云盖在侧壁之前！ */
static void v5_breakout_row(const v4_job_t *j, uint16_t *dst, int y)
{
    const everest_state_t *st = j->st;
    const uint8_t *na_base = (const uint8_t *)(st->near_buf + V5_NEAR_N);

    /* 1. 前景云投射到左右凹框壁上的柔和偏移投影（极强的“云悬浮在框前”立体线索） */
    int sh_y = y - j->near_y - j->sh_dy;
    if (sh_y >= 0 && y < 436) {
        int sv0 = sh_y >> 1;
        if (sv0 < V5_NEAR_H) {
            const uint8_t *sa_row = na_base + sv0 * V5_NEAR_W;
            int nx_sh = j->near_x + j->sh_dx;
            int xl_end = clamp_i(j->in_L + 4, V5_BEZEL, EVEREST_W - V5_BEZEL);
            for (int x = V5_BEZEL; x < xl_end; ++x) {
                int u = (x - nx_sh) >> 1;
                if ((unsigned)u >= V5_NEAR_W) continue;
                uint32_t a = sa_row[u];
                if (a > 24u) {
                    uint32_t s5 = 32u - ((a * 11u) >> 8); /* 最多压暗 ~34% */
                    dst[x] = v5_scale565(dst[x], s5);
                }
            }
            int xr_st = clamp_i(j->in_R - 4, V5_BEZEL, EVEREST_W - V5_BEZEL);
            for (int x = xr_st; x < EVEREST_W - V5_BEZEL; ++x) {
                int u = (x - nx_sh) >> 1;
                if ((unsigned)u >= V5_NEAR_W) continue;
                uint32_t a = sa_row[u];
                if (a > 24u) {
                    uint32_t s5 = 32u - ((a * 11u) >> 8);
                    dst[x] = v5_scale565(dst[x], s5);
                }
            }
        }
    }

    /* 2. 破框前景云海高速 2x 行段叠加（直接覆盖在侧壁前方，形成真实破框视差） */
    int rel_y = y - j->near_y;
    if (rel_y < 0) return;
    int v0 = rel_y >> 1;
    if (v0 >= V5_NEAR_H) return;
    int row_idx = V5_MIST_H + v0;
    int nx = j->near_x & ~1;

    for (int i = st->rows[row_idx]; i < st->rows[row_idx + 1]; ++i) {
        const v4_span_t *r = st->spans + i;
        int sx0 = (int)r->x * 2 + nx;
        int sx1 = (int)r->end * 2 + nx;
        int skip_pairs = 0;
        if (sx0 < 0) {
            skip_pairs = (-sx0) >> 1;
            sx0 += skip_pairs * 2;
        }
        if (sx1 > EVEREST_W) sx1 = EVEREST_W;
        int pairs = (sx1 - sx0) >> 1;
        if (pairs <= 0) continue;
        if (!r->alpha) {
            const uint16_t *src = r->solid + skip_pairs;
            uint16_t *d = dst + sx0;
            for (int k = 0; k < pairs; ++k) {
                uint16_t c = src[k];
                d[0] = c; d[1] = c; d += 2;
            }
        } else {
            v5_blend_run_2x(dst + sx0, r->tint + skip_pairs, r->alpha + skip_pairs, pairs);
        }
    }
}

/* 三面 5px 精致外沿金属框（顶/左/右，底部 100% 开放，下角被厚云自然冲破覆盖） */
static void v5_rim_row(const v4_job_t *j, uint16_t *dst, int y)
{
    static const uint16_t bevel[V5_BEZEL] = {
        (uint16_t)(((18 & 0xF8) << 8) | ((22 & 0xFC) << 3) | (34 >> 3)),
        (uint16_t)(((48 & 0xF8) << 8) | ((58 & 0xFC) << 3) | (76 >> 3)),
        (uint16_t)(((92 & 0xF8) << 8) | ((106 & 0xFC) << 3) | (130 >> 3)),
        (uint16_t)(((66 & 0xF8) << 8) | ((78 & 0xFC) << 3) | (98 >> 3)),
        (uint16_t)(((28 & 0xF8) << 8) | ((34 & 0xFC) << 3) | (48 >> 3)),
    };
    if (y < V5_BEZEL) {
        uint16_t c = bevel[y];
        for (int x = y; x < EVEREST_W - y; ++x) dst[x] = c;
        for (int b = 0; b < y; ++b) {
            dst[b] = bevel[b];
            dst[EVEREST_W - 1 - b] = bevel[b];
        }
        return;
    }
    int bf = s_v5_bot_fade[y];
    if (bf < 4) return;
    /* 根据左右边缘处破框云浓度自动退让，让破框云甚至柔和漫过最外沿 */
    int rl = bf, rr = bf;
    int rel_y = y - j->near_y;
    if (rel_y >= 0) {
        int v0 = rel_y >> 1;
        if (v0 < V5_NEAR_H) {
            const uint8_t *na = (const uint8_t *)(j->st->near_buf + V5_NEAR_N) + v0 * V5_NEAR_W;
            int cl = 255 - clamp_i(((int)na[2] * 294) >> 8, 0, 255);
            int cr = 255 - clamp_i(((int)na[V5_NEAR_W - 3] * 294) >> 8, 0, 255);
            rl = (rl * cl) >> 8;
            rr = (rr * cr) >> 8;
        }
    }
    if (rl >= 252) {
        for (int b = 0; b < V5_BEZEL; ++b) dst[b] = bevel[b];
    } else if (rl >= 4) {
        for (int b = 0; b < V5_BEZEL; ++b) dst[b] = v5_mix8(dst[b], bevel[b], (uint32_t)rl);
    }
    if (rr >= 252) {
        for (int b = 0; b < V5_BEZEL; ++b) dst[EVEREST_W - 1 - b] = bevel[b];
    } else if (rr >= 4) {
        for (int b = 0; b < V5_BEZEL; ++b) dst[EVEREST_W - 1 - b] = v5_mix8(dst[EVEREST_W - 1 - b], bevel[b], (uint32_t)rr);
    }
}

#ifdef CONFIG_EVEREST
extern uint32_t get_system_us(void);
extern void ev_base_start(uint16_t *, uint16_t *, int, int);
extern void ev_base_finish(uint16_t *, uint16_t *, int, int);

unsigned ev_blit_us;
#endif

static void v4_lane(void *ctx, int lane, int lanes)
{
    const v4_job_t *j = (const v4_job_t *)ctx;
    everest_state_t *st = j->st;
    uint8_t *pz_row = st->peak_z[lane & 1];
    for (int y = j->first + lane; y < j->end; y += lanes) {
        uint16_t *dst = j->fb + y * EVEREST_W;
        if (y < V5_BEZEL) {
            v5_rim_row(j, dst, y);
            continue;
        }
        if (y >= j->in_T - 1) {
            if (j->copy) {
                int bx;
                if (y < V5_DMA_ROWS) {
                    bx = j->bx_sky;
                } else {
                    bx = 112 - ((j->gx_q8 * (int)s_v5_floor_k[y] + 128) >> 8);
                    bx = clamp_i(bx, 0, V5_BACK_W - EVEREST_W);
                }
                int by = clamp_i(y + j->by_base, 0, V5_BACK_H - 1);
                memcpy(dst, st->back + by * V5_BACK_W + bx, EVEREST_W * 2u);
            }
            int p_x0, p_x1;
            v5_peak_row(j, dst, pz_row, y, &p_x0, &p_x1);
            v5_summit_fx_row(j, dst, y);
            v5_mist_row(j, dst, pz_row, y, p_x0, p_x1);
        }
        v5_frame_row(j, dst, y);
        v5_breakout_row(j, dst, y);
        v5_rim_row(j, dst, y);
    }
}

static void v4_render(everest_state_t *st, uint16_t *fb)
{
    float gx = clamp_f(-st->cam_yaw * 0.0225f - st->cam_shift_x * 0.35f, -0.38f, 0.38f);
    float gy = clamp_f( st->cam_pitch * 0.024f - st->cam_shift_y * 0.40f, -0.22f, 0.26f);
    bool live_motion = st->auto_parallax || !st->zero_count;
    float drift = live_motion ? sinf((float)st->anim_ms * 0.00028f) : 0.0f;

    v4_job_t job;
    job.st = st;
    job.fb = fb;
    job.gx_q8 = (int)lrintf(gx * 256.0f);
    job.gy_q8 = (int)lrintf(gy * 256.0f);

    job.bx_sky  = clamp_i(112 - ((job.gx_q8 * 245 + 128) >> 8), 0, V5_BACK_W - EVEREST_W);
    job.by_base = clamp_i(64 - (int)lrintf(gy * 190.0f), 0, V5_BACK_H - EVEREST_H);

    job.mx = 192 + (int)lrintf(gx * 46.0f + 12.0f * drift);
    job.my = 128 + (int)lrintf(gy * 46.0f);
    /* 破框前景云（K=12）：紧贴玻璃，倾斜时凹框侧壁在云后大幅滑动！ */
    job.near_x = (int)lrintf(gx * 12.0f - 8.0f * drift);
    job.near_y = 132 + (int)lrintf(gy * 12.0f);
    job.sh_dx  = (int)lrintf(-gx * 18.0f);
    job.sh_dy  = 8;

    int min_dx = 0, max_dx = 0, min_dy = 0, max_dy = 0;
    for (int d = 0; d <= st->max_depth; ++d) {
        int kv = (int)st->k_val[d];
        int dxq = job.gx_q8 * kv;
        int dyq = job.gy_q8 * kv;
        st->k_dx_q8[d] = (int16_t)dxq;
        st->k_dy_q8[d] = (int16_t)dyq;
        int dxp = (dxq + (dxq >= 0 ? 128 : -128)) >> 8;
        int dyp = (dyq + (dyq >= 0 ? 128 : -128)) >> 8;
        if (dxp < min_dx) min_dx = dxp;
        if (dxp > max_dx) max_dx = dxp;
        if (dyp < min_dy) min_dy = dyp;
        if (dyp > max_dy) max_dy = dyp;
    }
    job.dx_init_q8 = job.gx_q8 * 140;
    job.dy_init_q8 = job.gy_q8 * 140;
    job.peak_xmin = min_dx;
    job.peak_xmax = max_dx;
    job.peak_ymin = min_dy;
    job.peak_ymax = max_dy;

    float sheen_f = clamp_f(0.06f + gx * 0.24f - gy * 0.10f, 0.0f, 0.20f);
    job.sheen_q8 = (int)(sheen_f * 256.0f);

    /* 三面缎面画廊凹框（K_wall_x=116, K_wall_y=68，底部完全开放） */
    int sx_w = (int)lrintf(gx * 116.0f);
    int sy_w = (int)lrintf(gy * 68.0f);
    job.in_L = clamp_i(62 + sx_w, 18, 108);
    job.in_R = clamp_i(1217 + sx_w, 1171, 1261);
    job.in_T = clamp_i(28 + sy_w, 12, 46);
    job.inv_wL_q10    = (64u << 10) / (uint32_t)(job.in_L - V5_BEZEL);
    job.inv_wR_q10    = (64u << 10) / (uint32_t)((EVEREST_W - 1 - V5_BEZEL) - job.in_R);
    job.inv_spanT_q10 = (64u << 10) / (uint32_t)(job.in_T - V5_BEZEL);
    job.spot_cx  = 640 - (sx_w * 11) / 5;
    job.sheen_cx = 640 - (sx_w * 7) / 2;

    int bias_x = clamp_i((sx_w * 143) / 42, -110, 143);
    int bias_y = clamp_i((sy_w * 86) / 18, -70, 86);
    job.left_lit_q8  = clamp_i(184 + bias_x, 76, 328);
    job.right_lit_q8 = clamp_i(184 - bias_x, 76, 328);
    job.top_lit_q8   = clamp_i(174 + bias_y, 102, 260);

    /* 每帧预计算左右侧壁「冷蓝天空反光」与「暖粉云海反光」双色表（65 级，零热循环 pack565） */
    int rimL_scale = 166 + ((90 * job.left_lit_q8) >> 8);
    int rimR_scale = 166 + ((90 * job.right_lit_q8) >> 8);
    for (int t = 0; t <= 64; ++t) {
        int cL = ((int)s_v5_conc_lut[t] * job.left_lit_q8) >> 8;
        int cR = ((int)s_v5_conc_lut[t] * job.right_lit_q8) >> 8;
        int rL = ((int)s_v5_rim_lut[t] * rimL_scale) >> 8;
        int rR = ((int)s_v5_rim_lut[t] * rimR_scale) >> 8;
        int brL = ((68 * cL) >> 8) + ((78 * rL) >> 8);
        int bgL = ((78 * cL) >> 8) + ((90 * rL) >> 8);
        int bbL = ((102 * cL) >> 8) + ((118 * rL) >> 8);
        int brR = ((68 * cR) >> 8) + ((78 * rR) >> 8);
        int bgR = ((78 * cR) >> 8) + ((90 * rR) >> 8);
        int bbR = ((102 * cR) >> 8) + ((118 * rR) >> 8);

        job.side_cool_L[t] = pack565(brL + ((6 * t) >> 6),  bgL + ((10 * t) >> 6), bbL + 26 + ((24 * t) >> 6));
        job.side_warm_L[t] = pack565(brL + 24 + ((34 * t) >> 6), bgL + 16 + ((22 * t) >> 6), bbL + 20 + ((24 * t) >> 6));
        job.side_cool_R[t] = pack565(brR + ((6 * t) >> 6),  bgR + ((10 * t) >> 6), bbR + 26 + ((24 * t) >> 6));
        job.side_warm_R[t] = pack565(brR + 28 + ((38 * t) >> 6), bgR + 18 + ((24 * t) >> 6), bbR + 22 + ((26 * t) >> 6));
    }

    job.summit_sx = 360 + 250 + ((job.gx_q8 * 142 + 128) >> 8);
    job.summit_sy = 56 + 24 + ((job.gy_q8 * 142 + 128) >> 8);
    st->summit_sx = job.summit_sx;
    st->summit_sy = job.summit_sy;
    int wind_scale = clamp_i((int)(st->weather.wind_ms * 12.0f), 28, 118);
    job.plume_len = wind_scale;
    job.inv_plume_q16 = (256u << 8) / (uint32_t)wind_scale;
    job.plume_phase = live_motion ? (int)((st->anim_ms / 28u) & 31u) : 0;

    job.first = 0;
    job.end = EVEREST_H;
    job.copy = 1;

#ifdef CONFIG_EVEREST
    uint16_t *src = st->back + job.by_base * V5_BACK_W + job.bx_sky;
    const int count = (job.gx_q8 == 0) ? (EVEREST_H - 40) : V5_DMA_ROWS;
    uint32_t start = get_system_us();
    ev_base_start(fb, src, V5_BACK_W, count);
    ev_blit_us += get_system_us() - start;
    job.first = count;
    job.end = EVEREST_H;
    job.copy = 1;
    if (st->dispatch) st->dispatch(v4_lane, &job);
    else v4_lane(&job, 0, 1);

    start = get_system_us();
    ev_base_finish(fb, src, V5_BACK_W, count);
    ev_blit_us += get_system_us() - start;

    job.first = 0;
    job.end = count;
    job.copy = 0;
#endif
    if (st->dispatch) st->dispatch(v4_lane, &job);
    else v4_lane(&job, 0, 1);
}
