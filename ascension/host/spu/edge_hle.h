/* EDGE_HLE: the EDGE geometry job (module 218, src/spu/jobmod_7868e9b847d1_e6D98) as merged host code.
 *
 * tools/edge_hle_gen.py makes host/spu/edge_hle_merged.c from the lift as it is built (after tools/edge_hooks.py):
 * each function of the job (each call target, and the job's entry 0xAD98) is one C function, ehg_<entry>, holding the
 * lifted pieces the lifter cut it into, every statement as the lift has it (the natives' hooks included). A transfer
 * between two pieces of a function, which the lift returns to the drain loop for (spu_drain.c), is a goto here, with
 * what the drain step does that the job can see: ctx->pc, the drain's return point (ctx->drain_ret_pc, which the
 * interpreter stops at) and the interrupt check. A pending interrupt is taken at the same transfer the drain loop
 * would take it at, through a nested drain (eh_irq_land below), and the merged code goes on once the handler is
 * back. So the job makes the same register and local-store writes, channel operations, DMA and atomics in the same
 * order as the lifted job, with its interrupts at the same points; only the drain's round trips (and the
 * dispatcher's lookups for the interrupt enables and disables) are left out.
 *
 * Calls to the job's functions call their merged versions with the lift's own call bracket. Returns, calls through a
 * register (the job manager's API, the vertex plugins), transfers to code no function here holds: as the lift.
 *
 * Every merged piece has a stub, ehs_<pc>, registered for image 218 at the piece's address before the lifted module
 * registers its functions (the first registration wins in spu_lookup), so the job manager's branch to the job's
 * entry, an interrupt's return and any other branch into a piece reach the merged code -- or, with EDGE_HLE off, the
 * lifted piece.
 *
 * Switches (env.txt, read at boot; ascension_defaults.cpp sets EDGE_HLE=0 until it is checked on the console):
 *   EDGE_HLE=1          on; 0 (or unset): the lifted job, as before (nothing is put in the registry)
 *   EDGE_HLE_AB=1       on and off in turns, one [draws] window each (rsx_live_draw.c, g_ld_edge_hle_on)
 *   EDGE_HLE_STATS=1    counts: jobs merged and lifted, interrupts taken in merged code, ... every 5 s window
 *                       ([edge-hle] lines; with EDGE_HLE_AB, per window)
 *   EDGE_HLE_CHECK=n    (with EDGE_HLE=1) every n-th job of each SPU thread checked (edge_hle.c): the lifted job runs
 *                       -- the game goes on with its result -- with its I/O journaled; then the merged job runs on a
 *                       copy of the job's starting context with that journal served (GETs, atomics, the other
 *                       processors' channels and the decrementer from it; every DMA, atomic, channel read and
 *                       interrupt must come in the same order with the same operands, PUT and atomic store data
 *                       the same bytes), and the two end states are compared: registers, the whole local store, pc
 *                       and the MFC / interrupt state. [edge-hle-check] lines: each difference (the first 20), and
 *                       every 5 s the jobs checked, the same and differing.
 *
 * tools/edge_hle_gen.py must be run again whenever the lift of module 218 changes (relifted, or tools/edge_hooks.py
 * apply): the merged code is a copy of the lift's statements, hooks included. Its lift hash (g_edge_hle_src_hash)
 * says which lift it was made from; `python3 tools/edge_hle_gen.py --check` says whether it is the current one.
 */
#ifndef GOWA_EDGE_HLE_H
#define GOWA_EDGE_HLE_H

#include <stdint.h>
#include "spu_context.h"
#include "spu_helpers.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct edge_hle_stub {
    uint32_t addr;
    void (*stub)(spu_context*);
    void (*lifted)(spu_context*);
} edge_hle_stub;

/* edge_hle_merged.c (generated) */
extern const edge_hle_stub g_edge_hle_stubs[];
extern const int g_edge_hle_nstubs, g_edge_hle_nfuncs;
extern const char g_edge_hle_src_hash[];

/* edge_hle.c */
extern int g_edge_hle_mode;                  /* -1 not read yet, 0 off, 1 on */
extern volatile int g_ld_edge_hle_on;        /* EDGE_HLE_AB's window (ps3kit libs/video/rsx_live_draw.c) */
extern volatile int g_edge_hle_land_n;       /* landings armed on any thread (eh_irq_land) */
extern int g_edge_hle_stats;                 /* EDGE_HLE_STATS */
extern int g_edge_hle_check;                 /* EDGE_HLE_CHECK: every n-th job of a thread checked (0: none) */
extern volatile int g_edge_hle_ck_n;         /* threads in a check (their stubs ask eh_ck_mode) */
int  eh_ck_mode(spu_context* ctx);           /* 0 as the switch says, 1 the lifted piece, 2 the merged code */
/* EDGE_HLE_CHECK's check of the call of the function at `at` (the job's entry; any merged function in the test):
 * 1 when it ran it (the lifted way, the game going on with that result), 0 when it did not (not this one). */
int  eh_check_job(spu_context* ctx, uint32_t at, void (*merged)(spu_context*, uint32_t, uint32_t),
                  void (*lifted)(spu_context*));
int  edge_hle_check_last(char* msg, size_t size);   /* the test's: this thread's last check, -1 none 0 same 1 not */
int  eh_mode_init(void);
void eh_irq_land(spu_context* ctx, uint32_t pc, uint32_t dr, int any);
int  eh_land_take(spu_context* ctx, uint32_t pc);
void eh_bad_entry(spu_context* ctx, uint32_t at);
void eh_falloff(spu_context* ctx);
void eh_note_entry(uint32_t pc, int merged);
void edge_hle_lab(const char* arg, char* out, size_t size);   /* the lab's "edge hle ..." (edge_native.c) */

#define EH_FROM_STUB 0xFFFFFFFFu
/* An address no transfer goes to (odd): the nested drain of eh_irq_land returns there. */
#define EH_LAND_PC 0x3FFFFu

static inline __attribute__((always_inline)) int eh_active(void)
{
    const int m = g_edge_hle_mode;
    return (m > 0 || (m < 0 && eh_mode_init() > 0)) && g_ld_edge_hle_on;
}

/* The drain step's state a merged function keeps: the return point of the drain its pieces would have run in (the
 * call bracket's link for a call, the drain that called the stub otherwise) and whether that drain was an
 * interpreter's (g_spu_drain_anyret). */
#define EHG_ENTER(ctx, dr)                                                                                     \
    const uint32_t _eh_dr = (dr) == EH_FROM_STUB ? (ctx)->drain_ret_pc : ((dr) & SPU_LS_MASK);               \
    const int _eh_any = (dr) == EH_FROM_STUB ? g_spu_drain_anyret : 0

/* A transfer between two pieces of the function: what the drain step does, then the goto. */
#define EHG_STEP_(ctx, PC) do {                                                                                \
        (ctx)->pc = (PC); (ctx)->drain_ret_pc = _eh_dr; g_spu_drain_anyret = _eh_any;                          \
        if (__builtin_expect(SPU_X_IRQ(ctx), 0)) eh_irq_land((ctx), (PC), _eh_dr, _eh_any);                  \
    } while (0)
#define EHG_XFER(ctx, PC, LBL) do { EHG_STEP_(ctx, PC); goto LBL; } while (0)
/* A loop's interrupt exit (the lift's `if (SPU_X_IRQ(ctx)) { ...; return; }`): the interrupt, then the loop head. */
#define EHG_IRQ(ctx, PC, LBL) EHG_XFER(ctx, PC, LBL)
/* A transfer out of the function: as the lift, without SPU_DIRECT's tail call (the drain loop makes the step). */
#define EHG_OUT(ctx, PC, F) do { (ctx)->pc = (PC); g_spu_trampoline_fn = (F); return; } while (0)
#define EHG_OUT_IB(ctx, PCX) do { (ctx)->pc = (PCX); g_spu_trampoline_fn = spu_indirect_branch; return; } while (0)
/* An interrupt enable or disable (`ai r2, r2, 8; bie/bid r2`): to the instruction after it when r2 says so. Not
 * while an interrupt's registers are saved (irq_saved): spu_indirect_branch's full path then decides whether the
 * branch is the handler's return, and puts them back. */
#define EHG_XFER_IB1(ctx, PCX, T, LBL) do {                                                                    \
        const uint32_t _eh_t = (uint32_t)(PCX);                                                               \
        if (__builtin_expect(_eh_t == (T) && !(ctx)->irq_saved, 1)) EHG_XFER(ctx, (T), LBL);                  \
        EHG_OUT_IB(ctx, _eh_t);                                                                                \
    } while (0)
/* main's return to the crt0 (0xAE44, planted in r0 by 0xAD98): the drain would resume there (a lookup and an
 * indirect branch); go there. */
#define EHG_RET_TO(ctx, T, LBL) do {                                                                           \
        if (((ctx)->gpr[0]._u32[0] & SPU_LS_MASK) == (T) && (ctx)->host_depth && !(ctx)->irq_saved)            \
            EHG_XFER(ctx, (T), LBL);                                                                           \
        SPU_RET(ctx);                                                                                          \
    } while (0)
#define EHG_BAD_ENTRY(ctx, at) eh_bad_entry((ctx), (at))
#define EHG_FALLOFF(ctx) eh_falloff(ctx)
/* The stub at a piece's address: the landing of an interrupt taken in merged code, a check's run (its lifted run
 * the lifted piece, its merged run the merged code, whatever the switch says), the merged function, or the lifted
 * piece. */
#define EHG_STUB_(ctx, PC, G, F, DR) do {                                                                      \
        if (__builtin_expect(g_edge_hle_land_n != 0, 0) && eh_land_take((ctx), (PC))) return;                \
        if (__builtin_expect(g_edge_hle_ck_n != 0, 0)) {                                                       \
            const int _eh_m = eh_ck_mode(ctx);                                                                 \
            if (_eh_m == 1) { F(ctx); return; }                                                                \
            if (_eh_m == 2) { G((ctx), (PC), (DR)); return; }                                                  \
        }                                                                                                      \
        if (__builtin_expect(eh_active(), 1)) {                                                                \
            if (__builtin_expect(g_edge_hle_stats, 0)) eh_note_entry((PC), 1);                                \
            G((ctx), (PC), (DR)); return;                                                                      \
        }                                                                                                      \
        if (__builtin_expect(g_edge_hle_stats, 0)) eh_note_entry((PC), 0);                                    \
        F(ctx);                                                                                                \
    } while (0)
#define EHG_STUB(ctx, PC, G, F) EHG_STUB_(ctx, PC, G, F, EH_FROM_STUB)
/* The job's entry (0xAD98), which the job manager calls (bisl): the lifted job's transfers are the steps of that
 * call's drain to its link (r0), so the link is the merged job's return point (EHG_ENTER) -- the piece the stub
 * stands for runs before that drain, as here. EDGE_HLE_CHECK's sampled jobs first. */
#define EHG_STUB_ENTRY(ctx, PC, G, F) do {                                                                     \
        if (__builtin_expect(g_edge_hle_check != 0, 0) && eh_check_job((ctx), (PC), (G), (F))) return;        \
        EHG_STUB_(ctx, PC, G, F, (ctx)->gpr[0]._u32[0] & SPU_LS_MASK);                                        \
    } while (0)

#ifdef __cplusplus
}
#endif

#endif
