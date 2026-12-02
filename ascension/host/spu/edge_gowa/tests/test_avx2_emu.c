/* PS4 v00.22: gowa_avx2_emu.h's forms of the AVX2/FMA intrinsics against the real instructions (built with
 * -mavx2 -mfma on a CPU that has them, GOWA_AVX2_EMU_DEFS: both in one program). Every integer form on random and
 * edge-heavy inputs, every immediate the natives use, the FMA forms in the SPU float mode (MXCSR round to zero,
 * FTZ, DAZ: the mode the natives run in) on finite inputs (random bit patterns, denormals, zeros of both signs,
 * near-cancelling c = -(a*b) +- a few units). Inputs with Inf/NaN are counted apart (no fixed answer is claimed for
 * them; the natives decline or redo such values).
 *   bash run_avx2_emu.sh [vectors]   (default 2,000,000 per form) */
#define GOWA_AVX2_EMU_DEFS 1
#include "../../gowa_avx2_emu.h"
#include <stdio.h>
#include <stdlib.h>

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static inline uint64_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return s_rng; }
static uint32_t rword(void)
{
    switch (rnd() & 15) {
    case 0: return 0;
    case 1: return 0xFFFFFFFFu;
    case 2: return 0x80000000u;
    case 3: return 0x7FFFFFFFu;
    case 4: return (uint32_t)(rnd() & 63);           /* small: shift counts, table indices */
    case 5: return (uint32_t)(rnd() & 0x80808080u);  /* byte sign bits: blendv/pshufb zeroing */
    default: return (uint32_t)rnd();
    }
}
static __m256i rvec(void)
{
    uint32_t w[8];
    for (int k = 0; k < 8; k++) w[k] = rword();
    __m256i v;
    memcpy(&v, w, 32);
    return v;
}
static long s_wrong, s_checks;
static void cmp(const char* name, const void* a, const void* b, size_t n)
{
    s_checks++;
    if (memcmp(a, b, n)) {
        if (s_wrong < 20) fprintf(stderr, "WRONG %s\n", name);
        s_wrong++;
    }
}
#define C256(name, real, emu) do { __m256i r_ = (real), e_ = (emu); cmp(name, &r_, &e_, 32); } while (0)
#define C128(name, real, emu) do { __m128i r_ = (real), e_ = (emu); cmp(name, &r_, &e_, 16); } while (0)

/* a finite float's bits: any exponent 0..254 (0: zero or denormal), any sign and fraction */
static uint32_t rfin(void)
{
    uint32_t r = (uint32_t)rnd();
    switch (r & 7) {
    case 0: return (r & 0x80000000u);                          /* +-0 */
    case 1: return (r & 0x807FFFFFu);                          /* denormal (DAZ: zero) */
    case 2: return (r & 0x80000000u) | ((uint32_t)(rnd() % 255u) << 23) | ((uint32_t)rnd() & 0x7FFFFFu);
    default: {                                                 /* moderate exponents: sums that matter */
        uint32_t e = 127u - 40u + (uint32_t)(rnd() % 80u);
        return (r & 0x80000000u) | (e << 23) | ((uint32_t)rnd() & 0x7FFFFFu);
    }
    }
}
static float f_of(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

int main(int argc, char** argv)
{
    const long n = argc > 1 ? atol(argv[1]) : 2000000;
    for (long i = 0; i < n; i++) {
        const __m256i a = rvec(), b = rvec(), c = rvec();
        const __m128i a4 = _mm256_castsi256_si128(a), b4 = _mm256_castsi256_si128(b);
        C256("add_epi32", _mm256_add_epi32(a, b), gowa_mm256_add_epi32(a, b));
        C256("sub_epi32", _mm256_sub_epi32(a, b), gowa_mm256_sub_epi32(a, b));
        C256("sub_epi8", _mm256_sub_epi8(a, b), gowa_mm256_sub_epi8(a, b));
        C256("cmpeq_epi32", _mm256_cmpeq_epi32(a, b), gowa_mm256_cmpeq_epi32(a, b));
        C256("cmpeq_epi8", _mm256_cmpeq_epi8(a, b), gowa_mm256_cmpeq_epi8(a, b));
        C256("cmpgt_epi32", _mm256_cmpgt_epi32(a, b), gowa_mm256_cmpgt_epi32(a, b));
        C256("max_epu32", _mm256_max_epu32(a, b), gowa_mm256_max_epu32(a, b));
        C256("min_epu32", _mm256_min_epu32(a, b), gowa_mm256_min_epu32(a, b));
        C256("max_epi32", _mm256_max_epi32(a, b), gowa_mm256_max_epi32(a, b));
        C256("min_epi32", _mm256_min_epi32(a, b), gowa_mm256_min_epi32(a, b));
        C256("max_epu8", _mm256_max_epu8(a, b), gowa_mm256_max_epu8(a, b));
        C256("mullo_epi32", _mm256_mullo_epi32(a, b), gowa_mm256_mullo_epi32(a, b));
        C256("unpacklo_epi32", _mm256_unpacklo_epi32(a, b), gowa_mm256_unpacklo_epi32(a, b));
        C256("unpackhi_epi32", _mm256_unpackhi_epi32(a, b), gowa_mm256_unpackhi_epi32(a, b));
        C256("unpacklo_epi64", _mm256_unpacklo_epi64(a, b), gowa_mm256_unpacklo_epi64(a, b));
        C256("unpackhi_epi64", _mm256_unpackhi_epi64(a, b), gowa_mm256_unpackhi_epi64(a, b));
        C256("shuffle_epi8", _mm256_shuffle_epi8(a, b), gowa_mm256_shuffle_epi8(a, b));
        C256("and_si256", _mm256_and_si256(a, b), gowa_mm256_and_si256(a, b));
        C256("or_si256", _mm256_or_si256(a, b), gowa_mm256_or_si256(a, b));
        C256("xor_si256", _mm256_xor_si256(a, b), gowa_mm256_xor_si256(a, b));
        C256("andnot_si256", _mm256_andnot_si256(a, b), gowa_mm256_andnot_si256(a, b));
        const int sh = (int)(rnd() % 40u);   /* past 31 too */
        C256("slli_epi32", _mm256_slli_epi32(a, sh), gowa_mm256_slli_epi32(a, sh));
        C256("srli_epi32", _mm256_srli_epi32(a, sh), gowa_mm256_srli_epi32(a, sh));
        C256("srai_epi32", _mm256_srai_epi32(a, sh), gowa_mm256_srai_epi32(a, sh));
        C256("slli_epi16", _mm256_slli_epi16(a, sh & 31), gowa_mm256_slli_epi16(a, sh & 31));
        C256("slli_epi32 imm", _mm256_slli_epi32(a, 23), gowa_mm256_slli_epi32(a, 23));
        C256("srli_epi32 imm", _mm256_srli_epi32(a, 13), gowa_mm256_srli_epi32(a, 13));
        C256("srai_epi32 imm", _mm256_srai_epi32(a, 31), gowa_mm256_srai_epi32(a, 31));
        C256("srlv_epi32", _mm256_srlv_epi32(a, b), gowa_mm256_srlv_epi32(a, b));
        C256("sllv_epi32", _mm256_sllv_epi32(a, b), gowa_mm256_sllv_epi32(a, b));
        C128("_mm_srlv_epi32", _mm_srlv_epi32(a4, b4), gowa_mm_srlv_epi32(a4, b4));
        C128("_mm_sllv_epi32", _mm_sllv_epi32(a4, b4), gowa_mm_sllv_epi32(a4, b4));
        C256("blendv_epi8", _mm256_blendv_epi8(a, b, c), gowa_mm256_blendv_epi8(a, b, c));
        C256("broadcastsi128_si256", _mm256_broadcastsi128_si256(a4), gowa_mm256_broadcastsi128_si256(a4));
        C256("broadcastd_epi32", _mm256_broadcastd_epi32(a4), gowa_mm256_broadcastd_epi32(a4));
        C256("cvtepu8_epi32", _mm256_cvtepu8_epi32(a4), gowa_mm256_cvtepu8_epi32(a4));
        {
            const int r = _mm256_movemask_epi8(a), e = gowa_mm256_movemask_epi8(a);
            cmp("movemask_epi8", &r, &e, 4);
        }
        C256("permutevar8x32_epi32", _mm256_permutevar8x32_epi32(a, b), gowa_mm256_permutevar8x32_epi32(a, b));
        {
            const __m256 r = _mm256_permutevar8x32_ps(_mm256_castsi256_ps(a), b);
            const __m256 e = gowa_mm256_permutevar8x32_ps(_mm256_castsi256_ps(a), b);
            cmp("permutevar8x32_ps", &r, &e, 32);
        }
        {
            static uint32_t table[64];
            if (i == 0) for (int k = 0; k < 64; k++) table[k] = (uint32_t)rnd();
            const __m256i ix = _mm256_and_si256(b, _mm256_set1_epi32(63));
            C256("i32gather_epi32 x4", _mm256_i32gather_epi32((const int*)table, ix, 4),
                 gowa_mm256_i32gather_epi32(table, ix, 4));
            const __m256i ix1 = _mm256_and_si256(b, _mm256_set1_epi32(252));
            C256("i32gather_epi32 x1", _mm256_i32gather_epi32((const int*)table, ix1, 1),
                 gowa_mm256_i32gather_epi32(table, ix1, 1));
        }
#define IMMS(X) X(0x00) X(0x1B) X(0x4E) X(0xB1) X(0xE4) X(0xFF) X(0x55) X(0xAA) X(0x0F) X(0xF0) X(0x93) X(0x39)
#define T_SHUF(i) C256("shuffle_epi32", _mm256_shuffle_epi32(a, i), gowa_mm256_shuffle_epi32(a, i));
#define T_BL8(i) C256("blend_epi32", _mm256_blend_epi32(a, b, i), gowa_mm256_blend_epi32(a, b, i));
#define T_BL4(i) C128("_mm_blend_epi32", _mm_blend_epi32(a4, b4, (i) & 15), gowa_mm_blend_epi32(a4, b4, (i) & 15));
        IMMS(T_SHUF) IMMS(T_BL8) IMMS(T_BL4)
        C128("extracti128 0", _mm256_extracti128_si256(a, 0), gowa_mm256_extracti128_si256(a, 0));
        C128("extracti128 1", _mm256_extracti128_si256(a, 1), gowa_mm256_extracti128_si256(a, 1));
        C256("inserti128 0", _mm256_inserti128_si256(a, b4, 0), gowa_mm256_inserti128_si256(a, b4, 0));
        C256("inserti128 1", _mm256_inserti128_si256(a, b4, 1), gowa_mm256_inserti128_si256(a, b4, 1));
#define T_BS(i) C256("bsrli_epi128", _mm256_bsrli_epi128(a, i), gowa_mm256_bsrli_epi128(a, i));
        T_BS(1) T_BS(4) T_BS(8) T_BS(12) T_BS(15)
    }
    const long int_wrong = s_wrong, int_checks = s_checks;
    printf("integer forms: %ld checks, %ld wrong\n", int_checks, int_wrong);

    /* FMA in the SPU float mode */
    const unsigned csr = _mm_getcsr();
    _mm_setcsr(0x7F80u | 0x6000u | 0x8000u | 0x0040u);   /* exceptions masked, round to zero, FTZ, DAZ */
    long fwrong = 0, fchecks = 0, nonfin = 0, nonfin_diff = 0;
    for (long i = 0; i < n; i++) {
        uint32_t wa[8], wb[8], wc[8];
        int special = 0;
        for (int k = 0; k < 8; k++) {
            wa[k] = rfin();
            wb[k] = rfin();
            if ((rnd() & 3) == 0) {   /* c near -(a*b): cancellation, the hard case for a double rounding */
                const float p = f_of(wa[k]) * f_of(wb[k]);
                uint32_t u;
                memcpy(&u, &p, 4);
                u ^= 0x80000000u;
                if ((u & 0x7F800000u) != 0x7F800000u) u += (uint32_t)((int)(rnd() % 7u) - 3);
                wc[k] = u;
            } else
                wc[k] = rfin();
            if ((rnd() & 255) == 0) { wc[k] = (rnd() & 1) ? 0x7F800000u : 0x7FC00001u; special = 1; }
        }
        __m256 a, b, c;
        memcpy(&a, wa, 32);
        memcpy(&b, wb, 32);
        memcpy(&c, wc, 32);
        const __m128 a4 = _mm256_castps256_ps128(a), b4 = _mm256_castps256_ps128(b), c4 = _mm256_castps256_ps128(c);
        __m256 r[3] = {_mm256_fmadd_ps(a, b, c), _mm256_fmsub_ps(a, b, c), _mm256_fnmadd_ps(a, b, c)};
        __m256 e[3] = {gowa_mm256_fmadd_ps(a, b, c), gowa_mm256_fmsub_ps(a, b, c), gowa_mm256_fnmadd_ps(a, b, c)};
        __m128 r4[3] = {_mm_fmadd_ps(a4, b4, c4), _mm_fmsub_ps(a4, b4, c4), _mm_fnmadd_ps(a4, b4, c4)};
        __m128 e4[3] = {gowa_mm_fmadd_ps(a4, b4, c4), gowa_mm_fmsub_ps(a4, b4, c4), gowa_mm_fnmadd_ps(a4, b4, c4)};
        for (int f = 0; f < 3; f++) {
            uint32_t x[8], y[8], x4[4], y4[4];
            memcpy(x, &r[f], 32);
            memcpy(y, &e[f], 32);
            memcpy(x4, &r4[f], 16);
            memcpy(y4, &e4[f], 16);
            for (int k = 0; k < 8; k++) {
                const int fin = (wc[k] & 0x7F800000u) != 0x7F800000u;
                if (!fin) { nonfin++; nonfin_diff += x[k] != y[k]; continue; }
                fchecks++;
                if (x[k] != y[k]) {
                    if (fwrong < 20)
                        fprintf(stderr, "WRONG fma%d a %08x b %08x c %08x: hw %08x emu %08x\n", f, wa[k], wb[k], wc[k], x[k], y[k]);
                    fwrong++;
                }
                if (k < 4) {
                    fchecks++;
                    if (x4[k] != y4[k]) fwrong++;
                }
            }
        }
        (void)special;
    }
    _mm_setcsr(csr);
    printf("FMA forms (round to zero, FTZ, DAZ), finite inputs: %ld checks, %ld wrong; Inf/NaN c: %ld, %ld differ (no fixed answer claimed)\n",
           fchecks, fwrong, nonfin, nonfin_diff);
    const int bad = int_wrong || fwrong;
    printf("%s\n", bad ? "FAILED" : "all exact");
    return bad;
}
