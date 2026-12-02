/* EDGE's vertex lighting on the GPU (v00.29, GOWA_EDGE_GPU; host/spu/edge_gpu_light.c): the hook at the entry of module
 * 218's 0x73E0, the lighting stage, put in the lift by tools/edge_hooks.py as
 *     J("73E0/GPU", "edge_gowa/gpu_light.h", "edge_gpu_light_73e0", "000073E0", kind="entrada")
 * Nonzero: the stage is done (skipped for the GPU with GOWA_EDGE_GPU=2, or run here and checked with 1) and the
 * function returns (SPU_RET); 0: the lifted stage runs as before (GOWA_EDGE_GPU=0, the default, and any job the GPU
 * pass does not take). */
#ifndef GOWA_EDGE_GPU_LIGHT_H
#define GOWA_EDGE_GPU_LIGHT_H
#include "spu_context.h"

#ifdef __cplusplus
extern "C" {
#endif

int edge_gpu_light_73e0(spu_context* ctx);

#ifdef __cplusplus
}
#endif
#endif
