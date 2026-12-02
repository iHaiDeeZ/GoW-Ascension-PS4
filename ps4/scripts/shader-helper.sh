#!/bin/bash
# The renderer's shader compiler on this PC (Git Bash; Windows Python + Windows' d3dcompiler_47.dll):
# connects to the game on the console whenever it runs, compiles the shaders it asks for and keeps
# them in ps4/shaders/ (src/ the requests, dxbc/ the bytecode, fail/ what the compiler refused). The next
# package carries them all (build-gowa.sh pkg: /app0/shaders/d3dcompile.pack).
#
#   bash ps4/scripts/shader-helper.sh <console ip> [lanes]      (PS4_KIT_DIR: your ps4-kit checkout)
set -euo pipefail
HOST="${1:?console ip}"
LANES="${2:-4}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
KIT="$(cd "${PS4_KIT_DIR:-$HOME/ps4-kit}" && pwd)"
OUT="$HERE/shaders"
command -v cygpath >/dev/null 2>&1 && { KIT="$(cygpath -m "$KIT")"; OUT="$(cygpath -m "$OUT")"; }
exec py -3 -u "$KIT/scripts/d3dcompile-helper.py" serve "$HOST" --out "$OUT" --lanes "$LANES"
