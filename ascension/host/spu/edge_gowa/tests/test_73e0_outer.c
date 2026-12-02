/* The native of 0x73E0's outer lighting loop 0x79B0 (../fn_000073E0_outer.h) against the lifted loop (ref_79b0.inc:
 * gen_ref.py's multi-block copy of the lift, the inner loops 0x7BB4 and 0x7ED8 lifted too), on random states: the
 * native's passes and then the lifted loop from its head (the last pass, as the hook does it) against the lifted loop
 * alone. Every register and the whole local store must come out the same, bit for bit. Half the trials are game-like
 * (the module's tables, separate streams, unit normals, lights with an attenuation, colours), half adversarial (any
 * finite word: zeros of both signs, denormals, FLT_MAX..., odd masks in r44, r33...); some lay the streams over one
 * another (the native must then decline or still match), stop the native early (as an interrupt does), have an
 * interrupt pending on the way in (it must decline), break a table register, or plant a non-finite word (exponent 255)
 * where the fast path reads: then the native with the fast path must leave what it leaves without it, bit for bit.
 * Every call that did passes is also checked at the loop head, as the check build's EDGE_POST_MATCH does: the lifted
 * loop run for the same passes leaves the same local store (the last native pass's records too) and r103/r114, and
 * the native changed no other register. Runs in the SPU float mode (MXCSR round to zero, FTZ, DAZ).
 * TIME=1: ns per eight-vertex pass, the lifted loop (its inner loops lifted; and hooked to the inner natives, as the
 * game runs now) against the native + the lifted last pass. run_outer.sh builds and runs it. */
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
#include "../fn_000073E0_outer.h"
typedef int (*t_native)(spu_context* ctx);
static inline int edge_hook(int id, t_native fn, spu_context* ctx) { (void)id; return fn(ctx); }
#include "ref_79b0.inc"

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

/* the module's tables, LS F870..F920 (jobmod_7868e9b847d1_e6D98.bin at 0xB870, loaded at 0x4000), and the registers the
 * preheader loads them into (F920 the loop reads into r3 every pass) */
static const uint32_t k_tab[12][4] = {
    { 0x00010203u, 0x18191A1Bu, 0x04050607u, 0x10111213u }, { 0x18191A1Bu, 0x10111213u, 0x00010203u, 0x04050607u },
    { 0x04050607u, 0x08090A0Bu, 0x18191A1Bu, 0x14151617u }, { 0x10111213u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu },
    { 0x0C0D0E0Fu, 0x00010203u, 0x10111213u, 0x1C1D1E1Fu }, { 0x04050607u, 0x08090A0Bu, 0x14151617u, 0x18191A1Bu },
    { 0x04050607u, 0x18191A1Bu, 0x0C0D0E0Fu, 0x80808080u }, { 0x1C1D1E1Fu, 0x00010203u, 0x0C0D0E0Fu, 0x80808080u },
    { 0x0C0D0E0Fu, 0x08090A0Bu, 0x14151617u, 0x10111213u }, { 0x08090A0Bu, 0x0C0D0E0Fu, 0x1C1D1E1Fu, 0x18191A1Bu },
    { 0x04050607u, 0x00010203u, 0x10111213u, 0x14151617u }, { 0x00010203u, 0x04050607u, 0x08090A0Bu, 0x0C0D0E0Fu },
};
static const int k_tab_reg[11] = { 108, 109, 110, 104, 118, 119, 120, 121, 111, 112, 113 };

/* a random direction, about unit length */
static void unitv(uint32_t* x, uint32_t* y, uint32_t* z)
{
    float a, b, c, l;
    do { a = frange(-1, 1); b = frange(-1, 1); c = frange(-1, 1); l = a * a + b * b + c * c; } while (l < 0.01f || l > 1.0f);
    l = 1.0f / __builtin_sqrtf(l);
    *x = fb(a * l); *y = fb(b * l); *z = fb(c * l);
}

/* the state at the loop head, as the preheader leaves it: n passes, nl lights; kind: 0 the streams apart, 1-8 laid
 * over one another or a register off (the native declines or must still match) */
typedef struct { uint32_t idx, nrm, pos, o73, o75, o74, a99, a97, a98, r106, r105, nverts; } layout_t;
static layout_t s_lay;
static uint32_t s_cur;
static uint32_t alloc(uint32_t size)
{
    const uint32_t a = s_cur;
    s_cur += (size + 15u) & ~15u;
    s_cur += 16u * (rnd() % 32);
    return a;
}
static void setup(spu_context* c, int adv, uint32_t n, uint32_t nl, int kind)
{
    u128* g = c->gpr;
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            g[r]._u32[i] = rnd();
    fill_ls(c, adv);
    for (int t = 0; t < 12; t++)
        lsq(c, 0xF870u + 16u * t, k_tab[t][0], k_tab[t][1], k_tab[t][2], k_tab[t][3]);
    for (int t = 0; t < 11; t++)
        memcpy(g[k_tab_reg[t]]._u32, k_tab[t], 16);
    const uint32_t ff = ~0u;
    g[85]._u32[0] = ff; g[85]._u32[1] = ff; g[85]._u32[2] = 0; g[85]._u32[3] = 0;
    g[80]._u32[0] = 0; g[80]._u32[1] = ff; g[80]._u32[2] = ff; g[80]._u32[3] = 0;
    g[96]._u32[0] = 0; g[96]._u32[1] = 0; g[96]._u32[2] = ff; g[96]._u32[3] = ff;
    g[123]._u32[0] = ff; g[123]._u32[1] = 0; g[123]._u32[2] = ff; g[123]._u32[3] = 0;
    splat(&g[59], 0x00010203u); splat(&g[82], 0x04050607u); splat(&g[81], 0x08090A0Bu); splat(&g[78], 0x0C0D0E0Fu);
    if (!adv || rnd() % 2) {
        splat(&g[33], fb(1.0f)); splat(&g[44], 0x80000000u); splat(&g[72], fb(0.5f)); splat(&g[84], 0x38D1B717u);
        splat(&g[101], fb(3.0f)); splat(&g[102], fb(2.0f));
    } else {
        freg(&g[33], adv, 0.0f, 2.0f); for (int i = 0; i < 4; i++) g[44]._u32[i] = rnd() & 0xFF7FFFFFu;
        freg(&g[72], adv, 0.0f, 1.0f); freg(&g[84], adv, 0.0f, 0.01f); freg(&g[101], adv, 0.0f, 4.0f);
        freg(&g[102], adv, 0.0f, 4.0f);
        if (rnd() % 2) splat(&g[44], 0x80000000u);
    }
    if (!adv) splat(&g[93], fb(frange(0.5f, 1.5f))); else freg(&g[93], adv, 0.0f, 2.0f);
    /* the passes: r107 vertices from r114 */
    const uint32_t start = (rnd() % 4 == 0) ? 8u * (rnd() % 64) : 0;
    splat(&g[114], start);
    if (adv && rnd() % 4 == 0) for (int i = 1; i < 4; i++) g[114]._u32[i] = rnd();
    g[107]._u32[0] = start + 8u * n - rnd() % 8u;
    /* the lights: r83 of them, r116 = cgti(r83, 0), r100 = 16 * the directional ones, r117 = r100 > 0 splat */
    g[83]._u32[0] = nl;
    for (int i = 0; i < 4; i++) g[116]._u32[i] = (int32_t)g[83]._u32[i] > 0 ? ~0u : 0u;
    if (adv && nl && rnd() % 16 == 0) g[116]._u32[0] = 0;   /* r116 says none: the light loops are skipped */
    const uint32_t ndir = nl ? rnd() % (nl + 1) : 0;
    splat(&g[100], 16u * ndir);
    if (adv && rnd() % 4 == 0) for (int i = 1; i < 4; i++) g[100]._u32[i] = rnd();
    splat(&g[117], (int32_t)g[100]._u32[0] > 0 ? ~0u : 0u);
    /* the streams: entries (word 3 the offset), normals, positions, the three outputs, the lights, the records */
    const uint32_t nverts = 8u * n + rnd() % 16u, nb = 16u * nverts;
    s_cur = 0x11000u + 16u * (rnd() % 1024);
    int order[10];
    for (int i = 0; i < 10; i++) order[i] = i;
    for (int i = 9; i > 0; i--) { const int j = (int)(rnd() % (uint32_t)(i + 1)), t = order[i]; order[i] = order[j]; order[j] = t; }
    layout_t L;
    const int same = rnd() % 2;   /* the normals are the entries (the game: r76 = r103) */
    for (int k = 0; k < 10; k++)
        switch (order[k]) {
        case 0: L.idx = alloc(nb); break;
        case 1: L.nrm = alloc(nb); break;
        case 2: L.pos = alloc(nb); break;
        case 3: L.o73 = alloc(nb); break;
        case 4: L.o75 = alloc(nb); break;
        case 5: L.o74 = alloc(nb); break;
        case 6: L.a99 = alloc(16u * (nl + 1)); break;
        case 7: L.a97 = alloc(16u * (nl + 1)); break;
        case 8: L.a98 = alloc(16u * (nl + 1)); break;
        case 9: L.r106 = alloc(4800u + 96u * (nl + 1)); L.r105 = L.r106 + 4800u; break;
        }
    if (same) L.nrm = L.idx;
    if (rnd() % 8 == 0) L.r105 = L.r106 + 96u * (nl + 1) + 16u * (rnd() % 8);   /* not the game's 4800 apart */
    L.nverts = nverts;
    /* offsets: a permutation (or with repeats, odd low bits) of the vertices */
    uint32_t* perm = (uint32_t*)malloc(nverts * 4u);
    for (uint32_t v = 0; v < nverts; v++) perm[v] = v;
    if (rnd() % 4)
        for (uint32_t v = nverts - 1; v > 0; v--) { const uint32_t j = rnd() % (v + 1), t = perm[v]; perm[v] = perm[j]; perm[j] = t; }
    const int dup = adv && rnd() % 4 == 0, odd = adv && rnd() % 4 == 0;
    for (uint32_t v = 0; v < nverts; v++) {
        uint32_t off = 16u * (dup && rnd() % 3 == 0 ? rnd() % nverts : perm[v]);
        if (odd && rnd() % 2) off |= rnd() & 15u;
        uint32_t nx, ny, nz;
        if (!adv) unitv(&nx, &ny, &nz);
        else { nx = lane(1, -1, 1); ny = lane(1, -1, 1); nz = lane(1, -1, 1); }
        lsq(c, L.idx + 16u * v, nx, ny, nz, off);
        if (!same) {
            if (!adv) unitv(&nx, &ny, &nz);
            else { nx = lane(1, -1, 1); ny = lane(1, -1, 1); nz = lane(1, -1, 1); }
            lsq(c, L.nrm + 16u * v, nx, ny, nz, lane(adv, -1, 1));
        }
        lsq(c, L.pos + 16u * v, lane(adv, -50, 50), lane(adv, -50, 50), lane(adv, -50, 50), lane(adv, 0, 1));
    }
    free(perm);
    for (uint32_t k = 0; k <= nl; k++) {
        lsq(c, L.a99 + 16u * k, lane(adv, -60, 60), lane(adv, -60, 60), lane(adv, -60, 60), lane(adv, 0.0f, 0.2f));
        lsq(c, L.a97 + 16u * k, lane(adv, 0, 2), lane(adv, 0, 2), lane(adv, 0, 2), lane(adv, 0, 2));
        uint32_t dx, dy, dz;
        if (!adv) unitv(&dx, &dy, &dz);
        else { dx = lane(1, -1, 1); dy = lane(1, -1, 1); dz = lane(1, -1, 1); }
        lsq(c, L.a98 + 16u * k, dx, dy, dz, lane(adv, -1, 1));
    }
    /* layouts the game does not use: the native must decline or match all the same */
    switch (kind) {
    case 1: {   /* the records over something a pass reads */
        const uint32_t t[6] = { L.idx, L.nrm, L.pos, L.a99, L.a97, 0xF920u };
        L.r106 = (t[rnd() % 6] + 16u * (rnd() % 8)) - (rnd() % 2 ? 0 : 4800u);
        L.r105 = rnd() % 2 ? L.r106 + 4800u : t[rnd() % 6] + 16u * (rnd() % 4);
        break; }
    case 2: {   /* a store stream over the entries, the lights or F920 */
        const uint32_t t[5] = { L.idx, L.a99, L.a97, L.a98, 0xF920u };
        const uint32_t s = t[rnd() % 5] - 16u * (rnd() % 8);
        if (rnd() % 3 == 0) L.o73 = s; else if (rnd() % 2) L.o75 = s; else L.o74 = s;
        break; }
    case 3:     /* a store stream over the positions or the normals (in place) */
        if (rnd() % 2) L.o75 = L.pos + 16u * (rnd() % 4); else L.o73 = L.nrm - 16u * (rnd() % 4);
        if (rnd() % 2) L.o74 = rnd() % 2 ? L.pos : L.nrm;
        break;
    case 4:     /* a store stream over the records */
        L.o74 = L.r106 + 16u * (rnd() % 12) - 16u * (rnd() % 64);
        if (rnd() % 2) L.o73 = L.r105 - 16u * (rnd() % 64);
        break;
    case 5:     /* the two records over each other */
        L.r105 = L.r106 + 16u * (rnd() % 12);
        break;
    case 6:     /* r94/r95 not r105/r106, or r117 by halves */
        if (rnd() % 2) { g[94]._u32[0] = L.r105 + 16u; break; }
        for (int i = 0; i < 4; i++) g[117]._u32[i] = rnd();
        break;
    case 7: {   /* a table register off */
        static const int regs[] = { 85, 80, 96, 123, 59, 82, 81, 78, 108, 109, 110, 104, 118, 119, 120, 121, 111, 112, 113 };
        g[regs[rnd() % 19]]._u32[rnd() % 4] ^= 1u << (rnd() % 32);
        break; }
    case 8:     /* misaligned bases (the lifted code masks the low 4 bits) */
        L.pos |= rnd() & 15u; L.o73 |= rnd() & 15u; L.o75 |= rnd() & 15u; L.idx |= rnd() & 15u;
        if (same) L.nrm = L.idx;
        break;
    }
    if (kind == 1 && rnd() % 2 && L.r106 > 0x10000u) L.r105 = L.r106 + 4800u;
    if (kind == 7 && rnd() % 2) lsw32(c, 0xF920u + 4u * (rnd() % 4), rnd());   /* F920 off: declines with lights */
    g[103]._u32[0] = L.idx; g[76]._u32[0] = L.nrm; g[77]._u32[0] = L.pos;
    g[73]._u32[0] = L.o73; g[75]._u32[0] = L.o75; g[74]._u32[0] = L.o74;
    g[99]._u32[0] = L.a99; g[97]._u32[0] = L.a97; g[98]._u32[0] = L.a98;
    g[105]._u32[0] = L.r105; g[106]._u32[0] = L.r106;
    if (kind != 6) { g[94]._u32[0] = L.r105; g[95]._u32[0] = L.r106; }
    else if (g[94]._u32[0] != L.r105 + 16u) { g[94]._u32[0] = L.r105; g[95]._u32[0] = L.r106; }
    else g[95]._u32[0] = L.r106;
    s_lay = L;
}

/* a non-finite word (exponent 255) where the fast path reads a float: a position, a normal, a light, a register */
static void plant(spu_context* c, uint32_t n, uint32_t nl)
{
    const uint32_t w = 0x7F800000u | (rnd() & 0x807FFFFFu);
    u128* g = c->gpr;
    const uint32_t k = rnd() % 8;
    if (k < 2) {
        static const int regs[] = { 33, 72, 101, 102, 84, 93 };
        g[regs[rnd() % 6]]._u32[rnd() % 4] = w;
        return;
    }
    if (k < 5 && nl) {
        const uint32_t base = k == 2 ? g[99]._u32[0] : k == 3 ? g[97]._u32[0] : g[98]._u32[0];
        lsw32(c, base + 16u * (rnd() % nl) + 4u * (rnd() % 4), w);
        return;
    }
    /* a vertex of some pass: its offset's position or normal */
    const uint32_t v = rnd() % (8u * n);
    const uint32_t off = lsr32(c, g[103]._u32[0] + 16u * v + 12u);
    const uint32_t base = rnd() % 2 ? g[77]._u32[0] : g[76]._u32[0];
    lsw32(c, base + off + 4u * (rnd() % 3), w);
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

/* NaN payloads (from non-finite inputs only) may differ with the operand order the compiler picked (see
 * test_73e0_lights.c); the trials compared here have none */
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

/* the new eight-lane ops against spu_helpers.h's */
static int op_tests(long n)
{
    int bad = 0;
    for (int i = 0; i < 64; i++)   /* g7f_rsq leaves out fi's renormalization: step <= base in every entry */
        if ((spu_frsqest_fraction_lut[i] & 0x3FFu) > ((spu_frsqest_fraction_lut[i] >> 10) & 0x1FFFu) ||
            spu_frsqest_fraction_lut[i] >= 0x800000u) {
            printf("frsqest table entry %d (%06X): a step above the base\n", i, spu_frsqest_fraction_lut[i]);
            bad++;
        }
    for (long t = 0; t < n && bad < 12; t++) {
        u128 a, d;
        for (int i = 0; i < 4; i++) {
            a._u32[i] = (t & 1) ? rnd() : lane(1, -100.0f, 100.0f);
            uint32_t v = rnd() & 0x7FFFFFFFu;   /* a positive normal number, any exponent 1..254 */
            const uint32_t e = 1u + rnd() % 254u;
            d._u32[i] = (e << 23) | (v & 0x7FFFFFu);
        }
        const u128 r1 = spu_frest(a), r2 = spu_fi(d, spu_frsqest(d));
        u128 n1[2], n2[2];
        const __m256i x1 = g7_frest(g7_bc(g7_ld(&a))), x2 = g7f_rsq(g7_bc(g7_ld(&d)));
        g7_st(&n1[0], g7_lo(x1)); g7_st(&n1[1], g7_hi(x1)); g7_st(&n2[0], g7_lo(x2)); g7_st(&n2[1], g7_hi(x2));
        for (int i = 0; i < 4; i++) {
            if (r1._u32[i] != n1[0]._u32[i] || r1._u32[i] != n1[1]._u32[i]) {
                printf("op frest: %08X -> helper %08X, ours %08X/%08X\n", a._u32[i], r1._u32[i], n1[0]._u32[i], n1[1]._u32[i]);
                bad++;
            }
            if (r2._u32[i] != n2[0]._u32[i] || r2._u32[i] != n2[1]._u32[i]) {
                printf("op rsq: %08X -> helper %08X, ours %08X/%08X\n", d._u32[i], r2._u32[i], n2[0]._u32[i], n2[1]._u32[i]);
                bad++;
            }
        }
    }
    printf("op tests (frest, the fast fi(frsqest)): %ld vectors, %d wrong\n", n, bad);
    return bad;
}

static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

/* TIME=1: ns per eight-vertex pass, game-like state, n passes, nl lights */
static void timing(uint32_t nl, uint32_t n)
{
    spu_context *c0 = new_ctx(), *a = new_ctx();
    setup(c0, 0, n, nl, 0);
    c0->gpr[107]._u32[0] = c0->gpr[114]._u32[0] + 8u * n;
    copy_ctx(a, c0);
    if (!gowa_73E0_79b0(a)) { printf("timing: the native declined (lights %u)\n", nl); return; }
    static u128 g0[128];
    memcpy(g0, c0->gpr, sizeof g0);
    const int reps = (int)(4000000u / (n * (nl * 4u + 6u)) + 1u);
    double best[4] = { 1e30, 1e30, 1e30, 1e30 };
    for (int round = 0; round < 5; round++) {
        double t[5];
        t[0] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); ref_000079B0(a); }
        t[1] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); ref_000079B0_hooked(a); }
        t[2] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); gowa_73E0_79b0(a); ref_000079B0_hooked(a); }
        t[3] = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); __asm__ volatile("" ::: "memory"); }
        t[4] = now_ns();
        const double cp = (t[4] - t[3]) / reps;
        for (int k = 0; k < 3; k++) {
            const double v = ((t[k + 1] - t[k]) / reps - cp) / n;
            if (v < best[k]) best[k] = v;
        }
    }
    printf("%u lights, %u passes: ns a pass (8 vertices): lifted %.1f, lifted with the inner natives %.1f, native%s %.1f"
           " (x%.2f against the inner natives)\n", nl, n, best[0], best[1], g_edge_fast ? " (fast)" : " (exact)", best[2],
           best[1] / best[2]);
    free(c0); free(a);
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    if (getenv("SEED")) s_rng ^= strtoull(getenv("SEED"), NULL, 0) * 0x9E3779B97F4A7C15ull;
    if (!s_rng) s_rng = 0x2545F4914F6CDD1Dull;   /* SEED=1 cancelled the start: a zero xorshift state stays 0 */
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("TIME")) {
        static const uint32_t ls[] = { 0, 1, 2, 4, 8 };
        for (int f = 1; f >= 0; f--) {
            g_edge_fast = f;
            for (int i = 0; i < 5; i++) timing(ls[i], 32);
        }
        return 0;
    }
    if (getenv("EXACT"))
        g_edge_fast = 0;
    if (op_tests(400000))
        return 1;
    spu_context *c0 = new_ctx(), *a = new_ctx(), *b = new_ctx(), *h = new_ctx();
    long fails = 0, declined = 0, done = 0, planted = 0, planted_fail = 0, planted_bad = 0, planted_nan = 0, unchanged_bad = 0;
    long head_bad = 0;
    long by_kind[9] = { 0 }, decl_kind[9] = { 0 };
    const int fast0 = g_edge_fast;
    for (long t = 0; t < trials; t++) {
        const int adv = (int)(t & 1);
        const uint32_t n = 1u + ((rnd() % 8 == 0) ? rnd() % 64 : rnd() % 24);
        const uint32_t nl = (rnd() % 10 == 0) ? rnd() % 56 : (rnd() % 4 == 0 ? 0 : 1 + rnd() % 8);
        const int kind = (rnd() % 3) ? 0 : 1 + (int)(rnd() % 8);
        setup(c0, adv, n, nl, kind);
        if (adv && rnd() % 4 == 0) {
            /* a planted non-finite word: the native with the fast path must leave what it leaves without it */
            plant(c0, n, nl);
            copy_ctx(a, c0); copy_ctx(b, c0);
            g_edge_fast = 0;
            const int r0 = gowa_73E0_79b0(a);
            g_edge_fast = 1;
            const int r1 = gowa_73E0_79b0(b);
            g_edge_fast = fast0;
            planted++;
            if (r0 != r1 || memcmp(a->gpr, b->gpr, sizeof a->gpr) || memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
                printf("trial %ld (n %u, lights %u, kind %d): planted non-finite word: fast on and off differ (r %d/%d)\n",
                       t, n, nl, kind, r0, r1);
                planted_fail++;
                if (++fails > 6) { printf("stopping\n"); return 1; }
            }
            /* and the exact native against the lifted loop, NaN payloads aside (no fixed answer otherwise) */
            if (r0) {
                ref_000079B0(a);
                copy_ctx(b, c0);
                ref_000079B0(b);
                const long before = s_nan_only;
                if (compare("planted (info)", t, adv, n, nl, kind, b, a, 1)) planted_bad++;
                if (s_nan_only != before) planted_nan++;
                s_nan_only = before;
            }
            continue;
        }
        copy_ctx(a, c0); copy_ctx(b, c0);
        ref_000079B0(a);
        g7o_test_stop = (rnd() % 8 == 0) ? 1 + (long)(rnd() % n) : 0;   /* an interrupt after that many passes */
        const int irq = rnd() % 64 == 0;   /* an interrupt pending on the way in: the native leaves it to the lifted loop */
        if (irq) { b->int_enable = 1; b->event_mask = 2; b->event_status = 2; }
        const int r = gowa_73E0_79b0(b);
        if (irq) {
            b->int_enable = 0; b->event_mask = 0; b->event_status = 0;
            if (r) { printf("trial %ld: an interrupt was pending and the native did passes\n", t); if (++fails > 6) return 1; }
        }
        g7o_test_stop = 0;
        by_kind[kind]++;
        if (!r) {
            declined++;
            decl_kind[kind]++;
            if (memcmp(b->gpr, c0->gpr, sizeof b->gpr) || memcmp(b->ls, c0->ls, SPU_LS_SIZE)) {
                printf("trial %ld (n %u, lights %u, kind %d): the native declined but changed the state\n", t, n, nl, kind);
                unchanged_bad++;
                if (++fails > 6) { printf("stopping\n"); return 1; }
            }
        } else {
            done++;
            /* at the loop head: the lifted loop run for the native's passes leaves the same local store (the records
             * of the last of them too), r103 and r114; the native changes no other register (check mode's point) */
            const uint32_t k = (b->gpr[114]._u32[0] - c0->gpr[114]._u32[0]) / 8u;
            copy_ctx(h, c0);
            h->gpr[107]._u32[0] = c0->gpr[114]._u32[0] + 8u * k;
            ref_000079B0(h);
            int hb = memcmp(&h->gpr[103], &b->gpr[103], 16) || memcmp(&h->gpr[114], &b->gpr[114], 16);
            if (memcmp(h->ls, b->ls, SPU_LS_SIZE)) {   /* NaN payloads aside, as in compare() */
                const long before = s_nan_only;
                for (uint32_t ad = 0; ad < SPU_LS_SIZE; ad += 4)
                    hb |= words_differ(lsr32(h, ad), lsr32(b, ad));
                s_nan_only = before;
            }
            for (int rr = 0; rr < 128; rr++)
                if (rr != 103 && rr != 114 && memcmp(&b->gpr[rr], &c0->gpr[rr], 16))
                    hb = 1;
            if (hb) {
                printf("trial %ld (adv %d, n %u, lights %u, kind %d): at the loop head after %u passes:\n", t, adv, n, nl,
                       kind, k);
                for (int rr = 0; rr < 128; rr++)
                    if (rr != 103 && rr != 114 && memcmp(&b->gpr[rr], &c0->gpr[rr], 16))
                        printf("  the native changed r%d\n", rr);
                for (int rr = 103; rr <= 114; rr += 11)
                    if (memcmp(&h->gpr[rr], &b->gpr[rr], 16))
                        printf("  r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X\n", rr, h->gpr[rr]._u32[0],
                               h->gpr[rr]._u32[1], h->gpr[rr]._u32[2], h->gpr[rr]._u32[3], b->gpr[rr]._u32[0],
                               b->gpr[rr]._u32[1], b->gpr[rr]._u32[2], b->gpr[rr]._u32[3]);
                int shown = 0;
                for (uint32_t ad = 0; ad < SPU_LS_SIZE && shown < 8; ad += 4)
                    if (lsr32(h, ad) != lsr32(b, ad) && !(is_nan(lsr32(h, ad)) && is_nan(lsr32(b, ad)))) {
                        printf("  local store 0x%05X lifted %08X native %08X\n", ad, lsr32(h, ad), lsr32(b, ad));
                        shown++;
                    }
                printf("  layout: idx %05X nrm %05X pos %05X o73 %05X o75 %05X o74 %05X a99 %05X a97 %05X a98 %05X "
                       "r106 %05X r105 %05X nverts %u\n", s_lay.idx, s_lay.nrm, s_lay.pos, s_lay.o73, s_lay.o75, s_lay.o74,
                       s_lay.a99, s_lay.a97, s_lay.a98, s_lay.r106, s_lay.r105, s_lay.nverts);
                head_bad++;
                if (++fails > 6) { printf("stopping\n"); return 1; }
            }
        }
        ref_000079B0(b);
        if (compare("79B0", t, adv, n, nl, kind, a, b, 0)) {
            if (++fails > 6) { printf("stopping\n"); return 1; }
        }
    }
    printf("79B0: %ld trials, %ld native calls, %ld native passes, %ld wrong, %ld declined, %ld planted (%ld fast on != off)\n",
           trials, done, g7o_cnt_passes, fails, declined, planted, planted_fail);
    printf("at the loop head (the lifted loop run for the native's passes): %ld of %ld calls differ\n", head_bad, done);
    printf("by layout kind (0 apart, 1 records over reads, 2 stores over once-read, 3 stores over positions/normals, "
           "4 stores over records, 5 records over records, 6 r94/r117, 7 a table off, 8 misaligned): ");
    for (int k = 0; k < 9; k++) printf("%s%ld/%ld", k ? " " : "", decl_kind[k], by_kind[k]);
    printf(" declined/trials\n");
    printf("declines: irq %ld, trip count %ld, tables %ld, light count %ld, F920/r117/r94 %ld, range %ld, apart %ld\n",
           g7o_cnt_decl[0], g7o_cnt_decl[1], g7o_cnt_decl[2], g7o_cnt_decl[3], g7o_cnt_decl[4], g7o_cnt_decl[5],
           g7o_cnt_decl[6]);
    printf("passes: %ld fast, %ld exact (%ld of them redone after the fast path), %ld calls stopped early\n",
           g7o_cnt_fast, g7o_cnt_exact, g7o_cnt_redone, g7o_cnt_stopped);
    printf("planted, the exact native against the lifted loop: %ld differ (%ld with NaN payloads only)\n", planted_bad,
           planted_nan);
    printf("NaN words equal but for the payload (compared trials): %ld\n", s_nan_only);
    (void)unchanged_bad;
    return fails ? 1 : 0;
}
