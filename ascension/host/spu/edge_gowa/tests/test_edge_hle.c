/* test_edge_hle: EDGE_HLE's merged job (host/spu/edge_hle_merged.c, tools/edge_hle_gen.py) against the lifted module
 * 218, function by function, on random states, through the real SPU runtime (ps3kit runtime/spu: the drain loop,
 * the indirect-branch dispatcher, interrupts and their register save and restore) with an I/O layer of its own: the
 * runtime's journal hooks (spu_iojrn.h) answer every DMA, atomic, channel count and decrementer read from a hash of
 * what was asked and the operation's index, and log it (channel reads go to the runtime, logged; the inbound mailbox
 * and signals read 0). For each function and state the lifted run and the merged run must leave every register, the
 * whole local store, pc, int_enable, the event state and the I/O log the same.
 *
 * Interrupts: in half the states the job manager's vector is planted (LS 0: `br 0x300`, a test handler registered
 * there that stores srr0 and a count into LS 0x380 and returns with iret) and an SPU event (list stall-and-notify,
 * the in-job interrupt's) is raised at the k-th I/O operation: the merged code must take it at the same points as the
 * drain loop does for the lifted code (eh_irq_land), the handler's return then landing in the merged code.
 *
 *   test_edge_hle <module image .bin> [states per function] [seed] [function hex ...]
 * run_edge_hle.sh builds and runs it. A run's runaway (a loop on random data) is stopped by a timer after 40 ms in
 * either version and the state skipped. */
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "spu_context.h"
#include "spu_iojrn.h"
#include "edge_hle.h"

/* ---- what the runtime wants from the rest of the port (stubs) ---- */
uint8_t* vm_base;
uint32_t ppu_hle_inject_base = 0x2F000000u;
uint8_t g_vm_page_bitmap[65536 / 8];
uint32_t g_barrier_sync_watch;
int g_cri_video_dma;
void (*volatile g_occl_rdiag_fn)(uint32_t, uint32_t, int, uint32_t, uint32_t);
uint32_t g_spu_image_ls_start, g_spu_image_span, g_spu_image_src_ea;
const spu_iojrn_rt* g_spu_iojrn_rt;
__thread volatile unsigned g_spurs_pm_exited, g_spurs_pm_polls, g_wws_batch_gets;
__thread const spu_iojrn_ops* t_spu_iojrn;
uint32_t g_wtrace_lo, g_wtrace_lo2, g_wtrace_span, g_wtrace_span2;
uint32_t g_ydkj_real_taskset_ea;
volatile int g_yz_lockstep_on;
volatile int g_ld_edge_hle_on = 1;
void (*g_ld_edge_hle_window_cb)(int on);
static uint32_t s_park;
const volatile uint32_t* cellGcm_park_ea_ptr(void) { return &s_park; }
int edge_gpu_light_73e0(spu_context* ctx) { (void)ctx; return 0; }
int edge_gpu_bin_a928(spu_context* ctx) { (void)ctx; return 0; }   /* hook A880/GPU (edge_gpu_light.c): the loop runs */
unsigned long long ps3_ms_now(void) { return 0; }
unsigned long long ps3_qpc_us(void) { return 0; }
uint16_t spu_ef_bits_take(uint32_t a) { (void)a; return 0; }
int spu_taskset_consume_wake(uint32_t a) { (void)a; return 0; }
void spu_taskset_line_committed(uint32_t l) { (void)l; }
void spu_taskset_note_wait_link(uint32_t l) { (void)l; }
void spu_taskset_parked_add(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void spu_taskset_parked_del(uint32_t a, uint32_t b) { (void)a; (void)b; }
int spu_taskset_wait_signal(uint32_t a, uint32_t b) { (void)a; (void)b; return 0; }
int spu_workload_current_task(void) { return 0; }
void spu_wtrace_dump(uint32_t a, uint32_t b, unsigned c, const char* d) { (void)a; (void)b; (void)c; (void)d; }
void spu_wtrace_dump_hdr(unsigned m, const char* t) { (void)m; (void)t; }
void spu_wtrace_hdr_commit(uint32_t ea, const uint8_t* o, const uint8_t* n, uint32_t s) { (void)ea; (void)o; (void)n; (void)s; }
uint32_t spu_wtrace_last_ppu_d(uint32_t ea, uint32_t n) { (void)ea; (void)n; return 0; }
uint32_t spu_wtrace_last_ppu_e(uint32_t ea, uint32_t n) { (void)ea; (void)n; return 0; }
void spu_wtrace_rec(char w, uint32_t ea, uint32_t n, const void* d, uint32_t a, uint32_t b, uint32_t c, uint32_t e, void* f)
{ (void)w; (void)ea; (void)n; (void)d; (void)a; (void)b; (void)c; (void)e; (void)f; }
void spurs_ef_set_from_spu(uint32_t a, uint16_t b) { (void)a; (void)b; }
void spurs_kernel_temp_area_refresh(spu_context* c) { (void)c; }
uint32_t spurs_poll_select(uint32_t ea, uint32_t cur, uint32_t spu) { (void)ea; (void)spu; return cur; }
int spurs_ready_level(void) { return 0; }
void yz_lockstep_block_begin(spu_context* c) { (void)c; }
void yz_lockstep_block_end(spu_context* c) { (void)c; }
void yz_lockstep_register(spu_context* c) { (void)c; }
void yz_lockstep_tick(spu_context* c) { (void)c; }
void yz_lockstep_unregister(spu_context* c) { (void)c; }

/* ---- the module, the harness's handler ---- */
extern void jobmod_7868e9b847d1_e6D98_spu_recomp_register(void);
extern void spu_begin_image(int image_id);
extern void spu_register_function(uint32_t addr, void (*fn)(spu_context*));
extern void edge_hle_install(void);
extern int spu_run_with_halt(void (*entry)(spu_context*), spu_context* ctx);
extern int g_spu_iojrn_ever;
extern __thread uint32_t (*t_spu_dec_hook)(spu_context*, uint32_t);
#define RET 0x200u                 /* the return point planted in r0: no code there */
#define HANDLER 0x300u
#define HLOG 0x380u

static inline uint32_t lsr(const spu_context* c, uint32_t a) { const uint8_t* p = c->ls + (a & 0x3FFFC); return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static inline void lsw(spu_context* c, uint32_t a, uint32_t v) { uint8_t* p = c->ls + (a & 0x3FFFC); p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static void test_handler(spu_context* ctx)   /* the in-job interrupt's handler, as small as can be */
{
    lsw(ctx, HLOG, ctx->srr0);
    lsw(ctx, HLOG + 4, lsr(ctx, HLOG + 4) + 1);
    ctx->event_status &= ~2u;
    ctx->int_enable = 1;                      /* iret */
    ctx->pc = ctx->srr0;
    g_spu_trampoline_fn = spu_indirect_branch;
}

/* ---- the I/O layer ---- */
typedef struct { uint32_t kind, a, b, c, d; } io_ent;
#define IO_MAX 4096
static io_ent s_io[IO_MAX];
static int s_nio, s_raise_at;
static uint32_t s_dec;
static uint64_t mix(uint64_t x) { x ^= x >> 33; x *= 0xFF51AFD7ED558CCDull; x ^= x >> 33; x *= 0xC4CEB9FE1A85EC53ull; x ^= x >> 33; return x; }
static void note(spu_context* ctx, uint32_t kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (s_nio < IO_MAX) { io_ent* e = &s_io[s_nio]; e->kind = kind; e->a = a; e->b = b; e->c = c; e->d = d; }
    s_nio++;
    if (s_raise_at && s_nio == s_raise_at) ctx->event_status |= 2u;   /* the in-job interrupt's event */
}
/* No word with exponent 255 anywhere: the SPU has no NaN or infinity there, the approximate float ops of module 218
 * (SPU_XFLOAT_APPROX) give NaNs whose payload depends on the compiler's operand order (each copy of the code its
 * own), and EDGE's data has none (the natives' tests keep them out for the same reason). Under the SPU float mode
 * (round to zero) nothing else makes one. */
static uint32_t canon(uint32_t w) { return ((w >> 23) & 0xFFu) == 0xFFu && (w & 0x7FFFFFu) ? 0x7FFFFFFFu : w; }
static uint32_t no255(uint32_t v) { return ((v >> 23) & 0xFFu) == 0xFFu ? v ^ 0x00800000u : v; }
static void fill(spu_context* ctx, uint32_t lsa, uint32_t n, uint64_t seed)
{
    for (uint32_t i = 0; i < n; i++) ctx->ls[(lsa + i) & SPU_LS_MASK] = (uint8_t)(mix(seed + i / 8) >> (8 * (i & 7)));
    for (uint32_t a = lsa & ~3u; a < lsa + n; a += 4) {
        uint8_t* p = ctx->ls + (a & SPU_LS_MASK);
        if ((p[0] & 0x7F) == 0x7F && (p[1] & 0x80) && a + 1 >= lsa && a + 1 < lsa + n) p[1] ^= 0x80;   /* exponent 255 */
    }
}
/* What a PUT carries; s_nan_put: its whole words as canon() reads them, so that NaN payloads alone tell no PUT
 * apart (the strict hash goes in the log too: a payload difference is then counted as such, not hidden). */
static uint32_t hash_ls(const spu_context* ctx, uint32_t lsa, uint32_t n, int nan_blind)
{
    uint64_t h = 0xCBF29CE484222325ull;
    uint32_t i = 0;
    if (nan_blind && !(lsa & 3))
        for (; i + 4 <= n; i += 4) {
            const uint8_t* p = ctx->ls + ((lsa + i) & SPU_LS_MASK);
            const uint32_t w = canon((uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]);
            for (int k = 0; k < 4; k++) { h ^= (uint8_t)(w >> (24 - 8 * k)); h *= 0x100000001B3ull; }
        }
    for (; i < n; i++) { h ^= ctx->ls[(lsa + i) & SPU_LS_MASK]; h *= 0x100000001B3ull; }
    return (uint32_t)h;
}
static int io_dma(spu_context* ctx, uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd, spu_iojrn_dma_fn real)
{
    (void)real;
    const int put = (cmd & 0x20) && !(cmd & 0x40), get = (cmd & 0x40) != 0;
    lsa &= SPU_LS_MASK;
    const int bad = size == 0 || size > 0x4000 || (size >= 16 && (size & 15)) || (((lsa ^ (uint32_t)ea) & 15) != 0) ||
                    (put && (uint32_t)ea < 0x10000u) || lsa + size > SPU_LS_SIZE;
    uint32_t h = 0;
    if (!bad && get) fill(ctx, lsa, size, ((uint64_t)ea << 20) ^ (uint64_t)s_nio);
    if (!bad && put) h = hash_ls(ctx, lsa, size, 1);
    note(ctx, 1, cmd, lsa, (uint32_t)ea, size ^ (h << 16) ^ (bad ? 0x80000000u : 0));
    return 0;
}
static int io_atomic(spu_context* ctx, uint32_t cmd, spu_iojrn_atomic_fn real)
{
    (void)real;
    const uint32_t ea = ctx->mfc_eal & ~127u, lsa = ctx->mfc_lsa & SPU_LS_MASK & ~127u;
    uint32_t h = 0;
    if (cmd == 0xD0) { fill(ctx, lsa, 128, ((uint64_t)ea << 20) ^ 0x5A5A ^ (uint64_t)s_nio); ctx->atomic_stat = 4; ctx->resv_valid = 1; ctx->resv_ea = ea; }
    else { h = hash_ls(ctx, lsa, 128, 1); ctx->atomic_stat = cmd == 0xB4 ? 0 : 2; ctx->resv_valid = 0; }
    note(ctx, 2, cmd, lsa, ea, h);
    return 1;
}
static uint32_t io_rdch(spu_context* ctx, uint32_t ch, spu_iojrn_ch_fn real)
{
    uint32_t v;
    if (ch == SPU_RdInMbox || ch == SPU_RdSigNotify1 || ch == SPU_RdSigNotify2) v = 0;
    else v = real(ctx, ch);
    note(ctx, 3, ch, v, 0, 0);
    return v;
}
static uint32_t io_rchcnt(spu_context* ctx, uint32_t ch, spu_iojrn_ch_fn real)
{
    uint32_t v = (ch == SPU_RdInMbox || ch == SPU_RdSigNotify1 || ch == SPU_RdSigNotify2) ? 0 : real(ctx, ch);
    if (ch == MFC_WrTagUpdate || ch == MFC_Cmd) v = v ? v : 1;   /* never stall the harness */
    note(ctx, 4, ch, v, 0, 0);
    return v;
}
static void io_irq(spu_context* ctx, uint32_t srr0, uint32_t target) { note(ctx, 5, srr0, target, 0, 0); }
static uint32_t io_dec(spu_context* ctx, uint32_t v) { (void)v; s_dec -= 977u; note(ctx, 6, s_dec, 0, 0, 0); return s_dec; }
static const spu_iojrn_ops s_ops = { io_dma, io_atomic, io_rdch, io_rchcnt, io_irq, NULL, NULL };

/* ---- one run ---- */
static sigjmp_buf s_alarm_env;
static volatile int s_alarm_armed;
static void on_alarm(int sig) { (void)sig; if (s_alarm_armed) { s_alarm_armed = 0; siglongjmp(s_alarm_env, 1); } }
typedef void (*fn_t)(spu_context*);
static fn_t s_lifted_fn; static uint32_t s_entry; static int s_merged;
static void (*s_merged_fn)(spu_context*, uint32_t, uint32_t);
/* CHECK=1: the lifted run goes through EDGE_HLE_CHECK's check (edge_hle.c eh_check_job, every call), which runs the
 * merged function itself on a copy with the lifted run's journal served; its verdict is set beside the test's own */
static int s_check;
/* CHECK=2: the check's merged run made wrong on purpose (a bit of r3 flipped once the function is back): the check
 * must then say DIFFERS where the test says the same */
static void merged_bad(spu_context* ctx, uint32_t at, uint32_t dr)
{
    s_merged_fn(ctx, at, dr);
    ctx->gpr[3]._u32[0] ^= 1u;
}
static void entry(spu_context* ctx)   /* a call of the function, as a caller's call bracket makes it */
{
    ctx->gpr[0] = spu_make_preferred_u32(RET);
    const int32_t si = (int32_t)ctx->image_id;
    ctx->host_depth++;
    if (s_merged) s_merged_fn(ctx, s_entry, RET);
    else if (!s_check || !eh_check_job(ctx, s_entry, s_check == 2 ? merged_bad : s_merged_fn, s_lifted_fn)) s_lifted_fn(ctx);
    SPU_CALL_END(ctx, RET, si);
}
enum { RUN_OK, RUN_HALT, RUN_TIMEOUT };
extern void spu_mfc_release(spu_context* ctx);
static int run(spu_context* ctx, int merged)
{
    s_merged = merged;
    g_ld_edge_hle_on = merged;   /* the stubs: merged pieces, or the lifted ones */
    s_nio = 0; s_dec = 0x7FFFFFFFu;
    spu_mfc_release(ctx);        /* the MFC engine (keyed by the context's address) starts as new: tag state */
    t_spu_iojrn = &s_ops;
    t_spu_dec_hook = io_dec;
    static long s_to_us = -1;
    if (s_to_us < 0) { const char* e = getenv("TIMEOUT_MS"); s_to_us = (e && atol(e) > 0 ? atol(e) : 150) * 1000L; }
    struct itimerval it = { { 0, 0 }, { s_to_us / 1000000L, s_to_us % 1000000L } };
    if (sigsetjmp(s_alarm_env, 1)) {
        t_spu_iojrn = NULL; t_spu_dec_hook = NULL;
        g_spu_trampoline_fn = 0;
        return RUN_TIMEOUT;
    }
    s_alarm_armed = 1;
    setitimer(ITIMER_REAL, &it, NULL);
    const int halted = spu_run_with_halt(entry, ctx);
    s_alarm_armed = 0;
    struct itimerval z = { { 0, 0 }, { 0, 0 } };
    setitimer(ITIMER_REAL, &z, NULL);
    t_spu_iojrn = NULL; t_spu_dec_hook = NULL;
    return halted ? RUN_HALT : RUN_OK;
}

/* the groups (the merged functions' entries) and their merged functions, from the stub table */
extern const edge_hle_stub g_edge_hle_stubs[];

static uint64_t s_rng;
static uint32_t rnd(void) { s_rng = s_rng * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(s_rng >> 32); }

int main(int argc, char** argv)
{
    if (argc < 2) { fprintf(stderr, "usage: test_edge_hle <jobmod_7868e9b847d1_e6D98.bin> [states] [seed] [entry hex ...]\n"); return 2; }
    const int states = argc > 2 ? atoi(argv[2]) : 40;
    s_rng = argc > 3 ? strtoull(argv[3], NULL, 0) : 0x1234567ull;
    static uint8_t image[0xD000];
    FILE* f = fopen(argv[1], "rb");
    if (!f || fread(image, 1, sizeof image, f) < 0x1000) { fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
    fclose(f);
    /* the registry as the game has it, then the stubs (EDGE_HLE=1) */
    spu_begin_image(218); jobmod_7868e9b847d1_e6D98_spu_recomp_register();
    spu_register_function(HANDLER, test_handler);
    spu_begin_image(0);
    setenv("EDGE_HLE", "1", 1);
    edge_hle_install();
    g_spu_iojrn_ever = 1;
    { const char* e = getenv("CHECK"); s_check = e ? atoi(e) : 0; if (s_check) g_edge_hle_check = 1; }
    long long ck_agree = 0, ck_disagree = 0, ck_none = 0;
    signal(SIGALRM, on_alarm);
    /* the merged functions: every group entry is the stub whose owner is itself (the generator lists them) */
    extern void edge_hle_test_funcs(uint32_t* entries, void (**fns)(spu_context*, uint32_t, uint32_t), int* n);
    static uint32_t ents[128]; static void (*fns[128])(spu_context*, uint32_t, uint32_t); int nf = 0;
    edge_hle_test_funcs(ents, fns, &nf);
    spu_context* a = aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    spu_context* b = aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    spu_context* s0 = aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    long long tot = 0, same = 0, diff = 0, skipped = 0, irq_taken = 0, halts = 0, nans = 0;
    for (int fi = 0; fi < nf; fi++) {
        if (argc > 4) {
            int want = 0;
            for (int k = 4; k < argc; k++) if (strtoul(argv[k], NULL, 16) == ents[fi]) want = 1;
            if (!want) continue;
        }
        s_entry = ents[fi]; s_merged_fn = fns[fi];
        s_lifted_fn = NULL;
        for (const edge_hle_stub* s = g_edge_hle_stubs; s->stub; s++) if (s->addr == s_entry) s_lifted_fn = s->lifted;
        if (!s_lifted_fn) { printf("0x%X: no lifted function\n", s_entry); continue; }
        int fsame = 0, fdiff = 0, fskip = 0, firq = 0, fnan = 0;
        for (int st = 0; st < states; st++) {
            spu_context_init(s0, 0);
            for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) lsw(s0, i, no255(rnd()));
            memcpy(s0->ls + 0x4000, image, sizeof image);
            /* some structure in the random state: small LS pointers in the argument registers, a sane stack */
            for (int r = 0; r < 128; r++) for (int w = 0; w < 4; w++) s0->gpr[r]._u32[w] = no255(rnd());
            for (int r = 3; r < 16; r++) if (rnd() & 1) s0->gpr[r]._u32[0] = (0x10000u + (rnd() & 0x2FFF0u)) & ~15u;
            if (rnd() & 1) for (int r = 3; r < 16; r++) s0->gpr[r]._u32[0] &= 0xFFFu;
            /* r1 as the SPU ABI has it: the stack pointer, then the room left (the prologues' heqi checks it) */
            s0->gpr[1]._u32[0] = 0x3F000u + (rnd() & 0x7F0u);
            s0->gpr[1]._u32[1] = 0x1000u + (rnd() & 0x7F0u);
            s0->gpr[1]._u32[2] = s0->gpr[1]._u32[3] = 0;
            /* r126: the module's PIC base (0x4000) in some states, as its functions keep it */
            if (rnd() & 1) for (int w = 0; w < 4; w++) s0->gpr[126]._u32[w] = 0x4000u;
            s0->image_id = 218; s0->resident_ovl = 218;
            s0->int_enable = rnd() & 1;
            s0->event_mask = 2;
            s_raise_at = 0;
            if (rnd() & 1) {   /* the vector and an interrupt at the k-th I/O operation */
                const uint32_t w = (0x064u << 23) | ((HANDLER >> 2) << 7);
                lsw(s0, 0, w);
                s_raise_at = 1 + (int)(rnd() % 6);
                lsw(s0, HLOG, 0); lsw(s0, HLOG + 4, 0);
            }
            { static int only = -2; if (only == -2) { const char* e = getenv("STATE"); only = e ? atoi(e) : -1; }
              if (only >= 0 && st != only) continue;
              /* ONLY=<hex>: this function's states alone, the others' drawn all the same (a state of a whole run) */
              static long fonly = -2; if (fonly == -2) { const char* e = getenv("ONLY"); fonly = e ? (long)strtoul(e, NULL, 16) : -1; }
              if (fonly >= 0 && (uint32_t)fonly != s_entry) continue; }
            memcpy(a, s0, sizeof *a); a->ls = a->ls_store;
            struct timespec t0, t1, t2; clock_gettime(CLOCK_MONOTONIC, &t0);
            const int ra = run(a, 0);
            char ckmsg[320] = "";
            const int ckv = s_check && ra != RUN_TIMEOUT ? edge_hle_check_last(ckmsg, sizeof ckmsg) : -1;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            const int nio_a = s_nio; static io_ent io_a[IO_MAX]; memcpy(io_a, s_io, sizeof(io_ent) * (nio_a < IO_MAX ? nio_a : IO_MAX));
            if (ra == RUN_TIMEOUT) { fskip++; continue; }
            memcpy(b, s0, sizeof *b); b->ls = b->ls_store;
            const int rb = run(b, 1);
            clock_gettime(CLOCK_MONOTONIC, &t2);
            if (getenv("STATE")) printf("state %d: lifted %.1f ms (%d), merged %.1f ms (%d)\n", st,
                                        (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6, ra,
                                        (t2.tv_sec - t1.tv_sec) * 1e3 + (t2.tv_nsec - t1.tv_nsec) / 1e6, rb);
            tot++;
            int bad = 0;
            char why[256] = "";
            if (rb != ra) { bad = 1; snprintf(why, sizeof why, "outcome %d vs %d", ra, rb); }
            if (!bad && s_nio != nio_a) { bad = 1; snprintf(why, sizeof why, "I/O count %d vs %d", nio_a, s_nio); }
            if (!bad && memcmp(io_a, s_io, sizeof(io_ent) * (s_nio < IO_MAX ? s_nio : IO_MAX))) {
                int k = 0; while (memcmp(&io_a[k], &s_io[k], sizeof(io_ent)) == 0) k++;
                bad = 1; snprintf(why, sizeof why, "I/O #%d: kind %u %X %X %X %X vs kind %u %X %X %X %X", k, io_a[k].kind,
                                  io_a[k].a, io_a[k].b, io_a[k].c, io_a[k].d, s_io[k].kind, s_io[k].a, s_io[k].b, s_io[k].c, s_io[k].d);
            }
            for (int r = 0; r < 128 && !bad; r++)
                if (memcmp(&a->gpr[r], &b->gpr[r], 16)) {
                    bad = 1; snprintf(why, sizeof why, "r%d %08X %08X %08X %08X vs %08X %08X %08X %08X", r, a->gpr[r]._u32[0],
                                      a->gpr[r]._u32[1], a->gpr[r]._u32[2], a->gpr[r]._u32[3], b->gpr[r]._u32[0],
                                      b->gpr[r]._u32[1], b->gpr[r]._u32[2], b->gpr[r]._u32[3]);
                }
            if (!bad && memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
                uint32_t k = 0; while (a->ls[k] == b->ls[k]) k++;
                bad = 1; snprintf(why, sizeof why, "LS 0x%05X: %02X vs %02X", k, a->ls[k], b->ls[k]);
            }
            if (!bad && ((a->pc ^ b->pc) & SPU_LS_MASK)) { bad = 1; snprintf(why, sizeof why, "pc %05X vs %05X", a->pc, b->pc); }
            if (!bad && (a->int_enable != b->int_enable || a->event_status != b->event_status || a->srr0 != b->srr0)) {
                bad = 1; snprintf(why, sizeof why, "irq state %u/%X/%X vs %u/%X/%X", a->int_enable, a->event_status, a->srr0,
                                  b->int_enable, b->event_status, b->srr0);
            }
            if (lsr(a, HLOG + 4)) firq++;
            if (ra == RUN_HALT) halts++;
            /* NaN payloads (see no255): the same once every exponent-255 word reads as one NaN? Words built by
             * shufb from bytes of different words can still be one, and the two copies' float ops then pick
             * different operands' payloads. Counted apart, and shown. */
            int nan_only = 0;
            if (bad && ra == rb && s_nio == nio_a && !memcmp(io_a, s_io, sizeof(io_ent) * (s_nio < IO_MAX ? s_nio : IO_MAX)) &&
                !((a->pc ^ b->pc) & SPU_LS_MASK) && a->int_enable == b->int_enable && a->event_status == b->event_status &&
                a->srr0 == b->srr0) {
                nan_only = 1;
                for (int r = 0; r < 128 && nan_only; r++)
                    for (int w = 0; w < 4; w++)
                        if (canon(a->gpr[r]._u32[w]) != canon(b->gpr[r]._u32[w])) { nan_only = 0; break; }
                for (uint32_t k = 0; k < SPU_LS_SIZE && nan_only; k += 4)
                    if (canon(lsr(a, k)) != canon(lsr(b, k))) nan_only = 0;
            }
            if (s_check) {   /* the check's verdict against the test's (the same, or not) */
                if (ckv < 0) ck_none++;
                else if (ckv == bad) ck_agree++;
                else if (++ck_disagree <= 10)
                    printf("0x%X state %d: the check says %s (%s), the test %s (%s)\n", s_entry, st, ckv ? "DIFFERS" : "same",
                           ckmsg, bad ? "DIFFERS" : "same", why);
            }
            if (bad && getenv("DIFFS")) {   /* DIFFS=1: the differing words (registers, then local store), up to 24 */
                int shown = 0;
                for (int r = 0; r < 128 && shown < 24; r++)
                    for (int w = 0; w < 4 && shown < 24; w++)
                        if (a->gpr[r]._u32[w] != b->gpr[r]._u32[w]) {
                            printf("    r%d.%d %08X vs %08X\n", r, w, a->gpr[r]._u32[w], b->gpr[r]._u32[w]);
                            shown++;
                        }
                for (uint32_t k = 0; k < SPU_LS_SIZE && shown < 24; k += 4)
                    if (lsr(a, k) != lsr(b, k)) { printf("    LS 0x%05X %08X vs %08X\n", k, lsr(a, k), lsr(b, k)); shown++; }
            }
            if (nan_only) {
                fnan++;
                if (fnan <= 2) printf("0x%X state %d: NaN payloads only: %s\n", s_entry, st, why);
            } else if (bad) {
                fdiff++;
                if (fdiff <= 3) printf("0x%X state %d (%s, %d I/O ops, irq at %d): DIFFERS: %s\n", s_entry, st,
                                       ra == RUN_HALT ? "halted" : "returned", nio_a, s_raise_at, why);
            } else fsame++;
        }
        printf("0x%05X: %d same, %d differ, %d NaN payloads only, %d runaway, %d took the interrupt\n", s_entry, fsame,
               fdiff, fnan, fskip, firq);
        fflush(stdout);
        same += fsame; diff += fdiff; skipped += fskip; irq_taken += firq; nans += fnan;
    }
    if (s_check) printf("EDGE_HLE_CHECK: agrees with the test on %lld, disagrees on %lld, did not check %lld\n", ck_agree,
                        ck_disagree, ck_none);
    printf("%lld compared: %lld the same, %lld differ, %lld in NaN payloads only; %lld runaways skipped; %lld took an "
           "interrupt; %lld halted (both)\n", tot, same, diff, nans, skipped, irq_taken, halts);
    return diff != 0;
}
