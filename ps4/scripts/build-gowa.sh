#!/bin/bash
# Builds God of War: Ascension from this repository (ps4/scripts/setup.sh + prepare.sh first).
#
#   bash ps4/scripts/build-gowa.sh linux     # headless x86-64 Linux test build (Jaguar code: -march=btver2;
#                                               # -mno-sse4a: SSE4a insertq/extrq trap on the Intel PC),
#                                               # ~/gowa-build/build-linux/AscensionRecomp
#   bash ps4/scripts/build-gowa.sh ps4       # the PS4 eboot, ~/gowa-build/build-ps4
#   GOWA_VERSION=00.01 bash ps4/scripts/build-gowa.sh pkg   # out/GOWA-vXX.YY.pkg
#
# Another tree / build folder / output (a build that is not the usual one):
#   GOWA_SRC=<tree>/ascension  GOWA_PS4_BUILD=<build folder>  GOWA_PS4_OUT=<pkg folder>  GOWA_PS4_WORK=<stage/out/oelf
#   parent>  GOWA_PS4_LOGS=<log folder>
#
# The PS4 switches (configured every time; ninja rebuilds only what a change touches):
#   GOWA_PPU_WB=ON|OFF       the write-back PPU lift src/recomp-wb (relift-ppu-wb.sh; default ON when it is there)
#   GOWA_PPU_VM_FAST=ON|OFF  ppu_vm_fast.h's guest accesses (one MOVBE each: the Jaguar has MOVBE; default ON)
#   GOWA_PPU_TLS=ON|OFF      ASCENSION_PPU_TRAMP_CTX + ASCENSION_PPU_DISPATCH_TLS1 (default ON, as the PS5)
#   GOWA_PGO=gen             instrumented eboot: counters to /data/GOWA/pgo/gowa-<time>.profraw (lab "pgo dump",
#                            every GOWA_PGO_AUTO s); use its own build folder (GOWA_PS4_BUILD)
#   GOWA_PGO=use GOWA_PGO_PROFILE=<merged .profdata>   optimised with that profile (merge with llvm-profdata-21:
#                            the PS4 compiler is clang 21; pgo-merge-ps4.sh)
#   GOWA_PS4_VKD3D=<folder>  vkd3d with the PS5's patches (see the ps4 mode); unset: the kit's own
#
# JOBS (default 6): the lifted PPU files are ~10 MB of C++ each and a compiler needs 2-3 GB for one;
# WSL has ~15 GB.
set -euo pipefail
MODE="${1:-linux}"
B="$HOME/gowa-build"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"   # this repository
SRC="${GOWA_SRC:-$REPO/ascension}"
PROJ="$REPO/ps4"
WORK="${GOWA_PS4_WORK:-$B}"
LOGS="${GOWA_PS4_LOGS:-$B/logs}"
JOBS="${JOBS:-6}"
mkdir -p "$LOGS"

case "$MODE" in
linux)
    BUILD="$B/build-linux"
    if [ ! -f "$BUILD/build.ninja" ]; then
        cmake -S "$SRC" -B "$BUILD" -G Ninja \
            -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_C_FLAGS="-march=btver2 -mno-sse4a" -DCMAKE_CXX_FLAGS="-march=btver2 -mno-sse4a" \
            -DPS3RECOMP_NO_SDL=ON -DASCENSION_SPU_FMA=OFF -DASCENSION_PPU_AVX2=OFF \
            > "$LOGS/configure-linux.log" 2>&1 || { tail -30 "$LOGS/configure-linux.log"; exit 1; }
    fi
    t0=$SECONDS
    if ninja -C "$BUILD" -j "$JOBS" -k 0 > "$LOGS/build-linux.log" 2>&1; then
        echo "build OK in $((SECONDS - t0)) s: $BUILD/AscensionRecomp"
    else
        echo "build FAILED after $((SECONDS - t0)) s (log: $LOGS/build-linux.log)"
        grep -E "error:|FAILED:|undefined reference" "$LOGS/build-linux.log" | head -40
        exit 1
    fi
    ;;
ps4)
    # ps4-kit's toolchain (clang 21 + libc++ 21 on OpenOrbis, -march=btver2 = the Jaguar, SSE4a kept),
    # the kit's runtime and linker wraps, and eboot.bin (ps4_kit_app in ascension/CMakeLists.txt).
    BUILD="${GOWA_PS4_BUILD:-$B/build-ps4}"
    source "$HOME/ps4-kit/toolchain/env.sh"
    unset CFLAGS CXXFLAGS LDFLAGS
    # Configured every time (a changed switch below takes effect; ninja rebuilds only what it changes):
    #   ASCENSION_PPU_LEAN_STORES  the PPU code from src/recomp-lean (scripts/relift-ppu-lean.sh): registers in C
    #                              locals, lean guest-stack stores (v00.07); GOWA_PPU_CLASSIC=1: src/recomp
    #   ASCENSION_PPU_WB           the write-back lift src/recomp-wb (PS5 v00.4x; PS4 v00.22)
    #   ASCENSION_PPU_VM_FAST      one MOVBE per guest access (PS4 v00.22: btver2 has MOVBE)
    #   ASCENSION_SPU_CODEGEN2     exact SSE4.1 forms of the lifted SPU code's helpers (v00.07)
    #   PS3RECOMP_FFMPEG_STATIC    cellVdec decodes the movies through the kit's static FFmpeg 7.1 (MPEG-2, H.264),
    #                              linked in (v00.10): without it every movie is black, and with the SPU MLAA patch
    #                              the opening movie never ends (the PC build showed both)
    LEAN=OFF
    [ -f "$SRC/src/recomp-lean/ppu_recomp.h" ] && LEAN=ON
    [ "${GOWA_PPU_CLASSIC:-0}" = 1 ] && LEAN=OFF
    WB=OFF
    [ "$LEAN" = ON ] && [ -f "$SRC/src/recomp-wb/ppu_recomp.h" ] && WB=ON
    WB="${GOWA_PPU_WB:-$WB}"
    VMF="${GOWA_PPU_VM_FAST:-$LEAN}"
    PTLS="${GOWA_PPU_TLS:-ON}"
    opt=()
    case "${GOWA_PGO:-}" in
    gen) opt+=(-DASCENSION_PGO=GEN) ;;
    use) [ -f "${GOWA_PGO_PROFILE:-}" ] || { echo "GOWA_PGO=use: GOWA_PGO_PROFILE=<merged .profdata>" >&2; exit 2; }
         opt+=(-DASCENSION_PGO=USE -DASCENSION_PGO_PROFILE="$(realpath "$GOWA_PGO_PROFILE")") ;;
    "") opt+=(-DASCENSION_PGO=) ;;
    *) echo "GOWA_PGO: gen or use" >&2; exit 2 ;;
    esac
    # GOWA_PS4_VKD3D=<vkd3d build folder> (its source beside it as vkd3d-2.1, or GOWA_PS4_VKD3D_SRC): vkd3d with the
    # PS5's patches (in-pass occlusion queries, pipeline warming, the descriptor worker's signal; ps4/vkd3d/
    # vkd3d-2.1-gowa-ps4.patch on a copy of ~/ps4kit-build/src/vkd3d-2.1, built by ps4-kit gpu/build-vkd3d.sh with
    # VKD3D_SRC and PS4_VKD3D_BUILD). Unset: the kit's own (~/ps4kit-build/build/vkd3d, as before).
    if [ -n "${GOWA_PS4_VKD3D:-}" ]; then
        VSRC="${GOWA_PS4_VKD3D_SRC:-$(dirname "$GOWA_PS4_VKD3D")/vkd3d-2.1}"
        [ -f "$GOWA_PS4_VKD3D/libvkd3d.a" ] && [ -f "$VSRC/include/vkd3d.h" ] || { echo "GOWA_PS4_VKD3D: no libvkd3d.a in $GOWA_PS4_VKD3D or no $VSRC/include/vkd3d.h" >&2; exit 2; }
        opt+=(-DPS4_VKD3D_BUILD="$GOWA_PS4_VKD3D" -DPS4_VKD3D_SRC="$VSRC")
    else
        opt+=(-DPS4_VKD3D_BUILD="$HOME/ps4kit-build/build/vkd3d" -DPS4_VKD3D_SRC="$HOME/ps4kit-build/src/vkd3d-2.1")
    fi
    SYSROOT="${PS4_SYSROOT:-$HOME/ps4kit-build/sysroot}"
    cmake -S "$SRC" -B "$BUILD" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$HOME/ps4-kit/toolchain/ps4-kit-toolchain.cmake" \
        -DCMAKE_BUILD_TYPE=Release -DGOWA_PS4=ON "${opt[@]}" \
        -DPS3RECOMP_FFMPEG_RUNTIME=ON -DPS3RECOMP_FFMPEG_STATIC=ON \
        -DPS3RECOMP_FFMPEG_INCLUDE_DIR="$SYSROOT/include" -DPS3RECOMP_FFMPEG_LIB_DIR="$SYSROOT/lib" \
        -DPS3RECOMP_NO_SDL=ON -DASCENSION_SPU_FMA=OFF -DASCENSION_PPU_AVX2=OFF \
        -DASCENSION_PPU_LEAN_STORES=$LEAN -DASCENSION_PPU_WB=$WB -DASCENSION_PPU_VM_FAST=$VMF \
        -DASCENSION_PPU_TRAMP_CTX=$PTLS -DASCENSION_PPU_DISPATCH_TLS1=$PTLS \
        -DASCENSION_SPU_CODEGEN2=ON \
        -DPS4_KIT_NETFS=OFF \
        > "$LOGS/configure-ps4.log" 2>&1 || { tail -30 "$LOGS/configure-ps4.log"; exit 1; }
    echo "configured: PPU lean stores $LEAN, write-back $WB, VM fast $VMF, ctx TLS $PTLS, SPU codegen2 ON, $(grep -o 'FFmpeg: .*linked in[^,]*' "$LOGS/configure-ps4.log" | head -1 || echo 'FFmpeg NOT linked')"
    grep -E "PGO: " "$LOGS/configure-ps4.log" || true
    t0=$SECONDS
    if ninja -C "$BUILD" -j "$JOBS" -k 0 > "$LOGS/build-ps4.log" 2>&1; then
        echo "build OK in $((SECONDS - t0)) s: $BUILD/AscensionRecomp_eboot/eboot.bin"
    else
        echo "build FAILED after $((SECONDS - t0)) s (log: $LOGS/build-ps4.log)"
        grep -E "error:|FAILED:|undefined symbol|undefined reference" "$LOGS/build-ps4.log" | head -50
        exit 1
    fi
    ;;
pkg)
    # out/GOWA-vXX.YY.pkg: the eboot and the icons (sce_sys/local/ = your disc's art, else the original
    # art in sce_sys/). The game itself stays in /data/GOWA/game (scripts/upload-game.py). The ELF is
    # kept as oelf/vXX.YY.elf for the crash log's addresses (llvm-symbolizer --obj=...).
    VERSION="${GOWA_VERSION:?GOWA_VERSION=XX.YY}"
    BUILD="${GOWA_PS4_BUILD:-$B/build-ps4}"
    OUT="${GOWA_PS4_OUT:-$REPO/out}"
    EBOOT="$BUILD/AscensionRecomp_eboot/eboot.bin"
    [ -f "$EBOOT" ] || { echo "no $EBOOT: build-gowa.sh ps4 first" >&2; exit 1; }
    source "$HOME/ps4-kit/toolchain/env.sh"
    STAGE="$WORK/stage"
    rm -rf "$STAGE"
    mkdir -p "$STAGE/sce_sys" "$WORK/out" "$WORK/oelf" "$OUT"
    cp "$EBOOT" "$STAGE/eboot.bin"
    for f in icon0.png pic1.png; do
        if [ -f "$PROJ/sce_sys/local/$f" ]; then cp "$PROJ/sce_sys/local/$f" "$STAGE/sce_sys/"
        elif [ -f "$PROJ/sce_sys/$f" ]; then cp "$PROJ/sce_sys/$f" "$STAGE/sce_sys/"; fi
    done
    # The renderer's shaders as d3dcompiler_47 made them (shaders/dxbc: the helper's, scripts/shader-helper.sh),
    # in one file: /app0/shaders/d3dcompile.pack (ps4-kit gpu/ps4_d3dcompile.c)
    if ls "$PROJ/shaders/dxbc/"*.dxbc >/dev/null 2>&1; then
        mkdir -p "$STAGE/shaders"
        python3 "$PS4_KIT/scripts/d3dcompile-helper.py" pack "$PROJ/shaders" "$STAGE/shaders/d3dcompile.pack"
    fi
    PKG="$(bash "$PS4_KIT/scripts/make-pkg.sh" "$STAGE" GOWA00001 "God of War: Ascension" "$VERSION" GOWA "$WORK/out" | tail -1)"
    cp "$PKG" "$OUT/GOWA-v$VERSION.pkg"
    cp "$BUILD/AscensionRecomp" "$WORK/oelf/v$VERSION.elf"
    echo "package: $OUT/GOWA-v$VERSION.pkg ($(stat -c %s "$OUT/GOWA-v$VERSION.pkg") bytes)"
    ;;
*)
    echo "unknown mode $MODE (linux | ps4 | pkg)" >&2
    exit 2
    ;;
esac
