/* EDGE's binormal stage on the GPU (v00.36, GOWA_EDGE_GPU_BIN; host/spu/edge_gpu_light.c): the lifted 0xA880 (its
 * loop A950 with otavix's native, the hook A880/GPU at loc_0000A928) and the lifted lighting stage 0x73E0 of the EDGE
 * module as the game builds it (gen_hooked.py: every hook of tools/edge_hooks.py), in the SPU float mode, on
 * synthetic lit jobs; run_gpu_bin.sh builds it. Each trial, from the same local store and registers:
 *   REF   bin off, mode 0: 0xA880 makes S (the eighth array), 0x73E0 lights on the SPU: the truth;
 *   SKIP  bin on, mode 2: 0xA880 returns as before (r0 r1 r3 r80-r127, the local store but the eighth array, which it
 *         no longer writes) and notes the job; 0x73E0's hook takes it: id 27 = the tangent (every vertex out), the mark,
 *         the record with EGL_FLAG_BIN that the renderer's lookup returns; the pass's C reference (gpu_light_ref.h:
 *         egl_bin_s from the normal through the output piece's I16N and the renderer's reading, then egl_light_vertex)
 *         against the truth, as F16 units (the measurement), beside two variants (the normal exact; the normal as the
 *         renderer read it, not at its bucket's middle) and the alternative of v00.31's test (S from the packed normal and
 *         packed tangent, no tangent in id 27);
 *   LATE  bin on, mode 2, the job skipped at 0xA880, then not taken at 0x73E0 (the renderer not ready; the mode switched
 *         to 0 meanwhile): S made at 0x73E0's hook, the stage on the SPU: the whole local store, r0 r1 r80-r127 and the
 *         exit as REF's, bit for bit;
 *   KEEP  skipped, then taken without the tangent (the tangent's array not 0xA880's): S made at the hook, id 27 = S as
 *         mode 2 without bin leaves it;
 *   STALE a job skipped and never lit, then the next job with the hook switched off (0xA880 makes S) and not taken: the
 *         note is not its own, nothing is made, the state is REF's of that job;
 *   EXACT every 5th trial the normals and tangents are random words (any exponent, zeros, denormals, exponent 255):
 *         LATE's S must still be the lift's, with otavix's native at A950 and without it.
 * Exit 0 when every structural check holds. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_gowa/gpu_light_ref.h"

/* ---- the SPU runtime, as much as 0xA880, 0x73E0 and what they call use ---- */
SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_ch_fast, g_spu_iojrn_ever, g_spu_drain_split;
uint32_t g_spu_depth_max;
const struct spu_iojrn_ops* spu_iojrn_tls(void) { return NULL; }
void spu_drain_call(spu_context* ctx, uint32_t ret)
{
    while (g_spu_trampoline_fn) {
        void (*f)(spu_context*) = g_spu_trampoline_fn;
        g_spu_trampoline_fn = NULL;
        f(ctx);
    }
    if ((ctx->pc & SPU_LS_MASK) != (ret & SPU_LS_MASK)) {
        fprintf(stderr, "drain: pc %05X, the return was to %05X\n", ctx->pc & SPU_LS_MASK, ret & SPU_LS_MASK);
        exit(3);
    }
}
void spu_indirect_branch(spu_context* ctx) { fprintf(stderr, "indirect branch to %05X\n", ctx->pc); exit(3); }
u128 spu_rdch(spu_context* ctx, uint32_t ch) { (void)ctx; fprintf(stderr, "rdch %u\n", ch); exit(3); }
void spu_wrch(spu_context* ctx, uint32_t ch, u128 v) { (void)ctx; (void)v; fprintf(stderr, "wrch %u\n", ch); exit(3); }
void spu_stop(spu_context* ctx) { fprintf(stderr, "stop at %05X\n", ctx->pc); exit(3); }
void spu_halt(spu_context* ctx) { fprintf(stderr, "halt at %05X\n", ctx->pc); exit(3); }
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }

/* ---- the renderer's side ---- */
volatile int g_ld_eg_want;
volatile int g_ld_eg_ready = 1;
volatile int g_ld_eg_diag;
volatile int g_ld_eg_bin_want;
volatile int g_ld_eg_bin_ready = 1;
int (*volatile g_ld_eg_lookup)(const unsigned char* v0, void* out, unsigned cap);
void rsx_eg_report(char* out, size_t size) { if (size) out[0] = 0; }

void edge_gpu_light_lab(const char* arg, char* out, size_t size);
void edge_native_lab(const char* arg, char* out, size_t size);
extern void jobmod_7868e9b847d1_e6D98_spu_func_0000A880(spu_context* ctx);
extern void jobmod_7868e9b847d1_e6D98_spu_func_000073E0(spu_context* ctx);

/* ---- the job ---- */
#define CTX 0x107A0u
#define A_ID1 0x12000u
#define A_ID3 0x14000u
#define A_ID4 0x16000u
#define A_27 0x18000u
#define A_28 0x1A000u
#define A_29 0x1C000u
#define A_30 0x1E000u
#define A_8TH 0x20000u
#define A_IDX 0x22000u
#define A_SET 0x24000u
#define A_SCR 0x26000u
#define A_T2 0x28000u        /* KEEP: another array with the tangent's bytes */
#define STACK 0x3F000u
#define LINK_A880 0x54F8u
#define LINK_73E0 0x55C0u
#define MAXV 512u

static uint64_t s_rng = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frange(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static void wr32(uint8_t* ls, uint32_t a, uint32_t v) { ls[a] = (uint8_t)(v >> 24); ls[a + 1] = (uint8_t)(v >> 16); ls[a + 2] = (uint8_t)(v >> 8); ls[a + 3] = (uint8_t)v; }
static uint32_t rd32(const uint8_t* ls, uint32_t a) { return ((uint32_t)ls[a] << 24) | ((uint32_t)ls[a + 1] << 16) | ((uint32_t)ls[a + 2] << 8) | ls[a + 3]; }
static void wrf(uint8_t* ls, uint32_t a, float f) { wr32(ls, a, egl_u(f)); }
static float rdf(const uint8_t* ls, uint32_t a) { return egl_f(rd32(ls, a)); }
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }

static void unit(float v[3])
{
    float l;
    do {
        v[0] = frange(-1, 1); v[1] = frange(-1, 1); v[2] = frange(-1, 1);
        l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    } while (l < 0.05f || l > 1.0f);
    l = 1.0f / sqrtf(l);
    v[0] *= l; v[1] *= l; v[2] *= l;
}

typedef struct {
    uint32_t n, nv, nidx, n0, n1, n2, flags, inten, wild;
    float pos[MAXV][3];
    uint32_t nrm[MAXV][4], tan[MAXV][4];         /* the words of id 3 and id 4 (wild: any bits) */
    float lp[64][4], lc[64][4], ld[64][4];
    uint16_t idx[3 * 1024];
    uint8_t used[MAXV];
} job_t;

/* a game-like lit job; wild: the normals and tangents any 32-bit words (the exactness of the made S) */
static void make_job(job_t* j, long trial, int wild)
{
    memset(j, 0, sizeof *j);
    j->wild = (uint32_t)wild;
    j->n = 8u + rnd() % (MAXV - 8u);
    if (trial % 7 == 0) j->n = 1u + rnd() % 24u;
    j->nv = (j->n + 7u) & ~7u;
    const float cx = frange(-200, 200), cy = frange(-20, 20), cz = frange(-200, 200), sz = frange(0.5f, 12.0f);
    for (uint32_t v = 0; v < j->n; v++) {
        j->pos[v][0] = cx + frange(-sz, sz); j->pos[v][1] = cy + frange(-sz, sz); j->pos[v][2] = cz + frange(-sz, sz);
        if (wild) {
            for (int k = 0; k < 4; k++) {
                uint32_t w = rnd() << 16 ^ rnd();
                const uint32_t r = rnd() % 16u;
                if (r == 0) w &= 0x807FFFFFu;                  /* zero exponent: denormals and zeros */
                else if (r == 1) w |= 0x7F800000u;             /* exponent 255: an SPU number */
                else if (r == 2) w = 0;
                else if (r < 8) w = (w & 0x80FFFFFFu) | ((uint32_t)(120 + rnd() % 10) << 23);   /* near one */
                j->nrm[v][k] = w;
                j->tan[v][k] = (rnd() % 4 == 0) ? w ^ (rnd() & 0x8000FFFFu) : (rnd() << 16 ^ rnd());
            }
            continue;
        }
        float nn[3], t[3];
        unit(nn);
        for (int k = 0; k < 3; k++) j->nrm[v][k] = egl_u(nn[k]);
        j->nrm[v][3] = egl_u((rnd() & 1) ? 1.0f : -1.0f);
        unit(t);   /* the tangent: t's part square to the normal, mostly; now and then only roughly */
        const float d = t[0] * nn[0] + t[1] * nn[1] + t[2] * nn[2];
        const float keep = (rnd() % 8 == 0) ? 0.9f : 1.0f;
        for (int k = 0; k < 3; k++) t[k] -= keep * d * nn[k];
        float l = t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
        if (l < 1e-6f) { t[0] = nn[1]; t[1] = -nn[0]; t[2] = 0; l = t[0] * t[0] + t[1] * t[1]; }
        l = 1.0f / sqrtf(l);
        for (int k = 0; k < 3; k++) j->tan[v][k] = egl_u(t[k] * l);
        j->tan[v][3] = 0;
    }
    /* the culled index list over a part of the vertexes */
    const uint32_t keep = 1u + rnd() % 100u;
    uint32_t pool[MAXV], np = 0;
    for (uint32_t v = 0; v < j->n; v++) if (rnd() % 100u < keep || np < 3) pool[np++] = v;
    const uint32_t ntri = 1u + rnd() % (np < 340u ? np : 340u);
    for (uint32_t t = 0; t < ntri; t++)
        for (int k = 0; k < 3; k++) {
            const uint32_t v = pool[rnd() % np];
            j->idx[j->nidx++] = (uint16_t)v;
            j->used[v] = 1;
        }
    /* the light set: at most 64, of them at most 50 directional and spot (what the pass and the skip take) */
    do {
        j->n0 = rnd() % 4u; j->n1 = rnd() % 13u; j->n2 = rnd() % 5u;
        if (trial % 11 == 0) { j->n0 = rnd() % 8u; j->n1 = rnd() % 20u; j->n2 = rnd() % 8u; }
        if (trial % 13 == 0) { j->n0 = rnd() % 10u; j->n1 = 20u + rnd() % 31u; j->n2 = rnd() % 15u; }
    } while (j->n0 + j->n1 + j->n2 > 64u || j->n0 + j->n1 > 50u);
    const uint32_t nl = j->n0 + j->n1 + j->n2;
    for (uint32_t i = 0; i < nl; i++) {
        const float reach = frange(2.0f, 120.0f);
        j->lp[i][0] = cx + frange(-reach, reach); j->lp[i][1] = cy + frange(-reach, reach); j->lp[i][2] = cz + frange(-reach, reach);
        j->lp[i][3] = 1.0f / frange(3.0f, 150.0f);
        j->lc[i][0] = frange(0.0f, 3.0f); j->lc[i][1] = frange(0.0f, 3.0f); j->lc[i][2] = frange(0.0f, 3.0f);
        j->lc[i][3] = frange(-1.0f, 1.5f);
        if (rnd() % 16 == 0) j->lc[i][3] = 0.0f;
        unit(j->ld[i]);
        j->ld[i][3] = 0.0f;
    }
    j->flags = (rnd() & 1) ? 0x100u : 0u;
    j->inten = 64u + rnd() % 192u;
}

/* the job as the stage driver has it when it calls 0xA880: the context (the attribute list 1 3 4, the arrays, the
 * normal and tangent at c + 0x64 / 0x68, no binormal stream at c + 0x60), the registers (r3 c, r4 the count; the
 * driver's r86 flags, r87 no attribute 20, r89 the count, r92 the light set), the rest of the store random */
static void load_job(spu_context* c, const job_t* j, const uint8_t* image, uint32_t image_size)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) wr32(ls, a, rnd());
    memcpy(ls + 0x4000, image, image_size);
    for (uint32_t v = 0; v < j->nv; v++) {
        const int live = v < j->n;
        for (int k = 0; k < 3; k++) wrf(ls, A_ID1 + 16 * v + 4 * k, live ? j->pos[v][k] : 0.0f);
        wrf(ls, A_ID1 + 16 * v + 12, 1.0f);
        for (int k = 0; k < 4; k++) wr32(ls, A_ID3 + 16 * v + 4 * k, live ? j->nrm[v][k] : 0u);
        for (int k = 0; k < 4; k++) wr32(ls, A_ID4 + 16 * v + 4 * k, live ? j->tan[v][k] : 0u);
    }
    for (uint32_t i = 0; i < j->nidx; i++) { ls[A_IDX + 2 * i] = (uint8_t)(j->idx[i] >> 8); ls[A_IDX + 2 * i + 1] = (uint8_t)j->idx[i]; }
    const uint32_t nl = j->n0 + j->n1 + j->n2, o0 = 0x90, o1 = 0x90 + 16 * nl, o2 = 0x90 + 32 * nl, o3 = 0x90 + 48 * nl;
    memset(ls + A_SET, 0, 0x90);
    wr32(ls, A_SET, o0); wr32(ls, A_SET + 4, o1); wr32(ls, A_SET + 8, o2); wr32(ls, A_SET + 12, o3);
    wr32(ls, A_SET + 0x10, j->n0); wr32(ls, A_SET + 0x14, j->n1); wr32(ls, A_SET + 0x18, j->n2);
    wr32(ls, A_SET + 0x20, nl); wr32(ls, A_SET + 0x24, 1); wr32(ls, A_SET + 0x28, nl);
    for (uint32_t i = 0; i < nl; i++)
        for (int k = 0; k < 4; k++) {
            wrf(ls, A_SET + o0 + 16 * i + 4 * k, j->lp[i][k]);
            wrf(ls, A_SET + o1 + 16 * i + 4 * k, j->lc[i][k]);
            wrf(ls, A_SET + o2 + 16 * i + 4 * k, j->ld[i][k]);
        }
    for (uint32_t i = 0; i < ((nl + 15u) & ~15u); i++) ls[A_SET + o3 + i] = 0;
    /* the context */
    memset(ls + CTX, 0, 0x10);
    ls[CTX] = 0x87;
    const uint32_t arr[8] = { A_ID1, A_ID3, A_ID4, A_27, A_28, A_29, A_30, A_8TH };
    for (int k = 0; k < 8; k++) wr32(ls, CTX + 0x10 + 4 * k, arr[k]);
    static const uint8_t ids[16] = { 1, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    memcpy(ls + CTX + 0x160, ids, 16);
    wr32(ls, CTX + 0x50, A_IDX); wr32(ls, CTX + 0x54, 0); wr32(ls, CTX + 0x58, A_SCR); wr32(ls, CTX + 0x5C, A_ID1);
    wr32(ls, CTX + 0x60, 0); wr32(ls, CTX + 0x64, A_ID3); wr32(ls, CTX + 0x68, A_ID4); wr32(ls, CTX + 0x6C, 0);
    ls[CTX + 0x190] = (uint8_t)(j->nidx >> 8); ls[CTX + 0x191] = (uint8_t)j->nidx;
    /* the registers */
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd();
    splat(&c->gpr[0], LINK_A880);
    c->gpr[1]._u32[0] = STACK; c->gpr[1]._u32[1] = 0x3000; c->gpr[1]._u32[2] = 0; c->gpr[1]._u32[3] = 0;
    splat(&c->gpr[3], CTX); splat(&c->gpr[4], j->n);
    splat(&c->gpr[86], j->flags); splat(&c->gpr[87], 0); splat(&c->gpr[89], j->n); splat(&c->gpr[92], A_SET);
    c->pc = 0x54F0; c->host_depth = 0; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
}

/* between 0xA880 and 0x73E0: the four lighting ids registered (BFA8, BEE0) and 0x73E0's arguments */
static void to_73e0(spu_context* c, const job_t* j)
{
    static const uint8_t ids[8] = { 1, 3, 4, 27, 28, 29, 30, 0 };
    memcpy(c->ls + CTX + 0x160, ids, 8);
    const uint32_t a8 = c->gpr[3]._u32[0];   /* 0xA880's result */
    splat(&c->gpr[0], LINK_73E0);
    c->gpr[1]._u32[0] = STACK;
    splat(&c->gpr[3], CTX); splat(&c->gpr[4], A_27); splat(&c->gpr[5], A_28); splat(&c->gpr[6], A_29);
    splat(&c->gpr[7], A_30); splat(&c->gpr[8], 0); splat(&c->gpr[9], A_ID1); splat(&c->gpr[10], a8);
    splat(&c->gpr[11], j->n); splat(&c->gpr[12], A_SET); splat(&c->gpr[13], j->flags);
    splat(&c->gpr[14], egl_u((float)j->inten / 255.0f));
    c->pc = 0x5570;
}

static void call_fn(spu_context* c, void (*fn)(spu_context*), uint32_t link)
{
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);   /* the SPU threads' float mode */
    const int32_t si = (int32_t)c->image_id;
    c->host_depth++;
    fn(c);
    SPU_CALL_END(c, link, si);
    _mm_setcsr(csr);
}

/* the record as the SPU side makes it (the colour times the intensity under the SPU's rounding) */
static void make_rec(const job_t* j, egl_rec* r, uint32_t extra_flags)
{
    memset(r, 0, sizeof *r);
    r->n0 = j->n0; r->n1 = j->n1; r->n2 = j->n2; r->flags = j->flags | extra_flags;
    volatile float in = (float)j->inten / 255.0f;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    for (uint32_t i = 0; i < j->n0 + j->n1 + j->n2; i++)
        for (int k = 0; k < 4; k++) {
            r->light[i][0][k] = j->lp[i][k];
            r->light[i][1][k] = (j->lc[i][k] == 0.0f || in == 0.0f) ? 0.0f : j->lc[i][k] * in;
            r->light[i][2][k] = j->ld[i][k];
        }
    _mm_setcsr(csr);
}

/* v00.31's alternative (no tangent in id 27): S from the packed normal and the packed tangent */
static float rzf(double d)
{
    float f = (float)d;
    if ((double)f != d && fabs((double)f) > fabs(d)) f = nextafterf(f, 0.0f);
    return f;
}
static float packed_t(float x, int z)
{
    const double t = (double)rzf(z ? (double)x * 0.9990234375 - 0.0009765625 : (double)x * 0.99951171875 - 0.00048828125) * 2147483648.0;
    const int32_t s = t >= 2147483648.0 ? INT32_MAX : t < -2147483648.0 ? INT32_MIN : (int32_t)t;
    return z ? (float)(s >> 22) / 511.0f : (float)(s >> 21) / 1023.0f;
}

typedef struct { long long units[5], vals; uint32_t maxu; double max27rel; } hist_t;
static void hist_add(hist_t* h, float ref, float spu)
{
    const uint32_t u = egl_units(ref, spu);
    h->units[u == 0 ? 0 : u == 1 ? 1 : u < 4 ? 2 : u < 16 ? 3 : 4]++;
    h->vals++;
    if (u > h->maxu) h->maxu = u;
}
static void hist_print(const char* what, const hist_t* h)
{
    const double n = h->vals ? (double)h->vals : 1.0;
    printf("%s: %lld F16 values: %.3f%% the same, %.3f%% 1 unit, %.3f%% 2-3, %.4f%% 4-15, %.4f%% 16+ (at most %u); "
           "id 27 largest relative error %.3g\n", what, h->vals, 100.0 * h->units[0] / n, 100.0 * h->units[1] / n,
           100.0 * h->units[2] / n, 100.0 * h->units[3] / n, 100.0 * h->units[4] / n, h->maxu, h->max27rel);
}

/* the pass's reference at every used vertex against the SPU's ids 27-30 (ref_ls: REF's local store after 0x73E0);
 * how: 0 the normal at its bucket's middle (the shader), 1 the normal exact, 2 the renderer's value as it is,
 * 3 v00.31's alternative (packed normal and packed tangent) */
static void compare(const job_t* j, const egl_rec* r, const uint8_t* ref_ls, const uint8_t* in_ls, int how, hist_t* h)
{
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr & ~0xE040u);   /* the GPU's arithmetic: round to nearest, no FTZ / DAZ */
    for (uint32_t v = 0; v < j->n; v++) {
        if (!j->used[v]) continue;
        float N[4], T[3], S[3], o27[3], o28[3], o29[3], o30[3];
        for (int k = 0; k < 4; k++) {
            const float x = rdf(in_ls, A_ID3 + 16 * v + 4 * k);
            const float w = egl_i16n_read(egl_i16n(x));
            N[k] = how == 1 ? x : how == 2 ? w : how == 3 ? w : egl_bin_mid(w);
        }
        for (int k = 0; k < 3; k++) T[k] = rdf(in_ls, A_ID4 + 16 * v + 4 * k);
        if (how == 3) { T[0] = packed_t(T[0], 0); T[1] = packed_t(T[1], 0); T[2] = packed_t(T[2], 1); }
        egl_bin_s(N, T, S);
        egl_light_vertex(r, j->pos[v], S, o27, o28, o29, o30);
        const float* const ref[3] = { o28, o29, o30 };
        const uint32_t arr[3] = { A_28, A_29, A_30 };
        for (int a = 0; a < 3; a++)
            for (int k = 0; k < 3; k++) hist_add(h, ref[a][k], egl_f16q(rdf(ref_ls, arr[a] + 16 * v + 4 * k)));
        for (int k = 0; k < 3; k++) {
            const float s = rdf(ref_ls, A_27 + 16 * v + 4 * k);
            const double e = fabs((double)o27[k] - s) / (fabs((double)s) > 1.0 ? fabs((double)s) : 1.0);
            if (e > h->max27rel) h->max27rel = e;
        }
    }
    _mm_setcsr(csr);
}

static int load_image(const char* path, uint8_t** img, uint32_t* size)
{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *img = (uint8_t*)malloc((size_t)n);
    *size = (uint32_t)n;
    const int ok = *img && fread(*img, 1, (size_t)n, f) == (size_t)n && n <= 0x10000;
    fclose(f);
    return ok;
}

static spu_context* s_a;
static spu_context* s_b;
static uint8_t s_ls0[SPU_LS_SIZE];
static u128 s_g0[128];
static void restart(spu_context* c)
{
    memcpy(c->ls, s_ls0, SPU_LS_SIZE);
    memcpy(c->gpr, s_g0, sizeof s_g0);
    c->pc = 0x54F0; c->host_depth = 0; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
}
/* registers that must be as REF's after a call: r0, r1, r3 (0xA880's result) and r80-r127 */
static int regs_same(const spu_context* a, const spu_context* b, int with_r3)
{
    return !memcmp(&a->gpr[0], &b->gpr[0], 32) && (!with_r3 || !memcmp(&a->gpr[3], &b->gpr[3], 16)) &&
           !memcmp(&a->gpr[80], &b->gpr[80], 48 * 16) && (a->pc & SPU_LS_MASK) == (b->pc & SPU_LS_MASK);
}
static long first_diff(const uint8_t* x, const uint8_t* y, uint32_t lo, uint32_t hi)
{
    for (uint32_t i = lo; i < hi; i++) if (x[i] != y[i]) return (long)i;
    return -1;
}

int main(int argc, char** argv)
{
    const long trials = argc > 2 ? atol(argv[2]) : 2000;
    uint8_t* image = NULL;
    uint32_t image_size = 0;
    if (argc < 2 || !load_image(argv[1], &image, &image_size)) {
        fprintf(stderr, "usage: test_gpu_bin <jobmod_7868e9b847d1_e6D98.bin (the module's image)> [trials]\n");
        return 2;
    }
    static char lab[8192];
    s_a = (spu_context*)calloc(1, sizeof(spu_context));
    s_b = (spu_context*)calloc(1, sizeof(spu_context));
    static uint8_t ref_a880[SPU_LS_SIZE], ref_end[SPU_LS_SIZE];
    static u128 refg_a880[128], refg_end[128];
    static spu_context refc;
    if (!s_a || !s_b) return 2;
    s_a->ls = s_a->ls_store;
    s_b->ls = s_b->ls_store;
    job_t* j = (job_t*)malloc(sizeof *j);
    if (!j) return 2;
    hist_t h_mid, h_exact, h_walker, h_alt;
    memset(&h_mid, 0, sizeof h_mid); memset(&h_exact, 0, sizeof h_exact);
    memset(&h_walker, 0, sizeof h_walker); memset(&h_alt, 0, sizeof h_alt);
    long bad = 0, exact_s = 0, skips = 0, takes = 0, lates = 0, keeps = 0, stales = 0, wild = 0, verts = 0, native_vs_lift = 0;
    for (long t = 0; t < trials && bad < 8; t++) {
        const int is_wild = t % 5 == 4;
        wild += is_wild;
        make_job(j, t, is_wild);
        load_job(s_a, j, image, image_size);
        memcpy(s_ls0, s_a->ls, SPU_LS_SIZE);
        memcpy(s_g0, s_a->gpr, sizeof s_g0);

        /* REF: bin off, mode 0 */
        edge_gpu_light_lab("bin 0", lab, sizeof lab);
        edge_gpu_light_lab("0", lab, sizeof lab);
        call_fn(s_a, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        memcpy(ref_a880, s_a->ls, SPU_LS_SIZE);
        memcpy(refg_a880, s_a->gpr, sizeof refg_a880);
        if (s_a->gpr[3]._u32[0] != A_8TH || (s_a->pc & SPU_LS_MASK) != LINK_A880) {
            printf("trial %ld: 0xA880 returned %05X to %05X\n", t, s_a->gpr[3]._u32[0], s_a->pc & SPU_LS_MASK); bad++; continue;
        }
        /* ...and the same with otavix's native at A950 off (the lifted loop): S the same */
        restart(s_b);
        edge_native_lab("disable A880/A950", lab, sizeof lab);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        edge_native_lab("enable A880/A950", lab, sizeof lab);
        /* (not this change's: otavix's native against the lifted loop, counted; the game runs the native, and so does
         * the S made late here, so REF is the game's) */
        if (memcmp(s_b->ls + A_8TH, ref_a880 + A_8TH, 16u * j->nv)) {
            native_vs_lift++;
            if (native_vs_lift <= 3) {
                const long d = first_diff(s_b->ls, ref_a880, A_8TH, A_8TH + 16u * j->nv);
                const uint32_t v = (uint32_t)(d - (long)A_8TH) / 16u;
                printf("trial %ld (%s): otavix's A950 native and the lifted loop differ at vertex %u: N %08X %08X %08X %08X "
                       "T %08X %08X %08X; lift %08X %08X %08X, native %08X %08X %08X\n", t, is_wild ? "any bits" : "game-like",
                       v, rd32(s_ls0, A_ID3 + 16 * v), rd32(s_ls0, A_ID3 + 16 * v + 4), rd32(s_ls0, A_ID3 + 16 * v + 8),
                       rd32(s_ls0, A_ID3 + 16 * v + 12), rd32(s_ls0, A_ID4 + 16 * v), rd32(s_ls0, A_ID4 + 16 * v + 4),
                       rd32(s_ls0, A_ID4 + 16 * v + 8), rd32(s_b->ls, A_8TH + 16 * v), rd32(s_b->ls, A_8TH + 16 * v + 4),
                       rd32(s_b->ls, A_8TH + 16 * v + 8), rd32(ref_a880, A_8TH + 16 * v), rd32(ref_a880, A_8TH + 16 * v + 4),
                       rd32(ref_a880, A_8TH + 16 * v + 8));
            }
            if (!is_wild) bad++;   /* (on game-like vectors it would be a finding for the native itself) */
        }
        to_73e0(s_a, j);
        if (!is_wild) {
            call_fn(s_a, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
            memcpy(ref_end, s_a->ls, SPU_LS_SIZE);
            memcpy(refg_end, s_a->gpr, sizeof refg_end);
            refc = *s_a;
        }

        /* SKIP: bin on, mode 2: 0xA880 as before but the eighth array, the job noted */
        edge_gpu_light_lab("2", lab, sizeof lab);
        edge_gpu_light_lab("bin 1", lab, sizeof lab);
        restart(s_b);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        skips++;
        {
            long d = first_diff(s_b->ls, ref_a880, 0, A_8TH);
            if (d < 0) d = first_diff(s_b->ls, ref_a880, A_8TH + 16u * j->nv, SPU_LS_SIZE);
            if (d >= 0) { printf("trial %ld: the skip changed the local store at %05lX\n", t, d); bad++; }
            if (memcmp(s_b->ls + A_8TH, s_ls0 + A_8TH, 16u * j->nv)) { printf("trial %ld: the skip wrote the eighth array\n", t); bad++; }
            static spu_context tmp;
            memcpy(tmp.gpr, refg_a880, sizeof refg_a880);
            tmp.pc = LINK_A880;
            if (!regs_same(s_b, &tmp, 1)) { printf("trial %ld: the skip did not return as 0xA880 does\n", t); bad++; }
        }
        if (!is_wild) {
            /* ...then 0x73E0's hook takes it with the tangent */
            to_73e0(s_b, j);
            call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
            takes++;
            if ((s_b->pc & SPU_LS_MASK) != LINK_73E0 || s_b->gpr[1]._u32[0] != STACK) {
                printf("trial %ld: mode 2 did not return as the stage does\n", t); bad++;
            }
            if (memcmp(s_b->ls + A_27, s_b->ls + A_ID4, 16u * j->nv)) { printf("trial %ld: id 27 is not the tangent\n", t); bad++; }
            uint8_t v0[54];
            memset(v0, 0, sizeof v0);
            memcpy(v0, s_b->ls + A_ID1, 12);
            memcpy(v0 + 24, s_b->ls + A_27, 12);
            for (int k = 0; k < 9; k++) {
                const uint32_t hh = egl_half(rd32(s_b->ls, (k < 3 ? A_28 : k < 6 ? A_29 : A_30) + 4u * (uint32_t)(k % 3)));
                v0[36 + 2 * k] = (uint8_t)(hh >> 8); v0[37 + 2 * k] = (uint8_t)hh;
            }
            static egl_rec got, want;
            memset(&got, 0, sizeof got);
            make_rec(j, &want, EGL_FLAG_BIN);
            const int n = g_ld_eg_lookup ? g_ld_eg_lookup(v0, &got, sizeof got) : 0;
            if (n != (int)EGL_REC_BYTES(j->n0 + j->n1 + j->n2) || memcmp(&got, &want, (size_t)n)) {
                printf("trial %ld: the lookup gave %d bytes, %s\n", t, n, n ? "not the job's record (with EGL_FLAG_BIN)" : "none");
                bad++;
            } else {
                compare(j, &got, ref_end, s_b->ls, 0, &h_mid);
                compare(j, &got, ref_end, s_b->ls, 1, &h_exact);
                compare(j, &got, ref_end, s_b->ls, 2, &h_walker);
                compare(j, &got, ref_end, s_b->ls, 3, &h_alt);
                for (uint32_t v = 0; v < j->n; v++) verts += j->used[v];
            }
        }

        /* LATE: skipped, then not taken (the renderer not ready): S made at the hook, the stage on the SPU */
        restart(s_b);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        to_73e0(s_b, j);
        if (is_wild) {
            /* only S here: 0x73E0's hook with the renderer not ready makes it before the stage; the stage itself is not
             * run on these words (the lighting's own exponent-255 answers are another question) */
            g_ld_eg_ready = 0;
            edge_gpu_light_lab("0", lab, sizeof lab);   /* mode 0: the hook only makes S and returns 0 */
            {
                const unsigned int csr = _mm_getcsr();
                _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
                extern int edge_gpu_light_73e0(spu_context* ctx);
                (void)edge_gpu_light_73e0(s_b);
                _mm_setcsr(csr);
            }
            g_ld_eg_ready = 1;
            lates++;
            if (memcmp(s_b->ls + A_8TH, ref_a880 + A_8TH, 16u * j->nv)) {
                const long d = first_diff(s_b->ls, ref_a880, A_8TH, A_8TH + 16u * j->nv);
                printf("trial %ld (any bits): S made late differs at vertex %ld\n", t, (d - (long)A_8TH) / 16); bad++;
            } else exact_s++;
            continue;
        }
        g_ld_eg_ready = 0;
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        g_ld_eg_ready = 1;
        lates++;
        if (memcmp(s_b->ls, ref_end, SPU_LS_SIZE) || !regs_same(s_b, &refc, 0)) {
            const long d = first_diff(s_b->ls, ref_end, 0, SPU_LS_SIZE);
            printf("trial %ld: skipped then not taken (not ready): not REF's state (first byte %05lX)\n", t, d); bad++;
        } else exact_s++;
        /* CHECK: mode 1 with bin on (the console's GOWA_EDGE_GPU=1 GOWA_EDGE_GPU_BIN=1): nothing skipped, the stage on
         * the SPU (REF's state), the binormal pass's reference compared beside the lighting's (the lab's check lines) */
        restart(s_b);
        edge_gpu_light_lab("1", lab, sizeof lab);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        to_73e0(s_b, j);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        edge_gpu_light_lab("2", lab, sizeof lab);
        if (memcmp(s_b->ls, ref_end, SPU_LS_SIZE) || !regs_same(s_b, &refc, 0)) {
            const long d = first_diff(s_b->ls, ref_end, 0, SPU_LS_SIZE);
            printf("trial %ld: mode 1 with bin on: not REF's state (first byte %05lX)\n", t, d); bad++;
        }
        /* LATE: skipped, then the mode switched to 0 before 0x73E0 */
        restart(s_b);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        to_73e0(s_b, j);
        edge_gpu_light_lab("0", lab, sizeof lab);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        edge_gpu_light_lab("2", lab, sizeof lab);
        lates++;
        if (memcmp(s_b->ls, ref_end, SPU_LS_SIZE) || !regs_same(s_b, &refc, 0)) {
            const long d = first_diff(s_b->ls, ref_end, 0, SPU_LS_SIZE);
            printf("trial %ld: skipped then mode 0: not REF's state (first byte %05lX)\n", t, d); bad++;
        }
        /* KEEP: skipped, then taken without the tangent (c + 0x68 names another array with the tangent's bytes): S made
         * at the hook, id 27 = S (mode 2 as before) */
        restart(s_b);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        memcpy(s_b->ls + A_T2, s_b->ls + A_ID4, 16u * j->nv);
        wr32(s_b->ls, CTX + 0x68, A_T2);
        to_73e0(s_b, j);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        keeps++;
        if (memcmp(s_b->ls + A_27, ref_a880 + A_8TH, 16u * j->nv) || memcmp(s_b->ls + A_8TH, ref_a880 + A_8TH, 16u * j->nv)) {
            printf("trial %ld: taken without the tangent: id 27 / the eighth array is not 0xA880's S\n", t); bad++;
        }
        /* STALE: this job skipped and never lit; the next (its index list elsewhere) with the hook off: 0xA880 makes
         * S, the renderer not ready: the note is not its own, nothing made, REF's state of that job */
        restart(s_b);
        call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);   /* noted, no 0x73E0 */
        {
            job_t* j2 = (job_t*)malloc(sizeof *j2);
            if (!j2) return 2;
            make_job(j2, t + 1, 0);
            load_job(s_a, j2, image, image_size);
            wr32(s_a->ls, CTX + 0x50, A_IDX + 0x800);
            memmove(s_a->ls + A_IDX + 0x800, s_a->ls + A_IDX, 2u * j2->nidx + 16u);
            memcpy(s_b->ls, s_a->ls, SPU_LS_SIZE);
            memcpy(s_b->gpr, s_a->gpr, sizeof s_g0);
            s_b->pc = s_a->pc; s_b->host_depth = 0;
            /* REF of j2 */
            edge_gpu_light_lab("bin 0", lab, sizeof lab);
            edge_gpu_light_lab("0", lab, sizeof lab);
            call_fn(s_a, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
            to_73e0(s_a, j2);
            call_fn(s_a, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
            /* j2 with bin on, mode 2, the skip hook off, the renderer not ready */
            edge_gpu_light_lab("2", lab, sizeof lab);
            edge_gpu_light_lab("bin 1", lab, sizeof lab);
            edge_native_lab("disable A880/GPU", lab, sizeof lab);
            call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
            edge_native_lab("enable A880/GPU", lab, sizeof lab);
            to_73e0(s_b, j2);
            g_ld_eg_ready = 0;
            call_fn(s_b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
            g_ld_eg_ready = 1;
            stales++;
            if (memcmp(s_b->ls, s_a->ls, SPU_LS_SIZE) || !regs_same(s_b, s_a, 0)) {
                const long d = first_diff(s_b->ls, s_a->ls, 0, SPU_LS_SIZE);
                printf("trial %ld: a stale note changed the next job (first byte %05lX)\n", t, d); bad++;
            }
            free(j2);
        }
    }
    edge_gpu_light_lab("", lab, sizeof lab);
    printf("%ld trials (%ld with any bits in the normals and tangents), %lld vertexes compared; skips %ld, taken with the "
           "tangent %ld, made late %ld (exactly the game's S and state: %ld), kept S %ld, stale notes %ld; structural "
           "failures: %ld\n", trials, wild, (long long)verts, skips, takes, lates, exact_s, keeps, stales, bad);
    printf("(otavix's A950 native against the lifted loop, not this change's: %ld trials differed, all of them with any "
           "bits in the vectors if the failures above are 0)\n", native_vs_lift);
    hist_print("the binormal pass's reference (the normal at its bucket's middle, the shader) against the SPU", &h_mid);
    hist_print("  the same with the normal exact (the pass's arithmetic alone)", &h_exact);
    hist_print("  the same with the normal as the renderer read it (no middle)", &h_walker);
    hist_print("  v00.31's alternative (packed normal and packed tangent, no tangent in id 27)", &h_alt);
    printf("%s", lab);
    {
        long long sk = -1, tk = -1, lt = -1;
        const char* q = strstr(lab, "0xA880 loops skipped ");
        if (q) sscanf(q, "0xA880 loops skipped %lld, jobs lit with the tangent %lld, S made on the SPU after all (skipped, "
                         "then not taken) %lld", &sk, &tk, &lt);
        printf("the lab's counts: skipped %lld, with the tangent %lld, made late %lld\n", sk, tk, lt);
    }
    return bad ? 1 : 0;
}
