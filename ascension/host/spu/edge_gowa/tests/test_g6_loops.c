/* The joints job's loop natives (../g6_1bdd67b54c3b.h: 0x5C40 and 0x9FB8, ours; with G6_RIGAZ=1 run_g6.sh, rigaz29's
 * routines for 0x5C40 and 0x4138 instead) against the lifted loops (ref_*.inc, copied out of the lift by gen_ref.py):
 * the native does every pass but the last, then the lifted loop runs from its head (the hook's goto); every register
 * and the whole local store must come out as the lifted loop alone leaves them, bit for bit.
 * 0x5C40 states: particles in a small box (w 1, 0 or anything), records whose index pairs share particles within a
 * record and from one record to the next (the passes chain through the local store), rest lengths near the
 * distances, weights in [0, 1]; now and then a zero or huge rest length, words with exponent 255, any bits, indices
 * anywhere, records over the particles; the registers the native needs (the controls) mostly as the code above the
 * loop sets them (g6_req.inc: the shuffle controls, read out of rigaz29's checks by run_g6.sh), else anything (it must
 * decline). Values elsewhere: finite floats of every size and sign, zeros, denormals, now and then exponent 255.
 *   test_g6_loops [trials]    ONLY=0 (0x5C40), 1 (0x4138, G6_RIGAZ only), 2 (0x9FB8); NICE=1: ordinary values only
 *   TIME=1: ns per pass of 0x5C40, TIME=2 of 0x4138, lifted and native (taskset -c 2) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <immintrin.h>
#define G6_TEST_COUNT
#include "spu_context.h"
#include "spu_helpers.h"
#include "../g6_1bdd67b54c3b.h"
#ifdef G6_RIGAZ   /* rigaz29's 0x5C40 / 0x4138 routines, not hooked (see ../g6_1bdd67b54c3b.h): G6_RIGAZ=1 run_g6.sh */
#include "edge_rigaz/spu_g6_routines.c"
static int g6w_5c40(spu_context* ctx) { const uint32_t c = ctx->gpr[44]._u32[0]; gowa_g6_solve_5c40(ctx); return ctx->gpr[44]._u32[0] != c; }
static int g6w_4138(spu_context* ctx) { const uint32_t c = ctx->gpr[22]._u32[0]; gowa_g6_solve_4138(ctx); return ctx->gpr[22]._u32[0] != c; }
#else
static int g6w_5c40(spu_context* ctx) { return g6_59c0_5c40(ctx); }
static int g6w_4138(spu_context* ctx) { return g6_40b8_4138(ctx); }
#endif
#include "ref_5c40.inc"
#include "ref_4138.inc"
#include "ref_9fb8.inc"
#include "g6_req.inc"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }   /* [0, 1) */
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float bf(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

/* a word: mostly a finite float (game-like magnitudes, sometimes huge, tiny, zero or denormal), now and then any
 * bits; exponent 255 only when `hot` */
static uint32_t word(int hot)
{
    const uint32_t k = rnd() % 1000;
    static int nice = -1;
    if (nice < 0) nice = getenv("NICE") ? atoi(getenv("NICE")) : 0;
    if (nice) { const float f = (float)((int)(rnd() % 20001) - 10000) / (float)(1 + rnd() % 1000); return fb(f); }
    if (hot && k < 2) return 0x7F800000u | (rnd() & 0x807FFFFFu);
    if (k < 30) return rnd() & 0x807FFFFFu;                       /* zero or denormal */
    if (k < 60) return (rnd() & 0x80000000u) | 0x7E000000u | (rnd() & 0xFFFFFFu);   /* near the top */
    if (k < 200) { uint32_t v = rnd(); if (((v >> 23) & 0xFFu) == 0xFFu) v ^= 0x00800000u; return v; }
    const float f = (float)((int)(rnd() % 20001) - 10000) / (float)(1 + rnd() % 1000);
    return fb(f);
}

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)calloc(1, sizeof(spu_context));
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    c->ls = c->ls_store;
    return c;
}
static void ls_w(spu_context* c, uint32_t a, uint32_t v)
{
    a &= SPU_LS_MASK & ~3u;
    c->ls[a] = (uint8_t)(v >> 24); c->ls[a + 1] = (uint8_t)(v >> 16); c->ls[a + 2] = (uint8_t)(v >> 8); c->ls[a + 3] = (uint8_t)v;
}
static uint32_t ls_r(const spu_context* c, uint32_t a)
{
    a &= SPU_LS_MASK & ~3u;
    return (uint32_t)c->ls[a] << 24 | (uint32_t)c->ls[a + 1] << 16 | (uint32_t)c->ls[a + 2] << 8 | c->ls[a + 3];
}
static void set4(spu_context* c, int r, uint32_t a, uint32_t b, uint32_t d, uint32_t e)
{
    c->gpr[r]._u32[0] = a; c->gpr[r]._u32[1] = b; c->gpr[r]._u32[2] = d; c->gpr[r]._u32[3] = e;
}
static void splat(spu_context* c, int r, uint32_t v) { set4(c, r, v, v, v, v); }

static int s_force_nice;          /* TIME: ordinary 0x5C40 states only */
static uint32_t s_pb, s_np;       /* the last 0x5C40 state's particles */
static void setup(spu_context* c, int which, uint32_t n, int hot, int req)
{
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) ls_w(c, a, word(hot));
    u128* g = c->gpr;
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            g[r]._u32[i] = word(0);
    /* addresses inside the local store, quadword-aligned mostly */
    static const int addr[] = { 43, 34, 16, 18, 14, 40, 5, 81 };
    for (size_t k = 0; k < sizeof addr / sizeof addr[0]; k++)
        g[addr[k]]._u32[0] = (rnd() % 4 ? 16u * (rnd() % (SPU_LS_SIZE / 16)) : rnd()) & SPU_LS_MASK;
    if (req)
        for (size_t k = 0; k < sizeof k_req / sizeof k_req[0]; k++)
            if (k_req[k].which == which)
                for (int i = 0; i < 4; i++)
                    g[k_req[k].reg]._u32[i] = k_req[k].v[i];
    const uint32_t c0 = rnd() % 4 == 0 ? rnd() : 0;
    if (which == 0) { for (int i = 0; i < 4; i++) g[44]._u32[i] = c0; g[47]._u32[0] = c0 + n; }
    else if (which == 1) { for (int i = 0; i < 4; i++) g[22]._u32[i] = c0; g[26]._u32[0] = c0 + n; }
    else { for (int i = 0; i < 4; i++) g[2]._u32[i] = 16u * n; }
    if (which == 1) {
        /* 0x4138: the constants the code above the loop sets, records of 96 bytes at r16, particles at r18 */
        const int nice = s_force_nice || rnd() % 4 != 0;
        if (req) {
            if (rnd() % 64) set4(c, 27, 0, 0, 0, ~0u);
            if (rnd() % 64) set4(c, 31, 0, 0, ~0u, 0);
            if (rnd() % 64) set4(c, 30, ~0u, 0, 0, 0);
            if (rnd() % 64) set4(c, 25, 0, ~0u, 0, 0);
            if (rnd() % 64) splat(c, 24, 0x80000000u);
            if (rnd() % 64) splat(c, 19, 0);
        }
        splat(c, 28, 0x3F800000u);
        splat(c, 32, rnd() % 8 ? 0xFFFFu : rnd());
        set4(c, 23, fb(frnd() * 0.02f - 0.01f), fb(-frnd() * 0.05f), fb(frnd() * 0.02f - 0.01f), nice ? 0 : word(hot));
        splat(c, 29, nice ? fb(frnd()) : word(hot));
        ls_w(c, 0xC420, word(0)); ls_w(c, 0xC424, word(0)); ls_w(c, 0xC428, word(0)); ls_w(c, 0xC42C, nice ? 0x3F800000u : word(hot));
        const uint32_t np = 1u + rnd() % (rnd() % 4 ? 8u : 200u);
        uint32_t pb = 0x20000u + 64u * (rnd() % 0x400);
        if (!nice && rnd() % 8 == 0) pb = rnd() & SPU_LS_MASK;
        uint32_t rb = 0x08000u + 16u * (rnd() % 0x800);
        if (!nice && rnd() % 16 == 0) rb = pb + 16u * (rnd() % 16);              /* records over the particles */
        if (!nice && rnd() % 32 == 0) rb |= 4u * (rnd() % 4);
        if (!nice && rnd() % 64 == 0) rb = 0xC420u - 0x10u - 96u * (rnd() % 4);   /* over 0xC420 */
        g[16]._u32[0] = rb;
        g[18]._u32[0] = pb;
        for (uint32_t i = 0; i < np; i++) {
            const uint32_t a = pb + 64u * i;
            const float y = frnd() * 0.4f - 0.1f;
            ls_w(c, a, fb(frnd() * 4 - 2)); ls_w(c, a + 4, fb(y)); ls_w(c, a + 8, fb(frnd() * 4 - 2)); ls_w(c, a + 12, nice ? 0x3F800000u : word(hot));
            ls_w(c, a + 16, fb(frnd() * 4 - 2)); ls_w(c, a + 20, fb(y + frnd() * 0.05f)); ls_w(c, a + 24, fb(frnd() * 4 - 2)); ls_w(c, a + 28, 0);
            for (uint32_t o = 32; o < 48; o += 4) ls_w(c, a + o, nice ? fb(frnd()) : word(hot));
        }
        for (uint32_t r = 0; r < n + 2; r++) {
            const uint32_t a = rb + 96u * r;
            const uint32_t idx = rnd() % 4 ? rnd() % np : (nice ? 0 : rnd() & 0xFFFFu);
            ls_w(c, a, idx << 16 | (rnd() & 0xFFFFu)); ls_w(c, a + 4, rnd()); ls_w(c, a + 8, rnd()); ls_w(c, a + 12, rnd());
            ls_w(c, a + 16, fb(frnd() * 0.2f)); ls_w(c, a + 20, fb(frnd() * 0.2f)); ls_w(c, a + 24, fb(frnd() * 0.1f - 0.05f)); ls_w(c, a + 28, nice ? 0 : word(hot));
            float nx = frnd() * 0.2f - 0.1f, ny = 1.0f, nz = frnd() * 0.2f - 0.1f;
            const float nn = sqrtf(nx * nx + ny * ny + nz * nz); nx /= nn; ny /= nn; nz /= nn;
            ls_w(c, a + 32, fb(nx)); ls_w(c, a + 36, fb(ny)); ls_w(c, a + 40, fb(nz)); ls_w(c, a + 44, nice ? 0 : word(hot));
            for (uint32_t o = 48; o < 64; o += 4) ls_w(c, a + o, nice ? fb(frnd() * 0.5f) : word(hot));
            for (uint32_t o = 64; o < 80; o += 4) ls_w(c, a + o, nice ? fb(frnd() * 0.02f - 0.01f) : word(hot));
            ls_w(c, a + 80, fb(frnd() * 4 - 2)); ls_w(c, a + 84, fb(frnd() * 0.1f)); ls_w(c, a + 88, fb(frnd() * 4 - 2)); ls_w(c, a + 92, nice ? 0 : word(hot));
            if (!nice && rnd() % 8 == 0) ls_w(c, a + 16u * (1u + rnd() % 5) + 4u * (rnd() % 4), word(1));
        }
        return;
    }
    if (which != 0)
        return;
    /* 0x5C40: the registers the code above the loop sets (fsmbi masks, constants), particles, records */
    if (req) {
        if (rnd() % 64) set4(c, 46, ~0u, ~0u, 0, 0);
        if (rnd() % 64) set4(c, 42, 0, ~0u, ~0u, 0);
        if (rnd() % 64) set4(c, 53, ~0u, 0, ~0u, 0);
        if (rnd() % 64) set4(c, 36, 0, 0, 0, ~0u);
        if (rnd() % 64 == 0) g[39]._u32[rnd() % 4] ^= 1u << (rnd() % 32);
    }
    const int nice = s_force_nice || rnd() % 4 != 0;
    splat(c, 45, 0x3F800000u);
    splat(c, 57, 0x40000000u);
    splat(c, 52, 0x33D6BF94u);
    if (nice || rnd() % 2) { const float s = frnd(); set4(c, 37, fb(s), fb(s), fb(s), word(0)); }
    if (nice || rnd() % 2) set4(c, 41, fb(frnd() * 8), fb(frnd()), fb(frnd() * 100), fb(frnd()));
    const uint32_t mk = rnd() % 4;
    splat(c, 38, mk == 0 ? 0xFFFFu : mk == 1 ? 0x7FFFu : mk == 2 ? 0xFFFFFFFFu : rnd());
    const uint32_t np = 2u + rnd() % (rnd() % 4 ? 24u : 300u);           /* particles */
    uint32_t pb = 0x20000u + 16u * (rnd() % 0x1000);
    if (!nice && rnd() % 8 == 0) pb = rnd() & SPU_LS_MASK;
    uint32_t rb = 0x08000u + 16u * (rnd() % 0x800);
    if (!nice && rnd() % 16 == 0) rb = pb + 16u * (rnd() % 64);           /* records over the particles */
    if (!nice && rnd() % 32 == 0) rb |= 4u * (rnd() % 4);
    g[34]._u32[0] = pb;
    g[43]._u32[0] = rb;
    s_pb = pb; s_np = np;
    for (uint32_t p = 0; p < np; p++) {
        const uint32_t a = pb + 64u * p;
        if (nice || rnd() % 8) {
            ls_w(c, a, fb(frnd() * 4 - 2)); ls_w(c, a + 4, fb(frnd() * 4 - 2)); ls_w(c, a + 8, fb(frnd() * 4 - 2));
            const uint32_t k = rnd() % 4;
            ls_w(c, a + 12, k == 0 ? 0 : k == 1 ? 0x3F800000u : k == 2 ? 0x80000000u : word(hot));
        }
    }
    uint32_t prev = rnd() % np;
    for (uint32_t r = 0; r < n + 2; r++) {
        const uint32_t a = rb + 64u * r;
        uint32_t ia[4], ib[4];
        for (int i = 0; i < 4; i++) {
            const uint32_t k = rnd() % 16;
            ia[i] = k < 6 ? prev : rnd() % np;                       /* chains: share the last B */
            ib[i] = k == 7 ? ia[i] : rnd() % np;
            if (!nice && k == 8) ia[i] = rnd() & 0xFFFFu;
            if (!nice && k == 9) ib[i] = rnd() & 0xFFFFu;
            prev = ib[i];
            ls_w(c, a + 4u * (uint32_t)i, ia[i] << 16 | ib[i]);
        }
        for (int i = 0; i < 4; i++) {
            /* the rest length: about the distance, or anything */
            const uint32_t pa = pb + 64u * ia[i], pq = pb + 64u * ib[i];
            const float dx = bf(ls_r(c, pq)) - bf(ls_r(c, pa)), dy = bf(ls_r(c, pq + 4)) - bf(ls_r(c, pa + 4));
            const float dz = bf(ls_r(c, pq + 8)) - bf(ls_r(c, pa + 8));
            float rest = sqrtf(dx * dx + dy * dy + dz * dz) * (0.5f + frnd());
            if (!(rest > 1e-3f) || !(rest < 100.0f)) rest = 0.1f + frnd();
            const uint32_t k = rnd() % 64;
            ls_w(c, a + 0x10u + 4u * (uint32_t)i, nice || k > 3 ? fb(rest) : k == 0 ? 0 : k == 1 ? word(hot) : k == 2 ? 0x7F7FFFFFu : fb(1e30f));
            ls_w(c, a + 0x20u + 4u * (uint32_t)i, nice || rnd() % 16 ? fb(frnd()) : word(hot));
            ls_w(c, a + 0x30u + 4u * (uint32_t)i, nice || rnd() % 16 ? fb(frnd()) : word(hot));
        }
    }
}

static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

/* ns per pass of 0x5C40 (TIME=1) or 0x4138 (TIME=2) on an ordinary state: the lifted loop alone, and the native with
 * the lifted loop's last pass. The particles and records go back to their first values before each call (the time of
 * that copy alone is taken off). */
static void timing(int which)
{
    spu_context *c = new_ctx(), *w = new_ctx();
    const uint32_t n = 32;
    s_force_nice = 1;
    int (*nat)(spu_context*) = which ? g6_40b8_4138 : g6_59c0_5c40;
    void (*ref)(spu_context*) = which ? ref_00004138 : ref_00005C40;
    const int cr = which ? 22 : 44, er = which ? 26 : 47;
    for (int r = 0; r < 100; r++) {   /* an ordinary state: one where the native does every pass but the last */
        setup(c, which, n, 0, 1);
        if (!which) { set4(c, 46, ~0u, ~0u, 0, 0); set4(c, 42, 0, ~0u, ~0u, 0); set4(c, 53, ~0u, 0, ~0u, 0); set4(c, 36, 0, 0, 0, ~0u); }
        else { set4(c, 27, 0, 0, 0, ~0u); set4(c, 31, 0, 0, ~0u, 0); set4(c, 30, ~0u, 0, 0, 0); set4(c, 25, 0, ~0u, 0, 0);
               splat(c, 24, 0x80000000u); splat(c, 19, 0); }
        memcpy(w->gpr, c->gpr, sizeof c->gpr); memcpy(w->ls, c->ls, SPU_LS_SIZE);
        if (nat(w) && w->gpr[cr]._u32[0] + 1u == w->gpr[er]._u32[0]) break;
    }
    memcpy(w->ls, c->ls, SPU_LS_SIZE);
    /* the regions the loop writes: 0x5C40 the particles; 0x4138 the particles and the records */
    const uint32_t pa = (which ? c->gpr[18]._u32[0] : s_pb) & (SPU_LS_MASK & ~0xFu), pl = which ? 64u * 200u : 64u * s_np;
    const uint32_t ra = c->gpr[16]._u32[0] & (SPU_LS_MASK & ~0xFu), rl = which ? 96u * (n + 2) : 0;
    double best[3] = { 1e30, 1e30, 1e30 };
    const int ci = which ? 4 : 2;
    const long st0 = g6_cnt[ci][1];
    for (int rep = 0; rep < 9; rep++)
        for (int m = 0; m < 3; m++) {
            const int reps = 4000;
            const double t0 = now_ns();
            for (int i = 0; i < reps; i++) {
                memcpy(w->gpr, c->gpr, sizeof c->gpr);
                memcpy(w->ls + pa, c->ls + pa, pa + pl <= SPU_LS_SIZE ? pl : SPU_LS_SIZE - pa);
                if (rl) memcpy(w->ls + ra, c->ls + ra, ra + rl <= SPU_LS_SIZE ? rl : SPU_LS_SIZE - ra);
                if (m == 2) continue;
                if (m) nat(w);
                ref(w);
            }
            const double ns = (now_ns() - t0) / reps;
            if (ns < best[m]) best[m] = ns;
        }
    const double l = (best[0] - best[2]) / n, v = (best[1] - best[2]) / n;
    printf("0x%s: lifted %.1f ns, native %.1f ns a pass (%.2fx; %u passes a call, the last one lifted; "
           "native stopped early %ld times)\n", which ? "4138" : "5C40", l, v, l / v, n, g6_cnt[ci][1] - st0);
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 6000;
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("TIME")) { timing(atoi(getenv("TIME")) == 2); return 0; }
    static const char* name[3] = { "5C40", "4138", "9FB8" };
    spu_context *a = new_ctx(), *b = new_ctx();
    long wrong[3] = { 0 }, moved[3] = { 0 }, still[3] = { 0 };
    const int only = getenv("ONLY") ? atoi(getenv("ONLY")) : -1;
    for (long t = 0; t < trials; t++) {
#ifdef G6_RIGAZ
        const int which = only >= 0 ? only : (int)(t % 3);
#else
        const int which = only >= 0 ? only : (t % 4 == 3 ? 2 : (int)(t % 4 == 1));
#endif
        const uint32_t n = 1u + ((rnd() % 8 == 0) ? rnd() % 200 : rnd() % 12);
        setup(a, which, n, rnd() % 4 == 0, rnd() % 8 != 0);
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        if (which == 0) ref_00005C40(a); else if (which == 1) ref_00004138(a); else ref_00009FB8(a);
        const int r = which == 0 ? g6w_5c40(b) : which == 1 ? g6w_4138(b) : g6_9f48_9fb8(b);
        if (r) moved[which]++; else still[which]++;
        if (which == 0) ref_00005C40(b); else if (which == 1) ref_00004138(b); else ref_00009FB8(b);
        int bad = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0, reg = -1;
        for (int k = 0; k < 128 && reg < 0; k++)
            if (memcmp(&a->gpr[k], &b->gpr[k], 16)) reg = k;
        if (bad || reg >= 0) {
            printf("%s trial %ld (n %u, native %s): ", name[which], t, n, r ? "moved" : "did nothing");
            if (reg >= 0)
                printf("r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X", reg, a->gpr[reg]._u32[0],
                       a->gpr[reg]._u32[1], a->gpr[reg]._u32[2], a->gpr[reg]._u32[3], b->gpr[reg]._u32[0],
                       b->gpr[reg]._u32[1], b->gpr[reg]._u32[2], b->gpr[reg]._u32[3]);
            else
                for (uint32_t x = 0; x < SPU_LS_SIZE; x++)
                    if (a->ls[x] != b->ls[x]) { printf("LS 0x%05X lifted %02X native %02X", x, a->ls[x], b->ls[x]); break; }
            printf("\n");
            if (++wrong[which] > 5) return 1;
        }
    }
    for (int w = 0; w < 3; w++)
        if (moved[w] + still[w])
            printf("%s: %ld trials, the native moved in %ld, did nothing in %ld, %ld wrong\n", name[w], moved[w] + still[w],
                   moved[w], still[w], wrong[w]);
#ifndef G6_RIGAZ
    printf("(0x5C40: the native did every pass but the last in %ld calls, stopped at a suspect pass in %ld)\n", g6_cnt[2][0],
           g6_cnt[2][1]);
    printf("(0x4138: the native did every pass but the last in %ld calls, stopped at a suspect or overlapping pass in %ld)\n",
           g6_cnt[4][0], g6_cnt[4][1]);
#endif
    return (wrong[0] || wrong[1] || wrong[2]) ? 1 : 0;
}
