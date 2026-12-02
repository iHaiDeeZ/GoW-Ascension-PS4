#!/bin/bash
# The game-specific sources, made from the European 1.00 EBOOT.ELF (~/gowa-build/work/pristine/EBOOT.ELF,
# which setup.sh makes from the US disc's). The WSL form of the EU port's scripts/windows/prepare.ps1,
# same steps and arguments. Nothing made here may be shared: it is translated game code.
#
#   bash ps4/scripts/prepare.sh [--force] [--jobs N]
#
# Output in this repository's ascension/ (all generated, git-ignored):
#   meta/patch_sites.json, host/ascension_patch_table.inc  the game patches as run-time switches
#   meta/spu/*.elf                                          the SPU programs embedded in the EBOOT
#   src/recomp/                                             the PPU code as C++
#   src/spu/                                                the SPU programs as C
# and ~/gowa-build/work/{jobmods,patches}. Logs in ~/gowa-build/logs/prepare-*.log.
set -uo pipefail
FORCE=0
JOBS=8
while [ $# -gt 0 ]; do
    case "$1" in
        --force) FORCE=1 ;;
        --jobs) JOBS="$2"; shift ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
    shift
done

B="$HOME/gowa-build"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"   # this repository
ROOT="$REPO/ascension"
KIT="$REPO/ps3kit/tools"
TOOLS="$ROOT/tools"
META="$ROOT/meta"
RECOMP="$ROOT/src/recomp"
SPU="$ROOT/src/spu"
LOGS="$B/logs"
WORK="$B/work"
PRISTINE="$WORK/pristine/EBOOT.ELF"
PATCHDIR="$WORK/patches"
ALLON="$PATCHDIR/all-on.ELF"
SITES="$META/patch_sites.json"
TABLE="$ROOT/host/ascension_patch_table.inc"
PY=python3
mkdir -p "$LOGS" "$PATCHDIR" "$META/spu"

step() {  # step <name> <log> <command...>
    local name="$1" log="$2"
    shift 2
    echo "== $name (log: $log)"
    local t0=$SECONDS
    if ! "$@" >"$log" 2>&1; then
        echo "FAILED: $name. Last lines of $log:"
        tail -15 "$log"
        exit 1
    fi
    echo "   done in $((SECONDS - t0)) s"
}

[ -f "$PRISTINE" ] || { echo "missing $PRISTINE (run ps4/scripts/setup.sh)"; exit 1; }
MD5=$(md5sum "$PRISTINE" | cut -d' ' -f1)
echo "EBOOT.ELF md5 $MD5"

# 1. The SPU job modules, carved by their layout (named by the SHA-1 of their bytes).
JM="$WORK/jobmods"
if [ $FORCE = 1 ] || [ ! -f "$JM/jobmod_7868e9b847d1_e6D98.bin" ]; then
    step "carve the SPU job modules" "$LOGS/prepare-jobmods.log" \
        $PY -I "$TOOLS/jobmods_carve.py" "$PRISTINE" "$TOOLS/jobmods_extra_funcs.json" "$JM" trailer+0 --write
    [ -f "$JM/jobmod_7868e9b847d1_e6D98.bin" ] || { echo "the job modules do not match the 1.00 EBOOT"; exit 1; }
fi

# 2. The game patches as run-time switches: the patch byte table, the sites the PPU lift translates both
#    ways, and the all-patches-on EBOOT the SPU programs are compared with.
step "patch table" "$LOGS/prepare-patches.log" \
    $PY -I "$TOOLS/rpcs3_patch.py" runtime --elf "$PRISTINE" --table "$TABLE" --sites "$SITES" --out "$ALLON" \
        --patches "$ROOT/patches-rpcs3/ascension-1.00.yml"

# 3. The PPU code -> src/recomp, then the post-lift hooks (as apply-patches.ps1).
if [ $FORCE = 1 ] || [ ! -f "$RECOMP/ppu_recomp.h" ]; then
    step "translate the PPU code" "$LOGS/prepare-ppu.log" \
        $PY "$KIT/ppu_lifter.py" "$PRISTINE" --functions "$META/functions.json" \
            --hle-stubs "$META/EBOOT.imports.json" --toc 0x81EF60 --code-end 0x62C4CC \
            --chunk-lines 150000 -j "$JOBS" --patch-sites "$SITES" -o "$RECOMP"
    hooks() {
        $PY "$TOOLS/vram_guard_patch.py" "$RECOMP" || return 1
        $PY "$TOOLS/vram_plan_patch.py" apply "$RECOMP" || return 1
        $PY "$TOOLS/zprepass_patch.py" "$RECOMP" || return 1
        $PY "$TOOLS/texstream_patch.py" "$RECOMP" || return 1
        $PY "$TOOLS/gamelog_patch.py" "$RECOMP" || return 1
        $PY -I "$TOOLS/mksrc.py" "$RECOMP"
    }
    step "post-lift hooks" "$LOGS/prepare-hooks.log" hooks
    printf 'runtime:%s:%s' "$MD5" "$(sha1sum "$SITES" | cut -d' ' -f1)" > "$RECOMP/.lifted-from"
fi

# 4. The SPU programs embedded in the EBOOT -> meta/spu (as the patches leave them, plus the original of
#    each one a patch changes: spu_xorig_*), and the Wws policy module the EBOOT carries as raw SPU code.
TMPON="$WORK/tmp-allon"; TMPORIG="$WORK/tmp-orig"
rm -rf "$TMPON" "$TMPORIG"; mkdir -p "$TMPON" "$TMPORIG"
extract() {
    $PY "$KIT/extract_spu_images.py" "$ALLON" -o "$TMPON" || return 1
    $PY "$KIT/extract_spu_images.py" "$PRISTINE" -o "$TMPORIG" || return 1
    $PY "$TOOLS/extract_spu_pm.py" "$PRISTINE" "$META/spu/spu_wws_pm_at_0077CA80.elf" \
        --address 0x77CA80 --size 12288 --fnv 0xC8D774963A96DCF2
}
step "extract the SPU programs" "$LOGS/prepare-spu-extract.log" extract
for f in "$TMPON"/*.elf; do
    n=$(basename "$f")
    cp -f "$f" "$META/spu/$n"
    o="$TMPORIG/$n"
    if [ -f "$o" ] && ! cmp -s "$o" "$f"; then
        cp -f "$o" "$META/spu/spu_xorig_${n:4}"
    fi
done
echo "   $(ls "$META/spu"/*.elf | wc -l) SPU programs in meta/spu"

# 5. The SPU programs -> src/spu (register-local form, as relift-spu.ps1).
if [ $FORCE = 1 ] || [ ! -f "$SPU/spu_workloads.c" ]; then
    mkdir -p "$SPU"
    export SPU_LIFT_XREGS=1
    LIFT_JOBMODS_MERGE=1 step "translate the SPU job modules" "$LOGS/prepare-spu-jobmods.log" \
        $PY "$KIT/lift_jobmods.py" --jobmods "$JM" --out "$SPU" --register "$SPU/jobmods_register.c" \
            --symbol-prefix ascension --extra-funcs-json "$TOOLS/jobmods_extra_funcs.json"
    step "translate the SPU code fragments" "$LOGS/prepare-spu-fragments.log" \
        $PY "$KIT/lift_spu_pic.py" --elf "$PRISTINE" --fragments "$TOOLS/job_fragments.json" \
            --out "$SPU" --register "$SPU/pic_register.c" --symbol-prefix ascension
    step "translate the SPU programs" "$LOGS/prepare-spu-images.log" \
        $PY "$KIT/build_spu_workloads.py" --images "$META/spu" --lifted "$SPU" \
            --out "$SPU/spu_workloads.c" --register-fn ascension_spu_register_all --constructor \
            --title ascension --relift --extra-funcs "spu_wws_pm_at_0077CA80=0xA2C,0xA68,0x3368,0x3378"
    unset SPU_LIFT_XREGS
fi
# 6. Native code at chosen lifted SPU functions' entries (tools/spu_native_hooks.json; host/spu/*.c), again after
#    every SPU lift: General6's noise shortcut (v00.12).
step "SPU native hooks" "$LOGS/prepare-spu-hooks.log" $PY "$TOOLS/spu_native_hooks.py" "$SPU"
# 7. The lift's exit and channel rewrites (v00.16; tools/spu_lift_rewrite.py, after the hooks): trampoline exits that
#    tail-call their target (SPU_DIRECT=1 at run time), call ends and MFC channel fast paths. Idempotent.
step "SPU exit rewrites" "$LOGS/prepare-spu-rewrite.log" $PY "$TOOLS/spu_lift_rewrite.py" "$SPU"
# 8. Loop registers kept in locals for each pure loop (v00.20; tools/spu_loop_regs.py, idempotent), then
#    9. the native EDGE/General6/SCREAM code hooked into the lift (v00.19+; tools/edge_hooks.py, idempotent).
step "SPU loop registers" "$LOGS/prepare-spu-loopregs.log" $PY "$TOOLS/spu_loop_regs.py" "$SPU"
step "native SPU hooks (EDGE)" "$LOGS/prepare-spu-edge.log" $PY "$TOOLS/edge_hooks.py" apply "$SPU"
echo "prepared."
