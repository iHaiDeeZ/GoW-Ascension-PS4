#!/usr/bin/env bash
# The bf8bf67dc387 module's 0x4048 loop native (../bf_00004048.h, v00.35) against the lifted function: copies 0x4048
# out of the lift (gen_ref_r2.py: plain, and with the hook after loc_000040A8), builds test_bf_4048.c with the module's
# float defines (SPU_XFLOAT_RESULT_CHECK) and runs it.
#   bash host/spu/edge_gowa/tests/run_bf_4048.sh [trials]       (default 20000; JOBS=n splits them over n processes)
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_bf_4048.sh   ns a pass, lifted and with the native
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-bf-test"
mkdir -p "$OUT"
M=jobmod_bf8bf67dc387_e6978
python3 "$HERE/gen_ref_r2.py" "$ASC/src/spu/$M/spu_recomp.c" "$OUT/ref_bf_4048.inc" $M 00004048 loc_000040A8 \
    loc_000040A0 bf_4048
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O2 ${ARCH:--march=znver2} -msse4.1 -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" "$HERE/test_bf_4048.c" -o "$OUT/test_bf_4048" -lm
N="${1:-20000}"
J="${JOBS:-1}"
if [ -n "${TIME:-}" ] || [ "$J" -le 1 ]; then
    exec "$OUT/test_bf_4048" "$N"
fi
status=0
seq 1 "$J" | xargs -P "$J" -I{} env SEED={} "$OUT/test_bf_4048" $(( (N + J - 1) / J )) > "$OUT/result.txt" || status=$?
cat "$OUT/result.txt"
exit $status
