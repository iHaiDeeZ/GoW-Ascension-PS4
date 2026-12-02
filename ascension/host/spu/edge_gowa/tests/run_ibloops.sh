#!/usr/bin/env bash
# The SCREAM modules' indirect-branch loops (v00.34): regenerates ../ibl_31107645db58.h and ../ibl_3a88c1cb87a9.h from
# the lift and fails if they differ from the ones in the tree (a relift changed a loop: copy the new ones over after
# looking), then builds test_ibloops.c with the lifted modules' float defines (SPU_XFLOAT_RESULT_CHECK) and runs it.
#   bash host/spu/edge_gowa/tests/run_ibloops.sh [trials per loop]     (default 20000)
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_ibloops.sh   ns per pass, lifted and native
#   ONLY=sa/00019E80 ...                                               one loop (or the loops whose name has the text)
#   JOBS=n ...                                                         the loops in n processes (default: one each)
# IMG_DIR (default ~/gowa-build/work/jobmods): the modules' images (jobmod_*.bin), loaded at 0x4000 in half the trials.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-ibl-test"
mkdir -p "$OUT"
SA=jobmod_31107645db58_e16A80
SM=jobmod_3a88c1cb87a9_e11A08
SA_FN=(00019E80 0001A300 0001F000 0001F140 0001A100 0001A740 00019340 0001EE40 00019500 000196C0)
SM_FN=(00014500 00014080 00014E40 00013F00 0001A1C0 0001A080 00014B80 00014280 00019EC0)
G="$HERE/gen_ibloop.py"
python3 "$G" header "$ASC/src/spu/$SA/spu_recomp.c" $SA ibl_sa "${SA_FN[@]}" > "$OUT/ibl_31107645db58.h"
python3 "$G" header "$ASC/src/spu/$SM/spu_recomp.c" $SM ibl_sm "${SM_FN[@]}" > "$OUT/ibl_3a88c1cb87a9.h"
for h in ibl_31107645db58.h ibl_3a88c1cb87a9.h; do
    if ! cmp -s "$OUT/$h" "$HERE/../$h"; then
        echo "run_ibloops: the lift gives a different $h than the tree's (diff $OUT/$h $HERE/../$h)" >&2
        exit 1
    fi
done
python3 "$G" refs "$ASC/src/spu/$SA/spu_recomp.c" $SA ibl_sa "${SA_FN[@]}" > "$OUT/ref_ibl_sa.inc"
python3 "$G" refs "$ASC/src/spu/$SM/spu_recomp.c" $SM ibl_sm "${SM_FN[@]}" > "$OUT/ref_ibl_sm.inc"
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O2 ${ARCH:--march=znver2} -msse4.1 -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" "$HERE/test_ibloops.c" -o "$OUT/test_ibloops" -lm
export IMG_DIR="${IMG_DIR:-$HOME/gowa-build/work/jobmods}"
N="${1:-20000}"
if [ -n "${TIME:-}" ] || [ -n "${ONLY:-}" ]; then
    exec "$OUT/test_ibloops" "$N"
fi
# one process a loop (the trials of each loop are independent)
names=()
for f in "${SA_FN[@]}"; do names+=("ibl_sa/$f"); done
for f in "${SM_FN[@]}"; do names+=("ibl_sm/$f"); done
printf '%s\n' "${names[@]}" | xargs -P "${JOBS:-${#names[@]}}" -I{} env ONLY={} "$OUT/test_ibloops" "$N" > "$OUT/result.txt"
status=$?
sort "$OUT/result.txt"
exit $status
