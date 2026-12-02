/* Eight-lane table lookups without a gather (v00.30), for the natives' frest/frsqest tables (spu_helpers.h's
 * spu_frest_fraction_lut[32], spu_frsqest_fraction_lut[64]) and otavix's pl752_lut[64].
 * On Zen 2 (the PS5) vpgatherdd is microcoded: tens of uops and ~20 cycles a ymm, and the decoder waits on its
 * microcode. Here: vpermd over each 8-entry row of the table (the table as vpermd's memory operand: no registers
 * held) and a blend tree on the index's bits 3..5 -- the same values as _mm256_i32gather_epi32(t, idx, 4) for every
 * index below the table's size (vpermd reads an index's bits 0..2; the blends pick the row by bits 3..5).
 * GOWA_EDGE_VPERM=0 in the environment: the gathers, for an A/B. tests/test_edge_lut.c checks both forms agree. */
#ifndef GOWA_EDGE_LUT_H
#define GOWA_EDGE_LUT_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include <immintrin.h>
#include <stdint.h>
#include <stdlib.h>

#if defined(_MSC_VER)
#define EDGE_LUT_ONE __declspec(selectany)
#else
#define EDGE_LUT_ONE __attribute__((weak))
#endif
/* -1 until read: 1 vpermd (the default), 0 the gathers. One variable for every module that includes this. */
EDGE_LUT_ONE int g_edge_vperm = -1;
static inline __attribute__((always_inline)) int edge_vperm_on(void)
{
    int v = g_edge_vperm;
    if (__builtin_expect(v < 0, 0)) {
        const char* e = getenv("GOWA_EDGE_VPERM");
        v = !(e && e[0] == '0');
        g_edge_vperm = v;
    }
    return v;
}
static inline __attribute__((always_inline)) __m256i edge_lut_row(const uint32_t* t, __m256i idx)
{
    return _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)t), idx);
}
/* b where the sign bit of the lane of m is set, else a */
static inline __attribute__((always_inline)) __m256i edge_lut_pick(__m256i a, __m256i b, __m256i m)
{
    return _mm256_castps_si256(_mm256_blendv_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), _mm256_castsi256_ps(m)));
}
/* t[idx] for idx in 0..31 */
static inline __attribute__((always_inline)) __m256i edge_lut32(const uint32_t* t, __m256i idx)
{
#if defined(GOWA_AVX2_EMU)   /* the Jaguar: eight loads (gowa_avx2_emu.h) beat eight emulated vpermd rows */
    return _mm256_i32gather_epi32((const int*)t, idx, 4);
#endif
    if (!edge_vperm_on())
        return _mm256_i32gather_epi32((const int*)t, idx, 4);
    const __m256i b3 = _mm256_slli_epi32(idx, 28), b4 = _mm256_slli_epi32(idx, 27);
    const __m256i r01 = edge_lut_pick(edge_lut_row(t, idx), edge_lut_row(t + 8, idx), b3);
    const __m256i r23 = edge_lut_pick(edge_lut_row(t + 16, idx), edge_lut_row(t + 24, idx), b3);
    return edge_lut_pick(r01, r23, b4);
}
/* t[idx] for idx in 0..63 */
static inline __attribute__((always_inline)) __m256i edge_lut64(const uint32_t* t, __m256i idx)
{
#if defined(GOWA_AVX2_EMU)   /* the Jaguar: eight loads (gowa_avx2_emu.h) beat eight emulated vpermd rows */
    return _mm256_i32gather_epi32((const int*)t, idx, 4);
#endif
    if (!edge_vperm_on())
        return _mm256_i32gather_epi32((const int*)t, idx, 4);
    const __m256i b3 = _mm256_slli_epi32(idx, 28), b4 = _mm256_slli_epi32(idx, 27), b5 = _mm256_slli_epi32(idx, 26);
    const __m256i r01 = edge_lut_pick(edge_lut_row(t, idx), edge_lut_row(t + 8, idx), b3);
    const __m256i r23 = edge_lut_pick(edge_lut_row(t + 16, idx), edge_lut_row(t + 24, idx), b3);
    const __m256i r45 = edge_lut_pick(edge_lut_row(t + 32, idx), edge_lut_row(t + 40, idx), b3);
    const __m256i r67 = edge_lut_pick(edge_lut_row(t + 48, idx), edge_lut_row(t + 56, idx), b3);
    return edge_lut_pick(edge_lut_pick(r01, r23, b4), edge_lut_pick(r45, r67, b4), b5);
}
#endif
