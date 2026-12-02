/* The joints job's whole-function natives (../g6_1bdd67b54c3b.h: 0x53E0 the slerp, 0xA588 a joint's rotation with its
 * call of 0x53E0) against the lifted functions (ref_g6_fn.inc, copied out of the lift by gen_ref_g6.py), run the way
 * tools/edge_hooks.py's "entrada" hook runs them: `if (native(ctx)) { SPU_RET(ctx); }` and the lifted body after it.
 * Every register, the whole local store, ctx->pc, host_depth, drain_ret_pc, image_id and the pending transfer must come
 * out as the lifted function alone leaves them, bit for bit.
 * States: unit quaternions (random pairs, near pairs, equal pairs, the identity, opposite pairs), zero ones, random
 * words, t in [0, 1] or anything, now and then a word with exponent 255 or a value near the top of the range; the
 * module's shuffle controls at LS 0xC1B0..0xC1E0 mostly (else the natives must decline), the inversion flag at
 * 0x60(r4) both ways, stacks anywhere now and then (over the controls too); the call bracket's conditions (drain split,
 * depth limit, irq_frame, a pending interrupt, a pending transfer) now and then off (the native must decline).
 *   test_g6_fn [trials]        TIME=1: ns per call, lifted and native, on ordinary states (taskset -c 2) */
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

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_drain_split = 1;
uint32_t g_spu_depth_max = 64;
static long s_drain_calls;
void spu_drain_call(spu_context* ctx, uint32_t r) { s_drain_calls++; ctx->drain_ret_pc = r ^ 0x5A5A5u; }
void spu_indirect_branch(spu_context* ctx) { (void)ctx; }
static void ref_g6_tramp(spu_context* ctx) { (void)ctx; }

#include "../g6_1bdd67b54c3b.h"
#include "ref_g6_fn.inc"

/* the hook as tools/edge_hooks.py writes it at the function's entry ("entrada") */
static int s_last;
static void hooked_53e0(spu_context* ctx) { if ((s_last = g6_53e0(ctx))) { SPU_RET(ctx); } ref_fn_000053E0(ctx); }
static void hooked_a588(spu_context* ctx) { if ((s_last = g6_a588(ctx))) { SPU_RET(ctx); } ref_fn_0000A588(ctx); }
static void lifted_53e0(spu_context* ctx) { ref_fn_000053E0(ctx); }
static void lifted_a588(spu_context* ctx) { ref_fn_0000A588(ctx); }

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }   /* [0, 1) */
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* a word: mostly a finite float (game-like magnitudes, sometimes huge, tiny, zero or denormal), now and then any
 * bits; exponent 255 only when `hot` */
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
        const uint32_t x = v[i], o = (a & (SPU_LS_MASK & ~0xFu)) + 4u * (uint32_t)i;
        c->ls[o] = (uint8_t)(x >> 24); c->ls[o + 1] = (uint8_t)(x >> 16); c->ls[o + 2] = (uint8_t)(x >> 8); c->ls[o + 3] = (uint8_t)x;
    }
}
static void ls_rand(spu_context* c, uint32_t a, int hot) { uint32_t v[4]; for (int i = 0; i < 4; i++) v[i] = word(hot); ls_put(c, a, v); }
static void ls_words(spu_context* c, uint32_t a, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    const uint32_t v[4] = { w0, w1, w2, w3 };
    ls_put(c, a, v);
}

static int s_ord;   /* ordinary states only (TIME): unit quaternions, t in [0, 1] */
/* a quaternion (x, y, z, w) into v; kind picks how it relates to `ref` */
static void quat(uint32_t v[4], const uint32_t ref[4], int hot)
{
    const uint32_t k = rnd() % (s_ord ? 84 : 100);
    float q[4], r[4];
    for (int i = 0; i < 4; i++) memcpy(&r[i], &ref[i], 4);
    if (k < 30) {            /* random unit */
        float n = 0;
        for (int i = 0; i < 4; i++) { q[i] = frnd() * 2 - 1; n += q[i] * q[i]; }
        n = sqrtf(n > 1e-6f ? n : 1);
        for (int i = 0; i < 4; i++) q[i] /= n;
    } else if (k < 55) {     /* near ref */
        float n = 0;
        for (int i = 0; i < 4; i++) { q[i] = r[i] + (frnd() - 0.5f) * (k < 45 ? 0.01f : 1e-5f); n += q[i] * q[i]; }
        n = sqrtf(n > 1e-6f ? n : 1);
        for (int i = 0; i < 4; i++) q[i] /= n;
    } else if (k < 70) {     /* ref itself */
        memcpy(q, r, sizeof q);
    } else if (k < 78) {     /* identity, maybe negated */
        q[0] = q[1] = q[2] = 0; q[3] = (rnd() & 1) ? 1.0f : -1.0f;
    } else if (k < 84) {     /* -ref */
        for (int i = 0; i < 4; i++) q[i] = -r[i];
    } else if (k < 88) {     /* zero, or an axis */
        q[0] = q[1] = q[2] = q[3] = 0;
        if (rnd() & 1) q[rnd() % 4] = (rnd() & 1) ? 1.0f : -1.0f;
    } else {                 /* any words */
        for (int i = 0; i < 4; i++) v[i] = word(hot);
        return;
    }
    for (int i = 0; i < 4; i++) v[i] = fb(q[i]);
    if (hot && rnd() % 50 == 0) v[rnd() % 4] = 0x7F800000u | (rnd() & 0x807FFFFFu);
}
/* t: words 0 and 1 matter to the slerp, all four to the lerp in 0xA588 */
static void tval(uint32_t v[4], int hot)
{
    const uint32_t k = rnd() % (s_ord ? 7 : 10);
    const float t = k < 2 ? 0.0f : k < 4 ? 1.0f : frnd();
    for (int i = 0; i < 4; i++) v[i] = k < 7 ? fb(t) : k < 9 ? fb(frnd()) : word(hot);
}

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)calloc(1, sizeof(spu_context));
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    c->ls = c->ls_store;
    return c;
}
static void set_reg(spu_context* c, int r, const uint32_t v[4]) { for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = v[i]; }
static uint32_t lsaddr(void) { return 16u * (rnd() % (SPU_LS_SIZE / 16)); }

static void plant_consts(spu_context* c, int ok)
{
    if (ok) {
        ls_words(c, 0xC1B0, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213);
        ls_words(c, 0xC1C0, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617);
        ls_words(c, 0xC1D0, 0x0C0D0E0F, 0x10111213, 0x14151617, 0x18191A1B);
        ls_words(c, 0xC1E0, 0x00010203, 0x10111213, 0x04050607, 0x14151617);
    } else {
        const uint32_t a = 0xC1B0 + 16u * (rnd() % 4);
        ls_rand(c, a, 0);
    }
    /* 0xC3A0 / 0xC3B0 (masked with 31 by the code), 0xC2A0 (a two-register control), 0xC2B0 (a vector) */
    if (rnd() % 4) {
        ls_words(c, 0xC3A0, 0x04050607, 0x08090A0B, 0x00010203, 0x00010203);
        ls_words(c, 0xC3B0, 0x08090A0B, 0x00010203, 0x04050607, 0x00010203);
    } else {
        ls_rand(c, 0xC3A0, 0); ls_rand(c, 0xC3B0, 0);
    }
    const uint32_t k = rnd() % 4;
    if (k == 0) ls_words(c, 0xC2A0, 0x08090A0B, 0x18191A1B, 0x0C0D0E0F, 0x1C1D1E1F);
    else if (k == 1) ls_words(c, 0xC2A0, 0x00010203, 0x04050607, 0x10111213, 0x14151617);
    else if (k == 2) ls_words(c, 0xC2A0, rnd() & 0x1F1F1F1Fu, rnd() & 0x1F1F1F1Fu, rnd() & 0x1F1F1F1Fu, rnd() & 0x1F1F1F1Fu);
    else ls_rand(c, 0xC2A0, 0);
    ls_words(c, 0xC2B0, fb(frnd()), fb(frnd()), fb(frnd()), word(0));
}

/* which: 0 = 0x53E0, 1 = 0xA588 */
static void setup(spu_context* c, int which, int hot, int nice)
{
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            c->gpr[r]._u32[i] = word(0);
    plant_consts(c, nice || rnd() % 8 != 0);
    /* the stack: high in the local store, anywhere now and then (over the controls too) */
    uint32_t sp = 0x3F000u - 16u * (rnd() % 64);
    if (!nice && rnd() % 16 == 0) sp = lsaddr();
    if (!nice && rnd() % 64 == 0) sp = 0xC1B0u + 0x50u + 16u * (rnd() % 12);
    if (!nice && rnd() % 32 == 0) sp |= rnd() & 0xF;
    for (int i = 0; i < 4; i++) c->gpr[1]._u32[i] = (i == 0 || rnd() % 2) ? sp : rnd();
    for (int o = -0xC0; o <= 0x90; o += 16) ls_rand(c, sp + (uint32_t)o, 0);
    uint32_t q0[4], q1[4], t[4];
    const uint32_t id[4] = { 0, 0, 0, 0x3F800000u };
    quat(q0, id, hot);
    quat(q1, q0, hot);
    tval(t, hot);
    set_reg(c, 5, t);
    if (which == 0) {
        set_reg(c, 3, q0);
        set_reg(c, 4, q1);
        return;
    }
    /* 0xA588: the keys at r4 (q0, q1, translations at 0x20/0x30, scales at 0x40/0x50, the flag at 0x60), the
     * matrix out at r3 */
    uint32_t rec = 0x20000u + 16u * (rnd() % 0x800);
    if (!nice && rnd() % 16 == 0) rec = lsaddr();
    if (!nice && rnd() % 32 == 0) rec = sp - 16u * (rnd() % 16);
    uint32_t out = 0x10000u + 16u * (rnd() % 0x800);
    if (!nice && rnd() % 16 == 0) out = lsaddr();
    if (!nice && rnd() % 32 == 0) out = sp - 16u * (rnd() % 16);
    if (!nice && rnd() % 32 == 0) out = rec;
    c->gpr[4]._u32[0] = rec | (!nice && rnd() % 32 == 0 ? rnd() & 0xF : 0);
    c->gpr[3]._u32[0] = out;
    ls_put(c, rec, q0);
    ls_put(c, rec + 0x10, q1);
    for (int k = 2; k < 6; k++) {
        if (nice) ls_words(c, rec + 0x10u * (uint32_t)k, fb(frnd() * 4 - 2), fb(frnd() * 4 - 2), fb(frnd() * 4 - 2), fb(frnd()));
        else ls_rand(c, rec + 0x10u * (uint32_t)k, hot);
    }
    ls_words(c, rec + 0x60, rnd() % 2 ? 0 : (rnd() % 2 ? 1 : rnd()), rnd(), rnd(), rnd());
    for (int k = 0; k < 4; k++) ls_rand(c, out + 0x10u * (uint32_t)k, 0);
    c->gpr[0]._u32[0] = 0x1000u + 4u * (rnd() % 0x1000);
}

typedef struct ctxf { uint32_t pc, host_depth, drain_ret_pc; int image_id; void (*tramp)(spu_context*); } ctxf;
static ctxf grab(spu_context* c) { ctxf f; f.pc = (uint32_t)c->pc; f.host_depth = c->host_depth; f.drain_ret_pc = c->drain_ret_pc; f.image_id = c->image_id; f.tramp = g_spu_trampoline_fn; return f; }

static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

static void timing(void)
{
    spu_context* c = new_ctx();
    s_ord = 1;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 16) ls_rand(c, a, 0);
    static const char* nm[2] = { "0x53E0", "0xA588" };
    for (int which = 0; which < 2; which++) {
        enum { K = 64 };
        static u128 regs[K][128];
        for (int k = 0; k < K; k++) {
            setup(c, which, 0, 1);
            c->gpr[3]._u32[0] = which ? 0x10000u + 0x40u * (uint32_t)k : c->gpr[3]._u32[0];
            memcpy(regs[k], c->gpr, sizeof c->gpr);
            if (which) memcpy(&c->ls[0x24000 + 0x80 * k], &c->ls[c->gpr[4]._u32[0] & ~0xFu], 0x70);
            if (which) regs[k][4]._u32[0] = 0x24000u + 0x80u * (uint32_t)k;
        }
        double best[2] = { 1e30, 1e30 };
        for (int rep = 0; rep < 7; rep++)
            for (int m = 0; m < 2; m++) {
                void (*f)(spu_context*) = which ? (m ? hooked_a588 : lifted_a588) : (m ? hooked_53e0 : lifted_53e0);
                const long n = 200000;
                const double t0 = now_ns();
                for (long i = 0; i < n; i++) {
                    const int k = (int)(i & (K - 1));
                    memcpy(&c->gpr[0], &regs[k][0], 6 * sizeof(u128));
                    memcpy(&c->gpr[80], &regs[k][80], 4 * sizeof(u128));
                    c->host_depth = 1;
                    f(c);
                }
                const double ns = (now_ns() - t0) / n;
                if (ns < best[m]) best[m] = ns;
            }
        printf("%s: lifted %.1f ns, native %.1f ns a call (%.2fx); the native: fast ops %ld, exact ops %ld\n", nm[which],
               best[0], best[1], best[0] / best[1], g6_cnt[which][0], g6_cnt[which][1]);
    }
}

int main(int argc, char** argv)
{
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("TIME")) { timing(); return 0; }
    const long trials = argc > 1 ? atol(argv[1]) : 40000;
    static const char* name[2] = { "53E0", "A588" };
    spu_context *a = new_ctx(), *b = new_ctx();
    for (uint32_t x = 0; x < SPU_LS_SIZE; x += 16) ls_rand(a, x, 0);
    long wrong[2] = { 0 }, moved[2] = { 0 }, still[2] = { 0 }, inv = 0;
    const int only = getenv("ONLY") ? atoi(getenv("ONLY")) : -1;
    for (long t = 0; t < trials; t++) {
        const int which = only >= 0 ? only : (int)(t & 1);
        const int nice = rnd() % 4 == 0;
        setup(a, which, rnd() % 4 == 0, nice);
        /* the call bracket's state */
        a->host_depth = 1 + rnd() % 8;
        g_spu_drain_split = rnd() % 32 ? 1 : 0;
        g_spu_depth_max = rnd() % 32 ? 64 : (rnd() % 2 ? 0 : a->host_depth + 1);
        a->irq_frame = rnd() % 32 ? NULL : (void*)a;
        a->int_enable = rnd() % 16 == 0;
        a->event_mask = rnd() % 2 ? 1u : 0u;
        a->event_status = rnd() % 2 ? 1u : 0u;
        a->module_img_a00 = rnd() % 2 ? 0 : 7;
        a->image_id = 3;
        a->pc = 0x1234; a->drain_ret_pc = 0x777;
        void (*tr0)(spu_context*) = rnd() % 32 ? NULL : ref_g6_tramp;
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        b->host_depth = a->host_depth; b->irq_frame = a->irq_frame; b->int_enable = a->int_enable;
        b->event_mask = a->event_mask; b->event_status = a->event_status; b->module_img_a00 = a->module_img_a00;
        b->image_id = a->image_id; b->pc = a->pc; b->drain_ret_pc = a->drain_ret_pc;
        if (which == 1) inv += a->ls[(a->gpr[4]._u32[0] & 0x3FFF0u) + 0x60] | a->ls[(a->gpr[4]._u32[0] & 0x3FFF0u) + 0x61] |
                               a->ls[(a->gpr[4]._u32[0] & 0x3FFF0u) + 0x62] | a->ls[(a->gpr[4]._u32[0] & 0x3FFF0u) + 0x63] ? 1 : 0;
        g_spu_trampoline_fn = tr0;
        if (which == 0) lifted_53e0(a); else lifted_a588(a);
        const ctxf fa = grab(a);
        g_spu_trampoline_fn = tr0;
        if (which == 0) hooked_53e0(b); else hooked_a588(b);
        const int r = s_last;
        const ctxf fb2 = grab(b);
        if (r) moved[which]++; else still[which]++;
        int reg = -1;
        for (int k = 0; k < 128 && reg < 0; k++)
            if (memcmp(&a->gpr[k], &b->gpr[k], 16)) reg = k;
        const int bad_ls = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0;
        const int bad_f = memcmp(&fa, &fb2, sizeof fa) != 0;
        if (bad_ls || reg >= 0 || bad_f) {
            printf("%s trial %ld (native %s): ", name[which], t, r ? "moved" : "declined");
            if (reg >= 0)
                printf("r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X", reg, a->gpr[reg]._u32[0],
                       a->gpr[reg]._u32[1], a->gpr[reg]._u32[2], a->gpr[reg]._u32[3], b->gpr[reg]._u32[0],
                       b->gpr[reg]._u32[1], b->gpr[reg]._u32[2], b->gpr[reg]._u32[3]);
            else if (bad_ls) {
                for (uint32_t x = 0; x < SPU_LS_SIZE; x++)
                    if (a->ls[x] != b->ls[x]) { printf("LS 0x%05X lifted %02X native %02X", x, a->ls[x], b->ls[x]); break; }
            } else
                printf("ctx: pc %X/%X depth %u/%u drain %X/%X image %d/%d tramp %p/%p", fa.pc, fb2.pc, fa.host_depth,
                       fb2.host_depth, fa.drain_ret_pc, fb2.drain_ret_pc, fa.image_id, fb2.image_id, (void*)fa.tramp,
                       (void*)fb2.tramp);
            printf("\n");
            if (++wrong[which] > 5) return 1;
        }
        memcpy(a->ls, b->ls, SPU_LS_SIZE);   /* the next trial starts from the same store in both */
    }
    for (int w = 0; w < 2; w++)
        printf("%s: %ld trials, the native did it in %ld, declined %ld, %ld wrong\n", name[w], moved[w] + still[w],
               moved[w], still[w], wrong[w]);
    printf("(0xA588: the inversion path in %ld trials; spu_drain_call ran %ld times)\n", inv, s_drain_calls);
    printf("(the natives: 0x53E0 fast ops %ld, exact ops %ld; 0xA588 fast ops %ld, exact ops %ld)\n", g6_cnt[0][0],
           g6_cnt[0][1], g6_cnt[1][0], g6_cnt[1][1]);
    return (wrong[0] || wrong[1]) ? 1 : 0;
}
