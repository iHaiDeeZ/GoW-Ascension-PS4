#!/usr/bin/env bash
# Builds and runs test_edge_lut on this PC (WSL): edge_lut.h's vpermd lookups against the gathers.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
"${CC:-clang-22}" -std=gnu17 -O2 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w \
    -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_APPROX -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT \
    -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu" \
    -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_edge_lut.c" -o "$OUT/test_edge_lut" -lm
"$OUT/test_edge_lut"
