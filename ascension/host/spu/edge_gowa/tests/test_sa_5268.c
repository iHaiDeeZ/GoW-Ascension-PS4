/* SCREAM aux's 0x5268 loop native (../sa_00005268.h) against the lifted function (ref_sa_5268.inc, copied out of the
 * lift by gen_ref_sa.py): the lifted code alone and the same code with the hook tools/edge_hooks.py puts after
 * loc_00005584 (the native at every arrival at the loop's test) run on copies of one state; every register and the
 * whole local store must come out the same, bit for bit.
 * Two kinds of trial:
 *   whole  the whole function from its entry, as the game calls it: four buffers of n quadwords at r3 (n = r5 / 4
 *          << r6 ...), the parameters at r7 and r8, the stack at r1; the samples mostly audio-like floats (|x| <= 1),
 *          else every kind of word (zeros, -0, denormals, FLT_MAX, exponent 255, any bits); the gain and offset
 *          words ordinary or anything
 *   test   from an arrival at the test (loc_00005584) with every register random: the module's constants (masks,
 *          polynomial coefficients) as the function sets them in most trials, else anything (non-splat, exponent 255,
 *          zeros); bases and offsets anywhere in the local store (wrapping), buffers that overlap; r39/r49/r50 for 1 to a
 *          few hundred passes, sometimes wrapping around 2^32; now and then a pending interrupt (the native must do
 *          nothing)
 *   test_sa_5268 [trials]       (default 20000: half of each kind)
 *   TIME=1 test_sa_5268         ns per pass, lifted and native, on an ordinary call (64 passes) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "../sa_00005268.h"

static long s_calls, s_moved, s_passes;
static int sa_hook_count(spu_context* c)
{
    const uint32_t r39 = c->gpr[39]._u32[0], r49 = c->gpr[49]._u32[0];
    s_calls++;
    const int r = sa_5268_5584(c);
    if (r) {
        s_moved++;
        if (r49) s_passes += (c->gpr[39]._u32[0] - r39) / r49;
    }
    return r;
}
#define SA_HOOK(ctx) sa_hook_count(ctx)
#define SA_REF_RET(ctx) return
#include "ref_sa_5268.inc"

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
/* an audio sample: mostly |x| <= 1, now and then anything */
static uint32_t sample(int nice)
{
    if (nice || rnd() % 16) {
        const uint32_t k = rnd() % 32;
        if (k == 0) return 0;
        if (k == 1) return 0x80000000u;
        if (k == 2) return fb(1.0f);
        if (k == 3) return fb(-1.0f);
        const float f = (frnd() * 2.0f - 1.0f) * (k < 8 ? 1e-6f : 1.0f);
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
        for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) ls_w(&tmp, a, p == 0 ? sample(1) : word());
    }
}
static void base_state(spu_context* c, int nice)
{
    memcpy(c->ls, s_pool[nice ? 0 : rnd() % 4], SPU_LS_SIZE);
    for (int r = 0; r < 128; r++) set4(c, r, word(), word(), word(), word());
    c->pc = 0; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
}

/* the whole function: n passes of four quadwords */
static void setup_whole(spu_context* c, uint32_t n, int nice)
{
    base_state(c, nice);
    const uint32_t sh = rnd() % 3;                   /* r6: the buffers' strides 16 << sh, the pass r49 = 4 << sh */
    splat(c, 6, sh);
    splat(c, 5, (4u * n) << sh >> sh);               /* r50 = r5 << r6: n passes of r49 = 4 << r6 */
    if (!nice && rnd() % 8 == 0) splat(c, 5, rnd() % 512u);
    const uint32_t in = 0x10000u + 16u * (rnd() % 0x1000), out = rnd() % 4 ? 0x24000u + 16u * (rnd() % 0x800) : in;
    splat(c, 3, nice || rnd() % 16 ? in : rnd());
    splat(c, 4, nice || rnd() % 16 ? out : rnd());
    for (uint32_t q = 0; q < 4u * (n + 2u) << sh; q++)
        for (int w = 0; w < 4; w++) ls_w(c, in + 16u * q + 4u * (uint32_t)w, sample(nice));
    /* the parameters: r8 -> the gain words, r7 -> the offset words, r9 flags (byte compares), r1 the stack */
    const uint32_t p7 = 0x3E000u + 16u * (rnd() % 0x100), p8 = p7 + 0x1000u;
    splat(c, 7, p7);
    splat(c, 8, p8);
    for (int w = 0; w < 4; w++) {
        ls_w(c, p8 + 4u * (uint32_t)w, nice || rnd() % 8 ? fb(frnd() * 4.0f - (rnd() % 4 == 0 ? 2.0f : 0.0f)) : word());
        ls_w(c, p7 + 4u * (uint32_t)w, nice || rnd() % 8 ? fb(frnd() * 2.0f - 1.0f) : word());
        ls_w(c, 0x22580u + 4u * (uint32_t)w, nice || rnd() % 8 ? (rnd() % 2 ? 0x80000000u : 0) : word());
    }
    splat(c, 9, rnd() % 4 ? 0 : rnd());
    c->gpr[1]._u32[0] = 0x3FF00u - 16u * (rnd() % 64) + (nice ? 0 : 4u * (rnd() % 4));
}

/* an arrival at the test, every register random but the ones that make n passes */
static const uint32_t k_consts[][2] = {
    { 34, 0x007FFFFFu }, { 38, 0x7F800000u }, { 23, 0x3F800000u }, { 37, 127u }, { 36, 1u }, { 33, 0x3E515A4Bu },
    { 32, 0xBF8649E8u }, { 31, 0x401221A2u }, { 35, 0x4040A8C1u }, { 22, 0xC2FDFFFEu }, { 30, 0x3D9FCB51u },
    { 29, 0x3E677E26u }, { 28, 0x3F322225u }, { 27, 0x3F7FFB19u }, { 20, 0u },
};
static void setup_test(spu_context* c, uint32_t n)
{
    base_state(c, 0);
    if (rnd() % 8)
        for (size_t k = 0; k < sizeof k_consts / sizeof k_consts[0]; k++)
            if (rnd() % 64) splat(c, (int)k_consts[k][0], k_consts[k][1]);
    if (rnd() % 4) { const uint32_t g = rnd() % 4 ? fb(frnd() * 4.0f - 1.0f) : word(); splat(c, 24, g); splat(c, 25, (int32_t)g > 0 ? ~0u : 0); }
    if (rnd() % 4) splat(c, 26, rnd() % 2 ? fb(frnd() * 2.0f - 1.0f) : word());
    const uint32_t step = rnd() % 8 ? 4u << (rnd() % 3) : rnd();
    const uint32_t r39 = rnd() % 4 ? 0 : rnd();
    splat(c, 49, step);
    splat(c, 39, r39);
    c->gpr[50]._u32[0] = rnd() % 16 ? r39 + step * n - (rnd() % step) : rnd();
    /* the lifted loop has no cap: keep the passes (while r50 > r39, r39 += r49, both wrapping) below 1000 */
    uint32_t k = 0, x = r39;
    while (k < 1000 && c->gpr[50]._u32[0] > x) { x += step; k++; }
    if (k >= 1000) c->gpr[50]._u32[0] = r39 + step * (rnd() % 64u);
    for (k = 0, x = r39; k < 1000 && c->gpr[50]._u32[0] > x; k++) x += step;
    if (k >= 1000) c->gpr[50]._u32[0] = r39;
    if (rnd() % 4) { splat(c, 44, 16u << (rnd() % 3)); splat(c, 21, 0); }
    if (rnd() % 4) { const uint32_t s = c->gpr[44]._u32[0]; splat(c, 19, 0u - s); }
    const int bases[] = { 46, 43, 41, 47, 45, 42, 40, 48 };
    for (int k = 0; k < 8; k++)
        if (rnd() % 4) c->gpr[bases[k]]._u32[0] = 0x10000u + 16u * (rnd() % 0x2000);
    if (rnd() % 50 == 0) { c->int_enable = 1; c->event_status = 1; c->event_mask = 1; }
}

static int same(const spu_context* a, const spu_context* b, const char* kind, long t)
{
    int reg = -1;
    for (int i = 0; i < 128 && reg < 0; i++)
        if (memcmp(&a->gpr[i], &b->gpr[i], 16)) reg = i;
    const int ls = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0;
    if (reg < 0 && !ls) return 1;
    printf("%s trial %ld: ", kind, t);
    if (reg >= 0)
        printf("r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X\n", reg, a->gpr[reg]._u32[0], a->gpr[reg]._u32[1],
               a->gpr[reg]._u32[2], a->gpr[reg]._u32[3], b->gpr[reg]._u32[0], b->gpr[reg]._u32[1], b->gpr[reg]._u32[2],
               b->gpr[reg]._u32[3]);
    else
        for (uint32_t x = 0; x < SPU_LS_SIZE; x++)
            if (a->ls[x] != b->ls[x]) { printf("LS 0x%05X lifted %02X native %02X\n", x, a->ls[x], b->ls[x]); break; }
    return 0;
}

static void timing(void)
{
    spu_context *a = new_ctx(), *w = new_ctx();
    const uint32_t n = 64;
    setup_whole(a, n, 1);
    double best[2] = { 1e30, 1e30 };
    for (int rep = 0; rep < 9; rep++)
        for (int k = 0; k < 2; k++) {
            const int reps = 2000;
            memcpy(w->ls, a->ls, SPU_LS_SIZE);
            const double t0 = now_ns();
            for (int i = 0; i < reps; i++) {
                memcpy(w->gpr, a->gpr, sizeof a->gpr);
                if (k) ref_sa_fn_5268_hooked(w); else ref_sa_fn_5268(w);
            }
            const double ns = (now_ns() - t0) / reps;
            if (ns < best[k]) best[k] = ns;
        }
    s_moved = s_passes = 0;
    memcpy(w->gpr, a->gpr, sizeof a->gpr); memcpy(w->ls, a->ls, SPU_LS_SIZE);
    ref_sa_fn_5268_hooked(w);
    printf("0x5268, %u passes: lifted %.0f ns a call (%.1f a pass), with the native %.0f ns (%.2fx; %ld passes native)\n",
           n, best[0], best[0] / n, best[1], best[0] / best[1], s_passes);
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
    long wrong[2] = { 0 }, done[2] = { 0 }, moved[2] = { 0 }, passes[2] = { 0 };
    for (long t = 0; t < trials; t++) {
        const int kind = (int)(t & 1);
        const uint32_t n = 1u + (rnd() % 16 == 0 ? rnd() % 300u : rnd() % 20u);
        if (kind == 0) setup_whole(a, n, rnd() % 4 == 0);
        else setup_test(a, n);
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        b->pc = a->pc; b->int_enable = a->int_enable; b->event_status = a->event_status; b->event_mask = a->event_mask;
        const long m0 = s_moved, p0 = s_passes;
        if (kind == 0) { ref_sa_fn_5268(a); ref_sa_fn_5268_hooked(b); }
        else { ref_sa_5584(a); ref_sa_5584_hooked(b); }
        done[kind]++;
        moved[kind] += s_moved - m0;
        passes[kind] += s_passes - p0;
        if (!same(a, b, kind ? "test" : "whole", t) && ++wrong[kind] > 5) break;
    }
    printf("0x5268 whole function: %ld trials, the native moved %ld times (%ld passes), %ld wrong\n", done[0], moved[0],
           passes[0], wrong[0]);
    printf("0x5268 from the test:  %ld trials, the native moved %ld times (%ld passes), %ld wrong\n", done[1], moved[1],
           passes[1], wrong[1]);
    return wrong[0] || wrong[1];
}
