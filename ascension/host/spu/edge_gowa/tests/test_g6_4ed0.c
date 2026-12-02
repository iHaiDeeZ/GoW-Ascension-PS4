/* The joints job's 0x4ED0 native (../g6_1bdd67b54c3b.h: g6_4450_4ed0, the points against a capsule) against the lifted
 * loop (ref_4ed0.inc, copied out of the lift by gen_ref_g6.py): the native runs where tools/edge_hooks.py's
 * "depois_rotulo" hook runs it, at every arrival at the label (the loop's entry and every back edge), and the lifted
 * loop goes on from the label after it, one pass at a time (ref_00004ED0_p); the result must be the lifted loop's alone
 * (ref_00004ED0_x): every register, the whole local store, the same exit, bit for bit.
 * States: a capsule (start, direction, 1 / |d|^2, the clamp 0..1, radii), points around it, some inside (contacts:
 * the lifted code writes the contact records, the contact buffer sometimes full: the loop leaves early), velocities;
 * now and then any words (exponent 255, zeros, denormals) in the points and the capsule, the controls at 0xC1B0/0xC1C0
 * not the module's (the native must decline), contact records over the points.
 *   test_g6_4ed0 [trials]      TIME=1: ns per point without contacts, lifted and native (taskset -c 2) */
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
static uint32_t g6_ref_exit;
#include "ref_4ed0.inc"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }   /* [0, 1) */
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static uint32_t word(int hot)
{
    const uint32_t k = rnd() % 1000;
    if (hot && k < 3) return 0x7F800000u | (rnd() & 0x807FFFFFu);
    if (k < 30) return rnd() & 0x807FFFFFu;
    if (k < 60) return (rnd() & 0x80000000u) | 0x7E000000u | (rnd() & 0xFFFFFFu);
    if (k < 200) { uint32_t v = rnd(); if (((v >> 23) & 0xFFu) == 0xFFu) v ^= 0x00800000u; return v; }
    return fb((float)((int)(rnd() % 20001) - 10000) / (float)(1 + rnd() % 1000));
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
static void ls_v(spu_context* c, uint32_t a, uint32_t x, uint32_t y, uint32_t z, uint32_t w)
{
    ls_w(c, a, x); ls_w(c, a + 4, y); ls_w(c, a + 8, z); ls_w(c, a + 12, w);
}
static void set4(spu_context* c, int r, uint32_t a, uint32_t b, uint32_t d, uint32_t e)
{
    c->gpr[r]._u32[0] = a; c->gpr[r]._u32[1] = b; c->gpr[r]._u32[2] = d; c->gpr[r]._u32[3] = e;
}
static void splat(spu_context* c, int r, uint32_t v) { set4(c, r, v, v, v, v); }

static int s_ord;   /* TIME: no contacts, ordinary values */
static void setup(spu_context* c, uint32_t n, int hot)
{
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            c->gpr[r]._u32[i] = word(0);
    const int nice = s_ord || rnd() % 4 != 0;
    if (nice || rnd() % 8) {
        ls_v(c, 0xC1B0, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213);
        ls_v(c, 0xC1C0, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617);
    } else
        ls_v(c, 0xC1B0 + 16u * (rnd() % 2), rnd(), rnd(), rnd(), rnd());
    /* the capsule */
    const float ax = frnd() * 4 - 2, ay = frnd() * 4 - 2, az = frnd() * 4 - 2;
    const float dx = frnd() * 2 - 1, dy = frnd() * 2 - 1, dz = frnd() * 2 - 1;
    set4(c, 20, fb(ax), fb(ay), fb(az), nice ? 0 : word(hot));
    set4(c, 23, fb(dx), fb(dy), fb(dz), nice ? 0 : word(hot));
    splat(c, 31, fb(1.0f / (dx * dx + dy * dy + dz * dz + 1e-3f)));
    splat(c, 46, 0x3F800000u);
    splat(c, 32, 0);
    const float ra = 0.1f + frnd() * 0.4f, rb = 0.1f + frnd() * 0.4f, rr = 0.2f + frnd() * 0.5f;
    splat(c, 35, fb(ra)); splat(c, 36, fb(rb)); splat(c, 40, fb(rr)); splat(c, 29, fb(1e-6f));
    if (!nice) { const int k = rnd() % 9; static const int rs[] = { 20, 23, 31, 46, 32, 35, 36, 29, 40 }; c->gpr[rs[k]]._u32[rnd() % 4] = word(hot); }
    /* the points: r44 - 0x10 the position, r44 the previous one */
    const uint32_t p0 = 0x20000u + 64u * (rnd() % 0x400) + 16u;
    c->gpr[44]._u32[0] = p0;
    const uint32_t c0 = rnd() % 4 == 0 ? rnd() : 0;
    for (int i = 0; i < 4; i++) c->gpr[52]._u32[i] = c0 + (i ? rnd() % 3 : 0);
    c->gpr[51]._u32[0] = c0 + n;
    for (uint32_t i = 0; i < n + 1; i++) {
        const uint32_t a = p0 + 64u * i;
        const float t = frnd() * 1.4f - 0.2f;
        const int inside = !s_ord && rnd() % 5 == 0;
        const float off = inside ? frnd() * rr * 0.9f : s_ord ? rr + 3.0f + frnd() * 2.0f : rr + 0.01f + frnd() * 2.0f;
        float ox = frnd() * 2 - 1, oy = frnd() * 2 - 1, oz = frnd() * 2 - 1;
        const float on = sqrtf(ox * ox + oy * oy + oz * oz) + 1e-6f;
        ox *= off / on; oy *= off / on; oz *= off / on;
        const float px = ax + dx * t + ox, py = ay + dy * t + oy, pz = az + dz * t + oz;
        const uint32_t kw = rnd() % 4;
        const uint32_t w = kw == 0 ? 0 : kw == 1 ? 0x3F800000u : kw == 2 ? 0x80000000u : (nice ? fb(frnd()) : word(hot));
        ls_v(c, a - 0x10u, fb(px), fb(py), fb(pz), w);
        ls_v(c, a, fb(px - (frnd() - 0.5f) * 0.1f), fb(py - (frnd() - 0.5f) * 0.1f), fb(pz - (frnd() - 0.5f) * 0.1f), w);
        if (!nice && rnd() % 16 == 0) ls_v(c, a - 0x10u + 16u * (rnd() % 2), word(hot), word(hot), word(hot), word(hot));
    }
    /* the contact path: its control (r47 & 31), count r33, buffer r21 (96-byte records), r15, r82 the buffer's size */
    c->gpr[33]._u32[0] = rnd() % 8;
    c->gpr[82]._u32[0] = rnd() % 4 ? 1000 : c->gpr[33]._u32[0] + 1 + rnd() % 3;
    c->gpr[21]._u32[0] = rnd() % 16 ? 0x08000u + 16u * (rnd() % 0x400) : p0 + 16u * (rnd() % 32);
    c->gpr[15]._u32[0] = 0x30000u + 16u * (rnd() % 0x400);
    c->gpr[1]._u32[0] = 0x3F000u - 16u * (rnd() % 64);
    if (rnd() % 2) set4(c, 47, 0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F);
}

static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

/* the hooked loop: the native at every arrival at the label, then one lifted pass */
static void hooked(spu_context* c)
{
    do {
        g6_4450_4ed0(c);
        ref_00004ED0_p(c);
    } while (g6_ref_exit == 0);
}

static void timing(void)
{
    spu_context *c = new_ctx(), *w = new_ctx();
    const uint32_t n = 64;
    s_ord = 1;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) ls_w(c, a, word(0));
    setup(c, n, 0);
    memcpy(w->ls, c->ls, SPU_LS_SIZE);
    double best[2] = { 1e30, 1e30 };
    const long st0 = g6_cnt[3][1];
    for (int rep = 0; rep < 9; rep++)
        for (int m = 0; m < 2; m++) {
            const int reps = 4000;
            const double t0 = now_ns();
            for (int i = 0; i < reps; i++) {
                memcpy(w->gpr, c->gpr, sizeof c->gpr);
                if (m) hooked(w); else ref_00004ED0_x(w);
            }
            const double ns = (now_ns() - t0) / reps / n;
            if (ns < best[m]) best[m] = ns;
        }
    printf("0x4ED0: lifted %.1f ns, native %.1f ns a point (%.2fx; %u points a call, no contact; the native stopped early %ld times)\n",
           best[0], best[1], best[0] / best[1], n, g6_cnt[3][1] - st0);
}

int main(int argc, char** argv)
{
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("TIME")) { timing(); return 0; }
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    spu_context *a = new_ctx(), *b = new_ctx();
    for (uint32_t x = 0; x < SPU_LS_SIZE; x += 4) ls_w(a, x, word(1));
    long wrong = 0, moved = 0, exits[2] = { 0 };
    for (long t = 0; t < trials; t++) {
        const uint32_t n = 1u + ((rnd() % 8 == 0) ? rnd() % 200 : rnd() % 16);
        setup(a, n, rnd() % 4 == 0);
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        ref_00004ED0_x(a);
        const uint32_t ea = g6_ref_exit;
        const long m0 = g6_cnt[3][0] + g6_cnt[3][1];
        hooked(b);
        const uint32_t eb = g6_ref_exit;
        if (g6_cnt[3][0] + g6_cnt[3][1] != m0) moved++;
        exits[ea == 0x4B24]++;
        int reg = -1;
        for (int k = 0; k < 128 && reg < 0; k++)
            if (memcmp(&a->gpr[k], &b->gpr[k], 16)) reg = k;
        const int bad = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0;
        if (bad || reg >= 0 || ea != eb) {
            printf("trial %ld (n %u): ", t, n);
            if (ea != eb) printf("exit lifted %X native %X ", ea, eb);
            if (reg >= 0)
                printf("r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X", reg, a->gpr[reg]._u32[0],
                       a->gpr[reg]._u32[1], a->gpr[reg]._u32[2], a->gpr[reg]._u32[3], b->gpr[reg]._u32[0],
                       b->gpr[reg]._u32[1], b->gpr[reg]._u32[2], b->gpr[reg]._u32[3]);
            else if (bad)
                for (uint32_t x = 0; x < SPU_LS_SIZE; x++)
                    if (a->ls[x] != b->ls[x]) { printf("LS 0x%05X lifted %02X native %02X", x, a->ls[x], b->ls[x]); break; }
            printf("\n");
            if (++wrong > 5) return 1;
        }
        memcpy(a->ls, b->ls, SPU_LS_SIZE);
    }
    printf("4ED0: %ld trials (%ld left the loop at 0x50C4, %ld at 0x4B24: the contact buffer full), the native ran in %ld, "
           "%ld wrong\n", trials, exits[0], exits[1], moved, wrong);
    printf("(the native's calls that did passes: up to the last pass %ld, stopped at a contact or a suspect pass %ld)\n",
           g6_cnt[3][0], g6_cnt[3][1]);
    return wrong ? 1 : 0;
}
