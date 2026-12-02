/* EDGE's lighting on the GPU (v00.29, host/spu/edge_gpu_light.c): the C reference of the GPU pass (gpu_light_ref.h)
 * against the lifted lighting stage 0x73E0 of the EDGE module (as the game runs it: the hooks of tools/edge_hooks.py,
 * our natives of its loops, the SPU float mode), on synthetic jobs with game-like values; and the hook's three modes.
 * run_gpu_light.sh builds it: a copy of the module with the hooks put in again (gen_hooked.py), edge_native.c,
 * edge_gpu_light.c, and this file, which stands in for the SPU runtime (0x73E0 needs no channel, DMA or interrupt).
 *
 * Each trial: a job (8-512 vertexes, a culled index list over part of them, 0-64 lights of the three kinds with at
 * most 50 directional and spot, flags 0 or 0x100) in a local store with the module's image at 0x4000;
 *   mode 0  the stage runs (the hook returns 0): the SPU's ids 27-30 at the vertexes the index list uses, and the
 *     reference beside it from the position and the binormal (the eighth array): F16-unit histograms; the same with
 *     the hook switched off (lab "edge disable 73E0/GPU"): bit for bit the same state;
 *   mode 2  the hook skips the stage: returns to the link with r1 and r80-r127 as they were, the local store as it
 *     was but for id 27 (the binormal, every vertex), vertex 0's ids 28-30 (the mark) and the index list's padding
 *     (the same bytes the stage pads it with); the record the renderer's lookup returns for the 54-byte vertex 0 is
 *     the job's; the reference from it and id 27's binormal equals mode 0's; a vertex 0 with another position is
 *     refused;
 *   mode 1  the stage runs from the hook (the check): the same state as mode 0, bit for bit;
 *   stale   (every 4th trial) a job mode 2 does not take (65-72 lights, or 51-54 directional and spot: past 50
 *     the stage's per-light records overlap and its values part from the formula's) in the same arrays, vertex 0 holding
 *     the skipped job's mark: mode 2 zeroes the mark's first two halves before the stage runs (which writes over them
 *     when it lights vertex 0), so no mark is left, and all else is the state mode 0 leaves (from the same start), bit
 *     for bit (mode 0 keeps the mark, as before); the lab's counts of stale marks zeroed (and at an unused vertex 0)
 *     are the trials'; the lookup takes the skipped job's own mark in mode 2 only.
 * Exit 0 when every structural check holds; the histograms are the measurement (rigaz29's port: 86% of the values
 * the same, 11.5% one unit apart). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_gowa/gpu_light_ref.h"

/* ---- the SPU runtime, as much as 0x73E0 and what it calls use ---- */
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
volatile int g_ld_eg_bin_want, g_ld_eg_bin_ready;   /* (v00.36: GOWA_EDGE_GPU_BIN, not used here) */
int (*volatile g_ld_eg_lookup)(const unsigned char* v0, void* out, unsigned cap);
void rsx_eg_report(char* out, size_t size) { if (size) out[0] = 0; }

void edge_gpu_light_lab(const char* arg, char* out, size_t size);
void edge_native_lab(const char* arg, char* out, size_t size);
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
#define STACK 0x3F000u
#define LINK 0x54F8u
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
    uint32_t n, nv, nidx, n0, n1, n2, flags, inten;
    float pos[MAXV][3], nrm[MAXV][4], tan[MAXV][3], bin[MAXV][3];
    float lp[72][4], lc[72][4], ld[72][4];
    uint16_t idx[3 * 1024];
    uint8_t used[MAXV];
} job_t;

static void make_job(job_t* j, long trial, int kind)   /* kind 1: 65-72 lights in all; 2: 51-54 directional and spot */
{
    memset(j, 0, sizeof *j);
    j->n = 8u + rnd() % (MAXV - 8u);
    if (trial % 7 == 0) j->n = 8u + rnd() % 24u;
    j->nv = (j->n + 7u) & ~7u;
    const float cx = frange(-200, 200), cy = frange(-20, 20), cz = frange(-200, 200), sz = frange(0.5f, 12.0f);
    for (uint32_t v = 0; v < j->n; v++) {
        j->pos[v][0] = cx + frange(-sz, sz); j->pos[v][1] = cy + frange(-sz, sz); j->pos[v][2] = cz + frange(-sz, sz);
        unit(j->nrm[v]);
        j->nrm[v][3] = (rnd() & 1) ? 1.0f : -1.0f;
        float t[3];
        unit(t);   /* the tangent: t's part square to the normal */
        const float d = t[0] * j->nrm[v][0] + t[1] * j->nrm[v][1] + t[2] * j->nrm[v][2];
        for (int k = 0; k < 3; k++) t[k] -= d * j->nrm[v][k];
        float l = t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
        if (l < 1e-6f) { t[0] = j->nrm[v][1]; t[1] = -j->nrm[v][0]; t[2] = 0; l = t[0] * t[0] + t[1] * t[1]; }
        l = 1.0f / sqrtf(l);
        for (int k = 0; k < 3; k++) j->tan[v][k] = t[k] * l;
        /* the eighth array: 0xA880's binormal, w * normalize(cross(n, t)) */
        const float* n = j->nrm[v]; const float* tt = j->tan[v];
        float s[3] = { n[1] * tt[2] - n[2] * tt[1], n[2] * tt[0] - n[0] * tt[2], n[0] * tt[1] - n[1] * tt[0] };
        const float ls = 1.0f / sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        for (int k = 0; k < 3; k++) j->bin[v][k] = s[k] * ls * n[3];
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
    /* the light set */
    uint32_t s01, sall;
    do {
        j->n0 = rnd() % 4u; j->n1 = rnd() % 13u; j->n2 = rnd() % 5u;
        if (trial % 11 == 0) { j->n0 = rnd() % 8u; j->n1 = rnd() % 20u; j->n2 = rnd() % 8u; }
        if (trial % 13 == 0) { j->n0 = rnd() % 10u; j->n1 = 20u + rnd() % 31u; j->n2 = rnd() % 15u; }   /* 33-64 */
        if (trial % 17 == 0) { j->n0 = rnd() % 4u; j->n1 = rnd() % 10u; j->n2 = 20u + rnd() % 45u; }   /* point lights */
        if (kind == 1) { j->n0 = rnd() % 6u; j->n1 = 40u + rnd() % 11u; j->n2 = 15u + rnd() % 20u; }
        if (kind == 2) { j->n0 = rnd() % 6u; j->n1 = 51u - j->n0 + rnd() % 4u; j->n2 = rnd() % 8u; }
        s01 = j->n0 + j->n1;
        sall = s01 + j->n2;
    } while (kind == 1 ? (sall <= 64u || sall > 72u || s01 > 50u) : kind == 2 ? (s01 <= 50u || sall > 64u) :
             (sall > 64u || s01 > 50u));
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

/* the job into the context's local store and registers, as the stage driver hands it to 0x73E0 */
static void load_job(spu_context* c, const job_t* j, const uint8_t* image, uint32_t image_size)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) wr32(ls, a, rnd());   /* what an earlier job left */
    memcpy(ls + 0x4000, image, image_size);
    for (uint32_t v = 0; v < j->nv; v++) {
        const int live = v < j->n;
        for (int k = 0; k < 3; k++) wrf(ls, A_ID1 + 16 * v + 4 * k, live ? j->pos[v][k] : 0.0f);
        wrf(ls, A_ID1 + 16 * v + 12, 1.0f);
        for (int k = 0; k < 4; k++) wrf(ls, A_ID3 + 16 * v + 4 * k, live ? j->nrm[v][k] : 0.0f);
        for (int k = 0; k < 3; k++) wrf(ls, A_ID4 + 16 * v + 4 * k, live ? j->tan[v][k] : 0.0f);
        wrf(ls, A_ID4 + 16 * v + 12, 0.0f);
        for (int k = 0; k < 3; k++) wrf(ls, A_8TH + 16 * v + 4 * k, live ? j->bin[v][k] : 0.0f);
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
    const uint32_t arr[8] = { A_ID1, A_ID3, A_ID4, A_27, A_28, A_29, A_30, A_8TH };
    for (int k = 0; k < 8; k++) wr32(ls, CTX + 0x10 + 4 * k, arr[k]);
    static const uint8_t ids[16] = { 1, 3, 4, 27, 28, 29, 30, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    memcpy(ls + CTX + 0x160, ids, 16);
    wr32(ls, CTX + 0x50, A_IDX); wr32(ls, CTX + 0x54, 0); wr32(ls, CTX + 0x58, A_SCR); wr32(ls, CTX + 0x5C, 0);
    ls[CTX + 0x190] = (uint8_t)(j->nidx >> 8); ls[CTX + 0x191] = (uint8_t)j->nidx;
    /* the registers */
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd();
    splat(&c->gpr[0], LINK);
    c->gpr[1]._u32[0] = STACK; c->gpr[1]._u32[1] = 0x3000; c->gpr[1]._u32[2] = 0; c->gpr[1]._u32[3] = 0;
    splat(&c->gpr[3], CTX); splat(&c->gpr[4], A_27); splat(&c->gpr[5], A_28); splat(&c->gpr[6], A_29);
    splat(&c->gpr[7], A_30); splat(&c->gpr[8], 0); splat(&c->gpr[9], A_ID1); splat(&c->gpr[10], A_8TH);
    splat(&c->gpr[11], j->n); splat(&c->gpr[12], A_SET); splat(&c->gpr[13], j->flags);
    splat(&c->gpr[14], egl_u((float)j->inten / 255.0f));
    c->pc = 0x5400; c->host_depth = 0; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
}

/* the record as the SPU side makes it (the colour times the intensity under the SPU's rounding) */
static void make_rec(const job_t* j, egl_rec* r)
{
    memset(r, 0, sizeof *r);
    r->n0 = j->n0; r->n1 = j->n1; r->n2 = j->n2; r->flags = j->flags;
    volatile float in = (float)j->inten / 255.0f;   /* (r14's bits: made before the SPU's rounding is set) */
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

/* ---- the alternative: S from the packed normal and tangent (what a GPU pass without 0xA880 would have) ---- */
static float rz(double d)
{
    float f = (float)d;
    if ((double)f != d && fabs((double)f) > fabs(d)) f = nextafterf(f, 0.0f);
    return f;
}
static int32_t cflts(float y, double scale)
{
    const double t = (double)y * scale;
    return t >= 2147483648.0 ? INT32_MAX : t < -2147483648.0 ? INT32_MIN : (int32_t)t;
}
/* the output piece 0x74C580: I16N = cflts(RZ(x 32767.5 - 0.5), 16) >> 16; X11Y11Z10 from cflts(RZ(x m + a), 31) */
static float packed_n(float x) { return (float)(int16_t)(cflts(rz((double)x * 32767.5 - 0.5), 65536.0) >> 16) / 32767.0f; }
static float packed_t(float x, int z)
{
    const int32_t s = z ? cflts(rz((double)x * 0.9990234375 - 0.0009765625), 2147483648.0)
                        : cflts(rz((double)x * 0.99951171875 - 0.00048828125), 2147483648.0);
    return z ? (float)(s >> 22) / 511.0f : (float)(s >> 21) / 1023.0f;
}
static void s_from_packed(const float n[4], const float t[3], float S[3])
{
    const float N[4] = { packed_n(n[0]), packed_n(n[1]), packed_n(n[2]), packed_n(n[3]) };
    const float T[3] = { packed_t(t[0], 0), packed_t(t[1], 0), packed_t(t[2], 1) };
    const float c[3] = { N[1] * T[2] - N[2] * T[1], N[2] * T[0] - N[0] * T[2], N[0] * T[1] - N[1] * T[0] };
    const float l2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
    const float sc = l2 > 1e-20f ? (N[3] < 0.0f ? -1.0f : 1.0f) / sqrtf(l2) : 0.0f;
    for (int k = 0; k < 3; k++) S[k] = c[k] * sc;
}

static void call_73e0(spu_context* c)
{
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);   /* the SPU threads' float mode */
    const int32_t si = (int32_t)c->image_id;
    c->host_depth++;
    jobmod_7868e9b847d1_e6D98_spu_func_000073E0(c);
    SPU_CALL_END(c, LINK, si);
    _mm_setcsr(csr);
}

typedef struct { long long units[5], vals; uint32_t maxu; double max27rel; } hist_t;
static void hist_add(hist_t* h, const float* ref, const float* spu)
{
    const uint32_t u = egl_units(ref[0], spu[0]);
    h->units[u == 0 ? 0 : u == 1 ? 1 : u < 4 ? 2 : u < 16 ? 3 : 4]++;
    h->vals++;
    if (u > h->maxu) h->maxu = u;
}
static void hist_print(const char* what, const hist_t* h)
{
    const double n = h->vals ? (double)h->vals : 1.0;
    printf("%s: %lld F16 values: %.2f%% the same, %.2f%% 1 unit, %.2f%% 2-3, %.3f%% 4-15, %.3f%% 16+ (at most %u); "
           "id 27 largest relative error %.3g\n", what, h->vals, 100.0 * h->units[0] / n, 100.0 * h->units[1] / n,
           100.0 * h->units[2] / n, 100.0 * h->units[3] / n, 100.0 * h->units[4] / n, h->maxu, h->max27rel);
}

/* the reference at every used vertex against the SPU's outputs in ls; S: the binormals it starts from (16 bytes a
 * vertex, big-endian floats: the eighth array, or id 27 after a skip; NULL: rebuilt from the packed normal and
 * tangent, the alternative) */
static void compare(const job_t* j, const egl_rec* r, const uint8_t* ls, const uint8_t* S, hist_t* h, hist_t* per_id)
{
    for (uint32_t v = 0; v < j->n; v++) {
        if (!j->used[v]) continue;
        float o27[3], o28[3], o29[3], o30[3], s[3];
        if (S) { s[0] = rdf(S, 16 * v); s[1] = rdf(S, 16 * v + 4); s[2] = rdf(S, 16 * v + 8); }
        else s_from_packed(j->nrm[v], j->tan[v], s);
        egl_light_vertex(r, j->pos[v], s, o27, o28, o29, o30);
        const float* const ref[3] = { o28, o29, o30 };
        const uint32_t arr[3] = { A_28, A_29, A_30 };
        for (int a = 0; a < 3; a++)
            for (int k = 0; k < 3; k++) {
                const float s = egl_f16q(rdf(ls, arr[a] + 16 * v + 4 * k));
                hist_add(h, &ref[a][k], &s);
                if (per_id) hist_add(&per_id[a], &ref[a][k], &s);
            }
        for (int k = 0; k < 3; k++) {
            const float s = rdf(ls, A_27 + 16 * v + 4 * k);
            const double e = fabs((double)o27[k] - s) / (fabs((double)s) > 1.0 ? fabs((double)s) : 1.0);
            if (e > h->max27rel) h->max27rel = e;
        }
    }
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

int main(int argc, char** argv)
{
    const long trials = argc > 2 ? atol(argv[2]) : 2000;
    uint8_t* image = NULL;
    uint32_t image_size = 0;
    if (argc < 2 || !load_image(argv[1], &image, &image_size)) {
        fprintf(stderr, "usage: test_gpu_light <jobmod_7868e9b847d1_e6D98.bin (the module's image)> [trials]\n");
        return 2;
    }
    static char lab[8192];
    spu_context* a = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* b = (spu_context*)calloc(1, sizeof(spu_context));
    static uint8_t ls0[SPU_LS_SIZE];
    static u128 g0[128], ga[128];
    if (!a || !b) return 2;
    a->ls = a->ls_store;
    b->ls = b->ls_store;
    job_t* j = (job_t*)malloc(sizeof *j);
    job_t* j2 = (job_t*)malloc(sizeof *j2);
    long stale_runs = 0, stale_unused = 0, stale_kept0 = 0, big = 0;
    if (!j || !j2) return 2;
    edge_gpu_light_lab("diag 4", lab, sizeof lab);   /* the decline lines for the first jobs not taken (shown) */
    hist_t hg, hrec, halt, per[3];
    memset(&hg, 0, sizeof hg); memset(&hrec, 0, sizeof hrec); memset(&halt, 0, sizeof halt); memset(per, 0, sizeof per);
    long bad = 0, skipped = 0, verts = 0;
    for (long t = 0; t < trials && bad < 8; t++) {
        make_job(j, t, 0);
        if (j->n0 + j->n1 + j->n2 > 32u) big++;
        egl_rec r;
        make_rec(j, &r);
        load_job(a, j, image, image_size);
        memcpy(ls0, a->ls, SPU_LS_SIZE);
        memcpy(g0, a->gpr, sizeof g0);
        /* mode 0: the stage */
        edge_gpu_light_lab("0", lab, sizeof lab);
        call_73e0(a);
        memcpy(ga, a->gpr, sizeof ga);
        for (uint32_t v = 0; v < j->n; v++) verts += j->used[v];
        compare(j, &r, a->ls, ls0 + A_8TH, &hg, per);
        compare(j, &r, a->ls, NULL, &halt, NULL);
        /* the hook switched off altogether: the same */
        memcpy(b->ls, ls0, SPU_LS_SIZE); memcpy(b->gpr, g0, sizeof g0);
        b->pc = 0x5400; b->host_depth = 0;
        edge_native_lab("disable 73E0/GPU", lab, sizeof lab);
        call_73e0(b);
        edge_native_lab("enable 73E0/GPU", lab, sizeof lab);
        if (memcmp(a->ls, b->ls, SPU_LS_SIZE) || memcmp(a->gpr, b->gpr, sizeof ga) || a->pc != b->pc) {
            printf("trial %ld: mode 0 and the hook switched off differ\n", t); bad++;
        }
        /* mode 1: the check runs the stage from the hook */
        memcpy(b->ls, ls0, SPU_LS_SIZE); memcpy(b->gpr, g0, sizeof g0);
        b->pc = 0x5400; b->host_depth = 0;
        edge_gpu_light_lab("1", lab, sizeof lab);
        call_73e0(b);
        if (memcmp(a->ls, b->ls, SPU_LS_SIZE) || memcmp(a->gpr, b->gpr, sizeof ga) || (a->pc & SPU_LS_MASK) != (b->pc & SPU_LS_MASK)) {
            printf("trial %ld: mode 1 left another state than mode 0\n", t); bad++;
        }
        /* mode 2: the stage skipped */
        memcpy(b->ls, ls0, SPU_LS_SIZE); memcpy(b->gpr, g0, sizeof g0);
        b->pc = 0x5400; b->host_depth = 0;
        edge_gpu_light_lab("2", lab, sizeof lab);
        call_73e0(b);
        if ((b->pc & SPU_LS_MASK) != LINK || b->gpr[1]._u32[0] != STACK || memcmp(&b->gpr[80], &g0[80], 48 * 16) ||
            memcmp(&b->gpr[0], &g0[0], 16)) {
            printf("trial %ld: mode 2 did not return as the stage does (pc %05X, r1 %05X)\n", t, b->pc, b->gpr[1]._u32[0]);
            bad++;
        }
        int diff = 0;
        if (memcmp(b->ls + A_27, ls0 + A_8TH, 16u * j->nv)) { printf("trial %ld: id 27 is not the binormal\n", t); diff++; }
        for (uint32_t x = 0; x < SPU_LS_SIZE; x++) {
            if (b->ls[x] == ls0[x]) continue;
            if (x >= A_27 && x < A_27 + 16u * j->nv) continue;                     /* the binormals */
            if ((x >= A_28 && x < A_28 + 12) || (x >= A_29 && x < A_29 + 12) || (x >= A_30 && x < A_30 + 12)) continue;   /* the mark */
            if (x >= A_IDX && x < A_IDX + 2 * j->nidx + 16 && b->ls[x] == a->ls[x]) continue;   /* the padding */
            if (!diff) printf("trial %ld: mode 2 changed the local store at %05X (%02X -> %02X)\n", t, x, ls0[x], b->ls[x]);
            diff++;
        }
        for (uint32_t x = A_IDX; x < A_IDX + 2 * j->nidx + 16; x++)
            if (b->ls[x] != a->ls[x] && !diff++) printf("trial %ld: the index list's padding differs at %05X\n", t, x);
        if (diff) bad++;
        skipped++;
        /* the renderer's lookup, from vertex 0 as the output piece puts it out: the position, (the normal and the
         * tangent, unused), id 27 as it is, ids 28-30 as F16 (the piece's rule) */
        uint8_t v0[54];
        memset(v0, 0, sizeof v0);
        memcpy(v0, b->ls + A_ID1, 12);
        memcpy(v0 + 24, b->ls + A_27, 12);
        for (int k = 0; k < 9; k++) {
            const uint32_t h = egl_half(rd32(b->ls, (k < 3 ? A_28 : k < 6 ? A_29 : A_30) + 4u * (uint32_t)(k % 3)));
            v0[36 + 2 * k] = (uint8_t)(h >> 8); v0[37 + 2 * k] = (uint8_t)h;
        }
        uint32_t rec16 = 0, gen = 0;
        if (!egl_mark_read(v0, &rec16, &gen)) { printf("trial %ld: no mark in vertex 0\n", t); bad++; continue; }
        static egl_rec got;
        memset(&got, 0, sizeof got);
        const int n = g_ld_eg_lookup ? g_ld_eg_lookup(v0, &got, sizeof got) : 0;
        if (n != (int)EGL_REC_BYTES(j->n0 + j->n1 + j->n2) || memcmp(&got, &r, (size_t)n)) {
            printf("trial %ld: the lookup gave %d bytes, %s\n", t, n, n ? "not the job's record" : "none");
            bad++;
            continue;
        }
        compare(j, &got, a->ls, b->ls + A_27, &hrec, NULL);
        uint8_t v1[54];
        memcpy(v1, v0, 54);
        v1[5] ^= 0x10;   /* another job's vertex 0 with the same mark */
        g_ld_eg_diag = t < 2;   /* the title's [egpu-diag] line for the first two (shown) */
        if (g_ld_eg_lookup(v1, &got, sizeof got)) { printf("trial %ld: a stale mark was taken\n", t); bad++; }
        g_ld_eg_diag = 0;
        /* the stale mark: a job mode 2 does not take, in the same arrays, vertex 0 still holding the mark; run in mode 2
         * (b) and in mode 0 (a) from the same local store and registers */
        if (t % 4 == 0) {
            uint8_t mark[36];
            memcpy(mark, b->ls + A_28, 12); memcpy(mark + 12, b->ls + A_29, 12); memcpy(mark + 24, b->ls + A_30, 12);
            make_job(j2, t, t % 8 == 0 ? 1 : 2);
            load_job(b, j2, image, image_size);
            memcpy(b->ls + A_28, mark, 12); memcpy(b->ls + A_29, mark + 12, 12); memcpy(b->ls + A_30, mark + 24, 12);
            memcpy(a->ls, b->ls, SPU_LS_SIZE); memcpy(a->gpr, b->gpr, sizeof ga);
            a->pc = b->pc; a->host_depth = b->host_depth; a->int_enable = b->int_enable;
            a->event_status = b->event_status; a->event_mask = b->event_mask;
            edge_gpu_light_lab("2", lab, sizeof lab);
            call_73e0(b);
            edge_gpu_light_lab("0", lab, sizeof lab);
            call_73e0(a);
            stale_runs++;
            stale_unused += !j2->used[0];
            if ((b->pc & SPU_LS_MASK) != LINK || (a->pc & SPU_LS_MASK) != LINK) {
                printf("trial %ld: the declined job's stage did not return\n", t); bad++;
            }
            const int marked2 = egl_half(rd32(b->ls, A_28)) == EGL_MARK_A && egl_half(rd32(b->ls, A_28 + 4)) == EGL_MARK_B;
            const int marked0 = egl_half(rd32(a->ls, A_28)) == EGL_MARK_A && egl_half(rd32(a->ls, A_28 + 4)) == EGL_MARK_B;
            if (marked2) { printf("trial %ld: a job not taken kept the stale mark in mode 2\n", t); bad++; }
            if (!j2->used[0]) {
                stale_kept0 += marked0;
                if (!marked0) { printf("trial %ld: mode 0 changed a job's unused vertex 0\n", t); bad++; }
                if (rd32(b->ls, A_28) || rd32(b->ls, A_28 + 4)) {
                    printf("trial %ld: mode 2 did not zero a job's unused vertex 0 (or the stage wrote it)\n", t); bad++;
                }
                memcpy(b->ls + A_28, a->ls + A_28, 8);   /* (the one difference allowed) */
            }
            if (memcmp(a->ls, b->ls, SPU_LS_SIZE) || memcmp(a->gpr, b->gpr, sizeof ga)) {
                printf("trial %ld: mode 2 left another state than mode 0 in a job it did not take\n", t); bad++;
            }
            /* mode 0 now: the skipped job's own (valid) mark is not taken */
            g_ld_eg_diag = t == 0;
            if (g_ld_eg_lookup(v0, &got, sizeof got)) { printf("trial %ld: the lookup took a mark in mode 0\n", t); bad++; }
            g_ld_eg_diag = 0;
        }
    }
    edge_gpu_light_lab("0", lab, sizeof lab);
    printf("%ld trials (%ld with 33-64 lights), %ld vertexes lit, %ld stages skipped in mode 2; stale-mark runs %ld (%ld "
           "at an unused vertex 0; mode 0 kept those %ld times, as before); structural failures: %ld\n", trials, big, verts,
           skipped, stale_runs, stale_unused, stale_kept0, bad);
    hist_print("the reference against the SPU", &hg);
    hist_print("  id 28", &per[0]);
    hist_print("  id 29", &per[1]);
    hist_print("  id 30", &per[2]);
    hist_print("the reference from the record the renderer's lookup returned and id 27 (mode 2)", &hrec);
    hist_print("(the alternative without 0xA880: S from the packed normal and tangent)", &halt);
    edge_gpu_light_lab("", lab, sizeof lab);
    printf("%s", lab);
    {
        long long z_all = -1, z_unused = -1;
        const char* q = strstr(lab, "stale marks zeroed in jobs not taken: ");
        if (!q || sscanf(q, "stale marks zeroed in jobs not taken: %lld (%lld", &z_all, &z_unused) != 2 ||
            z_all != stale_runs || z_unused != stale_unused) {
            printf("the lab's stale-mark counts (%lld, %lld) are not the trials' (%ld, %ld)\n", z_all, z_unused, stale_runs,
                   stale_unused);
            bad++;
        }
    }
    if (memcmp(hrec.units, hg.units, sizeof hg.units)) { printf("the record's path and the direct reference differ\n"); bad++; }
    return bad ? 1 : 0;
}
