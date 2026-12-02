/* Native version of module 218's 0x73E0 outer vertex-lighting loop, 0x79B0 (v00.29), around the two light loops of
 * fn_000073E0_lights.h (0x7BB4 and 0x7ED8, inlined here: nothing goes through ctx->gpr between the stages of a pass).
 *
 * A pass lights eight vertices, those of the eight 16-byte entries at r103 (word 3 of each: the vertex's offset):
 *  - the positions at r77 + offset and the normals at r76 + offset, vertex j in lane j (0-3 the SPU's first register
 *    set, the low half of a ymm; 4-7 the second, the high half: both sets are the same instructions);
 *  - 0x7BB4's part for every light k < L (L = r83 when r116 says there are lights): to the light at r99 + 16k
 *    (colour r97 + 16k times r93, r98 + 16k the direction of a directional light: light 0 by r117, light k by
 *    r100 > 16k), the direction (normalized, or the directional light's), the attenuation and N.L, the weighted sums of
 *    the directions and of the weights (from 1e-4), the two records (direction; colour * attenuation);
 *  - 0x7DC0's part: 1 / the sum of weights (frest, fi, one Newton step), the light position sum * that + vertex, the
 *    summed direction normalized (frsqest, fi);
 *  - 0x7ED8's part: each light's N.L against that direction, clamped to [0, 1], the colour times it split into its
 *    positive and negative parts, summed;
 *  - 0x8058's stores, in its order: the negative sums (and r73's fourth words: the transpose leaves the fourth
 *    vertex's x and y sums of each set in the first two vertices, zeros in the others) at r73 + offset, the light
 *    position (x y z z) at r75 + offset, the positive sums (x y z z) at r74 + offset.
 * The hook (tools/edge_hooks.py, "antes" at loc_000079B0, destino the same label) calls this on the way into the loop:
 * it does every pass but the last and the lifted loop does that one. Only r103 (+128 a pass) and r114 (+8) are
 * carried from a pass to the next (every other register a pass reads is set before the loop or earlier in the same
 * pass, on both paths: lights or none; tests/test_73e0_outer.c checks the end state, all 128 registers), so those two
 * are all this writes of the registers; the local store ends as the lifted passes leave it. 0x7BB4's records are
 * written every pass at the same addresses (r105, r106) and read back in the same pass, so they stay in registers and
 * only the last native pass stores them. The lights are read once a call. Two passes go at a time (two independent
 * chains: a pass alone mostly waits on its own three table lookups and fi steps) where no store reaches the entries,
 * positions or normals the second one reads early; else one by one. A pending interrupt ends the call after the
 * pass(es) in hand (the lifted loop then goes on from the loop head and takes it at its first back edge). Stack: 432
 * bytes a light. The PC test (i5-13500, one core): 2.6x (8 lights) to 3.5x (1 light) the lifted loop with the two
 * light-loop natives, as v00.28 runs it.
 *
 * Float semantics: as fn_000073E0_lights.h's (this module's SPU_XFLOAT_APPROX ops, in the SPU float mode), every op
 * in the lifted order and with the lifted operands, lane by lane. The fast path (g_edge_fast) needs every float input
 * finite: the registers r33 r72 r101 r102 (r84 a positive normal number), the lights (checked once a call; they are
 * read once a call), and each pass's positions and normals (x y z; checked as they are read: an exact pass when not);
 * a pass whose sum of weights is a zero or a denormal (frest's infinity: only with a negative r44 mask or r33) is done
 * again with the exact ops before anything of it is stored.
 *
 * Declines (0, nothing written): a pending interrupt; fewer than 2 or more than 4096 passes left; the mask, splat and
 * shuffle-table registers not the module's (r85 r80 r96 r123, r59 r82 r81 r78, r108-r113 r118-r121 r104: F870..F910's
 * tables). With lights: more than G7O_LMAX; LS F920 not the identity control; r117 not taking all of light 0's
 * direction from one side (F920 or r104); r94/r95 not r105/r106; a range that wraps around the local store; or ranges
 * meeting where this order would differ: the records (r105, r106, 96 bytes a light) against each other and against
 * what a pass reads (the entries of all passes, the positions and normals at the offsets' range, the lights, F920), and
 * the stores (r73 r75 r74 at the offsets' range) against what is read once a call (the entries, the lights, F920). The
 * stores may meet the positions and normals (a pass reads its own before it stores; then passes go one by one) and the
 * records (rewritten every pass). Needs AVX2 + FMA (the PS5); elsewhere always 0.
 * rigaz29's Ascension-R (native/spu_edge_light.c, MIT) does this loop as well; its contract (the loop head, passes
 * 0..n-2, r103/r114, the table checks, the interrupt) was the model; the code is written from our lift. */
#ifndef GOWA_FN_000073E0_OUTER_H
#define GOWA_FN_000073E0_OUTER_H
#include "../gowa_avx2_emu.h"   /* PS4 v00.22: GOWA_AVX2/GOWA_FMA, the AVX2/FMA intrinsics on the Jaguar */
#include "fn_000073E0_lights.h"

#if defined(GOWA_AVX2) && defined(GOWA_FMA) && defined(SPU_XFLOAT_APPROX) && defined(SPU_ASSUME_SPU_FP) && SPU_H2

#define G7O_LMAX 50                          /* lights: the game keeps the records 4800 bytes (50 lights) apart */
#define G7O_LSQ (SPU_LS_MASK & ~0xFu)

#ifdef G7_TEST_COUNT
static long g7o_cnt_calls, g7o_cnt_passes, g7o_cnt_fast, g7o_cnt_exact, g7o_cnt_redone, g7o_cnt_stopped;
static long g7o_cnt_decl[8];                 /* irq, trip, tables, lights, F920/r117/r94, range, apart */
static long g7o_test_stop;                   /* > 0: end the call after that many passes, as an interrupt does */
#define G7O_DECLINE(r) do { g7o_cnt_decl[r]++; return 0; } while (0)
#define G7O_CNT(x) ((x)++)
static inline void g7o_cnt_add(long* c, uint32_t n) { *c += n; }
#else
#define G7O_DECLINE(r) return 0
#define G7O_CNT(x) ((void)0)
#define g7o_cnt_add(c, n) ((void)0)
#endif

/* frest, eight lanes (spu_frest: the table's fraction, exponent 253 - e, 0 from e 253 up, 255 for a zero/denormal) */
static inline __m256i g7_frest(__m256i x)
{
    const __m256i e = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), _mm256_set1_epi32(0x1F));
    const __m256i fr = _mm256_and_si256(edge_lut32(spu_frest_fraction_lut, idx),
                                        _mm256_set1_epi32(0x7FFFFF));
    __m256i re = _mm256_sub_epi32(_mm256_set1_epi32(253), e);
    re = _mm256_andnot_si256(_mm256_cmpgt_epi32(e, _mm256_set1_epi32(252)), re);
    re = _mm256_blendv_epi8(re, _mm256_set1_epi32(0xFF), _mm256_cmpeq_epi32(e, _mm256_setzero_si256()));
    return _mm256_or_si256(_mm256_and_si256(x, _mm256_set1_epi32((int)0x80000000u)),
                           _mm256_or_si256(_mm256_slli_epi32(re, 23), fr));
}
/* the fast path's fi(d, frsqest(d)) for d a positive normal number (d >= eps): frsqest's estimate then has no sign
 * and an exponent of 63..189, so fi's zero cases (an exponent-0 estimate, an underflow) cannot happen; and every entry
 * of frsqest's table (below 2^23) has StepFraction <= BaseFraction, so fi's magnitude (2^13 + base) 2^19 - step y
 * (y < 2^19) is never below 2^32: no renormalization, the estimate's exponent stays (tests/test_73e0_outer.c checks
 * the table and the op) */
static inline __attribute__((always_inline)) __m256i g7f_rsq(__m256i d)
{
    const __m256i ex = _mm256_sub_epi32(_mm256_set1_epi32(190),
                                        _mm256_srli_epi32(_mm256_add_epi32(_mm256_srli_epi32(d, 23), _mm256_set1_epi32(1)), 1));
    const __m256i fr = edge_lut64(spu_frsqest_fraction_lut,
                                  _mm256_and_si256(_mm256_srli_epi32(d, 18), _mm256_set1_epi32(0x3F)));
    const __m256i A = _mm256_or_si256(_mm256_srli_epi32(fr, 10), _mm256_set1_epi32(1 << 13));
    const __m256i P = _mm256_mullo_epi32(_mm256_and_si256(fr, _mm256_set1_epi32(0x3FF)),
                                         _mm256_and_si256(d, _mm256_set1_epi32(0x7FFFF)));
    const __m256i m1 = _mm256_sub_epi32(_mm256_slli_epi32(A, 18), _mm256_srli_epi32(_mm256_add_epi32(P, _mm256_set1_epi32(1)), 1));
    return _mm256_or_si256(_mm256_slli_epi32(ex, 23), _mm256_and_si256(_mm256_srli_epi32(m1, 8), _mm256_set1_epi32(0x7FFFFF)));
}

/* the module's masks, splats and shuffle tables (LS F870..F910), as the loop expects them in its registers */
static const uint8_t g7o_kreg[19] = { 85, 80, 96, 123, 59, 82, 81, 78, 108, 109, 110, 104, 118, 119, 120, 121, 111, 112, 113 };
static const uint32_t g7o_ktab[19][4] __attribute__((aligned(16))) = {
    { ~0u, ~0u, 0, 0 }, { 0, ~0u, ~0u, 0 }, { 0, 0, ~0u, ~0u }, { ~0u, 0, ~0u, 0 },   /* fsmbi FF00 0FF0 00FF F0F0 */
    { 0x00010203u, 0x00010203u, 0x00010203u, 0x00010203u }, { 0x04050607u, 0x04050607u, 0x04050607u, 0x04050607u },
    { 0x08090A0Bu, 0x08090A0Bu, 0x08090A0Bu, 0x08090A0Bu }, { 0x0C0D0E0Fu, 0x0C0D0E0Fu, 0x0C0D0E0Fu, 0x0C0D0E0Fu },
    { 0x00010203u, 0x18191A1Bu, 0x04050607u, 0x10111213u }, { 0x18191A1Bu, 0x10111213u, 0x00010203u, 0x04050607u },
    { 0x04050607u, 0x08090A0Bu, 0x18191A1Bu, 0x14151617u }, { 0x10111213u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu },
    { 0x0C0D0E0Fu, 0x00010203u, 0x10111213u, 0x1C1D1E1Fu }, { 0x04050607u, 0x08090A0Bu, 0x14151617u, 0x18191A1Bu },
    { 0x04050607u, 0x18191A1Bu, 0x0C0D0E0Fu, 0x80808080u }, { 0x1C1D1E1Fu, 0x00010203u, 0x0C0D0E0Fu, 0x80808080u },
    { 0x0C0D0E0Fu, 0x08090A0Bu, 0x14151617u, 0x10111213u }, { 0x08090A0Bu, 0x0C0D0E0Fu, 0x1C1D1E1Fu, 0x18191A1Bu },
    { 0x04050607u, 0x00010203u, 0x10111213u, 0x14151617u },
};

/* a light, as every pass sees it: A.x A.y A.z A.w (r99), BS = r93 * B (r97), C.x C.y C.z (r98), directional */
typedef struct { uint32_t w[12]; } g7o_light;
/* a light's records for the eight vertices: the direction (0x7BB4's stores at r23) and the colour * attenuation (at
 * r29), the same values the lifted loop stores and 0x7DC0/0x7ED8 read back */
typedef struct { __m256i ox, oy, oz, px, py, pz; } g7o_rec;
typedef struct { __m256i one, sign, half, r101, r102, eps; } g7o_k;
#define G7O_BC(w) _mm256_set1_epi32((int)(w))

/* eight quadwords at base + off[j] (as spu_xls_read reads them) as x y z of eight lanes */
static inline __attribute__((always_inline)) void g7o_load8(const uint8_t* ls, uint32_t base, const uint32_t off[8],
                                                            __m256i* X, __m256i* Y, __m256i* Z)
{
    __m128i q[8];
    for (int j = 0; j < 8; j++)
        q[j] = _mm_loadu_si128((const __m128i*)&ls[(base + off[j]) & G7O_LSQ]);
    const __m256i bs = _mm256_broadcastsi128_si256(G7_BSWAP);
    const __m256i r0 = _mm256_shuffle_epi8(_mm256_set_m128i(q[4], q[0]), bs);
    const __m256i r1 = _mm256_shuffle_epi8(_mm256_set_m128i(q[5], q[1]), bs);
    const __m256i r2 = _mm256_shuffle_epi8(_mm256_set_m128i(q[6], q[2]), bs);
    const __m256i r3 = _mm256_shuffle_epi8(_mm256_set_m128i(q[7], q[3]), bs);
    const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1);
    const __m256i t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
    *X = _mm256_unpacklo_epi64(t0, t2);
    *Y = _mm256_unpackhi_epi64(t0, t2);
    *Z = _mm256_unpacklo_epi64(t1, t3);
}
/* lane j of X Y Z W as the quadword at base + off[j], j = 0..7 in that order (as spu_xls_write writes them) */
static inline __attribute__((always_inline)) void g7o_store8(uint8_t* ls, uint32_t base, const uint32_t off[8],
                                                             __m256i X, __m256i Y, __m256i Z, __m256i W)
{
    const __m256i bs = _mm256_broadcastsi128_si256(G7_BSWAP);
    const __m256i t0 = _mm256_unpacklo_epi32(X, Y), t1 = _mm256_unpackhi_epi32(X, Y);
    const __m256i t2 = _mm256_unpacklo_epi32(Z, W), t3 = _mm256_unpackhi_epi32(Z, W);
    const __m256i q0 = _mm256_shuffle_epi8(_mm256_unpacklo_epi64(t0, t2), bs);
    const __m256i q1 = _mm256_shuffle_epi8(_mm256_unpackhi_epi64(t0, t2), bs);
    const __m256i q2 = _mm256_shuffle_epi8(_mm256_unpacklo_epi64(t1, t3), bs);
    const __m256i q3 = _mm256_shuffle_epi8(_mm256_unpackhi_epi64(t1, t3), bs);
    _mm_storeu_si128((__m128i*)&ls[(base + off[0]) & G7O_LSQ], g7_lo(q0));
    _mm_storeu_si128((__m128i*)&ls[(base + off[1]) & G7O_LSQ], g7_lo(q1));
    _mm_storeu_si128((__m128i*)&ls[(base + off[2]) & G7O_LSQ], g7_lo(q2));
    _mm_storeu_si128((__m128i*)&ls[(base + off[3]) & G7O_LSQ], g7_lo(q3));
    _mm_storeu_si128((__m128i*)&ls[(base + off[4]) & G7O_LSQ], g7_hi(q0));
    _mm_storeu_si128((__m128i*)&ls[(base + off[5]) & G7O_LSQ], g7_hi(q1));
    _mm_storeu_si128((__m128i*)&ls[(base + off[6]) & G7O_LSQ], g7_hi(q2));
    _mm_storeu_si128((__m128i*)&ls[(base + off[7]) & G7O_LSQ], g7_hi(q3));
}

/* selb with a compare's mask (every lane all ones or all zeros): one blend */
static inline __attribute__((always_inline)) __m256i g7o_sel(__m256i a, __m256i b, __m256i m) { return _mm256_blendv_epi8(a, b, m); }
/* and(v, cgti(v, 0)): v where it is above 0 as an integer, else 0 */
static inline __attribute__((always_inline)) __m256i g7o_pos(__m256i v) { return _mm256_max_epi32(v, _mm256_setzero_si256()); }
#define G7O_P0(x) G7I(g7_pos0(G7F(x)))
/* the loops over the passes in hand (1 or 2: a constant where g7o_passes is inlined), unrolled: two chains */
#define G7O_EACH_PASS _Pragma("clang loop unroll(full)")

/* np passes (1 or 2, a constant where this is inlined: two passes are two independent chains, a pass alone mostly
 * waits on its own: three table lookups and the fi steps in a row) up to their stores, pass q from its vertices
 * V[q] (x y z, then the normals' x y z): every light's 0x7BB4 part (rec[light][q]), 0x7DC0's, 0x7ED8's. out[q]: the
 * light position x y z, the positive sums x y z, the negative sums x y z. 0: the fast path cannot do them (a sum of
 * weights not a normal number; nothing written but rec), else 1.
 * The fast path leaves out pos0 (the +0 of a zero result: G7R_ and the plain adds) wherever the sign of a zero cannot
 * reach a store or a compare, beyond fn_000073E0_lights.h's cases (noted there):
 *  - the offsets D: only squared (D2) and as factors of the normalized direction's products;
 *  - a point light's direction O, the colour * attenuation PB, ATT and the N.L mix DIF: their zeros only feed products
 *    whose results get pos0 or go on as such zeros (W, DC, ATTA), the sums of weights and directions (where only the
 *    final sign of a zero could differ: see the sums) and compares by keys (-0 == +0); the records they are stored as
 *    get pos0 at the store (a directional light's direction is its own words, stored as they are);
 *  - the sums ACCX ACCY ACCZ: a zero's sign changes no sum that is not zero; a zero sum is only squared (Q), a factor
 *    of the light position's fma (pos0) and of the summed direction AX AY AZ, which only feeds N.L;
 *  - the sum of weights ACCW: starts at 1e-4, and in round to zero a sum is -0 only from two -0 addends: never; a zero
 *    sum (frest's infinity) makes the exact path do the pass;
 *  - Q, E, INV: Q >= eps only into frsqest/fi; E only a factor of INV, INV a factor of the light position's fma (pos0);
 *  - AX AY AZ and each light's N.L (DOT): only into S, where a zero N.L gives 0 whatever its sign (the select, then
 *    the integer test DOT > 0);
 *  - the colour sums: they start at +0 and add the parts pos() leaves, sign bit clear: never -0. */
static inline __attribute__((always_inline)) int g7o_passes(const g7o_k* K, const g7o_light* lt, uint32_t nl,
                                                            g7o_rec (*rec)[2], __m256i (*V)[6], __m256i (*out)[9],
                                                            const int np, const int fast)
{
    const __m256i ONE = K->one, SIGN = K->sign, HALF = K->half, R101 = K->r101, R102 = K->r102, EPS = K->eps;
    const __m256i Z0 = _mm256_setzero_si256();
    __m256i ACCX_[2], ACCY_[2], ACCZ_[2], ACCW_[2];
    G7O_EACH_PASS
    for (int q = 0; q < np; q++) {   /* r57.. 0, r42/r45 1e-4 */
        ACCX_[q] = Z0; ACCY_[q] = Z0; ACCZ_[q] = Z0; ACCW_[q] = _mm256_set1_epi32(0x38D1B717);
    }
    /* 0x7BB4: light i's distance part (the head's for light 0, the iteration before's for the others), then its finish */
    for (uint32_t i = 0; i < nl; i++) {
        const uint32_t* w = lt[i].w;
        G7O_EACH_PASS
        for (int q = 0; q < np; q++) {
        const __m256i VX = V[q][0], VY = V[q][1], VZ = V[q][2], NX = V[q][3], NY = V[q][4], NZ = V[q][5];
        __m256i ACCX = ACCX_[q], ACCY = ACCY_[q], ACCZ = ACCZ_[q], ACCW = ACCW_[q];
        const __m256i DX = G7R_FS(G7O_BC(w[0]), VX), DY = G7R_FS(G7O_BC(w[1]), VY), DZ = G7R_FS(G7O_BC(w[2]), VZ);
        const __m256i D2 = G7R_FMA(DZ, DZ, G7R_FMA(DY, DY, G7R_FMA(DX, DX, EPS)));
        const __m256i RSQ = fast ? g7f_rsq(D2) : g7_fi(D2, g7_frsqest(D2));
        const __m256i T = G7R_FM(G7R_FM(D2, RSQ), G7O_BC(w[3]));
        __m256i OX, OY, OZ;
        if (w[11]) {   /* the shuffle control r104: the light's own direction */
            OX = G7O_BC(w[8]); OY = G7O_BC(w[9]); OZ = G7O_BC(w[10]);
        } else {       /* F920's identity: the normalized offset */
            OX = G7R_FM(DX, RSQ); OY = G7R_FM(DY, RSQ); OZ = G7R_FM(DZ, RSQ);
        }
        const __m256i DOT = G7R_FMA(NZ, OZ, G7R_FMA(NY, OY, G7R_FM(NX, OX)));
        const __m256i TC = g7o_sel(T, ONE, G7X_FCGT(T, ONE));
        const __m256i A = G7R_FS(ONE, TC);
        const __m256i P = G7R_FM(G7R_FM(A, A), G7R_FNMS(R102, A, R101));
        const __m256i ATT = G7R_FM(G7R_FM(P, P), G7O_BC(w[7]));
        const __m256i DIF = g7_andc(G7R_FMA(DOT, HALF, HALF), SIGN);
        const __m256i DC = g7o_sel(DIF, ONE, G7X_FCGT(DIF, ONE));
        const __m256i W = G7R_FM(g7_andc(ATT, SIGN), DC);
        g7o_rec* r = &rec[i][q];
        r->ox = OX; r->oy = OY; r->oz = OZ;
        r->px = G7R_FM(G7O_BC(w[4]), ATT);
        r->py = G7R_FM(G7O_BC(w[5]), ATT);
        r->pz = G7R_FM(G7O_BC(w[6]), ATT);
        ACCZ = G7R_FMA(OZ, W, ACCZ);
        ACCW = fast ? G7I(_mm256_add_ps(G7F(ACCW), G7F(W))) : g7_fa(ACCW, W);
        ACCX = G7R_FMA(OX, W, ACCX);
        ACCY = G7R_FMA(OY, W, ACCY);
        ACCX_[q] = ACCX; ACCY_[q] = ACCY; ACCZ_[q] = ACCZ; ACCW_[q] = ACCW;
        }
    }
    /* 0x7DC0 */
    if (fast)
        G7O_EACH_PASS
        for (int q = 0; q < np; q++)
            if (!_mm256_testz_si256(_mm256_cmpeq_epi32(_mm256_and_si256(ACCW_[q], _mm256_set1_epi32(0x7F800000)), Z0),
                                    _mm256_set1_epi32(-1)))
                return 0;
    __m256i AX_[2], AY_[2], AZ_[2], PX_[2], PY_[2], PZ_[2], MX_[2], MY_[2], MZ_[2];
    G7O_EACH_PASS
    for (int q = 0; q < np; q++) {
        const __m256i ACCX = ACCX_[q], ACCY = ACCY_[q], ACCZ = ACCZ_[q], ACCW = ACCW_[q];
        const __m256i RI = g7_fi(ACCW, g7_frest(ACCW));
        const __m256i INV = G7R_FMA(G7R_FNMS(RI, ACCW, ONE), RI, RI);
        out[q][0] = G7X_FMA(ACCX, INV, V[q][0]);
        out[q][1] = G7X_FMA(ACCY, INV, V[q][1]);
        out[q][2] = G7X_FMA(ACCZ, INV, V[q][2]);
        PX_[q] = Z0; PY_[q] = Z0; PZ_[q] = Z0; MX_[q] = Z0; MY_[q] = Z0; MZ_[q] = Z0;
        if (nl) {
            const __m256i Q = G7R_FMA(ACCZ, ACCZ, G7R_FMA(ACCY, ACCY, G7R_FMA(ACCX, ACCX, EPS)));
            const __m256i RS = fast ? g7f_rsq(Q) : g7_fi(Q, g7_frsqest(Q));
            AX_[q] = G7R_FM(ACCX, RS); AY_[q] = G7R_FM(ACCY, RS); AZ_[q] = G7R_FM(ACCZ, RS);
        }
    }
    if (nl) {
        /* 0x7ED8 (light 0's N.L is 0x7DC0's, the others' the iteration before's: the same ops) */
        for (uint32_t i = 0; i < nl; i++) {
            G7O_EACH_PASS
            for (int q = 0; q < np; q++) {
            const __m256i AX = AX_[q], AY = AY_[q], AZ = AZ_[q];
            __m256i PX = PX_[q], PY = PY_[q], PZ = PZ_[q], MX = MX_[q], MY = MY_[q], MZ = MZ_[q];
            const g7o_rec* r = &rec[i][q];
            const __m256i DOT = G7R_FMA(AZ, r->oz, G7R_FMA(AY, r->oy, G7R_FM(AX, r->ox)));
            const __m256i S = _mm256_and_si256(g7o_sel(DOT, ONE, G7X_FCGT(DOT, ONE)), _mm256_cmpgt_epi32(DOT, Z0));
            const __m256i XS = G7X_FM(r->px, S), YS = G7X_FM(r->py, S), ZS = G7X_FM(r->pz, S);
            if (fast) {
#define G7O_ADD(a, b) G7I(_mm256_add_ps(G7F(a), G7F(b)))
                PX = G7O_ADD(PX, g7o_pos(XS));
                PY = G7O_ADD(PY, g7o_pos(YS));
                PZ = G7O_ADD(PZ, g7o_pos(ZS));
                MX = G7O_ADD(MX, g7o_pos(_mm256_xor_si256(XS, SIGN)));
                MY = G7O_ADD(MY, g7o_pos(_mm256_xor_si256(YS, SIGN)));
                MZ = G7O_ADD(MZ, g7o_pos(_mm256_xor_si256(ZS, SIGN)));
#undef G7O_ADD
            } else {
                PX = g7_fa(PX, g7o_pos(XS));
                PY = g7_fa(PY, g7o_pos(YS));
                PZ = g7_fa(PZ, g7o_pos(ZS));
                MX = g7_fa(MX, g7o_pos(_mm256_xor_si256(XS, SIGN)));
                MY = g7_fa(MY, g7o_pos(_mm256_xor_si256(YS, SIGN)));
                MZ = g7_fa(MZ, g7o_pos(_mm256_xor_si256(ZS, SIGN)));
            }
            PX_[q] = PX; PY_[q] = PY; PZ_[q] = PZ; MX_[q] = MX; MY_[q] = MY; MZ_[q] = MZ;
            }
        }
    }
    G7O_EACH_PASS
    for (int q = 0; q < np; q++) {
        out[q][3] = PX_[q]; out[q][4] = PY_[q]; out[q][5] = PZ_[q];
        out[q][6] = MX_[q]; out[q][7] = MY_[q]; out[q][8] = MZ_[q];
    }
    return 1;
}

/* [a, a + n) and [b, b + m) share a byte */
static inline int g7o_meet(uint32_t a, uint32_t n, uint32_t b, uint32_t m) { return a < b + m && b < a + n; }

static __attribute__((noinline)) int gowa_73E0_79b0(spu_context* ctx)
{
    u128* g = ctx->gpr;
    uint8_t* ls = ctx->ls;
    if (SPU_X_IRQ(ctx))
        G7O_DECLINE(0);
    /* the passes from here: do { ...; r114 += 8; } while (r107 > r114) (unsigned) */
    const uint32_t r107 = g[107]._u32[0], r114 = g[114]._u32[0];
    if (r107 <= r114 || r107 - r114 > 8u * 4096u)
        G7O_DECLINE(1);
    const uint32_t m = ((r107 - r114 + 7u) >> 3) - 1u;   /* the passes done here */
    if (m == 0 || (uint64_t)r114 + 8ull * (m + 1u) > 0xFFFFFFFFull)
        G7O_DECLINE(1);
    __m128i d = _mm_setzero_si128();
    for (int i = 0; i < 19; i++)
        d = _mm_or_si128(d, _mm_xor_si128(g7_ld(&g[g7o_kreg[i]]), _mm_load_si128((const __m128i*)g7o_ktab[i])));
    if (!_mm_testz_si128(d, d))
        G7O_DECLINE(2);
    uint32_t nl = 0;
    if (g[116]._u32[0]) {   /* the light loops run r83 times (r46 counts up to it) */
        nl = g[83]._u32[0];
        if (nl == 0 || nl > G7O_LMAX)
            G7O_DECLINE(3);
    }
    const uint32_t r103 = g[103]._u32[0], r77 = g[77]._u32[0], r76 = g[76]._u32[0];
    const uint32_t r73 = g[73]._u32[0], r75 = g[75]._u32[0], r74 = g[74]._u32[0];
    const uint32_t r105 = g[105]._u32[0], r106 = g[106]._u32[0];
    const int fast_on = *(volatile int*)&g_edge_fast != 0;
    const __m128i ONE4 = g7_ld(&g[33]), HALF4 = g7_ld(&g[72]), R1014 = g7_ld(&g[101]), R1024 = g7_ld(&g[102]);
    const __m128i EPS4 = g7_ld(&g[84]);
    int fast = fast_on;
    if (fast && nl) {   /* the registers a pass multiplies, compares or adds (r44 is a mask: it needs no check) */
        __m128i nf = _mm_setzero_si128();
        nf = g7_nf4(nf, ONE4); nf = g7_nf4(nf, HALF4); nf = g7_nf4(nf, R1014); nf = g7_nf4(nf, R1024);
        fast = !g7_nf_any(nf) && g7_posnormal(EPS4);
    } else if (fast) {
        fast = !g7_nf_any(g7_nf4(_mm_setzero_si128(), ONE4));
    }
    /* the entries of every pass (I) and, by the offsets' range, the positions, normals and the stores r73 r75 r74
     * (ra/rl), when none of them wraps the local store */
    const uint32_t ib = r103 & G7O_LSQ, in = 128u * m;
    uint32_t ra[5], rl[5];
    int ranges = ib + in <= SPU_LS_SIZE;
    if (ranges) {
        __m256i mn = _mm256_set1_epi32(-1), mx = _mm256_setzero_si256();
        const __m256i w3 = _mm256_setr_epi8(15, 14, 13, 12, 15, 14, 13, 12, 15, 14, 13, 12, 15, 14, 13, 12,
                                            15, 14, 13, 12, 15, 14, 13, 12, 15, 14, 13, 12, 15, 14, 13, 12);
        for (uint32_t p = 0; p < m; p++)
            for (uint32_t q = 0; q < 4; q++) {
                const __m256i v = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)&ls[ib + 128u * p + 32u * q]), w3);
                mn = _mm256_min_epu32(mn, v);
                mx = _mm256_max_epu32(mx, v);
            }
        __m128i mn4 = _mm_min_epu32(g7_lo(mn), g7_hi(mn)), mx4 = _mm_max_epu32(g7_lo(mx), g7_hi(mx));
        mn4 = _mm_min_epu32(mn4, _mm_shuffle_epi32(mn4, 0x4E)); mx4 = _mm_max_epu32(mx4, _mm_shuffle_epi32(mx4, 0x4E));
        mn4 = _mm_min_epu32(mn4, _mm_shuffle_epi32(mn4, 0xB1)); mx4 = _mm_max_epu32(mx4, _mm_shuffle_epi32(mx4, 0xB1));
        const uint32_t omin = g7_w0(mn4), omax = g7_w0(mx4);
        const uint32_t bases[5] = { r77, r76, r73, r75, r74 };
        for (int i = 0; i < 5 && ranges; i++) {
            const uint32_t b = bases[i] & SPU_LS_MASK;
            if (omax >= SPU_LS_SIZE || b + omax + 16u > SPU_LS_SIZE) {
                ranges = 0;
                break;
            }
            ra[i] = (b + omin) & ~0xFu;
            rl[i] = ((b + omax) & ~0xFu) + 16u - ra[i];
        }
    }
    /* two passes at once (the second's entries, positions and normals read before the first's stores): only when
     * no store reaches them */
    int pairs = ranges;
    for (int s = 2; s < 5 && pairs; s++)
        if (g7o_meet(ra[s], rl[s], ib, in) || g7o_meet(ra[s], rl[s], ra[0], rl[0]) || g7o_meet(ra[s], rl[s], ra[1], rl[1]))
            pairs = 0;
    g7o_light lt[nl ? nl : 1];   /* on the stack as much as the lights need (the PS5's thread stacks are ~2 MB) */
    if (nl) {
        /* light 0's shuffle control: selb(F920, r104, r117) (F920 a pass reads; r104 the table checked above);
         * the other lights': r104 or F920 (r64) by r100 > 16k */
        const __m128i f920 = g7_lsr(ls, 0xF920);
        if (!_mm_testz_si128(_mm_xor_si128(f920, _mm_setr_epi32(0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F)),
                             _mm_set1_epi32(-1)))
            G7O_DECLINE(4);
        /* F920's and r104's bytes differ in bit 4 only: r117's bit 4 of each byte picks; whole lights only */
        const int b4 = _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_and_si128(g7_ld(&g[117]), _mm_set1_epi8(0x10)), _mm_set1_epi8(0x10)));
        if (b4 != 0 && b4 != 0xFFFF)
            G7O_DECLINE(4);
        if (((g[94]._u32[0] ^ r105) & G7O_LSQ) || ((g[95]._u32[0] ^ r106) & G7O_LSQ))
            G7O_DECLINE(4);   /* 0x7DC0 reads light 0's records back at r94/r95 */
        /* the lights (A B C) and the records (R105 R106), without wrapping the local store; the entries (I) and by
         * the offsets' range the positions, normals and stores: above */
        const uint32_t a99 = g[99]._u32[0] & G7O_LSQ, a97 = g[97]._u32[0] & G7O_LSQ;
        const uint32_t a98 = g[98]._u32[0] & G7O_LSQ, q105 = r105 & G7O_LSQ, q106 = r106 & G7O_LSQ;
        const uint32_t ln = 16u * nl, rn = 96u * nl;
        if (!ranges || a99 + ln > SPU_LS_SIZE || a97 + ln > SPU_LS_SIZE || a98 + ln > SPU_LS_SIZE ||
            q105 + rn > SPU_LS_SIZE || q106 + rn > SPU_LS_SIZE)
            G7O_DECLINE(5);
        int meet = g7o_meet(q105, rn, q106, rn);
        const uint32_t rda[7] = { ib, ra[0], ra[1], a99, a97, a98, 0xF920u };
        const uint32_t rdl[7] = { in, rl[0], rl[1], ln, ln, ln, 16u };
        for (int i = 0; i < 7; i++)
            meet |= g7o_meet(q105, rn, rda[i], rdl[i]) | g7o_meet(q106, rn, rda[i], rdl[i]);
        for (int s = 2; s < 5; s++)
            for (int i = 0; i < 7; i++)
                if (i != 1 && i != 2)
                    meet |= g7o_meet(ra[s], rl[s], rda[i], rdl[i]);
        if (meet)
            G7O_DECLINE(6);
        /* the lights, once a call (nothing a pass stores reaches them): as each pass reads and splats them */
        const __m256i R93 = g7_bc(g7_ld(&g[93]));
        const int32_t r100 = (int32_t)g[100]._u32[0];
        __m128i nf = _mm_setzero_si128();
        for (uint32_t i = 0; i < nl; i++) {
            const __m128i A = g7_lsr(ls, g[99]._u32[0] + 16u * i), B = g7_lsr(ls, g[97]._u32[0] + 16u * i);
            const __m128i C = g7_lsr(ls, g[98]._u32[0] + 16u * i);
            const __m128i BS = g7_lo(g7_fm(R93, g7_bc(B)));   /* fm(r93, B): the exact op, once */
            const int dir = i == 0 ? b4 != 0 : r100 > (int32_t)(16u * i);
            _mm_storeu_si128((__m128i*)&lt[i].w[0], A);
            _mm_storeu_si128((__m128i*)&lt[i].w[4], BS);
            _mm_storeu_si128((__m128i*)&lt[i].w[8], C);
            lt[i].w[11] = (uint32_t)dir;
            nf = g7_nf4(g7_nf4(nf, A), BS);
            if (dir)
                nf = g7_nf4(nf, _mm_blend_epi32(C, _mm_setzero_si128(), 8));   /* C.w is not used */
        }
        if (g7_nf_any(nf))
            fast = 0;
    }
    G7O_CNT(g7o_cnt_calls);
    const g7o_k K = { g7_bc(ONE4), g7_bc(g7_ld(&g[44])), g7_bc(HALF4), g7_bc(R1014), g7_bc(R1024), g7_bc(EPS4) };
    g7o_rec rec[nl ? nl : 1][2];   /* 384 bytes a light */
    uint32_t done = 0;
    for (uint32_t p = 0; p < m;) {
        const uint32_t np = pairs && p + 1 < m ? 2u : 1u;
        uint32_t off[2][8];
        __m256i V[2][6], out[2][9];
        for (uint32_t q = 0; q < np; q++) {
            const uint32_t e0 = r103 + 128u * (p + q);
            for (uint32_t j = 0; j < 8; j++) {
                uint32_t w;
                memcpy(&w, &ls[((e0 + 16u * j) & G7O_LSQ) + 12u], 4);
                off[q][j] = __builtin_bswap32(w);
            }
            g7o_load8(ls, r77, off[q], &V[q][0], &V[q][1], &V[q][2]);
            g7o_load8(ls, r76, off[q], &V[q][3], &V[q][4], &V[q][5]);
        }
        int ok = 0;
        if (fast) {
            __m256i nf8 = _mm256_setzero_si256();
            for (uint32_t q = 0; q < np; q++)
                for (int i = 0; i < 6; i++)
                    nf8 = g7_nf8(nf8, V[q][i]);
            if (!g7_nf_any(_mm_max_epu32(g7_lo(nf8), g7_hi(nf8)))) {
                ok = np == 2 ? g7o_passes(&K, lt, nl, rec, V, out, 2, 1) : g7o_passes(&K, lt, nl, rec, V, out, 1, 1);
                if (ok) g7o_cnt_add(&g7o_cnt_fast, np); else g7o_cnt_add(&g7o_cnt_redone, np);
            }
        }
        if (!ok) {
            if (np == 2) g7o_passes(&K, lt, nl, rec, V, out, 2, 0); else g7o_passes(&K, lt, nl, rec, V, out, 1, 0);
            g7o_cnt_add(&g7o_cnt_exact, np);
        }
        int last = p + np == m || SPU_X_IRQ(ctx);
#ifdef G7_TEST_COUNT
        if (g7o_test_stop > 0 && p + np >= (uint32_t)g7o_test_stop && p + np < m) {
            last = 1;
            g7o_cnt_stopped++;
        }
#endif
        for (uint32_t q = 0; q < np; q++) {
            if (last && q == np - 1)   /* this pass's records, as the lifted pass leaves them (before its stores, as there,
                                        * after the pass before's): fm's +0 */
                for (uint32_t i = 0; i < nl; i++) {
                    const g7o_rec* r = &rec[i][q];
                    const uint32_t a = r105 + 96u * i, b = r106 + 96u * i;
                    __m256i ox = r->ox, oy = r->oy, oz = r->oz;
                    if (!lt[i].w[11]) {
                        ox = G7O_P0(ox); oy = G7O_P0(oy); oz = G7O_P0(oz);
                    }
                    const __m256i px = G7O_P0(r->px), py = G7O_P0(r->py), pz = G7O_P0(r->pz);
                    g7_lsw(ls, a + 0x00u, g7_lo(ox)); g7_lsw(ls, a + 0x10u, g7_lo(oy));
                    g7_lsw(ls, a + 0x20u, g7_lo(oz)); g7_lsw(ls, a + 0x30u, g7_hi(ox));
                    g7_lsw(ls, a + 0x40u, g7_hi(oy)); g7_lsw(ls, a + 0x50u, g7_hi(oz));
                    g7_lsw(ls, b + 0x00u, g7_lo(px)); g7_lsw(ls, b + 0x10u, g7_lo(py));
                    g7_lsw(ls, b + 0x20u, g7_lo(pz)); g7_lsw(ls, b + 0x30u, g7_hi(px));
                    g7_lsw(ls, b + 0x40u, g7_hi(py)); g7_lsw(ls, b + 0x50u, g7_hi(pz));
                }
            /* 0x8058: r73's fourth words are the fourth vertex's negative x and y sums of each set, then zeros */
            const __m256i* o = out[q];
            const __m256i W73 = _mm256_blend_epi32(_mm256_blend_epi32(_mm256_shuffle_epi32(o[6], 0xFF),
                                                                      _mm256_shuffle_epi32(o[7], 0xFF), 0x22),
                                                   _mm256_setzero_si256(), 0xCC);
            g7o_store8(ls, r73, off[q], o[6], o[7], o[8], W73);
            g7o_store8(ls, r75, off[q], o[0], o[1], o[2], o[2]);
            g7o_store8(ls, r74, off[q], o[3], o[4], o[5], o[5]);
        }
        p += np;
        done = p;
        if (last)
            break;
    }
    for (int i = 0; i < 4; i++) {
        g[103]._u32[i] += 128u * done;
        g[114]._u32[i] += 8u * done;
    }
#ifdef G7_TEST_COUNT
    g7o_cnt_passes += done;
#endif
    return 1;
}

#else
static inline int gowa_73E0_79b0(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
