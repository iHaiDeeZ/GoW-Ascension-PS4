#!/usr/bin/env bash
# Builds and runs test_gpu_bin on this PC (x86-64 with AVX2 and FMA, WSL): the EDGE module with every hook of
# tools/edge_hooks.py put in again (gen_hooked.py; v00.36's A880/GPU among them), edge_native.c, edge_gpu_light.c and the
# test, with the module's float defines. Needs the module's image (work/jobmods).
#   bash host/spu/edge_gowa/tests/run_gpu_bin.sh [trials]
# INC=<dir>: an include folder searched before host/spu; SRC=<dir>: where edge_gpu_light.c is (host/spu); OPT (-O1): the
# module's optimisation (2.5 MB of C).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-ebin-test"
IMG="${IMG:-$HOME/gowa-build/work/jobmods/jobmod_7868e9b847d1_e6D98.bin}"
SRC="${SRC:-$ASC/host/spu}"
mkdir -p "$OUT"
INCS=()
[ -n "${INC:-}" ] && INCS+=(-I"$INC")
python3 "$HERE/gen_hooked.py" "$ASC" "$OUT/mod218_hooked.c" ${INC:-} | tail -1
grep -q "edge_gpu_bin_a928" "$OUT/mod218_hooked.c" || { echo "run_gpu_bin: the A880/GPU hook is not in the module"; exit 2; }
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       "${INCS[@]}" -I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform"
       -I"$KIT/runtime/ppu" -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls"
       -include "$KIT/runtime/platform/ps3_declspec.h")
SUM="$(md5sum < "$OUT/mod218_hooked.c" | cut -c1-12)"
if [ ! -f "$OUT/mod218_$SUM.o" ]; then
    echo "compiling the module (${OPT:--O1}, a minute or two)..."
    "$CC" -c "${OPT:--O1}" "${FLAGS[@]}" -DSPU_XFLOAT_APPROX -I"$ASC/src/spu/jobmod_7868e9b847d1_e6D98" "$OUT/mod218_hooked.c" -o "$OUT/mod218_$SUM.o"
fi
"$CC" -c -O2 "${FLAGS[@]}" -DSPU_XFLOAT_RESULT_CHECK "$ASC/host/spu/edge_native.c" -o "$OUT/edge_native.o"
"$CC" -c -O2 "${FLAGS[@]}" -DSPU_XFLOAT_RESULT_CHECK "$SRC/edge_gpu_light.c" -o "$OUT/edge_gpu_light.o"
"$CC" -c -O2 "${FLAGS[@]}" -DSPU_XFLOAT_RESULT_CHECK "$HERE/test_gpu_bin.c" -o "$OUT/test_gpu_bin.o"
"$CC" "$OUT/mod218_$SUM.o" "$OUT/edge_native.o" "$OUT/edge_gpu_light.o" "$OUT/test_gpu_bin.o" -o "$OUT/test_gpu_bin" -lm
"$OUT/test_gpu_bin" "$IMG" "${1:-2000}"
