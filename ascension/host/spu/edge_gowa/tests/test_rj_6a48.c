/* The RenderJobs natives (../rj_00006A48.h: 0x6A48's loops 0x6D90 and 0x6CF0) against the lifted loops (ref_6a48.inc,
 * copied out of the lift by gen_ref.py): the native does every pass but the last, the lifted loop then runs from
 * the loop's head (as the hook's goto does); every register and the whole local store must come out as the lifted
 * loop alone leaves them, bit for bit. Random states: entries pointing anywhere (overlapping the entries themselves),
 * any alignment of r8, any r10/r11, fills over the whole store. run_rj.sh builds and runs it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "../rj_00006A48.h"
#include "ref_6a48.inc"

static uint64_t s_rng = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)calloc(1, sizeof(spu_context));
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    c->ls = c->ls_store;
    return c;
}

static void setup(spu_context* c, int which)
{
    for (uint32_t a = 0; a < SPU_LS_SIZE; a++)
        c->ls[a] = (uint8_t)rnd();
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            c->gpr[r]._u32[i] = rnd();
    const uint32_t n = 1u + ((rnd() % 8 == 0) ? rnd() % 3000 : rnd() % 40);
    if (which == 0) {
        u128* g = c->gpr;
        if (rnd() % 4) for (int i = 0; i < 4; i++) g[10]._u32[i] = 0xFFFFu;   /* the game's mask */
        if (rnd() % 2) g[8]._u32[0] &= ~3u;                                     /* the game's 4-aligned entries */
        if (rnd() % 2) g[81]._u32[0] = 0x8000u + 16u * (rnd() % 0x1000u);
        if (rnd() % 3 == 0) g[8]._u32[0] = g[81]._u32[0] + 4u * (rnd() % 64u); /* entries inside the table */
        g[12]._u32[0] = g[9]._u32[0] + n;
    } else {
        u128* g = c->gpr;
        if (rnd() % 2) g[3]._u32[0] = 0; else g[3]._u32[0] = 16u * (rnd() % 0x4000u) + (rnd() % 4 == 0 ? rnd() % 16u : 0u);
        g[4]._u32[0] = g[3]._u32[0] + 16u * n;
        if (rnd() % 2) g[81]._u32[0] &= SPU_LS_MASK;
    }
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    spu_context *a = new_ctx(), *b = new_ctx();
    long wrong[2] = { 0, 0 }, done[2] = { 0, 0 }, declined[2] = { 0, 0 };
    for (long t = 0; t < trials; t++) {
        const int which = (int)(t & 1);
        setup(a, which);
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        if (which == 0) ref_00006D90(a); else ref_00006CF0(a);
        const int r = which == 0 ? rj_6a48_6d90(b) : rj_6a48_6cf0(b);
        if (r) done[which]++; else declined[which]++;
        if (which == 0) ref_00006D90(b); else ref_00006CF0(b);   /* the hook's goto: the loop from its head */
        int bad = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0;
        for (int k = 0; k < 128 && !bad; k++)
            bad = memcmp(&a->gpr[k], &b->gpr[k], 16) != 0;
        if (bad) {
            printf("%s trial %ld: differs (native %s)\n", which == 0 ? "6D90" : "6CF0", t, r ? "ran" : "declined");
            if (++wrong[which] > 6) return 1;
        }
    }
    printf("6D90: %ld trials, %ld native, %ld declined, %ld wrong\n", trials / 2, done[0], declined[0], wrong[0]);
    printf("6CF0: %ld trials, %ld native, %ld declined, %ld wrong\n", trials / 2, done[1], declined[1], wrong[1]);
    return (wrong[0] || wrong[1]) ? 1 : 0;
}
