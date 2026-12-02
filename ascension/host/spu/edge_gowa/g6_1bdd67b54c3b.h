/* jobmod_1bdd67b54c3b_e7F60, the joints job (General6's skeletal/constraint work): native code, ours.
 *   0x9FB8 (merged into 0x9F48): the debug fill (r8, ilh 0xAEAE) of r2 bytes at r5, every pass but the last (an
 *   "antes" hook with the loop's own label as `destino`: the lifted loop runs the last pass).
 *   v00.30 (each below with its own comment):
 *   0x53E0: the slerp of two quaternions (r3, r4 by r5), a straight-line leaf: "entrada" (the whole function).
 *   0xA588: a joint's rotation: the slerp (0x53E0, inlined here) of the two keys at r4, normalized, to a 3x3 matrix
 *   (+ the translation lerp), stored at r3; with 0x60(r4) set (0xA7A0) the matrix is inverted first. "entrada": the
 *   whole function, the call included.
 *   0x5C40 (in 0x59C0): the distance constraints, Gauss-Seidel: every pass but the last ("antes").
 *   0x4138 (in 0x40B8): particles against planes: every pass but the last ("antes").
 *   0x4ED0 (in 0x4450): points against a capsule, contacts included: "depois_rotulo" (at every arrival at the label),
 *   every pass but the last.
 * rigaz29's routines for these (edge_rigaz/, Ascension-R, MIT) are not used: tests/test_g6_loops.c with G6_RIGAZ=1
 * found their 0x5C40 and 0x4138 apart from our lift (registers the loops leave, local-store words); their slerp and
 * joint routines gave the idea of zeroing the estimate where the slerp's 1 - |cos| is zero (g6f_fmz). Ours are written
 * from our lift.
 *
 * Float semantics: this module is lifted with SPU_XFLOAT_RESULT_CHECK (exact): every float op of spu_helpers.h computes
 * the plain SSE/FMA result in the SPU float mode (round to zero, FTZ, DAZ), adds +0.0, and redoes the op on the exact
 * path when a result lane's magnitude is >= 0x7F7FFFFF (an overflow saturated by RZ, or an extended-range operand). The
 * natives compute with those plain ops and one test over every result (g6f_*: the largest |result| << 1 kept by
 * unsigned max) and store nothing a suspect result could reach: the functions (0x53E0, 0xA588) then run again with
 * spu_helpers.h's own ops (exact by definition: the lifted code's), the loops stop before the pass and leave it to the
 * lifted code. Integer ops, fi, cflts/csflt are spu_helpers.h's or their exact rules; frest/frsqest their table rule;
 * shuffles by the module's constant controls are word shuffles (the controls are checked, else the native declines).
 * Tests: tests/test_g6_fn.c (0x53E0, 0xA588), test_g6_loops.c (0x5C40, 0x4138, 0x9FB8), test_g6_4ed0.c: the lifted code
 * copied out of the lift (gen_ref.py, gen_ref_g6.py), every register, the whole local store (and the call bracket's
 * context fields), bit for bit; tests/run_g6.sh builds and runs them. */
#ifndef GOWA_G6_1BDD67B54C3B_H
#define GOWA_G6_1BDD67B54C3B_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include <string.h>
#include <immintrin.h>

/* 0x9FB8's pass: r2 -= 16; LS[r5] = r8; r5 += 16; until r2 is 0 (r2 a multiple of 16 here: r6 & -16) */
static int g6_9f48_9fb8(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[2]._u32[0];
    if (n <= 16u || (n & 15u) || n > SPU_LS_SIZE)
        return 0;
    const uint32_t a = g[5]._u32[0], done = n - 16u;
    const u128 v = g[8];
    for (uint32_t o = 0; o < done; o += 16u)
        spu_xls_write(ctx, ctx->ls, a + o, v);
    for (int i = 0; i < 4; i++) {
        g[2]._u32[i] -= done;
        g[5]._u32[i] += done;
    }
    return 1;
}

#if defined(GOWA_AVX2) && defined(GOWA_FMA) && defined(SPU_ASSUME_SPU_FP) && defined(SPU_XFLOAT_RESULT_CHECK) && \
    !defined(SPU_XFLOAT_APPROX) && SPU_H2
#define G6_NATIVE 1
#define G6_INL static inline __attribute__((always_inline))
#ifdef G6_TEST_COUNT   /* the tests count the paths: per native, [0] the fast ops did it, [1] the exact ops redid it */
static long g6_cnt[8][2];
#define G6_COUNT(n, k) (g6_cnt[n][k]++)
#else
#define G6_COUNT(n, k) ((void)0)
#endif

/* ---- registers, the local store ---- */
G6_INL __m128i g6_ld(const u128* r) { return _mm_load_si128((const __m128i*)r); }
G6_INL void g6_st(u128* r, __m128i v) { _mm_store_si128((__m128i*)r, v); }
G6_INL uint32_t g6_w0(__m128i v) { return (uint32_t)_mm_cvtsi128_si32(v); }
#define G6_LSR(a) spu_xv(spu_xls_read(ctx, ls, (a)))
#define G6_LSW(a, v) spu_xls_write(ctx, ls, (a), spu_xu(v))
#define G6_LINE(a) ((uint32_t)(a) & (SPU_LS_MASK & ~0xFu))

/* ---- the float ops ----
 * g6f_: spu_helpers.h's fast path under SPU_XFLOAT_RESULT_CHECK (spu__xs_fa, spu_fm, spu__xs_fma): the one SSE/FMA op,
 * fs as a + (b ^ sign), fnms as (a ^ sign) * b + c, fms as a * b + (c ^ sign), the result + 0.0 (pos0, SPU_H2); the
 * test (spu__xs_finite4: |r| > 0x7F7FFFFE) kept in *acc as the largest r << 1 (the sign shifted out). */
G6_INL __m128i g6_chk(__m128i acc, __m128 r)
{
    const __m128i b = _mm_castps_si128(r);
    return _mm_max_epu32(acc, _mm_add_epi32(b, b));
}
G6_INL __m128i g6_pz(__m128 r) { return _mm_castps_si128(_mm_add_ps(r, _mm_setzero_ps())); }
G6_INL __m128 g6_f(__m128i x) { return _mm_castsi128_ps(x); }
#define G6_SGN _mm_set1_epi32((int)0x80000000u)
G6_INL __m128i g6f_fa(__m128i a, __m128i b, __m128i* acc)
{
    const __m128 r = _mm_add_ps(g6_f(a), g6_f(b));
    *acc = g6_chk(*acc, r);
    return _mm_castps_si128(r);
}
G6_INL __m128i g6f_fs(__m128i a, __m128i b, __m128i* acc)
{
    const __m128 r = _mm_add_ps(g6_f(a), g6_f(_mm_xor_si128(b, G6_SGN)));
    *acc = g6_chk(*acc, r);
    return _mm_castps_si128(r);
}
G6_INL __m128i g6f_fm(__m128i a, __m128i b, __m128i* acc)
{
    const __m128 r = _mm_mul_ps(g6_f(a), g6_f(b));
    *acc = g6_chk(*acc, r);
    return _mm_castps_si128(r);
}
G6_INL __m128i g6f_fma(__m128i a, __m128i b, __m128i c, __m128i* acc)
{
    const __m128 r = _mm_fmadd_ps(g6_f(a), g6_f(b), g6_f(c));
    *acc = g6_chk(*acc, r);
    return _mm_castps_si128(r);
}
G6_INL __m128i g6f_fnms(__m128i a, __m128i b, __m128i c, __m128i* acc)   /* c - a * b */
{
    const __m128 r = _mm_fmadd_ps(g6_f(_mm_xor_si128(a, G6_SGN)), g6_f(b), g6_f(c));
    *acc = g6_chk(*acc, r);
    return _mm_castps_si128(r);
}
G6_INL __m128i g6f_fms(__m128i a, __m128i b, __m128i c, __m128i* acc)    /* a * b - c */
{
    const __m128 r = _mm_fmadd_ps(g6_f(a), g6_f(b), g6_f(_mm_xor_si128(c, G6_SGN)));
    *acc = g6_chk(*acc, r);
    return _mm_castps_si128(r);
}
/* The SPU's product of a zero (exponent 0: zero or denormal) and anything, its extended range (exponent 255)
 * included, is +0; the host's Inf * 0 is NaN, which the test would send to the exact ops. Where a factor has exponent
 * 0 both factors become +0 here: +0 * +0 is +0, and c - (+0 * +0) is c (pos0 makes a zero +0), the exact path's
 * results. For the products of an frest/frsqest estimate refined by fi (exponent 255 when its input is 0: the slerp
 * of two equal rotations has 1 - |cos| = 0; rigaz29's slerp zeroed that estimate the same way). */
G6_INL __m128i g6_z(__m128i a, __m128i b)
{
    const __m128i e = _mm_set1_epi32(0x7F800000), z = _mm_setzero_si128();
    return _mm_or_si128(_mm_cmpeq_epi32(_mm_and_si128(a, e), z), _mm_cmpeq_epi32(_mm_and_si128(b, e), z));
}
G6_INL __m128i g6f_fmz(__m128i a, __m128i b, __m128i* acc)
{
    const __m128i z = g6_z(a, b);
    return g6f_fm(_mm_andnot_si128(z, a), _mm_andnot_si128(z, b), acc);
}
G6_INL __m128i g6f_fnmsz(__m128i a, __m128i b, __m128i c, __m128i* acc)
{
    const __m128i z = g6_z(a, b);
    return g6f_fnms(_mm_andnot_si128(z, a), _mm_andnot_si128(z, b), c, acc);
}
/* some lane's |result| >= 0x7F7FFFFF: (|r| << 1) >= 0xFEFFFFFE */
G6_INL int g6_bad(__m128i acc)
{
    const __m128i k = _mm_set1_epi32((int)0xFEFFFFFEu);
    return !_mm_testz_si128(_mm_cmpeq_epi32(_mm_max_epu32(acc, k), acc), _mm_set1_epi32(-1));
}
/* `fast` is a constant where these expand (each body is inlined once with 1, once with 0); `acc` is in scope */
#define G6_FA(a, b)      (fast ? g6f_fa((a), (b), &acc) : spu_xv(spu_fa(spu_xu(a), spu_xu(b))))
#define G6_FS(a, b)      (fast ? g6f_fs((a), (b), &acc) : spu_xv(spu_fs(spu_xu(a), spu_xu(b))))
#define G6_FM(a, b)      (fast ? g6f_fm((a), (b), &acc) : spu_xv(spu_fm(spu_xu(a), spu_xu(b))))
#define G6_FMZ(a, b)     (fast ? g6f_fmz((a), (b), &acc) : spu_xv(spu_fm(spu_xu(a), spu_xu(b))))
#define G6_FMA(a, b, c)  (fast ? g6f_fma((a), (b), (c), &acc) : spu_xv(spu_fma(spu_xu(a), spu_xu(b), spu_xu(c))))
#define G6_FNMS(a, b, c) (fast ? g6f_fnms((a), (b), (c), &acc) : spu_xv(spu_fnms(spu_xu(a), spu_xu(b), spu_xu(c))))
#define G6_FNMSZ(a, b, c) (fast ? g6f_fnmsz((a), (b), (c), &acc) : spu_xv(spu_fnms(spu_xu(a), spu_xu(b), spu_xu(c))))
#define G6_FMS(a, b, c)  (fast ? g6f_fms((a), (b), (c), &acc) : spu_xv(spu_fms(spu_xu(a), spu_xu(b), spu_xu(c))))

/* ---- the other ops: spu_helpers.h's (exact by definition) or plain SSE for the trivial ones ---- */
#define G6_FCGT(a, b) spu_xv(spu_fcgt(spu_xu(a), spu_xu(b)))
/* fcgt in a fast run: its operands are finite when the run passes its test (r6 the dot product, a float result; r65 its
 * |.|; constants), and the integer keys order finite floats as cmpgt_ps does under DAZ (-0 == +0, a denormal is 0) */
#define G6_FCGTF(a, b) (fast ? _mm_castps_si128(_mm_cmpgt_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b))) : G6_FCGT(a, b))
#define G6_FI(a, b) spu_xv(spu_fi(spu_xu(a), spu_xu(b)))
#define G6_SELB(a, b, c) _mm_or_si128(_mm_andnot_si128((c), (a)), _mm_and_si128((b), (c)))
#define G6_K(v) _mm_set1_epi32((int)(v))
#define G6_SPLAT0(x) _mm_shuffle_epi32((x), 0)
#define G6_ROT1(x) _mm_shuffle_epi32((x), _MM_SHUFFLE(0, 3, 2, 1))   /* words 1 2 3 0: rotqbyi 4 */
#define G6_ROT2(x) _mm_shuffle_epi32((x), _MM_SHUFFLE(1, 0, 3, 2))   /* words 2 3 0 1: rotqbyi 8 */
#define G6_ROT3(x) _mm_shuffle_epi32((x), _MM_SHUFFLE(2, 1, 0, 3))   /* words 3 0 1 2: rotqbyi 12 */
/* shufb(a, a, c) for a control without special selectors (every byte < 0x80): host byte h is byte (c & 15) ^ 3 of a
 * (spu_helpers.h's spu_shufb, its blend between a and a dropped) */
G6_INL __m128i g6_sidx(__m128i c) { return _mm_xor_si128(_mm_and_si128(c, _mm_set1_epi8(0x0F)), _mm_set1_epi8(3)); }
/* frsqest / frest of a splat (spu_frsqest, spu_frest: the table rule, lane 0, broadcast) */
G6_INL __m128i g6_frsqest_s(__m128i x)
{
    const uint32_t bits = g6_w0(x), e = (bits >> 23) & 0xFFu;
    const uint32_t re = e == 0u ? 0xFFu : 190u - (e + 1u) / 2u;
    return _mm_set1_epi32((int)((re << 23) | (spu_frsqest_fraction_lut[(bits >> 18) & 0x3Fu] & 0x7FFFFFu)));
}
G6_INL __m128i g6_frest_s(__m128i x)
{
    const uint32_t bits = g6_w0(x), e = (bits >> 23) & 0xFFu;
    const uint32_t re = e == 0u ? 255u : e >= 253u ? 0u : 253u - e;
    return _mm_set1_epi32((int)((bits & 0x80000000u) | (re << 23) | (spu_frest_fraction_lut[(bits >> 18) & 0x1Fu] & 0x7FFFFFu)));
}
/* cflts by 173 (a scale of 1; spu_cflts' rule): truncation toward zero, a magnitude of 2^31 or more (biased exponent >
 * 157, exponent 255 among them) saturated by the sign, exponent 0 gives 0. In line (spu_cflts is not always_inline:
 * a call passing the vector in general registers). */
G6_INL __m128i g6_cflts0(__m128i x)
{
    const __m128i be = _mm_and_si128(_mm_srli_epi32(x, 23), _mm_set1_epi32(0xFF));
    const __m128i sat = _mm_cmpgt_epi32(be, _mm_set1_epi32(157));
    const __m128i r = _mm_blendv_epi8(_mm_cvttps_epi32(_mm_castsi128_ps(x)),
                                      _mm_xor_si128(_mm_set1_epi32(0x7FFFFFFF), _mm_srai_epi32(x, 31)), sat);
    return _mm_andnot_si128(_mm_cmpeq_epi32(be, _mm_setzero_si128()), r);
}
/* csflt by 155 (a scale of 1; spu_csflt's SPU_H2 path): cvtdq2ps, which truncates in the SPU float mode; an int32 never
 * reaches the test's range */
G6_INL __m128i g6_csflt0(__m128i x) { return _mm_castps_si128(_mm_cvtepi32_ps(x)); }

/* ---- the module's shuffle controls at LS 0xC1B0..0xC1E0 (host lanes: SPU words) ---- */
#define G6_K_C1B0 _mm_setr_epi32(0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213)   /* words 1 2 3 0 */
#define G6_K_C1C0 _mm_setr_epi32(0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617)   /* words 2 3 0 1 */
#define G6_K_C1D0 _mm_setr_epi32(0x0C0D0E0F, 0x10111213, 0x14151617, 0x18191A1B)   /* words 3 0 1 2 */
#define G6_K_C1E0 _mm_setr_epi32(0x00010203, 0x10111213, 0x04050607, 0x14151617)   /* a0 b0 a1 b1 */
G6_INL int g6_slerp_consts(spu_context* ctx, const uint8_t* ls)
{
    const __m128i d = _mm_or_si128(_mm_or_si128(_mm_xor_si128(G6_LSR(0xC1B0), G6_K_C1B0), _mm_xor_si128(G6_LSR(0xC1C0), G6_K_C1C0)),
                                   _mm_or_si128(_mm_xor_si128(G6_LSR(0xC1D0), G6_K_C1D0), _mm_xor_si128(G6_LSR(0xC1E0), G6_K_C1E0)));
    return _mm_testz_si128(d, d);
}
G6_INL int g6_on_consts(uint32_t a) { const uint32_t l = G6_LINE(a); return l >= 0xC1B0u && l <= 0xC1E0u; }

/* ---- the registers' stores ----
 * G6_F(k, e): the value register k leaves the function with: kept in G[k] and stored at once, so the stores go along
 * with the work (85 of them at the end kept every value live: spilled, reloaded). A run whose test then fails is redone
 * in full by the exact ops, which store every register again; the runs read the registers' entry values from copies
 * taken before the first. G6_W(k, e): a value a later op of the function replaces. */
#define G6_W(k, e) (G[k] = (e), R[k] = G[k])
#define G6_F(k, e) do { G6_W(k, e); g6_st(&g[k], G[k]); } while (0)
/* A float op's result: R[k] as the op gives it (the fast ops without pos0), G[k] the register's value (pos0: a zero is
 * +0). A float op's result does not depend on the sign of a zero operand once pos0 is applied (x + -0 and x + +0, a
 * product with -0 or +0 are the same after it, and the test sees magnitudes), nor do fcgt (integer keys: -0 is 0),
 * cflts, frsqest and fi's first operand (no sign used): those read R[], and skip pos0's add on the dependency chain;
 * everything else (bit ops, selects, frest, stores) reads G[]. The exact ops pos0 their results themselves. */
#define G6_P(x) (fast ? g6_pz(_mm_castsi128_ps(x)) : (x))
#define G6_WF(k, e) (R[k] = (e), G[k] = G6_P(R[k]))
#define G6_FF(k, e) do { G6_WF(k, e); g6_st(&g[k], G[k]); } while (0)
/* a word shuffle of a float value: of both (a byte shuffle by a control from the local store reads G[]: it could move
 * the sign byte of a -0 into another word) */
#define G6_WSH(k, SH, s) (G[k] = SH(G[s]), R[k] = SH(R[s]))
#define G6_FSH(k, SH, s) do { G6_WSH(k, SH, s); g6_st(&g[k], G[k]); } while (0)
#define G6_WSH2(k, SH, a, b) (G[k] = SH(G[a], G[b]), R[k] = SH(R[a], R[b]))
#define G6_FSH2(k, SH, a, b) do { G6_WSH2(k, SH, a, b); g6_st(&g[k], G[k]); } while (0)

/* ---- 0x53E0: the slerp ----
 * In: G[1], G[3] (q0), G[4] (q1), G[5] (t: words 0 and 1). Out: G[1..79] as the lifted function leaves them (G[1]
 * unchanged: ai -48, ai 48), stored to g as they come; inside 0xA588 (in588) only r46..r48, the ones 0xA588 keeps. The
 * caller checks the controls (g6_slerp_consts) and does the store [r1 - 0x30] = r1. */
#define G6_K53(k) (!in588 || (k) == 46 || (k) == 47 || (k) == 48)
#define G6_F53(k, e) do { G6_W(k, e); if (G6_K53(k)) g6_st(&g[k], G[k]); } while (0)
#define G6_F53F(k, e) do { G6_WF(k, e); if (G6_K53(k)) g6_st(&g[k], G[k]); } while (0)
#define G6_F53SH(k, SH, s) do { G6_WSH(k, SH, s); if (G6_K53(k)) g6_st(&g[k], G[k]); } while (0)
#define G6_F53SH2(k, SH, a, b) do { G6_WSH2(k, SH, a, b); if (G6_K53(k)) g6_st(&g[k], G[k]); } while (0)
G6_INL void g6_slerp_calc(__m128i* G, __m128i* R, u128* g, __m128i* pacc, const int fast, const int in588)
{
    __m128i acc = *pacc;
    G6_WF(34, G6_FM(R[3], R[4]));                         /* q0 * q1 */
    G6_W(39, G6_K_C1B0);
    G6_F53(26, G6_K(0x00010203));
    G6_W(38, G6_K_C1C0);
    G6_F53(32, G6_K(0x80000000u));
    G6_W(37, G6_K_C1D0);
    G6_F53(28, _mm_setzero_si128());
    G6_W(10, G6_K_C1E0);
    G6_F53(35, G6_K(0x3F800000));
    G6_WSH(36, G6_ROT1, 34);
    G6_WSH(33, G6_ROT2, 34);
    G6_WSH(29, G6_ROT3, 34);
    G6_F53(18, G6_K(0xBAA57A2Cu));
    G6_WSH2(14, _mm_unpacklo_epi32, 35, 5);           /* shufb r35, r5, C1E0 */
    G6_WF(30, G6_FA(R[34], R[36]));
    G6_W(19, G6_K(0x3BDA90C5));
    G6_W(31, G6_K(0xBD4D8392u));
    G6_W(17, G6_K(0x3DB63A9E));
    G6_WF(27, G6_FA(R[30], R[33]));
    G6_W(16, G6_K(0xBC8BFC66u));
    G6_W(7, G6_K(0xBE5BBFCAu));
    G6_WF(23, G6_FA(R[27], R[29]));                       /* the dot product, each lane summed in its own order */
    G6_F53(25, G6_K(0x3F800001));
    G6_F53(57, G6_K(0x3F000000));
    G6_W(8, G6_K(0x3CFD10F8));
    G6_W(24, G6_K(0x3FC90FDA));
    G6_WSH(21, G6_SPLAT0, 23);
    G6_F53(70, G6_K(0x40490FDA));
    G6_F53(58, G6_K(0x3F22F983));
    G6_WSH(6, G6_SPLAT0, 21);
    G6_F53(48, G6_K(0x3FC90FD9));
    G6_F53(46, G6_K(0x33A22168));
    G6_F53(66, G6_FCGTF(R[28], R[6]));
    G6_W(20, _mm_xor_si128(G[6], G[32]));
    G6_F53(65, G6_SELB(G[6], G[20], G[66]));            /* |cos| (by the sign) */
    G6_W(22, _mm_add_epi32(G[65], G[65]));
    G6_F53(62, _mm_srai_epi32(G[65], 31));
    G6_W(2, _mm_srli_epi32(G[22], 1));
    G6_F53(43, G6_K(0xBAB24992u));
    G6_F53(44, G6_K(0x3D2AA035));
    G6_F53F(78, G6_FS(R[35], R[2]));                     /* 1 - |cos| */
    G6_WF(15, G6_FMA(R[2], R[18], R[19]));
    G6_WF(11, G6_FMA(R[2], R[31], R[17]));
    G6_WF(12, G6_FM(R[2], R[2]));
    G6_F53F(31, G6_FS(R[35], R[5]));                     /* 1 - t */
    G6_F53(41, G6_K(0xB94C8C6Du));
    G6_F53(42, G6_K(0x3C088342));
    G6_W(9, g6_frsqest_s(R[78]));
    G6_WF(13, G6_FMA(R[15], R[2], R[16]));
    G6_F53F(79, G6_FMA(R[11], R[2], R[7]));
    G6_F53F(77, G6_FM(R[12], R[12]));
    G6_F53(74, G6_FI(R[78], R[9]));
    G6_F53SH2(59, _mm_unpacklo_epi32, 14, 31);       /* shufb r14, r31, C1E0 */
    G6_F53F(75, G6_FMA(R[13], R[2], R[8]));
    G6_F53F(76, G6_FMA(R[79], R[2], R[24]));
    G6_F53(40, G6_K(0xBEFFFFDFu));
    G6_F53(38, G6_K(0xBE2AAAA1u));
    G6_F53F(72, G6_FMZ(R[74], R[78]));
    G6_F53(67, _mm_xor_si128(G[4], G[32]));
    G6_F53F(69, G6_FMA(R[75], R[77], R[76]));
    G6_F53(64, G6_K(0x3F7FBE76));
    G6_F53(13, G6_SELB(G[4], G[67], G[66]));
    G6_F53F(71, G6_FNMSZ(R[74], R[72], R[25]));
    G6_F53F(73, G6_FM(R[72], R[57]));
    G6_F53(12, G6_FCGTF(R[64], R[65]));
    G6_F53(1, G[1]);                                    /* ai -48, ai 48 */
    G6_F53F(68, G6_FMA(R[71], R[73], R[72]));
    G6_F53F(61, G6_FM(R[68], R[69]));
    G6_F53F(63, G6_FNMS(R[68], R[69], R[70]));
    G6_F53(60, G6_SELB(G[61], G[63], G[62]));
    G6_F53F(49, G6_FMA(R[59], R[60], R[28]));
    G6_F53F(55, G6_FM(R[49], R[58]));
    G6_F53(56, G6_SELB(G[57], G[55], G[32]));
    G6_F53F(54, G6_FA(R[55], R[56]));
    G6_F53(53, g6_cflts0(R[54]));
    G6_F53(45, g6_csflt0(G[53]));
    G6_F53(52, _mm_and_si128(G[53], G6_K(3)));
    G6_F53(51, _mm_and_si128(G[52], G6_K(1)));
    G6_F53(50, _mm_and_si128(G[52], G6_K(2)));
    G6_F53(23, _mm_cmpeq_epi32(G[51], _mm_setzero_si128()));
    G6_F53(22, _mm_cmpeq_epi32(G[50], _mm_setzero_si128()));
    G6_F53F(47, G6_FNMS(R[45], R[48], R[49]));
    G6_F53F(30, G6_FNMS(R[45], R[46], R[47]));
    G6_F53F(36, G6_FM(R[30], R[30]));
    G6_F53F(39, G6_FMA(R[36], R[43], R[44]));
    G6_F53F(37, G6_FMA(R[36], R[41], R[42]));
    G6_F53F(33, G6_FM(R[36], R[30]));
    G6_F53F(34, G6_FMA(R[39], R[36], R[40]));
    G6_F53F(29, G6_FMA(R[37], R[36], R[38]));
    G6_F53F(21, G6_FMA(R[34], R[36], R[35]));
    G6_F53F(27, G6_FMA(R[29], R[33], R[30]));
    G6_F53(20, G6_SELB(G[21], G[27], G[23]));
    G6_F53(19, _mm_xor_si128(G[20], G[32]));
    G6_F53(11, G6_SELB(G[19], G[20], G[22]));          /* sin (by the quadrant) */
    G6_F53SH(16, G6_SPLAT0, 11);
    G6_F53(17, g6_frest_s(G[16]));
    G6_F53(15, G6_FI(R[16], R[17]));
    G6_F53F(10, G6_FNMSZ(R[16], R[15], R[25]));
    G6_F53F(14, G6_FMZ(R[11], R[15]));
    G6_F53F(9, G6_FMA(R[10], R[14], R[14]));
    G6_F53SH(8, G6_ROT2, 9);
    G6_F53SH(7, G6_ROT1, 9);
    G6_F53SH(6, G6_SPLAT0, 8);
    G6_F53SH(2, G6_SPLAT0, 7);
    G6_F53(5, G6_SELB(G[5], G[6], G[12]));
    G6_F53(24, G6_SELB(G[31], G[2], G[12]));
    G6_F53F(4, G6_FMA(R[13], R[5], R[28]));
    G6_F53F(3, G6_FMA(R[3], R[24], R[4]));
    *pacc = acc;
}
#undef G6_F53
#undef G6_F53F
#undef G6_F53SH
#undef G6_F53SH2
#undef G6_K53

/* I: r1, r3, r4, r5 at the entry */
G6_INL int g6_53e0_run(spu_context* ctx, const __m128i* I, const int fast)
{
    __m128i G[80], R[80], acc = _mm_setzero_si128();
    G[1] = R[1] = I[0]; G[3] = R[3] = I[1]; G[4] = R[4] = I[2]; G[5] = R[5] = I[3];
    g6_slerp_calc(G, R, ctx->gpr, &acc, fast, 0);
    if (fast && g6_bad(acc))
        return 1;
    uint8_t* ls = ctx->ls;
    G6_LSW(g6_w0(I[0]) - 0x30u, I[0]);
    return 0;
}
/* 0x53E0 whole ("entrada"). Declines (0, nothing written) when the shuffle controls at LS 0xC1B0..0xC1E0 are not the
 * module's. */
static int g6_53e0(spu_context* ctx)
{
    if (!g6_slerp_consts(ctx, ctx->ls))
        return 0;
    const __m128i I[4] = { g6_ld(&ctx->gpr[1]), g6_ld(&ctx->gpr[3]), g6_ld(&ctx->gpr[4]), g6_ld(&ctx->gpr[5]) };
    if (g6_53e0_run(ctx, I, 1)) {
        G6_COUNT(0, 1);
        g6_53e0_run(ctx, I, 0);
    } else
        G6_COUNT(0, 0);
    return 1;
}

/* ---- 0xA588 ---- */
typedef struct g6_a588_in {
    __m128i i1, i3, i4, i5;                        /* the registers at the entry */
    __m128i l20, l21, l3, l4, l22, l6, l16;         /* r4 + 0x40, 0x50, 0, 0x10 (before the call), 0x20, 0x30, 0x60 */
    __m128i c3a0, c3b0, c2a0, c2b0;                 /* LS 0xC3A0, 0xC3B0 (controls, & 31), 0xC2A0 (a control), 0xC2B0 */
} g6_a588_in;
G6_INL int g6_a588_run(spu_context* ctx, const g6_a588_in* in, const int fast)
{
    __m128i G[128], R[128], acc = _mm_setzero_si128();
    u128* g = ctx->gpr;
#define G6_PSH_i19(x) _mm_shuffle_epi8((x), i19)
#define G6_PSH_i70(x) _mm_shuffle_epi8((x), i70)
    /* the entry, up to the call (the stack stores are done) */
    G6_W(20, in->l20);
    G6_W(21, in->l21);
    G6_W(80, in->i4);
    G6_W(83, in->i3);
    G6_W(3, in->l3);
    G6_W(4, in->l4);
    G6_WF(17, G6_FS(R[21], R[20]));
    G6_W(82, in->i5);
    G6_W(1, _mm_add_epi32(in->i1, G6_K(-112)));
    G6_WF(81, G6_FMA(R[17], in->i5, R[20]));            /* the translation lerp */
    G6_W(0, _mm_cvtsi32_si128(0xA5D8));                 /* spu_link(0xA5D8) */
    G6_W(5, in->i5);
    g6_slerp_calc(G, R, g, &acc, fast, 1);                 /* brsl 0x53E0 */
    /* back at 0xA5D8 */
    G6_F(17, G6_K(0x00010203));
    G6_F(23, G6_K_C1B0);
    G6_WF(13, G6_FM(R[3], R[3]));
    G6_F(24, G6_K_C1C0);
    G6_F(21, G6_K(0x3F800000));
    G6_W(5, G6_K_C1D0);
    G6_F(78, G6_K(0x3F000000));
    G6_W(22, in->l22);
    G6_W(6, in->l6);
    G6_F(16, in->l16);
    G6_WSH(11, G6_ROT1, 13);
    G6_WSH(25, G6_ROT2, 13);
    G6_WSH(9, G6_ROT3, 13);
    G6_WF(8, G6_FS(R[6], R[22]));
    G6_W(7, in->c3b0);
    G6_WF(4, G6_FA(R[13], R[11]));
    G6_F(20, _mm_setr_epi32(-1, -1, -1, 0));            /* fsmbi 0xFFF0 */
    G6_F(19, _mm_and_si128(in->c3a0, _mm_set1_epi8(31)));
    G6_F(56, _mm_setr_epi32(-1, 0, 0, 0));             /* fsmbi 0xF000 */
    G6_F(50, _mm_setr_epi32(0, 0, -1, 0));             /* fsmbi 0xF0 */
    G6_W(18, _mm_setr_epi32(0, -1, 0, 0));             /* fsmbi 0xF00 */
    G6_W(2, _mm_setr_epi32(0, 0, 0, -1));              /* fsmbi 0xF */
    G6_F(70, _mm_and_si128(G[7], _mm_set1_epi8(31)));
    G6_WF(15, G6_FA(R[4], R[25]));
    G6_F(39, _mm_and_si128(G[81], G[56]));
    G6_F(31, _mm_and_si128(G[81], G[18]));
    G6_FF(22, G6_FMA(R[8], R[82], R[22]));
    G6_W(18, _mm_and_si128(G[81], G[50]));
    G6_W(81, _mm_and_si128(G[81], G[2]));
    G6_WF(80, G6_FA(R[15], R[9]));                       /* |q|^2 */
    G6_FSH(76, G6_SPLAT0, 80);
    G6_F(79, g6_frsqest_s(R[76]));
    G6_F(74, G6_FI(R[76], R[79]));
    G6_FF(77, G6_FM(R[74], R[74]));
    G6_FF(75, G6_FM(R[74], R[78]));
    G6_FF(73, G6_FNMS(R[76], R[77], R[21]));
    G6_FF(72, G6_FMA(R[73], R[75], R[74]));
    G6_FF(71, G6_FM(R[3], R[72]));                       /* q normalized */
    G6_FF(62, G6_FA(R[71], R[71]));
    const __m128i i19 = g6_sidx(G[19]), i70 = g6_sidx(G[70]);
    G6_F(67, G6_PSH_i19(G[71]));
    G6_F(60, G6_PSH_i70(G[71]));
    G6_FF(66, G6_FM(R[67], R[62]));
    G6_FSH(69, G6_ROT3, 62);
    G6_F(68, G6_PSH_i19(G[62]));
    G6_F(63, G6_PSH_i70(G[62]));
    G6_FSH(65, G6_SPLAT0, 69);
    G6_FF(64, G6_FNMS(R[67], R[68], R[21]));
    G6_FF(61, G6_FM(R[67], R[65]));
    G6_FF(59, G6_FNMS(R[60], R[65], R[66]));
    G6_FF(58, G6_FNMS(R[60], R[63], R[64]));
    G6_FF(57, G6_FMA(R[60], R[62], R[61]));
    G6_F(55, _mm_and_si128(G[59], G[20]));
    G6_F(51, _mm_and_si128(G[58], G[20]));
    G6_F(52, G6_SELB(G[51], G[55], G[56]));
    G6_F(53, _mm_and_si128(G[57], G[20]));
    G6_F(54, G6_SELB(G[53], G[51], G[56]));
    G6_F(49, G6_SELB(G[55], G[53], G[56]));
    G6_F(38, G6_SELB(G[54], G[55], G[50]));
    G6_F(29, G6_SELB(G[52], G[53], G[50]));
    G6_F(28, G6_SELB(G[49], G[51], G[50]));             /* the matrix rows */
    G6_FSH(44, G6_SPLAT0, 38);
    G6_FSH(42, G6_SPLAT0, 29);
    G6_FSH(40, G6_SPLAT0, 28);
    G6_FSH(45, G6_ROT1, 38);
    G6_FF(37, G6_FM(R[39], R[44]));
    G6_FF(34, G6_FM(R[39], R[42]));
    G6_FSH(43, G6_ROT1, 29);
    G6_FF(14, G6_FM(R[39], R[40]));
    G6_FSH(41, G6_ROT1, 28);
    G6_FSH(36, G6_SPLAT0, 45);
    G6_FSH(35, G6_ROT2, 38);
    G6_FSH(33, G6_SPLAT0, 43);
    G6_FSH(12, G6_SPLAT0, 41);
    G6_FF(10, G6_FMA(R[31], R[36], R[37]));
    G6_FSH(32, G6_ROT2, 29);
    G6_FSH(30, G6_ROT2, 28);
    G6_FF(11, G6_FMA(R[31], R[33], R[34]));
    G6_WF(13, G6_FMA(R[31], R[12], R[14]));
    G6_FSH(26, G6_SPLAT0, 35);
    G6_FSH(25, G6_SPLAT0, 32);
    G6_FSH(8, G6_SPLAT0, 30);
    G6_FSH(27, G6_ROT3, 38);
    G6_FF(7, G6_FMA(R[18], R[26], R[10]));
    G6_FF(2, G6_FMA(R[18], R[25], R[11]));
    G6_FSH(6, G6_ROT3, 29);
    G6_WF(15, G6_FMA(R[18], R[8], R[13]));
    G6_WSH(3, G6_ROT3, 28);
    G6_FSH(4, G6_SPLAT0, 27);
    G6_FSH(5, G6_SPLAT0, 6);
    G6_FSH(9, G6_SPLAT0, 3);
    G6_FF(18, G6_FMA(R[81], R[4], R[7]));
    G6_FF(13, G6_FMA(R[81], R[5], R[2]));
    G6_FF(15, G6_FMA(R[81], R[9], R[15]));
    const int inv = g6_w0(G[16]) != 0;
    if (inv) {   /* 0xA7A0 */
        G6_F(51, _mm_setzero_si128());
        G6_F(59, G6_PSH_i19(G[13]));
        G6_F(66, G6_K(0x80000000u));
        G6_F(62, G6_PSH_i19(G[18]));
        G6_F(57, G6_PSH_i19(G[15]));
        G6_F(45, G6_K_C1E0);
        G6_FF(63, G6_FM(R[18], R[59]));
        G6_F(49, in->c2a0);
        G6_FF(58, G6_FM(R[15], R[62]));
        G6_FF(60, G6_FM(R[13], R[57]));
        G6_F(10, in->c2b0);
        G6_F(65, _mm_xor_si128(G[22], G[66]));
        G6_FSH(46, G6_SPLAT0, 65);
        G6_FF(56, G6_FNMS(R[13], R[62], R[63]));
        G6_FSH(64, G6_ROT1, 65);
        G6_FF(54, G6_FNMS(R[18], R[57], R[58]));
        G6_FSH(61, G6_ROT2, 65);
        G6_FF(55, G6_FNMS(R[15], R[59], R[60]));
        G6_FSH(39, G6_SPLAT0, 64);
        G6_FSH(35, G6_SPLAT0, 61);
        G6_F(53, G6_PSH_i19(G[56]));
        G6_F(50, G6_PSH_i19(G[54]));
        G6_F(52, G6_PSH_i19(G[55]));
        G6_FF(41, G6_FM(R[53], R[15]));
        G6_FSH2(48, _mm_unpacklo_epi32, 50, 51);
        G6_FSH2(47, _mm_unpacklo_epi32, 52, 53);
        G6_F(43, spu_xv(spu_shufb(spu_xu(G[52]), spu_xu(G[53]), spu_xu(G[49]))));
        G6_F(44, spu_xv(spu_shufb(spu_xu(G[50]), spu_xu(G[51]), spu_xu(G[49]))));
        G6_FSH(42, G6_ROT1, 41);
        G6_FSH(38, G6_ROT2, 41);
        G6_FSH2(29, _mm_unpacklo_epi32, 47, 48);
        G6_F(28, spu_xv(spu_shufb(spu_xu(G[47]), spu_xu(G[48]), spu_xu(G[49]))));
        G6_FF(37, G6_FA(R[41], R[42]));
        G6_FSH2(27, _mm_unpacklo_epi32, 43, 44);
        G6_FF(40, G6_FM(R[29], R[46]));
        G6_FF(34, G6_FA(R[37], R[38]));
        G6_FF(36, G6_FMA(R[28], R[39], R[40]));
        G6_FSH(32, G6_SPLAT0, 34);                     /* the determinant */
        G6_FF(30, G6_FMA(R[27], R[35], R[36]));
        G6_F(33, g6_frest_s(G[32]));
        G6_F(12, G6_FI(R[32], R[33]));
        G6_FF(14, G6_FNMS(R[12], R[32], R[21]));
        G6_FF(31, G6_FMA(R[14], R[12], R[12]));
        G6_W(3, _mm_and_si128(G[31], G[20]));
        G6_FF(26, G6_FMA(R[30], R[3], R[10]));
        G6_FF(16, G6_FM(R[29], R[3]));
        G6_FF(24, G6_FM(R[28], R[3]));
        G6_FF(23, G6_FM(R[27], R[3]));
    }
    if (fast && g6_bad(acc))
        return 1;
    uint8_t* ls = ctx->ls;
    const uint32_t o = g6_w0(G[83]);
    if (inv) {
        G6_LSW(o + 0x30u, G[26]); G6_LSW(o, G[16]); G6_LSW(o + 0x10u, G[24]); G6_LSW(o + 0x20u, G[23]);
    } else {
        G6_LSW(o, G[18]); G6_LSW(o + 0x10u, G[13]); G6_LSW(o + 0x20u, G[15]); G6_LSW(o + 0x30u, G[22]);
    }
    /* 0xA768: the epilogue */
    G6_F(3, G[83]);
    G6_F(0, G6_LSR(g6_w0(G[1]) + 0x80u));
    G6_F(1, _mm_add_epi32(G[1], G6_K(112)));
    const uint32_t sp = g6_w0(G[1]);
    G6_F(80, G6_LSR(sp - 0x10u));
    G6_F(81, G6_LSR(sp - 0x20u));
    G6_F(82, G6_LSR(sp - 0x30u));
    G6_F(83, G6_LSR(sp - 0x40u));
    G6_F(126, G6_LSR(sp - 0x50u));
    return 0;
#undef G6_PSH_i19
#undef G6_PSH_i70
}
/* 0xA588 whole ("entrada"), its call of 0x53E0 included: the call's bracket (SPU_CALL_END's fast branch: drain_ret_pc
 * 0, the module's image) is done here. Declines (0, nothing written) with an interrupt pending (the lifted 0xA7A0 path
 * polls), when SPU_CALL_END would not take its fast branch, or when the slerp's controls at LS 0xC1B0..0xC1E0 are not
 * the module's or a store of the call would land on them. The local-store accesses go in the lifted order. */
static int g6_a588(spu_context* ctx)
{
    if (SPU_X_IRQ(ctx))
        return 0;
    if (!(g_spu_drain_split > 0 && !g_spu_trampoline_fn && !ctx->irq_frame && g_spu_depth_max &&
          ctx->host_depth + 1u < g_spu_depth_max))
        return 0;
    u128* g = ctx->gpr;
    uint8_t* ls = ctx->ls;
    g6_a588_in in;
    in.i1 = g6_ld(&g[1]); in.i3 = g6_ld(&g[3]); in.i4 = g6_ld(&g[4]); in.i5 = g6_ld(&g[5]);
    const uint32_t sp = g6_w0(in.i1), p4 = g6_w0(in.i4), sp2 = sp - 112u;
    if (!g6_slerp_consts(ctx, ls) || g6_on_consts(sp - 0x10u) || g6_on_consts(sp - 0x20u) || g6_on_consts(sp - 0x30u) ||
        g6_on_consts(sp - 0x40u) || g6_on_consts(sp - 0x50u) || g6_on_consts(sp - 0x70u) || g6_on_consts(sp + 0x10u) ||
        g6_on_consts(sp2 - 0x30u))
        return 0;
    in.l20 = G6_LSR(p4 + 0x40u);
    in.l21 = G6_LSR(p4 + 0x50u);
    G6_LSW(sp - 0x10u, g6_ld(&g[80]));
    G6_LSW(sp - 0x40u, g6_ld(&g[83]));
    in.l3 = G6_LSR(p4);
    in.l4 = G6_LSR(p4 + 0x10u);
    G6_LSW(sp - 0x20u, g6_ld(&g[81]));
    G6_LSW(sp - 0x30u, g6_ld(&g[82]));
    G6_LSW(sp + 0x10u, g6_ld(&g[0]));
    G6_LSW(sp - 0x50u, g6_ld(&g[126]));
    G6_LSW(sp - 0x70u, in.i1);
    G6_LSW(sp2 - 0x30u, _mm_add_epi32(in.i1, G6_K(-112)));   /* 0x53E0's [r1 - 0x30] = r1 */
    in.l22 = G6_LSR(p4 + 0x20u);
    in.l6 = G6_LSR(p4 + 0x30u);
    in.l16 = G6_LSR(p4 + 0x60u);
    in.c3a0 = G6_LSR(0xC3A0u);
    in.c3b0 = G6_LSR(0xC3B0u);
    in.c2a0 = G6_LSR(0xC2A0u);
    in.c2b0 = G6_LSR(0xC2B0u);
    /* the call's bracket: 0x53E0's SPU_RET (pc = the link), SPU_CALL_END's fast branch */
    ctx->pc = 0xA5D8;
    ctx->drain_ret_pc = 0;
    ctx->image_id = ctx->module_img_a00 ? ctx->module_img_a00 : ctx->image_id;
    if (g6_a588_run(ctx, &in, 1)) {
        G6_COUNT(1, 1);
        g6_a588_run(ctx, &in, 0);
    } else
        G6_COUNT(1, 0);
    return 1;
}

/* ---- 0x5C40 (in 0x59C0): the distance constraints, Gauss-Seidel ----
 * A pass takes the 64-byte record at r43: a header of four words, each two particle indices (A: the high halfword, B:
 * the low halfword & r38), the rest lengths (four lanes, one per constraint), the weights of the A and B ends; the
 * particles are quadwords at r34 + index * 64. It reads the 8 particles, takes d = B - A per constraint, len^2 =
 * x^2 + (y^2 + (z^2 + eps)), one Newton step of the square root from the rest length (rest - (rest^2 - len^2) / (2
 * rest)), the correction factor 1 - rest / len, scales the deltas by it, the stiffness r37 and the end weights, and
 * writes A + correction, B - correction in the lifted order (A0 B0 A1 B1 A2 B2 A3 B3: a particle shared by two
 * constraints of the record ends as the later write; the next pass reads what this one wrote). r41 sums |factor|.
 * Every pass but the last ("antes", the loop's own label as `destino`: the lifted loop runs the last pass and sets the
 * temporaries); only r41, r43, r44 and the local store carry from pass to pass. Each pass is computed in full, its float
 * results tested (g6_chk), and written only when none was suspect: else the native stops there and the lifted loop does
 * that pass on (an exact one). frest of four different lanes: the table by vpermd (no gathers on Zen 2). */
G6_INL __m128i g6_frest_v(__m128i x)
{
    const __m256i i = _mm256_castsi128_si256(_mm_srli_epi32(x, 18));   /* bits 18..22: the table index */
    const int* t = (const int*)spu_frest_fraction_lut;
    const __m256i a = _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(t + 0)), i);
    const __m256i b = _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(t + 8)), i);
    const __m256i c = _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(t + 16)), i);
    const __m256i d = _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(t + 24)), i);
    const __m256 s3 = _mm256_castsi256_ps(_mm256_slli_epi32(i, 28)), s4 = _mm256_castsi256_ps(_mm256_slli_epi32(i, 27));
    const __m256 ab = _mm256_blendv_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), s3);
    const __m256 cd = _mm256_blendv_ps(_mm256_castsi256_ps(c), _mm256_castsi256_ps(d), s3);
    const __m128i fr = _mm_and_si128(_mm256_castsi256_si128(_mm256_castps_si256(_mm256_blendv_ps(ab, cd, s4))),
                                     _mm_set1_epi32(0x7FFFFF));
    const __m128i e = _mm_and_si128(_mm_srli_epi32(x, 23), _mm_set1_epi32(0xFF));
    __m128i re = _mm_andnot_si128(_mm_cmpgt_epi32(e, _mm_set1_epi32(252)), _mm_sub_epi32(_mm_set1_epi32(253), e));
    re = _mm_or_si128(re, _mm_and_si128(_mm_cmpeq_epi32(e, _mm_setzero_si128()), _mm_set1_epi32(255)));
    return _mm_or_si128(_mm_or_si128(_mm_and_si128(x, G6_SGN), _mm_slli_epi32(re, 23)), fr);
}
G6_INL int g6_eq4(const u128* r, __m128i k) { return _mm_test_all_ones(_mm_cmpeq_epi32(g6_ld(r), k)); }
/* the registers the 0x5C40 code above the loop sets, as the passes below use them: r35 = 0 (shufb's zero fill), the
 * index extraction (word 0 of r39/r40: the low/high halfword), the selects (fsmbi masks) and the shuffles of the
 * transposes (LS 0xC220..0xC280) */
G6_INL int g6_5c40_regs(const u128* g)
{
    return g6_eq4(&g[35], _mm_setzero_si128()) && g[39]._u32[0] == 0x10100203u && g[40]._u32[0] == 0x10100001u &&
           g6_eq4(&g[46], _mm_setr_epi32(-1, -1, 0, 0)) && g6_eq4(&g[42], _mm_setr_epi32(0, -1, -1, 0)) &&
           g6_eq4(&g[53], _mm_setr_epi32(-1, 0, -1, 0)) && g6_eq4(&g[36], _mm_setr_epi32(0, 0, 0, -1)) &&
           g6_eq4(&g[56], _mm_setr_epi32(0x00010203, 0x18191A1B, 0x04050607, 0x10111213)) &&
           g6_eq4(&g[54], _mm_setr_epi32(0x18191A1B, 0x10111213, 0x00010203, 0x04050607)) &&
           g6_eq4(&g[55], _mm_setr_epi32(0x04050607, 0x08090A0B, 0x18191A1B, 0x14151617)) &&
           g6_eq4(&g[49], _mm_setr_epi32(0x0C0D0E0F, 0x00010203, 0x10111213, 0x1C1D1E1F)) &&
           g6_eq4(&g[50], _mm_setr_epi32(0x04050607, 0x08090A0B, 0x14151617, 0x18191A1B)) &&
           g6_eq4(&g[48], _mm_setr_epi32(0x1C1D1E1F, 0x00010203, 0x0C0D0E0F, (int)0x80808080u)) &&
           g6_eq4(&g[51], _mm_setr_epi32(0x04050607, 0x18191A1B, 0x0C0D0E0F, (int)0x80808080u));
}
/* d0..d3 (one quadword per constraint) to x, y, z across the constraints, and back with w = +0 */
#define G6_T3(D0, D1, D2, D3, X, Y, Z) do {                                                                      \
        const __m128i lo01_ = _mm_unpacklo_epi32(D0, D1), lo23_ = _mm_unpacklo_epi32(D2, D3);                  \
        X = _mm_unpacklo_epi64(lo01_, lo23_);                                                                  \
        Y = _mm_unpackhi_epi64(lo01_, lo23_);                                                                  \
        Z = _mm_unpacklo_epi64(_mm_unpackhi_epi32(D0, D1), _mm_unpackhi_epi32(D2, D3));                        \
    } while (0)
#define G6_T4(X, Y, Z, C0, C1, C2, C3) do {                                                                      \
        const __m128i xy0_ = _mm_unpacklo_epi32(X, Y), xy1_ = _mm_unpackhi_epi32(X, Y);                        \
        const __m128i z0_ = _mm_unpacklo_epi32(Z, _mm_setzero_si128()), z1_ = _mm_unpackhi_epi32(Z, _mm_setzero_si128()); \
        C0 = _mm_unpacklo_epi64(xy0_, z0_);                                                                    \
        C1 = _mm_unpackhi_epi64(xy0_, z0_);                                                                    \
        C2 = _mm_unpacklo_epi64(xy1_, z1_);                                                                    \
        C3 = _mm_unpackhi_epi64(xy1_, z1_);                                                                    \
    } while (0)
static int g6_59c0_5c40(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[47]._u32[0] - g[44]._u32[0];   /* the passes left: until r44 reaches r47 */
    if (n < 2u || n > 0x10000u || !g6_5c40_regs(g))
        return 0;
    uint8_t* ls = ctx->ls;
    const int fast = 1;
    const uint32_t base = g[34]._u32[0], bmask = g[38]._u32[0];
    const __m128i ONE = g6_ld(&g[45]), TWO = g6_ld(&g[57]), EPS = g6_ld(&g[52]), STIFF = g6_ld(&g[37]);
    __m128i SUM = g6_ld(&g[41]);
    uint32_t rec = g[43]._u32[0], k = 0;
    for (; k < n - 1u; k++, rec += 64u) {
        __m128i acc = _mm_setzero_si128();
        const __m128i H = G6_LSR(rec), REST = G6_LSR(rec + 0x10u), WA = G6_LSR(rec + 0x20u), WB = G6_LSR(rec + 0x30u);
        const uint32_t w0 = (uint32_t)_mm_extract_epi32(H, 0), w1 = (uint32_t)_mm_extract_epi32(H, 1);
        const uint32_t w2 = (uint32_t)_mm_extract_epi32(H, 2), w3 = (uint32_t)_mm_extract_epi32(H, 3);
        const uint32_t a0 = base + ((w0 >> 16) << 6), b0 = base + (((w0 & 0xFFFFu) & bmask) << 6);
        const uint32_t a1 = base + ((w1 >> 16) << 6), b1 = base + (((w1 & 0xFFFFu) & bmask) << 6);
        const uint32_t a2 = base + ((w2 >> 16) << 6), b2 = base + (((w2 & 0xFFFFu) & bmask) << 6);
        const uint32_t a3 = base + ((w3 >> 16) << 6), b3 = base + (((w3 & 0xFFFFu) & bmask) << 6);
        const __m128i A0 = G6_LSR(a0), B0 = G6_LSR(b0), A1 = G6_LSR(a1), B1 = G6_LSR(b1);
        const __m128i A2 = G6_LSR(a2), B2 = G6_LSR(b2), A3 = G6_LSR(a3), B3 = G6_LSR(b3);
        /* 1 / (2 rest), refined (r72, r79, r11, r65, r61) */
        const __m128i R72 = G6_FM(TWO, REST);
        const __m128i R11 = G6_FI(R72, g6_frest_v(G6_P(R72)));
        const __m128i R61 = G6_FMA(G6_FNMS(R11, R72, ONE), R11, R11);
        /* the deltas, across the constraints (r6 r2 r12 r5; r70 r7 r31) */
        const __m128i D0 = G6_FS(B0, A0), D1 = G6_FS(B1, A1), D2 = G6_FS(B2, A2), D3 = G6_FS(B3, A3);
        __m128i X, Y, Z;
        G6_T3(D0, D1, D2, D3, X, Y, Z);
        const __m128i L2 = G6_FMA(X, X, G6_FMA(Y, Y, G6_FMA(Z, Z, EPS)));      /* r26 r24 r62 */
        const __m128i R9 = G6_FNMS(G6_FMS(REST, REST, L2), R61, REST);         /* r59 r9: the length */
        const __m128i R32 = G6_FI(R9, g6_frest_v(G6_P(R9)));
        const __m128i R3 = G6_FMA(G6_FNMS(R32, R9, ONE), R32, R32);            /* r10 r3: 1 / length */
        const __m128i F = G6_FNMS(R3, REST, ONE), Fg = G6_P(F);                /* r69: 1 - rest / length */
        const __m128i SY = G6_FM(G6_FM(Y, F), STIFF), SZ = G6_FM(G6_FM(Z, F), STIFF);   /* r6 r8, r5 r2 */
        const __m128i SX = G6_FM(G6_FM(X, F), STIFF);                                   /* r4 r79 */
        const __m128i YA = G6_FM(SY, WA), ZA = G6_FM(SZ, WA), ZB = G6_FM(SZ, WB);       /* r65 r77 r72 */
        const __m128i YB = G6_FM(SY, WB), XA = G6_FM(SX, WA), XB = G6_FM(SX, WB);       /* r62 r76 r66 */
        __m128i CA0, CA1, CA2, CA3, CB0, CB1, CB2, CB3;
        G6_T4(XA, YA, ZA, CA0, CA1, CA2, CA3);     /* r59 r7 r2 r76 */
        G6_T4(XB, YB, ZB, CB0, CB1, CB2, CB3);     /* r9 r4 r79 r72 */
        const __m128i N0 = G6_FA(A0, CA0), M0 = G6_FS(B0, CB0), N1 = G6_FA(A1, CA1), M1 = G6_FS(B1, CB1);
        const __m128i N2 = G6_FA(A2, CA2), M2 = G6_FS(B2, CB2), N3 = G6_FA(A3, CA3), M3 = G6_FS(B3, CB3);
        /* r12 (the factor where positive), r70/r66 (where negative), r65 r41: the sum */
        const __m128i R12 = _mm_and_si128(Fg, _mm_cmpgt_epi32(Fg, _mm_setzero_si128()));
        const __m128i R66 = _mm_and_si128(Fg, _mm_cmpgt_epi32(_mm_setzero_si128(), Fg));
        const __m128i S2 = G6_FS(G6_FA(SUM, R12), R66);
        if (g6_bad(acc))
            break;   /* a suspect result: this pass and the rest to the lifted loop */
        G6_LSW(a0, G6_P(N0)); G6_LSW(b0, G6_P(M0)); G6_LSW(a1, G6_P(N1)); G6_LSW(b1, G6_P(M1));
        G6_LSW(a2, G6_P(N2)); G6_LSW(b2, G6_P(M2)); G6_LSW(a3, G6_P(N3)); G6_LSW(b3, G6_P(M3));
        SUM = S2;
    }
    G6_COUNT(2, k == n - 1u ? 0 : 1);
    if (k == 0)
        return 0;
    g6_st(&g[41], G6_P(SUM));
    g6_st(&g[43], _mm_add_epi32(g6_ld(&g[43]), _mm_set1_epi32((int)(64u * k))));
    g6_st(&g[44], _mm_add_epi32(g6_ld(&g[44]), _mm_set1_epi32((int)k)));
    return 1;
}
#undef G6_T3
#undef G6_T4

/* ---- 0x4ED0 (in 0x4450): the points against a capsule ----
 * A pass takes the point at r44: its position P (r44 - 0x10) and its previous one Q (r44); projects P on the segment
 * (start r20, direction r23, 1 / |d|^2 r31: t clamped to [r32, r46]), the closest point C, the radius there (r35 t +
 * r36 (1 - t)), the distance |P - C| (frsqest, fi, a Newton step; 0 under the smallest normal), the normal (P - C) /
 * (|P - C| + r29) by frest, fi and a Newton step, and (P - Q - radius) . normal. A contact (every lane of dist - r40
 * below r32, or of that plus the dot) is 0x4FD8: a 96-byte record at r21 + 96 r33 (the point's index r52 put into its
 * first quadword, a quadword at r15 + 184 rotated in, the contact point, the normal, the radius, the push), r33 + 1,
 * r38 + 1; the loop leaves (to 0x4B24) when r33 reaches r82. Then 0x50B4: the next point.
 * Every pass writes the same temporaries (the contact path's are among the head's), and the lifted code always runs
 * the loop's last pass, which writes them all before reading any: what carries from pass to pass is r44, r52, r33,
 * r38 and the local store. The native is a "depois_rotulo" hook (after the label: it runs at every arrival there, back
 * edges included); from the pass at the label it does the passes, contacts included, and leaves to the lifted code the
 * last pass, a pass whose contact would fill the buffer (the exit) and a pass with a suspect float result (each pass's
 * every float op is tested before its stores). */
/* fcgt where both operands are finite (exponent < 255): the integer keys of spu_fcgt (zero for exponent 0, else the
 * signed magnitude) order them as cmpgt_ps does under DAZ (a denormal is a zero, -0 == +0). The invariants it meets are
 * checked finite at the entry, and a float result with exponent 255 fails the pass's test (the pass goes to the lifted
 * code: its compares' results are not used). */
#define G6_FGT(a, b) _mm_castps_si128(_mm_cmpgt_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b)))
typedef struct g6_4ed0_k {
    __m128i r20, r23, r31, r46, r32, r35, r36, r29, r40;   /* the segment, the clamp, the radii, eps, the threshold */
    __m128i i63, r1, r15, r21;                              /* the contact path: the control (r47 & 31), addresses */
    uint32_t r82;                                           /* the contact buffer's size */
    int s29;                                                /* r29 a splat: the frest/frsqest inputs are */
} g6_4ed0_k;
/* frsqest of any four lanes (spu_frsqest) */
G6_INL __m128i g6_frsqest_v(__m128i x)
{
    uint32_t v[4];
    _mm_storeu_si128((__m128i*)(void*)v, x);
    for (int i = 0; i < 4; i++) {
        const uint32_t e = (v[i] >> 23) & 0xFFu;
        v[i] = ((e == 0u ? 0xFFu : 190u - (e + 1u) / 2u) << 23) | (spu_frsqest_fraction_lut[(v[i] >> 18) & 0x3Fu] & 0x7FFFFFu);
    }
    return _mm_loadu_si128((const __m128i*)(const void*)v);
}
/* one pass at r44 = p with the counters r33, r52; 0 done (a contact: its stores done, *contact 1), 1 left to the lifted
 * code (a suspect result, or a contact that fills the buffer) */
G6_INL int g6_4ed0_pass(spu_context* ctx, uint8_t* ls, const g6_4ed0_k* K, uint32_t p, __m128i R33, __m128i R52,
                        int* contact)
{
    const int fast = 1;
    __m128i acc = _mm_setzero_si128();
    const __m128i ONE = _mm_set1_epi32(0x3F800000), HALF = _mm_set1_epi32(0x3F000000);
    const __m128i Pp = G6_LSR(p - 0x10u), Qp = G6_LSR(p);
    const __m128i R68a = G6_FM(G6_FS(Pp, K->r20), K->r23);                           /* r70 r68 */
    const __m128i R42a = G6_FA(G6_FA(R68a, G6_ROT1(R68a)), G6_ROT2(R68a));          /* r69 r41 r34 r42 */
    const __m128i R65a = G6_FM(G6_SPLAT0(R42a), K->r31);                            /* r67 r65: t */
    const __m128i R11a = G6_SELB(G6_P(R65a), K->r46, G6_FGT(R65a, K->r46));       /* r66 r11 */
    const __m128i R64a = G6_SELB(K->r32, R11a, G6_FGT(R11a, K->r32));             /* r3 r64 */
    const __m128i R11 = G6_FMA(K->r23, R64a, K->r20);                                /* the closest point */
    const __m128i R63 = G6_FS(K->r46, R64a);
    const __m128i R41 = G6_FS(Pp, R11);
    const __m128i R45 = G6_FMA(K->r36, R63, G6_FM(K->r35, R64a));                   /* r45: the radius */
    const __m128i R61 = G6_FM(R41, R41);
    const __m128i R12 = G6_FS(G6_FS(Pp, Qp), R45);                                  /* r12 */
    const __m128i R6a = G6_FA(G6_FA(R61, G6_ROT1(R61)), G6_ROT2(R61));              /* r62 r10 r5 r6 */
    const __m128i G78 = G6_SPLAT0(G6_P(R6a));                                        /* r78: |P - C|^2 */
    const __m128i R76 = G6_FGT(G78, _mm_set1_epi32(0x00800000));
    const __m128i R8 = G6_FI(G78, g6_frsqest_s(G78));                               /* r4 r8 */
    const __m128i R77 = G6_FMA(G6_FNMS(G78, G6_FM(R8, R8), ONE), G6_FM(R8, HALF), R8);   /* r2 r79 r9 r77 */
    const __m128i R74a = G6_SELB(_mm_setzero_si128(), G6_P(G6_FM(R77, G78)), R76);  /* r75 r74: the distance */
    const __m128i R70 = G6_FA(R74a, K->r29), G70 = G6_P(R70);
    const __m128i R6 = G6_FS(R74a, K->r40);
    const __m128i R73a = G6_FGT(K->r32, R6);
    const __m128i R69 = G6_FI(G70, K->s29 ? g6_frest_s(G70) : g6_frest_v(G70));                                 /* r72 r69 */
    const __m128i R34 = G6_FM(R41, G6_FMA(G6_FNMS(R69, R70, ONE), R69, R69));       /* r68 r34: the normal */
    const __m128i R67 = G6_FM(R12, R34);
    const __m128i R2 = G6_SPLAT0(G6_FA(G6_FA(R67, G6_ROT1(R67)), G6_ROT2(R67)));   /* r42 r66 r65 r3 r2 */
    const __m128i R74 = G6_FGT(K->r32, G6_FA(R2, R6));                             /* r75 r74 */
    /* r64: gb of r73 is 15 (every lane); else r72 for r74 */
    const int c = (_mm_movemask_ps(_mm_castsi128_ps(R73a)) == 0xF) || (_mm_movemask_ps(_mm_castsi128_ps(R74)) == 0xF);
    *contact = c;
    if (!c)
        return g6_bad(acc);
    /* 0x4FD8 */
    if (!(K->r82 > g6_w0(R33) + 1u))
        return 1;   /* this contact fills the buffer: the lifted code leaves the loop */
    const __m128i G12 = G6_P(R12), G34 = G6_P(R34);
    const __m128i R68 = _mm_shuffle_epi8(G34, K->i63);
    const __m128i R74c = G6_FM(R34, _mm_shuffle_epi8(G12, K->i63));                 /* r78 r74 */
    const __m128i R64 = G6_FMA(R34, K->r40, R11);
    const __m128i R3 = _mm_slli_epi32(_mm_add_epi32(_mm_add_epi32(R33, R33), R33), 5);
    const __m128i R77c = _mm_add_epi32(K->r21, R3);
    const uint32_t ra = g6_w0(R77c);                                                 /* r21 + r3 */
    /* a record over the controls at 0xC1B0/0xC1C0 (each pass's head reads them): the lifted code does that pass */
    if (((0xC1B0u - G6_LINE(ra)) & SPU_LS_MASK) <= 0x50u || ((0xC1C0u - G6_LINE(ra)) & SPU_LS_MASK) <= 0x50u)
        return 1;
    const __m128i R75 = G6_LSR(g6_w0(K->r15) + 184u);
    const __m128i R72 = G6_LSR(ra);
    const __m128i R73 = spu_xv(spu_chx(spu_xu(K->r1), spu_xu(R3)));
    const __m128i R67c = spu_xv(spu_rotqby(spu_xu(R75), spu_xu(_mm_add_epi32(K->r15, _mm_set1_epi32(184)))));
    const __m128i R71 = G6_FNMS(G12, R68, R74c);
    const __m128i R70c = spu_xv(spu_shufb(spu_xu(R52), spu_xu(R72), spu_xu(R73)));
    const __m128i R61c = _mm_setr_epi32(-1, -1, -1, 0);
    const __m128i R41c = _mm_and_si128(_mm_shuffle_epi8(G6_P(R71), K->i63), R61c);    /* r69 r41 */
    const __m128i R7 = G6_FM(R41c, R68);
    const __m128i R65c = spu_xv(spu_shufb(spu_xu(R67c), spu_xu(R70c), spu_chd(spu_xu(K->r1), 2)));   /* r66 = r70 */
    const __m128i R62 = G6_FNMS(G34, _mm_shuffle_epi8(R41c, K->i63), R7);            /* r12 r62 */
    const __m128i R50 = _mm_and_si128(_mm_shuffle_epi8(G6_P(R62), K->i63), R61c);     /* r4 r50 */
    const __m128i R5 = G6_FM(R50, R50);
    const __m128i R78 = G6_FA(G6_SPLAT0(G6_FA(G6_FA(R5, G6_ROT1(R5)), G6_ROT2(R5))), K->r29);   /* r10 r6 r60 r2 r9 r78 */
    const __m128i G78c = G6_P(R78);
    const __m128i R57 = G6_FI(G78c, K->s29 ? g6_frsqest_s(G78c) : g6_frsqest_v(G78c));                             /* r8 r57 */
    const __m128i R48 = G6_FMA(G6_FNMS(R78, G6_FM(R57, R57), ONE), G6_FM(R57, HALF), R57);   /* r79 r58 r56 r48 */
    const __m128i R49 = G6_FM(R50, R48);
    if (g6_bad(acc))
        return 1;
    G6_LSW(ra, R70c);
    G6_LSW(ra + 0x10u, _mm_setzero_si128());   /* r50 (fsmbi 0) */
    G6_LSW(ra, R65c);
    G6_LSW(ra + 0x50u, G6_P(R64));
    G6_LSW(ra + 0x40u, G6_P(R45));
    G6_LSW(ra + 0x20u, G34);
    G6_LSW(ra + 0x30u, G6_P(R49));
    return 0;
}
static int g6_4450_4ed0(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[51]._u32[0] - g[52]._u32[0];   /* the passes left: until r52 reaches r51 */
    uint8_t* ls = ctx->ls;
    if (n < 2u || n > 0x100000u)
        return 0;
    if (!_mm_test_all_ones(_mm_cmpeq_epi32(G6_LSR(0xC1B0), G6_K_C1B0)) ||
        !_mm_test_all_ones(_mm_cmpeq_epi32(G6_LSR(0xC1C0), G6_K_C1C0)))
        return 0;
    g6_4ed0_k K;
    K.r20 = g6_ld(&g[20]); K.r23 = g6_ld(&g[23]); K.r31 = g6_ld(&g[31]); K.r46 = g6_ld(&g[46]); K.r32 = g6_ld(&g[32]);
    K.r35 = g6_ld(&g[35]); K.r36 = g6_ld(&g[36]); K.r29 = g6_ld(&g[29]); K.r40 = g6_ld(&g[40]);
    K.i63 = g6_sidx(_mm_and_si128(g6_ld(&g[47]), _mm_set1_epi8(31)));
    K.r1 = g6_ld(&g[1]); K.r15 = g6_ld(&g[15]); K.r21 = g6_ld(&g[21]); K.r82 = g[82]._u32[0];
    /* the invariants the compares meet, finite; r29 a splat or not */
    {
        const __m128i e = _mm_set1_epi32(0x7F800000);
        const __m128i inf = _mm_or_si128(_mm_cmpeq_epi32(_mm_and_si128(K.r46, e), e), _mm_cmpeq_epi32(_mm_and_si128(K.r32, e), e));
        if (!_mm_testz_si128(inf, inf))
            return 0;
        K.s29 = _mm_test_all_ones(_mm_cmpeq_epi32(K.r29, G6_SPLAT0(K.r29)));
    }
    const uint32_t p0 = g[44]._u32[0];
    const __m128i R52_0 = g6_ld(&g[52]);
    __m128i R33 = g6_ld(&g[33]), R38 = g6_ld(&g[38]);
    uint32_t k = 0;
    for (; k < n - 1u; k++) {
        int c;
        if (g6_4ed0_pass(ctx, ls, &K, p0 + 64u * k, R33, _mm_add_epi32(R52_0, _mm_set1_epi32((int)k)), &c))
            break;
        if (c) {
            R33 = _mm_add_epi32(R33, _mm_set1_epi32(1));
            R38 = _mm_add_epi32(R38, _mm_set1_epi32(1));
        }
    }
    G6_COUNT(3, k == n - 1u ? 0 : 1);
    if (k == 0)
        return 0;
    g6_st(&g[52], _mm_add_epi32(R52_0, _mm_set1_epi32((int)k)));
    g6_st(&g[44], _mm_add_epi32(g6_ld(&g[44]), _mm_set1_epi32((int)(64u * k))));
    g6_st(&g[33], R33);
    g6_st(&g[38], R38);
    return 1;
}

/* ---- 0x4138 (in 0x40B8): a particle against a plane, 96-byte records at r16 ----
 * A pass: the particle index (a halfword of the record's first quadword, rotqby by r16 + 14, & r32), the particle at
 * r18 + index * 64 (position P, w taken as 1; P1 at +0x10, P2 at +0x20); the plane (r16 + 0x50, its normal r16 + 0x20)
 * gives a distance d = (P - O) . N, clamped (<= 0), into the record's word 2 (r16 + 0x10); P moved by -min(...) N
 * (w from LS 0xC420); the velocity (P - P1 + r23 - r16 + 0x40) . N against the record's word 0, clamped by r29 and the
 * friction terms into word 0/1 of r16 + 0x10; P2's word 1 set to 1; P1 = new P - (...). The lifted pass stores and
 * reads back the same lines (r16 + 0x10, the particle): when the particle's three lines, the record's six and LS 0xC420
 * do not meet, those reads give what the pass wrote, and the pass is computed in full, its float results tested,
 * then stored (the last value of each line); else, or with a suspect result, the native stops there and the lifted loop
 * does that pass on. Every pass but the last ("antes", the loop's own label as `destino`); only r16, r22 and the local
 * store carry from pass to pass (the lifted last pass writes every temporary before reading it). */
G6_INL int g6_4138_regs(const u128* g)
{
    return g6_eq4(&g[17], _mm_set1_epi32(0x00010203)) && g6_eq4(&g[21], G6_K_C1B0) && g6_eq4(&g[20], G6_K_C1C0) &&
           g6_eq4(&g[27], _mm_setr_epi32(0, 0, 0, -1)) && g6_eq4(&g[31], _mm_setr_epi32(0, 0, -1, 0)) &&
           g6_eq4(&g[30], _mm_setr_epi32(-1, 0, 0, 0)) && g6_eq4(&g[25], _mm_setr_epi32(0, -1, 0, 0)) &&
           g6_eq4(&g[24], _mm_set1_epi32((int)0x80000000u)) && g6_eq4(&g[19], _mm_setzero_si128());
}
G6_INL int g6_meets(uint32_t a, uint32_t lo, uint32_t len)   /* line a in [lo, lo + len) (lines, mod the store) */
{
    return ((G6_LINE(a) - G6_LINE(lo)) & SPU_LS_MASK) < len;
}
static int g6_40b8_4138(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[26]._u32[0] - g[22]._u32[0];   /* the passes left: until r22 reaches r26 */
    if (n < 2u || n > 0x100000u || !g6_4138_regs(g))
        return 0;
    uint8_t* ls = ctx->ls;
    const int fast = 1;
    const __m128i ONE = g6_ld(&g[28]), R23 = g6_ld(&g[23]), R29 = g6_ld(&g[29]);
    const __m128i M27 = _mm_setr_epi32(0, 0, 0, -1), M31 = _mm_setr_epi32(0, 0, -1, 0), M30 = _mm_setr_epi32(-1, 0, 0, 0);
    const __m128i M25 = _mm_setr_epi32(0, -1, 0, 0), ZERO = _mm_setzero_si128();
    const uint32_t mask = g[32]._u32[0], base = g[18]._u32[0], r16 = g[16]._u32[0];
    uint32_t k = 0;
    for (; k < n - 1u; k++) {
        const uint32_t rec = r16 + 96u * k;
        const __m128i H = G6_LSR(rec), R34 = G6_LSR(rec + 0x10u), R60 = G6_LSR(rec + 0x20u);
        const __m128i R37 = G6_LSR(rec + 0x30u), R58 = G6_LSR(rec + 0x40u), R48 = G6_LSR(rec + 0x50u);
        const uint32_t idx = g6_w0(spu_xv(spu_rotqby(spu_xu(H), spu_xu(_mm_cvtsi32_si128((int)(rec + 14u)))))) & mask;
        const uint32_t pa = base + (idx << 6);
        /* the lines the pass stores (r16 + 0x10, the particle's three) apart from the ones it reads back */
        if (g6_meets(pa, rec, 0x60u) || g6_meets(pa + 0x10u, rec, 0x60u) || g6_meets(pa + 0x20u, rec, 0x60u) ||
            g6_meets(0xC420u, rec + 0x10u, 0x10u) || g6_meets(0xC420u, pa, 0x10u))
            break;
        __m128i acc = _mm_setzero_si128();
        const __m128i P = G6_LSR(pa), P1 = G6_LSR(pa + 0x10u), P2 = G6_LSR(pa + 0x20u), C = G6_LSR(0xC420u);
        const __m128i R9 = G6_SELB(P, ONE, M27);
        const __m128i R45 = G6_FM(R60, G6_FS(R9, R48));                                      /* r47 r45 */
        const __m128i G4 = G6_SPLAT0(G6_P(G6_FA(G6_FA(R45, G6_ROT1(R45)), G6_ROT2(R45))));   /* r46 r44 r43 r42 r4 */
        const __m128i R38 = _mm_andnot_si128(G6_FGT(G4, ZERO), G4);                         /* r41 r39 r38 */
        const __m128i R33 = G6_SPLAT0(G6_ROT2(R34));                                        /* r14 r33 */
        const __m128i R36 = G6_FA(R33, R38);
        const __m128i R69 = G6_FS(G4, R38);
        const __m128i R13 = G6_SPLAT0(_mm_and_si128(G6_P(R36), G6_FGT(ZERO, R36)));        /* r37 r35 r13 */
        const __m128i R11 = G6_SELB(R34, R13, M31);
        const __m128i R12 = G6_FS(R13, R33);
        const __m128i R79 = G6_FMA(R60, _mm_xor_si128(G6_P(R12), G6_SGN), R9);             /* r3 r79 */
        const __m128i R62 = G6_FA(G6_FS(P, P1), R23);                                       /* r5 r62 (r6 = P) */
        const __m128i R76 = G6_FS(R62, R58);
        const __m128i R78 = G6_SELB(G6_P(R79), C, M27);
        const __m128i R74 = G6_FM(R76, R60);
        const __m128i R64 = G6_SPLAT0(R11);                                                  /* r77 = r11 */
        const __m128i R68 = G6_FA(R69, G6_SPLAT0(G6_FA(G6_FA(R74, G6_ROT1(R74)), G6_ROT2(R74))));   /* r75 r73 r72 r71 r70 */
        const __m128i R66 = G6_FA(R64, R68);
        const __m128i R45b = G6_SPLAT0(_mm_and_si128(G6_P(R66), G6_FGT(ZERO, R66)));       /* r67 r65 r45 */
        const __m128i R61 = G6_FS(R45b, R64);
        const __m128i R42 = G6_SELB(R11, R45b, M30);                                         /* r63 = r11 */
        const __m128i R50 = _mm_xor_si128(R45b, G6_SGN);
        const __m128i R39 = G6_FNMS(R60, R61, R62);
        const __m128i R44 = G6_SPLAT0(G6_ROT1(R42));                                         /* r59 r44 */
        const __m128i R55 = G6_FM(R37, G6_FS(R39, R58));                                     /* r57 r55 */
        const __m128i R48b = G6_FM(G6_SPLAT0(G6_FA(G6_FA(R55, G6_ROT1(R55)), G6_ROT2(R55))), R29);  /* r56 r54 r53 r52 r51 r48 */
        const __m128i G48 = G6_P(R48b);
        const __m128i R47 = G6_SELB(G48, R50, G6_FGT(G48, R50));                             /* r49 r47 */
        const __m128i R43 = G6_SELB(R45b, R47, G6_FGT(R47, R45b));                           /* r46 r43 */
        const __m128i R41 = G6_SELB(R42, R43, M25);
        const __m128i R35 = G6_FNMS(R37, G6_FS(R43, R44), R39);                             /* r38 r35 */
        const __m128i R34b = G6_SELB(P2, ONE, M25);
        const __m128i R12b = G6_FS(R78, G6_FS(R35, R23));                                    /* r33 r12 (r13 = r78) */
        if (g6_bad(acc))
            break;
        G6_LSW(pa, R78);
        G6_LSW(rec + 0x10u, R41);
        G6_LSW(pa + 0x20u, R34b);
        G6_LSW(pa + 0x10u, G6_P(R12b));
    }
    G6_COUNT(4, k == n - 1u ? 0 : 1);
    if (k == 0)
        return 0;
    g6_st(&g[16], _mm_add_epi32(g6_ld(&g[16]), _mm_set1_epi32((int)(96u * k))));
    g6_st(&g[22], _mm_add_epi32(g6_ld(&g[22]), _mm_set1_epi32((int)k)));
    return 1;
}

#else   /* not the PS5's build: the lifted code */
static int g6_53e0(spu_context* ctx) { (void)ctx; return 0; }
static int g6_a588(spu_context* ctx) { (void)ctx; return 0; }
static int g6_59c0_5c40(spu_context* ctx) { (void)ctx; return 0; }
static int g6_4450_4ed0(spu_context* ctx) { (void)ctx; return 0; }
static int g6_40b8_4138(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
