#!/usr/bin/env bash
# Builds and runs test_pl74e on this PC (AVX2, WSL): plugin 0x74EF90's loop, ours (edge_gowa/pl74e_rapido.h) against
# otavix's (edge_otavix/pl_0074EF90.h), with the plugin modules' float defines. TIME=1 also times both.
#   bash host/spu/edge_gowa/tests/run_pl74e.sh [trials]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-pl74e-test"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
"$CC" -O2 -std=gnu17 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w \
    -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT -DSPU_XFLOAT_RESULT_CHECK \
    -I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_pl74e.c" -o "$OUT/test_pl74e" -lm
"$OUT/test_pl74e" "${1:-3000}"
