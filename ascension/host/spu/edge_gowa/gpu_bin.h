/* EDGE's binormal stage on the GPU (v00.36, GOWA_EDGE_GPU_BIN; host/spu/edge_gpu_light.c): the hook at 0xA880's loop
 * (every arrival at loc_0000A928, before the count test), put in the lift by tools/edge_hooks.py as
 *     J("A880/GPU", "edge_gowa/gpu_bin.h", "edge_gpu_bin_a928", "0000A880", kind="multi", rotulo="loc_0000A928",
 *       destinos=["loc_0000AD48"])
 * 1: the loop is skipped (the GPU pass will make S; loc_0000AD48 returns the eighth array in r3, as the loop's end
 * does), and the job is noted so that 0x73E0's hook makes S on the SPU after all when the GPU pass does not take the
 * job; 0: the loop runs as before (GOWA_EDGE_GPU_BIN=0, the default, and any job the pass would not take). */
#ifndef GOWA_EDGE_GPU_BIN_H
#define GOWA_EDGE_GPU_BIN_H
#include "spu_context.h"

#ifdef __cplusplus
extern "C" {
#endif

int edge_gpu_bin_a928(spu_context* ctx);

#ifdef __cplusplus
}
#endif
#endif
