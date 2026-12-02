/* v00.37 (ours): plugin 0x74EF90's loop 0x304A0 (our pic_0071C310 at 0x204A0: a u16 position and two "smallest three"
 * unit vectors a vertex, 12 bytes), the hottest EDGE native of v00.34 (`pl74e_escreve`, 2.03% of all samples at the
 * user's save). otavix's pl_0074EF90.h did the work with each vector's selection through the generic shufb emulation
 * (pl752_sel: two selb, an add, spu_shufb on u128) and its table entry read and its result written through
 * spu_ls_read128 / spu_ls_write128, four times a pair. Here the same steps with the selection precomputed once a call
 * (pl752_prepara: for each of the 16 selectors and the two vertexes of a pair, two pshufb, an AND and an OR, as
 * pl752_pares of plugin 0x752710 already does), the fields of four vertexes a batch, and the positions two vertexes an
 * AVX2 operation. Bit for bit otavix's (and so the lift's: theirs is checked against it) -- tests/run_pl74e.sh runs the
 * lifted loop, theirs and this on the same states, planted edge cases included.
 *
 * Declines (returns 0, theirs or the lift then runs as before) for anything their checks decline, and when an output
 * stream touches the selection table's 256 bytes (the original reads an entry at each use: a precomputed table would
 * miss a write). The hook "pl74EF90/R" sits before theirs at the loop's entry: GOWA_EDGE_OFF=pl74EF90/R (or the lab's
 * "edge disable pl74EF90/R") brings theirs back alone. */
#ifndef GOWA_PL74E_RAPIDO_H
#define GOWA_PL74E_RAPIDO_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include "edge_otavix/pl_0074EF90.h"   /* pl752_* (pl_00752710.h), pl74e_igual */

#if PL752_VETOR && defined(GOWA_AVX2)
static inline int pl74e_r_toca(uint32_t tb, uint32_t a, uint32_t len)
{
    a &= SPU_LS_MASK;
    return a < tb + 256u && tb < a + len;
}
/* one selector s of the table at r40, both vertexes of a pair: pl752_prepara's steps for that entry */
static void pl74e_r_prep1(const uint8_t* ls, uint32_t r40, uint32_t s, pl752_sh* t2)
{
    uint32_t e[4];
    for (int i = 0; i < 4; i++) {
        const uint8_t* q = ls + ((r40 + 16u * s + 4u * (uint32_t)i) & SPU_LS_MASK);
        e[i] = (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3];
    }
    for (uint32_t b = 0; b < 2u; b++) {
        uint32_t ctl[4];
        for (int i = 0; i < 3; i++) ctl[i] = (e[i] & 0x7FFFFFFFu) + (b ? 0x08080808u : 0u);
        ctl[3] = 0x0C0D0E0Fu;
        uint8_t mc[16], mab[16], an[16], ou[16];
        for (uint32_t j = 0; j < 16u; j++) {
            const uint32_t c = pl752_be8(ctl, j);
            mc[j] = mab[j] = 0x80; an[j] = 0; ou[j] = 0;
            if (c & 0x80u) ou[j] = (c & 0xC0u) == 0x80u ? 0x00 : (c & 0xE0u) == 0xC0u ? 0xFF : 0x80;
            else if ((c & 0x1Fu) >= 16u) { mab[j] = (uint8_t)((c & 0x1Fu) - 16u); an[j] = 0xFF; }
            else {
                const uint32_t k = c & 0x0Fu;
                if (k >= 12u) ou[j] = pl752_be8(e, k);
                else if (!(k & 3u)) { mc[j] = (uint8_t)k; an[j] = 0x7F; ou[j] = (uint8_t)((e[k >> 2] >> 24) & 0x80u); }
                else { mc[j] = (uint8_t)k; an[j] = 0xFF; }
            }
        }
        pl752_sh* x = &t2[b];
        x->mc = _mm_loadu_si128((const __m128i*)mc); x->mab = _mm_loadu_si128((const __m128i*)mab);
        x->e = _mm_loadu_si128((const __m128i*)an); x->o = _mm_loadu_si128((const __m128i*)ou);
    }
}
/* the prepared entries 0-11 (the plugin's own twelve patterns: the same bytes call after call) kept per SPU context,
 * remade when their 192 bytes change; 12-15 (the bytes past them: the caller's stack) made in the call that uses them */
typedef struct {
    spu_context* volatile ctx;
    int valid;
    uint8_t key[192];
    pl752_sh sh[24];
} pl74e_r_cache;
static __attribute__((aligned(64))) pl74e_r_cache s_pl74e_cache[64];
static pl74e_r_cache* pl74e_r_cache_of(spu_context* ctx)
{
    for (int i = 0; i < 64; i++) {
        spu_context* c = __atomic_load_n(&s_pl74e_cache[i].ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return &s_pl74e_cache[i];
        if (!c) {
            spu_context* z = NULL;
            if (__atomic_compare_exchange_n(&s_pl74e_cache[i].ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx)
                return &s_pl74e_cache[i];
        }
    }
    return NULL;
}
static int pl74e_r_escreve(spu_context* ctx, uint32_t ent, uint32_t pb, uint32_t v1, uint32_t v2, uint32_t n, uint32_t tab,
                           const int32_t* vies, const double* esc)
{
    uint8_t* ls = SPU_LS_BASE(ctx);
    const uint32_t tb = tab & SPU_LS_MASK & ~15u;
    if (pl74e_r_toca(tb, pb, 32u * n) || pl74e_r_toca(tb, v1, 32u * n + 32u) || pl74e_r_toca(tb, v2, 32u * n + 32u))
        return 0;
    pl74e_r_cache* cc = pl74e_r_cache_of(ctx);
    if (!cc) return 0;
    if (!cc->valid || memcmp(cc->key, ls + tb, 192)) {
        for (uint32_t s = 0; s < 12u; s++) pl74e_r_prep1(ls, tb, s, &cc->sh[2u * s]);
        memcpy(cc->key, ls + tb, 192);
        cc->valid = 1;
    }
    pl752_sh hi[8];
    unsigned hi_made = 0;
    /* the "pair -1" garbage at the end of both vector streams (vector 1's is covered by vector 2's pair 0 later) */
    memset(ls + v1 + 32u * n, 0, 32);
    memset(ls + v2 + 32u * n, 0, 32);
    /* positions, two vertexes an operation: (3 x u16 + bias) x 2^(s - 32), w = 1.0, big-endian floats */
    {
        const __m256i sel = _mm256_setr_epi8(1, 0, -1, -1, 3, 2, -1, -1, 5, 4, -1, -1, -1, -1, -1, -1,
                                             1, 0, -1, -1, 3, 2, -1, -1, 5, 4, -1, -1, -1, -1, -1, -1);
        const __m256i bs = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12,
                                            3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
        const __m256i vi = _mm256_setr_epi32(vies[0], vies[1], vies[2], 0, vies[0], vies[1], vies[2], 0);
        const __m256 es = _mm256_setr_ps((float)esc[0], (float)esc[1], (float)esc[2], 0.0f,
                                         (float)esc[0], (float)esc[1], (float)esc[2], 0.0f);
        const __m256 w1 = _mm256_castsi256_ps(_mm256_setr_epi32(0, 0, 0, 0x3F800000, 0, 0, 0, 0x3F800000));
        for (uint32_t i = 0; i < 2u * n; i += 2) {
            const __m256i raw = _mm256_inserti128_si256(
                _mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(ls + ent + 12u * i))),
                _mm_loadu_si128((const __m128i*)(ls + ent + 12u * i + 12u)), 1);
            const __m256i u = _mm256_shuffle_epi8(raw, sel);
            __m256 f = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_add_epi32(u, vi)), es);
            f = _mm256_blend_ps(f, w1, 0x88);
            _mm256_storeu_si256((__m256i*)(ls + pb + 16u * i), _mm256_shuffle_epi8(_mm256_castps_si256(f), bs));
        }
    }
    /* the two vectors of each vertex, PL752_PARES pairs a batch (pl752_contas: the 0x752710 arithmetic) */
    for (uint32_t p0 = 0; p0 < n; p0 += PL752_PARES) {
        uint32_t f1[4 * PL752_PARES], f2[4 * PL752_PARES], ab1[4 * PL752_PARES], ab2[4 * PL752_PARES];
        uint32_t c1[4 * PL752_PARES], c2[4 * PL752_PARES], s1[2 * PL752_PARES], s2[2 * PL752_PARES];
        for (uint32_t q = 0; q < PL752_PARES; q++) {
            const uint32_t p = p0 + q < n ? p0 + q : n - 1u;   /* past the end: the last again (not written) */
            for (uint32_t k = 0; k < 2; k++) {
                uint64_t w;
                memcpy(&w, ls + ent + 24u * p + 12u * k + 6u, 8);   /* (their check keeps 64 bytes past the input in the store) */
                const uint64_t bits = __builtin_bswap64(w) >> 16;
                f1[4 * q + 2 * k] = (uint32_t)(bits >> 38) & 0x3FFu; f1[4 * q + 2 * k + 1] = (uint32_t)(bits >> 28) & 0x3FFu;
                f2[4 * q + 2 * k] = (uint32_t)(bits >> 14) & 0x3FFu; f2[4 * q + 2 * k + 1] = (uint32_t)(bits >> 4) & 0x3FFu;
                s1[2 * q + k] = (uint32_t)(bits >> 24) & 0xFu; s2[2 * q + k] = (uint32_t)bits & 0xFu;
            }
        }
        pl752_contas(f1, ab1, c1);
        pl752_contas(f2, ab2, c2);
        for (uint32_t q = 0; q < PL752_PARES && p0 + q < n; q++) {
            const uint32_t p = p0 + q;
            const uint32_t sel[4] = { s1[2 * q], s1[2 * q + 1], s2[2 * q], s2[2 * q + 1] };
            const pl752_sh* x[4];
            for (int k = 0; k < 4; k++) {
                const uint32_t s = sel[k], bb = (uint32_t)k & 1u;
                if (__builtin_expect(s < 12u, 1)) { x[k] = &cc->sh[2u * s + bb]; continue; }
                if (!(hi_made >> (s - 12u) & 1u)) { pl74e_r_prep1(ls, tb, s, &hi[2u * (s - 12u)]); hi_made |= 1u << (s - 12u); }
                x[k] = &hi[2u * (s - 12u) + bb];
            }
            pl752_sel_rapido(ls, v1 + 32u * p, &c1[4 * q], &ab1[4 * q], x[0]);
            pl752_sel_rapido(ls, v1 + 32u * p + 16u, &c1[4 * q], &ab1[4 * q], x[1]);
            pl752_sel_rapido(ls, v2 + 32u * p, &c2[4 * q], &ab2[4 * q], x[2]);
            pl752_sel_rapido(ls, v2 + 32u * p + 16u, &c2[4 * q], &ab2[4 * q], x[3]);
        }
    }
    return 1;
}
#endif

/* the checks of otavix's pl_0074EF90_corpo (the format their snapshots had), then the faster writer, then the
 * original's epilogue */
static __attribute__((noinline)) int pl74e_r_nativo(spu_context* ctx)
{
#if PL752_VETOR && defined(GOWA_AVX2)
    u128* g = ctx->gpr;
    const uint32_t off = g[35]._u32[0];
    if (!off || (off & 31u) || (0u - off) > 0x10000u) return 0;
    if (!pl74e_igual(g[33], 0xFFFFFFD0u, 0xFFFFFFB7u, 0, 0) || !pl74e_igual(g[36], 0xFFFFFFF0u, 0xFFFFFFE0u, 0xFFFFFFD0u, 0xFFFFFFB7u) ||
        !pl74e_igual(g[37], 0xFFFFFFE0u, 0xFFFFFFD0u, 0xFFFFFFB7u, 0) || !pl74e_igual(g[60], 0xFFFFFFB7u, 0, 0, 0) ||
        !pl74e_igual(g[55], 0xFFFFFFFCu, 0xFFFFFFFAu, 0xFFFFFFFCu, 0) || !pl74e_igual(g[64], 0, 0xFFFFFFFFu, 0, 0xFFFFFFFFu) ||
        !pl74e_igual(g[84], 0x700u, 0x506u, 0x607u, 0) || !pl74e_igual(g[85], 0xB00u, 0x90Au, 0xA0Bu, 0) ||
        !pl74e_igual(g[86], 0x400u, 0x203u, 0x304u, 0) || !pl74e_igual(g[87], 0x800u, 0x607u, 0x708u, 0) ||
        !pl74e_igual(g[82], 0x04050607u, 0x08090A0Bu, 0x14151617u, 0x18191A1Bu) ||
        !pl74e_igual(g[83], 0x0C0D0E0Fu, 0x10111213u, 0x14151617u, 0xC0C0C0C0u) ||
        !pl74e_igual(g[34], 0x00010203u, 0x04050607u, 0x08090A0Bu, 0xC0C0C0C0u) ||
        !pl74e_igual(g[70], 0x08080808u, 0x08080808u, 0x08080808u, 0) || !pl74e_igual(g[41], 0x7FFFFFFFu, 0x7FFFFFFFu, 0x7FFFFFFFu, 0) ||
        !pl74e_igual(g[43], 0x80000000u, 0x80000000u, 0x80000000u, 0xFFFFFFFFu) ||
        !pl74e_igual(g[72], 0x46352E7Cu, 0x46352E7Cu, 0x46352E7Cu, 0x46352E7Cu) ||
        !pl74e_igual(g[71], 0xC6353150u, 0xC6353150u, 0xC6353150u, 0xC6353150u) ||
        !pl74e_igual(g[68], 0xFFFFu, 0xFFFFu, 0xFFFFu, 0) || !pl74e_igual(g[42], 0, 0, 0, 0x0C0D0E0Fu) ||
        !pl74e_igual(g[73], 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u) ||
        !pl74e_igual(g[77], 0, 0, 0, 0x3F800000u) || !pl74e_igual(g[81], 0, 0, 0, 0xFFFFFFFFu))
        return 0;
    static const int zeros[] = { 39, 56, 50, 51, 52, 57, 58, 59 };
    for (unsigned i = 0; i < sizeof zeros / sizeof zeros[0]; i++) if (!pl74e_igual(g[zeros[i]], 0, 0, 0, 0)) return 0;
    double esc[3];
    int32_t vies[3];
    for (int c = 0; c < 3; c++) {
        const uint32_t s = g[67]._u32[c];
        if (s < 8u || s > 31u || g[66]._u32[c] != s - 32u) return 0;
        vies[c] = (int32_t)g[63]._u32[c];
        if (vies[c] >= (1 << 23) || vies[c] <= -(1 << 23)) return 0;
        esc[c] = 1.0;
        for (uint32_t k = s; k < 32u; k++) esc[c] *= 0.5;
    }
    const uint32_t n = (0u - off) / 32u, ent = g[44]._u32[0] - 48u, pb = g[78]._u32[0] + off;
    const uint32_t v1 = pb + 32u * n, v2 = v1 + 32u * n, tab = g[49]._u32[0];
    if (g[78]._u32[0] != v1 || g[65]._u32[0] != v2 || g[69]._u32[0] != v2 + 32u * n ||
        g[74]._u32[0] != v1 + 16u || g[75]._u32[0] != v2 + 16u) return 0;
    if ((pb & 15u) || ent > SPU_LS_SIZE || ent + 24u * n + 64u > SPU_LS_SIZE || v2 + 32u * n + 32u > SPU_LS_SIZE ||
        (tab & 15u) || tab + 256u > SPU_LS_SIZE) return 0;
    if (pb < ent + 24u * n + 64u && ent < v2 + 32u * n + 32u) return 0;   /* input and outputs apart */
    if (!pl74e_r_escreve(ctx, ent, pb, v1, v2, n, tab, vies, esc)) return 0;
    /* the original's epilogue */
    g[3] = spu_fsmbi(0x0);
    g[1] = spu_ai(g[1], 384);
    for (int r = 80; r <= 88; r++) g[r] = spu_ls_read128(ctx, g[1]._u32[0] - 0x10u * (uint32_t)(r - 79));
    g[126] = spu_ls_read128(ctx, g[1]._u32[0] - 0xA0u);
    return 1;
#else
    (void)ctx;
    return 0;
#endif
}
#endif
