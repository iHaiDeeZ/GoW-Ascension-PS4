#!/usr/bin/env bash
# Builds and runs test_73e0_lights on this PC (x86-64 with AVX2 and FMA, WSL): the reference loops copied out of
# the EDGE module's lift, the natives, both with the module's float defines (SPU_XFLOAT_APPROX, SPU_HELPERS2...).
#   bash host/spu/edge_gowa/tests/run.sh [trials]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
python3 "$HERE/gen_ref.py" "$ASC/src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c" "$OUT/ref_73e0.inc"
CC="${CC:-clang-22}"
"$CC" -std=gnu17 -O2 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w \
    -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_APPROX -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT \
    -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu" \
    -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_73e0_lights.c" -o "$OUT/test_73e0_lights" -lm
"$OUT/test_73e0_lights" "${1:-20000}"
