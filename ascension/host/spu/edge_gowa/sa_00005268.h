/* jobmod_31107645db58_e16A80 (SCREAM "aux", the audio mixer's job), function 0x5268: its loop (body 0x536C, test
 * 0x5584), every pass but the last, ours (v00.34). Each pass takes one quadword (four samples) from each of four
 * buffers and raises it to a power through the logarithm, in the module's own polynomials:
 *   x: m = (x & r34) | r23 (the mantissa as a number in [1, 2)), e = (x & r38) >> 23;
 *   log2 x ~ L = fma(fma(fma(m, r33, r32), m, r31), m - r23, float(e - r37));
 *   y = fma(L, r35, r26); y2 = (r20 > y) ^ r25 ? r20 : y; z = y2 * r24; w = z > r22 ? z : r22;
 *   i = (int)w; fl = r20 > w ? i - r36 : i (the floor); f = w - float(fl);
 *   out = fma(fma(fma(f, r30, r29), f, r28), f, r27) * bits((fl + 127) << 23)   (2^f * 2^fl)
 * and stores it in place of x's buffer's twin (r45, r42, r40, r48 against r46, r43, r41, r47, all + r21, at r19). The
 * pass also adds r49 to r39 and the test at 0x5584 adds r44 to r21 and goes on while r50 > r39 (unsigned, word 0).
 * The hook (tools/edge_hooks.py, "depois_rotulo" at loc_00005584) runs this at every arrival at the test: it does the
 * passes while another one follows, two of the four quadwords to an AVX2 instruction and two passes at a time (the
 * second one's loads before the first one's stores only where they read no line the first one stores), and leaves
 * the state at the test of the last one (r39 and r21 moved on, nothing else: the lifted last pass writes every other
 * register the body writes).
 * Each op gives the lifted op's bits, lane for lane (the module is lifted with SPU_XFLOAT_RESULT_CHECK): fma/fm/fs are
 * the one FMA/AVX op in the SPU float mode (round to zero, FTZ, DAZ), as spu_helpers.h's fast path, whose result the
 * lifted op keeps unless |r| >= 0x7F7FFFFF; this keeps the largest |r| of the pass and stores nothing of a pass with
 * such a result: it stops before that pass and the lifted code does it with its exact ops (then the hook runs again at
 * the next test). The lifted ops add +0.0 to every result (no -0): here only the stored product gets it, as the sign
 * of a zero changes nothing on the way there -- every other float result goes only into float ops (a zero operand's
 * sign changes at most the sign of a zero result), compares (-0 == +0) and cflts (0 either way). csflt is cvtdq2ps (in
 * round to zero, as spu_csflt); fcgt is the ordered float compare, which orders finite floats as spu_fcgt's integer
 * keys do under DAZ (a denormal is 0, -0 == +0): its operands are checked results or r20/r22, and the native declines
 * if a lane of r20 or r22 has exponent 255; cflts truncates (cvttps) with spu_cflts' saturation (a finite w only:
 * a checked result or r22). Loads and stores go in the lifted order. Stops too at a pending SPU interrupt (the lifted
 * back edge takes it) and after 0x10000 passes. tests/test_sa_5268.c checks it against the lifted function (copied out
 * of the lift), every register and the whole local store. Needs AVX2 + FMA (the PS5); elsewhere 0 (the lifted loop). */
#ifndef GOWA_SA_00005268_H
#define GOWA_SA_00005268_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include <string.h>
#include <stdint.h>

#if defined(GOWA_AVX2) && defined(GOWA_FMA) && defined(SPU_ASSUME_SPU_FP) && defined(SPU_XFLOAT_RESULT_CHECK) && \
    !defined(SPU_XFLOAT_APPROX) && SPU_H2
#include <immintrin.h>
#define SA_INL static inline __attribute__((always_inline))
#ifndef SA_5268_CAP
#define SA_5268_CAP 0x10000u
#endif
SA_INL __m256i sa_bc(const u128* r) { return _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)r)); }
SA_INL __m256 sa_f(__m256i x) { return _mm256_castsi256_ps(x); }
SA_INL __m256i sa_i(__m256 x) { return _mm256_castps_si256(x); }
/* the result test (spu__xs_finite4) kept in *acc as the largest |r| << 1 (unsigned max) */
SA_INL __m256 sa_chk(__m256 r, __m256i* acc)
{
    const __m256i b = sa_i(r);
    *acc = _mm256_max_epu32(*acc, _mm256_add_epi32(b, b));
    return r;
}
/* some lane's |result| >= 0x7F7FFFFF: (|r| << 1) >= 0xFEFFFFFE */
SA_INL int sa_bad(__m256i acc)
{
    const __m256i k = _mm256_set1_epi32((int)0xFEFFFFFEu);
    return !_mm256_testz_si256(_mm256_cmpeq_epi32(_mm256_max_epu32(acc, k), acc), _mm256_set1_epi32(-1));
}
/* the local store as the lifted code reaches it (spu_xls_read/write: 16-byte aligned, words big-endian) */
#define SA_BSWAP _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)
SA_INL __m128i sa_lsr(const uint8_t* ls, uint32_t a)
{
    return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ls[a & (SPU_LS_MASK & ~0xFu)]), SA_BSWAP);
}
SA_INL void sa_lsw(uint8_t* ls, uint32_t a, __m128i v)
{
    _mm_storeu_si128((__m128i*)&ls[a & (SPU_LS_MASK & ~0xFu)], _mm_shuffle_epi8(v, SA_BSWAP));
}
typedef struct {
    __m256i r34, r38, r23, n23, r37, r36, r25;
    __m256 r33, r32, r31, r35, r26, r20, r24, r22, r30, r29, r28, r27;
} sa_5268_k;
/* one chain (a quadword of samples) in each half: the lifted statements of one buffer, in their order */
SA_INL __m256i sa_5268_chain(__m256i x, const sa_5268_k* K, __m256i* acc)
{
    const __m256i mi = _mm256_or_si256(_mm256_and_si256(x, K->r34), K->r23);           /* and, or */
    const __m256 m = _mm256_castsi256_ps(mi);
    const __m256i e = _mm256_srli_epi32(_mm256_and_si256(x, K->r38), 23);               /* and, rotmi -23 */
    const __m256 t1 = sa_chk(_mm256_fmadd_ps(m, K->r33, K->r32), acc);
    const __m256 ef = _mm256_cvtepi32_ps(_mm256_sub_epi32(e, K->r37));                  /* sf r37, e; csflt 155 */
    const __m256 t2 = sa_chk(_mm256_fmadd_ps(t1, m, K->r31), acc);
    const __m256 m1 = sa_chk(_mm256_add_ps(m, sa_f(K->n23)), acc);                     /* fs m, r23 */
    const __m256 l = sa_chk(_mm256_fmadd_ps(t2, m1, ef), acc);
    const __m256 y = sa_chk(_mm256_fmadd_ps(l, K->r35, K->r26), acc);
    const __m256i c2 = _mm256_xor_si256(K->r25, sa_i(_mm256_cmp_ps(K->r20, y, _CMP_GT_OQ)));   /* fcgt r20, y */
    const __m256i y2 = _mm256_or_si256(_mm256_andnot_si256(c2, sa_i(y)), _mm256_and_si256(sa_i(K->r20), c2));   /* selb */
    const __m256 z = sa_chk(_mm256_mul_ps(sa_f(y2), K->r24), acc);
    const __m256 w = _mm256_blendv_ps(K->r22, z, _mm256_cmp_ps(z, K->r22, _CMP_GT_OQ));     /* fcgt z, r22; selb */
    __m256i i = _mm256_cvttps_epi32(w);                                                   /* cflts 173 */
    i = _mm256_xor_si256(i, _mm256_andnot_si256(_mm256_srai_epi32(sa_i(w), 31),
                                                _mm256_cmpeq_epi32(i, _mm256_set1_epi32((int)0x80000000u))));
    const __m256i fl = sa_i(_mm256_blendv_ps(sa_f(i), sa_f(_mm256_sub_epi32(i, K->r36)),
                                             _mm256_cmp_ps(K->r20, w, _CMP_GT_OQ)));   /* fcgt r20, w; sf r36, i; selb */
    const __m256 f = sa_chk(_mm256_add_ps(w, sa_f(_mm256_xor_si256(sa_i(_mm256_cvtepi32_ps(fl)),
                                                                       _mm256_set1_epi32((int)0x80000000u)))), acc);   /* fs */
    const __m256 sc = sa_f(_mm256_slli_epi32(_mm256_add_epi32(fl, _mm256_set1_epi32(127)), 23));   /* ai 127, shli 23 */
    const __m256 p1 = sa_chk(_mm256_fmadd_ps(f, K->r30, K->r29), acc);
    const __m256 p2 = sa_chk(_mm256_fmadd_ps(p1, f, K->r28), acc);
    const __m256 p3 = sa_chk(_mm256_fmadd_ps(p2, f, K->r27), acc);
    return sa_i(_mm256_add_ps(sa_chk(_mm256_mul_ps(p3, sc), acc), _mm256_setzero_ps()));   /* fm, +0.0 */
}
static int sa_5268_5584(spu_context* ctx)
{
    if (SPU_X_IRQ(ctx))
        return 0;
    u128* g = ctx->gpr;
    const uint32_t r50 = g[50]._u32[0];
    __m128i v39 = _mm_load_si128((const __m128i*)&g[39]), v21 = _mm_load_si128((const __m128i*)&g[21]);
    const __m128i v49 = _mm_load_si128((const __m128i*)&g[49]), v44 = _mm_load_si128((const __m128i*)&g[44]);
    /* a pass runs while r50 > r39; it is not the last while r50 > r39 + r49 after it */
    if (!(r50 > (uint32_t)_mm_cvtsi128_si32(v39)) || !(r50 > (uint32_t)_mm_cvtsi128_si32(_mm_add_epi32(v39, v49))))
        return 0;
    /* the compares take r20 and r22 as floats: not with an exponent-255 lane (the lifted fcgt orders those by their
     * integer keys) */
    {
        const __m128i e = _mm_set1_epi32(0x7F800000);
        const __m128i x20 = _mm_and_si128(_mm_load_si128((const __m128i*)&g[20]), e);
        const __m128i x22 = _mm_and_si128(_mm_load_si128((const __m128i*)&g[22]), e);
        if (_mm_movemask_epi8(_mm_or_si128(_mm_cmpeq_epi32(x20, e), _mm_cmpeq_epi32(x22, e))))
            return 0;
    }
    sa_5268_k K;
    K.r34 = sa_bc(&g[34]); K.r38 = sa_bc(&g[38]); K.r23 = sa_bc(&g[23]); K.r37 = sa_bc(&g[37]); K.r36 = sa_bc(&g[36]);
    K.r25 = sa_bc(&g[25]); K.n23 = _mm256_xor_si256(K.r23, _mm256_set1_epi32((int)0x80000000u));
    K.r33 = sa_f(sa_bc(&g[33])); K.r32 = sa_f(sa_bc(&g[32])); K.r31 = sa_f(sa_bc(&g[31])); K.r35 = sa_f(sa_bc(&g[35]));
    K.r26 = sa_f(sa_bc(&g[26])); K.r20 = sa_f(sa_bc(&g[20])); K.r24 = sa_f(sa_bc(&g[24])); K.r22 = sa_f(sa_bc(&g[22]));
    K.r30 = sa_f(sa_bc(&g[30])); K.r29 = sa_f(sa_bc(&g[29])); K.r28 = sa_f(sa_bc(&g[28])); K.r27 = sa_f(sa_bc(&g[27]));
    const uint32_t b19 = g[19]._u32[0];
    const uint32_t ia = g[46]._u32[0], ib = g[43]._u32[0], ic = g[41]._u32[0], id = g[47]._u32[0];
    const uint32_t oa = g[45]._u32[0], ob = g[42]._u32[0], oc = g[40]._u32[0], od = g[48]._u32[0];
    uint8_t* ls = ctx->ls;
    const uint32_t L = SPU_LS_MASK & ~0xFu;
    uint32_t n = 0;
    for (;;) {
        /* pass A at (v39, v21); pass B after it, done with it when it is not the last either, the cap allows it and
         * none of its loads reads a line A stores (the lifted order: B's loads see A's stores) */
        const __m128i n39 = _mm_add_epi32(v39, v49), n21 = _mm_add_epi32(v21, v44);
        if (!(r50 > (uint32_t)_mm_cvtsi128_si32(v39)) || !(r50 > (uint32_t)_mm_cvtsi128_si32(n39)))
            break;   /* no pass, or the last one: the lifted code */
        const __m128i m39 = _mm_add_epi32(n39, v49), m21 = _mm_add_epi32(n21, v44);
        const uint32_t o = (uint32_t)_mm_cvtsi128_si32(n21), p = (uint32_t)_mm_cvtsi128_si32(m21);
        const uint32_t sa = (b19 + (oa + o)) & L, sb = (b19 + (ob + o)) & L, sc = (b19 + (oc + o)) & L, sd = (b19 + (od + o)) & L;
        const uint32_t la = (b19 + (ia + p)) & L, lb = (b19 + (ib + p)) & L, lc = (b19 + (ic + p)) & L, ld = (b19 + (id + p)) & L;
#define SA_HIT(x) ((x) == sa || (x) == sb || (x) == sc || (x) == sd)
        const int two = r50 > (uint32_t)_mm_cvtsi128_si32(m39) && n + 2u <= (uint32_t)(SA_5268_CAP) &&
                        !SA_HIT(la) && !SA_HIT(lb) && !SA_HIT(lc) && !SA_HIT(ld);
#undef SA_HIT
        const __m256i x01 = _mm256_set_m128i(sa_lsr(ls, b19 + (ib + o)), sa_lsr(ls, b19 + (ia + o)));
        const __m256i x23 = _mm256_set_m128i(sa_lsr(ls, b19 + (id + o)), sa_lsr(ls, b19 + (ic + o)));
        __m256i acc = _mm256_setzero_si256(), accb = _mm256_setzero_si256();
        const __m256i y01 = sa_5268_chain(x01, &K, &acc);
        const __m256i y23 = sa_5268_chain(x23, &K, &acc);
        __m256i z01 = _mm256_setzero_si256(), z23 = _mm256_setzero_si256();
        if (two) {   /* B's four chains alongside A's: independent work for the FMA pipes */
            const __m256i w01 = _mm256_set_m128i(sa_lsr(ls, lb), sa_lsr(ls, la));
            const __m256i w23 = _mm256_set_m128i(sa_lsr(ls, ld), sa_lsr(ls, lc));
            z01 = sa_5268_chain(w01, &K, &accb);
            z23 = sa_5268_chain(w23, &K, &accb);
        }
        if (sa_bad(acc))
            break;   /* a suspect result: the lifted code does this pass with its exact ops */
        sa_lsw(ls, sa, _mm256_castsi256_si128(y01));
        sa_lsw(ls, sb, _mm256_extracti128_si256(y01, 1));
        sa_lsw(ls, sc, _mm256_castsi256_si128(y23));
        sa_lsw(ls, sd, _mm256_extracti128_si256(y23, 1));
        v39 = n39;
        v21 = n21;
        n++;
        if (two) {
            if (sa_bad(accb))
                break;
            const uint32_t q = (uint32_t)_mm_cvtsi128_si32(m21);
            sa_lsw(ls, b19 + (oa + q), _mm256_castsi256_si128(z01));
            sa_lsw(ls, b19 + (ob + q), _mm256_extracti128_si256(z01, 1));
            sa_lsw(ls, b19 + (oc + q), _mm256_castsi256_si128(z23));
            sa_lsw(ls, b19 + (od + q), _mm256_extracti128_si256(z23, 1));
            v39 = m39;
            v21 = m21;
            n++;
        }
        if (n >= (uint32_t)(SA_5268_CAP) || SPU_X_IRQ(ctx))
            break;
    }
    if (!n)
        return 0;
    _mm_store_si128((__m128i*)&g[39], v39);
    _mm_store_si128((__m128i*)&g[21], v21);
    return 1;
}
#else
static int sa_5268_5584(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
