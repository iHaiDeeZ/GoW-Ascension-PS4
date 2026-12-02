#!/usr/bin/env bash
# LD_TEX_HASH2's SSE2 form against the scalar reference: the block as rsx_live_draw.c has it.
#   bash run_tex_hash2.sh [rsx_live_draw.c]   (built for the Jaguar, -march=btver2 -mno-sse4a, and for x86-64-v3)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="${1:-$HERE/../rsx_live_draw.c}"
OUT="${TMPDIR:-/tmp}/gowa-th2"
mkdir -p "$OUT"
python3 - "$SRC" "$OUT/th2_block.inc" <<'EOF'
import sys
s = open(sys.argv[1], encoding="utf-8").read()
a = s.index("#define LD_TH2_M ")
b = s.index("volatile long long g_ld_tex_hash_skipped, g_ld_tex_hash_done;")
open(sys.argv[2], "w", encoding="utf-8").write(s[a:b])
EOF
for arch in "-march=btver2 -mno-sse4a" "-march=x86-64-v3"; do
    clang-22 -O2 $arch -w -I"$OUT" "$HERE/test_tex_hash2.c" -o "$OUT/th2_test"
    echo "[$arch]"; "$OUT/th2_test"
done
