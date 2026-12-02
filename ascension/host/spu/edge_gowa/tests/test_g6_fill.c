/* The joints job's debug fill 0x9FB8 (in 0x9F48), round 2: ../g6_r2_1bdd67b54c3b.h's g6_9f48_9fb8_fill against the
 * lifted loop (ref_9fb8.inc, copied out of the lift by gen_ref.py): the native does every pass but the last, then the
 * lifted loop runs from its head (the hook's goto); every register and the whole local store must come out as the
 * lifted loop alone leaves them, bit for bit.
 * States: random local store and registers; r2 a multiple of 16 from 16 to the local store's size (and beyond, up to
 * 0x50000: the fill wraps around), now and then not a multiple of 16 (the native must decline; the lifted loop is not
 * run then: it would run on for 2^28 passes); r5 anywhere (aligned or not, near the end so the fill wraps); r8 the
 * game's 0xAEAE fill or any value.
 *   test_g6_fill [trials]          (default 20000)
 *   TIME=1 test_g6_fill            ns a call for 256 B .. 64 KB: the lifted loop, g6_9f48_9fb8, g6_9f48_9fb8_fill */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "../g6_1bdd67b54c3b.h"
#include "../g6_r2_1bdd67b54c3b.h"
#include "ref_9fb8.inc"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)calloc(1, sizeof(spu_context));
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    c->ls = c->ls_store;
    return c;
}
static void splat(spu_context* c, int r, uint32_t v) { for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = v; }
static uint8_t* s_pool;

static int setup(spu_context* c)
{
    memcpy(c->ls, s_pool + 16u * (rnd() % 1024), SPU_LS_SIZE);
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd();
    const uint32_t k = rnd() % 16;
    uint32_t n;
    if (k < 8) n = 16u * (1u + rnd() % 64u);
    else if (k < 12) n = 16u * (1u + rnd() % 4096u);
    else if (k < 14) n = 16u * (1u + rnd() % (SPU_LS_SIZE / 16));
    else if (k < 15) n = 16u * (1u + rnd() % 0x5000u);                       /* past the local store: wraps */
    else n = rnd() % 4 ? 16u * (1u + rnd() % 64u) + 1u + rnd() % 15u : 0u;     /* not a multiple of 16, or 0 */
    splat(c, 2, n);
    if (rnd() % 8 == 0) c->gpr[2]._u32[1 + rnd() % 3] = rnd();               /* the other lanes anything */
    const uint32_t m = rnd() % 8;
    uint32_t a = m < 4 ? 16u * (rnd() % (SPU_LS_SIZE / 16)) : m < 6 ? rnd() : SPU_LS_SIZE - 16u * (1u + rnd() % 64u) + rnd() % 16u;
    if (rnd() % 16 == 0) a |= rnd() & ~SPU_LS_MASK;                            /* high bits the mask drops */
    c->gpr[5]._u32[0] = a;
    if (rnd() % 4) splat(c, 8, 0xAEAEAEAEu);
    return (n & 15u) == 0 && n != 0;   /* the lifted loop ends */
}

static void timing(void)
{
    spu_context *a = new_ctx(), *w = new_ctx();
    static const uint32_t sizes[] = { 256, 1024, 4096, 16384, 65536 };
    int (*nat[2])(spu_context*) = { g6_9f48_9fb8, g6_9f48_9fb8_fill };
    for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
        for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) a->gpr[r]._u32[i] = rnd();
        splat(a, 2, sizes[s]); splat(a, 5, 0x10000u); splat(a, 8, 0xAEAEAEAEu);
        double best[4] = { 1e30, 1e30, 1e30, 1e30 };
        for (int rep = 0; rep < 9; rep++)
            for (int k = 0; k < 4; k++) {
                const int reps = 2000;
                const double t0 = now_ns();
                for (int i = 0; i < reps; i++) {
                    memcpy(w->gpr, a->gpr, sizeof a->gpr);
                    if (k == 3) continue;
                    if (k) nat[k - 1](w);
                    ref_00009FB8(w);
                }
                const double ns = (now_ns() - t0) / reps;
                if (ns < best[k]) best[k] = ns;
            }
        printf("%6u bytes: lifted %8.1f ns, g6_9f48_9fb8 %8.1f ns, g6_9f48_9fb8_fill %8.1f ns (%.1fx the old native)\n",
               sizes[s], best[0] - best[3], best[1] - best[3], best[2] - best[3], (best[1] - best[3]) / (best[2] - best[3]));
    }
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("SEED")) s_rng += (uint64_t)atoll(getenv("SEED")) * 0xD1B54A32D192ED03ull;
    if (!s_rng) s_rng = 1;
    s_pool = (uint8_t*)malloc(SPU_LS_SIZE + 16384);
    for (uint32_t i = 0; i < SPU_LS_SIZE + 16384; i += 4) { const uint32_t v = rnd(); memcpy(s_pool + i, &v, 4); }
    if (getenv("TIME")) { timing(); return 0; }
    spu_context *a = new_ctx(), *b = new_ctx();
    long moved = 0, declined = 0, wrong = 0, bytes = 0;
    for (long t = 0; t < trials; t++) {
        const int ends = setup(a);
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        const uint32_t r2 = a->gpr[2]._u32[0];
        const int r = g6_9f48_9fb8_fill(b);
        if (!ends) {   /* the native must decline and change nothing */
            if (r || memcmp(a->gpr, b->gpr, sizeof a->gpr) || memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
                printf("trial %ld: r2 %08X: the native moved\n", t, r2);
                if (++wrong > 5) break;
            }
            declined++;
            continue;
        }
        ref_00009FB8(a);
        ref_00009FB8(b);
        if (r) { moved++; bytes += r2 - 16u; } else declined++;
        int reg = -1;
        for (int k = 0; k < 128 && reg < 0; k++) if (memcmp(&a->gpr[k], &b->gpr[k], 16)) reg = k;
        if (reg >= 0 || memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
            printf("trial %ld (r2 %08X r5 %08X): ", t, r2, a->gpr[5]._u32[0]);
            if (reg >= 0) printf("r%d differs\n", reg);
            else for (uint32_t x = 0; x < SPU_LS_SIZE; x++) if (a->ls[x] != b->ls[x]) { printf("LS 0x%05X\n", x); break; }
            if (++wrong > 5) break;
        }
    }
    printf("0x9FB8 fill: %ld trials, the native moved in %ld (%ld bytes), declined in %ld, %ld wrong\n", moved + declined,
           moved, bytes, declined, wrong);
    return wrong != 0;
}
