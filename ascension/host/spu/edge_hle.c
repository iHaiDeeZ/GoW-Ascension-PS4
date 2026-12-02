/* EDGE_HLE's runtime side (host/spu/edge_hle.h says what it is): the switch, putting the stubs in the registry,
 * taking an interrupt in merged code, EDGE_HLE_CHECK, the counts and the lab's "edge hle". The merged code itself is
 * host/spu/edge_hle_merged.c (tools/edge_hle_gen.py). */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "edge_hle.h"
#include "spu_iojrn.h"

#define EH_IMG 218                          /* the EDGE job module's image (jobmods_register.c) */
#define EH_ENTRY 0xAD98u                    /* the job's entry */

int g_edge_hle_mode = -1;
volatile int g_edge_hle_land_n;
int g_edge_hle_stats;
static int s_installed;                     /* the stubs are in the registry (edge_hle_install) */
static int s_ab;

typedef void (*eh_fn)(spu_context*);
extern eh_fn spu_replace_function(int image_id, uint32_t addr, eh_fn fn);   /* spu_channels.c */
void spu_drain_call(spu_context* ctx, uint32_t return_pc);                   /* spu_drain.c */
extern void (*g_ld_edge_hle_window_cb)(int on);                             /* rsx_live_draw.c (EDGE_HLE_AB) */
extern unsigned long long ps3_ms_now(void);
extern void spu_mfc_release(spu_context* ctx);                              /* spu_channels.c */

/* ---- counts (EDGE_HLE_STATS) ---- */
static volatile long long s_jobs[2], s_resumes, s_landed, s_deferred, s_lost, s_bad, s_falloff;
void eh_window(int on);

void eh_note_entry(uint32_t pc, int merged)
{
    if (pc == EH_ENTRY) __atomic_add_fetch(&s_jobs[merged ? 1 : 0], 1, __ATOMIC_RELAXED);
    else if (merged) __atomic_add_fetch(&s_resumes, 1, __ATOMIC_RELAXED);
    if (pc == EH_ENTRY && !s_ab) {   /* no A/B windows to print with: every 5 s from here */
        static volatile unsigned long long s_t0;
        static volatile long s_n;
        if ((__atomic_add_fetch(&s_n, 1, __ATOMIC_RELAXED) & 1023) == 0) {
            const unsigned long long now = ps3_ms_now();
            unsigned long long t0 = s_t0;
            if (!t0) __atomic_compare_exchange_n(&s_t0, &t0, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
            else if (now - t0 >= 5000 && __atomic_compare_exchange_n(&s_t0, &t0, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                eh_window(2);
            }
        }
    }
}

void eh_window(int on)
{
    if (!g_edge_hle_stats) return;
    fprintf(stderr, "[edge-hle] %s: jobs merged %lld, lifted %lld; resumed in merged code %lld; interrupts taken in it "
                    "%lld (deferred %lld, came back elsewhere %lld); bad entries %lld, pieces without an exit %lld\n",
            on == 2 ? "5 s" : on ? "window ON" : "window OFF",
            __atomic_exchange_n(&s_jobs[1], 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_jobs[0], 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_resumes, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_landed, 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_deferred, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_lost, 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_bad, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_falloff, 0, __ATOMIC_RELAXED));
}

/* ---- the switch ---- */
int eh_mode_init(void)
{
    const char* e = getenv("EDGE_HLE");
    int m = e && *e && *e != '0';
    if (m && !s_installed) m = 0;   /* the stubs were not put in at boot: the lifted job */
    __atomic_store_n(&g_edge_hle_mode, m, __ATOMIC_RELEASE);
    return m;
}

/* Before any SPU code runs (ascension_pre_main): with EDGE_HLE on, each merged piece's stub in place of the lifted
 * piece in the registry, so the job manager's branch to the job and every other branch into a piece reach it.
 * EDGE_HLE off at boot: nothing changes, the lifted job runs as before (and cannot be switched on later). */
void edge_hle_install(void)
{
    const char* e = getenv("EDGE_HLE");
    const int on = e && *e && *e != '0';
    if (!on) {
        __atomic_store_n(&g_edge_hle_mode, 0, __ATOMIC_RELEASE);
        return;
    }
#ifdef EDGE_HLE_STALE
    /* CMakeLists.txt: tools/edge_hle_gen.py could not make edge_hle_merged.c from this lift at configure */
    fprintf(stderr, "[edge-hle] host/spu/edge_hle_merged.c is not made from this build's lift of module 218 "
                    "(tools/edge_hle_gen.py failed at configure): EDGE_HLE stays off\n");
    __atomic_store_n(&g_edge_hle_mode, 0, __ATOMIC_RELEASE);
    return;
#endif
    e = getenv("EDGE_HLE_STATS");
    g_edge_hle_stats = e && *e == '1';
    e = getenv("EDGE_HLE_AB");
    s_ab = e && *e == '1';
    if (s_ab) g_ld_edge_hle_window_cb = eh_window;
    e = getenv("EDGE_HLE_CHECK");
    const int check = e && atoi(e) > 0 ? atoi(e) : 0;
    int n = 0, odd = 0;
    for (const edge_hle_stub* s = g_edge_hle_stubs; s->stub; s++) {
        const eh_fn old = spu_replace_function(EH_IMG, s->addr, s->stub);
        if (old == s->lifted) n++;
        else {
            odd++;
            if (old) spu_replace_function(EH_IMG, s->addr, old);   /* not the lifted piece it stands for: leave it */
        }
    }
    s_installed = n > 0;
    if (s_installed) g_edge_hle_check = check;
    fprintf(stderr, "[edge-hle] EDGE job module 218 as merged code (tools/edge_hle_gen.py, lift %s): %d functions, %d of "
                    "%d pieces' stubs in the registry%s%s%s", g_edge_hle_src_hash, g_edge_hle_nfuncs, n, g_edge_hle_nstubs,
            odd ? " (others not the lifted function they stand for: left as they were)" : "",
            s_ab ? "; EDGE_HLE_AB: on and off in turns" : "", g_edge_hle_stats ? "; EDGE_HLE_STATS" : "");
    if (g_edge_hle_check) fprintf(stderr, "; EDGE_HLE_CHECK: every %d-th job of each SPU thread checked", g_edge_hle_check);
    fprintf(stderr, "\n");
    __atomic_store_n(&g_edge_hle_mode, s_installed, __ATOMIC_RELEASE);
}

/* ---- an interrupt taken in merged code ----
 * The lifted job takes a pending interrupt where the drain loop steps to the next piece. The merged job does the
 * same at the same transfer: a nested drain whose step is the transfer to pc takes it (spu_take_interrupt, the same
 * deferrals), runs the job manager's handler, and the handler's return to pc comes through spu_indirect_branch -- its
 * register restore included -- to pc's stub, which lands instead of running the piece; without an interrupt taken
 * the step function lands. Either way the drain returns to EH_LAND_PC and the merged code goes on at pc. */
static SPU_THREAD_LOCAL struct { spu_context* ctx; uint32_t pc, depth; uintptr_t sp; } t_land;

static void eh_land_clear(void)
{
    if (t_land.ctx) {
        t_land.ctx = NULL;
        __atomic_sub_fetch(&g_edge_hle_land_n, 1, __ATOMIC_RELAXED);
    }
}

int eh_land_take(spu_context* ctx, uint32_t pc)
{
    if (!t_land.ctx) return 0;
    /* A landing left armed by a nested drain that never came back -- a halt or a stack reset longjmped past
     * eh_irq_land -- is no landing: its frame is gone, and a landing always runs deeper than it (the stack grows
     * down). The job's entry is never a landing either. */
    if ((uintptr_t)__builtin_frame_address(0) >= t_land.sp || pc == EH_ENTRY) {
        eh_land_clear();
        return 0;
    }
    if (t_land.ctx != ctx || t_land.pc != pc || t_land.depth != ctx->host_depth) return 0;
    eh_land_clear();
    ctx->pc = EH_LAND_PC;
    return 1;
}

static void eh_land_step(spu_context* ctx)   /* the step's function: the interrupt was not taken (deferred) */
{
    if (t_land.ctx == ctx) {
        eh_land_clear();
        if (g_edge_hle_stats) __atomic_add_fetch(&s_deferred, 1, __ATOMIC_RELAXED);
    }
    ctx->pc = EH_LAND_PC;
}

void eh_irq_land(spu_context* ctx, uint32_t pc, uint32_t dr, int any)
{
    if (t_land.ctx) eh_land_clear();
    t_land.ctx = ctx; t_land.pc = pc; t_land.depth = ctx->host_depth;
    t_land.sp = (uintptr_t)__builtin_frame_address(0);
    __atomic_add_fetch(&g_edge_hle_land_n, 1, __ATOMIC_RELAXED);
    ctx->pc = pc;
    g_spu_trampoline_fn = eh_land_step;
    spu_drain_call(ctx, EH_LAND_PC);
    if (t_land.ctx == ctx) {   /* back without landing: cannot happen while the handler returns to pc */
        eh_land_clear();
        if (g_edge_hle_stats) __atomic_add_fetch(&s_lost, 1, __ATOMIC_RELAXED);
        static volatile int said;
        if (!__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED))
            fprintf(stderr, "[edge-hle] an interrupt taken at 0x%05X came back elsewhere (pc 0x%05X); going on at 0x%05X\n",
                    pc, ctx->pc & SPU_LS_MASK, pc);
    } else if (g_edge_hle_stats) __atomic_add_fetch(&s_landed, 1, __ATOMIC_RELAXED);
    ctx->pc = pc;
    ctx->drain_ret_pc = dr;
    g_spu_drain_anyret = any;
}

/* ---- EDGE_HLE_CHECK=n: the merged job against the lifted one, on the console's own jobs ----
 * Every n-th job of an SPU thread: the lifted job runs -- the game goes on with its result -- with every guest I/O
 * it makes journaled through the runtime's I/O-journal hooks (spu_iojrn.h, as spu_fnrec.c's FNR2 recorder: DMA with
 * the bytes it moved, lock-line atomics with the line, channel reads and counts, interrupts taken, the kernel
 * service, the decrementer). Then, on the same thread, the merged job runs from a copy of the job's starting context
 * with that journal served instead of main memory, the channels other processors feed and the decrementer: every
 * DMA, atomic, channel read and interrupt must come in the same order with the same operands, a PUT or atomic store
 * with the same bytes (the run stops at the first that does not). Then the two end states are compared. The SPU
 * thread runs both, one after the other: the job costs about twice as much, every n-th time. */
enum { CK_GET = 1, CK_PUT, CK_DMA, CK_GETLLAR, CK_PUTLLC, CK_PUTLLUC, CK_RDCH, CK_RCHCNT, CK_IRQ, CK_KSVC };
#define CK_F_XFER 1u           /* the DMA moved data */
#define CK_F_RESV 2u           /* GETLLAR left a reservation */
#define CK_F_NONE 4u           /* the atomic was not done (its real operation said 0) */
#define CK_NODATA 0xFFFFFFFFu
#define CK_IO_CAP (1u << 20)   /* journal entries a job */
#define CK_BLOB_CAP (48u << 20) /* bytes a job */

typedef struct {
    uint8_t  kind, flags;
    uint16_t tag;
    uint32_t cmd;              /* the MFC command, the channel, the interrupt's events, the service's pc */
    uint32_t lsa, size, result, data, lr;
    uint32_t ev;               /* event bits that came up during the operation: the replay raises them there too */
    uint64_t ea;               /* an interrupt: its target */
} ck_io;

typedef struct {
    int mode;                  /* 0 none, 1 the lifted run, 2 the merged run */
    spu_context* run;          /* that run's context */
    uintptr_t sp;              /* the check's frame: a mode left by a run that never came back is dropped */
    unsigned long long jobs;   /* jobs seen on this thread */
    int full;                  /* the journal hit a cap: no merged run */
    int last;                  /* the last check: -1 none, 0 the same, 1 not */
    spu_context* in;           /* the job's starting context */
    spu_context* cc;           /* the merged run's context */
    ck_io* io; uint32_t nio, capio, i;
    uint8_t* blob; uint32_t nblob, capblob;
    uint32_t* dec; uint32_t ndec, capdec, deci;
    uint32_t nirq;
    int bad;
    char msg[320];
    jmp_buf abort;
    const spu_iojrn_ops* prev;                    /* the journal in place before (a test's): the lifted run's I/O goes
                                                   * through it */
    uint32_t (*prev_dec)(spu_context*, uint32_t);
} eh_ck;

int g_edge_hle_check;
volatile int g_edge_hle_ck_n;
static SPU_THREAD_LOCAL eh_ck* t_ck;
static volatile long long s_ck_jobs, s_ck_same, s_ck_diff, s_ck_nan, s_ck_full, s_ck_skip, s_ck_drop;
static volatile int s_ck_said;
static volatile unsigned long long s_ck_t0;

static const char* ck_name(int k)
{
    static const char* nm[] = { "?", "GET", "PUT", "DMA", "GETLLAR", "PUTLLC", "PUTLLUC", "RDCH", "RCHCNT", "IRQ", "KSVC" };
    return k >= 0 && k <= CK_KSVC ? nm[k] : "?";
}

/* SPU float words a NaN made (the approximate float ops of module 218 give NaN payloads, and signs of the
 * saturated results built from them, by the compiler's operand order: see edge_gowa/tests/test_edge_hle.c) */
static int ck_nanword(uint32_t a, uint32_t b)
{
    const int na = ((a >> 23) & 0xFFu) == 0xFFu, nb = ((b >> 23) & 0xFFu) == 0xFFu;
    if (na && nb) return 1;
    return (a & 0x7FFFFFFFu) == 0x7F7FFFFFu && (b & 0x7FFFFFFFu) == 0x7F7FFFFFu;
}
static int ck_nan_only(const uint8_t* a, const uint8_t* b, uint32_t n)   /* n: a multiple of 4 */
{
    for (uint32_t i = 0; i + 4 <= n; i += 4) {
        const uint32_t x = (uint32_t)a[i] << 24 | a[i + 1] << 16 | a[i + 2] << 8 | a[i + 3];
        const uint32_t y = (uint32_t)b[i] << 24 | b[i + 1] << 16 | b[i + 2] << 8 | b[i + 3];
        if (x != y && !ck_nanword(x, y)) return 0;
    }
    return 1;
}

static void ck_add(eh_ck* k, spu_context* ctx, int kind, uint32_t flags, uint32_t cmd, uint32_t lsa, uint64_t ea,
                   uint32_t size, uint32_t result, uint32_t ev, const uint8_t* data, uint32_t n)
{
    if (k->full) return;
    if (k->nio == k->capio) {
        const uint32_t c = k->capio ? k->capio * 2 : 1024;
        ck_io* p = c <= CK_IO_CAP ? (ck_io*)realloc(k->io, sizeof(ck_io) * c) : NULL;
        if (!p) { k->full = 1; return; }
        k->io = p; k->capio = c;
    }
    ck_io* e = &k->io[k->nio];
    e->kind = (uint8_t)kind; e->flags = (uint8_t)flags; e->tag = (uint16_t)(ctx->mfc_tag & 31u);
    e->cmd = cmd; e->lsa = lsa; e->ea = ea; e->size = size; e->result = result; e->ev = ev;
    e->lr = ctx->gpr[0]._u32[0] & SPU_LS_MASK;
    e->data = CK_NODATA;
    if (data && n) {
        if ((uint64_t)k->nblob + n > k->capblob) {
            uint64_t c = k->capblob ? k->capblob : (256u << 10);
            while (c < (uint64_t)k->nblob + n) c *= 2;
            uint8_t* p = c <= CK_BLOB_CAP ? (uint8_t*)realloc(k->blob, (size_t)c) : NULL;
            if (!p) { k->full = 1; return; }
            k->blob = p; k->capblob = (uint32_t)c;
        }
        memcpy(k->blob + k->nblob, data, n);
        e->data = k->nblob;
        k->nblob += n;
    }
    k->nio++;
}

/* the MFC's malformed-transfer rule (spu_dma.h; as spu_fnrec.c): such a transfer moves nothing */
static int ck_malformed(uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd)
{
    static int lax = -1;
    if (lax < 0) lax = getenv("SPU_DMA_LAX") ? 1 : 0;
    if (lax) return 0;
    const int put = (cmd & 0x20) && !(cmd & 0x40);
    return size == 0 || size > 0x4000 || (size >= 16 && (size & 15)) || (((lsa ^ (uint32_t)ea) & 15) != 0) ||
           (put && (uint32_t)ea < 0x10000u);
}
static int ck_dma_kind(uint32_t cmd)
{
    if ((cmd & 0xFFFFu) == MFC_SDCRZ_CMD) return CK_DMA;
    if (cmd & 0x40) return CK_GET;
    if (cmd & 0x20) return CK_PUT;
    return CK_DMA;
}
static int ck_atomic_kind(uint32_t cmd)
{
    return cmd == MFC_GETLLAR_CMD ? CK_GETLLAR : cmd == MFC_PUTLLC_CMD ? CK_PUTLLC : CK_PUTLLUC;
}

/* ---- the lifted run: the real operations (or the test's), journaled ---- */
static int ck_rec_dma(spu_context* ctx, uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd, spu_iojrn_dma_fn real)
{
    eh_ck* k = t_ck;
    const uint32_t ev0 = ctx->event_status;
    const int rc = k->prev ? k->prev->dma(ctx, lsa, ea, size, cmd, real) : real(ctx, lsa, ea, size, cmd);
    const int kind = ck_dma_kind(cmd);
    const uint32_t l = lsa & SPU_LS_MASK;
    const int xfer = rc == 0 && kind != CK_DMA && !ck_malformed(lsa, ea, size, cmd) && size && size <= 0x4000 &&
                     l + size <= SPU_LS_SIZE;
    ck_add(k, ctx, kind, xfer ? CK_F_XFER : 0, cmd, lsa, ea, size, (uint32_t)rc, ctx->event_status & ~ev0,
           xfer ? ctx->ls + l : NULL, xfer ? size : 0);
    return rc;
}
static int ck_rec_atomic(spu_context* ctx, uint32_t cmd, spu_iojrn_atomic_fn real)
{
    eh_ck* k = t_ck;
    const uint32_t ea = ctx->mfc_eal & ~127u, lsa = ctx->mfc_lsa & SPU_LS_MASK, ev0 = ctx->event_status;
    const int rc = k->prev ? k->prev->atomic(ctx, cmd, real) : real(ctx, cmd);
    const uint32_t ev = ctx->event_status & ~ev0;
    if (rc && lsa + 128u <= SPU_LS_SIZE)
        ck_add(k, ctx, ck_atomic_kind(cmd), ctx->resv_valid ? CK_F_RESV : 0, cmd, lsa, ea, 128, ctx->atomic_stat, ev,
               ctx->ls + lsa, 128);
    else
        ck_add(k, ctx, ck_atomic_kind(cmd), CK_F_NONE, cmd, lsa, ea, 0, (uint32_t)rc, ev, NULL, 0);
    return rc;
}
static uint32_t ck_rec_rdch(spu_context* ctx, uint32_t ch, spu_iojrn_ch_fn real)
{
    eh_ck* k = t_ck;
    const uint32_t ev0 = ctx->event_status;
    const uint32_t v = k->prev ? k->prev->rdch(ctx, ch, real) : real(ctx, ch);
    ck_add(k, ctx, CK_RDCH, 0, ch, 0, 0, 0, v, ctx->event_status & ~ev0, NULL, 0);
    return v;
}
static uint32_t ck_rec_rchcnt(spu_context* ctx, uint32_t ch, spu_iojrn_ch_fn real)
{
    eh_ck* k = t_ck;
    const uint32_t ev0 = ctx->event_status;
    const uint32_t v = k->prev ? k->prev->rchcnt(ctx, ch, real) : real(ctx, ch);
    ck_add(k, ctx, CK_RCHCNT, 0, ch, 0, 0, 0, v, ctx->event_status & ~ev0, NULL, 0);
    return v;
}
static void ck_rec_irq(spu_context* ctx, uint32_t srr0, uint32_t target)
{
    eh_ck* k = t_ck;
    if (k->prev && k->prev->irq) k->prev->irq(ctx, srr0, target);
    k->nirq++;
    ck_add(k, ctx, CK_IRQ, 0, ctx->event_status & ctx->event_mask, srr0, target, 0, ctx->event_status, 0, NULL, 0);
}
static void ck_rec_ksvc(spu_context* ctx, uint32_t pc, void (*real)(spu_context*))
{
    eh_ck* k = t_ck;
    if (k->prev && k->prev->ksvc) k->prev->ksvc(ctx, pc, real);
    else real(ctx);
    uint8_t d[144];
    memcpy(d, ctx->ls + 0x100, 128);
    memcpy(d + 128, &ctx->gpr[3], 16);
    ck_add(k, ctx, CK_KSVC, 0, pc, 0x100, 0, 144, ctx->gpr[3]._u32[0], 0, d, 144);
}
static uint32_t ck_rec_dec(spu_context* ctx, uint32_t v)
{
    eh_ck* k = t_ck;
    if (k->prev_dec) v = k->prev_dec(ctx, v);
    if (k->full) return v;
    if (k->ndec == k->capdec) {
        const uint32_t c = k->capdec ? k->capdec * 2 : 256;
        uint32_t* p = c <= CK_IO_CAP ? (uint32_t*)realloc(k->dec, sizeof(uint32_t) * c) : NULL;
        if (!p) { k->full = 1; return v; }
        k->dec = p; k->capdec = c;
    }
    k->dec[k->ndec++] = v;
    return v;
}
static const spu_iojrn_ops s_ck_rec = { ck_rec_dma, ck_rec_atomic, ck_rec_rdch, ck_rec_rchcnt, ck_rec_irq, NULL,
                                        ck_rec_ksvc };

/* ---- the merged run: the journal served ---- */
static __attribute__((noreturn)) void ck_fail(eh_ck* k, const char* fmt, ...)
{
    if (!k->bad) {
        k->bad = 1;
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(k->msg, sizeof k->msg, fmt, ap);
        va_end(ap);
    }
    longjmp(k->abort, 1);   /* out of the merged run: it went another way, and serving it on could only spin */
}
static const ck_io* ck_next(eh_ck* k, spu_context* ctx, int kind, uint32_t cmd)
{
    if (k->i >= k->nio)
        ck_fail(k, "I/O #%u: %s 0x%X (lr 0x%05X) after the lifted job's last (%u)", k->i, ck_name(kind), cmd,
                ctx->gpr[0]._u32[0] & SPU_LS_MASK, k->nio);
    const ck_io* e = &k->io[k->i];
    if (e->kind != kind || e->cmd != cmd)
        ck_fail(k, "I/O #%u: %s 0x%X (lr 0x%05X) where the lifted job made %s 0x%X (lsa 0x%05X ea 0x%08llX, lr 0x%05X)",
                k->i, ck_name(kind), cmd, ctx->gpr[0]._u32[0] & SPU_LS_MASK, ck_name(e->kind), e->cmd, e->lsa,
                (unsigned long long)e->ea, e->lr);
    k->i++;
    return e;
}
extern void spu_overlay_note_get(spu_context*, uint32_t, const uint8_t*, uint32_t);   /* spu_channels.c */
static int ck_rep_dma(spu_context* ctx, uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd, spu_iojrn_dma_fn real)
{
    (void)real;
    eh_ck* k = t_ck;
    const int kind = ck_dma_kind(cmd);
    const ck_io* e = ck_next(k, ctx, kind, cmd);
    if (e->lsa != lsa || e->ea != ea || e->size != size)
        ck_fail(k, "I/O #%u: %s lsa 0x%05X ea 0x%08llX size 0x%X, the lifted job's lsa 0x%05X ea 0x%08llX size 0x%X",
                k->i - 1, ck_name(kind), lsa, (unsigned long long)ea, size, e->lsa, (unsigned long long)e->ea, e->size);
    if ((e->flags & CK_F_XFER) && e->data != CK_NODATA) {
        const uint32_t l = lsa & SPU_LS_MASK;
        const uint8_t* src = k->blob + e->data;
        if (kind == CK_GET) {
            memcpy(ctx->ls + l, src, size);
            /* as the real GET does (spu_dma.h): code it brings marks its lifted functions resident. Not when the
             * run's I/O was a test's, which does not either. */
            if (!k->prev) spu_overlay_note_get(ctx, (uint32_t)ea, ctx->ls + l, size);
        } else if (kind == CK_PUT && memcmp(ctx->ls + l, src, size)) {
            uint32_t b = 0;
            while (b < size && ctx->ls[l + b] == src[b]) b++;
            const int nan = !(size & 3) && !(l & 3) && ck_nan_only(ctx->ls + l, src, size);
            ck_fail(k, "I/O #%u: PUT ea 0x%08llX size 0x%X (lr 0x%05X): the merged job's bytes differ from +0x%X%s",
                    k->i - 1, (unsigned long long)ea, size, ctx->gpr[0]._u32[0] & SPU_LS_MASK, b,
                    nan ? " (NaN payloads only)" : "");
        }
    }
    ctx->event_status |= e->ev;
    return (int)e->result;
}
static int ck_rep_atomic(spu_context* ctx, uint32_t cmd, spu_iojrn_atomic_fn real)
{
    (void)real;
    eh_ck* k = t_ck;
    const int kind = ck_atomic_kind(cmd);
    const ck_io* e = ck_next(k, ctx, kind, cmd);
    const uint32_t ea = ctx->mfc_eal & ~127u, lsa = ctx->mfc_lsa & SPU_LS_MASK;
    if (e->ea != ea || e->lsa != lsa)
        ck_fail(k, "I/O #%u: %s ea 0x%08X lsa 0x%05X, the lifted job's ea 0x%08llX lsa 0x%05X", k->i - 1, ck_name(kind),
                ea, lsa, (unsigned long long)e->ea, e->lsa);
    ctx->event_status |= e->ev;
    if (e->flags & CK_F_NONE) return (int)e->result;
    const uint8_t* line = e->data != CK_NODATA ? k->blob + e->data : NULL;
    if (!line) ck_fail(k, "I/O #%u: no line in the journal", k->i - 1);
    if (kind == CK_GETLLAR) {
        memcpy(ctx->ls + lsa, line, 128);
        memcpy(ctx->resv_line, line, 128);
        ctx->resv_ea = ea;
        ctx->resv_valid = (e->flags & CK_F_RESV) ? 1 : 0;
        ctx->dbg_getllar++;
    } else {
        if (memcmp(ctx->ls + lsa, line, 128)) {
            uint32_t b = 0;
            while (b < 128 && ctx->ls[lsa + b] == line[b]) b++;
            ck_fail(k, "I/O #%u: %s ea 0x%08X: the merged job's line differs from +0x%X%s", k->i - 1, ck_name(kind), ea,
                    b, ck_nan_only(ctx->ls + lsa, line, 128) ? " (NaN payloads only)" : "");
        }
        ctx->resv_valid = 0;
    }
    ctx->atomic_stat = e->result;
    return 1;
}
/* The channels other processors feed come from the journal; the run computes the rest and they must agree. */
static int ck_external(uint32_t ch)
{
    return ch == SPU_RdInMbox || ch == SPU_RdSigNotify1 || ch == SPU_RdSigNotify2 || ch == SPU_RdEventStat;
}
static uint32_t ck_rep_ch(spu_context* ctx, uint32_t ch, spu_iojrn_ch_fn real, int kind)
{
    eh_ck* k = t_ck;
    const ck_io* e = ck_next(k, ctx, kind, ch);
    uint32_t v;
    if (ck_external(ch)) {
        /* RdEventStat: the lock-line-lost bit another processor raised lands in the context as it did then */
        if (ch == SPU_RdEventStat && kind == CK_RDCH && (e->result & 0x400u) && !(ctx->event_status & 0x400u)) {
            ctx->event_status |= 0x400u;
            ctx->resv_valid = 0;
        }
        v = e->result;
    } else {
        v = real(ctx, ch);
        if (v != e->result)
            ck_fail(k, "I/O #%u: %s ch%u = 0x%X (lr 0x%05X), the lifted job read 0x%X", k->i - 1, ck_name(kind), ch, v,
                    ctx->gpr[0]._u32[0] & SPU_LS_MASK, e->result);
    }
    ctx->event_status |= e->ev;
    return v;
}
static uint32_t ck_rep_rdch(spu_context* ctx, uint32_t ch, spu_iojrn_ch_fn real) { return ck_rep_ch(ctx, ch, real, CK_RDCH); }
static uint32_t ck_rep_rchcnt(spu_context* ctx, uint32_t ch, spu_iojrn_ch_fn real) { return ck_rep_ch(ctx, ch, real, CK_RCHCNT); }
static void ck_rep_irq(spu_context* ctx, uint32_t srr0, uint32_t target)
{
    eh_ck* k = t_ck;
    const ck_io* e = ck_next(k, ctx, CK_IRQ, ctx->event_status & ctx->event_mask);
    if (e->lsa != srr0 || e->ea != target)
        ck_fail(k, "I/O #%u: an interrupt taken at 0x%05X (to 0x%05X), the lifted job's at 0x%05X (to 0x%05llX)",
                k->i - 1, srr0, target, e->lsa, (unsigned long long)e->ea);
}
static void ck_rep_ksvc(spu_context* ctx, uint32_t pc, void (*real)(spu_context*))
{
    (void)real;
    eh_ck* k = t_ck;
    const ck_io* e = ck_next(k, ctx, CK_KSVC, pc);
    if (e->data == CK_NODATA) ck_fail(k, "I/O #%u: no service answer in the journal", k->i - 1);
    memcpy(ctx->ls + 0x100, k->blob + e->data, 128);
    memcpy(&ctx->gpr[3], k->blob + e->data + 128, 16);
}
static uint32_t ck_rep_dec(spu_context* ctx, uint32_t v)
{
    (void)ctx;
    eh_ck* k = t_ck;
    if (k->deci < k->ndec) v = k->dec[k->deci];
    k->deci++;
    return v;
}
static const spu_iojrn_ops s_ck_rep = { ck_rep_dma, ck_rep_atomic, ck_rep_rdch, ck_rep_rchcnt, ck_rep_irq, NULL,
                                        ck_rep_ksvc };

/* ---- the end states ---- */
static int ck_compare(const spu_context* a, const spu_context* b, char* msg, size_t n)   /* a lifted, b merged */
{
    for (int r = 0; r < 128; r++)
        if (memcmp(&a->gpr[r], &b->gpr[r], 16)) {
            int nan = 1;
            for (int w = 0; w < 4; w++)
                if (a->gpr[r]._u32[w] != b->gpr[r]._u32[w] && !ck_nanword(a->gpr[r]._u32[w], b->gpr[r]._u32[w])) nan = 0;
            snprintf(msg, n, "r%d %08X %08X %08X %08X, merged %08X %08X %08X %08X%s", r, a->gpr[r]._u32[0],
                     a->gpr[r]._u32[1], a->gpr[r]._u32[2], a->gpr[r]._u32[3], b->gpr[r]._u32[0], b->gpr[r]._u32[1],
                     b->gpr[r]._u32[2], b->gpr[r]._u32[3], nan ? " (NaN payloads only)" : "");
            return nan ? 2 : 1;
        }
    if (memcmp(a->ls_store, b->ls_store, SPU_LS_SIZE)) {
        uint32_t first = 0xFFFFFFFFu, lines = 0;
        int nan = 1;
        for (uint32_t o = 0; o < SPU_LS_SIZE; o += 16)
            if (memcmp(a->ls_store + o, b->ls_store + o, 16)) {
                if (first == 0xFFFFFFFFu) first = o;
                lines++;
                if (!ck_nan_only(a->ls_store + o, b->ls_store + o, 16)) nan = 0;
            }
        snprintf(msg, n, "local store from 0x%05X (%u quadwords differ)%s", first, lines, nan ? " (NaN payloads only)" : "");
        return nan ? 2 : 1;
    }
#define CK_U32(f) if (a->f != b->f) { snprintf(msg, n, #f " 0x%X, merged 0x%X", (unsigned)a->f, (unsigned)b->f); return 1; }
#define CK_MEM(f) if (memcmp(&a->f, &b->f, sizeof a->f)) { snprintf(msg, n, #f " differs"); return 1; }
    if ((a->pc ^ b->pc) & SPU_LS_MASK) { snprintf(msg, n, "pc 0x%05X, merged 0x%05X", a->pc & SPU_LS_MASK, b->pc & SPU_LS_MASK); return 1; }
    CK_U32(status) CK_U32(int_enable) CK_U32(srr0) CK_U32(event_mask) CK_U32(host_depth) CK_U32(image_id)
    CK_U32(drain_ret_pc) CK_U32(resident_ovl) CK_U32(mfc_tag_mask) CK_U32(atomic_stat) CK_U32(irq_saved)
    CK_U32(irq_resume_pc) CK_U32(list_stall_mask) CK_U32(list_stall_stat) CK_U32(stop_code)
    if ((a->event_status ^ b->event_status) & ~0x400u) {   /* the lock-line-lost bit: other processors, any time */
        snprintf(msg, n, "event_status 0x%X, merged 0x%X", a->event_status, b->event_status);
        return 1;
    }
    CK_MEM(resident_code) CK_MEM(list_stall_elem_lsa) CK_MEM(list_stall_remaining) CK_MEM(list_stall_dest_lsa)
    CK_MEM(list_stall_ea_base) CK_MEM(list_stall_cmd)
    if (a->ch_out_mbox.count != b->ch_out_mbox.count || a->ch_out_intr_mbox.count != b->ch_out_intr_mbox.count ||
        memcmp(a->ch_out_mbox.q, b->ch_out_mbox.q, sizeof a->ch_out_mbox.q) ||
        memcmp(a->ch_out_intr_mbox.q, b->ch_out_intr_mbox.q, sizeof a->ch_out_intr_mbox.q)) {
        snprintf(msg, n, "outbound mailbox differs");
        return 1;
    }
#undef CK_U32
#undef CK_MEM
    return 0;
}

static void ck_report(void)
{
    const unsigned long long now = ps3_ms_now();
    unsigned long long t0 = s_ck_t0;
    if (!t0) { __atomic_compare_exchange_n(&s_ck_t0, &t0, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - t0 < 5000 || !__atomic_compare_exchange_n(&s_ck_t0, &t0, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    fprintf(stderr, "[edge-hle-check] 5 s: jobs checked %lld: the same %lld, different %lld (%lld of them in NaN payloads "
                    "only); not compared: journal over its cap %lld, could not be copied %lld, run never came back %lld\n",
            __atomic_exchange_n(&s_ck_jobs, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_ck_same, 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_ck_diff, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_ck_nan, 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_ck_full, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_ck_skip, 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_ck_drop, 0, __ATOMIC_RELAXED));
}

static void eh_land_drop(spu_context* ctx) { if (t_land.ctx == ctx) eh_land_clear(); }

/* A check whose run never came back (a halt or a stack reset longjmped past it): its hooks off, its mode gone. */
static void ck_drop(eh_ck* k)
{
    t_spu_iojrn = k->prev;
    t_spu_dec_hook = k->prev_dec;
    if (k->mode == 2) { eh_land_drop(k->cc); spu_mfc_release(k->cc); }
    k->mode = 0;
    k->last = -1;
    __atomic_sub_fetch(&g_edge_hle_ck_n, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_ck_drop, 1, __ATOMIC_RELAXED);
}

int eh_ck_mode(spu_context* ctx)
{
    eh_ck* k = t_ck;
    if (!k || !k->mode) return 0;
    if ((uintptr_t)__builtin_frame_address(0) >= k->sp) { ck_drop(k); return 0; }   /* a run deeper than the check */
    return k->run == ctx ? k->mode : 0;
}

/* Which run of a check this thread is in: 0 none, 1 the lifted run, 2 the merged run. For natives whose results
 * are not a function of the local store alone (edge_gpu_light.c's record ring): the merged run must make the same
 * decisions and marks as the lifted run did. */
int edge_hle_check_run(void)
{
    eh_ck* k = t_ck;
    return k ? k->mode : 0;
}
extern void edge_gpu_light_check_begin(void) __attribute__((weak));

int edge_hle_check_last(char* msg, size_t size)
{
    eh_ck* k = t_ck;
    if (!k) return -1;
    if (msg && size) snprintf(msg, size, "%s", k->msg);
    return k->last;
}

/* Direct transfers (SPU_DIRECT) off while a function is called outside a drain step, as spu_fnrec.c's FNW_NO_DIRECT */
#define CK_NO_DIRECT(...) do {                                                                                 \
        if (spu_direct_on()) { const spu_direct_state _ck_ds = t_spu_direct; t_spu_direct.depth = ~0u;        \
                               __VA_ARGS__; t_spu_direct = _ck_ds; }                                           \
        else { __VA_ARGS__; }                                                                                  \
    } while (0)

int eh_check_job(spu_context* ctx, uint32_t at, void (*merged)(spu_context*, uint32_t, uint32_t),
                 void (*lifted)(spu_context*))
{
    eh_ck* k = t_ck;
    if (k && k->mode) {
        if ((uintptr_t)__builtin_frame_address(0) < k->sp) return 0;   /* inside a check's run */
        ck_drop(k);
    }
    if (!k) {
        const size_t sz = (sizeof(spu_context) + 63) & ~(size_t)63;
        k = (eh_ck*)calloc(1, sizeof *k);
        if (k) { k->in = (spu_context*)aligned_alloc(64, sz); k->cc = (spu_context*)aligned_alloc(64, sz); k->last = -1; }
        if (!k || !k->in || !k->cc) {
            if (k) { free(k->in); free(k->cc); free(k); }
            return 0;
        }
        t_ck = k;
    }
    k->last = -1;
    if (++k->jobs % (unsigned)g_edge_hle_check) return 0;
    /* what the check cannot copy or serve: an interrupt's frame or registers live, a store not the context's own,
     * a runtime without the journal hooks */
    if (ctx->irq_frame || ctx->irq_saved || ctx->ls != ctx->ls_store || !g_spu_iojrn_rt ||
        g_spu_iojrn_rt->version != SPU_IOJRN_VERSION) {
        __atomic_add_fetch(&s_ck_skip, 1, __ATOMIC_RELAXED);
        return 0;
    }
    const uint32_t ret = ctx->gpr[0]._u32[0] & SPU_LS_MASK;   /* the job manager's return point: the job ends there */
    memcpy(k->in, ctx, sizeof *ctx);
    const uint32_t tagc = g_spu_iojrn_rt->tag_completed_get(ctx);
    k->nio = k->nblob = k->ndec = k->nirq = 0;
    k->full = 0; k->bad = 0; k->msg[0] = 0; k->last = -1;
    if (edge_gpu_light_check_begin) edge_gpu_light_check_begin();
    k->prev = t_spu_iojrn;
    k->prev_dec = t_spu_dec_hook;
    g_spu_iojrn_ever = 1;   /* spu_context.h: from now on the runtime reads the journal pointer and the hooks */
    t_spu_dec_hook = ck_rec_dec;
    t_spu_iojrn = &s_ck_rec;
    k->run = ctx;
    k->sp = (uintptr_t)__builtin_frame_address(0);
    k->mode = 1;
    __atomic_add_fetch(&g_edge_hle_ck_n, 1, __ATOMIC_RELAXED);
    /* the lifted job, to its return to the job manager, as spu_fnrec.c's whole-job wrapper runs it: its transfers
     * drained here (every piece the lifted one: eh_ck_mode); the game goes on with this */
    CK_NO_DIRECT(lifted(ctx));
    spu_drain_call(ctx, ret);
    k->mode = 0;
    __atomic_sub_fetch(&g_edge_hle_ck_n, 1, __ATOMIC_RELAXED);
    t_spu_iojrn = k->prev;
    t_spu_dec_hook = k->prev_dec;
    __atomic_add_fetch(&s_ck_jobs, 1, __ATOMIC_RELAXED);
    if (k->full) {
        __atomic_add_fetch(&s_ck_full, 1, __ATOMIC_RELAXED);
        ck_report();
        return 1;
    }
    /* the merged job from the same start, on a copy, on this thread (its hot state is the context's: ctx->hot) */
    spu_context* cc = k->cc;
    memcpy(cc, k->in, sizeof *cc);
    cc->ls = cc->ls_store;
    cc->irq_frame = NULL;
    cc->ch_wait_cv = NULL;
    cc->ch_wait_lock = NULL;
    cc->mfc_engine = NULL;
    cc->mfc_engine_ctx = NULL;
    cc->rc_span_ctx = NULL;
    cc->frag_mask_ls = NULL;
    g_spu_iojrn_rt->tag_completed_set(cc, tagc);
    const spu_direct_state ds = t_spu_direct;
    const int anyret = g_spu_drain_anyret;
    k->i = 0; k->deci = 0;
    t_spu_dec_hook = ck_rep_dec;
    t_spu_iojrn = &s_ck_rep;
    k->run = cc;
    k->mode = 2;
    __atomic_add_fetch(&g_edge_hle_ck_n, 1, __ATOMIC_RELAXED);
    if (!setjmp(k->abort)) {
        CK_NO_DIRECT(merged(cc, at, ret));
        spu_drain_call(cc, ret);
    }
    k->mode = 0;
    __atomic_sub_fetch(&g_edge_hle_ck_n, 1, __ATOMIC_RELAXED);
    t_spu_iojrn = k->prev;
    t_spu_dec_hook = k->prev_dec;
    eh_land_drop(cc);
    g_spu_trampoline_fn = NULL;   /* as the lifted run left it */
    t_spu_direct = ds;
    g_spu_drain_anyret = anyret;
    spu_mfc_release(cc);
    int nan = 0;
    if (!k->bad && k->i != k->nio) {
        const ck_io* e = &k->io[k->i];
        snprintf(k->msg, sizeof k->msg, "the merged job ended after %u of the lifted job's %u I/O operations (next %s 0x%X, "
                 "lsa 0x%05X, lr 0x%05X)", k->i, k->nio, ck_name(e->kind), e->cmd, e->lsa, e->lr);
        k->bad = 1;
    }
    if (!k->bad && k->deci != k->ndec) {
        snprintf(k->msg, sizeof k->msg, "the merged job read the decrementer %u times, the lifted job %u", k->deci, k->ndec);
        k->bad = 1;
    }
    if (!k->bad) {
        const int c = ck_compare(ctx, cc, k->msg, sizeof k->msg);
        k->bad = c != 0;
        nan = c == 2;
    } else nan = strstr(k->msg, "(NaN payloads only)") != NULL;
    k->last = k->bad;
    if (k->bad) {
        __atomic_add_fetch(&s_ck_diff, 1, __ATOMIC_RELAXED);
        if (nan) __atomic_add_fetch(&s_ck_nan, 1, __ATOMIC_RELAXED);
        if (__atomic_add_fetch(&s_ck_said, 1, __ATOMIC_RELAXED) <= 20)
            fprintf(stderr, "[edge-hle-check] SPU %u job at 0x%05X (%u I/O operations, %u interrupts, returns to 0x%05X): "
                            "the merged job DIFFERS: %s\n", ctx->ls[0x1CB], at, k->nio, k->nirq, ret, k->msg);
    } else __atomic_add_fetch(&s_ck_same, 1, __ATOMIC_RELAXED);
    ck_report();
    return 1;
}

/* ---- what cannot happen ---- */
void eh_bad_entry(spu_context* ctx, uint32_t at)
{
    __atomic_add_fetch(&s_bad, 1, __ATOMIC_RELAXED);
    static volatile int said;
    if (!__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED))
        fprintf(stderr, "[edge-hle] merged code entered at 0x%05X, which its function does not hold: the lifted piece\n", at);
    int lo = 0, hi = g_edge_hle_nstubs - 1;   /* g_edge_hle_stubs is by address */
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (g_edge_hle_stubs[mid].addr == at) { g_edge_hle_stubs[mid].lifted(ctx); return; }
        if (g_edge_hle_stubs[mid].addr < at) lo = mid + 1; else hi = mid - 1;
    }
}

void eh_falloff(spu_context* ctx)
{
    (void)ctx;
    __atomic_add_fetch(&s_falloff, 1, __ATOMIC_RELAXED);
}

/* ---- the lab: "edge hle [on|off|stats]" (edge_native.c's "edge") ---- */
void edge_hle_lab(const char* arg, char* out, size_t size)
{
    while (arg && *arg == ' ') arg++;
    if (arg && (!strcmp(arg, "on") || !strcmp(arg, "off"))) {
        if (!s_installed) {
            snprintf(out, size, "edge hle: not put in at boot (EDGE_HLE=1 in env.txt and a restart)\n");
            return;
        }
        __atomic_store_n(&g_edge_hle_mode, arg[1] == 'n', __ATOMIC_RELEASE);
    }
    snprintf(out, size, "edge hle: %s (stubs %s; EDGE_HLE_AB window %s); counts since the last print: jobs merged %lld, "
                        "lifted %lld, interrupts taken in merged code %lld\n",
             g_edge_hle_mode > 0 ? "ON" : "off", s_installed ? "in" : "not in", g_ld_edge_hle_on ? "ON" : "OFF",
             s_jobs[1], s_jobs[0], s_landed);
}
