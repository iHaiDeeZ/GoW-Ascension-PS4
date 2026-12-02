/* Native version of module 218's 0x6AC8 (EDGE's point lights) outer loop, 0x6BE0 with its inner loop 0x6DE0 (v00.30):
 * 1.5% of all samples at the user's save on the PS5 when lifted.
 *
 * 0x6AC8 (r3 the colours, r4 the positions, r6 the index list, r7 the count, r8 the light table, r9/r10 the first light
 * and the end, r11 bit 8: the sums start at 0.5, r12's byte: the blend, r13 the intensity) lights r7 vertices, eight a
 * pass of 0x6BE0 (do { ...; r67 += 128; r68 += 8; } while (r80 > r68), r80 = r7, signed). Vertex k's offset is word 3
 * of the quadword at r67 + 16k; its position P = LS[r48 + offset] (r48 = r4), its colour C = LS[r34 + offset] (r34 =
 * r3). The inner loop runs L = r64 = r10 - r9 times when r85 = r10 > r9 says there are lights; light j is S = LS[r51 +
 * o] (x y z, w = 1/radius) and V = LS[r50 + o] (its colour), o = r77, r78, r84 + 16 (j - 2) (16 (r9 + j): r51 and r50
 * are r8 + the table's words 0 and 1). Per vertex and light:
 *   d = S - P (x y z: fs), D = fma(dz, dz, fma(dy, dy, fm(dx, dx))), y = fi(D, frsqest(D)),
 *   dist = fm(fma(fnms(fm(y, D), y, 1), fm(y, 0.5), y), D)      (a Newton step: |S - P|)
 *   t = fs(1, selb(x, 1, fcgt(x, 1))), x = fm(dist, S.w);  w = fm(fm(s, s), Vs.w), s = fm(fm(t, t), fnms(2, t, 3))
 *   acc = fma(w, Vs, acc) from r79 (0 or 0.5), Vs = fm(r53, V)  (r53 = r13; r29 1, r52 0.5, r66 2, r65 3)
 * and fma(C, r49, acc) (r49: 1 or 0 by r12's byte) is stored at r34 + offset, vertex 0 to 7 in that order (0x6F40).
 * The lifted code software-pipelines the lights: an inner pass finishes light j, does light j + 1's distance and light
 * j + 2's D, reading two lights past the last; 6BE0's block does the gathers, the transposes into x y z of vertices 0-3
 * (r44 r42 r38) and 4-7 (r43 r40 r37), lights 0 and 1's part and the eight colours' loads.
 *
 * Here the eight vertices are the eight lanes of a ymm (0-3 the low half, 4-7 the high: the lifted code's two register
 * sets, the same instructions on both), each sum a ymm of vertices k and k + 4 (as MaChInEgUn3's
 * port/gow_edge_native_6ac8.c pairs them, MIT; rigaz29's native/spu_edge_lightpt.c (MIT) does the whole function the
 * same way: both read for the function, this is written from our lift). Every op is the lifted op on the lifted
 * operands, lane by lane, with this module's float semantics (SPU_XFLOAT_APPROX: fn_000073E0_lights.h's g7_ ops) in
 * the SPU float mode (round to zero, FTZ, DAZ). A light is one long chain (~90 cycles: three fma, the table, fi, a
 * Newton step, the smoothstep's five products) and the CPU hardly looks far enough ahead to overlap the next light or
 * pass with it, so two lights of two passes go together, step by step (four chains), the sums light by light in the
 * lifted order. Two passes go together where the first one's stores reach nothing the second reads (its entries,
 * positions, colours, the lights): then the second reads before the first stores, as nothing it reads changes. Else,
 * and for a last odd pass, one at a time; every pass reads its entries, positions and colours after the passes before
 * have stored, as the lifted passes do, so stores that reach them (in place, odd layouts) come out the same. The
 * lights are read once a call and checked again (their 2L quadwords against the copy) before every pass or pair.
 * The PC test (i5-13500, one core, 2 lights): 31 ns a pass against 102 lifted; a call of 8 passes 311 ns against 866.
 *
 * The hook (tools/edge_hooks.py, "antes" at loc_00006BE0, destino loc_00006F98, the loop's exit) calls this on the way
 * into the loop: it does every pass and leaves every register the loop writes as the lifted loop leaves it, the last
 * pass's temporaries too: its colours as read (r69-r75 but r76), entries (rotated: r55 r57-r63), x (r44 r43) and the
 * colours stored (r33 r46 r45 r42 r40 r38 r24 r37); the sums (r7=r26 r6=r32 r2=r25 r12=r31 r5 r28 r30 r13=r27); the
 * pipeline's last pass: light L - 1's w of vertex 5 (r9), light L's S.w, Vs, Vs.w and distance (r15 r20 r23, r4=r11
 * r3=r8), light L + 1's V, Vs, S.w, dz and D (r17 r36 r10 r14 r16 r21 r22); r18 = (r64 == L), r19 = r84 + 16 L,
 * r67 r68, r76 = r80 > r68 (tests/test_6ac8.c checks all 128 registers and the local store). Lights L and L + 1 are
 * past the end (any bits): their part is done with the exact ops. An interrupt pending on the way in: it declines (the
 * lifted loop takes it at its first back edge); one raised during the call waits for the next poll after it (a call
 * is ~1 us; at most PTL_NMAX passes).
 *
 * Fast path (g_edge_fast, as fn_000073E0_lights.h's): needs every float input finite -- the registers r29 r52 r66 r65
 * r49 r79, each light's S and Vs (Vs = fm(r53, V) is done with the exact op, once), each pass's positions (x y z) and
 * colours, checked as they are read (exact passes when not). Finite inputs stay finite in round to zero, so the
 * clamps and the zero-product mask change nothing, and the compare by keys is the float compare. D is >= +0 (a sum of
 * squares) and exact (never -0); for D a positive normal number frsqest/fi need no special case (ptl_rsqf, as
 * fn_000073E0_outer.h's g7f_rsq), and D = +0 (a vertex on the light; the SPU's frsqest gives exponent 255 there) gives
 * a finite y (2^63..) whose dist = y' * 0 is +0, as the exact fm's zero-product rule makes it. pos0 (the +0 of a zero
 * result) is left out but on the stored colours and the registers left behind (the sums, w): every other value
 * differs from the exact path's at most in the sign of a zero, and each use of them is blind to that sign (d only
 * squared; D's terms are squares; x only into the compare and the select ahead of t = 1 - x; t only squared and into
 * s, s only squared; w and the sums only as factors and addends of fma: a zero there changes no non-zero result).
 * The select is min(x, 1): the same up to the sign of a zero where x equals 1 (zeros of both signs, a denormal 1),
 * and t = 1 - it the same value. GOWA_EDGE_FAST=0 or the lab's "edge fast 0": the exact ops only.
 *
 * frsqest's table without a gather: vpgatherdd ymm is 60 uops and one every 16 cycles on Zen 2 (uops.info), vpermd ymm
 * one every 2 cycles (so edge_lut.h's 8 x vpermd costs as much as the gather there); vpshufb ymm two a cycle. ptl_lut
 * takes the table as four 16-entry groups, each of an entry's three bytes by one vpshufb per group (12 in all).
 *
 * Declines (0, nothing written): an interrupt pending; more than PTL_NMAX passes (or r68 would wrap); the splat
 * controls r47 r41 r39 r35, the masks r54 r56 or the transpose's controls r81 r82 r83 (LS F870 F880 F890) not the
 * module's; r85 0 (no lights: the game never; the registers 6BE0's block leaves then are not done here) or r64 0 or
 * above PTL_LMAX. Needs AVX2 + FMA (the PS5); elsewhere always 0. */
#ifndef GOWA_FN_00006AC8_POINTS_H
#define GOWA_FN_00006AC8_POINTS_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include "fn_000073E0_lights.h"

#if defined(GOWA_AVX2) && defined(GOWA_FMA) && defined(SPU_XFLOAT_APPROX) && defined(SPU_ASSUME_SPU_FP) && SPU_H2

#define PTL_LMAX 64u                     /* lights a call (the game: 1-3) */
#define PTL_NMAX (SPU_LS_SIZE / 128u)    /* passes a call (the game: 1-65) */
#define PTL_LSQ (SPU_LS_MASK & ~0xFu)

#ifdef G7_TEST_COUNT
static long ptl_cnt_calls, ptl_cnt_passes, ptl_cnt_fast, ptl_cnt_exact, ptl_cnt_paired, ptl_cnt_reload;
static long ptl_cnt_d0;                  /* fast-path lanes with D = +0 (a vertex on a light, or D flushed to 0) */
static long ptl_cnt_decl[4];             /* interrupt, trip count, registers, light count */
static int ptl_test_nopair;              /* 1: one pass at a time */
#define PTL_DECLINE(r) do { ptl_cnt_decl[r]++; return 0; } while (0)
#define PTL_CNT(x, v) ((x) += (v))
#else
#define PTL_DECLINE(r) return 0
#define PTL_CNT(x, v) ((void)0)
#endif

/* ---- spu_frsqest_fraction_lut[i], i = bits 18-23 (the exponent's low bit, the fraction's top five), eight lanes ----
 * Four groups of 16 entries; row 4b + g holds byte b of entry 16g + i XOR byte b of entry 16(g - 1) + i (group 0: the
 * byte itself), in both halves. Group g's index is i - 16g in the low byte (byte arithmetic: below the group it is
 * negative, bit 7 set, and vpshufb gives 0) and 0xFF - 16g in the other three (0 too), so the XOR over the groups up to
 * i's own leaves entry i's byte b. tests/test_6ac8.c checks every index against the table. */
#define PTL_ROW(...) { __VA_ARGS__, __VA_ARGS__ }
static const uint8_t ptl_lut_x[12][32] __attribute__((aligned(32))) = {
    PTL_ROW(0x60, 0x54, 0x3D, 0x3D, 0x23, 0x23, 0x0D, 0x0D, 0xF9, 0xF9, 0xE9, 0xE9, 0xD9, 0xD9, 0xCB, 0xCB),
    PTL_ROW(0xA0, 0x94, 0x8E, 0x8E, 0x89, 0x89, 0xAC, 0xAC, 0x61, 0x61, 0x78, 0x78, 0x50, 0x50, 0x48, 0x48),
    PTL_ROW(0x34, 0x1E, 0x7B, 0x09, 0x36, 0x36, 0xDD, 0xDD, 0xF9, 0xF9, 0xD8, 0xD8, 0xBA, 0xBA, 0x9C, 0x9C),
    PTL_ROW(0xFB, 0xD1, 0x36, 0x44, 0x6C, 0x6C, 0x98, 0x98, 0xB6, 0xB6, 0x85, 0x85, 0xF0, 0xF0, 0xA5, 0xA5),
    PTL_ROW(0x01, 0xE9, 0x99, 0x99, 0xA5, 0xA5, 0x19, 0x19, 0xE4, 0xE4, 0x00, 0x00, 0x5C, 0x5C, 0xF8, 0xF8),
    PTL_ROW(0xCD, 0x25, 0x55, 0x55, 0xA5, 0xA5, 0x41, 0x41, 0x30, 0x30, 0x74, 0x74, 0x6C, 0x6C, 0xF4, 0xF4),
    PTL_ROW(0x31, 0x1D, 0x95, 0xF1, 0x55, 0x55, 0xBD, 0xBD, 0x21, 0x21, 0x05, 0x05, 0x7D, 0x7D, 0x8D, 0x8D),
    PTL_ROW(0xF8, 0xD4, 0x91, 0xF5, 0x85, 0x85, 0xF5, 0xF5, 0x75, 0x75, 0x55, 0x55, 0xB9, 0xB9, 0x69, 0x69),
    PTL_ROW(0x35, 0x34, 0x2F, 0x2F, 0x2A, 0x2A, 0x26, 0x26, 0x21, 0x21, 0x1E, 0x1E, 0x1A, 0x1A, 0x16, 0x16),
    PTL_ROW(0x26, 0x27, 0x3F, 0x3F, 0x24, 0x24, 0x2D, 0x2D, 0x29, 0x29, 0x18, 0x18, 0x1E, 0x1E, 0x14, 0x14),
    PTL_ROW(0x6C, 0x6C, 0x68, 0x68, 0x7F, 0x7F, 0x61, 0x61, 0x6C, 0x6C, 0x59, 0x59, 0x5E, 0x5E, 0x57, 0x57),
    PTL_ROW(0x2E, 0x2E, 0x34, 0x34, 0x39, 0x39, 0x2F, 0x2F, 0x25, 0x25, 0x61, 0x61, 0x60, 0x60, 0x62, 0x62),
};
#undef PTL_ROW
/* the entries for x[c]'s bits 18-23 (frsqest's index), any x, c < nc (a constant where this is inlined): table by
 * table, so each of the twelve is loaded once for all the chains */
static inline __attribute__((always_inline)) void ptl_lutn(const __m256i* x, __m256i* fr, const int nc)
{
    __m256i i0[4], i1[4], i2[4], i3[4], b[3][4];
    _Pragma("clang loop unroll(full)") for (int c = 0; c < nc; c++) {
        i0[c] = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(x[c], 18), _mm256_set1_epi32(0x3F)),
                                _mm256_set1_epi32((int)0xFFFFFF00u));
        i1[c] = _mm256_sub_epi8(i0[c], _mm256_set1_epi8(16));
        i2[c] = _mm256_sub_epi8(i0[c], _mm256_set1_epi8(32));
        i3[c] = _mm256_sub_epi8(i0[c], _mm256_set1_epi8(48));
    }
    const __m256i* t = (const __m256i*)ptl_lut_x;
    _Pragma("clang loop unroll(full)") for (int bt = 0; bt < 3; bt++) {
        const __m256i T0 = _mm256_load_si256(t + 4 * bt), T1 = _mm256_load_si256(t + 4 * bt + 1);
        const __m256i T2 = _mm256_load_si256(t + 4 * bt + 2), T3 = _mm256_load_si256(t + 4 * bt + 3);
        _Pragma("clang loop unroll(full)") for (int c = 0; c < nc; c++)
            b[bt][c] = _mm256_xor_si256(_mm256_xor_si256(_mm256_shuffle_epi8(T0, i0[c]), _mm256_shuffle_epi8(T1, i1[c])),
                                        _mm256_xor_si256(_mm256_shuffle_epi8(T2, i2[c]), _mm256_shuffle_epi8(T3, i3[c])));
    }
    _Pragma("clang loop unroll(full)") for (int c = 0; c < nc; c++)
        fr[c] = _mm256_or_si256(_mm256_or_si256(b[0][c], _mm256_slli_epi32(b[1][c], 8)), _mm256_slli_epi32(b[2][c], 16));
}
static inline __attribute__((always_inline)) __m256i ptl_lut(__m256i x)
{
    __m256i fr;
    ptl_lutn(&x, &fr, 1);
    return fr;
}
/* spu_frsqest, eight lanes (g7_frsqest's form; fr: ptl_lut(x)) */
static inline __attribute__((always_inline)) __m256i ptl_frsqest_fr(__m256i x, __m256i fr)
{
    const __m256i e = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i r0 = _mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(e, _mm256_set1_epi32(1)), 1));
    const __m256i re = _mm256_blendv_epi8(r0, _mm256_set1_epi32(0xFF), _mm256_cmpeq_epi32(e, _mm256_setzero_si256()));
    return _mm256_or_si256(_mm256_slli_epi32(re, 23), fr);
}
static inline __attribute__((always_inline)) __m256i ptl_frsqest(__m256i x) { return ptl_frsqest_fr(x, ptl_lut(x)); }
/* the fast path's fi(d, frsqest(d)) for d a positive normal number (fn_000073E0_outer.h's g7f_rsq; fr: ptl_lut(d)): no
 * sign, an exponent of 63..189, no zero case, no renormalization; d = +0 gives a finite 2^63.. (the exact ops give
 * exponent 255): only ever a factor of a product with d, which is +0 either way */
static inline __attribute__((always_inline)) __m256i ptl_rsqf_fr(__m256i d, __m256i fr)
{
    const __m256i ex = _mm256_sub_epi32(_mm256_set1_epi32(190),
                                        _mm256_srli_epi32(_mm256_add_epi32(_mm256_srli_epi32(d, 23), _mm256_set1_epi32(1)), 1));
    const __m256i A = _mm256_or_si256(_mm256_srli_epi32(fr, 10), _mm256_set1_epi32(1 << 13));
    const __m256i P = _mm256_mullo_epi32(_mm256_and_si256(fr, _mm256_set1_epi32(0x3FF)),
                                         _mm256_and_si256(d, _mm256_set1_epi32(0x7FFFF)));
    const __m256i m1 = _mm256_sub_epi32(_mm256_slli_epi32(A, 18), _mm256_srli_epi32(_mm256_add_epi32(P, _mm256_set1_epi32(1)), 1));
    return _mm256_or_si256(_mm256_slli_epi32(ex, 23), _mm256_and_si256(_mm256_srli_epi32(m1, 8), _mm256_set1_epi32(0x7FFFFF)));
}
static inline __attribute__((always_inline)) __m256i ptl_rsqf(__m256i d) { return ptl_rsqf_fr(d, ptl_lut(d)); }

/* ---- a light, as every pass sees it ---- */
typedef struct {
    __m256i sx, sy, sz, sw, vsw, vs;     /* S's x y z w and Vs.w splat, Vs in both halves */
    __m128i rs, rv;                      /* S and V as read (the local store's bytes) */
    uint32_t as, av;                     /* their addresses */
} ptl_light;
typedef struct { __m256i one, half, two, three, blend, acc; } ptl_k;

/* light j's offset: o = r77, r78, r84 + 16 (j - 2) (0x6BE0's two loads, then the inner loop's r19) */
static inline uint32_t ptl_off(uint32_t j, uint32_t o77, uint32_t o78, uint32_t o84)
{
    return j == 0 ? o77 : j == 1 ? o78 : o84 + 16u * (j - 2u);
}
/* a light from its quadwords as read: Vs = fm(r53, V) by the exact op; returns nf with the largest exponent field of
 * S and Vs folded in */
static inline __attribute__((always_inline)) __m128i ptl_set(ptl_light* L, __m128i rs, __m128i rv, __m256i R53, __m128i nf)
{
    const __m128i S = _mm_shuffle_epi8(rs, G7_BSWAP), V = _mm_shuffle_epi8(rv, G7_BSWAP);
    const __m128i VS = g7_lo(g7_fm(R53, g7_bc(V)));
    L->rs = rs;
    L->rv = rv;
    L->sx = _mm256_broadcastd_epi32(S);
    L->sy = _mm256_broadcastd_epi32(_mm_srli_si128(S, 4));
    L->sz = _mm256_broadcastd_epi32(_mm_srli_si128(S, 8));
    L->sw = _mm256_broadcastd_epi32(_mm_srli_si128(S, 12));
    L->vsw = _mm256_broadcastd_epi32(_mm_srli_si128(VS, 12));
    L->vs = g7_bc(VS);
    return g7_nf4(g7_nf4(nf, S), VS);
}

/* ---- a pass's data: its entries' offsets and quadword addresses, positions x y z (vertex j in lane j), colours
 * (vertex k | k + 4 in C[k]) ---- */
typedef struct {
    uint32_t pa[8], ca[8];               /* the positions' and colours' addresses (the colours' are the stores') */
    __m256i X, Y, Z, C[4];
} ptl_in;
static inline __attribute__((always_inline)) void ptl_read(const uint8_t* ls, uint32_t e, uint32_t b48, uint32_t b34, ptl_in* in)
{
    for (uint32_t k = 0; k < 8; k++) {
        uint32_t w;
        memcpy(&w, &ls[((e + 16u * k) & PTL_LSQ) + 12u], 4);
        const uint32_t off = __builtin_bswap32(w);
        in->pa[k] = (b48 + off) & PTL_LSQ;
        in->ca[k] = (b34 + off) & PTL_LSQ;
    }
    const __m256i bs = _mm256_broadcastsi128_si256(G7_BSWAP);
#define PTL_Q(a, k) _mm_loadu_si128((const __m128i*)&ls[in->a[k]])
    const __m256i r0 = _mm256_shuffle_epi8(_mm256_set_m128i(PTL_Q(pa, 4), PTL_Q(pa, 0)), bs);
    const __m256i r1 = _mm256_shuffle_epi8(_mm256_set_m128i(PTL_Q(pa, 5), PTL_Q(pa, 1)), bs);
    const __m256i r2 = _mm256_shuffle_epi8(_mm256_set_m128i(PTL_Q(pa, 6), PTL_Q(pa, 2)), bs);
    const __m256i r3 = _mm256_shuffle_epi8(_mm256_set_m128i(PTL_Q(pa, 7), PTL_Q(pa, 3)), bs);
    const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1);
    const __m256i t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
    in->X = _mm256_unpacklo_epi64(t0, t2);
    in->Y = _mm256_unpackhi_epi64(t0, t2);
    in->Z = _mm256_unpacklo_epi64(t1, t3);
    for (int k = 0; k < 4; k++)
        in->C[k] = _mm256_shuffle_epi8(_mm256_set_m128i(PTL_Q(ca, k + 4), PTL_Q(ca, k)), bs);
#undef PTL_Q
}
/* the inputs a fast pass multiplies or adds: x y z and the colours, finite */
static inline __attribute__((always_inline)) int ptl_finite(const ptl_in* in)
{
    __m256i nf8 = _mm256_setzero_si256();
    nf8 = g7_nf8(nf8, in->X); nf8 = g7_nf8(nf8, in->Y); nf8 = g7_nf8(nf8, in->Z);
    nf8 = g7_nf8(nf8, in->C[0]); nf8 = g7_nf8(nf8, in->C[1]); nf8 = g7_nf8(nf8, in->C[2]); nf8 = g7_nf8(nf8, in->C[3]);
    return !g7_nf_any(_mm_max_epu32(g7_lo(nf8), g7_hi(nf8)));
}
/* 0x6F40's stores: vertex 0 to 7 */
static inline __attribute__((always_inline)) void ptl_store(uint8_t* ls, const uint32_t ca[8], const __m256i out[4])
{
    const __m256i bs = _mm256_broadcastsi128_si256(G7_BSWAP);
    const __m256i q0 = _mm256_shuffle_epi8(out[0], bs), q1 = _mm256_shuffle_epi8(out[1], bs);
    const __m256i q2 = _mm256_shuffle_epi8(out[2], bs), q3 = _mm256_shuffle_epi8(out[3], bs);
    _mm_storeu_si128((__m128i*)&ls[ca[0]], g7_lo(q0));
    _mm_storeu_si128((__m128i*)&ls[ca[1]], g7_lo(q1));
    _mm_storeu_si128((__m128i*)&ls[ca[2]], g7_lo(q2));
    _mm_storeu_si128((__m128i*)&ls[ca[3]], g7_lo(q3));
    _mm_storeu_si128((__m128i*)&ls[ca[4]], g7_hi(q0));
    _mm_storeu_si128((__m128i*)&ls[ca[5]], g7_hi(q1));
    _mm_storeu_si128((__m128i*)&ls[ca[6]], g7_hi(q2));
    _mm_storeu_si128((__m128i*)&ls[ca[7]], g7_hi(q3));
}
/* pass p's stores (ca) reach nothing pass p + 1 reads first (its entries from e1, positions, colours, the lights): the
 * two can go together (the second's reads ahead of the first's stores read what they would after them) */
static inline __attribute__((always_inline)) int ptl_apart(const ptl_in* a, uint32_t e1, const ptl_in* b,
                                                           const ptl_light* lt, uint32_t nl)
{
    const uint32_t e = e1 & PTL_LSQ;
    if (e + 128u > SPU_LS_SIZE)   /* the entries wrap around the local store */
        return 0;
    const __m256i S = _mm256_loadu_si256((const __m256i*)a->ca);
    const __m256i P = _mm256_loadu_si256((const __m256i*)b->pa), C = _mm256_loadu_si256((const __m256i*)b->ca);
    /* the entries: S - e below 128 */
    __m256i hit = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_sub_epi32(S, _mm256_set1_epi32((int)e)),
                                                      _mm256_set1_epi32(~127)), _mm256_setzero_si256());
    for (int k = 0; k < 8; k++) {
        const __m256i s = _mm256_set1_epi32((int)a->ca[k]);
        hit = _mm256_or_si256(hit, _mm256_or_si256(_mm256_cmpeq_epi32(s, P), _mm256_cmpeq_epi32(s, C)));
    }
    for (uint32_t j = 0; j < nl; j++)
        hit = _mm256_or_si256(hit, _mm256_or_si256(_mm256_cmpeq_epi32(S, _mm256_set1_epi32((int)lt[j].as)),
                                                   _mm256_cmpeq_epi32(S, _mm256_set1_epi32((int)lt[j].av))));
    return _mm256_testz_si256(hit, hit);
}

/* blend (a, b by a compare's mask: every lane all ones or all zeros) */
static inline __attribute__((always_inline)) __m256i ptl_sel(__m256i a, __m256i b, __m256i m) { return _mm256_blendv_epi8(a, b, m); }
#define PTL_EACH _Pragma("clang loop unroll(full)") for (int q = 0; q < np; q++)
#define PTL_EACHC _Pragma("clang loop unroll(full)") for (int c = 0; c < ng * np; c++)
/* ng lights (1 or 2) for np passes (1 or 2), chain c = light c / np of pass c % np, step by step: up to four
 * independent chains (one alone is ~90 cycles of latency; the CPU hardly looks far enough ahead to overlap the next
 * light or pass with it), the sums of each pass then light by light in order. w[q]: the last light's w. ng, np and
 * `fast` are constants where this is inlined: the G7R_/G7X_ ops are the fast forms (see above for why each leaves pos0
 * out), else the exact ones. */
static inline __attribute__((always_inline)) void ptl_lights(const ptl_k* K, const ptl_light* L0, const ptl_in* in,
                                                             __m256i (*a)[4], __m256i* w, const int ng, const int np,
                                                             const int fast)
{
    const __m256i ONE = K->one;
    __m256i D[4], FR[4], RS[4], DIST[4], T[4], S[4], W[4];
    PTL_EACHC {
        const ptl_light* L = &L0[c / np];
        const ptl_in* I = &in[c % np];
        const __m256i DX = G7R_FS(L->sx, I->X), DY = G7R_FS(L->sy, I->Y), DZ = G7R_FS(L->sz, I->Z);
        D[c] = G7R_FMA(DZ, DZ, G7R_FMA(DY, DY, G7R_FM(DX, DX)));
    }
    ptl_lutn(D, FR, ng * np);
    PTL_EACHC {
        RS[c] = fast ? ptl_rsqf_fr(D[c], FR[c]) : g7_fi(D[c], ptl_frsqest_fr(D[c], FR[c]));
#ifdef G7_TEST_COUNT
        if (fast)
            ptl_cnt_d0 += __builtin_popcount((unsigned)_mm256_movemask_ps(G7F(_mm256_cmpeq_epi32(D[c], _mm256_setzero_si256()))));
#endif
    }
    PTL_EACHC DIST[c] = G7R_FM(G7R_FMA(G7R_FNMS(G7R_FM(RS[c], D[c]), RS[c], ONE), G7R_FM(RS[c], K->half), RS[c]), D[c]);
    PTL_EACHC {
        /* min(x, 1) = selb(x, 1, x > 1) up to the sign of a zero where x equals 1 (both zeros, or a denormal 1 that
         * DAZ reads as 0): t = 1 - it is the same value either way, and t's own zero sign only meets squares */
        const __m256i XX = G7R_FM(DIST[c], L0[c / np].sw);
        T[c] = fast ? g7r_fs(ONE, G7I(_mm256_min_ps(G7F(XX), G7F(ONE)))) : g7_fs(ONE, ptl_sel(XX, ONE, g7_fcgt(XX, ONE)));
    }
    PTL_EACHC S[c] = G7R_FM(G7R_FM(T[c], T[c]), G7R_FNMS(K->two, T[c], K->three));
    PTL_EACHC W[c] = G7R_FM(G7R_FM(S[c], S[c]), L0[c / np].vsw);
    PTL_EACHC {
        const int q = c % np;
        const __m256i VS = L0[c / np].vs;
        a[q][0] = G7R_FMA(_mm256_shuffle_epi32(W[c], 0x00), VS, a[q][0]);
        a[q][1] = G7R_FMA(_mm256_shuffle_epi32(W[c], 0x55), VS, a[q][1]);
        a[q][2] = G7R_FMA(_mm256_shuffle_epi32(W[c], 0xAA), VS, a[q][2]);
        a[q][3] = G7R_FMA(_mm256_shuffle_epi32(W[c], 0xFF), VS, a[q][3]);
    }
    PTL_EACH w[q] = W[(ng - 1) * np + q];
}
/* np passes (1 or 2, a constant where this is inlined): out[q][k] the colours stored (vertex k | k + 4), A[q][k] the
 * sums, W[q] the last light's w (the last pass's registers); the lights two at a time */
static inline __attribute__((always_inline)) void ptl_passes(const ptl_k* K, const ptl_light* lt, uint32_t nl,
                                                             const ptl_in* in, __m256i (*out)[4], __m256i (*A)[4],
                                                             __m256i* W, const int np, const int fast)
{
    __m256i a[2][4], w[2];
    PTL_EACH { a[q][0] = K->acc; a[q][1] = K->acc; a[q][2] = K->acc; a[q][3] = K->acc; w[q] = _mm256_setzero_si256(); }
    uint32_t j = 0;
    for (; j + 1 < nl; j += 2)
        ptl_lights(K, &lt[j], in, a, w, 2, np, fast);
    if (j < nl)
        ptl_lights(K, &lt[j], in, a, w, 1, np, fast);
    PTL_EACH {
        for (int k = 0; k < 4; k++) {
            out[q][k] = G7X_FMA(in[q].C[k], K->blend, a[q][k]);
            A[q][k] = a[q][k];
        }
        W[q] = w[q];
    }
}
#undef PTL_EACHC
#undef PTL_EACH

/* the registers the last pass leaves, as the lifted loop leaves them (before the pass's stores: lights L and L + 1,
 * past the end, are read as its pipeline's last inner pass reads them, and the entries again) */
static inline __attribute__((always_inline)) void ptl_last(u128* g, const uint8_t* ls, uint32_t e, const ptl_in* in,
                                                           const __m256i out[4], const __m256i A[4], __m256i W,
                                                           const ptl_k* K, __m256i R53, uint32_t nl, uint32_t b51,
                                                           uint32_t b50, uint32_t o77, uint32_t o78, uint32_t o84)
{
    /* 0x6BE0: the entries (rotqbyi 12: word 3 first), the colours as read (C2's r76 is 0x6F40's), x */
    static const uint8_t ereg[8] = { 59, 58, 63, 61, 57, 55, 62, 60 };
    for (uint32_t k = 0; k < 8; k++)
        g7_st(&g[ereg[k]], _mm_shuffle_epi32(g7_lsr(ls, e + 16u * k), _MM_SHUFFLE(2, 1, 0, 3)));
    g7_st(&g[72], g7_lo(in->C[0])); g7_st(&g[71], g7_lo(in->C[1])); g7_st(&g[75], g7_lo(in->C[3]));
    g7_st(&g[70], g7_hi(in->C[0])); g7_st(&g[69], g7_hi(in->C[1])); g7_st(&g[74], g7_hi(in->C[2]));
    g7_st(&g[73], g7_hi(in->C[3]));
    g7_st(&g[44], g7_lo(in->X)); g7_st(&g[43], g7_hi(in->X));
    /* 0x6F40: the colours stored */
    g7_st(&g[33], g7_lo(out[0])); g7_st(&g[46], g7_lo(out[1])); g7_st(&g[45], g7_lo(out[2])); g7_st(&g[42], g7_lo(out[3]));
    g7_st(&g[40], g7_hi(out[0])); g7_st(&g[38], g7_hi(out[1])); g7_st(&g[24], g7_hi(out[2])); g7_st(&g[37], g7_hi(out[3]));
    /* the sums and light L - 1's w of vertex 5 (pos0: the fast path's may be -0 where the exact ops give +0) */
    const __m256i A0 = G7I(g7_pos0(G7F(A[0]))), A1 = G7I(g7_pos0(G7F(A[1]))), A2 = G7I(g7_pos0(G7F(A[2])));
    const __m256i A3 = G7I(g7_pos0(G7F(A[3])));
    g7_st(&g[7], g7_lo(A0)); g7_st(&g[26], g7_lo(A0)); g7_st(&g[5], g7_hi(A0));
    g7_st(&g[6], g7_lo(A1)); g7_st(&g[32], g7_lo(A1)); g7_st(&g[28], g7_hi(A1));
    g7_st(&g[2], g7_lo(A2)); g7_st(&g[25], g7_lo(A2)); g7_st(&g[30], g7_hi(A2));
    g7_st(&g[12], g7_lo(A3)); g7_st(&g[31], g7_lo(A3)); g7_st(&g[13], g7_hi(A3)); g7_st(&g[27], g7_hi(A3));
    g7_st(&g[9], _mm_shuffle_epi32(g7_hi(G7I(g7_pos0(G7F(W)))), 0x55));
    /* light L: S.w, Vs, Vs.w and its distance; light L + 1: V, Vs, S.w, dz and D (the exact ops) */
    const __m256i ONE = K->one;
    const uint32_t oa = ptl_off(nl, o77, o78, o84), ob = ptl_off(nl + 1u, o77, o78, o84);
    const __m128i Sa = g7_lsr(ls, b51 + oa), Va = g7_lsr(ls, b50 + oa), Sb = g7_lsr(ls, b51 + ob), Vb = g7_lsr(ls, b50 + ob);
    const __m128i VSa = g7_lo(g7_fm(R53, g7_bc(Va))), VSb = g7_lo(g7_fm(R53, g7_bc(Vb)));
    g7_st(&g[15], _mm_shuffle_epi32(Sa, 0xFF)); g7_st(&g[20], VSa); g7_st(&g[23], _mm_shuffle_epi32(VSa, 0xFF));
    g7_st(&g[17], Vb); g7_st(&g[36], VSb); g7_st(&g[10], _mm_shuffle_epi32(Sb, 0xFF));
    const __m256i DXa = g7_fs(_mm256_broadcastd_epi32(Sa), in->X);
    const __m256i DYa = g7_fs(_mm256_broadcastd_epi32(_mm_srli_si128(Sa, 4)), in->Y);
    const __m256i DZa = g7_fs(_mm256_broadcastd_epi32(_mm_srli_si128(Sa, 8)), in->Z);
    const __m256i Da = g7_fma(DZa, DZa, g7_fma(DYa, DYa, g7_fm(DXa, DXa)));
    const __m256i y = g7_fi(Da, ptl_frsqest(Da));
    const __m256i dist = g7_fm(g7_fma(g7_fnms(g7_fm(y, Da), y, ONE), g7_fm(y, K->half), y), Da);
    g7_st(&g[4], g7_lo(dist)); g7_st(&g[11], g7_lo(dist)); g7_st(&g[3], g7_hi(dist)); g7_st(&g[8], g7_hi(dist));
    const __m256i DXb = g7_fs(_mm256_broadcastd_epi32(Sb), in->X);
    const __m256i DYb = g7_fs(_mm256_broadcastd_epi32(_mm_srli_si128(Sb, 4)), in->Y);
    const __m256i DZb = g7_fs(_mm256_broadcastd_epi32(_mm_srli_si128(Sb, 8)), in->Z);
    const __m256i Db = g7_fma(DZb, DZb, g7_fma(DYb, DYb, g7_fm(DXb, DXb)));
    g7_st(&g[14], g7_lo(DZb)); g7_st(&g[16], g7_hi(DZb)); g7_st(&g[21], g7_lo(Db)); g7_st(&g[22], g7_hi(Db));
}

/* the module's splat controls (r47 r41 r39 r35: words 0 1 2 3), the transpose's masks (r54 r56: fsmbi FF00 0FF0) and
 * controls (r81 r82 r83: LS F870 F880 F890), as 0x6AC8 sets them up; with them 6BE0's selb/shufb are the plain 4x4
 * transposes (x y z of vertices 0-3 in r44 r42 r38, of 4-7 in r43 r40 r37) */
static const uint8_t ptl_kreg[9] = { 47, 41, 39, 35, 54, 56, 81, 82, 83 };
static const uint32_t ptl_ktab[9][4] __attribute__((aligned(16))) = {
    { 0x00010203u, 0x00010203u, 0x00010203u, 0x00010203u }, { 0x04050607u, 0x04050607u, 0x04050607u, 0x04050607u },
    { 0x08090A0Bu, 0x08090A0Bu, 0x08090A0Bu, 0x08090A0Bu }, { 0x0C0D0E0Fu, 0x0C0D0E0Fu, 0x0C0D0E0Fu, 0x0C0D0E0Fu },
    { ~0u, ~0u, 0u, 0u }, { 0u, ~0u, ~0u, 0u },
    { 0x00010203u, 0x18191A1Bu, 0x04050607u, 0x10111213u }, { 0x18191A1Bu, 0x10111213u, 0x00010203u, 0x04050607u },
    { 0x04050607u, 0x08090A0Bu, 0x18191A1Bu, 0x14151617u },
};

static __attribute__((noinline)) int gowa_6AC8_6be0(spu_context* ctx)
{
    u128* g = ctx->gpr;
    uint8_t* ls = ctx->ls;
    if (SPU_X_IRQ(ctx))
        PTL_DECLINE(0);
    /* the passes from here: do { ...; r68 += 8; } while (r80 > r68) (word 0, signed) */
    const int64_t k0 = (int32_t)g[68]._u32[0], lim = (int32_t)g[80]._u32[0];
    const int64_t n64 = lim - k0 <= 8 ? 1 : (lim - k0 + 7) / 8;
    if (n64 > (int64_t)PTL_NMAX || k0 + 8 * n64 > INT32_MAX)
        PTL_DECLINE(1);
    const uint32_t n = (uint32_t)n64;
    __m128i d = _mm_setzero_si128();
    for (int i = 0; i < 9; i++)
        d = _mm_or_si128(d, _mm_xor_si128(g7_ld(&g[ptl_kreg[i]]), _mm_load_si128((const __m128i*)ptl_ktab[i])));
    if (!_mm_testz_si128(d, d))
        PTL_DECLINE(2);
    /* the inner loop runs r64 times (r33 counts up to it) when r85 says there are lights */
    const uint32_t nl = g[64]._u32[0];
    if (!g[85]._u32[0] || nl == 0 || nl > PTL_LMAX)
        PTL_DECLINE(3);
    PTL_CNT(ptl_cnt_calls, 1);
    const ptl_k K = { g7_bc(g7_ld(&g[29])), g7_bc(g7_ld(&g[52])), g7_bc(g7_ld(&g[66])), g7_bc(g7_ld(&g[65])),
                      g7_bc(g7_ld(&g[49])), g7_bc(g7_ld(&g[79])) };
    int fast_k = *(volatile int*)&g_edge_fast != 0;
    if (fast_k) {   /* the registers a pass multiplies, adds or compares (r53 only through Vs, checked with the lights) */
        __m128i nf = _mm_setzero_si128();
        nf = g7_nf4(nf, g7_lo(K.one)); nf = g7_nf4(nf, g7_lo(K.half)); nf = g7_nf4(nf, g7_lo(K.two));
        nf = g7_nf4(nf, g7_lo(K.three)); nf = g7_nf4(nf, g7_lo(K.blend)); nf = g7_nf4(nf, g7_lo(K.acc));
        fast_k = !g7_nf_any(nf);
    }
    /* the lights (on the stack, 256 bytes each) */
    const __m256i R53 = g7_bc(g7_ld(&g[53]));
    const uint32_t b51 = g[51]._u32[0], b50 = g[50]._u32[0], o77 = g[77]._u32[0], o78 = g[78]._u32[0], o84 = g[84]._u32[0];
    ptl_light lt[nl];
    int fast_l;
    {
        __m128i nf = _mm_setzero_si128();
        for (uint32_t j = 0; j < nl; j++) {
            const uint32_t o = ptl_off(j, o77, o78, o84);
            lt[j].as = (b51 + o) & PTL_LSQ;
            lt[j].av = (b50 + o) & PTL_LSQ;
            nf = ptl_set(&lt[j], _mm_loadu_si128((const __m128i*)&ls[lt[j].as]), _mm_loadu_si128((const __m128i*)&ls[lt[j].av]),
                         R53, nf);
        }
        fast_l = !g7_nf_any(nf);
    }
    const uint32_t a67 = g[67]._u32[0], b48 = g[48]._u32[0], b34 = g[34]._u32[0];
    ptl_in in[2];
    __m256i out[2][4], A[2][4], W[2];
    for (uint32_t p = 0; p < n;) {
        if (p) {   /* the lights as this pass reads them: again where the passes before stored over them */
            __m128i dif = _mm_setzero_si128();
            for (uint32_t j = 0; j < nl; j++)
                dif = _mm_or_si128(dif, _mm_or_si128(_mm_xor_si128(_mm_loadu_si128((const __m128i*)&ls[lt[j].as]), lt[j].rs),
                                                     _mm_xor_si128(_mm_loadu_si128((const __m128i*)&ls[lt[j].av]), lt[j].rv)));
            if (__builtin_expect(!_mm_testz_si128(dif, dif), 0)) {
                __m128i nf = _mm_setzero_si128();
                for (uint32_t j = 0; j < nl; j++)
                    nf = ptl_set(&lt[j], _mm_loadu_si128((const __m128i*)&ls[lt[j].as]),
                                 _mm_loadu_si128((const __m128i*)&ls[lt[j].av]), R53, nf);
                fast_l = !g7_nf_any(nf);
                PTL_CNT(ptl_cnt_reload, 1);
            }
        }
        const uint32_t e = a67 + 128u * p;
        ptl_read(ls, e, b48, b34, &in[0]);
        int np = 1;
        if (p + 1 < n) {
            ptl_read(ls, e + 128u, b48, b34, &in[1]);
            np = ptl_apart(&in[0], e + 128u, &in[1], lt, nl) ? 2 : 1;
#ifdef G7_TEST_COUNT
            if (ptl_test_nopair) np = 1;
#endif
        }
        const int fast = fast_k & fast_l && ptl_finite(&in[0]) && (np == 1 || ptl_finite(&in[1]));
        if (np == 2) {
            if (fast) ptl_passes(&K, lt, nl, in, out, A, W, 2, 1); else ptl_passes(&K, lt, nl, in, out, A, W, 2, 0);
            ptl_store(ls, in[0].ca, out[0]);
            if (p + 2 == n)
                ptl_last(g, ls, e + 128u, &in[1], out[1], A[1], W[1], &K, R53, nl, b51, b50, o77, o78, o84);
            ptl_store(ls, in[1].ca, out[1]);
        } else {
            if (fast) ptl_passes(&K, lt, nl, in, out, A, W, 1, 1); else ptl_passes(&K, lt, nl, in, out, A, W, 1, 0);
            if (p + 1 == n)
                ptl_last(g, ls, e, &in[0], out[0], A[0], W[0], &K, R53, nl, b51, b50, o77, o78, o84);
            ptl_store(ls, in[0].ca, out[0]);
        }
        PTL_CNT(ptl_cnt_paired, np == 2 ? 2 : 0);
        if (fast) PTL_CNT(ptl_cnt_fast, np); else PTL_CNT(ptl_cnt_exact, np);
        p += (uint32_t)np;
    }
    /* what the loop's counters leave: r67 r68 (every word), r76 = r80 > r68, r18 = (r64 == r33 = L), r19 = r84 + 16 L */
    for (int i = 0; i < 4; i++) {
        g[67]._u32[i] += 128u * n;
        g[68]._u32[i] += 8u * n;
        g[76]._u32[i] = (int32_t)g[80]._u32[i] > (int32_t)g[68]._u32[i] ? ~0u : 0u;
        g[18]._u32[i] = g[64]._u32[i] == nl ? ~0u : 0u;
        g[19]._u32[i] = g[84]._u32[i] + 16u * nl;
    }
    PTL_CNT(ptl_cnt_passes, n);
    return 1;
}

#else
static inline int gowa_6AC8_6be0(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
