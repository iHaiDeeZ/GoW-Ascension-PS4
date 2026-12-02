/* Native versions of two loops of module 218's 0x73E0 (the EDGE job's vertex lighting), ours (v00.23): 9.7% of all
 * samples at the user's save in v00.21, after otavix010's natives took the rest of the job's hot loops (theirs do not
 * cover these two: their port keeps them lifted, with locals).
 *
 * 0x7BB4, once per light, for the eight vertices the outer loop (0x79B0) has in two SoA sets of four (set 0: x r66,
 * y r62, z r60, normal r52/r54/r56; set 1: r65, r63, r61, normal r50/r53/r55). Software-pipelined: a pass loads
 * light k+1 (position r99[k], colour r97[k] * r93, r98[k]) and does the distance part for it (the offsets, d2 =
 * ((dx^2 + r84) + dy^2) + dz^2, rsqrt = fi(frsqest)), and finishes light k: the normalized direction mixed with the
 * light's r98 by the shuffle control r9 (r64 or r104 by whether a light follows), stored at r23 (96 bytes); the
 * attenuation a = 1 - min(len * w, 1), ((a^2 * (r101 - r102 a))^2) * colour.w; N.L as 0.5 + 0.5 dot, |.| and at most
 * 1; the colour times the attenuation, stored at r29 (96 bytes); and the running sums direction * weight and weight
 * (r57/r49/r51/r42 for set 0, r48/r58/r47/r45 for set 1).
 * 0x7ED8, the second pass over the same lights: reads both records back, N.L against the averaged direction
 * (r71/r69/r67, r70/r68/r64), clamps it to [0, 1] and adds the colour * N.L, split into positive and negative parts,
 * into twelve sums (r46 r42 r43 r39 r38 r36 for set 0, r35 r45 r34 r41 r40 r37 for set 1).
 *
 * Both sets are the same instructions on different registers, so here they are one AVX2 instruction (low half set
 * 0, high half set 1): each lane computes what the lifted code's lane computes, in the same order, with the same
 * float semantics as this module's lifted code (SPU_XFLOAT_APPROX: spu_helpers.h's fm with the zero-product rule,
 * fa/fs/fma/fnms with the clamped operands, +0.0 for a zero result, fcgt by integer keys, frsqest's table, fi), in
 * the thread's SPU float mode (round to zero, FTZ, DAZ). Every pass is done here, and every register the loop writes
 * leaves with the value the lifted loop gives it, its temporaries too; the stores go in the lifted order (0x7BB4's
 * stores at r23 before its loads, those at r29 after them). tests/test_73e0_lights.c checks both against the lifted
 * loops (copied out of the lift) on random and edge-case states.
 * Declines (0: the lifted loop runs) with a trip count that is not 1..4096 or a shuffle control with a special
 * selector byte (bit 7). Needs AVX2 + FMA (the PS5); elsewhere always 0. */
#ifndef GOWA_FN_000073E0_LIGHTS_H
#define GOWA_FN_000073E0_LIGHTS_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include <string.h>
#include <immintrin.h>
#include "edge_lut.h"   /* v00.30: table lookups without gathers */

#if defined(GOWA_AVX2) && defined(GOWA_FMA) && defined(SPU_XFLOAT_APPROX) && defined(SPU_ASSUME_SPU_FP) && SPU_H2

/* ---- one SPU register pair per ymm ---- */
static inline __m128i g7_ld(const u128* r) { __m128i v; memcpy(&v, r, 16); return v; }
static inline void g7_st(u128* r, __m128i v) { memcpy(r, &v, 16); }
static inline __m256i g7_pair(const u128* g, int lo, int hi) { return _mm256_set_m128i(g7_ld(&g[hi]), g7_ld(&g[lo])); }
static inline __m256i g7_bc(__m128i v) { return _mm256_broadcastsi128_si256(v); }
static inline __m128i g7_lo(__m256i v) { return _mm256_castsi256_si128(v); }
static inline __m128i g7_hi(__m256i v) { return _mm256_extracti128_si256(v, 1); }
#define G7F(x) _mm256_castsi256_ps(x)
#define G7I(x) _mm256_castps_si256(x)

/* ---- spu_helpers.h's lane semantics in SPU_XFLOAT_APPROX, eight lanes at a time ---- */
static inline __m256 g7_pos0(__m256 r) { return _mm256_add_ps(r, _mm256_setzero_ps()); }   /* spu__xs_pos0f, SPU_H2 */
static inline __m256i g7_clamp(__m256i v)                                                   /* spu__xs_clamp_smax */
{
    return _mm256_min_epu32(_mm256_min_epi32(v, _mm256_set1_epi32(0x7F7FFFFF)), _mm256_set1_epi32((int)0xFF7FFFFFu));
}
static inline __m256i g7_fm(__m256i a, __m256i b)
{
    const __m256 x = G7F(a), y = G7F(b), z = _mm256_setzero_ps();
    const __m256 nz = _mm256_and_ps(_mm256_cmp_ps(x, z, _CMP_NEQ_UQ), _mm256_cmp_ps(y, z, _CMP_NEQ_UQ));
    return G7I(g7_pos0(_mm256_and_ps(_mm256_mul_ps(x, y), nz)));
}
static inline __m256i g7_fa(__m256i a, __m256i b) { return G7I(g7_pos0(_mm256_add_ps(G7F(a), G7F(b)))); }
static inline __m256i g7_fs(__m256i a, __m256i b)   /* a - b */
{
    const __m256i y = _mm256_xor_si256(g7_clamp(b), _mm256_set1_epi32((int)0x80000000u));
    return G7I(g7_pos0(_mm256_add_ps(G7F(a), G7F(y))));
}
static inline __m256i g7_fma(__m256i a, __m256i b, __m256i c)   /* a * b + c */
{
    return G7I(g7_pos0(_mm256_fmadd_ps(G7F(g7_clamp(a)), G7F(g7_clamp(b)), G7F(c))));
}
static inline __m256i g7_fnms(__m256i a, __m256i b, __m256i c)  /* c - a * b */
{
    const __m256i x = _mm256_xor_si256(g7_clamp(a), _mm256_set1_epi32((int)0x80000000u));
    return G7I(g7_pos0(_mm256_fmadd_ps(G7F(x), G7F(g7_clamp(b)), G7F(c))));
}
static inline __m256i g7_key(__m256i x)   /* spu__xs_key */
{
    const __m256i zero = _mm256_cmpeq_epi32(_mm256_and_si256(x, _mm256_set1_epi32(0x7F800000)), _mm256_setzero_si256());
    const __m256i m = _mm256_andnot_si256(zero, _mm256_and_si256(x, _mm256_set1_epi32(0x7FFFFFFF)));
    const __m256i neg = _mm256_srai_epi32(x, 31);
    return _mm256_sub_epi32(_mm256_xor_si256(m, neg), neg);
}
static inline __m256i g7_fcgt(__m256i a, __m256i b) { return _mm256_cmpgt_epi32(g7_key(a), g7_key(b)); }
static inline __m256i g7_selb(__m256i a, __m256i b, __m256i c) { return _mm256_or_si256(_mm256_andnot_si256(c, a), _mm256_and_si256(b, c)); }
static inline __m256i g7_andc(__m256i a, __m256i b) { return _mm256_andnot_si256(b, a); }
static inline __m256i g7_frsqest(__m256i x)   /* spu_frsqest: the table's fraction, exponent 190 - (e + 1) / 2 */
{
    const __m256i e = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), _mm256_set1_epi32(0x3F));
    const __m256i r0 = _mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(e, _mm256_set1_epi32(1)), 1));
    const __m256i re = _mm256_blendv_epi8(r0, _mm256_set1_epi32(0xFF), _mm256_cmpeq_epi32(e, _mm256_setzero_si256()));
    const __m256i fr = _mm256_and_si256(edge_lut64(spu_frsqest_fraction_lut, idx),
                                        _mm256_set1_epi32(0x7FFFFF));
    return _mm256_or_si256(_mm256_slli_epi32(re, 23), fr);
}
static inline __m256i g7_fi(__m256i a, __m256i b)   /* spu_fi (SSE4.1 form) */
{
    const __m256i e = b, y = _mm256_and_si256(a, _mm256_set1_epi32(0x7FFFF));
    const __m256i sign = _mm256_and_si256(e, _mm256_set1_epi32((int)0x80000000u));
    const __m256i exp = _mm256_and_si256(_mm256_srli_epi32(e, 23), _mm256_set1_epi32(0xFF));
    const __m256i A = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(e, 10), _mm256_set1_epi32(0x1FFF)),
                                      _mm256_set1_epi32(1 << 13));
    const __m256i P = _mm256_mullo_epi32(_mm256_and_si256(e, _mm256_set1_epi32(0x3FF)), y);
    const __m256i m1 = _mm256_sub_epi32(_mm256_slli_epi32(A, 18), _mm256_srli_epi32(_mm256_add_epi32(P, _mm256_set1_epi32(1)), 1));
    const __m256i low = _mm256_cmpgt_epi32(m1, _mm256_set1_epi32(-1));
    const __m256i frac = _mm256_and_si256(_mm256_blendv_epi8(_mm256_srli_epi32(m1, 8), _mm256_srli_epi32(m1, 7), low),
                                          _mm256_set1_epi32(0x7FFFFF));
    const __m256i exp2 = _mm256_add_epi32(exp, low);
    const __m256i zero = _mm256_or_si256(_mm256_cmpeq_epi32(exp, _mm256_setzero_si256()), _mm256_cmpeq_epi32(exp2, _mm256_setzero_si256()));
    return _mm256_andnot_si256(zero, _mm256_or_si256(_mm256_or_si256(sign, _mm256_slli_epi32(exp2, 23)), frac));
}
static inline __m256i g7_pos(__m256i v) { return _mm256_and_si256(v, _mm256_cmpgt_epi32(v, _mm256_setzero_si256())); }  /* and(v, cgti(v, 0)) */

/* shufb with a control free of special selectors (bit 7 clear in every byte): host byte h of the result is
 * byte (c & 15) ^ 3 of a, or of b where bit 4 is set (spu_helpers.h's SSE4.1 shufb, its main path) */
static inline __m128i g7_sidx(__m128i c) { return _mm_xor_si128(_mm_and_si128(c, _mm_set1_epi8(0x0F)), _mm_set1_epi8(3)); }
static inline __m256i g7_sh2(__m256i a, __m256i b, __m256i idx, __m256i sel)
{
    return _mm256_blendv_epi8(_mm256_shuffle_epi8(a, idx), _mm256_shuffle_epi8(b, idx), sel);
}

/* the local store, as the lifted code reaches it (spu_xls_read/write: 16-byte aligned, words big-endian) */
#define G7_BSWAP _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)
static inline __m128i g7_lsr(const uint8_t* ls, uint32_t a)
{
    return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ls[a & (SPU_LS_MASK & ~0xFu)]), G7_BSWAP);
}
static inline void g7_lsw(uint8_t* ls, uint32_t a, __m128i v)
{
    _mm_storeu_si128((__m128i*)&ls[a & (SPU_LS_MASK & ~0xFu)], _mm_shuffle_epi8(v, G7_BSWAP));
}
static inline uint32_t g7_w0(__m128i v) { return (uint32_t)_mm_cvtsi128_si32(v); }

/* ---- the fast path (v00.27) ----
 * Each g7f_ op gives its exact op's result (above) whenever its float operands are finite (no exponent 255; DAZ reads
 * a denormal as a zero): a clamp to +-FLT_MAX changes nothing then; a zero times a finite number is a zero, which
 * pos0 makes +0 as the zero-product mask does; the float compare orders them as the integer keys do (-0 == +0, a
 * denormal compares as zero). In the SPU float mode (round to zero) finite operands give finite results (an overflow
 * saturates at FLT_MAX), so a call whose inputs are all finite stays finite throughout. The natives check their
 * float inputs, the registers once a call and every record as they read it, and redo a call with the exact ops
 * when one was not finite. The g7r_ ops leave out pos0 too, where only the sign of a zero could differ and nothing
 * keeps it: the value is not stored nor left in a register, and every use is a product whose own result gets pos0, an
 * addend of a sum that gets pos0, a compare or a select into one of those (each such use is noted below).
 * GOWA_EDGE_FAST=0 or the lab's "edge fast 0": the exact ops only. */
extern int g_edge_fast;
#ifdef G7_TEST_COUNT
static long g7_cnt_fast[2], g7_cnt_declined[2], g7_cnt_redone[2];
#define G7_COUNT(x) ((x)++)
#else
#define G7_COUNT(x) ((void)0)
#endif
static inline __attribute__((always_inline)) __m256i g7f_fm(__m256i a, __m256i b)
{
    return G7I(g7_pos0(_mm256_mul_ps(G7F(a), G7F(b))));
}
static inline __attribute__((always_inline)) __m256i g7f_fs(__m256i a, __m256i b)
{
    return G7I(g7_pos0(_mm256_sub_ps(G7F(a), G7F(b))));
}
static inline __attribute__((always_inline)) __m256i g7f_fma(__m256i a, __m256i b, __m256i c)
{
    return G7I(g7_pos0(_mm256_fmadd_ps(G7F(a), G7F(b), G7F(c))));
}
static inline __attribute__((always_inline)) __m256i g7f_fcgt(__m256i a, __m256i b)
{
    return G7I(_mm256_cmp_ps(G7F(a), G7F(b), _CMP_GT_OQ));
}
static inline __attribute__((always_inline)) __m256i g7r_fm(__m256i a, __m256i b)
{
    return G7I(_mm256_mul_ps(G7F(a), G7F(b)));
}
static inline __attribute__((always_inline)) __m256i g7r_fs(__m256i a, __m256i b)
{
    return G7I(_mm256_sub_ps(G7F(a), G7F(b)));
}
static inline __attribute__((always_inline)) __m256i g7r_fma(__m256i a, __m256i b, __m256i c)
{
    return G7I(_mm256_fmadd_ps(G7F(a), G7F(b), G7F(c)));
}
static inline __attribute__((always_inline)) __m256i g7r_fnms(__m256i a, __m256i b, __m256i c)
{
    return G7I(_mm256_fnmadd_ps(G7F(a), G7F(b), G7F(c)));
}
/* `fast` is a constant where these expand: the bodies below are inlined once with 1, once with 0 */
#define G7X_FM(a, b) (fast ? g7f_fm(a, b) : g7_fm(a, b))
#define G7X_FS(a, b) (fast ? g7f_fs(a, b) : g7_fs(a, b))
#define G7X_FMA(a, b, c) (fast ? g7f_fma(a, b, c) : g7_fma(a, b, c))
#define G7X_FCGT(a, b) (fast ? g7f_fcgt(a, b) : g7_fcgt(a, b))
#define G7R_FM(a, b) (fast ? g7r_fm(a, b) : g7_fm(a, b))
#define G7R_FS(a, b) (fast ? g7r_fs(a, b) : g7_fs(a, b))
#define G7R_FMA(a, b, c) (fast ? g7r_fma(a, b, c) : g7_fma(a, b, c))
#define G7R_FNMS(a, b, c) (fast ? g7r_fnms(a, b, c) : g7_fnms(a, b, c))
/* not finite: every exponent bit set. A check keeps the largest exponent field it saw (unsigned max) */
#define G7_EXPM 0x7F800000
static inline __attribute__((always_inline)) __m256i g7_nf8(__m256i acc, __m256i v)
{
    return _mm256_max_epu32(acc, _mm256_and_si256(v, _mm256_set1_epi32(G7_EXPM)));
}
static inline __attribute__((always_inline)) __m128i g7_nf4(__m128i acc, __m128i v)
{
    return _mm_max_epu32(acc, _mm_and_si128(v, _mm_set1_epi32(G7_EXPM)));
}
static inline __attribute__((always_inline)) int g7_nf_any(__m128i acc)
{
    return !_mm_testz_si128(_mm_cmpeq_epi32(acc, _mm_set1_epi32(G7_EXPM)), _mm_set1_epi32(-1));
}
/* a shuffle control that moves whole words: every word 0x00010203 + 4k * 0x01010101 (bytes 4k..4k+3 of a:b), so a
 * shuffle of finite words gives finite words */
static inline __attribute__((always_inline)) int g7_wholeword(__m128i c)
{
    const __m128i d = _mm_sub_epi32(c, _mm_set1_epi32(0x00010203));
    const __m128i rep = _mm_shuffle_epi8(d, _mm_setr_epi8(0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12));
    const __m128i bad = _mm_or_si128(_mm_xor_si128(d, rep), _mm_and_si128(d, _mm_set1_epi32((int)0xE3E3E3E3u)));
    return _mm_testz_si128(bad, bad);
}
/* a positive normal number in every lane */
static inline __attribute__((always_inline)) int g7_posnormal(__m128i v)
{
    return !_mm_movemask_epi8(_mm_or_si128(_mm_cmpgt_epi32(_mm_set1_epi32(0x00800000), v),
                                           _mm_cmpgt_epi32(v, _mm_set1_epi32(0x7F7FFFFF))));
}

/* ---- 0x7BB4 ---- */
/* fast 1: the fast path. 0: it does not apply (nothing written). -1: a light's record was not finite; its stores
 * into the records are done, no register written: the exact path then stores the same records again (the fast path
 * runs only when the records written are apart from the arrays read). */
static inline __attribute__((always_inline)) int g7_7bb4(spu_context* ctx, const int fast)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[83]._u32[0] - g[46]._u32[0];
    if (n == 0 || n > 4096u)
        return 0;
    const __m128i m59 = g7_ld(&g[59]), m82 = g7_ld(&g[82]), m81 = g7_ld(&g[81]), m78 = g7_ld(&g[78]);
    const __m128i c64 = g7_ld(&g[64]), c104 = g7_ld(&g[104]);
    __m128i ctrl = g7_ld(&g[9]);
    if (_mm_movemask_epi8(_mm_or_si128(_mm_or_si128(_mm_or_si128(m59, m82), _mm_or_si128(m81, m78)),
                                       _mm_or_si128(_mm_or_si128(c64, c104), ctrl))))
        return 0;
    /* whole words: then the lights' words and the directions stay whole through the shuffles (ctrl is c64 or c104,
     * word by word) */
    if (fast && !(g7_wholeword(m59) & g7_wholeword(m82) & g7_wholeword(m81) & g7_wholeword(m78) &
                  g7_wholeword(c64) & g7_wholeword(c104) & g7_wholeword(ctrl)))
        return 0;
    uint8_t* ls = ctx->ls;
    const __m128i i59 = g7_sidx(m59), i82 = g7_sidx(m82), i81 = g7_sidx(m81), i78 = g7_sidx(m78);
    const __m256i ONE = g7_bc(g7_ld(&g[33])), SIGN = g7_bc(g7_ld(&g[44])), HALF = g7_bc(g7_ld(&g[72]));
    const __m256i R101 = g7_bc(g7_ld(&g[101])), R102 = g7_bc(g7_ld(&g[102])), EPS = g7_bc(g7_ld(&g[84]));
    const __m256i R93 = g7_bc(g7_ld(&g[93]));
    const __m128i R100 = g7_ld(&g[100]);
    const __m256i VX = g7_pair(g, 66, 65), VY = g7_pair(g, 62, 63), VZ = g7_pair(g, 60, 61);
    const __m256i NX = g7_pair(g, 52, 50), NY = g7_pair(g, 54, 53), NZ = g7_pair(g, 56, 55);
    const uint32_t b99 = g[99]._u32[0], b97 = g[97]._u32[0], b98 = g[98]._u32[0];
    __m256i D2 = g7_pair(g, 25, 24), RSQ = g7_pair(g, 10, 12), DX = g7_pair(g, 31, 32), DY = g7_pair(g, 28, 30),
            DZ = g7_pair(g, 26, 27);
    __m128i AW = g7_ld(&g[39]), CX = g7_ld(&g[40]), CY = g7_ld(&g[38]), CZ = g7_ld(&g[41]);
    __m128i BX = g7_ld(&g[37]), BY = g7_ld(&g[36]), BW = g7_ld(&g[34]), BZ = g7_ld(&g[35]);
    __m256i ACCX = g7_pair(g, 57, 48), ACCY = g7_pair(g, 49, 58), ACCZ = g7_pair(g, 51, 47), ACCW = g7_pair(g, 42, 45);
    __m128i R43 = g7_ld(&g[43]), R46 = g7_ld(&g[46]), R23 = g7_ld(&g[23]), R29 = g7_ld(&g[29]);
    __m256i OZ, ATTA, DC, PBX, PBY, PBZ, W;
    __m128i CG, SPL, BS, Bn;
    __m256i OX, OY, ATT;
    __m128i ctrl_n, An, Cn;
    /* the address ranges, as the lifted code masks them: reads 16 bytes a pass from each array, records 96 */
    const uint32_t o0 = g7_w0(R43), lm = SPU_LS_MASK & ~0xFu;
    const uint32_t rd[3] = { (b99 + o0) & lm, (b97 + o0) & lm, (b98 + o0) & lm };
    const uint32_t wr[2] = { g7_w0(R23) & lm, g7_w0(R29) & lm };
    int apart = 1;
    for (int i = 0; i < 3; i++) {
        if (rd[i] + 16u * n > SPU_LS_SIZE)
            apart = 0;
        for (int j = 0; j < 2; j++)
            if (wr[j] + 96u * n > SPU_LS_SIZE || (rd[i] < wr[j] + 96u * n && wr[j] < rd[i] + 16u * n))
                apart = 0;
    }
    if (fast) {
        /* the arrays read apart from the records written (a redo reads the same records); eps a positive normal
         * number (each light's d2 >= eps then: frsqest never sees a zero); every float register the loop reads finite
         * (the sums r57... are only ever addends: they need no check) */
        if (!apart || !g7_posnormal(g7_lo(EPS)))
            return 0;
        __m256i nf8 = _mm256_setzero_si256();
        nf8 = g7_nf8(nf8, VX); nf8 = g7_nf8(nf8, VY); nf8 = g7_nf8(nf8, VZ);
        nf8 = g7_nf8(nf8, NX); nf8 = g7_nf8(nf8, NY); nf8 = g7_nf8(nf8, NZ);
        nf8 = g7_nf8(nf8, D2); nf8 = g7_nf8(nf8, RSQ);
        nf8 = g7_nf8(nf8, DX); nf8 = g7_nf8(nf8, DY); nf8 = g7_nf8(nf8, DZ);
        __m128i nf = _mm_max_epu32(g7_lo(nf8), g7_hi(nf8));
        nf = g7_nf4(nf, AW); nf = g7_nf4(nf, CX); nf = g7_nf4(nf, CY); nf = g7_nf4(nf, CZ);
        nf = g7_nf4(nf, BX); nf = g7_nf4(nf, BY); nf = g7_nf4(nf, BW); nf = g7_nf4(nf, BZ);
        nf = g7_nf4(nf, g7_lo(ONE)); nf = g7_nf4(nf, g7_lo(HALF)); nf = g7_nf4(nf, g7_lo(R101));
        nf = g7_nf4(nf, g7_lo(R102)); nf = g7_nf4(nf, g7_lo(R93));
        if (g7_nf_any(nf))
            return 0;
    }
    __m128i NFL = _mm_setzero_si128();   /* the fast path: the largest exponent field of the records read */
    /* A pass finishes light k and does light k + 1's distance part, two long dependent chains (~80 cycles each:
     * three fma, the frsqest gather, fi; the attenuation's five products). One pass is more instructions than the
     * CPU's reorder window holds, so done one after the other they hardly overlap (the SPU compiler's order
     * interleaved them). When the lights' three arrays (read) and the two records (written) do not meet, light
     * k + 1's part goes first; else the lifted order (stores at r23, the reads, stores at r29).
     * The fast path's pos0-free ops (G7R_), each value's uses: T only in the compare and select into TC, and A = 1 -
     * TC (a zero T leaves A = 1 either way); DOT only as a factor of DIF's fma (whose result gets pos0); A, P and the
     * products inside T, P and ATT only as factors of products with pos0; ATT as a factor of PBX/PBY/PBZ (pos0) and
     * in ATTA = ATT &~ SIGN, so it keeps pos0 (SIGN need not be the sign bit); W as a factor of the sums' fma and the
     * addend of fa (both pos0); d2 only into frsqest/fi, and as a factor of T and into the left-behind r24/r25 -- it is
     * >= eps > 0, which pos0 never changes. */
#define G7_LIGHT_FINISH_A                                                                                         \
    do {                                                                                                          \
        const __m256i T = G7R_FM(G7R_FM(D2, RSQ), g7_bc(AW));                                                   \
        const __m256i NXv = G7X_FM(DX, RSQ), NYv = G7X_FM(DY, RSQ), NZv = G7X_FM(DZ, RSQ);                     \
        const __m256i ci = g7_bc(g7_sidx(ctrl)), cs = g7_bc(_mm_slli_epi16(ctrl, 3));                          \
        OX = g7_sh2(NXv, g7_bc(CX), ci, cs);                                                                    \
        OY = g7_sh2(NYv, g7_bc(CY), ci, cs);                                                                    \
        OZ = g7_sh2(NZv, g7_bc(CZ), ci, cs);                                                                    \
        const uint32_t a23 = g7_w0(R23);                                                                        \
        g7_lsw(ls, a23 + 0x20u, g7_lo(OZ));                                                                     \
        g7_lsw(ls, a23 + 0x00u, g7_lo(OX));                                                                     \
        g7_lsw(ls, a23 + 0x10u, g7_lo(OY));                                                                     \
        g7_lsw(ls, a23 + 0x30u, g7_hi(OX));                                                                     \
        g7_lsw(ls, a23 + 0x40u, g7_hi(OY));                                                                     \
        g7_lsw(ls, a23 + 0x50u, g7_hi(OZ));                                                                     \
        CG = _mm_cmpgt_epi32(R100, R43);                                                                        \
        SPL = _mm_shuffle_epi8(CG, i59);                                                                        \
        ctrl_n = _mm_or_si128(_mm_andnot_si128(SPL, c64), _mm_and_si128(c104, SPL));                            \
        const __m256i DOT = G7R_FMA(NZ, OZ, G7R_FMA(NY, OY, G7R_FM(NX, OX)));                                   \
        const __m256i TC = g7_selb(T, ONE, G7X_FCGT(T, ONE));                                                   \
        const __m256i A = G7R_FS(ONE, TC);                                                                      \
        const __m256i P = G7R_FM(G7R_FM(A, A), G7R_FNMS(R102, A, R101));   /* a^2 * (r101 - r102 a) */         \
        ATT = G7X_FM(G7R_FM(P, P), g7_bc(BW));                                                                  \
        const __m256i DIF = g7_andc(G7X_FMA(DOT, HALF, HALF), SIGN);                                            \
        DC = g7_selb(DIF, ONE, G7X_FCGT(DIF, ONE));                                                             \
        ATTA = g7_andc(ATT, SIGN);                                                                              \
        W = G7R_FM(ATTA, DC);                                                                                   \
    } while (0)
#define G7_LIGHT_READ                                                                                             \
    do {                                                                                                          \
        const uint32_t o43 = g7_w0(R43);                                                                        \
        An = g7_lsr(ls, b99 + o43);                                                                             \
        Bn = g7_lsr(ls, b97 + o43);                                                                             \
        Cn = g7_lsr(ls, b98 + o43);                                                                             \
        if (fast)                                                                                               \
            NFL = g7_nf4(g7_nf4(g7_nf4(NFL, An), Bn), Cn);                                                      \
    } while (0)
#define G7_LIGHT_FINISH_B                                                                                         \
    do {                                                                                                          \
        const uint32_t a29 = g7_w0(R29);                                                                        \
        PBX = G7X_FM(g7_bc(BX), ATT);                                                                           \
        PBY = G7X_FM(g7_bc(BY), ATT);                                                                           \
        PBZ = G7X_FM(g7_bc(BZ), ATT);                                                                           \
        g7_lsw(ls, a29 + 0x20u, g7_lo(PBZ));                                                                    \
        g7_lsw(ls, a29 + 0x50u, g7_hi(PBZ));                                                                    \
        g7_lsw(ls, a29 + 0x30u, g7_hi(PBX));                                                                    \
        g7_lsw(ls, a29 + 0x00u, g7_lo(PBX));                                                                    \
        g7_lsw(ls, a29 + 0x40u, g7_hi(PBY));                                                                    \
        g7_lsw(ls, a29 + 0x10u, g7_lo(PBY));                                                                    \
        ACCZ = G7X_FMA(OZ, W, ACCZ);                                                                            \
        ACCW = g7_fa(ACCW, W);                                                                                  \
        ACCX = G7X_FMA(OX, W, ACCX);                                                                            \
        ACCY = G7X_FMA(OY, W, ACCY);                                                                            \
    } while (0)
    /* light k + 1's distance part, into the _n values (then they become the current ones) */
#define G7_LIGHT_NEXT(AWn, CXn, CYn, CZn, BXn, BYn, BWn, BZn, DXn, DYn, DZn, D2n, RSQn)                           \
    do {                                                                                                          \
        AWn = _mm_shuffle_epi8(An, i78);                                                                        \
        CXn = _mm_shuffle_epi8(Cn, i59);                                                                        \
        CYn = _mm_shuffle_epi8(Cn, i82);                                                                        \
        CZn = _mm_shuffle_epi8(Cn, i81);                                                                        \
        BS = g7_lo(G7X_FM(R93, g7_bc(Bn)));                                                                     \
        BXn = _mm_shuffle_epi8(BS, i59);                                                                        \
        BYn = _mm_shuffle_epi8(BS, i82);                                                                        \
        BWn = _mm_shuffle_epi8(BS, i78);                                                                        \
        BZn = _mm_shuffle_epi8(BS, i81);                                                                        \
        DXn = G7X_FS(g7_bc(_mm_shuffle_epi8(An, i59)), VX);                                                     \
        DYn = G7X_FS(g7_bc(_mm_shuffle_epi8(An, i82)), VY);                                                     \
        DZn = G7X_FS(g7_bc(_mm_shuffle_epi8(An, i81)), VZ);                                                     \
        D2n = G7R_FMA(DZn, DZn, G7R_FMA(DYn, DYn, G7R_FMA(DXn, DXn, EPS)));                                    \
        RSQn = g7_fi(D2n, g7_frsqest(D2n));                                                                     \
    } while (0)
#define G7_LIGHT_STEP                                                                                             \
    do {                                                                                                          \
        ctrl = ctrl_n;                                                                                          \
        R46 = _mm_add_epi32(R46, _mm_set1_epi32(1));                                                            \
        R43 = _mm_add_epi32(R43, _mm_set1_epi32(16));                                                           \
        R23 = _mm_add_epi32(R23, _mm_set1_epi32(96));                                                           \
        R29 = _mm_add_epi32(R29, _mm_set1_epi32(96));                                                           \
    } while (0)
    if (fast || apart) {
        __m128i AWn, CXn, CYn, CZn, BXn, BYn, BWn, BZn;
        __m256i DXn, DYn, DZn, D2n, RSQn;
        for (uint32_t it = 0; it < n; it++) {
            G7_LIGHT_READ;
            G7_LIGHT_NEXT(AWn, CXn, CYn, CZn, BXn, BYn, BWn, BZn, DXn, DYn, DZn, D2n, RSQn);
            G7_LIGHT_FINISH_A;
            G7_LIGHT_FINISH_B;
            AW = AWn; CX = CXn; CY = CYn; CZ = CZn; BX = BXn; BY = BYn; BW = BWn; BZ = BZn;
            DX = DXn; DY = DYn; DZ = DZn; D2 = D2n; RSQ = RSQn;
            G7_LIGHT_STEP;
        }
    } else {
        for (uint32_t it = 0; it < n; it++) {
            G7_LIGHT_FINISH_A;
            G7_LIGHT_READ;
            G7_LIGHT_FINISH_B;
            G7_LIGHT_NEXT(AW, CX, CY, CZ, BX, BY, BW, BZ, DX, DY, DZ, D2, RSQ);
            G7_LIGHT_STEP;
        }
    }
#undef G7_LIGHT_FINISH_A
#undef G7_LIGHT_READ
#undef G7_LIGHT_FINISH_B
#undef G7_LIGHT_NEXT
#undef G7_LIGHT_STEP
    if (fast && g7_nf_any(NFL))
        return -1;
    /* every register the loop writes, as the lifted loop leaves it */
    g7_st(&g[2], g7_lo(ATTA)); g7_st(&g[5], g7_hi(ATTA));
    g7_st(&g[3], g7_hi(PBY)); g7_st(&g[4], g7_lo(PBY)); g7_st(&g[8], g7_hi(PBZ)); g7_st(&g[11], g7_hi(PBX));
    g7_st(&g[6], g7_lo(DC)); g7_st(&g[7], g7_hi(DC));
    g7_st(&g[9], ctrl);
    g7_st(&g[10], g7_lo(RSQ)); g7_st(&g[12], g7_hi(RSQ));
    g7_st(&g[13], g7_lo(ACCX)); g7_st(&g[57], g7_lo(ACCX)); g7_st(&g[19], g7_hi(ACCX)); g7_st(&g[48], g7_hi(ACCX));
    g7_st(&g[14], g7_lo(ACCY)); g7_st(&g[49], g7_lo(ACCY)); g7_st(&g[16], g7_hi(ACCY)); g7_st(&g[58], g7_hi(ACCY));
    g7_st(&g[21], g7_lo(ACCZ)); g7_st(&g[51], g7_lo(ACCZ)); g7_st(&g[15], g7_hi(ACCZ)); g7_st(&g[47], g7_hi(ACCZ));
    g7_st(&g[42], g7_lo(ACCW)); g7_st(&g[45], g7_hi(ACCW));
    g7_st(&g[17], _mm_cmpeq_epi32(g7_ld(&g[83]), R46));
    g7_st(&g[18], R43); g7_st(&g[43], R43);
    g7_st(&g[20], g7_hi(OZ));
    g7_st(&g[22], CG);
    g7_st(&g[23], R23); g7_st(&g[70], R23); g7_st(&g[29], R29); g7_st(&g[69], R29);
    g7_st(&g[24], g7_hi(D2)); g7_st(&g[25], g7_lo(D2));
    g7_st(&g[26], g7_lo(DZ)); g7_st(&g[27], g7_hi(DZ));
    g7_st(&g[28], g7_lo(DY)); g7_st(&g[30], g7_hi(DY));
    g7_st(&g[31], g7_lo(DX)); g7_st(&g[32], g7_hi(DX));
    g7_st(&g[34], BW); g7_st(&g[35], BZ); g7_st(&g[36], BY); g7_st(&g[37], BX);
    g7_st(&g[38], CY); g7_st(&g[39], AW); g7_st(&g[40], CX); g7_st(&g[41], CZ);
    g7_st(&g[46], R46);
    g7_st(&g[67], SPL);
    g7_st(&g[68], BS);
    g7_st(&g[71], Bn);
    return 1;
}
static __attribute__((noinline)) int gowa_73E0_7bb4(spu_context* ctx)
{
    if (__builtin_expect(*(volatile int*)&g_edge_fast != 0, 1)) {
        const int r = g7_7bb4(ctx, 1);
        if (r > 0) {
            G7_COUNT(g7_cnt_fast[0]);
            return 1;
        }
        if (r < 0) G7_COUNT(g7_cnt_redone[0]); else G7_COUNT(g7_cnt_declined[0]);
    }
    return g7_7bb4(ctx, 0);
}

/* ---- 0x7ED8 ---- */
/* fast 1: the fast path; 0: it does not apply; -1: a record read was not finite (this loop stores nothing in the
 * local store: the exact path then simply runs) */
static inline __attribute__((always_inline)) int g7_7ed8(spu_context* ctx, const int fast)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[83]._u32[0] - g[32]._u32[0];
    if (n == 0 || n > 4096u)
        return 0;
    const uint8_t* ls = ctx->ls;
    const __m256i ONE = g7_bc(g7_ld(&g[33])), SIGN = g7_bc(g7_ld(&g[44]));
    const __m256i AX = g7_pair(g, 71, 70), AY = g7_pair(g, 69, 68), AZ = g7_pair(g, 67, 64);   /* the averaged direction */
    __m256i DOT = g7_pair(g, 12, 5);                                                         /* the light before's N.L */
    __m256i KX = g7_pair(g, 56, 53), KY = g7_pair(g, 55, 52), KZ = g7_pair(g, 54, 50);       /* its colour * attenuation */
    __m256i PX = g7_pair(g, 46, 35), PY = g7_pair(g, 42, 45), PZ = g7_pair(g, 43, 34);
    __m256i MX = g7_pair(g, 39, 41), MY = g7_pair(g, 38, 40), MZ = g7_pair(g, 36, 37);
    __m128i R30 = g7_ld(&g[30]), R31 = g7_ld(&g[31]), R32 = g7_ld(&g[32]);
    __m256i S, XS, YS, ZS, nXS, nYS, nZS, pXS, pYS, pZS, qX, qY, qZ, PART, DX, DY, DZ;
    if (fast) {
        /* the float registers the loop multiplies or compares finite (the twelve sums are only ever addends of fa) */
        __m256i nf8 = _mm256_setzero_si256();
        nf8 = g7_nf8(nf8, AX); nf8 = g7_nf8(nf8, AY); nf8 = g7_nf8(nf8, AZ); nf8 = g7_nf8(nf8, DOT);
        if (g7_nf_any(g7_nf4(_mm_max_epu32(g7_lo(nf8), g7_hi(nf8)), g7_lo(ONE))))
            return 0;
    }
    __m256i NF8 = _mm256_setzero_si256();   /* the fast path: the largest exponent field of the colours and records */
    /* The fast path's pos0-free ops (G7R_): PART only as the addend of DOT's fma (whose result gets pos0). */
    for (uint32_t it = 0; it < n; it++) {
        const uint32_t a30 = g7_w0(R30), a31 = g7_w0(R31);
        DX = _mm256_set_m128i(g7_lsr(ls, a30 + 0x30u), g7_lsr(ls, a30 + 0x00u));
        DY = _mm256_set_m128i(g7_lsr(ls, a30 + 0x40u), g7_lsr(ls, a30 + 0x10u));
        DZ = _mm256_set_m128i(g7_lsr(ls, a30 + 0x50u), g7_lsr(ls, a30 + 0x20u));
        if (fast)   /* the colours this pass multiplies (the entry's, then the ones read a pass before), its records */
            NF8 = g7_nf8(g7_nf8(g7_nf8(g7_nf8(g7_nf8(g7_nf8(NF8, KX), KY), KZ), DX), DY), DZ);

        S = _mm256_and_si256(g7_selb(DOT, ONE, G7X_FCGT(DOT, ONE)), _mm256_cmpgt_epi32(DOT, _mm256_setzero_si256()));
        ZS = G7X_FM(KZ, S);
        XS = G7X_FM(KX, S);
        YS = G7X_FM(KY, S);
        nXS = _mm256_xor_si256(XS, SIGN);
        nYS = _mm256_xor_si256(YS, SIGN);
        nZS = _mm256_xor_si256(ZS, SIGN);
        pXS = g7_pos(XS); pYS = g7_pos(YS); pZS = g7_pos(ZS);
        qX = g7_pos(nXS); qY = g7_pos(nYS); qZ = g7_pos(nZS);
        PX = g7_fa(PX, pXS); PY = g7_fa(PY, pYS); PZ = g7_fa(PZ, pZS);
        MX = g7_fa(MX, qX); MY = g7_fa(MY, qY); MZ = g7_fa(MZ, qZ);

        KZ = _mm256_set_m128i(g7_lsr(ls, a31 + 0x50u), g7_lsr(ls, a31 + 0x20u));
        KX = _mm256_set_m128i(g7_lsr(ls, a31 + 0x30u), g7_lsr(ls, a31 + 0x00u));
        KY = _mm256_set_m128i(g7_lsr(ls, a31 + 0x40u), g7_lsr(ls, a31 + 0x10u));
        PART = G7X_FMA(AY, DY, G7R_FM(AX, DX));
        DOT = G7X_FMA(AZ, DZ, PART);
        R32 = _mm_add_epi32(R32, _mm_set1_epi32(1));
        R30 = _mm_add_epi32(R30, _mm_set1_epi32(96));
        R31 = _mm_add_epi32(R31, _mm_set1_epi32(96));
    }
    if (fast && g7_nf_any(_mm_max_epu32(g7_lo(NF8), g7_hi(NF8))))
        return -1;
    /* every register the loop writes, as the lifted loop leaves it */
    g7_st(&g[46], g7_lo(PX)); g7_st(&g[35], g7_hi(PX)); g7_st(&g[4], g7_hi(PX));
    g7_st(&g[42], g7_lo(PY)); g7_st(&g[3], g7_lo(PY)); g7_st(&g[45], g7_hi(PY)); g7_st(&g[2], g7_hi(PY));
    g7_st(&g[43], g7_lo(PZ)); g7_st(&g[7], g7_lo(PZ)); g7_st(&g[34], g7_hi(PZ)); g7_st(&g[25], g7_hi(PZ));
    g7_st(&g[39], g7_lo(MX)); g7_st(&g[24], g7_lo(MX)); g7_st(&g[41], g7_hi(MX)); g7_st(&g[15], g7_hi(MX));
    g7_st(&g[38], g7_lo(MY)); g7_st(&g[23], g7_lo(MY)); g7_st(&g[40], g7_hi(MY)); g7_st(&g[17], g7_hi(MY));
    g7_st(&g[36], g7_lo(MZ)); g7_st(&g[19], g7_lo(MZ)); g7_st(&g[37], g7_hi(MZ)); g7_st(&g[22], g7_hi(MZ));
    g7_st(&g[12], g7_lo(DOT)); g7_st(&g[5], g7_hi(DOT));
    g7_st(&g[29], g7_lo(PART)); g7_st(&g[65], g7_hi(PART));
    g7_st(&g[56], g7_lo(KX)); g7_st(&g[53], g7_hi(KX));
    g7_st(&g[55], g7_lo(KY)); g7_st(&g[52], g7_hi(KY));
    g7_st(&g[54], g7_lo(KZ)); g7_st(&g[50], g7_hi(KZ));
    g7_st(&g[27], g7_lo(DY)); g7_st(&g[28], g7_hi(DY));
    g7_st(&g[66], g7_lo(DZ)); g7_st(&g[63], g7_hi(DZ));
    g7_st(&g[6], g7_lo(qX)); g7_st(&g[20], g7_hi(qX));
    g7_st(&g[9], g7_lo(qY)); g7_st(&g[16], g7_hi(qY));
    g7_st(&g[21], g7_lo(qZ)); g7_st(&g[18], g7_hi(qZ));
    g7_st(&g[14], g7_hi(pYS)); g7_st(&g[26], g7_hi(pZS));
    g7_st(&g[8], g7_hi(ZS));
    g7_st(&g[10], g7_lo(nZS)); g7_st(&g[11], g7_hi(nXS)); g7_st(&g[13], g7_hi(nZS));
    g7_st(&g[30], R30); g7_st(&g[61], R30); g7_st(&g[31], R31); g7_st(&g[62], R31);
    g7_st(&g[32], R32);
    g7_st(&g[58], _mm_cmpeq_epi32(g7_ld(&g[83]), R32));
    return 1;
}
static __attribute__((noinline)) int gowa_73E0_7ed8(spu_context* ctx)
{
    if (__builtin_expect(*(volatile int*)&g_edge_fast != 0, 1)) {
        const int r = g7_7ed8(ctx, 1);
        if (r > 0) {
            G7_COUNT(g7_cnt_fast[1]);
            return 1;
        }
        if (r < 0) G7_COUNT(g7_cnt_redone[1]); else G7_COUNT(g7_cnt_declined[1]);
    }
    return g7_7ed8(ctx, 0);
}

#else
static inline int gowa_73E0_7bb4(spu_context* ctx) { (void)ctx; return 0; }
static inline int gowa_73E0_7ed8(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
