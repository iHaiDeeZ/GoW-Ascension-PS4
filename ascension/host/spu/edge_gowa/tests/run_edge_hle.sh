#!/usr/bin/env bash
# Builds and runs test_edge_hle on this PC (x86-64 with AVX2 and FMA, WSL): EDGE_HLE's merged job against the lifted
# module 218, function by function, on random states, through the real SPU runtime (test_edge_hle.c says how).
#   bash host/spu/edge_gowa/tests/run_edge_hle.sh [states per function] [seed] [function hex ...]
#   EXACT=1     both copies with the exact float ops (the game builds module 218 and its merged copy with the
#               approximate ones, whose NaN payloads depend on the compiler's operand order: see test_edge_hle.c)
#   CHECK=1     every state through EDGE_HLE_CHECK's eh_check_job (edge_hle.c) as well, its verdict against the test's
#   TIMEOUT_MS=n (default 150: a run that takes longer is a runaway), STATE=n and ONLY=<hex> (one state of a whole
#   run again), DIFFS=1 (the differing words of a state that differs): test_edge_hle.c
# Regenerates nothing: host/spu/edge_hle_merged.c as it is (tools/edge_hle_gen.py --check says whether it is the
# lift's). Needs the module's image (work/jobmods/jobmod_7868e9b847d1_e6D98.bin, as run_gpu_light.sh).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-hle-test"
FL=(-DSPU_XFLOAT_APPROX)
if [ "${EXACT:-0}" = 1 ]; then OUT="$OUT-exact"; FL=(-DSPU_XFLOAT_RESULT_CHECK -DEDGE_HLE_FLOAT_AS_BUILT); fi
IMG="${IMG:-$HOME/gowa-build/work/jobmods/jobmod_7868e9b847d1_e6D98.bin}"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
BASE=(-std=gnu17 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w -fno-strict-aliasing -g
      -D_GNU_SOURCE -DPS3RECOMP_NO_SDL
      -I"$KIT/runtime/spu" -I"$ASC/host/spu" -I"$KIT/include" -I"$KIT/runtime/ppu" -I"$KIT/runtime/memory"
      -I"$KIT/runtime/syscalls" -I"$KIT/runtime/platform" -I"$KIT/libs/video" -I"$ASC"
      -include "$KIT/runtime/platform/ps3_declspec.h")
SPU=(-DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT)
OPT="${OPT:--O1}"
build() {   # object source flags...: only when the source (or edge_hle.h, or this script) is newer
  local o="$OUT/$1" s="$2"; shift 2
  if [ ! -f "$o" ] || [ "$s" -nt "$o" ] || [ "$HERE/run_edge_hle.sh" -nt "$o" ] || [ "$ASC/host/spu/edge_hle.h" -nt "$o" ]; then
    "$CC" -c "${BASE[@]}" "$@" "$s" -o "$o"
  fi
}
if [ "${EXACT:-0}" = 1 ]; then
  build mod218.o "$ASC/src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c" $OPT "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK &
else
  build mod218.o "$ASC/src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c" $OPT "${SPU[@]}" -DSPU_XFLOAT_APPROX &
fi
build merged.o "$ASC/host/spu/edge_hle_merged.c" $OPT "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK "${FL[@]:1}" &
wait
for f in edge_hle edge_native; do build $f.o "$ASC/host/spu/$f.c" -O1 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK; done
for f in spu_channels spu_drain spu_coherency spu_interp spu_dispatch_mt; do
  build rt_$f.o "$KIT/runtime/spu/$f.c" -O1 -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
done
build win32_compat.o "$KIT/runtime/platform/win32_compat.c" -O1
build test.o "$HERE/test_edge_hle.c" -O1 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK
"$CC" "$OUT"/*.o -o "$OUT/test_edge_hle" -lpthread -lm
"$OUT/test_edge_hle" "$IMG" "${1:-40}" "${2:-0x1234567}" "${@:3}"
