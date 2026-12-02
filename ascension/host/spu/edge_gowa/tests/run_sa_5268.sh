#!/usr/bin/env bash
# SCREAM aux's 0x5268 loop native (../sa_00005268.h, v00.34) against the lifted function: copies 0x5268 out of the lift
# (gen_ref_sa.py: plain, and with the hook after loc_00005584), builds test_sa_5268.c with the module's float defines
# (SPU_XFLOAT_RESULT_CHECK) and runs it.
#   bash host/spu/edge_gowa/tests/run_sa_5268.sh [trials]       (default 20000; JOBS=n splits them over n processes)
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_sa_5268.sh   ns a call, lifted and with the native
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-sa-test"
mkdir -p "$OUT"
python3 "$HERE/gen_ref_sa.py" "$ASC/src/spu/jobmod_31107645db58_e16A80/spu_recomp.c" "$OUT/ref_sa_5268.inc"
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O2 ${ARCH:--march=znver2} -msse4.1 -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" "$HERE/test_sa_5268.c" -o "$OUT/test_sa_5268" -lm
N="${1:-20000}"
J="${JOBS:-1}"
if [ -n "${TIME:-}" ] || [ "$J" -le 1 ]; then
    exec "$OUT/test_sa_5268" "$N"
fi
status=0
seq 1 "$J" | xargs -P "$J" -I{} env SEED={} "$OUT/test_sa_5268" $(( (N + J - 1) / J )) > "$OUT/result.txt" || status=$?
cat "$OUT/result.txt"
exit $status
