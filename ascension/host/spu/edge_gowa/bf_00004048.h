/* jobmod_bf8bf67dc387_e6978, function 0x4048: its loop (0x40A8, with the test at 0x40A0), every pass but the last,
 * ours (v00.35). A pass tests a box (corners r16 and r17, origin r18) against the five planes of the 96-byte record at
 * r15: for each plane P (the record's first five quadwords) d = selb(r16, r17, fsm(P)) - r18 (for the fifth plane the
 * sixth quadword rotated by 12 bytes instead of r18), e = d * P, S = (e + rot4 e) + rot8 e (word rotations); the five
 * S ORed, the loop goes on while word 1 of that has its sign set and r19 + 1 < r21 (unsigned); r15 += 96, r19 += 1 a
 * pass. Nothing is stored; the pass that leaves the loop is the last one.
 * The hook (tools/edge_hooks.py, "depois_rotulo" at loc_000040A8) runs this at every arrival at the pass: it does the
 * passes while the loop goes on after them and leaves the state at the arrival of the last one (r15 and r19 moved on;
 * the lifted last pass writes every other register the block writes, all of it straight-line code).
 * Only S.w1 steers the loop: S.w1 = (e1 + e2) + e3, ej = dj * P.wj, dj = (fsm bit 3 - j ? r17 : r16).wj - r18.wj (the
 * fifth plane: minus the sixth quadword's word j - 1). So a pass here is the five planes side by side (AVX2, plane i in
 * word i: the records' quadwords transposed), three selects, three subtracts, three multiplies, two adds. The lifted
 * ops are the one SSE op each in the SPU float mode (round to zero, FTZ, DAZ) plus +0.0 (spu_helpers.h's fast path
 * under SPU_XFLOAT_RESULT_CHECK) unless the result's |r| >= 0x7F7FFFFF; with every word these depend on below 2^60 (the
 * planes' words 1..3, the sixth quadword's words 0..2, r16..r18's words 1..3; a pass with another one is not done here)
 * no result comes near that, the lifted code takes the fast path, and the plain SSE ops here give the same values but
 * for the sign of a zero (the +0.0s): so the test is S < 0 (the lifted S, +0 for a zero, has its sign set exactly then).
 * Words of the planes and boxes nothing depends on (word 0, fsm's mask, and the rest) can be anything. Stops too at a
 * pending SPU interrupt and after 0x10000 passes.
 * tests/test_bf_4048.c checks it against the lifted function (copied out of the lift by tests/gen_ref_r2.py), every
 * register and the whole local store (tests/run_bf_4048.sh). At the user's save (v00.34) the loop was 70 of 0x4048's 78
 * samples. */
#ifndef GOWA_BF_00004048_H
#define GOWA_BF_00004048_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include <stdint.h>

#if defined(GOWA_AVX2) && defined(SPU_ASSUME_SPU_FP) && defined(SPU_XFLOAT_RESULT_CHECK) && \
    !defined(SPU_XFLOAT_APPROX) && SPU_H2
#include <immintrin.h>
#ifndef BF_4048_CAP
#define BF_4048_CAP 0x10000u
#endif
#define BF_INL static inline __attribute__((always_inline))
#ifdef BF_TEST_COUNT   /* the tests count the exits: 0 box words big, 1 count ends, 2 big words, 3 planes end, 4 cap/irq */
static long bf_cnt[5];
#define BF_COUNT(k) (bf_cnt[k]++)
#else
#define BF_COUNT(k) ((void)0)
#endif
/* (|x| << 1) for |x| = 2^60 */
#define BF_BIG ((int)0xBB000000u)
BF_INL __m256 bf_bcw(__m128i v, int w)   /* word w of v in every word */
{
    switch (w) {
    case 1: return _mm256_castsi256_ps(_mm256_broadcastd_epi32(_mm_shuffle_epi32(v, 0x55)));
    case 2: return _mm256_castsi256_ps(_mm256_broadcastd_epi32(_mm_shuffle_epi32(v, 0xAA)));
    default: return _mm256_castsi256_ps(_mm256_broadcastd_epi32(_mm_shuffle_epi32(v, 0xFF)));
    }
}
/* two quadwords of the local store as one ymm, words as spu_xls_read gives them */
BF_INL __m256i bf_ld2(const uint8_t* ls, uint32_t lo, uint32_t hi)
{
    const __m256i x = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)&ls[lo])),
                                              _mm_loadu_si128((const __m128i*)&ls[hi]), 1);
    return _mm256_shuffle_epi8(x, _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12,
                                                   3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12));
}
static int bf_4048_40a8(spu_context* ctx)
{
    if (SPU_X_IRQ(ctx))
        return 0;
    u128* g = ctx->gpr;
    const uint8_t* ls = ctx->ls;
    const __m128i lo = _mm_load_si128((const __m128i*)&g[16]), hi = _mm_load_si128((const __m128i*)&g[17]);
    const __m128i o = _mm_load_si128((const __m128i*)&g[18]);
    {   /* the boxes' words 1..3 below 2^60, or the lifted code does it all */
        const __m128i m = _mm_and_si128(_mm_max_epu32(_mm_max_epu32(_mm_add_epi32(lo, lo), _mm_add_epi32(hi, hi)),
                                                      _mm_add_epi32(o, o)), _mm_setr_epi32(0, -1, -1, -1));
        const __m128i big = _mm_cmpeq_epi32(_mm_max_epu32(m, _mm_set1_epi32(BF_BIG)), m);
        if (!_mm_testz_si128(big, big)) {
            BF_COUNT(0);
            return 0;
        }
    }
    const __m256 lox = bf_bcw(lo, 1), loy = bf_bcw(lo, 2), loz = bf_bcw(lo, 3);
    const __m256 hix = bf_bcw(hi, 1), hiy = bf_bcw(hi, 2), hiz = bf_bcw(hi, 3);
    const __m256i ox = _mm256_castps_si256(bf_bcw(o, 1)), oy = _mm256_castps_si256(bf_bcw(o, 2));
    const __m256i oz = _mm256_castps_si256(bf_bcw(o, 3));
    /* the words a pass depends on: rows [P0|P4], [P2|P0], [P3|P0] words 1..3 and 5..7; [P1|P5] words 1..6 */
    const __m256i wa = _mm256_setr_epi32(0, -1, -1, -1, 0, -1, -1, -1), wb = _mm256_setr_epi32(0, -1, -1, -1, -1, -1, -1, 0);
    const __m256i k = _mm256_set1_epi32(BF_BIG);
    const uint32_t r21 = g[21]._u32[0], r19 = g[19]._u32[0];
    uint32_t a = g[15]._u32[0], n = 0;
    for (;;) {
        if (!(r21 > r19 + n + 1u)) {
            BF_COUNT(1);
            break;   /* the test at 0x40A0 after this pass leaves the loop: the last pass */
        }
        const uint32_t b = a & (SPU_LS_MASK & ~0xFu);
        __m256i r0, r1, r2, r3;
        if (__builtin_expect(b <= SPU_LS_SIZE - 0x60u, 1)) {
            r0 = bf_ld2(ls, b, b + 0x40u);
            r1 = bf_ld2(ls, b + 0x10u, b + 0x50u);
            r2 = bf_ld2(ls, b + 0x20u, b);
            r3 = bf_ld2(ls, b + 0x30u, b);
        } else {   /* the record wraps around the local store's end */
            const uint32_t m = SPU_LS_MASK & ~0xFu;
            r0 = bf_ld2(ls, b, (a + 0x40u) & m);
            r1 = bf_ld2(ls, (a + 0x10u) & m, (a + 0x50u) & m);
            r2 = bf_ld2(ls, (a + 0x20u) & m, b);
            r3 = bf_ld2(ls, (a + 0x30u) & m, b);
        }
        {
            const __m256i ma = _mm256_and_si256(_mm256_max_epu32(_mm256_max_epu32(_mm256_add_epi32(r0, r0),
                                                                                   _mm256_add_epi32(r2, r2)),
                                                                  _mm256_add_epi32(r3, r3)), wa);
            const __m256i m = _mm256_max_epu32(ma, _mm256_and_si256(_mm256_add_epi32(r1, r1), wb));
            const __m256i big = _mm256_cmpeq_epi32(_mm256_max_epu32(m, k), m);
            if (!_mm256_testz_si256(big, big)) {
                BF_COUNT(2);
                break;   /* a word at or above 2^60: the lifted code does this pass */
            }
        }
        /* transposed: cJ word i = plane i's word J (i < 5); c0..c2 word 5 = the sixth quadword's words 0..2 */
        const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1);
        const __m256i t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
        const __m256i c0 = _mm256_unpacklo_epi64(t0, t2), c1 = _mm256_unpackhi_epi64(t0, t2);
        const __m256i c2 = _mm256_unpacklo_epi64(t1, t3), c3 = _mm256_unpackhi_epi64(t1, t3);
        /* fsm: word 1 <- bit 2, word 2 <- bit 1, word 3 <- bit 0 (to the sign bit, for blendv) */
        const __m256 vx = _mm256_blendv_ps(lox, hix, _mm256_castsi256_ps(_mm256_slli_epi32(c0, 29)));
        const __m256 vy = _mm256_blendv_ps(loy, hiy, _mm256_castsi256_ps(_mm256_slli_epi32(c0, 30)));
        const __m256 vz = _mm256_blendv_ps(loz, hiz, _mm256_castsi256_ps(_mm256_slli_epi32(c0, 31)));
        /* the origin: r18's word j, for the fifth plane (word 4) the sixth quadword's word j - 1 */
        const __m256 px = _mm256_castsi256_ps(_mm256_blend_epi32(ox, _mm256_shuffle_epi32(c0, 0x55), 0xF0));
        const __m256 py = _mm256_castsi256_ps(_mm256_blend_epi32(oy, _mm256_shuffle_epi32(c1, 0x55), 0xF0));
        const __m256 pz = _mm256_castsi256_ps(_mm256_blend_epi32(oz, _mm256_shuffle_epi32(c2, 0x55), 0xF0));
        const __m256 ex = _mm256_mul_ps(_mm256_sub_ps(vx, px), _mm256_castsi256_ps(c1));
        const __m256 ey = _mm256_mul_ps(_mm256_sub_ps(vy, py), _mm256_castsi256_ps(c2));
        const __m256 ez = _mm256_mul_ps(_mm256_sub_ps(vz, pz), _mm256_castsi256_ps(c3));
        const __m256 s = _mm256_add_ps(_mm256_add_ps(ex, ey), ez);
        if (!(_mm256_movemask_ps(_mm256_cmp_ps(s, _mm256_setzero_ps(), _CMP_LT_OQ)) & 0x1F)) {
            BF_COUNT(3);
            break;   /* no plane's S.w1 negative: r5 != 0, this pass leaves the loop (the last pass) */
        }
        a += 96u;
        if (++n >= (uint32_t)(BF_4048_CAP) || SPU_X_IRQ(ctx)) {
            BF_COUNT(4);
            break;
        }
    }
    if (!n)
        return 0;
    _mm_store_si128((__m128i*)&g[19], _mm_add_epi32(_mm_load_si128((const __m128i*)&g[19]), _mm_set1_epi32((int)n)));
    _mm_store_si128((__m128i*)&g[15], _mm_add_epi32(_mm_load_si128((const __m128i*)&g[15]), _mm_set1_epi32((int)(96u * n))));
    return 1;
}
#else
static int bf_4048_40a8(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
