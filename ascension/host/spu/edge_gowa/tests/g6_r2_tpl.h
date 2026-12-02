/* jobmod_1bdd67b54c3b_e7F60, the joints job: round-2 natives (v00.35), ours. Included after g6_1bdd67b54c3b.h (its
 * helpers, its float ops and its 0xA588 statements are used here).
 *   0x9FB8 (in 0x9F48), g6_9f48_9fb8_fill: the debug fill (r8 = ilh 0xAEAE) of r2 bytes at r5, every pass but the
 *   last, as g6_9f48_9fb8 does it (the same contract: an "antes" hook with the loop's own label as `destino`; r2 -= the
 *   bytes done, r5 += them, in every lane), but the stores as a block: the lines the loop stores are a0, a0 + 16, ...
 *   (a0 = r5's line; spu_xls_write masks every address to its line), so where they do not run past the local store's
 *   end they are one contiguous run of the same 16 bytes (r8 in the local store's byte order), stored 32 (AVX2) or 16
 *   bytes at a time; where they would wrap, one quadword at a time through spu_xls_write as before.
 *   0x7520 (in 0x73E0), g6_73e0_7520: the inner loop of 0x73E0's skinning blend, every pass but the last (an "antes"
 *   hook before loc_00007520, `destino` the label; the loop always has its last pass lifted). A pass takes the joint
 *   index at the halfword r82, calls 0xA588 for that joint's matrix (keys at r92 + 112 * index, t = r93, the matrix at
 *   r1 + 32), multiplies the joint's 4x4 block at r89 + 64 * index by it (four rows, each lane's sum in the lifted
 *   order) and adds the rows times the weight word at r81 into r86, r84, r87, r85; r83 += 1, r82 += 2, r81 += 4; the
 *   loop ends when r83 reaches 4 (word 0). Here the call is inlined and the joints of up to four passes are done at
 *   once: 0xA588's statements as g6_a588_run has them (copied by tests/mk_g6r2.py for two joints a ymm and two ymm at a
 *   time: one 0xA588 is a long chain of dependent ops, four interleaved cost little more than one), fast ops only,
 *   without its register stores or its call bracket, and its stack stores
 *   (its saves, 0x53E0's frame store, the matrix at r1 + 32) done once, for the last pass the native does: every call
 *   writes the same lines (the stack pointer does not move in the loop), so the local store then holds what the
 *   lifted passes leave, provided nothing the native reads is among those lines -- it declines (0) or stops when a line
 *   it reads (the index, the keys, the 4x4 block, the weight, the module's controls at 0xC1B0..0xC1E0, 0xC2A0, 0xC2B0,
 *   0xC3A0, 0xC3B0) is among r1 - 0xA0 .. r1 + 0x5F. It declines when SPU_CALL_END would not take its fast branch (the
 *   bracket then does more than host_depth/drain_ret_pc/image_id, which the lifted last pass sets again). A pass with
 *   a float result |r| >= 0x7F7FFFFF (where the lifted op takes its exact path; g6_a588 then redoes the call with
 *   spu_helpers.h's ops) is not done: the native stops before it. Also stops at a pending interrupt and after 0x10000
 *   passes. Only the registers the loop carries are written (r81..r87): the lifted last pass rewrites every other
 *   register a pass writes, the call's included.
 *   At the user's save (v00.34) the loop was 126 samples lifted, and most of g6_a588's 407 came from its calls.
 * tests/test_g6_fill.c and tests/test_g6_7520.c check them against the lifted code (copied out of the lift), every
 * register, the whole local store and the call bracket's context fields. */
#ifndef GOWA_G6_R2_1BDD67B54C3B_H
#define GOWA_G6_R2_1BDD67B54C3B_H
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
#include "g6_1bdd67b54c3b.h"   /* first: edge_hooks.py includes the module's headers in the order its hooks name them */

static int g6_9f48_9fb8_fill(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[2]._u32[0];
    if (n <= 16u || (n & 15u) || n > SPU_LS_SIZE)
        return 0;
    const uint32_t a = g[5]._u32[0], done = n - 16u, a0 = a & (SPU_LS_MASK & ~0xFu);
    uint8_t* ls = ctx->ls;
    /* r8 as the local store holds it (each word big-endian) */
    const __m128i h = _mm_shuffle_epi8(_mm_load_si128((const __m128i*)&g[8]),
                                       _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12));
#if !defined(SPU_LS_NO_HOOKS)   /* spu_xls_write is spu_ls_write128 then (the local-store hooks): every store through it */
    if (0) {
#else
    if (a0 + done <= SPU_LS_SIZE) {
#endif
        uint8_t* p = ls + a0;
        uint32_t o = 0;
#if defined(__AVX2__)
        const __m256i hh = _mm256_broadcastsi128_si256(h);
        for (; o + 128u <= done; o += 128u) {
            _mm256_storeu_si256((__m256i*)(p + o), hh);
            _mm256_storeu_si256((__m256i*)(p + o + 32u), hh);
            _mm256_storeu_si256((__m256i*)(p + o + 64u), hh);
            _mm256_storeu_si256((__m256i*)(p + o + 96u), hh);
        }
        for (; o + 32u <= done; o += 32u)
            _mm256_storeu_si256((__m256i*)(p + o), hh);
#endif
        for (; o < done; o += 16u)
            _mm_storeu_si128((__m128i*)(p + o), h);
    } else {
        const u128 v = g[8];
        for (uint32_t o = 0; o < done; o += 16u)
            spu_xls_write(ctx, ls, a + o, v);
    }
    for (int i = 0; i < 4; i++) {
        g[2]._u32[i] -= done;
        g[5]._u32[i] += done;
    }
    return 1;
}

#if defined(G6_NATIVE)   /* g6_1bdd67b54c3b.h's AVX2/FMA build under SPU_XFLOAT_RESULT_CHECK */
/* ---- 0xA588 for two joints at a time: one in each 128-bit half of a ymm ----
 * The statements of gy_slerp and gy_a588_rows are g6_slerp_calc and g6_a588_run, converted by tests/mk_g6r2.py:
 * each op is the 128-bit form's, lane for lane, in both halves; nothing crosses between the halves. */
#include "edge_lut.h"   /* the frest/frsqest tables without gathers */
#define GY_INL static inline __attribute__((always_inline))
GY_INL __m256 gy_f(__m256i x) { return _mm256_castsi256_ps(x); }
GY_INL __m256i gy_i(__m256 x) { return _mm256_castps_si256(x); }
#define GY_SGN _mm256_set1_epi32((int)0x80000000u)
GY_INL __m256i gy_chk(__m256i acc, __m256 r) { const __m256i b = gy_i(r); return _mm256_max_epu32(acc, _mm256_add_epi32(b, b)); }
GY_INL __m256i gy_pz(__m256i r) { return gy_i(_mm256_add_ps(gy_f(r), _mm256_setzero_ps())); }
GY_INL __m256i gyf_fa(__m256i a, __m256i b, __m256i* acc)
{
    const __m256 r = _mm256_add_ps(gy_f(a), gy_f(b));
    *acc = gy_chk(*acc, r);
    return gy_i(r);
}
GY_INL __m256i gyf_fs(__m256i a, __m256i b, __m256i* acc)
{
    const __m256 r = _mm256_add_ps(gy_f(a), gy_f(_mm256_xor_si256(b, GY_SGN)));
    *acc = gy_chk(*acc, r);
    return gy_i(r);
}
GY_INL __m256i gyf_fm(__m256i a, __m256i b, __m256i* acc)
{
    const __m256 r = _mm256_mul_ps(gy_f(a), gy_f(b));
    *acc = gy_chk(*acc, r);
    return gy_i(r);
}
GY_INL __m256i gyf_fma(__m256i a, __m256i b, __m256i c, __m256i* acc)
{
    const __m256 r = _mm256_fmadd_ps(gy_f(a), gy_f(b), gy_f(c));
    *acc = gy_chk(*acc, r);
    return gy_i(r);
}
GY_INL __m256i gyf_fnms(__m256i a, __m256i b, __m256i c, __m256i* acc)   /* c - a * b */
{
    const __m256 r = _mm256_fmadd_ps(gy_f(_mm256_xor_si256(a, GY_SGN)), gy_f(b), gy_f(c));
    *acc = gy_chk(*acc, r);
    return gy_i(r);
}
GY_INL __m256i gyf_fms(__m256i a, __m256i b, __m256i c, __m256i* acc)    /* a * b - c */
{
    const __m256 r = _mm256_fmadd_ps(gy_f(a), gy_f(b), gy_f(_mm256_xor_si256(c, GY_SGN)));
    *acc = gy_chk(*acc, r);
    return gy_i(r);
}
/* g6_z: a factor with exponent 0 makes both +0 (the SPU's product of a zero and anything is +0) */
GY_INL __m256i gy_z(__m256i a, __m256i b)
{
    const __m256i e = _mm256_set1_epi32(0x7F800000), z = _mm256_setzero_si256();
    return _mm256_or_si256(_mm256_cmpeq_epi32(_mm256_and_si256(a, e), z), _mm256_cmpeq_epi32(_mm256_and_si256(b, e), z));
}
GY_INL __m256i gyf_fmz(__m256i a, __m256i b, __m256i* acc)
{
    const __m256i z = gy_z(a, b);
    return gyf_fm(_mm256_andnot_si256(z, a), _mm256_andnot_si256(z, b), acc);
}
GY_INL __m256i gyf_fnmsz(__m256i a, __m256i b, __m256i c, __m256i* acc)
{
    const __m256i z = gy_z(a, b);
    return gyf_fnms(_mm256_andnot_si256(z, a), _mm256_andnot_si256(z, b), c, acc);
}
/* some lane of the half's |result| >= 0x7F7FFFFF */
G6_INL int gy_bad128(__m128i acc) { return g6_bad(acc); }
#define GY_P(x) gy_pz(x)
#define GY_W(k, e) (G[k] = (e), R[k] = G[k])
#define GY_WF(k, e) (R[k] = (e), G[k] = GY_P(R[k]))
#define GY_WSH(k, SH, s) (G[k] = SH(G[s]), R[k] = SH(R[s]))
#define GY_WSH2(k, SH, a, b) (G[k] = SH(G[a], G[b]), R[k] = SH(R[a], R[b]))
#define GY_FA(a, b) gyf_fa((a), (b), &acc)
#define GY_FS(a, b) gyf_fs((a), (b), &acc)
#define GY_FM(a, b) gyf_fm((a), (b), &acc)
#define GY_FMZ(a, b) gyf_fmz((a), (b), &acc)
#define GY_FMA(a, b, c) gyf_fma((a), (b), (c), &acc)
#define GY_FNMS(a, b, c) gyf_fnms((a), (b), (c), &acc)
#define GY_FNMSZ(a, b, c) gyf_fnmsz((a), (b), (c), &acc)
#define GY_FMS(a, b, c) gyf_fms((a), (b), (c), &acc)
/* G6_FCGTF in a fast run: the ordered compare (its operands are finite when the run passes its test) */
#define GY_FCGTF(a, b) gy_i(_mm256_cmp_ps(gy_f(a), gy_f(b), _CMP_GT_OQ))
#define GY_FI(a, b) gy_fi((a), (b))
#define GY_SELB(a, b, c) _mm256_or_si256(_mm256_andnot_si256((c), (a)), _mm256_and_si256((b), (c)))
#define GY_K(v) _mm256_set1_epi32((int)(v))
#define GY_SETR(a, b, c, d) _mm256_setr_epi32((int)(a), (int)(b), (int)(c), (int)(d), (int)(a), (int)(b), (int)(c), (int)(d))
#define GY_CVT(x) GY_SETR((x), 0, 0, 0)
#define GY_SPLAT0(x) _mm256_shuffle_epi32((x), 0)
#define GY_ROT1(x) _mm256_shuffle_epi32((x), _MM_SHUFFLE(0, 3, 2, 1))
#define GY_ROT2(x) _mm256_shuffle_epi32((x), _MM_SHUFFLE(1, 0, 3, 2))
#define GY_ROT3(x) _mm256_shuffle_epi32((x), _MM_SHUFFLE(2, 1, 0, 3))
#define GY_K_C1B0 GY_SETR(0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213)
#define GY_K_C1C0 GY_SETR(0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617)
#define GY_K_C1D0 GY_SETR(0x0C0D0E0F, 0x10111213, 0x14151617, 0x18191A1B)
#define GY_K_C1E0 GY_SETR(0x00010203, 0x10111213, 0x04050607, 0x14151617)
#define GY_PSH_i19(x) _mm256_shuffle_epi8((x), i19)
#define GY_PSH_i70(x) _mm256_shuffle_epi8((x), i70)
GY_INL __m256i gy_sidx(__m256i c) { return _mm256_xor_si256(_mm256_and_si256(c, _mm256_set1_epi8(0x0F)), _mm256_set1_epi8(3)); }
/* g6_frsqest_s / g6_frest_s in each half: the table rule on the half's word 0, splat */
GY_INL __m256i gy_frsqest_s(__m256i x)
{
    x = _mm256_shuffle_epi32(x, 0);
    const __m256i e = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), _mm256_set1_epi32(0x3F));
    const __m256i r0 = _mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(e, _mm256_set1_epi32(1)), 1));
    const __m256i re = _mm256_blendv_epi8(r0, _mm256_set1_epi32(0xFF), _mm256_cmpeq_epi32(e, _mm256_setzero_si256()));
    const __m256i fr = _mm256_and_si256(edge_lut64(spu_frsqest_fraction_lut, idx), _mm256_set1_epi32(0x7FFFFF));
    return _mm256_or_si256(_mm256_slli_epi32(re, 23), fr);
}
GY_INL __m256i gy_frest_s(__m256i x)
{
    x = _mm256_shuffle_epi32(x, 0);
    const __m256i e = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), _mm256_set1_epi32(0x1F));
    __m256i re = _mm256_sub_epi32(_mm256_set1_epi32(253), e);
    re = _mm256_blendv_epi8(re, _mm256_setzero_si256(), _mm256_cmpgt_epi32(e, _mm256_set1_epi32(252)));
    re = _mm256_blendv_epi8(re, _mm256_set1_epi32(255), _mm256_cmpeq_epi32(e, _mm256_setzero_si256()));
    const __m256i fr = _mm256_and_si256(edge_lut32(spu_frest_fraction_lut, idx), _mm256_set1_epi32(0x7FFFFF));
    return _mm256_or_si256(_mm256_or_si256(_mm256_and_si256(x, GY_SGN), _mm256_slli_epi32(re, 23)), fr);
}
/* spu_fi, lane for lane (its SSE4.1 form) */
GY_INL __m256i gy_fi(__m256i a, __m256i b)
{
    const __m256i e = b, y = _mm256_and_si256(a, _mm256_set1_epi32(0x7FFFF));
    const __m256i sign = _mm256_and_si256(e, GY_SGN);
    const __m256i exp = _mm256_and_si256(_mm256_srli_epi32(e, 23), _mm256_set1_epi32(0xFF));
    const __m256i A = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(e, 10), _mm256_set1_epi32(0x1FFF)),
                                      _mm256_set1_epi32(1 << 13));
    const __m256i P = _mm256_mullo_epi32(_mm256_and_si256(e, _mm256_set1_epi32(0x3FF)), y);
    const __m256i m1 = _mm256_sub_epi32(_mm256_slli_epi32(A, 18), _mm256_srli_epi32(_mm256_add_epi32(P, _mm256_set1_epi32(1)), 1));
    const __m256i low = _mm256_cmpgt_epi32(m1, _mm256_set1_epi32(-1));
    const __m256i frac = _mm256_and_si256(_mm256_blendv_epi8(_mm256_srli_epi32(m1, 8), _mm256_srli_epi32(m1, 7), low),
                                          _mm256_set1_epi32(0x7FFFFF));
    const __m256i exp2 = _mm256_add_epi32(exp, low);
    const __m256i zero = _mm256_or_si256(_mm256_cmpeq_epi32(exp, _mm256_setzero_si256()),
                                         _mm256_cmpeq_epi32(exp2, _mm256_setzero_si256()));
    return _mm256_andnot_si256(zero, _mm256_or_si256(_mm256_or_si256(sign, _mm256_slli_epi32(exp2, 23)), frac));
}
/* g6_cflts0 (cflts by 173) and g6_csflt0 (csflt by 155), lane for lane */
GY_INL __m256i gy_cflts0(__m256i x)
{
    const __m256i be = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i sat = _mm256_cmpgt_epi32(be, _mm256_set1_epi32(157));
    const __m256i r = _mm256_blendv_epi8(_mm256_cvttps_epi32(gy_f(x)),
                                         _mm256_xor_si256(_mm256_set1_epi32(0x7FFFFFFF), _mm256_srai_epi32(x, 31)), sat);
    return _mm256_andnot_si256(_mm256_cmpeq_epi32(be, _mm256_setzero_si256()), r);
}
GY_INL __m256i gy_csflt0(__m256i x) { return gy_i(_mm256_cvtepi32_ps(x)); }
/* spu_shufb in each half (its SSE4.1 form: the special selectors too) */
GY_INL __m256i gy_shufb(__m256i a, __m256i b, __m256i c)
{
    const __m256i idx = _mm256_xor_si256(_mm256_and_si256(c, _mm256_set1_epi8(0x0F)), _mm256_set1_epi8(3));
    __m256i r = _mm256_blendv_epi8(_mm256_shuffle_epi8(a, idx), _mm256_shuffle_epi8(b, idx), _mm256_slli_epi16(c, 3));
    if (_mm256_movemask_epi8(c)) {
        const __m256i mC0 = _mm256_cmpeq_epi8(_mm256_and_si256(c, _mm256_set1_epi8((char)0xC0)), _mm256_set1_epi8((char)0xC0));
        const __m256i mE0 = _mm256_cmpeq_epi8(_mm256_and_si256(c, _mm256_set1_epi8((char)0xE0)), _mm256_set1_epi8((char)0xE0));
        r = _mm256_blendv_epi8(r, _mm256_blendv_epi8(mC0, _mm256_set1_epi8((char)0x80), mE0), c);
    }
    return r;
}
/* the inversion flag (word 0 of 0x60(r4)) of each half: bit 0 the low joint, bit 1 the high one */
GY_INL int gy_flag(__m256i x) { return (_mm256_extract_epi32(x, 0) != 0) | (_mm256_extract_epi32(x, 4) != 0) << 1; }
GY_INL __m256i gy_pair(__m128i lo, __m128i hi) { return _mm256_set_m128i(hi, lo); }
typedef struct gy_a588_in {
    __m256i i1, i3, i4, i5;
    __m256i l20, l21, l3, l4, l22, l6, l16;
    __m256i c3a0, c3b0, c2a0, c2b0;
} gy_a588_in;
GY_INL void gy_slerp(__m256i* G, __m256i* R, __m256i* pacc)
{
@SLERP2@
    *pacc = acc;
}
/* 0xA588's math for two joints: rows[k] = each joint's row k (the inverted matrix's where its flag is set) */
GY_INL void gy_a588_rows(const gy_a588_in* in, __m256i* rows, __m256i* pacc)
{
@A588ROWS2@
    const __m256i m = _mm256_setr_epi32(-(inv & 1), -(inv & 1), -(inv & 1), -(inv & 1),
                                        -((inv >> 1) & 1), -((inv >> 1) & 1), -((inv >> 1) & 1), -((inv >> 1) & 1));
    rows[0] = _mm256_blendv_epi8(G[18], G[16], m);
    rows[1] = _mm256_blendv_epi8(G[13], G[24], m);
    rows[2] = _mm256_blendv_epi8(G[15], G[23], m);
    rows[3] = _mm256_blendv_epi8(G[22], G[26], m);
    *pacc = acc;
}
#undef GY_PSH_i19
#undef GY_PSH_i70

/* ---- 0xA588 for four joints at a time: two ymm, every op on both (two dependency chains interleaved, statement by
 * statement: one 0xA588 is a long chain of dependent ops, so four in flight cost little more than one) ---- */
typedef struct y2 { __m256i a, b; } y2;
#define GZ_INL GY_INL
#define Y2_OP2(name, f) GZ_INL y2 name(y2 x, y2 y) { y2 r; r.a = f(x.a, y.a); r.b = f(x.b, y.b); return r; }
#define Y2_OP1(name, f) GZ_INL y2 name(y2 x) { y2 r; r.a = f(x.a); r.b = f(x.b); return r; }
Y2_OP2(y2_xor, _mm256_xor_si256)
Y2_OP2(y2_and, _mm256_and_si256)
Y2_OP2(y2_add, _mm256_add_epi32)
Y2_OP2(y2_cmpeq, _mm256_cmpeq_epi32)
Y2_OP2(y2_unpacklo, _mm256_unpacklo_epi32)
Y2_OP2(y2_shuf8, _mm256_shuffle_epi8)
GZ_INL y2 y2_srai(y2 x, int n) { y2 r; r.a = _mm256_srai_epi32(x.a, n); r.b = _mm256_srai_epi32(x.b, n); return r; }
GZ_INL y2 y2_srli(y2 x, int n) { y2 r; r.a = _mm256_srli_epi32(x.a, n); r.b = _mm256_srli_epi32(x.b, n); return r; }
GZ_INL y2 y2_zero(void) { y2 r; r.a = r.b = _mm256_setzero_si256(); return r; }
GZ_INL y2 y2_set1_8(char c) { y2 r; r.a = r.b = _mm256_set1_epi8(c); return r; }
GZ_INL y2 y2_dup(__m256i v) { y2 r; r.a = r.b = v; return r; }
GZ_INL y2 gz_pz(y2 x) { y2 r; r.a = gy_pz(x.a); r.b = gy_pz(x.b); return r; }
#define Y2_F2(name, f) GZ_INL y2 name(y2 x, y2 y, y2* acc) { y2 r; r.a = f(x.a, y.a, &acc->a); r.b = f(x.b, y.b, &acc->b); return r; }
#define Y2_F3(name, f) GZ_INL y2 name(y2 x, y2 y, y2 z, y2* acc) \
    { y2 r; r.a = f(x.a, y.a, z.a, &acc->a); r.b = f(x.b, y.b, z.b, &acc->b); return r; }
Y2_F2(gzf_fa, gyf_fa)
Y2_F2(gzf_fs, gyf_fs)
Y2_F2(gzf_fm, gyf_fm)
Y2_F2(gzf_fmz, gyf_fmz)
Y2_F3(gzf_fma, gyf_fma)
Y2_F3(gzf_fnms, gyf_fnms)
Y2_F3(gzf_fnmsz, gyf_fnmsz)
Y2_F3(gzf_fms, gyf_fms)
GZ_INL __m256i gy_fcgtf_(__m256i a, __m256i b) { return GY_FCGTF(a, b); }
GZ_INL __m256i gy_selb_(__m256i a, __m256i b, __m256i c) { return GY_SELB(a, b, c); }
GZ_INL __m256i gy_splat0_(__m256i x) { return GY_SPLAT0(x); }
GZ_INL __m256i gy_rot1_(__m256i x) { return GY_ROT1(x); }
GZ_INL __m256i gy_rot2_(__m256i x) { return GY_ROT2(x); }
GZ_INL __m256i gy_rot3_(__m256i x) { return GY_ROT3(x); }
Y2_OP2(gz_fcgtf, gy_fcgtf_)
Y2_OP2(gz_fi, gy_fi)
GZ_INL y2 gz_selb(y2 a, y2 b, y2 c) { y2 r; r.a = gy_selb_(a.a, b.a, c.a); r.b = gy_selb_(a.b, b.b, c.b); return r; }
Y2_OP1(gz_splat0, gy_splat0_)
Y2_OP1(gz_rot1, gy_rot1_)
Y2_OP1(gz_rot2, gy_rot2_)
Y2_OP1(gz_rot3, gy_rot3_)
Y2_OP1(gz_sidx, gy_sidx)
Y2_OP1(gz_frsqest_s, gy_frsqest_s)
Y2_OP1(gz_frest_s, gy_frest_s)
Y2_OP1(gz_cflts0, gy_cflts0)
Y2_OP1(gz_csflt0, gy_csflt0)
GZ_INL y2 gz_shufb(y2 a, y2 b, y2 c) { y2 r; r.a = gy_shufb(a.a, b.a, c.a); r.b = gy_shufb(a.b, b.b, c.b); return r; }
GZ_INL int gz_flag(y2 x) { return gy_flag(x.a) | gy_flag(x.b) << 2; }
#define GZ_P(x) gz_pz(x)
#define GZ_W(k, e) (G[k] = (e), R[k] = G[k])
#define GZ_WF(k, e) (R[k] = (e), G[k] = GZ_P(R[k]))
#define GZ_WSH(k, SH, s) (G[k] = SH(G[s]), R[k] = SH(R[s]))
#define GZ_WSH2(k, SH, a, b) (G[k] = SH(G[a], G[b]), R[k] = SH(R[a], R[b]))
#define GZ_FA(a, b) gzf_fa((a), (b), &acc)
#define GZ_FS(a, b) gzf_fs((a), (b), &acc)
#define GZ_FM(a, b) gzf_fm((a), (b), &acc)
#define GZ_FMZ(a, b) gzf_fmz((a), (b), &acc)
#define GZ_FMA(a, b, c) gzf_fma((a), (b), (c), &acc)
#define GZ_FNMS(a, b, c) gzf_fnms((a), (b), (c), &acc)
#define GZ_FNMSZ(a, b, c) gzf_fnmsz((a), (b), (c), &acc)
#define GZ_FMS(a, b, c) gzf_fms((a), (b), (c), &acc)
#define GZ_FCGTF(a, b) gz_fcgtf((a), (b))
#define GZ_FI(a, b) gz_fi((a), (b))
#define GZ_SELB(a, b, c) gz_selb((a), (b), (c))
#define GZ_K(v) y2_dup(GY_K(v))
#define GZ_SETR(a, b, c, d) y2_dup(GY_SETR((a), (b), (c), (d)))
#define GZ_CVT(x) y2_dup(GY_CVT(x))
#define GZ_SPLAT0 gz_splat0
#define GZ_ROT1 gz_rot1
#define GZ_ROT2 gz_rot2
#define GZ_ROT3 gz_rot3
#define GZ_K_C1B0 y2_dup(GY_K_C1B0)
#define GZ_K_C1C0 y2_dup(GY_K_C1C0)
#define GZ_K_C1D0 y2_dup(GY_K_C1D0)
#define GZ_K_C1E0 y2_dup(GY_K_C1E0)
#define GZ_PSH_i19(x) y2_shuf8((x), i19)
#define GZ_PSH_i70(x) y2_shuf8((x), i70)
typedef struct gz_a588_in {
    y2 i1, i3, i4, i5;
    y2 l20, l21, l3, l4, l22, l6, l16;
    y2 c3a0, c3b0, c2a0, c2b0;
} gz_a588_in;
GZ_INL void gz_slerp(y2* G, y2* R, y2* pacc)
{
@SLERP4@
    *pacc = acc;
}
/* 0xA588's math for four joints (joint k in half k & 1 of ymm k >> 1): rows[r] = each joint's row r */
GZ_INL void gz_a588_rows(const gz_a588_in* in, y2* rows, y2* pacc)
{
@A588ROWS4@
    const __m256i ma = _mm256_setr_epi32(-(inv & 1), -(inv & 1), -(inv & 1), -(inv & 1),
                                         -((inv >> 1) & 1), -((inv >> 1) & 1), -((inv >> 1) & 1), -((inv >> 1) & 1));
    const __m256i mb = _mm256_setr_epi32(-((inv >> 2) & 1), -((inv >> 2) & 1), -((inv >> 2) & 1), -((inv >> 2) & 1),
                                         -((inv >> 3) & 1), -((inv >> 3) & 1), -((inv >> 3) & 1), -((inv >> 3) & 1));
    static const int pr[4] = { 18, 13, 15, 22 }, iv[4] = { 16, 24, 23, 26 };
    for (int k = 0; k < 4; k++) {
        rows[k].a = _mm256_blendv_epi8(G[pr[k]].a, G[iv[k]].a, ma);
        rows[k].b = _mm256_blendv_epi8(G[pr[k]].b, G[iv[k]].b, mb);
    }
    *pacc = acc;
}
#undef GZ_PSH_i19
#undef GZ_PSH_i70

#ifndef G6R_7520_CAP
#define G6R_7520_CAP 0x10000u
#endif
G6_INL __m128i g6r_word(const uint8_t* ls, uint32_t a)   /* word 0 of rotqby(LS[a], a): the word at a, in its line */
{
    const uint8_t* q = ls + (a & (SPU_LS_MASK & ~0xFu));
    const uint32_t o = a & 15u;
    return _mm_set1_epi32((int)((uint32_t)q[o] << 24 | (uint32_t)q[(o + 1u) & 15u] << 16 |
                                (uint32_t)q[(o + 2u) & 15u] << 8 | q[(o + 3u) & 15u]));
}
G6_INL __m128i g6r_p0(__m128i r) { return g6_pz(_mm_castsi128_ps(r)); }
/* one row of the block times the matrix, the lifted order: ((b0 R0 + b1 R1) + b2 R2) + b3 R3, each op + 0.0 */
G6_INL __m128i g6r_row(__m128i b, const __m128i* R, __m128i* acc)
{
    __m128i t = g6r_p0(g6f_fm(R[0], G6_SPLAT0(b), acc));
    t = g6r_p0(g6f_fma(R[1], _mm_shuffle_epi32(b, _MM_SHUFFLE(1, 1, 1, 1)), t, acc));
    t = g6r_p0(g6f_fma(R[2], _mm_shuffle_epi32(b, _MM_SHUFFLE(2, 2, 2, 2)), t, acc));
    return g6r_p0(g6f_fma(R[3], _mm_shuffle_epi32(b, _MM_SHUFFLE(3, 3, 3, 3)), t, acc));
}
static int g6_73e0_7520(spu_context* ctx)
{
    if (SPU_X_IRQ(ctx))
        return 0;
    if (!(g_spu_drain_split > 0 && !g_spu_trampoline_fn && !ctx->irq_frame && g_spu_depth_max &&
          ctx->host_depth + 1u < g_spu_depth_max))
        return 0;
    u128* g = ctx->gpr;
    uint8_t* ls = ctx->ls;
    __m128i v83 = g6_ld(&g[83]), v82 = g6_ld(&g[82]), v81 = g6_ld(&g[81]);
    if ((uint32_t)_mm_cvtsi128_si32(v83) + 1u == 4u)
        return 0;   /* the first pass is the last */
    if (!g6_slerp_consts(ctx, ls))
        return 0;
    const uint32_t L = SPU_LS_MASK & ~0xFu;
    const __m128i i1 = g6_ld(&g[1]);
    const uint32_t sp = g6_w0(i1), flo = (sp - 0xA0u) & L;
    /* a line among those 0xA588 writes: r1 - 0xA0 .. r1 + 0x5F (in lines, wrapping) */
#define G6R_HIT(a) (((((uint32_t)(a) & L) - flo) & SPU_LS_MASK) <= 0x100u)
    if (G6R_HIT(0xC1B0u) || G6R_HIT(0xC1C0u) || G6R_HIT(0xC1D0u) || G6R_HIT(0xC1E0u) || G6R_HIT(0xC2A0u) ||
        G6R_HIT(0xC2B0u) || G6R_HIT(0xC3A0u) || G6R_HIT(0xC3B0u))
        return 0;
    gy_a588_in in;
    in.i1 = _mm256_broadcastsi128_si256(i1);
    in.i3 = _mm256_broadcastsi128_si256(_mm_add_epi32(i1, G6_K(32)));
    in.i5 = _mm256_broadcastsi128_si256(g6_ld(&g[93]));
    in.c3a0 = _mm256_broadcastsi128_si256(G6_LSR(0xC3A0u)); in.c3b0 = _mm256_broadcastsi128_si256(G6_LSR(0xC3B0u));
    in.c2a0 = _mm256_broadcastsi128_si256(G6_LSR(0xC2A0u)); in.c2b0 = _mm256_broadcastsi128_si256(G6_LSR(0xC2B0u));
    const uint32_t r92 = g[92]._u32[0], r89 = g[89]._u32[0];
    __m128i a84 = g6_ld(&g[84]), a85 = g6_ld(&g[85]), a86 = g6_ld(&g[86]), a87 = g6_ld(&g[87]);
    __m128i l83 = v83, l82 = v82, l81 = v81, LR[4] = { v83, v83, v83, v83 };   /* the last pass done: its entry, its rows */
    uint32_t n = 0;
    for (;;) {
        /* the next passes, up to four (two ymm of joints): each not the last, none reading a line of the frame */
        uint32_t p4[4], pb[4], m = 0;
        __m128i e83[4], e82[4], e81[4];
        {
            __m128i c83 = v83, c82 = v82, c81 = v81;
            while (m < 4u && n + m < (uint32_t)(G6R_7520_CAP)) {
                if ((uint32_t)_mm_cvtsi128_si32(c83) + 1u == 4u)
                    break;
                const uint32_t r82 = g6_w0(c82), r81 = g6_w0(c81);
                const uint8_t* hq = ls + (r82 & L);
                const uint32_t ho = r82 & 15u, idx = (uint32_t)hq[ho] << 8 | hq[(ho + 1u) & 15u];
                const uint32_t k4 = r92 + ((idx << 7) - (idx << 4)), kb = r89 + (idx << 6);
                if (G6R_HIT(r82) || G6R_HIT(r81) || G6R_HIT(k4) || G6R_HIT(k4 + 0x10u) || G6R_HIT(k4 + 0x20u) ||
                    G6R_HIT(k4 + 0x30u) || G6R_HIT(k4 + 0x40u) || G6R_HIT(k4 + 0x50u) || G6R_HIT(k4 + 0x60u) ||
                    G6R_HIT(kb) || G6R_HIT(kb + 0x10u) || G6R_HIT(kb + 0x20u) || G6R_HIT(kb + 0x30u))
                    break;
                p4[m] = k4; pb[m] = kb; e83[m] = c83; e82[m] = c82; e81[m] = c81;
                c83 = _mm_add_epi32(c83, G6_K(1));
                c82 = _mm_add_epi32(c82, G6_K(2));
                c81 = _mm_add_epi32(c81, G6_K(4));
                m++;
            }
        }
        if (!m)
            break;
        /* the joints' matrices, four at once (joint k in half k & 1 of ymm k >> 1; a place not needed repeats joint 0) */
        y2 RZ[4], accZ;
        {
            gz_a588_in z;
            uint32_t q[4];
            for (uint32_t k = 0; k < 4u; k++) q[k] = p4[k < m ? k : 0u];
#define G6R_Z(f, off) do { z.f.a = gy_pair(G6_LSR(q[0] + (off)), G6_LSR(q[1] + (off))); \
                           z.f.b = gy_pair(G6_LSR(q[2] + (off)), G6_LSR(q[3] + (off))); } while (0)
            z.i1 = y2_dup(in.i1); z.i3 = y2_dup(in.i3); z.i5 = y2_dup(in.i5);
            z.c3a0 = y2_dup(in.c3a0); z.c3b0 = y2_dup(in.c3b0); z.c2a0 = y2_dup(in.c2a0); z.c2b0 = y2_dup(in.c2b0);
            z.i4.a = gy_pair(_mm_set1_epi32((int)q[0]), _mm_set1_epi32((int)q[1]));
            z.i4.b = gy_pair(_mm_set1_epi32((int)q[2]), _mm_set1_epi32((int)q[3]));
            G6R_Z(l20, 0x40u); G6R_Z(l21, 0x50u); G6R_Z(l3, 0u); G6R_Z(l4, 0x10u);
            G6R_Z(l22, 0x20u); G6R_Z(l6, 0x30u); G6R_Z(l16, 0x60u);
#undef G6R_Z
            accZ = y2_zero();
            gz_a588_rows(&z, RZ, &accZ);
        }
        /* the passes in order, each stopping the group at a suspect result */
        int stop = 0;
        for (uint32_t j = 0; j < m; j++) {
            const __m256i aa = j < 2u ? accZ.a : accZ.b;
            __m128i R[4], acc = (j & 1u) ? _mm256_extracti128_si256(aa, 1) : _mm256_castsi256_si128(aa);
            for (int k = 0; k < 4; k++) {
                const __m256i rr = j < 2u ? RZ[k].a : RZ[k].b;
                R[k] = (j & 1u) ? _mm256_extracti128_si256(rr, 1) : _mm256_castsi256_si128(rr);
            }
            const __m128i t0 = g6r_row(G6_LSR(pb[j]), R, &acc), t1 = g6r_row(G6_LSR(pb[j] + 0x10u), R, &acc);
            const __m128i t2 = g6r_row(G6_LSR(pb[j] + 0x20u), R, &acc), t3 = g6r_row(G6_LSR(pb[j] + 0x30u), R, &acc);
            const __m128i w = g6r_word(ls, g6_w0(e81[j]));
            const __m128i n86 = g6r_p0(g6f_fma(t0, w, a86, &acc)), n84 = g6r_p0(g6f_fma(t1, w, a84, &acc));
            const __m128i n87 = g6r_p0(g6f_fma(t2, w, a87, &acc)), n85 = g6r_p0(g6f_fma(t3, w, a85, &acc));
            if (g6_bad(acc)) {
                stop = 1;   /* a suspect result: the lifted pass (and g6_a588's exact ops) */
                break;
            }
            a84 = n84; a85 = n85; a86 = n86; a87 = n87;
            l83 = e83[j]; l82 = e82[j]; l81 = e81[j];
            LR[0] = R[0]; LR[1] = R[1]; LR[2] = R[2]; LR[3] = R[3];
            v83 = _mm_add_epi32(e83[j], G6_K(1));
            v82 = _mm_add_epi32(e82[j], G6_K(2));
            v81 = _mm_add_epi32(e81[j], G6_K(4));
            n++;
        }
        if (stop || n >= (uint32_t)(G6R_7520_CAP) || SPU_X_IRQ(ctx))
            break;
    }
#undef G6R_HIT
    if (!n)
        return 0;
    /* the local store as the last pass's call of 0xA588 leaves it (each call writes the same lines; the passes before
     * the last wrote nothing the native read): its saves of the caller's r80 (the index word, masked), r83, r81, r82, the
     * link, r126, r1, 0x53E0's [r1 - 0x30], the matrix rows at r1 + 32 */
    {
        const __m128i r80v = _mm_and_si128(spu_xv(spu_rotqby(spu_xu(G6_LSR(g6_w0(l82))), spu_xu(_mm_add_epi32(l82, G6_K(14))))),
                                           G6_K(0xFFFF));
        const uint32_t sp2 = sp - 112u, o = sp + 32u;
        G6_LSW(sp - 0x10u, r80v);
        G6_LSW(sp - 0x40u, _mm_add_epi32(l83, G6_K(1)));
        G6_LSW(sp - 0x20u, l81);
        G6_LSW(sp - 0x30u, _mm_add_epi32(l82, G6_K(2)));
        G6_LSW(sp + 0x10u, _mm_cvtsi32_si128(0x7558));                /* spu_link(0x7558) */
        G6_LSW(sp - 0x50u, g6_ld(&g[126]));
        G6_LSW(sp - 0x70u, i1);
        G6_LSW(sp2 - 0x30u, _mm_add_epi32(i1, G6_K(-112)));
        G6_LSW(o, LR[0]); G6_LSW(o + 0x10u, LR[1]); G6_LSW(o + 0x20u, LR[2]); G6_LSW(o + 0x30u, LR[3]);
    }
    g6_st(&g[83], v83); g6_st(&g[82], v82); g6_st(&g[81], v81);
    g6_st(&g[84], a84); g6_st(&g[85], a85); g6_st(&g[86], a86); g6_st(&g[87], a87);
    return 1;
}
#else
static int g6_73e0_7520(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
