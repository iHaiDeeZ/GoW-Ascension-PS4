/* The AVX2 and FMA3 intrinsics the SPU natives use, on a CPU that has AVX but neither (the PS4's Jaguar,
 * -march=btver2: AVX, F16C, MOVBE, no AVX2, no FMA). PS4 v00.22.
 *
 * Each native header includes this before its "AVX2 + FMA" guard and tests GOWA_AVX2 / GOWA_FMA instead of
 * __AVX2__ / __FMA__. With AVX2 and FMA3 (the PS5, the PC) nothing changes: GOWA_AVX2/GOWA_FMA are the compiler's
 * own and no intrinsic is touched. On the Jaguar (GOWA_AVX2_EMU) every AVX2/FMA intrinsic the natives use is
 * redefined (a macro onto gowa_*) as the same lane arithmetic in two 128-bit halves (SSE4.1), AVX1's 256-bit float
 * forms where they are the same bits (vandps for vpand, vpermilps for vpshufd, vblendps for vpblendd), a scalar
 * loop for the gathers and the variable shifts. The Jaguar runs 256-bit operations as two 128-bit halves anyway,
 * and the compiler folds the insert/extract pairs between consecutive operations.
 *
 * FMA (GOWA_FMA_EMU): a*b+c as RPCS3's fma32x4 and the lifted code's spu__xs_fma_dbl on this CPU: the product of
 * two floats is exact in double (24 + 24 bits), the sum is rounded once to double and once more to float, in the
 * MXCSR's rounding mode. Under round-to-zero (the SPU float mode every native here runs in: SPU_SX_RZ,
 * SPU_ASSUME_SPU_FP) truncating twice is truncating once, so the result is the fused one bit for bit; DAZ makes
 * cvtps2pd read a denormal as zero (the Jaguar does: the [spu-fp] line of v00.20), FTZ makes cvtpd2ps flush a
 * denormal result. NOT exact under round-to-nearest (double rounding): only for code in the SPU float mode.
 * Checked against the real AVX2/FMA instructions by edge_gowa/tests/test_avx2_emu.c (run_avx2_emu.sh).
 *
 * GOWA_NO_AVX2_EMU: no emulation (the natives decline on the Jaguar, as before v00.22).
 * GOWA_AVX2_EMU_DEFS: define the gowa_* forms without redefining the intrinsics (the test, on an AVX2 CPU). */
#ifndef GOWA_AVX2_EMU_H
#define GOWA_AVX2_EMU_H
#include <immintrin.h>
#include <stdint.h>
#include <string.h>

#if defined(__AVX2__)
#define GOWA_AVX2 1
#elif defined(__AVX__) && defined(__SSE4_1__) && !defined(GOWA_NO_AVX2_EMU)
#define GOWA_AVX2 1
#define GOWA_AVX2_EMU 1
#endif
#if defined(__FMA__)
#define GOWA_FMA 1
#elif defined(GOWA_AVX2_EMU)
#define GOWA_FMA 1
#define GOWA_FMA_EMU 1
#endif

#if defined(GOWA_AVX2_EMU) || defined(GOWA_AVX2_EMU_DEFS)
#define GE_I static inline __attribute__((always_inline))
#define GE_LO(a) _mm256_castsi256_si128(a)
#define GE_HI(a) _mm256_extractf128_si256((a), 1)
#define GE_MK(l, h) _mm256_insertf128_si256(_mm256_castsi128_si256(l), (h), 1)
#define GE_PS(a) _mm256_castsi256_ps(a)
#define GE_SI(a) _mm256_castps_si256(a)

/* two halves of one SSE operation */
#define GE_2(name, op)                                                                                       \
    GE_I __m256i gowa_##name(__m256i a, __m256i b) { return GE_MK(op(GE_LO(a), GE_LO(b)), op(GE_HI(a), GE_HI(b))); }
GE_2(mm256_add_epi32, _mm_add_epi32)
GE_2(mm256_sub_epi32, _mm_sub_epi32)
GE_2(mm256_sub_epi8, _mm_sub_epi8)
GE_2(mm256_cmpeq_epi32, _mm_cmpeq_epi32)
GE_2(mm256_cmpeq_epi8, _mm_cmpeq_epi8)
GE_2(mm256_cmpgt_epi32, _mm_cmpgt_epi32)
GE_2(mm256_max_epu32, _mm_max_epu32)
GE_2(mm256_min_epu32, _mm_min_epu32)
GE_2(mm256_max_epi32, _mm_max_epi32)
GE_2(mm256_min_epi32, _mm_min_epi32)
GE_2(mm256_max_epu8, _mm_max_epu8)
GE_2(mm256_mullo_epi32, _mm_mullo_epi32)
GE_2(mm256_unpacklo_epi32, _mm_unpacklo_epi32)
GE_2(mm256_unpackhi_epi32, _mm_unpackhi_epi32)
GE_2(mm256_unpacklo_epi64, _mm_unpacklo_epi64)
GE_2(mm256_unpackhi_epi64, _mm_unpackhi_epi64)
GE_2(mm256_shuffle_epi8, _mm_shuffle_epi8)
#undef GE_2

/* bitwise: AVX1's float forms, the same bits */
GE_I __m256i gowa_mm256_and_si256(__m256i a, __m256i b) { return GE_SI(_mm256_and_ps(GE_PS(a), GE_PS(b))); }
GE_I __m256i gowa_mm256_or_si256(__m256i a, __m256i b) { return GE_SI(_mm256_or_ps(GE_PS(a), GE_PS(b))); }
GE_I __m256i gowa_mm256_xor_si256(__m256i a, __m256i b) { return GE_SI(_mm256_xor_ps(GE_PS(a), GE_PS(b))); }
GE_I __m256i gowa_mm256_andnot_si256(__m256i a, __m256i b) { return GE_SI(_mm256_andnot_ps(GE_PS(a), GE_PS(b))); }

/* shifts by a count (an immediate or not: the SSE forms take either; counts above the width give 0 / the sign) */
GE_I __m256i gowa_mm256_slli_epi32(__m256i a, int n) { return GE_MK(_mm_slli_epi32(GE_LO(a), n), _mm_slli_epi32(GE_HI(a), n)); }
GE_I __m256i gowa_mm256_srli_epi32(__m256i a, int n) { return GE_MK(_mm_srli_epi32(GE_LO(a), n), _mm_srli_epi32(GE_HI(a), n)); }
GE_I __m256i gowa_mm256_srai_epi32(__m256i a, int n) { return GE_MK(_mm_srai_epi32(GE_LO(a), n), _mm_srai_epi32(GE_HI(a), n)); }
GE_I __m256i gowa_mm256_slli_epi16(__m256i a, int n) { return GE_MK(_mm_slli_epi16(GE_LO(a), n), _mm_slli_epi16(GE_HI(a), n)); }

/* per-lane variable shifts (vpsllvd/vpsrlvd: a count above 31 gives 0) */
GE_I __m128i gowa_mm_srlv_epi32(__m128i a, __m128i n)
{
    uint32_t x[4], c[4];
    _mm_storeu_si128((__m128i*)x, a);
    _mm_storeu_si128((__m128i*)c, n);
    for (int k = 0; k < 4; k++) x[k] = c[k] > 31u ? 0u : x[k] >> c[k];
    return _mm_loadu_si128((const __m128i*)x);
}
GE_I __m128i gowa_mm_sllv_epi32(__m128i a, __m128i n)
{
    uint32_t x[4], c[4];
    _mm_storeu_si128((__m128i*)x, a);
    _mm_storeu_si128((__m128i*)c, n);
    for (int k = 0; k < 4; k++) x[k] = c[k] > 31u ? 0u : x[k] << c[k];
    return _mm_loadu_si128((const __m128i*)x);
}
GE_I __m256i gowa_mm256_srlv_epi32(__m256i a, __m256i n)
{
    return GE_MK(gowa_mm_srlv_epi32(GE_LO(a), GE_LO(n)), gowa_mm_srlv_epi32(GE_HI(a), GE_HI(n)));
}
GE_I __m256i gowa_mm256_sllv_epi32(__m256i a, __m256i n)
{
    return GE_MK(gowa_mm_sllv_epi32(GE_LO(a), GE_LO(n)), gowa_mm_sllv_epi32(GE_HI(a), GE_HI(n)));
}

GE_I __m256i gowa_mm256_blendv_epi8(__m256i a, __m256i b, __m256i m)
{
    return GE_MK(_mm_blendv_epi8(GE_LO(a), GE_LO(b), GE_LO(m)), _mm_blendv_epi8(GE_HI(a), GE_HI(b), GE_HI(m)));
}
GE_I __m256i gowa_mm256_broadcastsi128_si256(__m128i x) { return GE_MK(x, x); }
GE_I __m256i gowa_mm256_broadcastd_epi32(__m128i x)
{
    const __m128i s = _mm_shuffle_epi32(x, 0);
    return GE_MK(s, s);
}
GE_I __m256i gowa_mm256_cvtepu8_epi32(__m128i x) { return GE_MK(_mm_cvtepu8_epi32(x), _mm_cvtepu8_epi32(_mm_srli_si128(x, 4))); }
GE_I int gowa_mm256_movemask_epi8(__m256i a)
{
    return (int)((unsigned)_mm_movemask_epi8(GE_LO(a)) | ((unsigned)_mm_movemask_epi8(GE_HI(a)) << 16));
}
/* vpermd / vpermps: lane i = a[idx[i] & 7]: vpermilps within each half of both halves of a, then the half by bit 2 */
GE_I __m256 gowa_mm256_permutevar8x32_ps(__m256 a, __m256i idx)
{
    const __m256 l = _mm256_permute2f128_ps(a, a, 0x00), h = _mm256_permute2f128_ps(a, a, 0x11);
    const __m256 pl = _mm256_permutevar_ps(l, idx), ph = _mm256_permutevar_ps(h, idx);
    const __m256i sel = GE_MK(_mm_slli_epi32(GE_LO(idx), 29), _mm_slli_epi32(GE_HI(idx), 29));
    return _mm256_blendv_ps(pl, ph, GE_PS(sel));
}
GE_I __m256i gowa_mm256_permutevar8x32_epi32(__m256i a, __m256i idx) { return GE_SI(gowa_mm256_permutevar8x32_ps(GE_PS(a), idx)); }
/* vpgatherdd without a mask: eight loads */
GE_I __m256i gowa_mm256_i32gather_epi32(const void* base, __m256i idx, int scale)
{
    int32_t ix[8], r[8];
    _mm256_storeu_si256((__m256i*)ix, idx);
    for (int k = 0; k < 8; k++) memcpy(&r[k], (const char*)base + (int64_t)ix[k] * scale, 4);
    return _mm256_loadu_si256((const __m256i*)r);
}
/* immediates: macros (the operand must stay a constant) */
#define gowa_mm256_shuffle_epi32(a, i) GE_SI(_mm256_permute_ps(GE_PS(a), (i)))
#define gowa_mm256_blend_epi32(a, b, i) GE_SI(_mm256_blend_ps(GE_PS(a), GE_PS(b), (i)))
#define gowa_mm_blend_epi32(a, b, i) _mm_castps_si128(_mm_blend_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b), (i)))
#define gowa_mm256_extracti128_si256(a, i) _mm256_extractf128_si256((a), (i))
#define gowa_mm256_inserti128_si256(a, b, i) _mm256_insertf128_si256((a), (b), (i))
#define gowa_mm256_bsrli_epi128(a, i)                                                                        \
    __extension__({ const __m256i ge_a_ = (a); GE_MK(_mm_srli_si128(GE_LO(ge_a_), (i)), _mm_srli_si128(GE_HI(ge_a_), (i))); })

/* FMA3 in the SPU float mode (round to zero): see the top */
GE_I __m128 gowa_fma4_(__m128 a, __m128 b, __m128 c, int neg_p, int neg_c)
{
    __m256d p = _mm256_mul_pd(_mm256_cvtps_pd(a), _mm256_cvtps_pd(b));
    __m256d s = _mm256_cvtps_pd(c);
    if (neg_p) return _mm256_cvtpd_ps(_mm256_sub_pd(s, p));   /* -(a*b) + c */
    if (neg_c) return _mm256_cvtpd_ps(_mm256_sub_pd(p, s));   /* a*b - c */
    return _mm256_cvtpd_ps(_mm256_add_pd(p, s));
}
GE_I __m128 gowa_mm_fmadd_ps(__m128 a, __m128 b, __m128 c) { return gowa_fma4_(a, b, c, 0, 0); }
GE_I __m128 gowa_mm_fmsub_ps(__m128 a, __m128 b, __m128 c) { return gowa_fma4_(a, b, c, 0, 1); }
GE_I __m128 gowa_mm_fnmadd_ps(__m128 a, __m128 b, __m128 c) { return gowa_fma4_(a, b, c, 1, 0); }
#define GE_F8(name, np, nc)                                                                                  \
    GE_I __m256 gowa_##name(__m256 a, __m256 b, __m256 c)                                                    \
    {                                                                                                        \
        const __m128 l = gowa_fma4_(_mm256_castps256_ps128(a), _mm256_castps256_ps128(b), _mm256_castps256_ps128(c), np, nc); \
        const __m128 h = gowa_fma4_(_mm256_extractf128_ps(a, 1), _mm256_extractf128_ps(b, 1), _mm256_extractf128_ps(c, 1), np, nc); \
        return _mm256_insertf128_ps(_mm256_castps128_ps256(l), h, 1);                                        \
    }
GE_F8(mm256_fmadd_ps, 0, 0)
GE_F8(mm256_fmsub_ps, 0, 1)
GE_F8(mm256_fnmadd_ps, 1, 0)
#undef GE_F8
#endif   /* GOWA_AVX2_EMU || GOWA_AVX2_EMU_DEFS */

#if defined(GOWA_AVX2_EMU)
#define _mm256_add_epi32 gowa_mm256_add_epi32
#define _mm256_sub_epi32 gowa_mm256_sub_epi32
#define _mm256_sub_epi8 gowa_mm256_sub_epi8
#define _mm256_cmpeq_epi32 gowa_mm256_cmpeq_epi32
#define _mm256_cmpeq_epi8 gowa_mm256_cmpeq_epi8
#define _mm256_cmpgt_epi32 gowa_mm256_cmpgt_epi32
#define _mm256_max_epu32 gowa_mm256_max_epu32
#define _mm256_min_epu32 gowa_mm256_min_epu32
#define _mm256_max_epi32 gowa_mm256_max_epi32
#define _mm256_min_epi32 gowa_mm256_min_epi32
#define _mm256_max_epu8 gowa_mm256_max_epu8
#define _mm256_mullo_epi32 gowa_mm256_mullo_epi32
#define _mm256_unpacklo_epi32 gowa_mm256_unpacklo_epi32
#define _mm256_unpackhi_epi32 gowa_mm256_unpackhi_epi32
#define _mm256_unpacklo_epi64 gowa_mm256_unpacklo_epi64
#define _mm256_unpackhi_epi64 gowa_mm256_unpackhi_epi64
#define _mm256_shuffle_epi8 gowa_mm256_shuffle_epi8
#define _mm256_and_si256 gowa_mm256_and_si256
#define _mm256_or_si256 gowa_mm256_or_si256
#define _mm256_xor_si256 gowa_mm256_xor_si256
#define _mm256_andnot_si256 gowa_mm256_andnot_si256
#define _mm256_slli_epi32 gowa_mm256_slli_epi32
#define _mm256_srli_epi32 gowa_mm256_srli_epi32
#define _mm256_srai_epi32 gowa_mm256_srai_epi32
#define _mm256_slli_epi16 gowa_mm256_slli_epi16
#define _mm_srlv_epi32 gowa_mm_srlv_epi32
#define _mm_sllv_epi32 gowa_mm_sllv_epi32
#define _mm256_srlv_epi32 gowa_mm256_srlv_epi32
#define _mm256_sllv_epi32 gowa_mm256_sllv_epi32
#define _mm256_blendv_epi8 gowa_mm256_blendv_epi8
#define _mm256_broadcastsi128_si256 gowa_mm256_broadcastsi128_si256
#define _mm256_broadcastd_epi32 gowa_mm256_broadcastd_epi32
#define _mm256_cvtepu8_epi32 gowa_mm256_cvtepu8_epi32
#define _mm256_movemask_epi8 gowa_mm256_movemask_epi8
#define _mm256_permutevar8x32_ps gowa_mm256_permutevar8x32_ps
#define _mm256_permutevar8x32_epi32 gowa_mm256_permutevar8x32_epi32
#define _mm256_i32gather_epi32(b, i, s) gowa_mm256_i32gather_epi32((const void*)(b), (i), (s))
#define _mm256_shuffle_epi32 gowa_mm256_shuffle_epi32
#define _mm256_blend_epi32 gowa_mm256_blend_epi32
#define _mm_blend_epi32 gowa_mm_blend_epi32
#define _mm256_extracti128_si256 gowa_mm256_extracti128_si256
#define _mm256_inserti128_si256 gowa_mm256_inserti128_si256
#define _mm256_bsrli_epi128 gowa_mm256_bsrli_epi128
#endif
#if defined(GOWA_FMA_EMU)
#define _mm_fmadd_ps gowa_mm_fmadd_ps
#define _mm_fmsub_ps gowa_mm_fmsub_ps
#define _mm_fnmadd_ps gowa_mm_fnmadd_ps
#define _mm256_fmadd_ps gowa_mm256_fmadd_ps
#define _mm256_fmsub_ps gowa_mm256_fmsub_ps
#define _mm256_fnmadd_ps gowa_mm256_fnmadd_ps
#endif
#endif
