#!/usr/bin/env bash
# Builds and runs test_6ac8 on this PC (x86-64 with AVX2 and FMA, WSL): 0x6AC8's point-light loop 0x6BE0 copied out of
# the EDGE module's lift (gen_ref.py's multi-block mode: the loop with its inner loop 0x6DE0, lifted), the whole
# function lifted and with the native's hook (gen_ref_6ac8.py: tools/edge_hooks.py's own code puts it in a copy), and
# the native (../fn_00006AC8_points.h), with the module's float defines (SPU_XFLOAT_APPROX, SPU_HELPERS2...).
#   bash host/spu/edge_gowa/tests/run_6ac8.sh [trials]
#   TIME=1 taskset -c 2 bash host/spu/edge_gowa/tests/run_6ac8.sh   ns per pass and per call (one core: P- and E-cores)
#   EXACT=1 ...: the exact ops only (GOWA_EDGE_FAST=0); SEED=n: other random states
#   COMPILE=1 ...: only compile the header alone (compile_6ac8.c) for the PS5's CPU (-march=znver2, warnings on: it must
#   use no gather and no vpermd) and without AVX2 (the stub must return 0)
set -euo pipefail
export PYTHONDONTWRITEBYTECODE=1   # gen_ref_6ac8.py imports tools/edge_hooks.py: no cache in the tree
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test-6ac8"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
DEFS=(-DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_APPROX -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT)
INCS=(-I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
      -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu" -include "$KIT/runtime/platform/ps3_declspec.h")
if [ -n "${COMPILE:-}" ]; then
    "$CC" -std=gnu17 -O2 -march=znver2 -ffp-contract=off -frounding-math -Wall -Wextra -Wno-unused-function \
        "${DEFS[@]}" "${INCS[@]}" -S -o "$OUT/compile_6ac8_znver2.s" "$HERE/compile_6ac8.c" 2>&1 | grep "fn_00006AC8" || true
    echo "znver2: $(grep -c 'gather' "$OUT/compile_6ac8_znver2.s") gathers, $(grep -c 'vpermd' "$OUT/compile_6ac8_znver2.s") vpermd," \
         "$(grep -c 'vpshufb' "$OUT/compile_6ac8_znver2.s") vpshufb"
    "$CC" -std=gnu17 -O2 -march=x86-64 -msse4.1 -w "${DEFS[@]}" "${INCS[@]}" -c -o "$OUT/compile_6ac8_stub.o" "$HERE/compile_6ac8.c"
    objdump -d "$OUT/compile_6ac8_stub.o" | grep -A3 "<compile_6ac8_entry>:"
    exit 0
fi
python3 "$HERE/gen_ref.py" "$ASC/src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c" "$OUT/ref_6ac8_6be0.inc" \
    jobmod_7868e9b847d1_e6D98_spu_func_00006AC8 loc_00006BE0:multi
python3 "$HERE/gen_ref_6ac8.py" "$ASC" "$OUT/ref_6ac8_fn.inc"
"$CC" -std=gnu17 -O2 ${ARCH:--march=x86-64-v3} -msse4.1 -ffp-contract=off -frounding-math -w "${DEFS[@]}" "${INCS[@]}" \
    "$HERE/test_6ac8.c" -o "$OUT/test_6ac8" -lm
"$OUT/test_6ac8" "${1:-20000}"
