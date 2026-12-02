#!/usr/bin/env bash
# Builds and runs test_73e0_outer on this PC (x86-64 with AVX2 and FMA, WSL): 0x73E0's outer lighting loop 0x79B0
# copied out of the EDGE module's lift (gen_ref.py's multi-block mode: the whole loop with its inner loops, lifted;
# and once more with the inner loops' hooks, as the game runs it now, for TIME=1), against the native
# (../fn_000073E0_outer.h), with the module's float defines (SPU_XFLOAT_APPROX, SPU_HELPERS2...).
#   bash host/spu/edge_gowa/tests/run_outer.sh [trials]
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_outer.sh   ns per pass (one core: the PC has P- and E-cores)
#   EXACT=1 ...: the exact ops only (GOWA_EDGE_FAST=0); SEED=n: other random states
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
python3 "$HERE/gen_ref.py" "$ASC/src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c" "$OUT/ref_79b0.inc" \
    jobmod_7868e9b847d1_e6D98_spu_func_000073E0 loc_000079B0:multi loc_000079B0:hooked
CC="${CC:-clang-22}"
"$CC" -std=gnu17 -O2 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w \
    -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_APPROX -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT \
    -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu" \
    -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_73e0_outer.c" -o "$OUT/test_73e0_outer" -lm
"$OUT/test_73e0_outer" "${1:-20000}"
