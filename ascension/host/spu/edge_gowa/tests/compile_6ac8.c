/* fn_00006AC8_points.h alone, for a compile check (run_6ac8.sh COMPILE=1): the native with the PS5's -march=znver2,
 * and the stub without AVX2 (it must return 0). */
#include <stdint.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"
int g_edge_fast = 1;
#include "../fn_00006AC8_points.h"
int compile_6ac8_entry(spu_context* ctx) { return gowa_6AC8_6be0(ctx); }
