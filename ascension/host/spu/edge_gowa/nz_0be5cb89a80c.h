/* jobmod_0be5cb89a80c_e41E8, General6's noise job: native code, ours (v00.52).
 *
 * The noise routine 0x4930 (host/spu/g6_noise.c tells the job's story): Ken Perlin's "improved noise" in 3D for four
 * points a call. Point i is r(3 + i) (x, y, z in words 0-2; word 3 goes through the same ops, unused). 0x4930 floors
 * the coordinates (x - 0.99999994 for x < 0, then the fraction bits cleared by exponent), saves r80-r94, r126 and the
 * back chain below r1 and transfers to 0x4AB0, which: indexes the doubled permutation (512 words at image + 0x4680, LS
 * 0x8680) by the integer parts (A = perm[X] + Y, AA = perm[A] + Z, ...), hashes the eight cell corners, loads their
 * gradients (16 quads at image + 0x4580, LS 0x8580), dots them with the corner offsets (the fraction + 0 / - 1: the
 * quads at 0x8430/0x8440/0x8460/0x8470 and r63/r65/r66 from 0x84C0/0x84E0/0x84F0; (x*gx + y*gy) + z*gz in lane 0 by
 * two word rotations), fades the fractions (t^3 (t (6t - 15) + 10), 6/15/10 from 0x8490/0x84A0/0x84B0), turns the
 * eight dots of each point into lanes (cwd word inserts), lerps them in x, y, z and returns word i = point i's noise in
 * r3, restoring r80-r94 and r126. The SPU code does the four points side by side in scalar slots: 767 statements in
 * 0x4AB0, 113 local-store loads among them, about 8% of all the PS5 process's CPU at the user's save (the temple hall
 * with burning statues, v00.51 profile), where the noise scale is not zero; 0x4930 adds ~100 statements.
 *
 * The natives (tests/gen_nz.py generates their bodies from the lift into nz_0be5cb89a80c_gen.h; its comment has the
 * details): the lifted code value for value, every register it leaves (the scratch ones included) and every store
 * the same, with
 *   - what no register the code leaves depends on left out, lane by lane (the dots' rotations need lane 0 only...);
 *   - the integer index chain in general registers and perm[i] (lqx + rotqby by its own address) as one 32-bit load;
 *   - shufb by the module's controls as word shuffles (the controls checked, else the native declines);
 *   - each float op as the one SSE/FMA op of spu_helpers.h's SPU_XFLOAT_RESULT_CHECK path and pos0, which is what the
 *     lift returns whenever no result lane is suspect (|r| >= 0x7F7FFFFF: then it redoes the op exactly); instead of
 *     testing all 166 results, interval bounds prove most of them small, and the rest (the points' fractions, the
 *     data loaded from the local store, 0x4930's floors) are tested at run time against bounds no game value comes
 *     near; a value outside them and the native declines before it writes a register: the lifted code runs instead,
 *     with its exact ops (an exponent-255 or NaN word, a coordinate near FLT_MAX, tables with other values).
 * Hooks (tools/edge_hooks.py; GOWA_EDGE_OFF=NZ/4930,NZ/4AB0 or the lab's "edge disable" turn them off):
 *   NZ/4AB0  "entrada" at 0x4AB0: its block, the return included.
 *   NZ/4930  "entrada" at 0x4930 (after g6_noise.c's zero-argument shortcut): 0x4930 and 0x4AB0 together, so the call
 *            returns straight to its caller (0x63B4's pixel loop calls it through a call bracket, where the lifted
 *            transfer to 0x4AB0 is not direct: it goes back to the bracket, whose drain runs 0x4AB0 as one more step).
 *            0x4930's stores (the saves, the back chain) are done in their place; the native declines with an
 *            interrupt pending (the drain step would take it before 0x4AB0), when the transfer would be a direct one
 *            (host_depth == t_spu_direct.depth: that path counts a step), and when the stack's saves would cover the
 *            module's constants at 0x8430-0x84FF (so a decline after the stores, the lifted code running again from
 *            the entry, reads what it read before, and the controls can be checked before the stores). With the
 *            hook on, the drain round trip after each noise call is gone: ctx->steps and the drain's pc history no
 *            longer count it.
 * tests/run_nz.sh: both against the lifted code copied out of the lift (gen_ref_nz.py), every register, the whole
 * local store, ctx->pc, host_depth and the pending transfer, bit for bit, and their speed.
 * AVX2 builds (PS5) only, with SPU_LS_NO_HOOKS (the loads and stores use ctx->ls directly); elsewhere stubs that
 * decline. */
#ifndef GOWA_NZ_0BE5CB89A80C_H
#define GOWA_NZ_0BE5CB89A80C_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include <string.h>
#include <immintrin.h>

#if defined(GOWA_AVX2) && defined(GOWA_FMA) && defined(SPU_ASSUME_SPU_FP) && defined(SPU_XFLOAT_RESULT_CHECK) && \
    !defined(SPU_XFLOAT_APPROX) && SPU_H2 && defined(SPU_LS_NO_HOOKS)
#define NZ_NATIVE 1
#define NZ_INL static inline __attribute__((always_inline))

NZ_INL __m128i nz_ld(const u128* r) { return _mm_load_si128((const __m128i*)r); }
NZ_INL void nz_st(u128* r, __m128i v) { _mm_store_si128((__m128i*)r, v); }
NZ_INL uint32_t nz_w0(__m128i v) { return (uint32_t)_mm_cvtsi128_si32(v); }
#define NZ_K(v) _mm_set1_epi32((int)(v))
/* the raw 16 bytes of the local-store line holding `a` (big-endian words) */
NZ_INL __m128i nz_raw(const uint8_t* ls, uint32_t a) { return _mm_loadu_si128((const __m128i*)&ls[a & (SPU_LS_MASK & ~0xFu)]); }
#define NZ_BSWAP _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)
/* stqd: the register's words big-endian to the line holding `a` */
NZ_INL void nz_sw(uint8_t* ls, uint32_t a, __m128i v)
{
    _mm_storeu_si128((__m128i*)&ls[a & (SPU_LS_MASK & ~0xFu)], _mm_shuffle_epi8(v, NZ_BSWAP));
}
/* word 0 of rotqby(the line holding `a`, s) for s a multiple of 4: the big-endian word at byte s & 12 of the line */
NZ_INL uint32_t nz_lw(const uint8_t* ls, uint32_t a, uint32_t s)
{
    uint32_t w;
    memcpy(&w, &ls[(a & (SPU_LS_MASK & ~0xFu)) + (s & 12u)], 4);
    return __builtin_bswap32(w);
}

/* rotqby by s (s = 0..15) of a register: host byte h is SPU byte h ^ 3, so h takes host byte (((h ^ 3) + s) & 15) ^ 3;
 * of a raw line (its byte swap included): byte ((h ^ 3) + s) & 15 */
#define NZ_R(s, h) (((((h) ^ 3) + (s)) & 15) ^ 3)
#define NZ_L(s, h) ((((h) ^ 3) + (s)) & 15)
#define NZ_ROW(M, s) { M(s, 0), M(s, 1), M(s, 2), M(s, 3), M(s, 4), M(s, 5), M(s, 6), M(s, 7), M(s, 8), M(s, 9), \
                       M(s, 10), M(s, 11), M(s, 12), M(s, 13), M(s, 14), M(s, 15) }
#define NZ_TAB(M) { NZ_ROW(M, 0), NZ_ROW(M, 1), NZ_ROW(M, 2), NZ_ROW(M, 3), NZ_ROW(M, 4), NZ_ROW(M, 5), NZ_ROW(M, 6), \
                    NZ_ROW(M, 7), NZ_ROW(M, 8), NZ_ROW(M, 9), NZ_ROW(M, 10), NZ_ROW(M, 11), NZ_ROW(M, 12),           \
                    NZ_ROW(M, 13), NZ_ROW(M, 14), NZ_ROW(M, 15) }
static const uint8_t nz_rot_b[16][16] __attribute__((aligned(16))) = NZ_TAB(NZ_R);
static const uint8_t nz_ldrot_b[16][16] __attribute__((aligned(16))) = NZ_TAB(NZ_L);
#define nz_rot ((const __m128i*)nz_rot_b)
#define nz_ldrot ((const __m128i*)nz_ldrot_b)

/* rotm: a logical shift right by (-b) & 63 in each lane, 0 from 32 on (vpsrlvd gives 0 there too) */
NZ_INL __m128i nz_srlv(__m128i a, __m128i b)
{
    return _mm_srlv_epi32(a, _mm_and_si128(_mm_sub_epi32(_mm_setzero_si128(), b), _mm_set1_epi32(0x3F)));
}
NZ_INL uint32_t nz_srlv1(uint32_t a, uint32_t b) { const uint32_t s = (0u - b) & 0x3Fu; return s > 31u ? 0u : a >> s; }

/* cflts by 173 (a scale of 1; spu_cflts' rule): truncation, saturation by the sign at 2^31 and above (exponent 255
 * included), 0 for exponent 0 */
NZ_INL __m128i nz_cflts0(__m128i x)
{
    const __m128i be = _mm_and_si128(_mm_srli_epi32(x, 23), _mm_set1_epi32(0xFF));
    const __m128i sat = _mm_cmpgt_epi32(be, _mm_set1_epi32(157));
    const __m128i r = _mm_blendv_epi8(_mm_cvttps_epi32(_mm_castsi128_ps(x)),
                                      _mm_xor_si128(_mm_set1_epi32(0x7FFFFFFF), _mm_srai_epi32(x, 31)), sat);
    return _mm_andnot_si128(_mm_cmpeq_epi32(be, _mm_setzero_si128()), r);
}

/* the float ops, raw: the one SSE/FMA op (fs as a + (b ^ sign), fms as a * b + (c ^ sign), as spu_helpers.h does
 * them). nz_p0: pos0, the register's value (a zero result is +0). nz_acc: a run-time test, the largest |r| << 1 kept. */
NZ_INL __m128 nz_f(__m128i x) { return _mm_castsi128_ps(x); }
#define NZ_SGN _mm_set1_epi32((int)0x80000000u)
NZ_INL __m128i nz_fa_r(__m128i a, __m128i b) { return _mm_castps_si128(_mm_add_ps(nz_f(a), nz_f(b))); }
NZ_INL __m128i nz_fs_r(__m128i a, __m128i b) { return _mm_castps_si128(_mm_add_ps(nz_f(a), nz_f(_mm_xor_si128(b, NZ_SGN)))); }
NZ_INL __m128i nz_fm_r(__m128i a, __m128i b) { return _mm_castps_si128(_mm_mul_ps(nz_f(a), nz_f(b))); }
NZ_INL __m128i nz_fma_r(__m128i a, __m128i b, __m128i c) { return _mm_castps_si128(_mm_fmadd_ps(nz_f(a), nz_f(b), nz_f(c))); }
NZ_INL __m128i nz_fms_r(__m128i a, __m128i b, __m128i c)
{
    return _mm_castps_si128(_mm_fmadd_ps(nz_f(a), nz_f(b), nz_f(_mm_xor_si128(c, NZ_SGN))));
}
NZ_INL __m128i nz_p0(__m128i r) { return _mm_castps_si128(_mm_add_ps(_mm_castsi128_ps(r), _mm_setzero_ps())); }
NZ_INL __m128i nz_acc(__m128i acc, __m128i r) { return _mm_max_epu32(acc, _mm_add_epi32(r, r)); }
/* the same for the lanes in m only (the others reach nothing the code leaves) */
NZ_INL __m128i nz_acc_m(__m128i acc, __m128i r, __m128i m) { return _mm_max_epu32(acc, _mm_and_si128(_mm_add_epi32(r, r), m)); }
/* some tested lane's |value| above the float whose bits are b: (|v| << 1) > (b << 1) (Inf and NaN included) */
NZ_INL int nz_over(__m128i acc, uint32_t b)
{
    const __m128i k = _mm_set1_epi32((int)(b << 1));
    return !_mm_testz_si128(_mm_xor_si128(_mm_max_epu32(acc, k), k), _mm_set1_epi32(-1));
}

/* the controls the generated code turned into word shuffles: r16 the splat of 0x00010203, the quads at LS 0x8450
 * (bytes 04..13) and 0x8480 (bytes 08..17), and r1 & 0xC == 0 (the cwd controls of r1 - 304 + 0/4/8/12 insert at
 * words 0/1/2/3) */
NZ_INL int nz_entry_ok(const uint8_t* ls, __m128i r1, __m128i r16)
{
    const __m128i d = _mm_or_si128(
        _mm_or_si128(_mm_xor_si128(r16, NZ_K(0x00010203)),
                     _mm_xor_si128(_mm_loadu_si128((const __m128i*)&ls[0x8450]),
                                   _mm_setr_epi8(4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19))),
        _mm_xor_si128(_mm_loadu_si128((const __m128i*)&ls[0x8480]),
                      _mm_setr_epi8(8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23)));
    return _mm_testz_si128(d, d) && !(nz_w0(r1) & 0xCu);
}
/* 0x4930's saves go to the lines r1 - 0x130 .. r1 - 0x10: apart from the module's constants (lines 0x8430-0x84F0) */
NZ_INL int nz_stack_ok(__m128i r1)
{
    const uint32_t lo = (nz_w0(r1) - 0x130u) & (SPU_LS_MASK & ~0xFu);
    return ((0x8430u - lo) & SPU_LS_MASK) > 0x120u && ((lo - 0x8430u) & SPU_LS_MASK) > 0xC0u;
}

#include "nz_0be5cb89a80c_gen.h"

/* 0x4AB0 whole ("entrada"): 1 done (the hook returns through r0 as the block's bi does), 0 nothing written */
static int nz_4ab0(spu_context* ctx) { return nz_4ab0_body(ctx); }
/* 0x4930 and 0x4AB0 ("entrada" at 0x4930): 1 done; 0 declined (registers unwritten; 0x4930's saves may be done,
 * with the values the lifted code stores again) */
static int nz_4930(spu_context* ctx)
{
    if (SPU_X_IRQ(ctx) || ctx->host_depth == t_spu_direct.depth)
        return 0;
    return nz_4930_body(ctx);
}

#else
static int nz_4ab0(spu_context* ctx) { (void)ctx; return 0; }
static int nz_4930(spu_context* ctx) { (void)ctx; return 0; }
#endif

#endif
