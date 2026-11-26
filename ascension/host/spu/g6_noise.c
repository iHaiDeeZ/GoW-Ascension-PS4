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
 * Adapted from rigaz29/Ascension-R native/spu_g6_noise.c (MIT License, Copyright (c) 2026 Ryan Bagas), whose
 * notes measured the shortcut (docs/notes/2026-11-05-general6-noise-review.md: General6 -43..-50% of its worker
 * time, 0 differences in replay). Hooked in by tools/spu_native_hooks.py (tools/spu_native_hooks.json).
 */
#include "spu_context.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void jobmod_0be5cb89a80c_e41E8_spu_func_00004930(spu_context* ctx);

static __thread int t_g6_guard;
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

static void g6_count(volatile long long* c)
{
    const long long n = __atomic_add_fetch(c, 1, __ATOMIC_RELAXED);
    if (!(n & ((1LL << 25) - 1)))
        fprintf(stderr, "[g6-noise] %lld calls with zero arguments, %lld with others; %lld of the zero ones not 0\n",
                s_g6_zero, s_g6_other, s_g6_bad);
}

/* 1: the call is done (r3 = 0); 0: run the routine. */
int gowa_g6_noise_4930(spu_context* ctx)
{
    if (t_g6_guard) return 0;
    const int mode = g6_mode();
    if (!mode) return 0;
    uint64_t q[8];
    memcpy(&q[0], &ctx->gpr[3], 16);
    memcpy(&q[2], &ctx->gpr[4], 16);
    memcpy(&q[4], &ctx->gpr[5], 16);
    memcpy(&q[6], &ctx->gpr[6], 16);
    if (q[0] | q[1] | q[2] | q[3] | q[4] | q[5] | q[6] | q[7]) {
        g6_count(&s_g6_other);
        return 0;
    }
    g6_count(&s_g6_zero);
    if (mode == 1) {
        memset(&ctx->gpr[3], 0, sizeof ctx->gpr[3]);
        return 1;
    }
    /* the check: the routine itself, as its call sites call it */
    const uint32_t link = ctx->gpr[0]._u32[0];
    const int32_t si = (int32_t)ctx->image_id;
    t_g6_guard = 1;
    ctx->host_depth++;
    jobmod_0be5cb89a80c_e41E8_spu_func_00004930(ctx);
    spu_drain_call(ctx, link);
    ctx->host_depth--;
    spu_img_restore(ctx, si);
    t_g6_guard = 0;
    uint64_t r[2];
    memcpy(r, &ctx->gpr[3], 16);
    if (r[0] | r[1]) __atomic_add_fetch(&s_g6_bad, 1, __ATOMIC_RELAXED);
    return 1;
}
