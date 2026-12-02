/* The natives of 0x73E0's loops 0x7BB4 and 0x7ED8 (../fn_000073E0_lights.h) against the lifted loops (ref_73e0.inc,
 * copied out of the lift by gen_ref.py), on random states: every register and the whole local store must come out
 * the same, bit for bit. Half the trials hold game-like values, half adversarial ones (zeros of both signs,
 * denormals, FLT_MAX, infinities and NaNs, huge and tiny numbers) and random shuffle controls. Runs in the SPU float
 * mode (MXCSR round to zero, FTZ, DAZ), as the SPU threads do. run.sh builds and runs it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#define G7_TEST_COUNT 1
int g_edge_fast = 1;
#include "../fn_000073E0_lights.h"
#include "ref_73e0.inc"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float frange(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }

static const uint32_t k_special[] = {
    0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x00000001u, 0x807FFFFFu, 0x00800000u, 0x80800000u,
    0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F7FFFFEu, 0xFF7FFFFEu, 0x7E800000u, 0xFE800000u, 0x807FFFFFu, 0x7F000000u,
    0x0F800000u, 0x70000000u, 0x3F000000u, 0x34000000u, 0x4B000000u, 0x5F000000u, 0x1F000000u, 0x7EFFFFFFu,
};

/* one float lane: game-like (adv 0) or any finite word (adv 1). No exponent 255: to the SPU an extended-range
 * number, to SPU_XFLOAT_APPROX an Inf or NaN, whose NaN sign and payload follow whichever operand the compiler put
 * first (both in the lifted code and here; a clamp then makes the NaN's sign +-FLT_MAX): no fixed answer to check.
 * In the SPU float mode (round to zero) finite operands never make an Inf or NaN: an overflow saturates. */
static uint32_t lane(int adv, float lo, float hi)
{
    const uint32_t k = rnd() % 100;
    if (adv && k < 35)
        return k_special[rnd() % (sizeof k_special / sizeof k_special[0])];
    if (adv && k < 50) {
        uint32_t v = rnd();
        if (((v >> 23) & 0xFFu) == 0xFFu)
            v ^= 0x00800000u;
        return v;
    }
    if (!adv && k < 3)
        return k < 2 ? 0u : 0x80000000u;
    return fb(frange(lo, hi));
}
static void freg(u128* r, int adv, float lo, float hi)
{
    for (int i = 0; i < 4; i++)
        r->_u32[i] = lane(adv, lo, hi);
}
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }
static void ctrl(u128* r, int adv)
{
    for (int i = 0; i < 4; i++)
        r->_u32[i] = rnd() & (adv ? 0x7F7F7F7Fu : 0x1F1F1F1Fu);
}
/* a control that moves whole words (bytes 4k..4k+3 of a:b in each word): the fast path's case */
static void wctrl(u128* r)
{
    for (int i = 0; i < 4; i++)
        r->_u32[i] = 0x00010203u + 0x04040404u * (rnd() % 8u);
}

static void fill_ls(spu_context* c, int adv)
{
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) {
        const uint32_t v = lane(adv, -60.0f, 60.0f);
        c->ls[a] = (uint8_t)(v >> 24); c->ls[a + 1] = (uint8_t)(v >> 16); c->ls[a + 2] = (uint8_t)(v >> 8); c->ls[a + 3] = (uint8_t)v;
    }
}

static uint32_t addr(void) { return (0x4000u + 16u * (rnd() % 0x3000u)) | ((rnd() % 4 == 0) ? (rnd() & 0xFu) : 0u); }

static void setup_7bb4(spu_context* c, int adv, uint32_t n)
{
    u128* g = c->gpr;
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            g[r]._u32[i] = rnd();
    static const int fl[] = { 25, 24, 10, 12, 31, 32, 28, 30, 26, 27, 39, 40, 38, 41, 37, 36, 34, 35, 57, 48, 49, 58,
                              51, 47, 42, 45, 66, 65, 62, 63, 60, 61, 52, 50, 54, 53, 56, 55, 93, 101, 102 };
    for (size_t k = 0; k < sizeof fl / sizeof fl[0]; k++)
        freg(&g[fl[k]], adv, -50.0f, 50.0f);
    if (!adv || rnd() % 2) {
        splat(&g[33], fb(1.0f)); splat(&g[44], 0x80000000u); splat(&g[72], fb(0.5f)); splat(&g[84], fb(1e-4f));
    } else {
        freg(&g[33], adv, 0.0f, 2.0f); for (int i = 0; i < 4; i++) g[44]._u32[i] = rnd() & 0xFF7FFFFFu;
        freg(&g[72], adv, 0.0f, 1.0f); freg(&g[84], adv, 0.0f, 0.01f);
    }
    const uint32_t start = (rnd() % 4 == 0) ? rnd() % 1000 : 0;
    splat(&g[46], start);
    g[83]._u32[0] = start + n;
    if (rnd() % 2) splat(&g[43], 16); else splat(&g[43], 16u * (rnd() % 64));
    splat(&g[100], 16u * (rnd() % (n + 3)));
    if (adv && rnd() % 3 == 0) for (int i = 1; i < 4; i++) g[100]._u32[i] = rnd();
    g[23]._u32[0] = addr(); g[29]._u32[0] = addr();
    g[99]._u32[0] = addr(); g[97]._u32[0] = addr(); g[98]._u32[0] = addr();
    if (rnd() % 8 == 0)   /* the lights' arrays meeting the records: the native's lifted-order path */
        g[97 + rnd() % 3]._u32[0] = g[rnd() % 2 ? 23 : 29]._u32[0] + 16u * (rnd() % 12) - g[43]._u32[0];
    const uint32_t kind = rnd() % 4;
    if (adv && kind == 0) {
        ctrl(&g[59], 1); ctrl(&g[82], 1); ctrl(&g[81], 1); ctrl(&g[78], 1);
    } else if (kind == 1) {
        wctrl(&g[59]); wctrl(&g[82]); wctrl(&g[81]); wctrl(&g[78]);
    } else {
        splat(&g[59], 0x00010203u); splat(&g[82], 0x04050607u); splat(&g[81], 0x08090A0Bu); splat(&g[78], 0x0C0D0E0Fu);
    }
    if (rnd() % 2) {
        ctrl(&g[64], adv); ctrl(&g[104], adv); ctrl(&g[9], adv);
    } else {
        wctrl(&g[64]); wctrl(&g[104]); wctrl(&g[9]);
    }
}

/* a non-finite word (exponent 255) in a record the loop reads or a float register it reads */
static void plant(spu_context* c, int which, uint32_t n)
{
    const uint32_t w = 0x7F800000u | (rnd() & 0x807FFFFFu);
    if (rnd() % 2) {
        static const int r7bb4[] = { 25, 24, 10, 12, 31, 32, 28, 30, 26, 27, 39, 40, 38, 41, 37, 36, 34, 35, 66, 65, 62,
                                     63, 60, 61, 52, 50, 54, 53, 56, 55, 93, 101, 102, 33, 72, 84 };
        static const int r7ed8[] = { 71, 70, 69, 68, 67, 64, 12, 5, 56, 53, 55, 52, 54, 50, 33 };
        const int r = which == 0 ? r7bb4[rnd() % (sizeof r7bb4 / sizeof r7bb4[0])]
                                 : r7ed8[rnd() % (sizeof r7ed8 / sizeof r7ed8[0])];
        c->gpr[r]._u32[rnd() % 4] = w;
        return;
    }
    uint32_t a;
    const uint32_t k = rnd() % (n + 1);
    if (which == 0) {
        const uint32_t base = c->gpr[97 + rnd() % 3]._u32[0];
        a = (base + c->gpr[43]._u32[0] + 16u * k) & (SPU_LS_MASK & ~0xFu);
    } else {
        a = ((rnd() % 2 ? c->gpr[30]._u32[0] : c->gpr[31]._u32[0]) + 96u * k) & (SPU_LS_MASK & ~0xFu);
        a += 16u * (rnd() % 6);
    }
    a = (a + 4u * (rnd() % 4)) & SPU_LS_MASK;
    c->ls[a] = (uint8_t)(w >> 24); c->ls[a + 1] = (uint8_t)(w >> 16); c->ls[a + 2] = (uint8_t)(w >> 8); c->ls[a + 3] = (uint8_t)w;
}

static void setup_7ed8(spu_context* c, int adv, uint32_t n)
{
    u128* g = c->gpr;
    for (int r = 0; r < 128; r++)
        for (int i = 0; i < 4; i++)
            g[r]._u32[i] = rnd();
    static const int fl[] = { 71, 70, 69, 68, 67, 64, 12, 5, 56, 53, 55, 52, 54, 50,
                              46, 35, 42, 45, 43, 34, 39, 41, 38, 40, 36, 37 };
    for (size_t k = 0; k < sizeof fl / sizeof fl[0]; k++)
        freg(&g[fl[k]], adv, -2.0f, 2.0f);
    if (!adv || rnd() % 2) {
        splat(&g[33], fb(1.0f)); splat(&g[44], 0x80000000u);
    } else {
        freg(&g[33], adv, 0.0f, 2.0f); for (int i = 0; i < 4; i++) g[44]._u32[i] = rnd() & 0xFF7FFFFFu;
    }
    const uint32_t start = (rnd() % 4 == 0) ? rnd() % 1000 : 0;
    splat(&g[32], start);
    g[83]._u32[0] = start + n;
    g[30]._u32[0] = addr(); g[31]._u32[0] = addr();
}

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)calloc(1, sizeof(spu_context));
    if (!c) { fprintf(stderr, "out of memory\n"); exit(2); }
    c->ls = c->ls_store;
    return c;
}

/* Two NaNs with different payloads count apart: which operand's NaN an x86 float op passes on depends on the
 * operand order, which the compiler may swap in either the lifted code or the native (LLVM's fadd/fmul commute;
 * NaN payloads are not part of their semantics). The SPU has no NaN: they come only from SPU_XFLOAT_APPROX's
 * extended-range values, which the adversarial trials feed in on purpose. */
static long s_nan_only;
static int is_nan(uint32_t w) { return (w & 0x7F800000u) == 0x7F800000u && (w & 0x7FFFFFu); }
static int words_differ(uint32_t x, uint32_t y)
{
    if (x == y) return 0;
    if (is_nan(x) && is_nan(y)) { s_nan_only++; return 0; }
    return 1;
}

static int compare(const char* what, long trial, int adv, uint32_t n, spu_context* ref, spu_context* nat)
{
    int bad = 0;
    for (int r = 0; r < 128; r++) {
        int d = 0;
        for (int i = 0; i < 4; i++) d |= words_differ(ref->gpr[r]._u32[i], nat->gpr[r]._u32[i]);
        if (d) {
            if (bad < 4)
                printf("%s trial %ld (adv %d, n %u): r%d lifted %08X %08X %08X %08X native %08X %08X %08X %08X\n", what,
                       trial, adv, n, r, ref->gpr[r]._u32[0], ref->gpr[r]._u32[1], ref->gpr[r]._u32[2], ref->gpr[r]._u32[3],
                       nat->gpr[r]._u32[0], nat->gpr[r]._u32[1], nat->gpr[r]._u32[2], nat->gpr[r]._u32[3]);
            bad++;
        }
    }
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) {
        const uint8_t *p = ref->ls + a, *q = nat->ls + a;
        const uint32_t x = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        const uint32_t y = (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3];
        if (words_differ(x, y)) {
            printf("%s trial %ld (adv %d, n %u): local store word 0x%05X lifted %08X native %08X\n", what, trial, adv, n, a, x, y);
            bad++;
            break;
        }
    }
    return bad;
}

/* each eight-lane op against spu_helpers.h's on adversarial lanes */
static int op_tests(long n)
{
    int bad = 0;
    for (long t = 0; t < n && bad < 12; t++) {
        u128 a, b, c;
        freg(&a, 1, -100.0f, 100.0f); freg(&b, 1, -100.0f, 100.0f); freg(&c, 1, -100.0f, 100.0f);
        const __m256i A = g7_bc(g7_ld(&a)), B = g7_bc(g7_ld(&b)), C = g7_bc(g7_ld(&c));
        struct { const char* name; u128 ref; __m256i nat; } r[] = {
            { "fm", spu_fm(a, b), g7_fm(A, B) },
            { "fa", spu_fa(a, b), g7_fa(A, B) },
            { "fs", spu_fs(a, b), g7_fs(A, B) },
            { "fma", spu_fma(a, b, c), g7_fma(A, B, C) },
            { "fnms", spu_fnms(a, b, c), g7_fnms(A, B, C) },
            { "fcgt", spu_fcgt(a, b), g7_fcgt(A, B) },
            { "frsqest", spu_frsqest(a), g7_frsqest(A) },
            { "fi", spu_fi(a, b), g7_fi(A, B) },
            { "selb", spu_selb(a, b, c), g7_selb(A, B, C) },
            { "andc", spu_andc(a, b), g7_andc(A, B) },
        };
        for (size_t k = 0; k < sizeof r / sizeof r[0]; k++) {
            u128 lo, hi;
            g7_st(&lo, g7_lo(r[k].nat)); g7_st(&hi, g7_hi(r[k].nat));
            for (int i = 0; i < 4; i++)
                if (words_differ(r[k].ref._u32[i], lo._u32[i]) || words_differ(r[k].ref._u32[i], hi._u32[i])) {
                    printf("op %s lane %d: a %08X b %08X c %08X -> helper %08X, ours %08X/%08X\n", r[k].name, i,
                           a._u32[i], b._u32[i], c._u32[i], r[k].ref._u32[i], lo._u32[i], hi._u32[i]);
                    bad++;
                    break;
                }
        }
    }
    printf("op tests: %ld vectors, %d wrong\n", n, bad);
    return bad;
}

#include <time.h>
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

/* TIME=1: ns per light pass, lifted against native, game-like states with separate arrays, n lights */
static void timing(uint32_t n)
{
    spu_context *a = new_ctx(), *b = new_ctx();
    fill_ls(a, 0);
    setup_7bb4(a, 0, n);
    a->gpr[99]._u32[0] = 0x20000; a->gpr[97]._u32[0] = 0x21000; a->gpr[98]._u32[0] = 0x22000;
    a->gpr[23]._u32[0] = 0x24000; a->gpr[29]._u32[0] = 0x28000;
    if (getenv("WORDSEL"))   /* whole-word shuffle controls: the fast path's case */
        for (int i = 0; i < 4; i++) {
            a->gpr[64]._u32[i] = 0x00010203u + 0x04040404u * (uint32_t)i;
            a->gpr[104]._u32[i] = 0x10111213u + 0x04040404u * (uint32_t)((i + 1) % 4);
            a->gpr[9]._u32[i] = a->gpr[64]._u32[i];
        }
    static u128 g0[128];
    memcpy(g0, a->gpr, sizeof g0);
    memcpy(b->ls, a->ls, SPU_LS_SIZE);
    const int reps = 200000;
    for (int pass = 0; pass < 2; pass++) {
        double t0 = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); ref_00007BB4(a); }
        double t1 = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(b->gpr, g0, sizeof g0); gowa_73E0_7bb4(b); }
        double t2 = now_ns();
        for (int i = 0; i < reps; i++) { memcpy(a->gpr, g0, sizeof g0); }
        double t3 = now_ns();
        const double cp = (t3 - t2) / reps;
        if (pass)
            printf("7BB4, %u lights: lifted %.1f ns a call (%.1f a light), native%s %.1f ns (%.1f a light)\n", n,
                   (t1 - t0) / reps - cp, ((t1 - t0) / reps - cp) / n, g_edge_fast ? " (fast)" : " (exact)",
                   (t2 - t1) / reps - cp, ((t2 - t1) / reps - cp) / n);
    }
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 20000;
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    if (getenv("TIME")) {
        for (int f = 0; f < 2; f++) {
            g_edge_fast = f;
            timing(1); timing(2); timing(4); timing(8);
        }
        return 0;
    }
    if (getenv("EXACT"))
        g_edge_fast = 0;
    if (op_tests(200000))
        return 1;
    spu_context *a = new_ctx(), *b = new_ctx();
    long fails[2] = { 0, 0 }, declined[2] = { 0, 0 }, iters[2] = { 0, 0 }, planted[2] = { 0, 0 };
    const int fast0 = g_edge_fast;
    for (long t = 0; t < trials; t++) {
        for (int which = 0; which < 2; which++) {
            const int adv = (int)(t & 1);
            const uint32_t n = 1u + ((rnd() % 8 == 0) ? rnd() % 40 : rnd() % 8);
            if (which == 0) setup_7bb4(a, adv, n); else setup_7ed8(a, adv, n);
            if (t % 64 == 0 || which == 0) fill_ls(a, adv);
            memcpy(b->gpr, a->gpr, sizeof a->gpr);
            memcpy(b->ls, a->ls, SPU_LS_SIZE);
            static u128 g0[128];
            static uint8_t ls0[SPU_LS_SIZE];
            memcpy(g0, a->gpr, sizeof g0);
            memcpy(ls0, a->ls, SPU_LS_SIZE);
            if (adv && rnd() % 4 == 0) {
                /* a planted non-finite word: the fast path on must leave what the exact path alone leaves */
                plant(a, which, n);
                memcpy(b->gpr, a->gpr, sizeof a->gpr);
                memcpy(b->ls, a->ls, SPU_LS_SIZE);
                g_edge_fast = 0;
                const int r0 = which == 0 ? gowa_73E0_7bb4(a) : gowa_73E0_7ed8(a);
                g_edge_fast = 1;
                const int r1 = which == 0 ? gowa_73E0_7bb4(b) : gowa_73E0_7ed8(b);
                planted[which]++;
                if (r0 != r1 || memcmp(a->gpr, b->gpr, sizeof a->gpr) || memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
                    printf("%s trial %ld (n %u): planted non-finite word: fast on and off differ (r %d/%d)\n",
                           which == 0 ? "7BB4" : "7ED8", t, n, r0, r1);
                    if (++fails[which] > 6) { printf("stopping\n"); return 1; }
                }
                memcpy(a->ls, b->ls, SPU_LS_SIZE);
                continue;
            }
            if (which == 0) ref_00007BB4(a); else ref_00007ED8(a);
            const int r = which == 0 ? gowa_73E0_7bb4(b) : gowa_73E0_7ed8(b);
            if (r && getenv("BISECT") && compare("", t, adv, n, a, b) > 0) {
                /* the first pass count at which they part, and what parts first */
                int found = 0;
                for (uint32_t k = 1; k <= n && !found; k++) {
                    memcpy(a->gpr, g0, sizeof g0); memcpy(a->ls, ls0, SPU_LS_SIZE);
                    memcpy(b->gpr, g0, sizeof g0); memcpy(b->ls, ls0, SPU_LS_SIZE);
                    const int cnt = which == 0 ? 83 : 83;
                    a->gpr[cnt]._u32[0] = (which == 0 ? g0[46]._u32[0] : g0[32]._u32[0]) + k;
                    b->gpr[cnt]._u32[0] = a->gpr[cnt]._u32[0];
                    if (which == 0) ref_00007BB4(a); else ref_00007ED8(a);
                    if (which == 0) gowa_73E0_7bb4(b); else gowa_73E0_7ed8(b);
                    const long before = s_nan_only;
                    if (compare(which == 0 ? "7BB4 bisect" : "7ED8 bisect", t, adv, k, a, b)) {
                        found = 1;
                        printf("  parts at pass %u of %u; the start state (hex, lanes 0-3):\n", k, n);
                        for (int rr = 0; rr < 128; rr++)
                            printf("  r%-3d %08X %08X %08X %08X%s", rr, g0[rr]._u32[0], g0[rr]._u32[1], g0[rr]._u32[2],
                                   g0[rr]._u32[3], (rr % 2) ? "\n" : "");
                    }
                    s_nan_only = before;
                }
                return 1;
            }
            if (!r) { declined[which]++; continue; }
            iters[which] += n;
            if (compare(which == 0 ? "7BB4" : "7ED8", t, adv, n, a, b)) {
                if (++fails[which] > 6) { printf("stopping\n"); return 1; }
            }
            /* the next trial starts from this state's local store (so stores land on earlier results too) */
            memcpy(a->ls, b->ls, SPU_LS_SIZE);
        }
    }
    (void)fast0;
    printf("7BB4: %ld trials, %ld passes, %ld wrong, %ld declined, %ld planted\n", trials, iters[0], fails[0], declined[0],
           planted[0]);
    printf("7ED8: %ld trials, %ld passes, %ld wrong, %ld declined, %ld planted\n", trials, iters[1], fails[1], declined[1],
           planted[1]);
    printf("NaN words equal but for the payload: %ld\n", s_nan_only);
    printf("fast path: 7BB4 %ld done, %ld declined, %ld redone; 7ED8 %ld done, %ld declined, %ld redone\n",
           g7_cnt_fast[0], g7_cnt_declined[0], g7_cnt_redone[0], g7_cnt_fast[1], g7_cnt_declined[1], g7_cnt_redone[1]);
    return (fails[0] || fails[1]) ? 1 : 0;
}
