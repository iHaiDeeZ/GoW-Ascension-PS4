#!/usr/bin/env bash
# The instrumented PS4 eboot's profiles (GOWA_PGO=gen; fetched with ps4/scripts/pgo-fetch.py --host <your PS4's IP>) into one .profdata for GOWA_PGO=use builds. WSL:
#
#   bash pgo-merge-ps4.sh <folder with .profraw files | files...> [-o out.profdata]
#
# With the PS4 compiler's llvm-profdata (clang 21: the indexed profile must be one
# clang 21 reads; LLVM_PROFDATA=... another). Each .profraw is one boot's last snapshot (gowa_pgo.c): all of them
# add up. Default output: ~/gowa-build/pgo/gowa-ps4-<date>.profdata; the summary and the hottest functions are
# printed (they must be the lifted PPU code's and the SPU code's, not the boot's).
#
# Then the optimised build (a build folder of its own):
#   GOWA_PGO=use GOWA_PGO_PROFILE=<the .profdata> GOWA_PS4_BUILD=~/gowa-build/build-ps4-pgo bash ps4/scripts/build-gowa.sh ps4
set -euo pipefail
PD="${LLVM_PROFDATA:-llvm-profdata-21}"
OUT="$HOME/gowa-build/pgo/gowa-ps4-$(date +%Y%m%d-%H%M%S).profdata"
inputs=()
while [ $# -gt 0 ]; do
    case "$1" in
    -o) OUT="$2"; shift 2 ;;
    *) if [ -d "$1" ]; then
           while IFS= read -r f; do inputs+=("$f"); done < <(find "$1" -maxdepth 1 -name '*.profraw' | sort)
       else inputs+=("$1"); fi
       shift ;;
    esac
done
[ ${#inputs[@]} -gt 0 ] || { echo "usage: pgo-merge-ps4.sh <folder | .profraw files> [-o out.profdata]" >&2; exit 2; }
mkdir -p "$(dirname "$OUT")"
echo "merging ${#inputs[@]} profile(s) with $PD:"
for f in "${inputs[@]}"; do echo "  $f ($(stat -c %s "$f") bytes)"; done
# --failure-mode=all: a truncated file stops the merge instead of being left out without a word
"$PD" merge --failure-mode=all -o "$OUT" "${inputs[@]}"
echo "profile: $OUT ($(stat -c %s "$OUT") bytes)"
"$PD" show --topn=25 "$OUT" | sed -n '1,40p'
echo
echo "next: GOWA_PGO=use GOWA_PGO_PROFILE=$OUT GOWA_PS4_BUILD=<a build folder of its own> bash build-gowa.sh ps4"
