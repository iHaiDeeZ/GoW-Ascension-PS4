/* The native of 0x6AC8's point-light loop 0x6BE0 (../fn_00006AC8_points.h) against the lifted code, on random states:
 *  - the loop: the native (every pass, to the loop's exit) against the lifted loop (ref_6ac8_6be0.inc: gen_ref.py's
 *    multi-block copy, the inner loop 0x6DE0 lifted too), from the loop head as 0x6AC8's preheader leaves it;
 *  - the whole function: 0x6AC8 with the hook put in by tools/edge_hooks.py's own code against 0x6AC8 as lifted
 *    (ref_6ac8_fn.inc: gen_ref_6ac8.py), from the entry (random arguments, the prologue's saves) to the return.
 * Every register and the whole local store must come out the same, bit for bit (two NaNs may differ in their payload:
 * see test_73e0_lights.c; only planted non-finite words make them). Half the trials are game-like (unit-scale
 * positions and lights, colours, the module's constants), half adversarial (any finite word: zeros of both signs,
 * denormals, FLT_MAX...; odd constants in r29 r52 r65 r66 r49 r79 r53); vertices on a light (D = 0) and tiny
 * distances (D flushed to 0) are planted. Layouts: the streams apart, the colours stored over the positions (in
 * place), over the entries still to read, over the lights; misaligned bases; offsets with repeats or anywhere in 32
 * bits (wrapping the local store); odd light offsets; a register off the module's (it must decline); light counts 0
 * (it must decline), 1-8, up to 70 (above PTL_LMAX: decline). Some trials go one pass at a time (no pairs), have an
 * interrupt pending on the way in (it must decline), or plant a non-finite word (exponent 255) where the fast path
 * reads a float (the lights past the end too): then the native with the fast path must leave what it leaves without
 * it, bit for bit. Runs in the SPU float mode (MXCSR round to zero, FTZ, DAZ).
 *   TIME=1: ns per pass and per call, lifted against native. EXACT=1: the exact ops only (GOWA_EDGE_FAST=0).
 *   SEED=n: other random states. run_6ac8.sh builds and runs it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#define G7_TEST_COUNT 1
int g_edge_fast = 1;
#include "../fn_00006AC8_points.h"
typedef int (*t_native)(spu_context* ctx);
static inline int edge_hook(int id, t_native fn, spu_context* ctx) { (void)id; return fn(ctx); }
#include "ref_6ac8_6be0.inc"
#undef SPU_RET
#define SPU_RET(ctx) do { (ctx)->pc = (ctx)->gpr[0]._u32[0]; return; } while (0)
#undef SPU_XFER
#define SPU_XFER(ctx, PC, F) do { (ctx)->pc = (PC); return; } while (0)
#include "ref_6ac8_fn.inc"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float frange(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }

static const uint32_t k_special[] = {
    0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x00000001u, 0x807FFFFFu, 0x00800000u, 0x80800000u,
    0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F7FFFFEu, 0xFF7FFFFEu, 0x7E800000u, 0xFE800000u, 0x807FFFFFu, 0x7F000000u,
    0x0F800000u, 0x70000000u, 0x3F000000u, 0x34000000u, 0x4B000000u, 0x5F000000u, 0x1F000000u, 0x7EFFFFFFu,
};
/* one float word: game-like (adv 0) or any finite word (adv 1); never exponent 255 (see test_73e0_lights.c) */
static uint32_t lane(int adv, float lo, float hi)
{
    const uint32_t k = rnd() % 100;
    if (adv && k < 35)
        return k_special[rnd() % (sizeof k_special / sizeof k_special[0])];
    if (adv && k < 50) {
        uint32_t v = rnd();
        if (((v >> 23) & 0xFFu) == 0xFFu)
            v ^= 0x00800000u;
        return v;
    }
    if (!adv && k < 3)
        return k < 2 ? 0u : 0x80000000u;
    return fb(frange(lo, hi));
}
static void freg(u128* r, int adv, float lo, float hi) { for (int i = 0; i < 4; i++) r->_u32[i] = lane(adv, lo, hi); }
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }
static void lsw32(spu_context* c, uint32_t a, uint32_t v)
{
    a &= SPU_LS_MASK & ~3u;
    c->ls[a] = (uint8_t)(v >> 24); c->ls[a + 1] = (uint8_t)(v >> 16); c->ls[a + 2] = (uint8_t)(v >> 8); c->ls[a + 3] = (uint8_t)v;
}
static uint32_t lsr32(const spu_context* c, uint32_t a)
{
    a &= SPU_LS_MASK & ~3u;
    return (uint32_t)c->ls[a] << 24 | (uint32_t)c->ls[a + 1] << 16 | (uint32_t)c->ls[a + 2] << 8 | c->ls[a + 3];
}
static void lsq(spu_context* c, uint32_t a, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    a &= SPU_LS_MASK & ~15u;
    lsw32(c, a, w0); lsw32(c, a + 4, w1); lsw32(c, a + 8, w2); lsw32(c, a + 12, w3);
}
static void fill_ls(spu_context* c, int adv)
{
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4)
        lsw32(c, a, lane(adv, -60.0f, 60.0f));
}

/* the module's tables at LS F870 F880 F890 (the preheader loads them into r81 r82 r83) */
static const uint32_t k_tab[3][4] = {
    { 0x00010203u, 0x18191A1Bu, 0x04050607u, 0x10111213u }, { 0x18191A1Bu, 0x10111213u, 0x00010203u, 0x04050607u },
    { 0x04050607u, 0x08090A0Bu, 0x18191A1Bu, 0x14151617u },
};

/* ---- the streams ---- */
typedef struct { uint32_t idx, pos, col, s, v, nverts, first, nl; } layout_t;
static layout_t s_lay;
static uint32_t s_cur;
static uint32_t alloc(uint32_t size)
{
    const uint32_t a = s_cur;
    s_cur += (size + 15u) & ~15u;
    s_cur += 16u * (rnd() % 32);
    return a;
}
/* entries (word 3 the offset), positions, colours and the lights (S at s + 16j, V at v + 16j, j = 0..first + nl + 2)
 * for nverts vertices; kind: 0 apart, 1 colours over the positions, 2 colours over the entries, 3 colours over the
 * lights, 4 misaligned bases, 5 offsets anywhere (32 bits), 6 offsets with repeats */
static void streams(spu_context* c, int adv, uint32_t nverts, uint32_t first, uint32_t nl, int kind, layout_t* L)
{
    const uint32_t nb = 16u * nverts, ln = 16u * (first + nl + 3u);
    s_cur = 0x10000u + 16u * (rnd() % 1024);
    int order[5] = { 0, 1, 2, 3, 4 };
    for (int i = 4; i > 0; i--) { const int j = (int)(rnd() % (uint32_t)(i + 1)), t = order[i]; order[i] = order[j]; order[j] = t; }
    for (int k = 0; k < 5; k++)
        switch (order[k]) {
        case 0: L->idx = alloc(nb); break;
        case 1: L->pos = alloc(nb); break;
        case 2: L->col = alloc(nb); break;
        case 3: L->s = alloc(ln); break;
        case 4: L->v = alloc(ln); break;
        }
    L->nverts = nverts; L->first = first; L->nl = nl;
    uint32_t* perm = (uint32_t*)malloc(nverts * 4u);
    for (uint32_t v = 0; v < nverts; v++) perm[v] = v;
    if (rnd() % 4)
        for (uint32_t v = nverts - 1; v > 0; v--) { const uint32_t j = rnd() % (v + 1), t = perm[v]; perm[v] = perm[j]; perm[j] = t; }
    for (uint32_t v = 0; v < nverts; v++) {
        uint32_t off = 16u * perm[v];
        if (kind == 6 && rnd() % 3 == 0) off = 16u * (rnd() % nverts);
        if (kind == 5 && rnd() % 2) off = rnd();
        if (adv && rnd() % 8 == 0) off |= rnd() & 15u;
        lsq(c, L->idx + 16u * v, rnd(), rnd(), rnd(), off);
        lsq(c, L->pos + 16u * v, lane(adv, -50, 50), lane(adv, -50, 50), lane(adv, -50, 50), lane(adv, 0, 1));
        lsq(c, L->col + 16u * v, lane(adv, 0, 1), lane(adv, 0, 1), lane(adv, 0, 1), lane(adv, 0, 1));
    }
    free(perm);
    for (uint32_t j = 0; j < first + nl + 3u; j++) {
        lsq(c, L->s + 16u * j, lane(adv, -60, 60), lane(adv, -60, 60), lane(adv, -60, 60),
            adv ? lane(1, 0, 1) : fb(frange(0.005f, 0.2f)));
        lsq(c, L->v + 16u * j, lane(adv, 0, 2), lane(adv, 0, 2), lane(adv, 0, 2), lane(adv, 0, 2));
    }
    /* a light on a vertex (D = 0) or a hair from one (D flushed to 0) */
    if (nl && rnd() % 3 == 0)
        for (int t = 0, nt = 1 + (int)(rnd() % 4); t < nt; t++) {
            const uint32_t v = rnd() % nverts, j = first + rnd() % nl;
            const uint32_t off = lsr32(c, L->idx + 16u * v + 12u), pa = L->pos + off;
            for (int w = 0; w < 3; w++) {
                uint32_t x = lsr32(c, pa + 4u * w);
                if (rnd() % 4 == 0 && (x & 0x7F800000u) != 0 && (x & 0x7F800000u) != 0x7F800000u) x ^= 1u;   /* tiny */
                lsw32(c, L->s + 16u * j + 4u * w, x);
            }
        }
    switch (kind) {
    case 1:   /* in place: the colours are the positions (or a few quadwords off) */
        L->col = L->pos + 16u * (rnd() % 3) - 16u * (rnd() % 3);
        break;
    case 2:   /* the colours over the entries (later passes read what earlier ones stored) */
        L->col = L->idx + 16u * (rnd() % 16) - 16u * (rnd() % 16);
        break;
    case 3: { /* the colours over the lights: some vertex's colour is a light's S or V */
        const uint32_t v = rnd() % nverts, off = lsr32(c, L->idx + 16u * v + 12u);
        const uint32_t base = rnd() % 2 ? L->s : L->v;
        L->col = base + 16u * (first + (nl ? rnd() % nl : 0)) - off;
        break; }
    case 4:   /* misaligned bases (the lifted code masks the low 4 bits) */
        L->pos |= rnd() & 15u; L->col |= rnd() & 15u; L->idx |= rnd() & 15u; L->s |= rnd() & 15u; L->v |= rnd() & 15u;
        break;
    }
}

/* the loop head's state, as 0x6AC8's preheader leaves it: n passes from r68, nl lights (r85 says whether there are) */
static void setup_loop(spu_context* c, int adv, uint32_t n, uint32_t nl, int kind)
{
    u128* g = c->gpr;
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            g[r]._u32[i] = rnd();
    fill_ls(c, adv);
    for (int t = 0; t < 3; t++)
        lsq(c, 0xF870u + 16u * t, k_tab[t][0], k_tab[t][1], k_tab[t][2], k_tab[t][3]);
    splat(&g[47], 0x00010203u); splat(&g[41], 0x04050607u); splat(&g[39], 0x08090A0Bu); splat(&g[35], 0x0C0D0E0Fu);
    g[54]._u32[0] = ~0u; g[54]._u32[1] = ~0u; g[54]._u32[2] = 0; g[54]._u32[3] = 0;
    g[56]._u32[0] = 0; g[56]._u32[1] = ~0u; g[56]._u32[2] = ~0u; g[56]._u32[3] = 0;
    for (int t = 0; t < 3; t++) memcpy(g[81 + t]._u32, k_tab[t], 16);
    if (!adv || rnd() % 2) {
        splat(&g[29], fb(1.0f)); splat(&g[52], fb(0.5f)); splat(&g[66], fb(2.0f)); splat(&g[65], fb(3.0f));
    } else {
        freg(&g[29], 1, 0.5f, 2.0f); freg(&g[52], 1, 0.0f, 1.0f); freg(&g[66], 1, 0.0f, 4.0f); freg(&g[65], 1, 0.0f, 4.0f);
    }
    if (!adv || rnd() % 2) {
        splat(&g[49], rnd() % 2 ? fb(1.0f) : 0u); splat(&g[79], rnd() % 2 ? fb(0.5f) : 0u);
    } else {
        freg(&g[49], 1, 0.0f, 1.0f); freg(&g[79], 1, 0.0f, 1.0f);
    }
    if (!adv) splat(&g[53], fb(frange(0.5f, 1.5f))); else freg(&g[53], 1, 0.0f, 2.0f);
    /* the passes: r80 vertices from r68 */
    const uint32_t start = (rnd() % 4 == 0) ? 8u * (rnd() % 64) : 0;
    splat(&g[68], start);
    if (adv && rnd() % 4 == 0) for (int i = 1; i < 4; i++) g[68]._u32[i] = rnd();
    g[80]._u32[0] = start + 8u * n - rnd() % 8u;
    /* the lights: r64 = r10 - r9 and r85 = r10 > r9 (each word), r77 r78 r84 = 16 r9, + 16, + 32 */
    const uint32_t first = rnd() % 8u;
    splat(&g[64], nl);
    splat(&g[85], nl ? ~0u : 0u);
    splat(&g[77], 16u * first); splat(&g[78], 16u * first + 16u); splat(&g[84], 16u * first + 32u);
    layout_t L;
    streams(c, adv, 8u * n + rnd() % 16u, first, nl, kind <= 6 ? kind : 0, &L);
    g[67]._u32[0] = L.idx; g[48]._u32[0] = L.pos; g[34]._u32[0] = L.col; g[51]._u32[0] = L.s; g[50]._u32[0] = L.v;
    if (adv && rnd() % 4 == 0)   /* the other words of the address registers are not used */
        for (int i = 1; i < 4; i++) { g[67]._u32[i] = rnd(); g[48]._u32[i] = rnd(); g[34]._u32[i] = rnd(); }
    else
        for (int i = 1; i < 4; i++) { g[67]._u32[i] = L.idx; g[48]._u32[i] = L.pos; g[34]._u32[i] = L.col; }
    switch (kind) {
    case 7: {   /* a register off the module's: it must decline */
        static const int regs[] = { 47, 41, 39, 35, 54, 56, 81, 82, 83 };
        g[regs[rnd() % 9]]._u32[rnd() % 4] ^= 1u << (rnd() % 32);
        break; }
    case 8:     /* odd light offsets (r77 r78 r84 not 16 apart, low bits) */
        g[77]._u32[0] = 16u * (rnd() % 8) + (rnd() & 15u); g[78]._u32[0] = 16u * (rnd() % 8) + (rnd() & 15u);
        g[84]._u32[0] = 16u * (rnd() % 4) + (rnd() & 15u);
        break;
    case 9:     /* r85 says lights, r64 none or too many: it must decline */
        splat(&g[85], ~0u);
        splat(&g[64], rnd() % 2 ? 0u : PTL_LMAX + 1u + rnd() % 8u);
        break;
    }
    s_lay = L;
}

/* a non-finite word (exponent 255) where the fast path reads a float: a position, a colour, a light, a register */
static void plant(spu_context* c, uint32_t n)
{
    const uint32_t w = 0x7F800000u | (rnd() & 0x807FFFFFu);
    u128* g = c->gpr;
    const uint32_t k = rnd() % 8;
    if (k < 2) {
        static const int regs[] = { 29, 52, 66, 65, 49, 79, 53 };
        g[regs[rnd() % 7]]._u32[rnd() % 4] = w;
        return;
    }
    if (k < 4) {   /* a light, or one of the two past the end the last pass reads */
        const uint32_t base = k == 2 ? s_lay.s : s_lay.v;
        lsw32(c, base + 16u * (s_lay.first + rnd() % (s_lay.nl + 2u)) + 4u * (rnd() % 4), w);
        return;
    }
    /* a vertex of some pass: its offset's position or colour */
    const uint32_t v = rnd() % (8u * n);
    const uint32_t off = lsr32(c, g[67]._u32[0] + 16u * v + 12u);
    const uint32_t base = rnd() % 2 ? g[48]._u32[0] : g[34]._u32[0];
    lsw32(c, base + off + 4u * (rnd() % 4), w);
}

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}
static void copy_ctx(spu_context* d, const spu_context* s)
{
    memcpy(d->gpr, s->gpr, sizeof d->gpr);
    memcpy(d->ls, s->ls, SPU_LS_SIZE);
}

/* NaN payloads (from non-finite inputs only) may differ with the operand order the compiler picked */
static long s_nan_only;
static int is_nan(uint32_t w) { return (w & 0x7F800000u) == 0x7F800000u && (w & 0x7FFFFFu); }
static int words_differ(uint32_t x, uint32_t y)
{
    if (x == y) return 0;
    if (is_nan(x) && is_nan(y)) { s_nan_only++; return 0; }
    return 1;
}
static int compare(const char* what, long trial, int adv, uint32_t n, uint32_t nl, int kind, const spu_context* ref,
                   const spu_context* nat, int quiet)
{
    int bad = 0;
    for (int r = 0; r < 128; r++) {
        int d = 0;
        for (int i = 0; i < 4; i++) d |= words_differ(ref->gpr[r]._u32[i], nat->gpr[r]._u32[i]);
        if (d) {
            if (bad < 4 && !quiet)
                printf("%s trial %ld (adv %d, n %u, lights %u, kind %d): r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X\n",
                       what, trial, adv, n, nl, kind, r, ref->gpr[r]._u32[0], ref->gpr[r]._u32[1], ref->gpr[r]._u32[2],
                       ref->gpr[r]._u32[3], nat->gpr[r]._u32[0], nat->gpr[r]._u32[1], nat->gpr[r]._u32[2], nat->gpr[r]._u32[3]);
            bad++;
        }
    }
    int lsbad = 0;
    if (memcmp(ref->ls, nat->ls, SPU_LS_SIZE))
        for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) {
            const uint32_t x = lsr32(ref, a), y = lsr32(nat, a);
            if (words_differ(x, y)) {
                if (lsbad < 4 && !quiet)
                    printf("%s trial %ld (adv %d, n %u, lights %u, kind %d): local store word 0x%05X lifted %08X native %08X\n",
                           what, trial, adv, n, nl, kind, a, x, y);
                lsbad++;
            }
        }
    if (lsbad > 4 && !quiet) printf("  ... %d local store words differ\n", lsbad);
    return bad + lsbad;
}

/* ---- the eight-lane ops against spu_helpers.h's ---- */
static int op_tests(long n)
{
    int bad = 0;
    /* the table: every index in every lane */
    for (uint32_t i = 0; i < 64; i++)
        for (int ln = 0; ln < 8; ln++) {
            uint32_t x[8], y[8];
            for (int k = 0; k < 8; k++) x[k] = (rnd() & ~(0x3Fu << 18)) | (((i + (uint32_t)k * 7u) & 63u) << 18);
            x[ln] = (rnd() & ~(0x3Fu << 18)) | (i << 18);
            _mm256_storeu_si256((__m256i*)y, ptl_lut(_mm256_loadu_si256((const __m256i*)x)));
            for (int k = 0; k < 8; k++)
                if (y[k] != (spu_frsqest_fraction_lut[(x[k] >> 18) & 63u] & 0x7FFFFFu)) {
                    printf("ptl_lut: index %u lane %d: %06X, the table %06X\n", (x[k] >> 18) & 63u, k, y[k],
                           spu_frsqest_fraction_lut[(x[k] >> 18) & 63u]);
                    bad++;
                    break;
                }
        }
    for (int i = 0; i < 64; i++)   /* ptl_rsqf leaves out fi's renormalization: step <= base in every entry */
        if ((spu_frsqest_fraction_lut[i] & 0x3FFu) > ((spu_frsqest_fraction_lut[i] >> 10) & 0x1FFFu) ||
            spu_frsqest_fraction_lut[i] >= 0x800000u) {
            printf("frsqest table entry %d (%06X): a step above the base\n", i, spu_frsqest_fraction_lut[i]);
            bad++;
        }
    for (long t = 0; t < n && bad < 12; t++) {
        u128 a, b, c, d;
        for (int i = 0; i < 4; i++) {
            a._u32[i] = (t & 1) ? rnd() : lane(1, -100.0f, 100.0f);
            b._u32[i] = (t & 2) ? rnd() : lane(1, -100.0f, 100.0f);
            c._u32[i] = lane(1, -100.0f, 100.0f);
            const uint32_t e = 1u + rnd() % 254u;   /* a positive normal number, any exponent 1..254 */
            d._u32[i] = (e << 23) | (rnd() & 0x7FFFFFu);
        }
        const __m256i A = g7_bc(g7_ld(&a)), B = g7_bc(g7_ld(&b)), C = g7_bc(g7_ld(&c)), Dd = g7_bc(g7_ld(&d));
        struct { const char* name; u128 ref; __m256i nat; } r[] = {
            { "frsqest", spu_frsqest(a), ptl_frsqest(A) },
            { "fi(frsqest)", spu_fi(a, spu_frsqest(a)), g7_fi(A, ptl_frsqest(A)) },
            { "rsqf", spu_fi(d, spu_frsqest(d)), ptl_rsqf(Dd) },
            { "fm", spu_fm(a, b), g7_fm(A, B) },
            { "fs", spu_fs(a, b), g7_fs(A, B) },
            { "fma", spu_fma(a, b, c), g7_fma(A, B, C) },
            { "fnms", spu_fnms(a, b, c), g7_fnms(A, B, C) },
            { "fcgt", spu_fcgt(a, b), g7_fcgt(A, B) },
        };
        for (size_t k = 0; k < sizeof r / sizeof r[0]; k++) {
            u128 lo, hi;
            g7_st(&lo, g7_lo(r[k].nat)); g7_st(&hi, g7_hi(r[k].nat));
            for (int i = 0; i < 4; i++)
                if (words_differ(r[k].ref._u32[i], lo._u32[i]) || words_differ(r[k].ref._u32[i], hi._u32[i])) {
                    printf("op %s lane %d: a %08X b %08X c %08X d %08X -> helper %08X, ours %08X/%08X\n", r[k].name, i,
                           a._u32[i], b._u32[i], c._u32[i], d._u32[i], r[k].ref._u32[i], lo._u32[i], hi._u32[i]);
                    bad++;
                    break;
                }
        }
    }
    /* d = +0 (a vertex on the light): the fast y is finite and dist = fm(y', +0) is +0, as the exact ops make it */
    {
        const __m256i Z0 = _mm256_setzero_si256(), y = ptl_rsqf(Z0);
        const __m256i one = _mm256_set1_epi32((int)fb(1.0f)), half = _mm256_set1_epi32((int)fb(0.5f));
        const __m256i y1 = g7r_fma(g7r_fnms(g7r_fm(y, Z0), y, one), g7r_fm(y, half), y);
        const __m256i dist = g7r_fm(y1, Z0);
        const __m256i ye = g7_fi(Z0, ptl_frsqest(Z0));
        const __m256i diste = g7_fm(g7_fma(g7_fnms(g7_fm(ye, Z0), ye, one), g7_fm(ye, half), ye), Z0);
        if (!_mm256_testz_si256(dist, dist) || !_mm256_testz_si256(diste, diste) ||
            ((uint32_t)_mm256_extract_epi32(y1, 0) & 0x7F800000u) == 0x7F800000u) {
            printf("d = +0: fast dist %08X, exact dist %08X\n", (uint32_t)_mm256_extract_epi32(dist, 0),
                   (uint32_t)_mm256_extract_epi32(diste, 0));
            bad++;
        }
    }
    printf("op tests (the table on every index, frsqest, fi, the fast rsq, fm fs fma fnms fcgt): %ld vectors, %d wrong\n", n, bad);
    return bad;
}

static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

/* ---- the whole function from its entry: the arguments 0x6AC8 takes ---- */
static void setup_fn(spu_context* c, int adv, uint32_t n, uint32_t nl, int kind, int path)
{
    u128* g = c->gpr;
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            g[r]._u32[i] = rnd();
    fill_ls(c, adv);
    for (int t = 0; t < 3; t++)
        lsq(c, 0xF870u + 16u * t, k_tab[t][0], k_tab[t][1], k_tab[t][2], k_tab[t][3]);
    if (kind == 7) lsw32(c, 0xF870u + 16u * (rnd() % 3) + 4u * (rnd() % 4), rnd());   /* a table off: it declines */
    const uint32_t first = rnd() % 8u;
    layout_t L;
    streams(c, adv, 8u * n + rnd() % 16u, first, nl, kind <= 6 ? kind : 0, &L);
    /* the light table at r8: words 0 and 1 the offsets of S and V from it */
    const uint32_t r8 = 0x0E000u + 16u * (rnd() % 256);
    lsq(c, r8, L.s - r8, L.v - r8, rnd(), rnd());
    splat(&g[8], r8);
    splat(&g[3], L.col); splat(&g[4], L.pos); splat(&g[6], L.idx);
    splat(&g[9], first); splat(&g[10], first + nl);
    if (kind == 8) { g[10]._u32[0] = first - 1u - rnd() % 3u; }   /* the end before the first: no lights */
    if (path == 1) splat(&g[10], first);                          /* r9 == r10: 0x6FC0, a tail call */
    const uint32_t count = path == 2 ? (rnd() % 2 ? 0u : (uint32_t)-(int32_t)(rnd() % 100)) : 8u * n - rnd() % 8u;
    splat(&g[7], count);
    if (rnd() % 2) g[11]._u32[0] |= 256u; else g[11]._u32[0] &= ~256u;
    if (rnd() % 2) g[12]._u32[0] &= ~0xFFu;
    if (!adv) splat(&g[13], fb(frange(0.5f, 1.5f))); else freg(&g[13], 1, 0.0f, 2.0f);
    /* the stack: the prologue saves r80-r85 r126 and r1 below r1 */
    splat(&g[1], 0x3F000u + 16u * (rnd() % 240));
    if (kind == 3 && rnd() % 2) {   /* the colours over the stack frame */
        const uint32_t v = rnd() % L.nverts, off = lsr32(c, L.idx + 16u * v + 12u);
        splat(&g[3], g[1]._u32[0] - 16u * (1u + rnd() % 9u) - off);
    }
    s_lay = L;
}

/* TIME=1: game-like state, n passes, nl lights: ns a pass, the lifted loop against the native */
static void timing(uint32_t nl, uint32_t n)
{
    spu_context *c0 = new_ctx(), *a = new_ctx();
    setup_loop(c0, 0, n, nl, 0);
    c0->gpr[80]._u32[0] = c0->gpr[68]._u32[0] + 8u * n;
    splat(&c0->gpr[49], fb(1.0f));
    copy_ctx(a, c0);
    if (!gowa_6AC8_6be0(a)) { printf("timing: the native declined (lights %u)\n", nl); return; }
    static u128 g0[128];
    memcpy(g0, c0->gpr, sizeof g0);
    const int reps = (int)(2000000u / (n * (nl * 4u + 6u)) + 1u);
    double best[3] = { 1e30, 1e30, 1e30 };
    for (int round = 0; round < 5; round++) {
        double t[5];
        copy_ctx(a, c0);
        t[0] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); ref_00006BE0(a); }
        t[1] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); gowa_6AC8_6be0(a); }
        t[2] = now_ns();
        ptl_test_nopair = 1;
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); gowa_6AC8_6be0(a); }
        ptl_test_nopair = 0;
        t[3] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); __asm__ volatile("" ::: "memory"); }
        t[4] = now_ns();
        const double cp = (t[4] - t[3]) / reps;
        for (int k = 0; k < 3; k++) {
            const double v = ((t[k + 1] - t[k]) / reps - cp) / n;
            if (v < best[k]) best[k] = v;
        }
    }
    printf("%u lights, %2u passes: ns a pass (8 vertices): lifted %6.1f, native%s %5.1f (x%.2f; one pass at a time %5.1f)\n",
           nl, n, best[0], g_edge_fast ? " (fast)" : " (exact)", best[1], best[0] / best[1], best[2]);
    free(c0); free(a);
}
/* TIME=1: the whole function per call, lifted against hooked */
static void timing_fn(uint32_t nl, uint32_t n)
{
    spu_context *c0 = new_ctx(), *a = new_ctx();
    setup_fn(c0, 0, n, nl, 0, 0);
    splat(&c0->gpr[7], 8u * n);
    copy_ctx(a, c0);
    static u128 g0[128];
    memcpy(g0, c0->gpr, sizeof g0);
    const int reps = (int)(2000000u / (n * (nl * 4u + 6u)) + 1u);
    double best[2] = { 1e30, 1e30 };
    for (int round = 0; round < 5; round++) {
        double t[4];
        t[0] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); ref_fn_6ac8(a); }
        t[1] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); hk_fn_6ac8(a); }
        t[2] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); __asm__ volatile("" ::: "memory"); }
        t[3] = now_ns();
        const double cp = (t[3] - t[2]) / reps;
        for (int k = 0; k < 2; k++) {
            const double v = (t[k + 1] - t[k]) / reps - cp;
            if (v < best[k]) best[k] = v;
        }
    }
    printf("the function, %3u vertices (%2u passes), %u lights: ns a call: lifted %5.0f, hooked%s %4.0f (x%.2f)\n", 8u * n, n,
           nl, best[0], g_edge_fast ? " (fast)" : " (exact)", best[1], best[0] / best[1]);
    free(c0); free(a);
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    if (getenv("SEED")) s_rng ^= strtoull(getenv("SEED"), NULL, 0) * 0x9E3779B97F4A7C15ull;
    if (!s_rng) s_rng = 0x2545F4914F6CDD1Dull;   /* SEED=1 cancelled the start: a zero xorshift state stays 0 */
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("TIME")) {
        for (int f = 1; f >= 0; f--) {
            g_edge_fast = f;
            static const uint32_t ls[] = { 1, 2, 3, 8 };
            for (int i = 0; i < 4; i++) timing(ls[i], 16);
            timing(2, 1); timing(2, 2); timing(2, 8); timing(2, 64);
            timing_fn(2, 1); timing_fn(2, 2); timing_fn(2, 8); timing_fn(2, 16); timing_fn(1, 8); timing_fn(3, 8);
        }
        return 0;
    }
    if (getenv("EXACT"))
        g_edge_fast = 0;
    if (op_tests(400000))
        return 1;
    spu_context *c0 = new_ctx(), *a = new_ctx(), *b = new_ctx();
    long fails = 0, declined = 0, done = 0, planted = 0, planted_fail = 0, planted_bad = 0, irq_bad = 0, nopair = 0;
    long by_kind[10] = { 0 }, decl_kind[10] = { 0 };
    long fn_trials = 0, fn_fails = 0, fn_native = 0, fn_paths[3] = { 0 };
    const int fast0 = g_edge_fast;
    for (long t = 0; t < trials; t++) {
        const int adv = (int)(t & 1);
        /* ---- the loop ---- */
        const uint32_t n = 1u + ((rnd() % 8 == 0) ? rnd() % 64 : rnd() % 16);
        const uint32_t nl = (rnd() % 12 == 0) ? rnd() % 71 : (rnd() % 16 == 0 ? 0 : 1 + rnd() % 8);
        const int kind = (rnd() % 3) ? 0 : 1 + (int)(rnd() % 9);
        setup_loop(c0, adv, n, nl, kind);
        ptl_test_nopair = rnd() % 4 == 0;
        nopair += ptl_test_nopair;
        if (adv && rnd() % 4 == 0) {
            /* a planted non-finite word: the native with the fast path must leave what it leaves without it */
            plant(c0, n);
            copy_ctx(a, c0); copy_ctx(b, c0);
            g_edge_fast = 0;
            const int r0 = gowa_6AC8_6be0(a);
            g_edge_fast = 1;
            const int r1 = gowa_6AC8_6be0(b);
            g_edge_fast = fast0;
            planted++;
            if (r0 != r1 || memcmp(a->gpr, b->gpr, sizeof a->gpr) || memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
                printf("trial %ld (n %u, lights %u, kind %d): planted non-finite word: fast on and off differ (r %d/%d)\n",
                       t, n, nl, kind, r0, r1);
                planted_fail++;
                if (++fails > 6) { printf("stopping\n"); return 1; }
            }
            if (kind != 9) {   /* against the lifted loop, NaN payloads aside */
                if (!r0) ref_00006BE0(a);
                copy_ctx(b, c0);
                ref_00006BE0(b);
                if (compare("planted", t, adv, n, nl, kind, b, a, 0)) {
                    planted_bad++;
                    if (++fails > 6) { printf("stopping\n"); return 1; }
                }
            }
        } else {
            copy_ctx(a, c0); copy_ctx(b, c0);
            const int runs = kind != 9;   /* kind 9 may have 2^32 inner passes: the lifted loop is not run */
            if (runs) ref_00006BE0(a);
            const int irq = rnd() % 64 == 0;   /* an interrupt pending on the way in: the native leaves it to the lifted loop */
            if (irq) { b->int_enable = 1; b->event_mask = 2; b->event_status = 2; }
            const int r = gowa_6AC8_6be0(b);
            if (irq) {
                b->int_enable = 0; b->event_mask = 0; b->event_status = 0;
                if (r) { printf("trial %ld: an interrupt was pending and the native did passes\n", t); irq_bad++; if (++fails > 6) return 1; }
            }
            by_kind[kind]++;
            if (!r) {
                declined++;
                decl_kind[kind]++;
                if (memcmp(b->gpr, c0->gpr, sizeof b->gpr) || memcmp(b->ls, c0->ls, SPU_LS_SIZE)) {
                    printf("trial %ld (n %u, lights %u, kind %d): the native declined but changed the state\n", t, n, nl, kind);
                    if (++fails > 6) { printf("stopping\n"); return 1; }
                }
                if (runs) ref_00006BE0(b);   /* the lifted loop then */
            } else
                done++;
            if (runs && compare("6BE0", t, adv, n, nl, kind, a, b, 0)) {
                printf("  layout: idx %05X pos %05X col %05X s %05X v %05X nverts %u first %u (pairs %s)\n", s_lay.idx,
                       s_lay.pos, s_lay.col, s_lay.s, s_lay.v, s_lay.nverts, s_lay.first, ptl_test_nopair ? "off" : "on");
                if (++fails > 6) { printf("stopping\n"); return 1; }
            }
        }
        ptl_test_nopair = 0;
        /* ---- the whole function, every other trial ---- */
        if (t & 2) {
            const uint32_t fn_n = 1u + ((rnd() % 8 == 0) ? rnd() % 64 : rnd() % 16);
            const uint32_t fn_nl = (rnd() % 12 == 0) ? 1 + rnd() % 12 : rnd() % 5;
            const int fkind = (rnd() % 3) ? 0 : 1 + (int)(rnd() % 8);
            const int path = rnd() % 16 == 0 ? 1 : rnd() % 16 == 0 ? 2 : 0;   /* 1: r9 == r10, 2: no vertices */
            setup_fn(c0, adv, fn_n, fn_nl, fkind, path);
            copy_ctx(a, c0); copy_ctx(b, c0);
            const long calls0 = ptl_cnt_calls;
            ref_fn_6ac8(a);
            hk_fn_6ac8(b);
            fn_trials++;
            fn_paths[path]++;
            fn_native += ptl_cnt_calls != calls0;
            if (compare("6AC8", t, adv, fn_n, fn_nl, fkind, a, b, 0)) {
                printf("  (the whole function, path %d)\n", path);
                fn_fails++;
                if (++fails > 6) { printf("stopping\n"); return 1; }
            }
        }
    }
    printf("6BE0: %ld trials, %ld native calls, %ld native passes (%ld fast, %ld exact; %ld in pairs; %ld calls one pass at"
           " a time), %ld wrong, %ld declined, %ld planted (%ld fast on != off, %ld against the lifted loop)\n", trials, done,
           ptl_cnt_passes, ptl_cnt_fast, ptl_cnt_exact, ptl_cnt_paired, nopair, fails - fn_fails, declined, planted,
           planted_fail, planted_bad);
    printf("interrupt on the way in: %ld wrong; lights read again after a store reached them: %ld\n", irq_bad, ptl_cnt_reload);
    printf("by layout kind (0 apart, 1 in place, 2 over the entries, 3 over the lights, 4 misaligned, 5 offsets anywhere, "
           "6 repeats, 7 a register off, 8 odd light offsets, 9 light count off): ");
    for (int k = 0; k < 10; k++) printf("%s%ld/%ld", k ? " " : "", decl_kind[k], by_kind[k]);
    printf(" declined/trials\n");
    printf("declines: interrupt %ld, trip count %ld, registers %ld, light count %ld\n", ptl_cnt_decl[0], ptl_cnt_decl[1],
           ptl_cnt_decl[2], ptl_cnt_decl[3]);
    printf("6AC8 (the whole function, hooked against lifted): %ld trials (%ld loops, %ld r9 == r10, %ld no vertices),"
           " %ld with the native, %ld wrong\n", fn_trials, fn_paths[0], fn_paths[1], fn_paths[2], fn_native, fn_fails);
    printf("fast-path lanes with D = +0 (a vertex on a light, or D flushed to 0): %ld\n", ptl_cnt_d0);
    printf("NaN words equal but for the payload: %ld\n", s_nan_only);
    return fails ? 1 : 0;
}
