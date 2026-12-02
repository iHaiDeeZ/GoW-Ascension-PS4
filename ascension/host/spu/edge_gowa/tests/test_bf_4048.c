/* The bf8bf67dc387 module's 0x4048 loop native (../bf_00004048.h) against the lifted function (ref_bf_4048.inc, copied
 * out of the lift by gen_ref_r2.py): the lifted code alone and the same code with the hook tools/edge_hooks.py puts
 * after loc_000040A8 (the native at every arrival at the pass) run on copies of one state; every register and the whole
 * local store must come out the same, bit for bit.
 * Two kinds of trial:
 *   whole  the whole function from its entry: the record count word (0, 1 to a few hundred, now and then any word with
 *          an all-zero record, which ends the loop, planted within 300) found as the function finds it from r3, r10 and
 *          r11, the records at r3 * 0x1200 + r4 (anywhere, unaligned, wrapping around the local store's end), the box
 *          in r5/r6/r7; plane words mostly ordinary floats with word 0 a small mask, else every kind of word (zeros,
 *          -0, denormals, FLT_MAX, exponent 255, any bits); planes made to hold the box now and then (the loop ends)
 *   at     from an arrival at loc_000040A8 with every register random: r15 anywhere, r19 anywhere (0xFFFFFFFF too) and
 *          r21 at most a few hundred passes on, else at or below it (one pass); r16..r18 any words; now and then a
 *          pending interrupt (the native must do nothing) or a pass cap of 1 to 4
 *   test_bf_4048 [trials]       (default 20000: half of each kind)
 *   TIME=1 test_bf_4048         ns a call, lifted and native, on calls of 1 to 64 passes */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#define BF_TEST_COUNT 1
static uint32_t g_bf_cap = 0x10000u;
#define BF_4048_CAP g_bf_cap
#include "../bf_00004048.h"

static long s_calls, s_moved, s_passes;
static int bf_hook_count(spu_context* c)
{
    const uint32_t r19 = c->gpr[19]._u32[0];
    s_calls++;
    const int r = bf_4048_40a8(c);
    if (r) {
        s_moved++;
        s_passes += c->gpr[19]._u32[0] - r19;
    }
    return r;
}
#define BF_4048_HOOK(ctx) bf_hook_count(ctx)
#define BF_4048_REF_RET(ctx) return
#include "ref_bf_4048.inc"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }

static uint32_t word(void)
{
    const uint32_t k = rnd() % 100, s = rnd() & 0x80000000u;
    if (k < 30) return s | (100u + rnd() % 50u) << 23 | (rnd() & 0x7FFFFFu);
    if (k < 40) return rnd() % 4097u;
    if (k < 46) return s;
    if (k < 52) return s | (rnd() & 0x7FFFFFu);
    if (k < 57) return s | 0x7F000000u | (rnd() & 0xFFFFFFu);
    if (k < 62) return s | 0x7F800000u | (rnd() % 3 ? rnd() & 0x7FFFFFu : 0);
    if (k < 65) return s | 0x7F7FFFFFu;
    if (k < 70) return s | (1u + rnd() % 30u) << 23 | (rnd() & 0x7FFFFFu);
    if (k < 78) return 16u * (rnd() % (SPU_LS_SIZE / 16));
    return rnd();
}
/* a plane or box word: mostly an ordinary float (now and then 0, -0, +-1, tiny), else anything */
static uint32_t fword(int nice)
{
    if (nice || rnd() % 16) {
        const uint32_t k = rnd() % 32;
        if (k == 0) return 0;
        if (k == 1) return 0x80000000u;
        if (k == 2) return fb(1.0f);
        if (k == 3) return fb(-1.0f);
        const float f = (frnd() * 2.0f - 1.0f) * (k < 6 ? 1e-30f : k < 12 ? 1.0f : 200.0f);
        return fb(f);
    }
    return word();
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
static void set4(spu_context* c, int r, uint32_t a, uint32_t b, uint32_t d, uint32_t e)
{
    c->gpr[r]._u32[0] = a; c->gpr[r]._u32[1] = b; c->gpr[r]._u32[2] = d; c->gpr[r]._u32[3] = e;
}
static void splat(spu_context* c, int r, uint32_t v) { set4(c, r, v, v, v, v); }

static uint8_t* s_pool[4];
static void make_pool(void)
{
    for (int p = 0; p < 4; p++) {
        s_pool[p] = (uint8_t*)malloc(SPU_LS_SIZE);
        spu_context tmp; tmp.ls = s_pool[p];
        for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4)
            ls_w(&tmp, a, p == 0 ? ((a & 15) == 0 && rnd() % 8 ? rnd() % 16 : fword(1)) : p == 1 ? fword(0) : word());
    }
}
static void base_state(spu_context* c, int pool)
{
    memcpy(c->ls, s_pool[pool], SPU_LS_SIZE);
    for (int r = 0; r < 128; r++) set4(c, r, word(), word(), word(), word());
    c->pc = 0; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
}
/* record q at base: five planes and the sixth quadword; `hold`: planes the box (any corner) is inside of, often */
static void record(spu_context* c, uint32_t base, uint32_t q, int kind)
{
    const uint32_t r = (base + 96u * q) & ~15u;   /* the quadwords the lifted loads read */
    for (uint32_t w = 0; w < 24; w++) {
        uint32_t v;
        if (kind == 0) v = 0;                                    /* all zero: every S is +0, the loop ends */
        else if (kind == 1) v = (w & 3) == 0 ? rnd() % 16 : fword(1);
        else v = (w & 3) == 0 && rnd() % 2 ? rnd() % 16 : fword(0);
        ls_w(c, r + 4u * w, v);
    }
}
/* the count as the function reads it: the word at `at` within its quadword (rotqby) */
static uint32_t count_at(const spu_context* c, uint32_t at)
{
    const uint32_t q = at & (SPU_LS_MASK & ~15u), s = at & 15u;
    uint32_t v = 0;
    for (uint32_t i = 0; i < 4; i++) v = v << 8 | c->ls[q + ((s + i) & 15u)];
    return v;
}
static int overlaps(uint32_t rec, uint32_t at) { return (((at & ~15u) - (rec & ~15u)) & SPU_LS_MASK) < 96u; }
static void box(spu_context* c, int nice)
{
    for (int r = 5; r <= 7; r++)
        set4(c, r, fword(nice), fword(nice), fword(nice), rnd() % 4 ? fb(1.0f) : fword(nice));
}

static void setup_whole(spu_context* c, uint32_t n)
{
    const int pool = rnd() % 4 ? 0 : 1 + rnd() % 3;
    base_state(c, pool);
    const int nice = pool == 0 && rnd() % 4;
    box(c, nice);
    const uint32_t r3 = rnd() % 4 ? rnd() % 8 : rnd();
    splat(c, 3, r3);
    /* the count word at 0xAC80 + (r3 << 2) + r10 - r11 (rotqby by r11's low bits) */
    const uint32_t r11 = rnd() % 4 ? 16u * (rnd() % 64) : rnd();
    const uint32_t at = rnd() % 8 ? 0x30000u + 4u * (rnd() % 0x1000) : rnd();
    const uint32_t r10 = at - 0xAC80u - (r3 << 2) + r11;
    set4(c, 10, r10, word(), word(), word());
    set4(c, 11, r11, word(), word(), word());
    const uint32_t count = rnd() % 32 == 0 ? 0 : rnd() % 16 == 0 ? rnd() : n;
    const uint32_t r4 = rnd() % 4 ? 16u * (rnd() % (SPU_LS_SIZE / 16)) : rnd();
    splat(c, 4, r4);
    const uint32_t base = (r3 << 9) + (r3 << 12) + r4;
    const int kind = nice ? 1 : 2;
    for (uint32_t q = 0; q < 310 && q < n + 2; q++)
        if (rnd() % 4) record(c, base, q, kind);
    if (rnd() % 3) record(c, base, rnd() % (n + 1), 0);            /* a record the box is inside of: the loop ends */
    if (rnd() % 8) ls_w(c, at & ~3u, count);
    else for (int w = 0; w < 4; w++) ls_w(c, (at & ~15u) + 4u * (uint32_t)w, count);
    if (count_at(c, at) > 300)                                       /* no endless loop: such a record within 300 */
        for (int tries = 0; tries < 64; tries++) {
            const uint32_t q = rnd() % 300;
            if (!overlaps(base + 96u * q, at)) { record(c, base, q, 0); break; }
        }
}

static void setup_at(spu_context* c, uint32_t n)
{
    const int pool = rnd() % 2 ? 0 : 1 + rnd() % 3;
    base_state(c, pool);
    for (int r = 16; r <= 18; r++)
        set4(c, r, rnd() % 4 ? fb(1.0f) : fword(0), fword(pool == 0), fword(pool == 0), fword(pool == 0));
    const uint32_t r15 = rnd() % 4 ? 16u * (rnd() % (SPU_LS_SIZE / 16)) : rnd();
    set4(c, 15, r15, rnd() % 2 ? r15 : word(), word(), word());
    const uint32_t k = rnd() % 8;
    const uint32_t r19 = k == 0 ? 0xFFFFFFFFu : k == 1 ? 0xFFFFFFFEu : k == 2 ? 0 : k < 5 ? rnd() % 1000 : rnd();
    set4(c, 19, r19, rnd() % 2 ? r19 : word(), word(), word());
    uint32_t r21 = rnd() % 8 ? r19 + 1u + n : r19 - rnd() % 4;
    /* the lifted loop has no cap: at most a few hundred passes (while r21 > ++r19) */
    uint32_t p = 1, x = r19 + 1u;
    while (p < 1000 && r21 > x) { x++; p++; }
    if (p >= 1000) r21 = r19 + 1u + rnd() % 64u;
    set4(c, 21, r21, word(), word(), word());
    for (uint32_t q = 0; q < 310 && q < n + 2; q++)
        if (rnd() % 2) record(c, r15, q, pool == 0 ? 1 : 2);
    if (rnd() % 4 == 0) record(c, r15, rnd() % (n + 1), 0);
    if (rnd() % 50 == 0) { c->int_enable = 1; c->event_status = 1; c->event_mask = 1; }
}

static int same(const spu_context* a, const spu_context* b, const char* kind, long t)
{
    int reg = -1;
    for (int i = 0; i < 128 && reg < 0; i++)
        if (memcmp(&a->gpr[i], &b->gpr[i], 16)) reg = i;
    const int ls = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0;
    const int ctl = a->pc != b->pc || a->int_enable != b->int_enable || a->event_status != b->event_status ||
                    a->event_mask != b->event_mask;
    if (reg < 0 && !ls && !ctl) return 1;
    printf("%s trial %ld: ", kind, t);
    if (reg >= 0)
        printf("r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X\n", reg, a->gpr[reg]._u32[0], a->gpr[reg]._u32[1],
               a->gpr[reg]._u32[2], a->gpr[reg]._u32[3], b->gpr[reg]._u32[0], b->gpr[reg]._u32[1], b->gpr[reg]._u32[2],
               b->gpr[reg]._u32[3]);
    else if (ls) {
        for (uint32_t x = 0; x < SPU_LS_SIZE; x++)
            if (a->ls[x] != b->ls[x]) { printf("LS 0x%05X lifted %02X native %02X\n", x, a->ls[x], b->ls[x]); break; }
    } else
        printf("pc/interrupt state differ\n");
    return 0;
}

static void timing1(uint32_t n)
{
    static spu_context *a, *w;
    if (!a) { a = new_ctx(); w = new_ctx(); }
    base_state(a, 0);
    box(a, 1);
    splat(a, 3, 2);
    splat(a, 11, 0x40);
    a->gpr[10]._u32[0] = 0x30000u - 0xAC80u - 8u + 0x40u;
    ls_w(a, 0x30000u, 1000);
    splat(a, 4, 0x20000u);
    const uint32_t base = 2u * 0x1200u + 0x20000u;
    /* records the box is outside of (some plane's S.w1 negative), then one it is inside of */
    for (uint32_t q = 0; q < n - 1; q++) {
        record(a, base, q, 1);
        ls_w(a, base + 96u * q + 4u, fb(-1.0f)); ls_w(a, base + 96u * q + 8u, 0); ls_w(a, base + 96u * q + 12u, 0);
        ls_w(a, base + 96u * q, 4);
    }
    record(a, base, n - 1, 0);
    set4(a, 6, fb(1.0f), fb(1.0f), fb(1.0f), fb(1.0f));
    set4(a, 5, fb(2.0f), fb(2.0f), fb(2.0f), fb(1.0f));
    set4(a, 7, 0, 0, 0, fb(1.0f));
    double best[2] = { 1e30, 1e30 };
    for (int rep = 0; rep < 9; rep++)
        for (int k = 0; k < 2; k++) {
            const int reps = 5000;
            memcpy(w->ls, a->ls, SPU_LS_SIZE);
            const double t0 = now_ns();
            for (int i = 0; i < reps; i++) {
                memcpy(w->gpr, a->gpr, sizeof a->gpr);
                if (k) ref_bf_4048_fn_hooked(w); else ref_bf_4048_fn(w);
            }
            const double ns = (now_ns() - t0) / reps;
            if (ns < best[k]) best[k] = ns;
        }
    s_moved = s_passes = 0;
    memcpy(w->gpr, a->gpr, sizeof a->gpr); memcpy(w->ls, a->ls, SPU_LS_SIZE);
    ref_bf_4048_fn_hooked(w);
    const uint32_t r3 = w->gpr[3]._u32[0];
    printf("0x4048, %2u passes: lifted %5.0f ns a call (%.1f a pass), with the native %5.0f ns (%.2fx; %ld passes native, r3 %u)\n",
           n, best[0], best[0] / n, best[1], best[0] / best[1], s_passes, r3);
}
static void timing(void)
{
    static const uint32_t ns[] = { 1, 2, 3, 4, 8, 16, 64 };
    for (size_t i = 0; i < sizeof ns / sizeof ns[0]; i++) timing1(ns[i]);
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("SEED")) s_rng += (uint64_t)atoll(getenv("SEED")) * 0xD1B54A32D192ED03ull;   /* never 0: xorshift */
    if (!s_rng) s_rng = 1;
    make_pool();
    if (getenv("TIME")) { timing(); return 0; }
    spu_context *a = new_ctx(), *b = new_ctx();
    long wrong[2] = { 0 }, done[2] = { 0 }, moved[2] = { 0 }, passes[2] = { 0 }, capped = 0;
    for (long t = 0; t < trials; t++) {
        const int kind = (int)(t & 1);
        const uint32_t n = 1u + (rnd() % 8 == 0 ? rnd() % 300u : rnd() % 40u);
        g_bf_cap = rnd() % 16 == 0 ? 1u + rnd() % 4 : 0x10000u;
        capped += g_bf_cap < 0x10000u;
        if (kind == 0) setup_whole(a, n);
        else setup_at(a, n);
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        b->pc = a->pc; b->int_enable = a->int_enable; b->event_status = a->event_status; b->event_mask = a->event_mask;
        const long m0 = s_moved, p0 = s_passes;
        if (kind == 0) { ref_bf_4048_fn(a); ref_bf_4048_fn_hooked(b); }
        else { ref_bf_4048_at(a); ref_bf_4048_at_hooked(b); }
        done[kind]++;
        moved[kind] += s_moved - m0;
        passes[kind] += s_passes - p0;
        if (!same(a, b, kind ? "at" : "whole", t) && ++wrong[kind] > 5) break;
    }
    printf("0x4048 whole function: %ld trials, the native moved %ld times (%ld passes), %ld wrong\n", done[0], moved[0],
           passes[0], wrong[0]);
    printf("0x4048 from 0x40A8:    %ld trials, the native moved %ld times (%ld passes), %ld wrong (%ld with a pass cap)\n",
           done[1], moved[1], passes[1], wrong[1], capped);
    printf("0x4048 native exits: box words >= 2^60 %ld, the count ends %ld, words >= 2^60 %ld, the planes end %ld, "
           "cap or interrupt %ld\n", bf_cnt[0], bf_cnt[1], bf_cnt[2], bf_cnt[3], bf_cnt[4]);
    return wrong[0] || wrong[1];
}
