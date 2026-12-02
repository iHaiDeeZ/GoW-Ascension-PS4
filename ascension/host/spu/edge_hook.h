/* Native code inside the lifted EDGE job (module 218, src/spu/jobmod_7868e9b847d1_e6D98): hooks at its loops.
 *
 * tools/edge_hooks.py puts a hook in the lifted source just before a loop's label (or at a function's entry): the
 * native does the loop on ctx->gpr and the local store and returns nonzero, and the lifted code reloads its register
 * locals from ctx->gpr and goes on where the loop would have ended; 0 and the lifted loop runs as it always did. At
 * a label every SPU register is current in ctx->gpr (the lifter stores each register at its last write in a block:
 * ps3kit/tools/spu_lifter.py, xregs "hya"), so a native there sees the whole state.
 *
 * The natives are otavix010's, from the PC port gow-ascension-pc (port/edge; MIT: edge_otavix/LICENSE), written for
 * the same EDGE job (their 1.04 ELF has it at 0x72DF80): its functions are at the same local-store addresses here
 * and the loops read instruction for instruction the same. Their headers are kept as they are; what they expect
 * from their port is below.
 *
 * GOWA_EDGE (env.txt; the lab's "edge" command switches it live):
 *   1  on (the default)
 *   0  off: the lifted code only
 * GOWA_EDGE_OFF=name,name: these hooks off (a name or its start, as the lab lists them: "73E0", "D640/D92C").
 * SPU_FAST_FP=0 turns them all off: the float natives count on the SPU float mode (round to zero, FTZ, DAZ).
 *
 * A shipped build has nothing else on the native path: no counts, no comparison. The check build (EDGE_NATIVE_CHECK=1
 * among the SPU defines, and `tools/edge_hooks.py apply --check`, which adds the comparison points; without the
 * loop pass of tools/spu_loop_regs.py, whose loops keep registers off ctx->gpr) adds GOWA_EDGE=2:
 *   2  check: a hook runs its native on the state as it is, keeps what the native made, puts the state back and
 *      lets the lifted loop run; where the lifted code arrives (the loop's exit; for a native that leaves the last
 *      pass to the lifted code, the loop head with the native's counters) the two are compared, every register and
 *      the whole local store. Slow (three copies of the local store a check): GOWA_EDGE_CHECK_EVERY=n checks every
 *      n-th call of a hook. The lab's "edge" lists the counts; "[edge-check]" lines in the log say what differed.
 * v00.19, the check build at the user's save: 8 natives, ~2.5 million comparisons, the local store and the exit equal
 * every time; the registers that differed are the loops' temporaries, dead after them (read off the lifted code). */
#ifndef GOWA_EDGE_HOOK_H
#define GOWA_EDGE_HOOK_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef EDGE_NATIVE_CHECK
#define EDGE_NATIVE_CHECK 0
#endif
#define EDGE_HOOK_MAX 128

typedef int (*edge_native_fn)(spu_context* ctx);

typedef struct edge_hook_stat {
    volatile uint64_t calls, done;                    /* calls of the hook, natives that did the work */
    volatile uint64_t declined, dirty;                /* natives that returned 0; ...having changed the state */
    volatile uint64_t checked, ok, bad_ls, bad_k;     /* check mode: compared, equal, local store or exit differed */
    volatile uint64_t nomatch, lost;                  /* the lifted loop never reached the native's state; left */
    volatile uint64_t regs_or[2];                     /* registers that differed in some check */
    volatile uint64_t ls_lines;                       /* 16-byte local-store lines that differed, all checks */
    volatile uint32_t reported;
    uint32_t pad_[5];                                 /* 128 bytes: two cache lines a hook */
} edge_hook_stat;

extern int g_edge_mode;                    /* -1 not read yet, 0 off, 1 on, 2 check */
extern uint64_t g_edge_off[EDGE_HOOK_MAX / 64];   /* a bit a hook: off */
#define EDGE_OFF(id) (g_edge_off[(id) >> 6] >> ((id) & 63) & 1u)
extern edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];

int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx);   /* the first call, and check mode */
void edge_check_at(int id, int k, spu_context* ctx);
void edge_check_match(int id, spu_context* ctx);
void edge_check_miss(int id, spu_context* ctx);
void edge_hook_name(int id, const char* name);   /* each hooked module names its hooks at startup */
void edge_native_lab(const char* arg, char* out, size_t size);   /* the lab's "edge" */

/* The hook: the native's result (0: the lifted code runs). */
static inline __attribute__((always_inline)) int edge_hook(int id, edge_native_fn fn, spu_context* ctx)
{
    const int mode = *(volatile int*)&g_edge_mode;
    if (__builtin_expect(mode == 1, 1)) {
        if (EDGE_OFF(id))
            return 0;
#if EDGE_NATIVE_CHECK
        const int r = fn(ctx);
        edge_hook_stat* s = &g_edge_stat[id];
        s->calls++;
        if (r)
            s->done++;
        return r;
#else
        return fn(ctx);
#endif
    }
    return mode == 0 ? 0 : edge_hook_slow(id, fn, ctx);
}

#if EDGE_NATIVE_CHECK
/* Check mode's comparison points: where the lifted code arrives instead of the native's exit k; at a loop head,
 * once the lifted loop has the registers the native changed; after the loop, if it never did. */
#define EDGE_CHECKING() __builtin_expect(*(volatile int*)&g_edge_mode == 2, 0)
#define EDGE_POST_AT(id, k) do { if (EDGE_CHECKING()) edge_check_at((id), (k), ctx); } while (0)
#define EDGE_POST_MATCH(id) do { if (EDGE_CHECKING()) edge_check_match((id), ctx); } while (0)
#define EDGE_POST_MISS(id) do { if (EDGE_CHECKING()) edge_check_miss((id), ctx); } while (0)
#else
#define EDGE_POST_AT(id, k) ((void)0)
#define EDGE_POST_MATCH(id) ((void)0)
#define EDGE_POST_MISS(id) ((void)0)
#endif

/* ---- what otavix's headers expect from their port ---- */
/* their own switch (GOWA_EDGE_NATIVO) and counts (GOWA_EDGE_CONTA): the hook above does both */
#define GOWA_EDGE_NATIVO_ON_DEF 1
static inline int gowa_edge_nativo_on(void) { return 1; }
#define GOWA_EDGE_CONTA_DEF 1
static inline void gowa_edge_conta(const char* nome, volatile long* n, int feito) { (void)nome; (void)n; (void)feito; }
#ifndef SPU_LS_BASE
#define SPU_LS_BASE(c) ((c)->ls)
#endif
/* SPU_SX_RZ / SPU_SX_DAZ: the SPU threads run in the SPU float mode (MXCSR round to zero, FTZ, DAZ), which their
 * AVX2 paths count on: ours do (spu_run_with_halt) unless SPU_FAST_FP=0, and then the hooks are off. */
#if defined(SPU_ASSUME_SPU_FP) && (defined(__x86_64__) || defined(_M_X64))
#define SPU_SX_RZ 1
#define SPU_SX_DAZ 1
#endif
/* their lifter's "_r" float ops are the same SPU instructions (fm, fa, fma...) as the plain ones; ours, the ones the
 * lifted code here uses, so a native's fallback for an out-of-range group computes what the lifted loop does */
#define spu_fa_r spu_fa
#define spu_fs_r spu_fs
#define spu_fm_r spu_fm
#define spu_fma_r spu_fma
#define spu_fms_r spu_fms
#define spu_fnms_r spu_fnms
/* their plugin natives read the plugin's own tables at <the address in their lift> + g_spu_hot_reloc, their runtime's
 * load offset of a plugin lifted at 0x30000; ours are lifted at 0x20000 and run at <address> + ctx->pic_delta */
#define g_spu_hot_reloc ((int32_t)ctx->pic_delta - 0x10000)
/* their plugin headers count with MSVC's interlocked increment */
#if !defined(_MSC_VER) && !defined(_InterlockedIncrement)
#define _InterlockedIncrement(p) __atomic_add_fetch((p), 1, __ATOMIC_RELAXED)
#endif

#ifdef __cplusplus
}
#endif

#endif
