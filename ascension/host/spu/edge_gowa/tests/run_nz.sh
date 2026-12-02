#!/usr/bin/env bash
# Builds and runs General6's noise test on this PC (WSL), with the module's float defines (SPU_XFLOAT_RESULT_CHECK:
# exact): the natives of ../nz_0be5cb89a80c.h (NZ/4930: 0x4930 with 0x4AB0; NZ/4AB0: 0x4AB0) against the lifted 0x4930
# and 0x4AB0 copied out of the lift (gen_ref_nz.py). First regenerates nz_0be5cb89a80c_gen.h from the lift (gen_nz.py)
# and stops if it differs from the one in the tree.
#   bash host/spu/edge_gowa/tests/run_nz.sh [trials]       (default 40000; JOBS=n runs n seeds of that many at once)
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_nz.sh   ns per call, lifted and native
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
M=jobmod_0be5cb89a80c_e41E8
SRC="$ASC/src/spu/$M/spu_recomp.c"
python3 "$HERE/gen_ref_nz.py" "$SRC" "$OUT/ref_nz.inc"
python3 "$HERE/gen_nz.py" "$SRC" "$OUT/nz_0be5cb89a80c_gen.h"
cmp "$OUT/nz_0be5cb89a80c_gen.h" "$HERE/../nz_0be5cb89a80c_gen.h" || { echo "run_nz: nz_0be5cb89a80c_gen.h is not what gen_nz.py makes from the lift"; exit 1; }
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O2 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" "$HERE/test_nz.c" -o "$OUT/test_nz" -lm
if [ -n "${TIME:-}" ]; then
    TIME=1 "$OUT/test_nz"
    exit 0
fi
N="${1:-40000}"
J="${JOBS:-1}"
pids=()
for s in $(seq 1 "$J"); do
    "$OUT/test_nz" "$N" "$s" > "$OUT/test_nz.$s.log" 2>&1 & pids+=($!)
done
rc=0
for p in "${pids[@]}"; do wait "$p" || rc=1; done
cat "$OUT"/test_nz.*.log
rm -f "$OUT"/test_nz.*.log
exit $rc
