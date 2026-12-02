/* The joints job's 0x7520 loop native (../g6_r2_1bdd67b54c3b.h: g6_73e0_7520, 0x73E0's inner skinning loop with its
 * calls of 0xA588 inlined) against the lifted loop (ref_g6r2.inc, copied out of the lift by gen_ref_g6r2.py), from an
 * arrival at loc_00007520 to the loop's exit: the lifted loop alone (every call of 0xA588 the lifted function) and the
 * same with the hook before the label (the native, then the lifted loop from its head); every register, the whole
 * local store and the call bracket's context fields (pc, host_depth, drain_ret_pc, image_id, the pending transfer) must
 * come out the same, bit for bit.
 * States: the module's controls at 0xC1B0..0xC1E0 mostly (else the native must decline), 0xC2A0..0xC3B0 as the module
 * has them or anything; joint indices at r82 (mostly small, any alignment, now and then anything); keys at r92 + 112 *
 * index as test_g6_fn.c makes them (unit quaternions random, near, equal, opposite, the identity, zero; t at r93 in
 * [0, 1] or anything; the inversion flag at 0x60 both ways; now and then exponent 255 or values near the top); the 4x4
 * blocks at r89 + 64 * index and the weights at r81 (any alignment) ordinary floats or anything; r83 from 0 to 3 (4 or
 * more would run the lifted loop for 2^32 passes); the stack high in the local store, now and then anywhere (over the
 * keys, the blocks, the controls: the native must stop or decline); the call bracket's conditions now and then off.
 *   test_g6_7520 [trials]      (default 20000)
 *   TIME=1 test_g6_7520        ns a pass on ordinary states: the lifted loop with the native g6_a588 (the game's v00.34)
 *                              against g6_73e0_7520 (3 passes) + that lifted last pass */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <immintrin.h>
#include <setjmp.h>
#include "spu_context.h"
#include "spu_helpers.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_drain_split = 1;
uint32_t g_spu_depth_max = 64;
void spu_drain_call(spu_context* ctx, uint32_t r) { ctx->drain_ret_pc = r ^ 0x5A5A5u; }
void spu_indirect_branch(spu_context* ctx) { (void)ctx; }
static void ref_g6_tramp(spu_context* ctx) { (void)ctx; }

static uint32_t g_g6r_cap = 0x10000u;
#define G6R_7520_CAP g_g6r_cap
#include "../g6_1bdd67b54c3b.h"
#include "../g6_r2_1bdd67b54c3b.h"

static long s_hook_calls, s_hook_moved, s_hook_passes;
static int g6r_hook(spu_context* ctx)
{
    const uint32_t c = ctx->gpr[83]._u32[0];
    s_hook_calls++;
    const int r = g6_73e0_7520(ctx);
    if (r) { s_hook_moved++; s_hook_passes += ctx->gpr[83]._u32[0] - c; }
    return r;
}
static int s_a588_native;   /* G6R_A588: 0 the lifted 0xA588, 1 the hook with g6_a588 (the game's v00.34) */
static void ref_fn_0000A588(spu_context* ctx);
static void a588_call(spu_context* ctx);
#define G6R_HOOK(ctx) g6r_hook(ctx)
#define G6R_A588(ctx) a588_call(ctx)
#include "ref_g6r2.inc"
static jmp_buf s_runaway;   /* a lifted loop that does not end (r83 past 4 by a broken native): out of the trial */
static long s_calls_run;
static int s_ord;   /* ordinary states only (TIME) */
static void a588_call(spu_context* ctx)
{
    if (++s_calls_run > 64 && !s_ord) longjmp(s_runaway, 1);
    if (s_a588_native && g6_a588(ctx)) { SPU_RET(ctx); }
    ref_fn_0000A588(ctx);
}

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
static int s_ord;   /* ordinary states only (TIME) */

static uint32_t word(int hot)
{
    const uint32_t k = rnd() % 1000;
    if (hot && k < 3) return 0x7F800000u | (rnd() & 0x807FFFFFu);
    if (k < 30) return rnd() & 0x807FFFFFu;
    if (k < 60) return (rnd() & 0x80000000u) | 0x7E000000u | (rnd() & 0xFFFFFFu);
    if (k < 200) { uint32_t v = rnd(); if (((v >> 23) & 0xFFu) == 0xFFu) v ^= 0x00800000u; return v; }
    return fb((float)((int)(rnd() % 20001) - 10000) / (float)(1 + rnd() % 1000));
}
static void ls_put(spu_context* c, uint32_t a, const uint32_t v[4])
{
    for (int i = 0; i < 4; i++) {
        const uint32_t x = v[i], o = ((a & (SPU_LS_MASK & ~0xFu)) + 4u * (uint32_t)i) & SPU_LS_MASK;
        c->ls[o] = (uint8_t)(x >> 24); c->ls[o + 1] = (uint8_t)(x >> 16); c->ls[o + 2] = (uint8_t)(x >> 8); c->ls[o + 3] = (uint8_t)x;
    }
}
static void ls_rand(spu_context* c, uint32_t a, int hot) { uint32_t v[4]; for (int i = 0; i < 4; i++) v[i] = word(hot); ls_put(c, a, v); }
static void ls_words(spu_context* c, uint32_t a, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    const uint32_t v[4] = { w0, w1, w2, w3 };
    ls_put(c, a, v);
}
static void ls_u16(spu_context* c, uint32_t a, uint32_t v) { a &= SPU_LS_MASK; c->ls[a] = (uint8_t)(v >> 8); c->ls[(a + 1) & SPU_LS_MASK] = (uint8_t)v; }
static void ls_u32(spu_context* c, uint32_t a, uint32_t v)
{
    for (int i = 0; i < 4; i++) c->ls[(a + (uint32_t)i) & SPU_LS_MASK] = (uint8_t)(v >> (24 - 8 * i));
}

static void quat(uint32_t v[4], const uint32_t ref[4], int hot)
{
    const uint32_t k = rnd() % (s_ord ? 84 : 100);
    float q[4], r[4];
    for (int i = 0; i < 4; i++) memcpy(&r[i], &ref[i], 4);
    if (k < 30) {
        float n = 0;
        for (int i = 0; i < 4; i++) { q[i] = frnd() * 2 - 1; n += q[i] * q[i]; }
        n = sqrtf(n > 1e-6f ? n : 1);
        for (int i = 0; i < 4; i++) q[i] /= n;
    } else if (k < 55) {
        float n = 0;
        for (int i = 0; i < 4; i++) { q[i] = r[i] + (frnd() - 0.5f) * (k < 45 ? 0.01f : 1e-5f); n += q[i] * q[i]; }
        n = sqrtf(n > 1e-6f ? n : 1);
        for (int i = 0; i < 4; i++) q[i] /= n;
    } else if (k < 70) {
        memcpy(q, r, sizeof q);
    } else if (k < 78) {
        q[0] = q[1] = q[2] = 0; q[3] = (rnd() & 1) ? 1.0f : -1.0f;
    } else if (k < 84) {
        for (int i = 0; i < 4; i++) q[i] = -r[i];
    } else if (k < 88) {
        q[0] = q[1] = q[2] = q[3] = 0;
        if (rnd() & 1) q[rnd() % 4] = (rnd() & 1) ? 1.0f : -1.0f;
    } else {
        for (int i = 0; i < 4; i++) v[i] = word(hot);
        return;
    }
    for (int i = 0; i < 4; i++) v[i] = fb(q[i]);
    if (hot && rnd() % 50 == 0) v[rnd() % 4] = 0x7F800000u | (rnd() & 0x807FFFFFu);
}

static void plant_consts(spu_context* c, int ok)
{
    if (ok) {
        ls_words(c, 0xC1B0, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213);
        ls_words(c, 0xC1C0, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617);
        ls_words(c, 0xC1D0, 0x0C0D0E0F, 0x10111213, 0x14151617, 0x18191A1B);
        ls_words(c, 0xC1E0, 0x00010203, 0x10111213, 0x04050607, 0x14151617);
    } else {
        ls_rand(c, 0xC1B0 + 16u * (rnd() % 4), 0);
    }
    if (s_ord || rnd() % 4) {
        ls_words(c, 0xC3A0, 0x04050607, 0x08090A0B, 0x00010203, 0x00010203);
        ls_words(c, 0xC3B0, 0x08090A0B, 0x00010203, 0x04050607, 0x00010203);
    } else {
        ls_rand(c, 0xC3A0, 0); ls_rand(c, 0xC3B0, 0);
    }
    const uint32_t k = s_ord ? 0 : rnd() % 4;
    if (k == 0) ls_words(c, 0xC2A0, 0x08090A0B, 0x18191A1B, 0x0C0D0E0F, 0x1C1D1E1F);
    else if (k == 1) ls_words(c, 0xC2A0, 0x00010203, 0x04050607, 0x10111213, 0x14151617);
    else if (k == 2) ls_words(c, 0xC2A0, rnd() & 0x1F1F1F1Fu, rnd() & 0x1F1F1F1Fu, rnd() & 0x1F1F1F1Fu, rnd() & 0x1F1F1F1Fu);
    else ls_rand(c, 0xC2A0, 0);
    ls_words(c, 0xC2B0, fb(frnd()), fb(frnd()), fb(frnd()), s_ord ? 0 : word(0));
}

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)calloc(1, sizeof(spu_context));
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    c->ls = c->ls_store;
    return c;
}
static void splat(spu_context* c, int r, uint32_t v) { for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = v; }
static uint32_t lsaddr(void) { return 16u * (rnd() % (SPU_LS_SIZE / 16)); }

static void setup(spu_context* c)
{
    const int hot = !s_ord && rnd() % 4 == 0, nice = s_ord || rnd() % 4 != 0;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 16) ls_rand(c, a, 0);
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = word(0);
    plant_consts(c, nice || rnd() % 8 != 0);
    uint32_t sp = 0x3F000u - 16u * (rnd() % 64);
    if (!nice && rnd() % 16 == 0) sp = lsaddr();
    if (!nice && rnd() % 64 == 0) sp = 0xC1B0u + 0x50u + 16u * (rnd() % 12);
    if (!nice && rnd() % 32 == 0) sp |= rnd() & 0xF;
    for (int i = 0; i < 4; i++) c->gpr[1]._u32[i] = (i == 0 || rnd() % 2) ? sp : rnd();
    const uint32_t r83 = rnd() % 4;
    splat(c, 83, r83);
    if (rnd() % 8 == 0) for (int i = 1; i < 4; i++) c->gpr[83]._u32[i] = rnd();
    /* the joints: indices at r82 (two bytes each), keys at r92 + 112 * index, blocks at r89 + 64 * index, weights at r81 */
    uint32_t r82 = 0x30000u + 2u * (rnd() % 0x800);
    uint32_t r92 = 0x20000u + 16u * (rnd() % 0x200);
    uint32_t r89 = 0x34000u + 16u * (rnd() % 0x200);
    uint32_t r81 = 0x38000u + 4u * (rnd() % 0x400) + (nice ? 0 : rnd() % 4);
    if (!nice && rnd() % 16 == 0) r82 = rnd();
    if (!nice && rnd() % 16 == 0) r92 = rnd();
    if (!nice && rnd() % 16 == 0) r89 = rnd();
    if (!nice && rnd() % 32 == 0) r92 = sp - 112u * (rnd() % 4) - 16u * (rnd() % 8);   /* keys over the stack */
    if (!nice && rnd() % 32 == 0) r89 = sp - 64u * (rnd() % 4);
    if (!nice && rnd() % 32 == 0) r81 = sp + 0x20u + 4u * (rnd() % 16);
    splat(c, 82, r82);
    splat(c, 92, r92);
    splat(c, 89, r89);
    splat(c, 81, r81);
    if (rnd() % 8 == 0) for (int i = 1; i < 4; i++) { c->gpr[82]._u32[i] = rnd(); c->gpr[81]._u32[i] = rnd(); }
    uint32_t tv[4];
    { const uint32_t k = rnd() % (s_ord ? 7 : 10); const float t = k < 2 ? 0.0f : k < 4 ? 1.0f : frnd();
      for (int i = 0; i < 4; i++) tv[i] = k < 7 ? fb(t) : k < 9 ? fb(frnd()) : word(hot); }
    for (int i = 0; i < 4; i++) c->gpr[93]._u32[i] = tv[i];
    const uint32_t id[4] = { 0, 0, 0, 0x3F800000u };
    for (uint32_t p = 0; p < 4; p++) {
        uint32_t idx = rnd() % 32;
        if (!nice && rnd() % 32 == 0) idx = rnd() & 0xFFFF;
        if (rnd() % 8 == 0 && p) idx = rnd() % 4;   /* the same joint again */
        ls_u16(c, r82 + 2u * p, idx);
        const uint32_t rec = r92 + 112u * idx;
        uint32_t q0[4], q1[4];
        quat(q0, id, hot);
        quat(q1, q0, hot);
        ls_put(c, rec, q0);
        ls_put(c, rec + 0x10, q1);
        for (int k = 2; k < 6; k++) {
            if (nice) ls_words(c, rec + 0x10u * (uint32_t)k, fb(frnd() * 4 - 2), fb(frnd() * 4 - 2), fb(frnd() * 4 - 2), fb(frnd()));
            else ls_rand(c, rec + 0x10u * (uint32_t)k, hot);
        }
        ls_words(c, rec + 0x60, rnd() % 2 ? 0 : (rnd() % 2 ? 1 : rnd()), rnd(), rnd(), rnd());
        const uint32_t blk = r89 + 64u * idx;
        for (int k = 0; k < 4; k++) {
            if (nice) ls_words(c, blk + 16u * (uint32_t)k, fb(frnd() * 2 - 1), fb(frnd() * 2 - 1), fb(frnd() * 2 - 1), fb(k == 3 ? 1.0f : 0.0f));
            else ls_rand(c, blk + 16u * (uint32_t)k, hot);
        }
        ls_u32(c, r81 + 4u * p, nice ? fb(frnd()) : word(hot));
    }
    for (int r = 84; r <= 87; r++)
        for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = nice ? (rnd() % 4 ? 0 : fb(frnd() * 2 - 1)) : word(hot);
    /* the call bracket */
    c->pc = 0x7520; c->host_depth = 1u + rnd() % 3; c->drain_ret_pc = rnd(); c->image_id = (int)(rnd() % 8);
    c->module_img_a00 = rnd() % 4 ? 0 : (int)(rnd() % 8);
    c->irq_frame = NULL; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
    g_spu_drain_split = 1; g_spu_depth_max = 64; g_spu_trampoline_fn = 0;
    if (!s_ord) {
        const uint32_t k = rnd() % 64;
        if (k == 0) g_spu_drain_split = 0;
        else if (k == 1) g_spu_depth_max = c->host_depth + 1u;
        else if (k == 2) c->irq_frame = (void*)c;
        else if (k == 3) { c->int_enable = 1; c->event_status = 1; c->event_mask = 1; }
    }
}

typedef struct ctxf { uint32_t pc, host_depth, drain_ret_pc; int image_id; void (*tramp)(spu_context*); } ctxf;
static ctxf grab(spu_context* c) { ctxf f; f.pc = (uint32_t)c->pc; f.host_depth = c->host_depth; f.drain_ret_pc = c->drain_ret_pc; f.image_id = c->image_id; f.tramp = g_spu_trampoline_fn; return f; }

static void timing(void)
{
    spu_context *a = new_ctx(), *w = new_ctx();
    s_ord = 1;
    for (int tr = 0; tr < 1000; tr++) {   /* an ordinary state where the native does 3 passes */
        setup(a);
        splat(a, 83, 0);
        memcpy(w->gpr, a->gpr, sizeof a->gpr); memcpy(w->ls, a->ls, SPU_LS_SIZE);
        const long p0 = s_hook_passes;
        s_a588_native = 1;
        ref_7520_hooked(w);
        if (s_hook_passes - p0 == 3) break;
    }
    s_a588_native = 1;
    double best[3] = { 1e30, 1e30, 1e30 };
    const uint32_t hp = a->host_depth;
    for (int rep = 0; rep < 9; rep++)
        for (int k = 0; k < 3; k++) {
            const int reps = 3000;
            memcpy(w->ls, a->ls, SPU_LS_SIZE);
            const double t0 = now_ns();
            for (int i = 0; i < reps; i++) {
                memcpy(w->gpr, a->gpr, sizeof a->gpr);
                w->host_depth = hp;
                if (k == 2) continue;
                if (k) ref_7520_hooked(w); else ref_7520(w);
            }
            const double ns = (now_ns() - t0) / reps;
            if (ns < best[k]) best[k] = ns;
        }
    const double l = (best[0] - best[2]) / 4, v = (best[1] - best[2]) / 4;
    printf("0x7520: lifted loop with g6_a588 %.1f ns a pass, with g6_73e0_7520 %.1f ns a pass (%.2fx; 4 passes, the last "
           "lifted)\n", l, v, l / v);
    double nat = 1e30;
    for (int rep = 0; rep < 9; rep++) {
        const int reps = 3000;
        const double t0 = now_ns();
        for (int i = 0; i < reps; i++) {
            memcpy(w->gpr, a->gpr, sizeof a->gpr);
            g6_73e0_7520(w);
        }
        const double ns = (now_ns() - t0) / reps - best[2];
        if (ns < nat) nat = ns;
    }
    printf("        the native alone: %.1f ns for its 3 passes (%.1f a pass)\n", nat, nat / 3);
}

static spu_context* s_dump;
int main(int argc, char** argv)
{
    s_dump = new_ctx();
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("SEED")) s_rng += (uint64_t)atoll(getenv("SEED")) * 0xD1B54A32D192ED03ull;
    if (!s_rng) s_rng = 1;
    if (getenv("TIME")) { timing(); return 0; }
    spu_context *a = new_ctx(), *b = new_ctx();
    long wrong = 0;
    for (long t = 0; t < trials; t++) {
        setup(a);
        memcpy(b, a, sizeof *a);
        b->ls = b->ls_store;
        memcpy(s_dump, a, sizeof *a); s_dump->ls = s_dump->ls_store;
        const int split = g_spu_drain_split; const uint32_t dmax = g_spu_depth_max;
        if (a->int_enable) {
            /* a pending interrupt: the lifted 0xA7A0 path would leave for the dispatcher (the harness has none); the
             * native must decline and change nothing */
            if (g6_73e0_7520(b) || memcmp(a->gpr, b->gpr, sizeof a->gpr) || memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
                printf("trial %ld: the native moved with an interrupt pending\n", t);
                if (++wrong > 5) break;
            }
            continue;
        }
        s_a588_native = 0;
        g_spu_trampoline_fn = 0;
        s_calls_run = 0;
        if (setjmp(s_runaway)) { printf("trial %ld: the lifted loop alone did not end (r83 %08X)\n", t, a->gpr[83]._u32[0]); return 1; }
        ref_7520(a);
        const ctxf fa = grab(a);
        g_spu_drain_split = split; g_spu_depth_max = dmax; g_spu_trampoline_fn = 0;
        s_calls_run = 0;
        if (setjmp(s_runaway)) { printf("trial %ld: the hooked loop did not end (r83 %08X)\n", t, b->gpr[83]._u32[0]); if (++wrong > 5) break; continue; }
        ref_7520_hooked(b);
        const ctxf fb2 = grab(b);
        int reg = -1;
        for (int k = 0; k < 128 && reg < 0; k++) if (memcmp(&a->gpr[k], &b->gpr[k], 16)) reg = k;
        const int ls = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0, cf = memcmp(&fa, &fb2, sizeof fa) != 0;
        if (reg >= 0 || ls || cf) {
            if (getenv("DUMP")) {   /* the state, then the native's passes one at a time against the lifted ones */
                printf("state: r83 %08X r82 %08X r81 %08X r92 %08X r89 %08X r1 %08X r93 %08X %08X\n", s_dump->gpr[83]._u32[0],
                       s_dump->gpr[82]._u32[0], s_dump->gpr[81]._u32[0], s_dump->gpr[92]._u32[0], s_dump->gpr[89]._u32[0],
                       s_dump->gpr[1]._u32[0], s_dump->gpr[93]._u32[0], s_dump->gpr[93]._u32[1]);
                for (int r = 84; r <= 87; r++)
                    printf("  r%d %08X %08X %08X %08X\n", r, s_dump->gpr[r]._u32[0], s_dump->gpr[r]._u32[1],
                           s_dump->gpr[r]._u32[2], s_dump->gpr[r]._u32[3]);
                for (uint32_t cap = 1; cap <= 3; cap++) {
                    spu_context* d = new_ctx();
                    memcpy(d, s_dump, sizeof *d); d->ls = d->ls_store;
                    g_g6r_cap = cap;
                    const int r = g6_73e0_7520(d);
                    printf("  native cap %u: returned %d, r83 %08X r84 %08X %08X %08X %08X\n", cap, r, d->gpr[83]._u32[0],
                           d->gpr[84]._u32[0], d->gpr[84]._u32[1], d->gpr[84]._u32[2], d->gpr[84]._u32[3]);
                    memcpy(d, s_dump, sizeof *d); d->ls = d->ls_store;
                    for (int i = 0; i < 4; i++) d->gpr[83]._u32[i] = 4u - cap;   /* the lifted loop: cap passes */
                    s_a588_native = 0; s_calls_run = 0;
                    if (!setjmp(s_runaway)) {
                        ref_7520(d);
                        printf("  lifted %u passes:          r84 %08X %08X %08X %08X\n", cap, d->gpr[84]._u32[0],
                               d->gpr[84]._u32[1], d->gpr[84]._u32[2], d->gpr[84]._u32[3]);
                    }
                    free(d);
                }
                g_g6r_cap = 0x10000u;
            }
            printf("trial %ld: ", t);
            if (reg >= 0)
                printf("r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X\n", reg, a->gpr[reg]._u32[0],
                       a->gpr[reg]._u32[1], a->gpr[reg]._u32[2], a->gpr[reg]._u32[3], b->gpr[reg]._u32[0],
                       b->gpr[reg]._u32[1], b->gpr[reg]._u32[2], b->gpr[reg]._u32[3]);
            else if (ls) {
                for (uint32_t x = 0; x < SPU_LS_SIZE; x++)
                    if (a->ls[x] != b->ls[x]) { printf("LS 0x%05X lifted %02X native %02X\n", x, a->ls[x], b->ls[x]); break; }
            } else
                printf("context fields differ (pc %X/%X depth %u/%u drain %X/%X img %d/%d)\n", fa.pc, fb2.pc, fa.host_depth,
                       fb2.host_depth, fa.drain_ret_pc, fb2.drain_ret_pc, fa.image_id, fb2.image_id);
            if (++wrong > 5) break;
        }
    }
    printf("0x7520: %ld trials, the hook ran %ld times, the native moved %ld times (%ld passes), %ld wrong\n", trials,
           s_hook_calls, s_hook_moved, s_hook_passes, wrong);
    return wrong != 0;
}
