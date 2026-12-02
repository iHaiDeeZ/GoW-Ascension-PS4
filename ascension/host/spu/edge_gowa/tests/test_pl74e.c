/* v00.37: plugin 0x74EF90's loop, ours (edge_gowa/pl74e_rapido.h: the selection precomputed, positions two at a time)
 * against otavix's (edge_otavix/pl_0074EF90.h, the one the game ran until now, checked against the lift by their oracle
 * on recorded calls and by our console check build), from the same states: the whole local store and the registers
 * the original's epilogue sets (r1, r3, r80-r88, r126) must be the same. States as their checks require (the
 * prologue's constants), the rest random: n pairs 1-300, random input words (all 16 selectors of both vectors, every
 * 10-bit field value, random u16 positions), a random 256-byte selection table (every shufb control form: 0x80, 0xC0,
 * 0xE0 bytes, the high half, entries 12-15 past the twelve patterns), shifts 8-31 and biases; planted: fields 0, 1023,
 * 512, 511, selectors 12-15, u = 0 (a field pair on the circle), a table touching an output (ours must decline: theirs
 * then runs). TIME=1: ns a call for both.
 *     bash run_pl74e.sh [trials] */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
#include "edge_gowa/pl74e_rapido.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_ch_fast, g_spu_iojrn_ever, g_spu_drain_split;
uint32_t g_spu_depth_max;
int g_edge_mode = 1;
uint64_t g_edge_off[EDGE_HOOK_MAX / 64];
edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
void edge_hook_name(int id, const char* name) { (void)id; (void)name; }

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }
static void set4(u128* r, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { r->_u32[0] = a; r->_u32[1] = b; r->_u32[2] = c; r->_u32[3] = d; }

/* a state their checks take: n pairs, the input at ent, the outputs pb / v1 / v2, the table at tab */
static void make_state(spu_context* c, uint32_t n, uint32_t ent, uint32_t pb, uint32_t tab, int plant)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) { const uint32_t w = rnd() << 16 ^ rnd(); memcpy(ls + a, &w, 4); }
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd() << 16 ^ rnd();
    const uint32_t v1 = pb + 32u * n, v2 = v1 + 32u * n;
    /* the input: 12 bytes a vertex (3 x u16 position, 48 bits of two vectors), planted fields and selectors */
    for (uint32_t i = 0; i < 2u * n; i++) {
        uint8_t* r = ls + ent + 12u * i + 6u;
        if (plant && (i % 3u) == 0) {
            static const uint32_t fv[6] = { 0, 1023, 512, 511, 1, 1022 };
            const uint64_t a1 = fv[rnd() % 6], b1 = fv[rnd() % 6], a2 = fv[rnd() % 6], b2 = fv[rnd() % 6];
            const uint64_t s1 = 12u + rnd() % 4u, s2 = rnd() % 16u;
            const uint64_t bits = a1 << 38 | b1 << 28 | s1 << 24 | a2 << 14 | b2 << 4 | s2;
            for (int k = 0; k < 6; k++) r[k] = (uint8_t)(bits >> (40 - 8 * k));
        }
    }
    /* the registers their checks look at (the prologue's constants), the streams */
    const uint32_t off = 0u - 32u * n;
    splat(&c->gpr[35], off);
    set4(&c->gpr[33], 0xFFFFFFD0u, 0xFFFFFFB7u, 0, 0); set4(&c->gpr[36], 0xFFFFFFF0u, 0xFFFFFFE0u, 0xFFFFFFD0u, 0xFFFFFFB7u);
    set4(&c->gpr[37], 0xFFFFFFE0u, 0xFFFFFFD0u, 0xFFFFFFB7u, 0); set4(&c->gpr[60], 0xFFFFFFB7u, 0, 0, 0);
    set4(&c->gpr[55], 0xFFFFFFFCu, 0xFFFFFFFAu, 0xFFFFFFFCu, 0); set4(&c->gpr[64], 0, 0xFFFFFFFFu, 0, 0xFFFFFFFFu);
    set4(&c->gpr[84], 0x700u, 0x506u, 0x607u, 0); set4(&c->gpr[85], 0xB00u, 0x90Au, 0xA0Bu, 0);
    set4(&c->gpr[86], 0x400u, 0x203u, 0x304u, 0); set4(&c->gpr[87], 0x800u, 0x607u, 0x708u, 0);
    set4(&c->gpr[82], 0x04050607u, 0x08090A0Bu, 0x14151617u, 0x18191A1Bu);
    set4(&c->gpr[83], 0x0C0D0E0Fu, 0x10111213u, 0x14151617u, 0xC0C0C0C0u);
    set4(&c->gpr[34], 0x00010203u, 0x04050607u, 0x08090A0Bu, 0xC0C0C0C0u);
    set4(&c->gpr[70], 0x08080808u, 0x08080808u, 0x08080808u, 0); set4(&c->gpr[41], 0x7FFFFFFFu, 0x7FFFFFFFu, 0x7FFFFFFFu, 0);
    set4(&c->gpr[43], 0x80000000u, 0x80000000u, 0x80000000u, 0xFFFFFFFFu);
    splat(&c->gpr[72], 0x46352E7Cu); splat(&c->gpr[71], 0xC6353150u);
    set4(&c->gpr[68], 0xFFFFu, 0xFFFFu, 0xFFFFu, 0); set4(&c->gpr[42], 0, 0, 0, 0x0C0D0E0Fu);
    splat(&c->gpr[73], 0x3F800000u); set4(&c->gpr[77], 0, 0, 0, 0x3F800000u); set4(&c->gpr[81], 0, 0, 0, 0xFFFFFFFFu);
    static const int zeros[] = { 39, 56, 50, 51, 52, 57, 58, 59 };
    for (unsigned i = 0; i < sizeof zeros / sizeof zeros[0]; i++) splat(&c->gpr[zeros[i]], 0);
    for (int k = 0; k < 3; k++) {
        const uint32_t s = 8u + rnd() % 24u;
        c->gpr[67]._u32[k] = s; c->gpr[66]._u32[k] = s - 32u;
        c->gpr[63]._u32[k] = (uint32_t)((int32_t)(rnd() % 0x20000u) - 0x10000);
    }
    c->gpr[67]._u32[3] = c->gpr[66]._u32[3] = c->gpr[63]._u32[3] = 0;
    splat(&c->gpr[44], ent + 48u);
    splat(&c->gpr[78], v1); splat(&c->gpr[65], v2); splat(&c->gpr[69], v2 + 32u * n);
    splat(&c->gpr[74], v1 + 16u); splat(&c->gpr[75], v2 + 16u);
    splat(&c->gpr[49], tab);
    c->gpr[1]._u32[0] = 0x3F000u;
    if (plant) {   /* table entries with the special control bytes, and the high half */
        static const uint8_t sp[6] = { 0x80, 0xC0, 0xE0, 0x9F, 0xDF, 0xFF };
        for (int k = 0; k < 24; k++) ls[tab + rnd() % 256u] = sp[rnd() % 6];
    }
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 3000;
    const int timing = getenv("TIME") != NULL;
    spu_context* a = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* b = (spu_context*)calloc(1, sizeof(spu_context));
    if (!a || !b) return 2;
    a->ls = a->ls_store; b->ls = b->ls_store;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);   /* the SPU threads' float mode */
    long bad = 0, ours = 0, declined = 0, theirs_declined = 0, vecs = 0;
    double t_theirs = 0, t_ours = 0;
    long calls_t = 0;
    for (long t = 0; t < trials && bad < 8; t++) {
        const uint32_t n = 1u + rnd() % 300u;
        const uint32_t ent = 0x08000u + 16u * (rnd() % 64u);
        const uint32_t pb = 0x18000u + 16u * (rnd() % 64u);
        const int touch = t % 50 == 49;   /* the table on an output stream: ours declines */
        const uint32_t tab = touch ? pb + 32u * n + 16u * (rnd() % (4u * n)) : 0x38000u + 16u * (rnd() % 64u);
        make_state(a, n, ent, pb, tab & ~15u, (t & 1) != 0);
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        memcpy(b->gpr, a->gpr, sizeof a->gpr);
        const int ra = pl_0074EF90_nativo(a);
        const int rb = pl74e_r_nativo(b);
        if (!ra) { theirs_declined++; continue; }
        if (!rb) {
            declined++;
            if (!touch) { printf("trial %ld: ours declined a state theirs took\n", t); bad++; }
            continue;
        }
        if (touch) { printf("trial %ld: ours took a table on an output stream\n", t); bad++; }
        ours++;
        vecs += 4u * n;
        long d = -1;
        for (uint32_t x = 0; x < SPU_LS_SIZE; x++) if (a->ls[x] != b->ls[x]) { d = x; break; }
        int regs = memcmp(&a->gpr[1], &b->gpr[1], 16) || memcmp(&a->gpr[3], &b->gpr[3], 16) ||
                   memcmp(&a->gpr[80], &b->gpr[80], 9 * 16) || memcmp(&a->gpr[126], &b->gpr[126], 16);
        if (d >= 0 || regs) {
            printf("trial %ld (n %u): differs: local store at %05lX%s\n", t, n, d, regs ? ", registers" : ""); bad++;
        }
        if (timing && !touch && (t % 10) == 0) {
            /* the same state, warm, 200 calls each (the registers put back before each: the epilogue moves r1); the
             * twelve patterns as the game has them, the same bytes call after call (the cache's case) */
            make_state(a, n, ent, pb, tab & ~15u, 0);
            for (uint32_t k = 0; k < 192u; k++) a->ls[(tab & ~15u) + k] = (uint8_t)(k * 37u + 11u);
            static u128 g0[128];
            memcpy(g0, a->gpr, sizeof g0);
            struct timespec s0, s1;
            for (int which = 0; which < 2; which++) {
                for (int rep = -5; rep < 200; rep++) {
                    if (rep == 0) clock_gettime(CLOCK_MONOTONIC, &s0);
                    memcpy(a->gpr, g0, sizeof g0);
                    (void)(which ? pl74e_r_nativo(a) : pl_0074EF90_nativo(a));
                }
                clock_gettime(CLOCK_MONOTONIC, &s1);
                const double ns = (s1.tv_sec - s0.tv_sec) * 1e9 + (s1.tv_nsec - s0.tv_nsec);
                if (which) t_ours += ns; else t_theirs += ns;
            }
            calls_t += 200L * n;
        }
    }
    _mm_setcsr(csr);
    printf("%ld trials: %ld calls compared (%ld vectors made), ours declined %ld (all with the table on an output), theirs "
           "declined %ld; differences: %ld\n", trials, ours, vecs, declined, theirs_declined, bad);
    if (timing && calls_t)
        printf("time a pair (2 vertexes): theirs %.1f ns, ours %.1f ns (%.2fx)\n", t_theirs / calls_t, t_ours / calls_t,
               t_theirs / (t_ours > 0 ? t_ours : 1));
    return bad ? 1 : 0;
}
