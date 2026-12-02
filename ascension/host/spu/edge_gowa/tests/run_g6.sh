#!/usr/bin/env bash
# Builds and runs the joints job's tests on this PC (WSL), with the module's float defines (SPU_XFLOAT_RESULT_CHECK:
# exact): the natives of ../g6_1bdd67b54c3b.h against the lifted code copied out of the lift.
#   test_g6_loops: 0x5C40, 0x4138 (every pass but the last), 0x9FB8;  test_g6_fn: 0x53E0, 0xA588 (whole functions);
#   test_g6_4ed0: 0x4ED0 (at every arrival at its label)
#   bash host/spu/edge_gowa/tests/run_g6.sh [trials]       (trials of each program; default 40000)
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_g6.sh   ns per call / pass, lifted and native
#   G6_RIGAZ=1 ...: test_g6_loops with rigaz29's 0x5C40 / 0x4138 routines instead of ours (ONLY=0/1, NICE=1)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
M=jobmod_1bdd67b54c3b_e7F60
SRC="$ASC/src/spu/$M/spu_recomp.c"
python3 "$HERE/gen_ref.py" "$SRC" "$OUT/ref_5c40.inc" ${M}_spu_func_000059C0 loc_00005C40
python3 "$HERE/gen_ref.py" "$SRC" "$OUT/ref_4138.inc" ${M}_spu_func_000040B8 loc_00004138
python3 "$HERE/gen_ref.py" "$SRC" "$OUT/ref_9fb8.inc" ${M}_spu_func_00009F48 loc_00009FB8
python3 "$HERE/gen_ref_g6.py" "$SRC" "$OUT/ref_g6_fn.inc" fn:000053E0 fn:0000A588
python3 "$HERE/gen_ref_g6.py" "$SRC" "$OUT/ref_4ed0.inc" 00004450@loc_00004ED0:loopx 00004450@loc_00004ED0:pass
# the shuffle constants rigaz29's routines check before they start (the loop test plants them)
python3 - "$ASC/host/spu/edge_rigaz/spu_g6_routines.c" > "$OUT/g6_req.inc" <<'PY'
import re, sys
src = open(sys.argv[1]).read()
rows = []
for which, fn in ((0, "gowa_g6_solve_5c40"), (1, "gowa_g6_solve_4138")):
    a = src.index("void " + fn + "(spu_context* ctx)")
    seg = src[a:src.index("uint8_t* const ls", a)]
    for m in re.finditer(r"ec_m\(ctx->gpr\[(\d+)\]\), _mm_setr_epi32\((.*?)\)\)\)\)", seg):
        v = re.findall(r"0x([0-9A-Fa-f]+)u", m.group(2))
        rows.append("    { %d, %s, { %s } }," % (which, m.group(1), ", ".join("0x%su" % x for x in v)))
print("static const struct { int which, reg; uint32_t v[4]; } k_req[] = {\n" + "\n".join(rows) + "\n};")
PY
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O2 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" ${G6_RIGAZ:+-DG6_RIGAZ} "$HERE/test_g6_loops.c" -o "$OUT/test_g6_loops" -lm
"$CC" "${FLAGS[@]}" "$HERE/test_g6_fn.c" -o "$OUT/test_g6_fn" -lm
"$CC" "${FLAGS[@]}" "$HERE/test_g6_4ed0.c" -o "$OUT/test_g6_4ed0" -lm
if [ -n "${TIME:-}" ]; then
    TIME=1 "$OUT/test_g6_fn"
    TIME=1 "$OUT/test_g6_loops"
    TIME=2 "$OUT/test_g6_loops"
    TIME=1 "$OUT/test_g6_4ed0"
    exit 0
fi
N="${1:-40000}"
"$OUT/test_g6_loops" "$N"
if [ -z "${G6_RIGAZ:-}" ]; then
    "$OUT/test_g6_fn" "$N"
    "$OUT/test_g6_4ed0" "$N"
fi
