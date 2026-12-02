#!/bin/bash
# The PPU code lifted again in its faster form, into src/recomp-lean (built with -DASCENSION_PPU_LEAN_STORES=ON):
#   --cache-regs   each lifted function keeps the GPRs/FPRs/CR/XER/CTR it uses in C locals instead of reading and
#                  writing the ppu_context on every instruction (GPRs/FPRs/CTR written through to ctx, CR/XER written
#                  back before calls and returns: ctx is exact wherever anything else can look at it)
#   --lean-stores  guest-stack stores (r1 + displacement, ~60% of the game's stores) skip the span checks and share
#                  one reservation check per run
# Same results as src/recomp (ps3kit tools/ppu_lifter.py: _cache_regs, _lean_stores). The post-lift hooks run on it
# too; the ones that match a translated line exactly accept the lean spelling (r29_ for ctx->gpr[29]). mksrc.py's
# patches (online play: SSL off, TSS plain text, two NULL guards in matchmaking) are left out: they match the
# classic spelling only, and the PS4 build has no online play.
#
#   bash ps4/scripts/relift-ppu-lean.sh [--jobs N]
set -uo pipefail
JOBS=8
[ "${1:-}" = "--jobs" ] && JOBS="$2"
B="$HOME/gowa-build"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"   # this repository
ROOT="$REPO/ascension"
KIT="$REPO/ps3kit/tools"
TOOLS="$ROOT/tools"
META="$ROOT/meta"
OUT="$ROOT/src/recomp-lean"
LOGS="$B/logs"
PRISTINE="$B/work/pristine/EBOOT.ELF"
SITES="$META/patch_sites.json"
mkdir -p "$LOGS"
[ -f "$PRISTINE" ] || { echo "missing $PRISTINE"; exit 1; }
rm -rf "$OUT"
t0=$SECONDS
echo "== lift (log: $LOGS/relift-lean.log)"
python3 "$KIT/ppu_lifter.py" "$PRISTINE" --functions "$META/functions.json" \
    --hle-stubs "$META/EBOOT.imports.json" --toc 0x81EF60 --code-end 0x62C4CC \
    --chunk-lines 150000 -j "$JOBS" --patch-sites "$SITES" --cache-regs --lean-stores -o "$OUT" \
    > "$LOGS/relift-lean.log" 2>&1 || { tail -20 "$LOGS/relift-lean.log"; exit 1; }
echo "   done in $((SECONDS - t0)) s: $(ls "$OUT"/*.cpp | wc -l) files, $(du -sh "$OUT" | cut -f1)"
echo "== hooks (log: $LOGS/relift-lean-hooks.log)"
{
    python3 "$TOOLS/vram_guard_patch.py" "$OUT" &&
    python3 "$TOOLS/vram_plan_patch.py" apply "$OUT" &&
    python3 "$TOOLS/zprepass_patch.py" "$OUT" &&
    python3 "$TOOLS/texstream_patch.py" "$OUT" &&
    python3 "$TOOLS/spinwait_patch.py" "$OUT" &&
    python3 "$TOOLS/tramp_ctx_patch.py" "$OUT"
} > "$LOGS/relift-lean-hooks.log" 2>&1 || { tail -20 "$LOGS/relift-lean-hooks.log"; exit 1; }
# PS3_GAME_LOG's hook (the developers' own log lines; off unless set) wants the stub's return right after its
# last spill, and the register-cached form writes CR/XER back first: left out of this lift
python3 "$TOOLS/gamelog_patch.py" "$OUT" >> "$LOGS/relift-lean-hooks.log" 2>&1 || echo "   (PS3_GAME_LOG's hook left out of the lean lift)"
grep -c "hooked\|patched\|apply" "$LOGS/relift-lean-hooks.log" | sed 's/^/   hook lines: /'
printf 'runtime-lean:%s:%s' "$(md5sum "$PRISTINE" | cut -d' ' -f1)" "$(sha1sum "$SITES" | cut -d' ' -f1)" > "$OUT/.lifted-from"
echo "lean lift ready in $((SECONDS - t0)) s: $OUT"
