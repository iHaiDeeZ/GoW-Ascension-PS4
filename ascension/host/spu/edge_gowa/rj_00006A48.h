/* jobmod_636f5313aac6_e10CF8 (RenderJobs), function 0x6A48: its two hot loops, every pass but the last. The hooks
 * (tools/edge_hooks.py, kind "antes" with the loop's own label as `destino`) run these on the way into the loop;
 * then the lifted loop runs the last pass and leaves every register as it always does. Exact and integer only.
 *   0x6D90: for each 4-byte entry at r8 (two big-endian halfwords i, v), the word at r81 + 4i becomes r11 + v, in the
 *           lifted pass order (each pass reads its entry, then stores). r8 += 4, r9 += 1 a pass; the loop ends when
 *           r9 reaches r12.
 *   0x6CF0: the quadword r7 stored at r81 + r3, r3 += 16 a pass; the loop ends when r3 reaches r4.
 * The idea is snuri00's (GoWA-pc, MIT: tests/renjob/rj_kernels.py, kernels 0x06d90 and 0x06cf0); this is written
 * from our lift: the masks with r10 and the rotations' byte picks are the lifted instructions', for any r8.
 * tests/test_rj_6a48.c checks both against the lifted loops. */
#ifndef GOWA_RJ_00006A48_H
#define GOWA_RJ_00006A48_H
#include <stdint.h>

/* 0x6D90's pass: r18 = r8 + 14; r23 = LS[r8]; r15 = r8 + 16; r22 = LS[r8 + 2]; r5 = rotqby(r23, r18);
 * r7 = rotqby(r22, r15); r3 = r10 & r5; r85 = r3 << 2; r16 = r10 & r7; r21 = r11 + r16; the word at r85 + r81 = r21
 * (cwx, shufb, stqd). rotqby takes the count's low four bits: r5's word is the quadword's bytes o-2, o-1, o, o+1 and
 * r7's bytes o..o+3 of LS[r8 + 2]'s quadword (o = r8 & 15, wrapping inside each quadword). */
static int rj_6a48_6d90(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t n = g[12]._u32[0] - g[9]._u32[0];   /* passes to go, the last one included */
    if (n < 2u || n > 0x10000u)
        return 0;
    uint8_t* ls = ctx->ls;
    const uint32_t r10 = g[10]._u32[0], r11 = g[11]._u32[0], r81 = g[81]._u32[0];
    uint32_t r8 = g[8]._u32[0];
    for (uint32_t k = 0; k + 1u < n; k++, r8 += 4u) {
        const uint8_t* q0 = ls + (r8 & SPU_LS_MASK & ~15u);
        const uint8_t* q1 = ls + ((r8 + 2u) & SPU_LS_MASK & ~15u);
        const uint32_t o = r8 & 15u;
        const uint32_t w5 = (uint32_t)q0[(o + 14u) & 15u] << 24 | (uint32_t)q0[(o + 15u) & 15u] << 16 |
                            (uint32_t)q0[o] << 8 | q0[(o + 1u) & 15u];
        const uint32_t w7 = (uint32_t)q1[o] << 24 | (uint32_t)q1[(o + 1u) & 15u] << 16 |
                            (uint32_t)q1[(o + 2u) & 15u] << 8 | q1[(o + 3u) & 15u];
        const uint32_t r85 = (r10 & w5) << 2, r21 = r11 + (r10 & w7);
        uint8_t* w = ls + ((r85 + r81) & SPU_LS_MASK & ~3u);
        w[0] = (uint8_t)(r21 >> 24); w[1] = (uint8_t)(r21 >> 16); w[2] = (uint8_t)(r21 >> 8); w[3] = (uint8_t)r21;
    }
    const uint32_t done = n - 1u;
    for (int i = 0; i < 4; i++) {
        g[8]._u32[i] += 4u * done;
        g[9]._u32[i] += done;
    }
    return 1;
}

/* 0x6CF0's pass: LS[r3 + r81] = r7; r3 += 16; r46 = r3 == r4. Declines unless r4 - r3 is a whole number of passes
 * (the loop would run on, around the 32-bit wrap). */
static int rj_6a48_6cf0(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t d = g[4]._u32[0] - g[3]._u32[0];
    if ((d & 15u) || d < 32u || d > 0x40000u)
        return 0;
    const uint32_t n = d >> 4, r3 = g[3]._u32[0], r81 = g[81]._u32[0];
    const u128 v = g[7];
    for (uint32_t k = 0; k + 1u < n; k++)
        spu_xls_write(ctx, ctx->ls, r3 + 16u * k + r81, v);
    for (int i = 0; i < 4; i++)
        g[3]._u32[i] += 16u * (n - 1u);
    return 1;
}
#endif
