#!/usr/bin/env bash
# The joints job's round-2 natives (../g6_r2_1bdd67b54c3b.h, v00.35): regenerates the header from
# g6_1bdd67b54c3b.h and g6_r2_tpl.h (mk_g6r2.py) and fails when it differs from the tree's (the copied 0xA588
# statements changed: copy the new one over after looking); copies the lifted code out of the lift (gen_ref.py,
# gen_ref_g6r2.py); builds test_g6_fill.c and test_g6_7520.c with the module's float defines (SPU_XFLOAT_RESULT_CHECK)
# and runs them.
#   bash host/spu/edge_gowa/tests/run_g6r2.sh [trials]       (default 20000 each; JOBS=n: n processes each, by SEED)
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_g6r2.sh   ns a call / a pass, lifted and native
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-g6r2-test"
mkdir -p "$OUT"
M=jobmod_1bdd67b54c3b_e7F60
SRC="$ASC/src/spu/$M/spu_recomp.c"
python3 "$HERE/mk_g6r2.py" "$HERE/../g6_1bdd67b54c3b.h" "$HERE/g6_r2_tpl.h" "$OUT/g6_r2_1bdd67b54c3b.h" > /dev/null
if ! cmp -s "$OUT/g6_r2_1bdd67b54c3b.h" "$HERE/../g6_r2_1bdd67b54c3b.h"; then
    echo "run_g6r2: mk_g6r2.py gives a different g6_r2_1bdd67b54c3b.h than the tree's (diff $OUT/g6_r2_1bdd67b54c3b.h $HERE/../g6_r2_1bdd67b54c3b.h)" >&2
    exit 1
fi
python3 "$HERE/gen_ref.py" "$SRC" "$OUT/ref_9fb8.inc" ${M}_spu_func_00009F48 loc_00009FB8 > /dev/null
python3 "$HERE/gen_ref_g6r2.py" "$SRC" "$OUT/ref_g6r2.inc" > /dev/null
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O2 ${ARCH:--march=znver2} -msse4.1 -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" "$HERE/test_g6_fill.c" -o "$OUT/test_g6_fill" -lm
"$CC" "${FLAGS[@]}" "$HERE/test_g6_7520.c" -o "$OUT/test_g6_7520" -lm
if [ -n "${TIME:-}" ]; then
    TIME=1 "$OUT/test_g6_fill"
    TIME=1 "$OUT/test_g6_7520"
    exit 0
fi
N="${1:-20000}"
J="${JOBS:-1}"
status=0
for t in test_g6_fill test_g6_7520; do
    seq 1 "$J" | xargs -P "$J" -I{} env SEED={} "$OUT/$t" $(( (N + J - 1) / J )) > "$OUT/$t.txt" || status=$?
    cat "$OUT/$t.txt"
done
exit $status
