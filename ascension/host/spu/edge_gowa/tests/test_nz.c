/* General6's noise natives (../nz_0be5cb89a80c.h: NZ/4930, the noise routine 0x4930 with its body 0x4AB0, and NZ/4AB0,
 * the body alone) against the lifted code copied out of the lift (ref_nz.inc, gen_ref_nz.py), run the way
 * tools/edge_hooks.py's "entrada" hooks run them: `if (native(ctx)) { SPU_RET(ctx); }` and the lifted code after it.
 * Each trial makes a call's state (four points in r3..r6, the rest random) and checks
 *   NZ/4930: the lifted 0x4930 and then 0x4AB0 (as the drain runs the transfer) on one copy, the hook on another;
 *   NZ/4AB0: from the state the lifted 0x4930 leaves, the lifted 0x4AB0 on one copy, the hook on another:
 * every register, the whole local store, ctx->pc, host_depth, drain_ret_pc, steps and the pending transfer must come
 * out the same, bit for bit.
 * Points: game-like coordinates (the pixel loop 0x63B4 passes positions times its constants: finite words in all four
 * lanes), integers and their neighbours, -0, zeros, denormals, values near 2^23 / 2^31, FLT_MAX, exponent-255 words
 * (Inf, NaN: the natives must decline), any bits; now and then the module's tables (the permutation, the gradients,
 * the offset and fade constants) with other words (large ones too), the shuffle controls at 0x8450 / 0x8480 broken,
 * r16 not the splat, the stack anywhere (over the module's constants too; r1 & 0xC != 0), host_depth 0, an interrupt
 * pending, a direct transfer (t_spu_direct.depth == host_depth): in those NZ/4930 must decline.
 *   test_nz [trials] [seed]        TIME=1: ns per call, lifted and native, on ordinary states (taskset -c 2) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
void spu_indirect_branch(spu_context* ctx) { (void)ctx; }

#include "../nz_0be5cb89a80c.h"
#include "ref_nz.inc"

static void hooked_4ab0(spu_context* ctx, int* done)
{
    if ((*done = nz_4ab0(ctx))) { SPU_RET(ctx); }
    ref_fn_00004AB0(ctx);
}
/* 0x4930 hooked; declined, the lifted 0x4930 and its transfer to 0x4AB0 (hooked too), as the drain runs it */
static void hooked_4930(spu_context* ctx, int* done)
{
    if ((*done = nz_4930(ctx))) { SPU_RET(ctx); }
    int d2;
    ref_fn_00004930(ctx);
    hooked_4ab0(ctx, &d2);
}

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }   /* [0, 1) */
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float bf(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

static const uint8_t k_perm[256] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,
    234,75,0,26,197,62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,
    134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,
    161,1,216,80,73,209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,226,
    250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,
    2,44,154,163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,218,246,97,
    228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,
    204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180 };
/* the gradients (x, y, z, 0) at image + 0x4580 */
static const int8_t k_grad[16][3] = { {1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},{1,0,1},{-1,0,1},{1,0,-1},{-1,0,-1},
                                      {0,1,1},{0,-1,1},{0,1,-1},{0,-1,-1},{0,1,0},{0,-1,1},{0,1,0},{0,-1,-1} };

static void ls_w(spu_context* c, uint32_t a, uint32_t x)
{
    a &= SPU_LS_MASK & ~3u;
    c->ls[a] = (uint8_t)(x >> 24); c->ls[a + 1] = (uint8_t)(x >> 16); c->ls[a + 2] = (uint8_t)(x >> 8); c->ls[a + 3] = (uint8_t)x;
}
static void ls_q(spu_context* c, uint32_t a, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    ls_w(c, a, w0); ls_w(c, a + 4, w1); ls_w(c, a + 8, w2); ls_w(c, a + 12, w3);
}
static uint32_t gw(int v) { return v ? fb((float)v) : 0u; }

/* a word: mostly a finite float, now and then any bits; exponent 255 only when `hot` */
static uint32_t word(int hot)
{
    const uint32_t k = rnd() % 1000;
    if (hot && k < 3) return 0x7F800000u | (rnd() & 0x807FFFFFu);
    if (k < 30) return rnd() & 0x807FFFFFu;
    if (k < 60) return (rnd() & 0x80000000u) | 0x7E000000u | (rnd() & 0xFFFFFFu);
    if (k < 200) { uint32_t v = rnd(); if (((v >> 23) & 0xFFu) == 0xFFu) v ^= 0x00800000u; return v; }
    return fb((float)((int)(rnd() % 20001) - 10000) / (float)(1 + rnd() % 1000));
}

/* the module's data as the job image has it (LS 0x4000 + offset); nasty: some of it other words */
static void plant_module(spu_context* c, int nasty)
{
    ls_q(c, 0x8430, 0xBF800000u, 0xBF800000u, 0, 0);
    ls_q(c, 0x8440, 0xBF800000u, 0, 0xBF800000u, 0);
    ls_q(c, 0x8450, 0x04050607u, 0x08090A0Bu, 0x0C0D0E0Fu, 0x10111213u);
    ls_q(c, 0x8460, 0, 0xBF800000u, 0xBF800000u, 0);
    ls_q(c, 0x8470, 0xBF800000u, 0xBF800000u, 0xBF800000u, 0);
    ls_q(c, 0x8480, 0x08090A0Bu, 0x0C0D0E0Fu, 0x10111213u, 0x14151617u);
    ls_q(c, 0x8490, 0x40C00000u, 0x40C00000u, 0x40C00000u, 0);
    ls_q(c, 0x84A0, 0x41700000u, 0x41700000u, 0x41700000u, 0);
    ls_q(c, 0x84B0, 0x41200000u, 0x41200000u, 0x41200000u, 0);
    ls_q(c, 0x84C0, 0, 0x3F800000u, 0, 0);
    ls_q(c, 0x84D0, 0, 0, 0, 0x3F800000u);
    ls_q(c, 0x84E0, 0x3F800000u, 0, 0, 0);
    ls_q(c, 0x84F0, 0, 0, 0x3F800000u, 0);
    for (int i = 0; i < 16; i++) ls_q(c, 0x8580 + 16u * (uint32_t)i, gw(k_grad[i][0]), gw(k_grad[i][1]), gw(k_grad[i][2]), 0);
    for (int i = 0; i < 512; i++) ls_w(c, 0x8680 + 4u * (uint32_t)i, k_perm[i & 255]);
    if (!nasty) return;
    const uint32_t k = rnd() % 9;
    if (k == 0) for (int n = 1 + rnd() % 8; n; n--) ls_w(c, 0x8680 + 4u * (rnd() % 512), rnd() % 3 ? rnd() % 1024 : rnd());
    else if (k == 1) for (int n = 1 + rnd() % 8; n; n--) ls_w(c, 0x8580 + 4u * (rnd() % 64), word(1));
    else if (k == 2) for (int n = 1 + rnd() % 4; n; n--) ls_w(c, 0x8430 + 4u * (rnd() % 4) + 16u * (uint32_t)(rnd() % 2 ? 0 : 1 + rnd() % 3), word(1));
    else if (k == 3) for (int n = 1 + rnd() % 4; n; n--) ls_w(c, 0x8490 + 4u * (rnd() % 12), word(1));
    else if (k == 4) for (int n = 1 + rnd() % 4; n; n--) ls_w(c, 0x84C0 + 4u * (rnd() % 16), word(1));
    else if (k == 5) ls_w(c, (rnd() % 2 ? 0x8450 : 0x8480) + 4u * (rnd() % 4), rnd() % 2 ? rnd() : rnd() & 0x1F1F1F1Fu);
    else if (k == 6) for (int i = 0; i < 512; i++) ls_w(c, 0x8680 + 4u * (uint32_t)i, rnd() % 4 ? rnd() & 0x1FF : rnd());
    else   /* large finite words (just over the native's bound of 16, up to FLT_MAX) in the constants or gradients */
        for (int n = 1 + rnd() % 3; n; n--) {
            const uint32_t e = rnd() % 3 == 0 ? 131 + rnd() % 8 : 131 + rnd() % 124;   /* 16 .. 2^127 */
            const uint32_t a = rnd() % 2 ? 0x8430 + 4u * (rnd() % 52) : 0x8580 + 4u * (rnd() % 64);
            if ((a & ~0xFu) != 0x8450 && (a & ~0xFu) != 0x8480) ls_w(c, a, (rnd() & 0x80000000u) | (e << 23) | (rnd() & 0x7FFFFFu));
        }
}

static int s_ord;   /* ordinary states only (TIME) */
/* a coordinate */
static uint32_t coord(int hot)
{
    const uint32_t k = rnd() % (s_ord ? 600 : 1000);
    if (k < 400) return fb((frnd() * 2 - 1) * (float)(1u << (rnd() % 12)));          /* within +-2048 */
    if (k < 500) return fb((frnd() * 2 - 1) * 64.0f);
    if (k < 550) return fb((float)((int)(rnd() % 513) - 256));                       /* integers */
    if (k < 600) { uint32_t v = fb((float)((int)(rnd() % 513) - 256)); return v ? v + (rnd() % 3) - 1 : v; } /* neighbours */
    if (k < 640) return rnd() % 2 ? 0 : 0x80000000u;                                 /* +-0 */
    if (k < 670) return (rnd() & 0x80000000u) | (rnd() & 0x7FFFFFu);                 /* denormals */
    if (k < 720) return fb((frnd() * 2 - 1) * (float)(1u << (20 + rnd() % 12)));     /* 2^20 .. 2^31 */
    if (k < 750) return (rnd() & 0x80000000u) | ((uint32_t)(150 + rnd() % 8) << 23) | (rnd() & 0x7FFFFFu); /* 2^23.. */
    if (k < 770) return (rnd() & 0x80000000u) | 0x7F7FFFFFu - (rnd() % 4);           /* FLT_MAX */
    if (k < 790 && hot) return 0x7F800000u | (rnd() & 0x807FFFFFu);                  /* exponent 255 */
    if (k < 900) return fb((frnd() * 2 - 1) * (float)(1u << (rnd() % 31)) * 1e-6f);
    return word(hot);
}

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}

/* the entry state of 0x4930: four points in r3..r6, anything else random */
static void setup(spu_context* c, int hot, int nice)
{
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            c->gpr[r]._u32[i] = word(0);
    plant_module(c, !nice && rnd() % 6 == 0);
    uint32_t sp = 0x3F000u - 16u * (rnd() % 1024);
    if (!nice && rnd() % 16 == 0) sp = 0x400u + 16u * (rnd() % (0x3F800 / 16));
    if (!nice && rnd() % 16 == 0) sp = 0x8430u + 16u * (rnd() % 40) - 0x80u;   /* the saves over the constants, or near */
    if (!nice && rnd() % 24 == 0) sp |= rnd() & 0xF;
    for (int i = 0; i < 4; i++) c->gpr[1]._u32[i] = (i == 0 || rnd() % 2) ? sp : rnd();
    c->gpr[0]._u32[0] = 0x6898u + 0x18u * (rnd() % 4);
    const uint32_t form = rnd() % 8;   /* lane 3: like the others, 0, 1 or anything */
    const float sc = s_ord ? 1.0f : (float)(1u << (rnd() % 8)) / 16.0f;
    for (int p = 0; p < 4; p++) {
        for (int i = 0; i < 3; i++) {
            uint32_t v = coord(hot);
            if (rnd() % 4 == 0 && ((v >> 23) & 0xFF) < 200 && ((v >> 23) & 0xFF) > 30) v = fb(bf(v) * sc);
            c->gpr[3 + p]._u32[i] = v;
        }
        c->gpr[3 + p]._u32[3] = form < 4 ? coord(hot) : form < 6 ? 0 : form < 7 ? 0x3F800000u : word(hot);
    }
    if (!nice && rnd() % 10 == 0)   /* all four points the same, or zero */
        for (int p = 1; p < 4; p++) c->gpr[3 + p] = rnd() % 2 ? c->gpr[3] : (u128){ { 0 } };
    c->host_depth = (!nice && rnd() % 16 == 0) ? 0 : 1 + rnd() % 3;
    t_spu_direct.depth = (!nice && rnd() % 16 == 0) ? c->host_depth : ~0u;   /* a direct transfer: NZ/4930 declines */
    t_spu_direct.ret = rnd();
    c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
    if (!nice && rnd() % 32 == 0) { c->int_enable = 1; c->event_status = 1; c->event_mask = rnd() % 2; }
    c->pc = 0x4930;
}

typedef struct ctxf { uint32_t pc, host_depth, drain_ret_pc; uint64_t steps; void (*tramp)(spu_context*); } ctxf;
static ctxf grab(spu_context* c)
{
    ctxf f;
    f.pc = (uint32_t)c->pc; f.host_depth = c->host_depth; f.drain_ret_pc = c->drain_ret_pc; f.steps = c->steps;
    f.tramp = g_spu_trampoline_fn;
    return f;
}
static int same(spu_context* a, const ctxf* fa, spu_context* b, const ctxf* fbx)
{
    return !memcmp(a->gpr, b->gpr, sizeof a->gpr) && !memcmp(a->ls, b->ls, SPU_LS_SIZE) && fa->pc == fbx->pc &&
           fa->host_depth == fbx->host_depth && fa->drain_ret_pc == fbx->drain_ret_pc && fa->steps == fbx->steps &&
           fa->tramp == fbx->tramp;
}
static void report(const char* what, long t, int dn, spu_context* a, spu_context* b)
{
    fprintf(stderr, "%s: trial %ld differs (native %s):", what, t, dn ? "done" : "declined");
    for (int r = 0; r < 128; r++)
        if (memcmp(&a->gpr[r], &b->gpr[r], 16))
            fprintf(stderr, " r%d %08X_%08X_%08X_%08X/%08X_%08X_%08X_%08X", r, a->gpr[r]._u32[0], a->gpr[r]._u32[1],
                    a->gpr[r]._u32[2], a->gpr[r]._u32[3], b->gpr[r]._u32[0], b->gpr[r]._u32[1], b->gpr[r]._u32[2],
                    b->gpr[r]._u32[3]);
    if (memcmp(a->ls, b->ls, SPU_LS_SIZE)) fprintf(stderr, " LS");
    fprintf(stderr, "\n");
}

static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

#define NSTATE 512
static void timing(void)
{
    s_ord = 1;
    spu_context* c = new_ctx();
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) ls_w(c, a, rnd());
    static u128 st[NSTATE][128], st2[NSTATE][128];
    for (int i = 0; i < NSTATE; i++) {
        setup(c, 0, 1);
        memcpy(st[i], c->gpr, sizeof st[i]);
        ref_fn_00004930(c);
        memcpy(st2[i], c->gpr, sizeof st2[i]);
    }
    t_spu_direct.depth = ~0u;
    int done = 0;
    long ndone[5] = { 0 };
    const int reps = 400;
    double best[5] = { 1e30, 1e30, 1e30, 1e30, 1e30 };
    /* 0 the copy alone; 1 lifted 0x4AB0; 2 NZ/4AB0; 3 lifted 0x4930 + 0x4AB0 (as the transfer runs them, the drain's
     * own cost not counted); 4 NZ/4930 */
    for (int round = 0; round < 7; round++) {
        for (int mode = 0; mode < 5; mode++) {
            const double t0 = now_ns();
            for (int r = 0; r < reps; r++)
                for (int i = 0; i < NSTATE; i++) {
                    memcpy(c->gpr, mode <= 2 ? st2[i] : st[i], sizeof st[i]);
                    c->host_depth = 1;
                    if (mode == 1) ref_fn_00004AB0(c);
                    else if (mode == 2) { hooked_4ab0(c, &done); ndone[2] += done; }
                    else if (mode == 3) { ref_fn_00004930(c); ref_fn_00004AB0(c); }
                    else if (mode == 4) { hooked_4930(c, &done); ndone[4] += done; }
                    __asm__ volatile("" ::: "memory");
                }
            const double t = (now_ns() - t0) / ((double)reps * NSTATE);
            if (t < best[mode]) best[mode] = t;
        }
    }
    const double cp = best[0];
    printf("0x4AB0: lifted %.1f ns a call, NZ/4AB0 %.1f ns: %.2fx (the native did %.1f%% of the calls)\n",
           best[1] - cp, best[2] - cp, (best[1] - cp) / (best[2] - cp), 100.0 * ndone[2] / (7.0 * reps * NSTATE));
    printf("0x4930 + 0x4AB0: lifted %.1f ns a call (the drain step between them not counted), NZ/4930 %.1f ns: %.2fx "
           "(the native did %.1f%% of the calls)\n",
           best[3] - cp, best[4] - cp, (best[3] - cp) / (best[4] - cp), 100.0 * ndone[4] / (7.0 * reps * NSTATE));
    printf("(the register copy before each call, %.1f ns, taken out of all)\n", cp);
}

int main(int argc, char** argv)
{
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);   /* the SPU float mode, as the SPU threads run */
    if (getenv("TIME")) { timing(); return 0; }
    const long n = argc > 1 ? atol(argv[1]) : 40000;
    if (argc > 2) s_rng += (uint64_t)atoll(argv[2]) * 0xD1B54A32D192ED03ull;   /* never 0 for seeds < 2^32 */
    spu_context* a = new_ctx();
    spu_context* b = new_ctx();
    spu_context* s = new_ctx();
    for (uint32_t x = 0; x < SPU_LS_SIZE; x += 4) ls_w(s, x, rnd());
    long done[2] = { 0 }, declined[2] = { 0 }, bad[2] = { 0 };
    for (long t = 0; t < n; t++) {
        const int hot = rnd() % 4 == 0, nice = rnd() % 3 != 0;
        setup(s, hot, nice);
        if (t % 97 == 0) for (int k = 0; k < 64; k++) ls_w(s, rnd() & SPU_LS_MASK, rnd());   /* the rest of the store */
        /* NZ/4930: the lifted 0x4930, then 0x4AB0 as the drain runs the transfer, against the hook */
        memcpy(a, s, sizeof *s); a->ls = a->ls_store;
        memcpy(b, s, sizeof *s); b->ls = b->ls_store;
        g_spu_trampoline_fn = NULL;
        ref_fn_00004930(a);
        ref_fn_00004AB0(a);
        const ctxf fa = grab(a);
        g_spu_trampoline_fn = NULL;
        int dn = 0;
        hooked_4930(b, &dn);
        const ctxf fbx = grab(b);
        if (dn) done[0]++; else declined[0]++;
        /* where the lifted transfer would be direct (a counted step) or the drain would take an interrupt first,
         * the native must have declined */
        const int must_decline = SPU_X_IRQ(s) || s->host_depth == t_spu_direct.depth;
        if (!same(a, &fa, b, &fbx) || (dn && must_decline)) { if (bad[0] < 8) report("0x4930", t, dn, a, b); bad[0]++; }
        /* NZ/4AB0: from the lifted 0x4930's state */
        g_spu_trampoline_fn = NULL;
        ref_fn_00004930(s);
        if (!nice && rnd() % 64 == 0) s->gpr[16]._u32[rnd() % 4] ^= 1u << (rnd() % 32);   /* not the splat control */
        memcpy(a, s, sizeof *s); a->ls = a->ls_store;
        memcpy(b, s, sizeof *s); b->ls = b->ls_store;
        ref_fn_00004AB0(a);
        const ctxf fa2 = grab(a);
        g_spu_trampoline_fn = NULL;
        hooked_4ab0(b, &dn);
        const ctxf fb2 = grab(b);
        if (dn) done[1]++; else declined[1]++;
        if (!same(a, &fa2, b, &fb2)) { if (bad[1] < 8) report("0x4AB0", t, dn, a, b); bad[1]++; }
    }
    printf("NZ/4930: %ld trials, %ld wrong; the native did %ld, declined %ld\n", n, bad[0], done[0], declined[0]);
    printf("NZ/4AB0: %ld trials, %ld wrong; the native did %ld, declined %ld\n", n, bad[1], done[1], declined[1]);
    return bad[0] || bad[1];
}
