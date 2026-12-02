#!/usr/bin/env bash
# Builds and runs test_edge6 (host/spu/edge6.c against a synthetic EDGE output buffer info) on this PC (WSL).
#   bash host/spu/edge_gowa/tests/run_edge6.sh
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O1 -g ${ARCH:--march=x86-64-v3} -msse4.1 -w -D_GNU_SOURCE -DSPU_LIFTED_TU
       -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" "$HERE/test_edge6.c" "$ASC/host/spu/edge6.c" "$KIT/runtime/platform/win32_compat.c" \
    -o "$OUT/test_edge6" -lpthread
"$OUT/test_edge6"
