/* In place of gow-ascension-pc's port/edge/edge_comum.h (otavix010, MIT: LICENSE beside this file), which the
 * natives here include by name: the same helpers for our toolchains (theirs includes MSVC's <intrin.h> and counts
 * with _InterlockedIncrement). Counting and the on/off switch are the hook's (../edge_hook.h). The natives' headers
 * in this folder are theirs, unchanged. */
#ifndef GOWA_EDGE_COMUM_H
#define GOWA_EDGE_COMUM_H
#include <stdio.h>
#include <stdlib.h>
#include "../edge_hook.h"

/* the prologue of an SPU function stores the registers it saves on the stack; a whole-function native stores the
 * same. regs[k] goes to sp + desl[k]. */
static inline void gowa_edge_prologo(spu_context* ctx, uint32_t sp, const int* regs, const int* desl, int n)
{
    for (int k = 0; k < n; k++) spu_ls_write128(ctx, sp + (uint32_t)desl[k], ctx->gpr[regs[k]]);
}
#endif
