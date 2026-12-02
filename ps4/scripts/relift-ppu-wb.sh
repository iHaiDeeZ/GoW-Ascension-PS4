#!/bin/bash
# ppunative: relift-ppu-wb.sh plus the native PPU functions, after the register pass: ppunative_gen.py writes
# OUT/ppu_native.cpp from the finished bodies, then ppunative_patch.py puts the entry hook into each listed function
# as its first statement (ctx is exactly the caller's there, nothing is cached yet; the body is unchanged).
# Without a relift: python3 ppunative_gen.py LIFT FUNCS && python3 ppunative_patch.py LIFT FUNCS. --ppn FILE: the function list (default: ppunative_funcs.txt beside this script); --no-ppn: as before.
# The PPU lift in its write-back form (ppu_lifter.py --cache-regs --cg wb --lean-stores):
#   every GPR/FPR/CR/XER/CTR a lifted function uses lives in a C local and is stored to the ppu_context only where
#   ctx is handed out (a call, indirect call, HLE call, syscall, trampoline drain, a helper or hook taking ctx) and
#   at every return / trampoline hand-off. The write-through lift (relift-ppu-lean.sh) stores every GPR result to
#   ctx->gpr[N] as it is made.
# Order matters: the port's hooks call the runtime with ctx in the middle of some bodies (texstream, vram traps...),
# so they go into the CLASSIC lift first and the register pass runs after them (ppu_regpass.py), which then treats
# each hook as a place where ctx is handed out. Output: a directory to build with -DASCENSION_PPU_LEAN_STORES=ON and
# -DRECOMP_DIR=... (or copied over src/recomp-lean).
#
#   bash ps4/scripts/relift-ppu-wb.sh [--src <tree>] [--out DIR] [--jobs N] [--keep-classic] [--wt]
#   --wt: the same pipeline without --cg wb (the write-through lift, hooks first): the A/B reference
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"   # this repository
SRC="$REPO"
OUT=""
JOBS=4
KEEP=0
WB="--cg wb"
PPN_DIR="$(cd "$(dirname "$0")" && pwd)/ppunative"
PPN_FUNCS="$PPN_DIR/ppunative_funcs.txt"
while [ $# -gt 0 ]; do
    case "$1" in
        --src) SRC="$2"; shift ;;
        --out) OUT="$2"; shift ;;
        --jobs) JOBS="$2"; shift ;;
        --keep-classic) KEEP=1 ;;
        --wt) WB="" ;;
        --ppn) PPN_FUNCS="$2"; shift ;;
        --no-ppn) PPN_FUNCS="" ;;
        *) echo "unknown option $1"; exit 1 ;;
    esac
    shift
done
ROOT="$SRC/ascension"
KIT="$SRC/ps3kit/tools"
TOOLS="$ROOT/tools"
META="$ROOT/meta"
[ -n "$OUT" ] || OUT="$ROOT/src/recomp-wb"
CLASSIC="$OUT.classic"
LOGS="$(dirname "$OUT")/logs"
PRISTINE="$HOME/gowa-build/work/pristine/EBOOT.ELF"
SITES="$META/patch_sites.json"
mkdir -p "$LOGS"
[ -f "$PRISTINE" ] || { echo "missing $PRISTINE"; exit 1; }
[ -f "$KIT/ppu_regpass.py" ] || { echo "missing $KIT/ppu_regpass.py (the liftopt patch)"; exit 1; }
grep -q '"wb"' "$KIT/ppu_lifter.py" || { echo "$KIT/ppu_lifter.py has no --cg wb (the liftopt patch)"; exit 1; }
rm -rf "$OUT" "$CLASSIC"
t0=$SECONDS
echo "== classic lift (log: $LOGS/relift-wb.log)"
# --chunk-lines 70000: about as many files as the lean lift's 150000 (the register pass doubles the lines)
python3 "$KIT/ppu_lifter.py" "$PRISTINE" --functions "$META/functions.json" \
    --hle-stubs "$META/EBOOT.imports.json" --toc 0x81EF60 --code-end 0x62C4CC \
    --chunk-lines 70000 -j "$JOBS" --patch-sites "$SITES" -o "$CLASSIC" \
    > "$LOGS/relift-wb.log" 2>&1 || { tail -20 "$LOGS/relift-wb.log"; exit 1; }
echo "== hooks on the classic lift (log: $LOGS/relift-wb-hooks.log)"
{
    python3 "$TOOLS/vram_guard_patch.py" "$CLASSIC" &&
    python3 "$TOOLS/vram_plan_patch.py" apply "$CLASSIC" &&
    python3 "$TOOLS/zprepass_patch.py" "$CLASSIC" &&
    python3 "$TOOLS/texstream_patch.py" "$CLASSIC" &&
    python3 "$TOOLS/spinwait_patch.py" "$CLASSIC" &&
    python3 "$TOOLS/tramp_ctx_patch.py" "$CLASSIC"
} > "$LOGS/relift-wb-hooks.log" 2>&1 || { tail -20 "$LOGS/relift-wb-hooks.log"; exit 1; }
python3 "$TOOLS/gamelog_patch.py" "$CLASSIC" >> "$LOGS/relift-wb-hooks.log" 2>&1 || echo "   (PS3_GAME_LOG's hook did not apply)"
echo "== register pass ${WB:-(write-through)} + lean stores (log: $LOGS/relift-wb-pass.log)"
python3 "$KIT/ppu_regpass.py" "$CLASSIC" "$OUT" --cache-regs $WB --lean-stores > "$LOGS/relift-wb-pass.log" 2>&1 \
    || { tail -20 "$LOGS/relift-wb-pass.log"; exit 1; }
tail -1 "$LOGS/relift-wb-pass.log"
if [ -n "$PPN_FUNCS" ]; then
    echo "== native PPU functions ($PPN_FUNCS)"
    python3 "$PPN_DIR/ppunative_gen.py" "$OUT" "$PPN_FUNCS" &&
    python3 "$PPN_DIR/ppunative_patch.py" "$OUT" "$PPN_FUNCS" || exit 1
fi
printf 'runtime-lean%s:%s:%s' "${WB:+-wb}" "$(md5sum "$PRISTINE" | cut -d' ' -f1)" "$(sha1sum "$SITES" | cut -d' ' -f1)" > "$OUT/.lifted-from"
[ "$KEEP" = 1 ] || rm -rf "$CLASSIC"
echo "lift ready in $((SECONDS - t0)) s: $OUT ($(ls "$OUT"/*.cpp | wc -l) files, $(du -sh "$OUT" | cut -f1))"
