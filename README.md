<p align="center">
  <img src="docs/images/banner.png" alt="Ascension for PS4, a static recompilation (abandoned)" width="100%">
</p>

<p align="center">
  <img alt="Status: abandoned" src="https://img.shields.io/badge/status-abandoned-b03a2e">
  <img alt="PS4 homebrew" src="https://img.shields.io/badge/PS4-homebrew-1f5fd6">
  <img alt="Static recompilation" src="https://img.shields.io/badge/PS3-static%20recompilation-d6a860">
  <a href="LICENSE"><img alt="MIT" src="https://img.shields.io/badge/license-MIT-6c9a5a"></a>
</p>

<h3 align="center">God of War: Ascension, recompiled for the PS4. It works, but the PS4 is too slow to play it.</h3>

<p align="center">
  <a href="#why-it-was-abandoned"><b>Why it was abandoned</b></a> ·
  <a href="#performance-tests">Performance tests</a> ·
  <a href="#building-it">Building it</a> ·
  <a href="#the-lab">The lab</a> ·
  <a href="#thanks">Thanks</a>
</p>

---

> [!WARNING]
> **This PS4 port is abandoned because of performance.** It boots, draws the game correctly and plays,
> but at **3 to 7 frames per second** in gameplay, even on a PS4 Pro in Boost Mode. The PS4's Jaguar CPU
> cannot run the game's SPU work (the PS3's six SPU co-processors, translated to x86 code) fast enough.
> Twenty-two test builds of optimisation took it from about 4.5 to about 6 fps; reaching 30 fps would
> need the CPU work cut by roughly five times. The same code runs at **31-38 fps on a PS5**. The source is published so that
> anyone can learn from it or build on it. No further PS4 releases are planned, and no package is
> provided.

## Overview

This is a port of the PS3 game **God of War: Ascension** to jailbroken PS4 consoles, built on
**[BilalReloaded's PC port](https://github.com/bc160201983/GoW-Ascension-Recomp)**, a *static
recompilation*. It is not an emulator. Tools translate the game's PowerPC (PPU) and SPU machine code
into C and C++ ahead of time, a runtime (ps3kit) stands in for the PS3's system libraries, and a
Direct3D 12 renderer draws the RSX graphics work. On the PS4, Direct3D 12 runs through vkd3d and
Mesa's RADV Vulkan driver, by way of [ps4-kit](https://github.com/iHaiDeeZ/ps4-kit).

> [!IMPORTANT]
> **No game code or game data is in this repository.** You need **your own copy** of the game (the US
> disc, BCUS98232 1.00) and you translate it yourself with the steps below. The translated code is made
> from the game: never share it, or a package built from it.

The PC port itself, with its launcher and online play, is upstream's: see
[bc160201983/GoW-Ascension-Recomp](https://github.com/bc160201983/GoW-Ascension-Recomp). This
repository adds the PS4 work on top of its 0.2.0 release.

## Why it was abandoned

The PS3 does most of this game's heavy lifting on its SPUs. Geometry (Sony's EDGE library: skinning,
culling, lighting and vertex packing for every draw), skeletal animation, the procedural noise, audio
decoding and post-processing all run there as small jobs. Translated, every one of those jobs is x86
code that the PS4's CPU has to run, next to the game's main PowerPC code and the renderer.

The PS4 Pro has eight Jaguar cores at 2.1 GHz in Boost Mode, and a game shares them with the system.
In gameplay the SPU worker threads were **82-85% busy** while the GPU sat at **2-6%**. More GPU (NEO
mode, the Pro's bigger GPU) changes nothing; the frame rate is set by the CPU.

What was tried, in order (all of it is in this repository's history, each change behind its own switch):

- **SPU code:** register-local lifting, exact SSE4.1 forms of the SPU helpers, direct exits and channel
  fast paths, loop registers kept in locals, native (hand-written) versions of the hottest EDGE, joint,
  noise and audio loops, SPU float multiply-adds done in double precision instead of an exact software
  routine (the Jaguar has no FMA3), and an exact btver2 form of every AVX2/FMA instruction the natives use.
- **SPU scheduling:** pool sizes, priorities, cooperative yields, round-robin scheduling, keeping the
  game's threads off the core the system shares.
- **PPU code:** a register-caching lift with lean guest-stack stores, a write-back lift, 49 native
  vector functions, fast guest memory access (MOVBE).
- **Renderer:** the PS3 command stream walked with less work per draw, texture write-watching instead
  of hashing, pipeline warming, in-pass occlusion queries, GPU lighting for EDGE.
- **Quality:** 720p, dynamic shadows, motion blur and depth of field off.

Each step gained something, and the PS5 build gained a lot from the same work, but on the PS4 the
total stayed in single digits.

## Performance tests

Measured on the consoles with the game's own counters (the lab's `stats`, the log's `[fps]` and
`[perf]` lines). "Draws" is the number of PS3 draw calls in a frame, a rough measure of how heavy the
scene is.

| Version | Console | Where | Frame rate | Notes |
|---|---|---|---|---|
| v00.08 | PS4 | gameplay, ~950-2,200 draws | ~4.5 fps, stretches of 1-2 fps | The renderer waited 135-367 ms a frame for SPU work |
| v00.11 | PS4 | opening cinematic | ~4.5 fps | Frames ~210 ms; the 4 SPU workers 93-97% busy |
| v00.11 | PS4 | Fury fight, ~1,400 draws | 3.0-3.4 fps | Renderer ~98 ms a frame, waiting for SPU work 160-220 ms |
| v00.14 | PS4 | opening cinematic, ~1,130 draws | 5.2-5.4 fps | SPU workers 92-95% busy |
| v00.18 | PS4 Pro | gameplay, A/B in one session | 4.4 → 5.0 fps | 4 SPU workers vs 5 |
| v00.19 | PS4 Pro | gameplay | 4-6 fps | GPU 3-6% busy, SPU 82-85% |
| v00.20 | PS4 Pro | gameplay, same start as v00.19 | 7.9 → 9.5 and 4.8 → 5.6 fps (+17%) | SPU multiply-adds in double precision; a heavier scene after it at 2.7-2.8 fps |
| v00.22 | PS4 Pro | the temple, ~1,700-2,000 draws | **4.4-7.4 fps** | The final build. SPU workers 82% busy, GPU 2-3%, renderer 67-69 µs a draw (119-135 ms a frame) |
| PS5 build | PS5 | the same temple save, ~1,650 draws | **31-38 fps** | The same source, on Zen 2 |

"PS4" is a standard PS4; "PS4 Pro" ran in Boost Mode (the log reads the CPU at 2,086-2,088 MHz). The
PS5 figure is the PS5 build of this same code with its own settings (2x render scale, profile-guided
optimisation), included to show that the limit is the CPU.

## What works

- Boots from the European 1.00 executable made from your US disc, through the menus and into the game.
- The picture is correct (the SPU MLAA pass is replaced by an RPCS3 patch).
- Movies play (FFmpeg linked in for cellVdec).
- Saves load and save (`/data/GOWA/hdd0`).
- The DualShock 4 is the PS3 controller.

## Building it

**You need:** a Linux or WSL machine with clang, CMake, Ninja and Python 3 (with Pillow);
**[ps4-kit](https://github.com/iHaiDeeZ/ps4-kit)** set up in `~/ps4-kit` with its sysroot, vkd3d and
FFmpeg built; your own **US disc of the game (BCUS98232, version 1.00)**, with its `EBOOT.BIN`
decrypted to an ELF using your own tools; a jailbroken PS4 with GoldHEN and its FTP server.

1. Make the European executable the port's addresses are written for:
   `bash ps4/scripts/setup.sh <your decrypted EBOOT.elf>`
2. Translate the game (PPU code to C++, SPU programs to C, the game patches, the native hooks):
   `bash ps4/scripts/prepare.sh`
3. Translate the PPU code again in its faster forms:
   `bash ps4/scripts/relift-ppu-lean.sh`, then `bash ps4/scripts/relift-ppu-wb.sh`
   (the write-back lift with the native PPU functions).
4. Optional: vkd3d with this port's patch (`ps4/vkd3d/vkd3d-2.1-gowa-ps4.patch` on a copy of
   ps4-kit's vkd3d 2.1) for pipeline warming and in-pass occlusion queries; point
   `GOWA_PS4_VKD3D` at its build folder.
5. Build the eboot and the package:
   `bash ps4/scripts/build-gowa.sh ps4`, then `GOWA_VERSION=00.22 bash ps4/scripts/build-gowa.sh pkg`
   (`out/GOWA-v00.22.pkg`).
6. Put your disc's `PS3_GAME` folder in `ps4/game/`, with the European `EBOOT.ELF` from step 1 copied in
   as `PS3_GAME/USRDIR/EBOOT.ELF`, and upload it once:
   `py ps4/scripts/upload-game.py --host <your PS4's IP>` (to `/data/GOWA/game`).
7. Install the package with GoldHEN and start **God of War: Ascension** from the home screen.

> [!NOTE]
> The build steps are the ones the released test builds used, gathered from the project's working
> scripts. They were not re-run from a clean checkout for this publication.

The renderer's shaders are compiled by Microsoft's compiler on a Windows PC while the game runs
(`bash ps4/scripts/shader-helper.sh <your PS4's IP>`, ps4-kit's helper); the next package carries them.
Without the helper, vkd3d compiles them on the console and the first sight of each one stalls.

The translated files and everything generated from them (`ascension/src/`, `ascension/meta/`, the
`edge_hle_merged*.c`, `ibl_*.h` and `nz_*_gen.h` files the configure step makes from your lift) are
git-ignored. Keep them that way.

**Profile-guided optimisation:** `GOWA_PGO=gen` builds an instrumented eboot (about 10 fps) that
writes its counters to `/data/GOWA/pgo`; fetch them with `py ps4/scripts/pgo-fetch.py --host <IP>`,
merge with `bash ps4/scripts/pgo-merge-ps4.sh <folder>`, then build with `GOWA_PGO=use
GOWA_PGO_PROFILE=<the .profdata>`. The profile runtime is in `pgo/` (LLVM compiler-rt, Apache-2.0 with
LLVM exceptions).

**The PS5 build:** the shell (`ascension/ps4/gowa_ps4.cpp`) and the CMake project also build a PS5
title, but the PS5 platform kit and its scripts are not part of this repository.

## The lab

While the game runs it listens on port 9334 for one client at a time:
`py -3 ps4/scripts/gowa-lab.py <your PS4's IP> <command>`.

| Command | What it does |
|---|---|
| `stats` | Frames shown and game flips over a second, the latest status, fps, perf and hitch lines |
| `log [n]` | The log's last n lines |
| `threads` | The kernel's view of every thread |
| `profile on`, `profile off`, `profile` | The hot-spot profiler (`/data/GOWA/profile.log`) |
| `shot` | The next frame as a PNG, in `ps4/logs/shots/` |
| `pool [n [prio]]` | The SPU worker pool, live |
| `sched` | SPU thread scheduling, live |
| `edge`, `egpu`, `ppn` | The native EDGE code, GPU lighting and native PPU functions: counts, and on/off live |
| `occl`, `vkq` | The occlusion-query settings and vkd3d's in-pass queries |
| `pgo dump`, `pgo reset` | An instrumented build's counters |

**Settings without a rebuild:** `/data/GOWA/env.txt` takes `NAME=value` lines that win over the
defaults, one per line (for example `PS3_RENDER_SCALE=200`, `PS3_NO_SHADOWS=0`, `GOWA_EDGE_GPU=0`).
The log is `/data/GOWA/logs/gowa.log`.

### The PS4 defaults (v00.22)

| Setting | PS4 | Why |
|---|---|---|
| `PS3_RENDER_SCALE` | 100 (1280x720) | 2x needs four times the render-target memory |
| `PS3_NO_SHADOWS` | 1 | Dynamic shadows cost about 10% (measured on the PS5) |
| `PS3_PATCHES` | SPU MLAA off, motion blur off, depth of field off, Unlock FPS | MLAA would run on the SPUs |
| `GOWA_EDGE_GPU` / `_BIN` | 2 / 1 | EDGE's lighting and binormals on the idle GPU |
| `GOWA_EDGE`, `GOWA_PPN` | on | The native SPU and PPU code |
| `LD_TEX_WATCH`, `LD_TEX_HASH2` (SSE2) | on | Textures re-read only when the game writes them |
| `LD_VKPIPE_WARM`, `VKD3D_GOWA_INPASS_QUERIES` | 1 | Need the patched vkd3d |
| `OCCL_GOV_TRIPS` | 0 | The occlusion governor off |
| `ZP_THREADS` / `ZP_ACTIVE` | 6 / 5 | Five SPU workers running |
| `SPU_SCHED` / `SPU_YIELD_SLEEP` / `SPU_YIELD_US` | rr / 16 / 2000 | Cooperative yields that stopped the v00.16-v00.19 freezes |
| `W2_IDX`, `LD_VCOPY_NT`, `SPU_FRAG_SCAN8` | off | AVX2 only (checked at run time) |

## Good to know

- Only the European 1.00 code layout is supported; the US disc is converted to it by `setup.sh`.
- Developed on a standard PS4 (firmware 13.52) and a PS4 Pro (firmware 14.00, Boost Mode on), with
  GoldHEN.
- On a PS4 Pro without Boost Mode the game shows a notification asking for it.
- Online play is not part of the PS4 build.

## Thanks

- **[BilalReloaded](https://github.com/bc160201983/GoW-Ascension-Recomp)**: the PC port and the
  ps3kit runtime this port is built on (MIT)
- **[otavix010](https://github.com/otavix010/gow-ascension-pc)**: native EDGE functions
  (`ascension/host/spu/edge_otavix/`, MIT)
- **[rigaz29 / Ascension-R](https://github.com/rigaz29/Ascension-R)**: General6's noise shortcut and
  cells, which this port's natives follow (MIT)
- **[RPCS3](https://rpcs3.net)**: the game patches (`ascension/patches-rpcs3/`) and the reference for
  SPU float semantics
- **[vkd3d](https://gitlab.winehq.org/wine/vkd3d)** and **[Mesa](https://mesa3d.org)**: Direct3D 12 on
  Vulkan, and the RADV driver
- **[OpenOrbis](https://github.com/OpenOrbis)** and **[ps4-kit](https://github.com/iHaiDeeZ/ps4-kit)**:
  the PS4 toolchain and platform layer
- **[LLVM](https://llvm.org)**: compiler-rt's profile runtime in `pgo/`

## License and disclaimer

Released under the **MIT License**, as upstream. See [LICENSE](LICENSE). Third-party code keeps its own
licence (see `licenses/`, `ascension/host/spu/edge_otavix/LICENSE`, the SPDX headers in `pgo/`).

This is a fan-made project with no ties to Sony Interactive Entertainment or Santa Monica Studio.
God of War is a trademark of Sony Interactive Entertainment; PlayStation, PS3, PS4 and PS5 are
trademarks of Sony Interactive Entertainment. Please only play games you own. This project won't help
you find or share game files.
