/*
 * General6's noise: 0x4930 of the job module jobmod_0be5cb89a80c_e41E8 (a67e549fa0ab in other ports' naming).
 * Four arguments r3-r6, a pixel a lane, the result in r3; its body is 0x4AB0, which it falls into. The module's
 * pixel jobs (entry 0x81E8: 128 x 16 RGBA F16 tiles, 16 jobs a frame) call it ~2,100 times a job.
 *
 * The PS4 profile of v00.11 (2026-11-26, the opening cinematic at 4.5 fps): jobmod_0be5cb89a80c 4AB0 54% of the
 * SPU workers' samples, 63B4 (the pixel loop) 9%, 4930 2%: the four workers were full and ~2 cores' worth of SPU
 * work waited for one.
 *
 * In the levels the job's record has the noise's scale (words 28-30) at zero, so every call has all four
 * arguments zero and returns 0. GOWA_G6_NOISE:
 *  - 1, the default: all four zero returns 0 at the routine's entry. It has a frame of its own and restores r80
 *    and up, so only r3 changes, and its frame stays unwritten (dead stack);
 *  - 2, the check: the routine runs, and what it returns for zero arguments is compared with 0;
 *  - 0: off.
 * Any other arguments run the routine, as in the main menu, whose scale is not zero. A line "[g6-noise]" every
 * 2^25 calls gives the counts.
 *
 * The pixel loop around it, 0x63B4 (v00.13): a pass makes 4 pixels, 16 passes a cell of 64, 2 cells a row, rows
 * 1-15 of the job's tile. A pass adds four noise calls to each pixel's running sum, in the array at r125, and makes
 * the pixels at r100: three channels the cell's, in r127, and the fourth from the sum. The noise's arguments are the
 * pass's position times the 16 constants in r109-r124. With those zero and the cell's sums zero, the sums stay zero
 * and all of a cell's pixels are the same: the job makes 2,048 pixels of which 32 differ. So the loop is left at its
 * last pass, and at its exit, 0x6A90, that pass's 32 bytes go to the passes left out. The position, in r82, r83,
 * r85 and r88, stays where it was for that pass: it only meets the zeros, and the loop's next entry reloads it.
 * GOWA_G6_CELL: 1, the default; 2, the check (every pass runs, and at the exit the cell is compared with its last
 * pass and its sums with zero; the "[g6-cell]" line counts the wrong ones); 0: off. 0x63B4 and 0x6A90 are their
 * own functions in this lift (tools/jobmods_extra_funcs.json: with --merge-chunks the loop was also copied into
 * 0x4AB0's function, where an entry hook would not see it).
 *
 * Adapted from rigaz29/Ascension-R native/spu_g6_noise.c (MIT License, Copyright (c) 2026 Ryan Bagas), whose
 * notes measured both (docs/notes/2026-11-05-general6-noise-review.md: the noise -43..-50% of General6's worker
 * time, the cells another -5.4 ms a flip; 0 differences in replay, 1.57 M cells checked in the fight, 0 wrong).
 * Hooked in by tools/spu_native_hooks.py (tools/spu_native_hooks.json).
 */
#include "spu_context.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void jobmod_0be5cb89a80c_e41E8_spu_func_00004930(spu_context* ctx);

/* per SPU thread: the check's guard and the calls not yet added to the totals (v00.52: one shared counter for every
 * call, 7 SPU threads adding to it, cost ~1% of all the PS5 process's CPU at a save where the noise runs: the lock add
 * waiting on the line; now each thread adds its count every G6_BATCH calls) */
#define G6_BATCH 4096u
typedef struct g6_tls { int guard; uint32_t n_zero, n_other; } g6_tls;
static SPU_THREAD_LOCAL g6_tls t_g6;
static volatile long long s_g6_zero, s_g6_other, s_g6_bad;

static int g6_mode(void)
{
    static volatile int m = -1;
    int v = m;
    if (v >= 0) return v;
    const char* e = getenv("GOWA_G6_NOISE");
    v = e ? atoi(e) : 1;
    m = v;
    if (v) fprintf(stderr, "[g6-noise] General6's noise: zero arguments return 0 at the entry (GOWA_G6_NOISE=%d)\n", v);
    return v;
}

static void g6_count(volatile long long* c, uint32_t* local)
{
    if (++*local < G6_BATCH) return;
    *local = 0;
    const long long n = __atomic_add_fetch(c, (long long)G6_BATCH, __ATOMIC_RELAXED);
    if (!(n & ((1LL << 25) - 1)))   /* G6_BATCH divides 2^25: every 2^25 calls of a kind, as before */
        fprintf(stderr, "[g6-noise] %lld calls with zero arguments, %lld with others; %lld of the zero ones not 0\n",
                s_g6_zero, s_g6_other, s_g6_bad);
}

/* 1: the call is done (r3 = 0); 0: run the routine. */
int gowa_g6_noise_4930(spu_context* ctx)
{
    g6_tls* const tl = &t_g6;
    if (tl->guard) return 0;
    const int mode = g6_mode();
    if (!mode) return 0;
    uint64_t q[8];
    memcpy(&q[0], &ctx->gpr[3], 16);
    memcpy(&q[2], &ctx->gpr[4], 16);
    memcpy(&q[4], &ctx->gpr[5], 16);
    memcpy(&q[6], &ctx->gpr[6], 16);
    if (q[0] | q[1] | q[2] | q[3] | q[4] | q[5] | q[6] | q[7]) {
        g6_count(&s_g6_other, &tl->n_other);
        return 0;
    }
    g6_count(&s_g6_zero, &tl->n_zero);
    if (mode == 1) {
        memset(&ctx->gpr[3], 0, sizeof ctx->gpr[3]);
        return 1;
    }
    /* the check: the routine itself, as its call sites call it */
    const uint32_t link = ctx->gpr[0]._u32[0];
    const int32_t si = (int32_t)ctx->image_id;
    tl->guard = 1;
    ctx->host_depth++;
    jobmod_0be5cb89a80c_e41E8_spu_func_00004930(ctx);
    spu_drain_call(ctx, link);
    ctx->host_depth--;
    spu_img_restore(ctx, si);
    t_g6.guard = 0;
    uint64_t r[2];
    memcpy(r, &ctx->gpr[3], 16);
    if (r[0] | r[1]) __atomic_add_fetch(&s_g6_bad, 1, __ATOMIC_RELAXED);
    return 1;
}

/* ---- the cells: 0x63B4's entry and 0x6A90's ---- */

#define CELL_PASSES 64u
static SPU_THREAD_LOCAL uint32_t t_cell_left, t_cell_out, t_cell_sum;
static volatile long long s_cell_on, s_cell_off, s_cell_bad;

static int cell_mode(void)
{
    static volatile int m = -1;
    int v = m;
    if (v >= 0) return v;
    const char* e = getenv("GOWA_G6_CELL");
    v = e ? atoi(e) : 1;
    m = v;
    if (v) fprintf(stderr, "[g6-cell] General6's cells: a cell whose noise is zero is made from its last pass "
                           "(GOWA_G6_CELL=%d)\n", v);
    return v;
}

static void cell_count(volatile long long* c)
{
    if (!(__atomic_add_fetch(c, 1, __ATOMIC_RELAXED) & 0x3FFFF))
        fprintf(stderr, "[g6-cell] %lld cells made from their last pass, %lld not; %lld of them wrong\n",
                s_cell_on, s_cell_off, s_cell_bad);
}

static void cell_step(u128* r, uint32_t by)
{
    for (int i = 0; i < 4; i++) r->_u32[i] += by;
}

void gowa_g6_cell_63b4(spu_context* ctx)
{
    const int mode = cell_mode();
    if (!mode) return;
    const uint32_t r1 = ctx->gpr[1]._u32[0];
    const uint32_t n = spu_ls_read32(ctx, r1 + 0x870u), sum = ctx->gpr[125]._u32[0], out = ctx->gpr[100]._u32[0];
    /* the first pass of a cell only (the pass counter at r1 + 0x9B0 is 0), and pointers that stay in the store */
    if (spu_ls_read32(ctx, r1 + 0x9B0u) || n < 2u || n > CELL_PASSES || ((sum | out) & 15u) ||
        sum + n * 16u > SPU_LS_SIZE || out + n * 32u > SPU_LS_SIZE)
        return;
    uint64_t any = 0;
    for (int r = 109; r <= 124; r++) {
        uint64_t q[2];
        memcpy(q, &ctx->gpr[r], 16);
        any |= q[0] | q[1];
    }
    for (uint32_t i = 0; i < n * 16u; i += 8u) {
        uint64_t s;
        memcpy(&s, ctx->ls + sum + i, 8);
        any |= s;
    }
    if (any) {
        cell_count(&s_cell_off);
        return;
    }
    cell_count(&s_cell_on);
    t_cell_left = n - 1u;
    t_cell_out = out;
    t_cell_sum = sum;
    if (mode != 1) return;   /* the check: every pass runs */
    cell_step(&ctx->gpr[125], (n - 1u) * 16u);
    cell_step(&ctx->gpr[100], (n - 1u) * 32u);
    for (uint32_t i = 0; i < 16u; i += 4u) spu_ls_write32(ctx, r1 + 0x9B0u + i, n - 1u);
}

void gowa_g6_cell_6a90(spu_context* ctx)
{
    const uint32_t left = t_cell_left;
    if (!left) return;
    t_cell_left = 0;
    uint8_t* const o = ctx->ls + t_cell_out;
    const uint8_t* const last = o + left * 32u;
    if (cell_mode() == 1) {
        for (uint32_t i = 0; i < left; i++) memcpy(o + i * 32u, last, 32u);
        return;
    }
    int bad = 0;
    for (uint32_t i = 0; i < left; i++) bad |= memcmp(o + i * 32u, last, 32u);
    for (uint32_t i = 0; i < (left + 1u) * 16u; i += 8u) {
        uint64_t s;
        memcpy(&s, ctx->ls + t_cell_sum + i, 8);
        bad |= s != 0;
    }
    if (bad) cell_count(&s_cell_bad);
}
