#!/usr/bin/env bash
# Builds and runs test_rj_6a48 on this PC (WSL): RenderJobs 0x6A48's loop natives against the lifted loops.
#   bash host/spu/edge_gowa/tests/run_rj.sh [trials]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
M=jobmod_636f5313aac6_e10CF8
python3 "$HERE/gen_ref.py" "$ASC/src/spu/$M/spu_recomp.c" "$OUT/ref_6a48.inc" ${M}_spu_func_00006A48 loc_00006D90 loc_00006CF0
CC="${CC:-clang-22}"
"$CC" -std=gnu17 -O2 ${ARCH:--march=x86-64-v3} -msse4.1 -w -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT \
    -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu" \
    -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_rj_6a48.c" -o "$OUT/test_rj_6a48" -lm
"$OUT/test_rj_6a48" "${1:-20000}"
