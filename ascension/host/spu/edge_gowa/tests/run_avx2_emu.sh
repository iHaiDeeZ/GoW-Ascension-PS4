#!/usr/bin/env bash
# PS4 v00.22: gowa_avx2_emu.h's AVX2/FMA forms against the real instructions (this PC must have AVX2 and FMA3).
#   bash host/spu/edge_gowa/tests/run_avx2_emu.sh [vectors]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
"$CC" -std=gnu17 -O2 -mavx2 -mfma -msse4.1 -ffp-contract=off -frounding-math -w \
    "$HERE/test_avx2_emu.c" -o "$OUT/test_avx2_emu"
"$OUT/test_avx2_emu" "${1:-2000000}"
