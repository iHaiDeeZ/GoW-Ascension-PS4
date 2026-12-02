// God of War: Ascension on the PS4 and the PS5: the app's shell around ps3recomp's boot harness. The PS5 title
// (the God of War project's ps5/; its build defines __ORBIS__ too) builds this file as it is, with __PROSPERO__
// branches where the PS5 differs: the data folder can be the title's own (ps5_kit_data_dir: /app0/GOWA when the
// title cannot write /data/GOWA), no PS4 Pro check, no shared-core probe, the PS5's defaults.
//
// What main() needs there and a PC passes it: the PPU ELF to boot (main gets no arguments on the PS4),
// the game's folders, the runtime's defaults for this console, and logs in a file.
//
//   /app0/game/PS3_GAME/...      the game inside a full package, or else
//   /data/GOWA/game/PS3_GAME/... the game put there once (scripts/upload-game.py)
//     .../USRDIR/EBOOT.ELF       the European 1.00 executable the port is built from (tools/us_to_eu.py)
//   /data/GOWA/hdd0              /dev_hdd0 (saves, the game's installed data)
//   /data/GOWA/hdd1              /dev_hdd1 (the game's cache)
//   /data/GOWA/logs/gowa.log     this run's log (gowa.prev.log: the run before)
//   /data/GOWA/env.txt           optional NAME=value lines, set before the defaults (a test switch
//                                without a rebuild)
//   /data/GOWA/d3dcompile        the renderer's shaders as Microsoft's compiler made them (ps4-kit
//                                gpu/ps4_d3dcompile.c), /app0/shaders/d3dcompile.pack: the package's
//   /data/GOWA/mesacache         the GPU driver's compiled shaders
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#include <xmmintrin.h>
#include <emmintrin.h>

#include <atomic>

#include "ps4_kit.h"
#include "ps4_kit_diag.h"
#if defined(PS3RECOMP_VKD3D)
#include "ps4_d3d12.h"
#endif

// The kit's crash log, boot trace and hang reports go to the app's own folder.
PS4_DIAG_DATA_DIR("/data/GOWA");

namespace {

// The app's folder: /data/GOWA. On the PS5 its kit picks it (ps5/kit/ps5_kit.c): /data/GOWA when the title can
// write there, else /app0/GOWA, the title's own folder (/data/homebrew/<title id>/GOWA over FTP).
#if defined(__PROSPERO__)
extern "C" const char* ps5_kit_data_dir(void);
extern "C" void ps5_kit_cpu_report(char* out, size_t size);   // ps5/kit/ps5_kit.c: getrusage over the last call
extern "C" void ps5_kit_log_open(int fd, FILE* file);         // ...the asynchronous log (v00.07)
extern "C" void ps5_kit_log_report(char* out, size_t size);
extern "C" void ps3_fast_clock_set(int on);                    // ps3kit win32_compat.c: the TSC clock (v00.10)
extern "C" void ps5_kit_pin(const char* prefix, uint64_t mask, char* out, size_t size);   // the lab's "pin"
extern "C" void ps5_kit_pin_reload(void);                     // PS5_PIN read again (after env.txt)
extern "C" void ps5_kit_cpumode(const char* arg, char* out, size_t size);   // the lab's "cpumode" (v00.14)
extern "C" void ps3_fast_clock_report(char* out, size_t size);
const char* data_dir() { return ps5_kit_data_dir(); }
#else
const char* data_dir() { return "/data/GOWA"; }
#endif
// The native PPU functions (ppunative: the lift's ppu_native.cpp, GOWA_PPN); weak: a lift made without them has none
extern "C" __attribute__((weak)) int ppn_configure(const char* spec, char* out, size_t size);
extern "C" void edge_native_lab(const char* arg, char* out, size_t size);   // the lab's "edge" (host/spu/edge_native.c)

// the lab's "egpu" (host/spu/edge_gpu_light.c, v00.29): EDGE's vertex lighting on the GPU, GOWA_EDGE_GPU live
extern "C" void edge_gpu_light_lab(const char* arg, char* out, size_t size);
extern "C" void ld_oc_lab(const char* arg, char* out, size_t size);   // the lab's "occl" (rsx_live_draw.c, v00.34)
#if defined(GOWA_PS5_PGO_GEN)
// An instrumented build (ASCENSION_PGO=GEN, the PS5's ps5/pgo/gowa_pgo.c): the counters into <data>/pgo, the lab's "pgo"
extern "C" void gowa_pgo_start(const char* data_dir);
extern "C" void gowa_pgo_lab(const char* arg, char* out, size_t size);
#endif
// vkd3d (PS5 build, ~/ps5-build/vkd3d-2.1; PS4 v00.22: the same patch on a copy of ps4-kit's vkd3d,
// vkd3d-2.1-gowa-ps4.patch): D3D12 occlusion queries begun and ended inside the Vulkan render pass instead of ending
// it at every BeginQuery and EndQuery (v00.34). VKD3D_GOWA_INPASS_QUERIES=1 at boot, the lab's "vkq 0|1" live (for
// command lists Reset afterwards). Weak: a PS4 build on the kit's own vkd3d has none ("vkq" says so).
extern "C" __attribute__((weak)) void vkd3d_gowa_set_inpass_queries(int on);
extern "C" __attribute__((weak)) int vkd3d_gowa_get_inpass_queries(void);
extern "C" __attribute__((weak)) unsigned int vkd3d_gowa_get_inpass_stats(uint64_t* counters, unsigned int count);

// "<data folder>/<rel>", in one of eight rotating buffers of the calling thread (a call's users copy it)
const char* dpath(const char* rel) {
    static thread_local char buf[8][224];
    static thread_local unsigned k;
    char* b = buf[k++ & 7];
    snprintf(b, sizeof buf[0], "%s/%s", data_dir(), rel);
    return b;
}

bool exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

void make_dir(const char* path) {
    if (mkdir(path, 0777) != 0 && errno != EEXIST) fprintf(stderr, "[ps4] mkdir %s: %s\n", path, strerror(errno));
}

// Every line of env.txt is NAME=value; '#' starts a comment. Values set there win over the defaults
// below (setenv with overwrite 0 there).
void load_env_file(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[1024];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char* s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '#' || *s == '\n' || *s == '\r' || !*s) continue;
        char* eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char* v = eq + 1;
        size_t len = strlen(v);
        while (len && (v[len - 1] == '\n' || v[len - 1] == '\r' || v[len - 1] == ' ')) v[--len] = 0;
        setenv(s, v, 1);
        printf("[ps4] env.txt: %s=%s\n", s, v);
        n++;
    }
    fclose(f);
    printf("[ps4] env.txt: %d setting(s)\n", n);
}

void set_default(const char* name, const char* value) { setenv(name, value, 0); }

// The PS4 Pro (v00.18). The game runs in the Pro's PS4 mode: no NEO flag in param.sfo (ps4-kit make-pkg.sh), because
// NEO mode hands the app the Pro's own GPU (36 compute units, its own tiling) and the kit's RADV describes only the
// PS4's (Liverpool, gfx7: 18 CUs, 2 shader engines, 8 pipes); ports that set it froze. NEO mode would add nothing here
// anyway: the GPU is a few percent busy and the CPU gets no more there than in Boost Mode. Boost Mode
// (Settings > System) runs the CPU at 2.13 GHz instead of 1.6 for an app without the flag: a third more for the SPU
// work that limits this game. The log says which console and clock it found; a Pro without Boost Mode also gets a
// system notification (the console's own popup: the game's on-screen text does not render on the PS4 yet).
extern "C" int32_t sceKernelHasNeoMode(void);
extern "C" int32_t sceKernelIsNeoMode(void);
extern "C" int32_t sceKernelSendNotificationRequest(int32_t device, void* request, size_t size, int32_t blocking);

struct ps4_notification {   // libkernel's (OpenOrbis' OrbisNotificationRequest): the text at byte 45
    int32_t type, req_id, priority, msg_id, target_id, user_id, unk1, unk2, app_id, error_num, unk3;
    unsigned char use_icon_image_uri;
    char message[1024];
    char icon_uri[1024];
    char unk[1024];
};

void ps4_notify(const char* text) {
    static ps4_notification n;   // 3 KiB: not on the constructor's stack
    memset(&n, 0, sizeof n);
    n.target_id = -1;
    snprintf(n.message, sizeof n.message, "%s", text);
    sceKernelSendNotificationRequest(0, &n, sizeof n, 0);
}

void pro_check() {
#if defined(__PROSPERO__)
    printf("[ps4] console: PS5 (TSC %u MHz)\n", ps4_kit_cpu_mhz());
    {   // v00.10: the guest clocks and QueryPerformanceCounter read the TSC (ps3kit win32_compat.h ps3__mono_ns)
        char clk[300];
        ps3_fast_clock_report(clk, sizeof clk);
        printf("[ps4] clock: %s\n", clk);
    }
#else
    const int pro = sceKernelHasNeoMode();
    const int neo = sceKernelIsNeoMode();
    const unsigned mhz = ps4_kit_cpu_mhz();
    const bool boost = mhz >= 1900;   // ~1600 on a PS4 or a Pro without Boost Mode, ~2130 with it
    printf("[ps4] console: %s%s, CPU %u MHz%s\n", pro ? "PS4 Pro" : "PS4", neo ? " in NEO mode" : "", mhz,
           !pro ? "" : boost ? " (Boost Mode on)" : " (Boost Mode OFF: Settings > System > Boost Mode gives 2.13 GHz)");
    const char* e = getenv("GOWA_BOOST_HINT");
    if (pro && !boost && !(e && e[0] == '0'))
        ps4_notify("God of War: Ascension runs faster with Boost Mode on (Settings > System > Boost Mode): "
                   "the CPU is at 1.6 GHz instead of 2.13 GHz.");
#endif
}

// v00.20's SPU fma (spu_helpers.h spu__xs_fma_dbl, RPCS3's way on CPUs without FMA3) reads singles into
// doubles with cvtps2pd and counts on DAZ reading a denormal single there as zero, as the SPU and the SSE
// arithmetic do: bit for bit on the PC's Intel CPU (tests/test_spu_float_neon.c). The log says whether the
// Jaguar does the same.
void spu_fp_check() {
    alignas(16) uint32_t in[4] = {0x00000001u, 0x807FFFFFu, 0x3F800000u, 0x00400000u};   // denormals and 1.0
    const unsigned saved = _mm_getcsr();
    _mm_setcsr(saved | 0xE040u);   // the SPU float mode: round toward zero, FTZ, DAZ
    __m128 v = _mm_load_ps(reinterpret_cast<const float*>(in));
    __asm__ volatile("" : "+x"(v));   // no folding at compile time
    __m128d lo = _mm_cvtps_pd(v), hi = _mm_cvtps_pd(_mm_movehl_ps(v, v));
    __asm__ volatile("" : "+x"(lo), "+x"(hi));
    _mm_setcsr(saved);
    double d[4];
    _mm_storeu_pd(d, lo);
    _mm_storeu_pd(d + 2, hi);
    const bool ok = d[0] == 0.0 && d[1] == 0.0 && d[2] == 1.0 && d[3] == 0.0;
    printf("[spu-fp] cvtps2pd under DAZ: denormal singles -> %g %g %g (%s)\n", d[0], d[1], d[3],
           ok ? "read as zero: SPU fma gives the SPU's results"
              : "NOT zero: an SPU fma with a denormal operand can differ from the SPU");
}

// The log: stdout and stderr both into one file, line-buffered so a kill loses at most a line. Not
// freopen: musl's moves the new file onto the stream's descriptor with dup3, which the PS4's kernel
// lacks; v00.01's freopen created gowa.log and failed, and the whole log went nowhere. open + dup2, as
// Blur and Skylanders do.
void open_log() {
    char path[256], prev[256];
    snprintf(path, sizeof path, "%s/logs/gowa.log", data_dir());
    snprintf(prev, sizeof prev, "%s/logs/gowa.prev.log", data_dir());
    if (exists(path)) {
        unlink(prev);
        rename(path, prev);
    }
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        ps4_boot_tracef("gowa: %s cannot be created (errno %d)", path, errno);
        return;
    }
#if defined(__PROSPERO__)
    // A PS5 title may not dup2 (the console refuses it with EPERM; PS5 v00.01's log stayed empty): the streams
    // themselves move to the file, as the PS5 platform layer's ps5_klog_capture_stderr does. What is written to
    // descriptors 1 and 2 directly does not reach it.
    FILE* const log = fdopen(fd, "w");
    if (log) {
        setvbuf(log, nullptr, _IOLBF, 0);
        stdout = log;
        stderr = log;
        // v00.07: everything the eboot prints there goes through the kit's ring and one writer thread (the stream's
        // lock, one write() a line, held the RSX walker and SPU workers for seconds)
        ps5_kit_log_open(fd, log);
    } else {
        close(fd);
    }
    ps4_boot_tracef("gowa: log %s (the streams moved to it: %s; asynchronous)", path, log ? "yes" : "no");
#else
    const int out = dup2(fd, 1), err = dup2(fd, 2);
    if (fd > 2) close(fd);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IOLBF, 0);
    ps4_boot_tracef("gowa: log %s (stdout %d, stderr %d)", path, out, err);
#endif
    const time_t now = time(nullptr);
#if defined(__PROSPERO__)
    printf("[ps4] God of War: Ascension (PS5) log, %s", ctime(&now));
#else
    printf("[ps4] God of War: Ascension (PS4) log, %s", ctime(&now));
#endif
    printf("[ps4] CPU %u MHz\n", ps4_kit_cpu_mhz());
    pro_check();
    spu_fp_check();
}

// Before main and the runtime's own static constructors (their prints land in the log too), after the
// kit's (101).
__attribute__((constructor(200))) void gowa_early() {
    make_dir(data_dir());
    make_dir(dpath("logs"));
    make_dir(dpath("hdd0"));
    make_dir(dpath("hdd1"));
    open_log();
    load_env_file(dpath("env.txt"));
#if defined(__PROSPERO__)
    if (const char* fc = getenv("PS5_FAST_CLOCK")) ps3_fast_clock_set(fc[0] != '0');   // env.txt's word on the clock
    ps5_kit_pin_reload();   // threads named from here on follow env.txt's PS5_PIN (or the default placement)
#endif
    // Relative paths (the trophy cache's gamedata/..., the renderer's caches) under the app's folder: the
    // working directory was the read-only package's, and v00.02's trophy cache writes failed there.
    if (chdir(data_dir()) != 0) printf("[ps4] chdir %s: %s\n", data_dir(), strerror(errno));
    // The D3D12 renderer is the Windows build's: its cache and dump paths are spelt with '\' (the shader
    // cache's scratch\rsx_shader_cache_v2\...), fopen'd as well. The kit reads '\' as '/' in every path.
    ps4_kit_set_windows_paths(nullptr);

    // Host stacks. ps3recomp gives every PPU and SPU thread 256 MiB (each guest call is a host call),
    // which Windows reserves and commits as it grows; the PS4 maps a stack whole, from the ~290 MiB of
    // flexible memory the app has: v00.01's second such thread failed, and every one after it. Those
    // are reserved now and backed with direct memory as they grow (1 MiB at once: 150 s of the Linux
    // build's boot went 444 KiB deep at most, scripts/stack-depths.sh). Every other thread's stack
    // comes from the heap (direct memory too), leaving flexible memory to the system's libraries.
    ps4_kit_set_lazy_thread_stacks(16u << 20, 1u << 20);
    ps4_kit_set_thread_stacks_from_heap(1);

    // The renderer's defaults for this console (before the title's: set_default keeps the first value).
    // Its decoded-texture cache is sized for a PC's graphics card (1024 MB); here it shares the ~4.5 GiB
    // of direct memory with the guest's memory, the heap and the renderer's 450 MB of upload buffers.
#if !defined(__PROSPERO__)   // the PS5 has 12 GB of direct memory: the title's 1024 MB
    set_default("LD_TEX_CACHE_MB", "512");
#endif

#if defined(PS3RECOMP_VKD3D)
    // Shaders. The renderer writes HLSL and compiles it with D3DCompile; vkd3d's HLSL compiler refused
    // its first compute shader (v00.03: GetDimensions on a RWTexture2D) and takes seconds a shader on the
    // Jaguar. The kit's D3DCompile takes Microsoft's compiler's bytecode instead: the package's pack, this
    // console's cache, or a helper on the PC (ps4-kit scripts/d3dcompile-helper.py serve <console>) that
    // the app waits for (10 s) at the first shader neither has. The GPU driver's own compiles of them
    // (DXBC -> SPIR-V -> GCN) go into Mesa's disk cache: once a console, not once a run.
    make_dir(dpath("mesacache"));
    set_default("MESA_SHADER_CACHE_DIR", dpath("mesacache"));
    ps4_d3dcompile_setup(dpath("d3dcompile"), "/app0/shaders/d3dcompile.pack", 9333);
#endif

    // The game's own anti-aliasing (MLAA) was SPU work on the PS3; here it is CPU work, and the renderer holds
    // each frame's GET_REPORT until those SPU tasks finish (GCM_REPORT_SPU_HOLD_MS): v00.04 waited ~65 ms of
    // every frame for them (13 fps). Off on the PS4; the renderer's SMAA on the GPU (LD_SMAA, a title
    // default) smooths the finished frame instead. The switch is RPCS3's SPU patch (patches-rpcs3, the MLAA
    // program's two instructions), as the EU PC port had it built in. v00.05-v00.09 used "Disable MLAA", the PPU
    // half, alone: every 3D scene was black (the PC build showed it, 2026-11-26); with MLAA on, gameplay is
    // black on the PC too (the SPUs post-process a frame that exists only on the GPU). With this patch the
    // opening movie must be decoded (FFmpeg): with the decoder callback-only it never ended on the PC.
    // Motion blur is off as well (v00.16, RPCS3's "Disable Motion Blur", the PPU side): the PC's opening cinematic did
    // 5-8% less SPU work a frame without it (scripts/spu-bench.py: ~92 -> 85-87 ms a frame).
    // Depth of field is off too (PS5 v00.09, both consoles' builds from then on; RPCS3's "Disable Depth of Field"): it is
    // SPU work. The PC's gameplay benchmark from the user's checkpoint with the consoles' settings (scripts/spu-bench.py
    // --seconds 130 --press-to 40 --from 70 --to 125): 205 -> 157 ms of SPU work a frame, 24.1 -> 30.0 fps (the cap),
    // and the same frame at 22.6 -> 30 fps with the game no longer slowed to 75% speed; the background is sharp instead
    // of blurred, the picture otherwise the same.
    // PS3_PATCHES in env.txt picks other patches (the list replaces this one, '|' between names).
    // Unlock FPS (v00.34, the user asked for no 30 cap): the game's clock follows real time instead of 1/30 s a frame
    // (ascension_defaults.cpp then sets PS3_FPS_LIMIT 60), so gameplay keeps its speed at any frame rate. A
    // PS3_PATCHES line in env.txt without it brings the cap back.
    set_default("PS3_PATCHES", "Disable SPU MLAA - God of War: Ascension (01)|Disable Motion Blur|Disable Depth of Field|"
                               "Unlock FPS");

    // Quality for the frame rate (v00.16: lower quality, shadows off, so that the PS4 gets near 30 fps).
    //   PS3_NO_SHADOWS=1: the game's dynamic shadows off (its own switch word, ps3kit cellPad.c; the in-game menu's
    //     "Dynamic shadows" turns them back on live). The PC's opening cinematic: ~1,320 -> 555 draws a frame (with
    //     motion blur off too: 473, and ~16% less SPU work); the walker costs ~62 us a draw here (v00.14: ~70 ms a
    //     frame for ~1,130 draws).
    //   PS3_RENDER_SCALE=100: 1280x720, the PS3's own resolution, instead of the title's 2x (2560x1440): a quarter of
    //     the pixels for the GPU and of the render targets' memory; the swap chain scales it to the screen (RCAS
    //     sharpening).
    // PS3_NO_SHADOWS=0 / PS3_RENDER_SCALE=200 in env.txt: as before.
    set_default("PS3_NO_SHADOWS", "1");
    // v00.46: 2x (2560x1440) on the PS5: the GPU is ~4% busy; corridor 33.7 fps at 1x, 34.4 at 2x (the user found the
    // picture lacking detail). PS3_RENDER_SCALE=100 in env.txt: 1280x720.
    // The PS4 (v00.22) stays at 1x: its GPU is a third of the PS5's, and 2x takes four times the render targets'
    // memory out of the ~4.5 GiB the guest, the heap and the texture cache share. PS3_RENDER_SCALE=200 in env.txt: 2x.
#if defined(__PROSPERO__)
    set_default("PS3_RENDER_SCALE", "200");
#else
    set_default("PS3_RENDER_SCALE", "100");
#endif

    // SPU exits (v00.16): a lifted trampoline exit tail-calls its target when the drain loop would do nothing else with
    // it (SPU_LIFT_DIRECT: the lift rewritten by tools/spu_lift_rewrite.py, with its call ends and MFC channel fast
    // paths). The drain loop was 11% of the SPU workers' time in v00.14. SPU_DIRECT=0 in env.txt: every exit through
    // the loop as before.
    set_default("SPU_DIRECT", "1");

    // Scheduling. The PS4 gives threads of one priority no turns (a busy thread keeps its core until it
    // blocks) and never boosts a starved one, unlike Windows, which the title's defaults were tuned on.
    //   SPURS_KERNEL_SPIN: the title's "auto" spins the SPURS kernel on a core of its own from 8 cores up and
    //     not below (the core is one the SPU workers need: 4 cores 23.8 -> 35.2 fps); the runtime's PS4 build
    //     took the PS4 for a big CPU and spun it on one of its 7.
    //   New threads start at the default 700 rather than their creator's priority; the runtime's
    //   SetThreadPriority levels now map to PS4 priorities around it (ps3kit win32_compat.c, PS3_PS4_PRIO=0: off).
    //   The PS5 too (v00.05): v00.03/v00.04 left the title's "auto" there, which spun the kernel on one of its 13.
    set_default("SPURS_KERNEL_SPIN", "0");
#if defined(__PROSPERO__)
    // The PS5: new threads keep the priority the system gives the title's main thread (logged by the kit's timing
    // line); v00.03/v00.04 set it to the PS4's 700.
#else
    ps4_kit_set_new_thread_priority(700);
#endif
    //   The SPU work's pool stays at the runtime's layout: 4 threads (its rule for 5-7 cores) at the priority
    //     their placement gives (700; worker 0 640). v00.13 ran 6 at 730, below the game's threads, so that those
    //     would take a core back when they needed one and the workers fill the rest: it hung at the opening
    //     cinematic. Several game threads busy-wait for SPU results instead of sleeping (the PPU main thread,
    //     brbDriver and two SPU taskset tasks each held a core, ~1 s of CPU a second), so at 700 they kept every
    //     core, three workers got no CPU at all (the guard's 100 ms raises were too little) and the work they waited
    //     for never finished. ZP_THREADS / ZP_PRIO in env.txt still set them (a test).
    //   v00.16: two more threads, parked (ZP_ACTIVE=4: the four run as before), any thread on any lane (ZP_MUX), the
    //     extra two below the game's threads (ZP_PRIO_FROM=4, ZP_PRIO=-1: 730): v00.14 used ~4.9 of the 7 cores with
    //     the four full and ~2 lanes of work queued. The lab's "pool 6" lets them in live (they take only cores no
    //     thread at 700 wants; the four keep the work going whatever they get), "pool 4" parks them again. ZP_ACTIVE=6
    //     in env.txt: from the start.
    //   v00.19: five run, the fifth at the game's level (ZP_ACTIVE=5, ZP_PRIO=0; the lab's "pool 5 0"). On the Pro
    //     (v00.18, Boost Mode) four ran 4.4 fps with SPU work queued for a worker ~9 s of every 30 s of the six
    //     lanes, five 5.0 fps with ~4.8 s; six froze within a minute: SPU threads on every core and 33 threads
    //     ready behind them, the starvation guard blocked in scePthreadSetprio. That is what v00.19's SPU sleeps
    //     (SPU_YIELD_SLEEP) and the guard's rtprio_thread (ps4-kit) are for; "pool 6 0" tries six again.
    set_default("ZP_THREADS", "6");
    set_default("ZP_MUX", "1");
#if defined(__PROSPERO__)
    set_default("ZP_ACTIVE", "6");   // the PS5: all six lanes (cores enough for the PPU threads beside them)
#else
    set_default("ZP_ACTIVE", "5");
#endif
    set_default("ZP_PRIO_FROM", "4");
    set_default("ZP_PRIO", "0");
    //   v00.21: the SPU threads round robin (threads of one priority take ~4 ms turns; as the PS4 RPCS3 port runs its
    //     SPU threads since its v02.74) and a sleep every 16th turn instead of every 8th: a "50 us" sleep lasts
    //     640-780 us on the PS4 (v00.20's status lines), and in v00.20's lab A/B (one heavy scene, 26 s a side) FIFO
    //     with every 8th 2.79/2.80 fps, round robin 2.83, round robin with every 16th 2.91. SPU_SCHED=fifo and
    //     SPU_YIELD_SLEEP=8: as v00.20; the lab's "sched" and "spusleep" change them live.
    set_default("SPU_SCHED", "rr");
    set_default("SPU_YIELD_SLEEP", "16");
#if defined(__PROSPERO__)
    // The PS5 (v00.18): no cooperative yields. The SPU workers have cores of their own (the kit's placement) and
    // round robin already shares a core between threads of one priority; the remote bench at the user's save
    // (1970 draws a frame, v00.16): 14.1 fps with SPU_YIELD_US=2000, 14.5 with 0 (v00.17: 14.6 -> 14.9).
    set_default("SPU_YIELD_US", "0");
    // 16-bit triangle index lists decoded in one AVX2 pass (W2_IDX; W2_IDX_VERIFY=1 at the save: 168,000 draws per
    // 5 s checked, 0 mismatches; the walker 17.2 -> 16.9 us a draw). AVX2 only (the CPU is asked: off on the PS4).
    set_default("W2_IDX", "1");
    // The walker's vertex and index ring copies with streaming stores and an SFENCE (v00.34, rsx_live_draw.c
    // ld_copy_nt; the same bytes as memcpy): bench at the user's save, uncapped, 31.9 (min 30.4) -> 32.5 (min 31.1)
    // fps, the picture right. LD_VCOPY_NT=0: memcpy. AVX2 only (the CPU is asked: memcpy on the PS4).
    set_default("LD_VCOPY_NT", "1");
    // v00.40: the placement sweep (ps5_kit.c, PS5_PIN_SWEEP) hung the boot on the console (no RSX packet ever; the
    // rules alone run fine: corridor 27.0 fps). Off until that is understood; PS5_PIN_SWEEP=1 in env.txt tries it.
    set_default("PS5_PIN_SWEEP", "0");
    // Mesa's disk cache as one file per entry: its single-file database (PS5_Vulkan's Mesa's default) made each
    // pipeline read on the console ~6 ms of blocking I/O; an area entry warmed 112 pipelines in 745 ms (316-354 ms
    // frames). Multi-file: 112 in 22 ms, worst frame 147 ms, none >= 250 (v00.41 console A/B). The first boot after the
    // switch refills the cache. (The PS4's Mesa 26.0.8 is multi-file by default.)
    set_default("MESA_DISK_CACHE_DATABASE", "0");
    set_default("MESA_DISK_CACHE_MULTI_FILE", "1");
#endif
    // From here both consoles (PS4 v00.22: the PS5's switches that do not depend on its CPU or its own libraries).
    // The walker (v00.26): NOP, vertex-constant and program packets stored whole, not word by word (W2_FIFO), and
    // plain FIFO words straight to the dispatcher (W2_LEAN); both exact by construction (rsx_dispatch.c), and
    // W2_FIFO_VERIFY=1 at the user's save: ~1 million checks per 5 s, 0 mismatches. Bench there: the walker 18.6 ->
    // 17.2 us a draw, 18.6 -> 19.1 fps.
    set_default("W2_FIFO", "1");
    set_default("W2_LEAN", "1");
    // Occlusion (v00.31): the governor still pauses deferring for 2 s after a burst of late answers, but no longer
    // switches the game's occlusion answers off for the rest of the run after three such trips: every run tripped it
    // three times while the level loaded (the GPU busy), and gameplay then drew everything (~1990 draws a frame against
    // ~1560). At the user's save: 24.1 -> 29.0 fps, ~60.5% of the tested objects hidden, 0.3% answered "visible" by
    // the watchdog (a late answer only ever draws more). OCCL_GOV_TRIPS=3 brings the old switch-off back.
    set_default("OCCL_GOV_TRIPS", "0");
    // GPU lighting (v00.34; edge_gpu_light.c): EDGE's per-vertex lighting runs as a compute pass on the GPU instead of
    // on the SPU workers. Live A/B in the user's area (1,593 draws a frame, two rounds): SPU 68 -> 64%, the walker
    // 16.51 -> 16.43 us a draw, the GPU 23% either way; the colors match the SPU's to one F16 unit.
    // GOWA_EDGE_GPU=0 in env.txt (or the lab's "egpu 0") turns it off.
    set_default("GOWA_EDGE_GPU", "2");
    // EDGE's binormal loop (0xA880) in the GPU lighting pass (v00.36, edge-gpu phase 1; edge_gowa/gpu_bin.h): live A/B
    // in the user's corridor, 697,647 loops skipped and every job lit with the tangent, 0 fallbacks, the picture
    // right; ~0.45% of all CPU. GOWA_EDGE_GPU_BIN=0 (or the lab's "egpu bin 0") keeps it on the SPU.
    set_default("GOWA_EDGE_GPU_BIN", "1");
    // The audio jobs' natives (v00.34; edge_gowa/ibl_31107645db58.h, ibl_3a88c1cb87a9.h, sa_00005268.h): three of
    // the twenty indirect-branch loops ran 0.90-0.95x the lift on the PC, so they start off; the lab's "edge enable
    // SA/1A100 SM/14080 SM/14280" turns them on live for an A/B; a GOWA_EDGE_OFF line in env.txt replaces this list.
    // v00.37 (edge-gpu phase 2): pl74EF90/R (edge_gowa/pl74e_rapido.h, bit for bit otavix's 0x74EF90 loop, 1.35x on the
    // PC) starts off too until a live A/B: the lab's "edge enable pl74EF90/R".
    set_default("GOWA_EDGE_OFF", "SA/1A100,SM/14080,SM/14280");   // pl74EF90/R on since v00.37 (console A/B: SPU 66 -> 64%, the picture right)
    // vkd3d's occlusion queries inside the render pass (v00.34; ~/ps5-build/vkd3d-2.1 command.c): every
    // BeginQuery/EndQuery used to end the Vulkan render pass. Live A/B at the user's save (1,450 draws a frame):
    // render passes ~1,000 -> ~68 a frame, the walker 18.75 -> 17.5 us a draw, the GPU 25 -> 5% busy, counts back in
    // under 1 ms (no watchdog answers), 64% of tested objects hidden as before. VKD3D_GOWA_INPASS_QUERIES=0 in env.txt
    // or the lab's "vkq 0" (live) brings back the old way. The PS4 build links a copy of ps4-kit's vkd3d with the
    // same patch (v00.22; scripts: GOWA_PS4_VKD3D); on the kit's own vkd3d the variable does nothing.
    set_default("VKD3D_GOWA_INPASS_QUERIES", "1");
    // Texture checks skip a texture nothing wrote since its last hash (v00.35, LD_TEX_WATCH: write-protected guest
    // pages + the fault handler; the file reads into guest memory are bracketed). Verify mode (=2, every skip hashed
    // anyway) 60 s in the user's new area: verify bad 0, faults 0; on: the walker 15.1-15.3 -> 13.6-14.0 us a draw.
    // LD_TEX_WATCH=0: hash at the 8-frame cadence as before; =2: the verify mode. The PS4 has the same guest window
    // and fault handler (ps4_vm.c, sceKernelMprotect): on there too from v00.22.
    set_default("LD_TEX_WATCH", "1");
    // Pipeline warming on the builders (LD_VKPIPE_WARM, rsx_live_draw.c + vkd3d's vkd3d_gowa_warm_graphics_pipeline;
    // v00.41's boot hang fixed since): the Vulkan pipeline is made on the PSO builder, not at its first draw on the
    // walker. The [hitch+]/[vk-pipe] counters stay. On the PS4 with the patched vkd3d copy (v00.22); without it the
    // function is missing and nothing is warmed. LD_VKPIPE_WARM=0 in env.txt: off.
    set_default("LD_VKPIPE_WARM", "1");

    // New pipelines: the renderer's "floor zero" (its default) holds a frame until every pipeline its draws need is
    // built. v00.07/v00.08 turned it off (LD_FLOOR_ZERO=0: a draw whose pipeline was building was left out) and the
    // screen stayed black for minutes while the game drew ~950 draws a frame: what it left out included the passes
    // that put the picture on the presented surface. LD_FLOOR_ZERO=0 in env.txt: off again (for a test).

    // The kit's hot-spot profiler (profile.log every 10 s: the functions each thread spends its time in) signals
    // every thread ~50 times a second; that cut the game's sleeps short and slowed it (v00.07/v00.08 had it on).
    // Off unless asked: the lab's "profile on" (scripts/gowa-lab.py), or GOWA_PROFILER=1 in env.txt.
    const char* prof = getenv("GOWA_PROFILER");
    if (prof && prof[0] == '1') ps4_hot_profiler_set_enabled(1);

    // Texture checks: the renderer hashes a bound texture to see whether the game changed it. On Windows its write
    // watch says which pages were written and the hash runs only for those; the PS4 has no write watch, so every
    // bound texture was hashed every frame: ~25 a frame, a third of the walker's time in v00.11 (~25 ms a frame at
    // 4.5 fps). A texture unchanged for 60 frames is now checked every 8th frame (a change shows within 8 frames);
    // one that changed lately, every frame as before. LD_TEX_HASH_EVERY=1 in env.txt: every frame again.
    set_default("LD_TEX_HASH_EVERY", "8");

    // Pictures for the lab ("shot"): the renderer's frame dump (LD_FRAME_DUMP) into /data/GOWA/shots, only when
    // asked (no periodic dumps: LD_FRAME_DUMP_FROM past any frame).
    make_dir(dpath("shots"));
    set_default("LD_FRAME_DUMP", dpath("shots"));
    set_default("LD_FRAME_DUMP_FROM", "2000000000");
}

// Memory, for the status line: the largest free block of direct memory, the free flexible memory.
extern "C" int32_t sceKernelAvailableFlexibleMemorySize(size_t* size);
extern "C" int32_t sceKernelAvailableDirectMemorySize(off_t start, off_t end, size_t align, off_t* start_out,
                                                      size_t* size_out);
extern "C" size_t sceKernelGetDirectMemorySize(void);
extern "C" uint64_t ps4_vm_committed_bytes(void);  // ps3kit runtime/platform/ps4_vm.c: the guest's backed memory
extern "C" uint32_t ps4_vm_fault_retries(void);    // ...and its first-touch races run again (v00.11)
// ps3kit runtime/spu/spu_interp.c: the SPU code run by the interpreter since the last call (none lifted for it)
extern "C" void spu_interp_report(char* out, size_t size, int top);
extern "C" long long spu_coop_yields(void);   // ps3kit runtime/spu/spu_channels.c: SPU threads' turns given away
extern "C" long long spu_coop_sleeps(void);   // ...of them with a 50 us sleep (v00.19)
extern "C" long long spu_coop_sleep_us(void); // how long those sleeps really took, in all (v00.20)
extern "C" unsigned spu_coop_sleep_every(void);
extern "C" void spu_coop_set_sleep_every(unsigned n);
extern "C" int spu_coop_sched(void);          // the SPU threads' policy: 1 round robin, 0 FIFO, -1 as made
extern "C" void spu_coop_set_sched(int rr);

// Sleeps the whole `ms` on the monotonic clock: the kit's profiler and thread dumps signal every thread, and a
// signal ends sleep()/nanosleep() early (v00.07's status line came every few hundred ms instead of every 10 s,
// and the watchdog's seconds ran ahead of the clock).
void spin_report(char* out, size_t size);  // the PPU spin waits (below)

void sleep_ms(long ms) {
    timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += (ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) {
        until.tv_sec++;
        until.tv_nsec -= 1000000000L;
    }
    for (;;) {
        timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long long left = (long long)(until.tv_sec - now.tv_sec) * 1000000000LL + (until.tv_nsec - now.tv_nsec);
        if (left <= 0) return;
        timespec part = {(time_t)(left / 1000000000LL), (long)(left % 1000000000LL)};
        nanosleep(&part, nullptr);
    }
}

// Every GOWA_STATUS_SECONDS (10; 0: never) a line with memory (direct, flexible, the heap, the guest's), the
// host stacks, the shaders' sources and the frames shown; the heap's empty overflow heaps go back meanwhile.
void* status_thread(void*) {
    ps4_kit_name_thread("gowa status");
    // above the game's threads (they're 640..767): a busy frame doesn't hold the line back. Its printf may
    // still wait for the stdio lock; the starvation guard raises a starved holder of it.
    ps4_kit_set_thread_priority(300);
    const char* e = getenv("GOWA_STATUS_SECONDS");
    const int every = e && *e ? atoi(e) : 10;
    if (every <= 0) return nullptr;
    for (;;) {
        sleep_ms(every * 1000L);
        ps4_heap_trim();
        size_t flexible = 0, direct = 0;
        off_t at = 0;
        sceKernelAvailableFlexibleMemorySize(&flexible);
        sceKernelAvailableDirectMemorySize(0, (off_t)sceKernelGetDirectMemorySize(), 16384, &at, &direct);
        char heap[160];
        ps4rt_heap_report(heap, sizeof heap);
        ps4_kit_lazy_stack_stats_t s;
        ps4_kit_lazy_stack_stats(&s);
        char line[640];
        int n = snprintf(line, sizeof line,
                         "[ps4] status: memory: direct largest free %zu MiB, flexible free %zu MiB, guest %llu MiB "
                         "(%u first-touch races run again), "
                         "%s; stacks %u (%u live, %u starts waited for one; %u growth faults, %llu MiB)",
                         direct >> 20, flexible >> 20, (unsigned long long)(ps4_vm_committed_bytes() >> 20),
                         ps4_vm_fault_retries(), heap,
                         s.stacks, s.in_use, s.waits, s.faults, (unsigned long long)(s.backed_bytes >> 20));
#if defined(PS3RECOMP_VKD3D)
        ps4_d3dcompile_stats_t c;
        ps4_d3dcompile_stats(&c);
        ps4_d3d12_present_stats_t p;
        ps4_d3d12_present_stats(&p);
        if (n > 0 && n < (int)sizeof line)
            n += snprintf(line + n, sizeof line - (size_t)n,
                          "; shaders: pack %llu, cache %llu, helper %llu (%llu refused, %u connected), vkd3d %llu "
                          "(%llu failed); frames %llu shown, %llu dropped",
                          c.pack, c.cache, c.helper, c.helper_failed, c.helpers, c.vkd3d, c.vkd3d_failed,
                          p.presents, p.dropped);
#endif
        printf("%s\n", line);
#if defined(__PROSPERO__)
        {   // the whole process's CPU time (the renderer's [perf] cpu may count only its own thread here)
            char cpu[200], logline[200];
            ps5_kit_cpu_report(cpu, sizeof cpu);
            ps5_kit_log_report(logline, sizeof logline);
            printf("[ps4] status: %s; %s\n", cpu, logline);
        }
#endif
        // which threads had the cores (the starvation guard's looks, every 100 ms) and which it raised
        char cores[560];
        ps4_guard_report(cores, sizeof cores, 10);
        if (cores[0]) printf("[ps4] status: %s\n", cores);
        char interp[400];
        spu_interp_report(interp, sizeof interp, 6);
        printf("[ps4] status: %s\n", interp);
        {   // the SPU threads' turns given away (SPU_YIELD_US) since the last status line
            static long long last_yields, last_sleeps, last_sleep_us;
            const long long y = spu_coop_yields(), s = spu_coop_sleeps(), su = spu_coop_sleep_us();
            const int sched = spu_coop_sched();
            printf("[ps4] status: SPU threads gave their core away %lld times (SPU_YIELD_US), %lld of them with a "
                   "50 us sleep (SPU_YIELD_SLEEP %u; %lld us each on average, %lld ms in all); policy %s\n",
                   y - last_yields, s - last_sleeps, spu_coop_sleep_every(),
                   s > last_sleeps ? (su - last_sleep_us) / (s - last_sleeps) : 0LL, (su - last_sleep_us) / 1000,
                   sched == 1 ? "round robin" : "FIFO");
            last_yields = y;
            last_sleeps = s;
            last_sleep_us = su;
        }
        char spin[900];
        spin_report(spin, sizeof spin);
        printf("[ps4] status: %s\n", spin);
    }
    return nullptr;
}

// The PPU's busy waits for SPU work (tools/spinwait_patch.py puts a call at each wait's retry label): a few quick
// re-checks, then sched_yield (a ready thread of the same priority on this core runs: an SPU worker), then 50 us
// sleeps (the core is free whatever the priority). A wait is one run of calls with no gap over 2 ms. The PS3's PPU
// had a core of its own for these spins; here they took one from the SPU work they waited for (v00.08: ~35% of
// the main thread's running time). GOWA_SPIN_YIELD=0: the plain spin.
// v00.40: sites 3-5 are the PPU main thread's own waits for SPU work in the PS5 corridor (see spinwait_patch.py):
// on the frame's critical path, and since ps5_kit.c's placement the main thread has core 0 to itself, so letting go
// of the core helps nothing and a sleep would only make the frame later. GOWA_SPIN_MAIN: 1 (default) a pause per
// turn, counted; 2 the sites 0-2 policy (yield, then 50 us sleeps); 0 the plain loop, not counted. Every site's
// time in its waits (the gaps between a wait's turns, sleeps included) is summed for the status line.
std::atomic<unsigned long long> g_spin_calls[8], g_spin_yields[8], g_spin_sleeps[8], g_spin_waits[8], g_spin_wait_us[8];
int s_spin_on = -1, s_spin_main = -1;
thread_local unsigned long long t_spin_last_us[8], t_spin_n[8];

unsigned long long mono_us() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)ts.tv_nsec / 1000u;
}

}  // namespace

extern "C" void ppu_spin_backoff(int site) {
    if (__builtin_expect(s_spin_on < 0, 0)) {
        const char* e = getenv("GOWA_SPIN_YIELD");
        s_spin_on = !(e && e[0] == '0');
        const char* m = getenv("GOWA_SPIN_MAIN");
        s_spin_main = m && *m ? atoi(m) : 1;
    }
    const int k = site & 7;
    const int policy = k >= 3 ? s_spin_main : s_spin_on;   // 0 plain, 1 (sites 0-2: back off; 3-5: pause), 2 back off
    if (!policy) return;
    g_spin_calls[k].fetch_add(1, std::memory_order_relaxed);
    const unsigned long long now = mono_us();
    if (now - t_spin_last_us[k] > 2000) {  // a new wait
        t_spin_n[k] = 0;
        g_spin_waits[k].fetch_add(1, std::memory_order_relaxed);
    } else {
        g_spin_wait_us[k].fetch_add(now - t_spin_last_us[k], std::memory_order_relaxed);
    }
    t_spin_last_us[k] = now;
    const unsigned long long n = ++t_spin_n[k];
    if (n <= 64 || (k >= 3 && policy == 1)) {  // a job about to finish: re-check at once
        _mm_pause();
        return;
    }
    if (n <= 64 + 32) {
        g_spin_yields[k].fetch_add(1, std::memory_order_relaxed);
        sched_yield();
        return;
    }
    g_spin_sleeps[k].fetch_add(1, std::memory_order_relaxed);
    const timespec ts = {0, 50000};
    nanosleep(&ts, nullptr);
    const unsigned long long after = mono_us();  // the sleep is part of the same wait
    g_spin_wait_us[k].fetch_add(after - now, std::memory_order_relaxed);
    t_spin_last_us[k] = after;
}

namespace {

// "PPU spin waits: site 0 N calls in W waits, T ms (Y yields, S sleeps), ..." since the last call (the status line)
void spin_report(char* out, size_t size) {
    static unsigned long long last[8][5];
    static const char* const what[8] = {"", "", "", " frame top", " job node", " job graph", "", ""};
    int n = snprintf(out, size, "PPU spin waits (GOWA_SPIN_YIELD sites 0-2, GOWA_SPIN_MAIN 3-5):");
    for (int k = 0; k < 6 && n > 0 && (size_t)n < size; k++) {
        const unsigned long long c = g_spin_calls[k].load(), y = g_spin_yields[k].load(), sl = g_spin_sleeps[k].load(),
                                 w = g_spin_waits[k].load(), us = g_spin_wait_us[k].load();
        n += snprintf(out + n, size - (size_t)n, "%s site %d%s %llu calls in %llu waits, %.1f ms (%llu yields, %llu sleeps)",
                      k ? "," : "", k, what[k], c - last[k][0], w - last[k][3], (us - last[k][4]) / 1000.0,
                      y - last[k][1], sl - last[k][2]);
        last[k][0] = c;
        last[k][1] = y;
        last[k][2] = sl;
        last[k][3] = w;
        last[k][4] = us;
    }
}

// --- The lab ---------------------------------------------------------------------------------------------------
// A TCP port (GOWA_LAB_PORT, 9334; 0: off) for the PC's scripts/gowa-lab.py, one client at a time. A command is a
// line; the answer is text lines and ends with a line "."; a file comes as "file <name> <size>" and the bytes.
//   stats           frames shown and the game's flips over the next second, then the latest status, fps, perf,
//                   pacing, flush and hitch lines from the log
//   log [n]         the log's last n lines (80)
//   threads         the kernel's view of every thread (two looks 500 ms apart: running, ready, asleep in what)
//   profile on|off  the kit's hot-spot profiler (profile.log every 10 s); "profile" alone: its latest window
//   shot            the next frame: the surface the game presented and what the screen shows (two .ppm files)
//   pool [n [prio]] the SPU pool, live: n threads run (the others park), the extra threads' priority (-1: below the
//                   game's threads, 0: as theirs, 99: as placed); "pool" alone: as it is
//   sched rr|fifo   the SPU threads' scheduling policy, live (v00.20; each thread takes it at its next turn): round
//                   robin (threads of one priority take ~4 ms turns, as the PS4 RPCS3 port runs its SPU threads) or
//                   the PS4's FIFO; "sched" alone: as it is
//   spusleep [n]    every n-th turn of an SPU thread a 50 us sleep instead of a yield (SPU_YIELD_SLEEP, 0: never)
//   cpumode [n]     (PS5) the kernel's CPU mode for the game (sceKernelGetCpumode/GetCpumodeGame) and the
//                   processors the process may use; with n, sceKernelSetCpumodeGame(n) first (a test)
//   pin [mask name] (PS5) the threads whose names start with `name` on the logical processors in `mask` (hex), now
//                   and for the ones named later (PS5_PIN in env.txt: "name=mask;name=mask"); "pin" alone: the rules
//                   and every thread's processors
//   ppn [on|off|+X,..|-X,..]  the native PPU functions (ppunative, GOWA_PPN), live: all on, all off, only the
//                   listed ones (+), all but the listed ones (-); "ppn" alone: how many are on
//   edge [...]      the native EDGE loops in the lifted EDGE job (host/spu/edge_hook.h): their counts; "edge on",
//                   "edge off", "edge check [n]" (compare each native with the lifted loop, every n-th call),
//                   "edge disable|enable <names>", "edge reset"
// The lab's thread touches neither the game's state nor its locks; a shot is the renderer's own frame dump.

void lab_send(int fd, const void* data, size_t n) {
    const char* p = static_cast<const char*>(data);
    while (n) {
        const ssize_t w = send(fd, p, n, 0);
        if (w <= 0) return;
        p += w;
        n -= (size_t)w;
    }
}
void lab_say(int fd, const char* text) { lab_send(fd, text, strlen(text)); }

// The last `want` lines of a file whose lines pass `keep` (null: all), oldest first
void lab_tail(int fd, const char* path, int want, bool (*keep)(const char*)) {
    const int f = open(path, O_RDONLY);
    if (f < 0) {
        lab_say(fd, "(no log)\n");
        return;
    }
    struct stat st;
    fstat(f, &st);
    const size_t span = 512 * 1024;
    const off_t from = st.st_size > (off_t)span ? st.st_size - (off_t)span : 0;
    char* buf = static_cast<char*>(malloc(span + 1));
    if (!buf) {
        close(f);
        return;
    }
    const ssize_t got = pread(f, buf, span, from);
    close(f);
    if (got <= 0) {
        free(buf);
        return;
    }
    buf[got] = 0;
    // walk back from the end, collecting line starts that pass
    const char* starts[400];
    int count = 0;
    char* end = buf + got;
    for (char* p = end; p > buf && count < want && count < 400;) {
        char* q = p - 1;
        while (q > buf && q[-1] != '\n') q--;
        if (q >= p) break;
        const char saved = *(p - 1);
        if (saved == '\n') *(p - 1) = 0;
        if (!keep || keep(q)) starts[count++] = q;
        if (saved == '\n') *(p - 1) = '\n';
        p = q;
    }
    for (int i = count - 1; i >= 0; i--) {
        const char* q = starts[i];
        const char* nl = strchr(q, '\n');
        lab_send(fd, q, nl ? (size_t)(nl - q) + 1 : strlen(q));
    }
    free(buf);
}

bool keep_perf(const char* line) {
    static const char* const tags[] = {"[ps4] status:", "[fps]", "[perf]", "[pace2]", "[flush]", "[hitch]", "[guard]",
                                       "[occl] window", "[walk]", "[spurs]", "[floor-zero] 5s", "[pso-hold]", nullptr};
    for (int i = 0; tags[i]; i++)
        if (!strncmp(line, tags[i], strlen(tags[i]))) return true;
    return false;
}

extern "C" uint32_t cellGcm_flip_request_count(void);  // ps3kit libs/video/cellGcmSys.c: the game's flips
extern "C" int rsx_live_draw_request_shot(void);         // ps3kit libs/video/rsx_live_draw.c
extern "C" int zp_set_active(int n, int prio);           // ps3kit libs/spurs/zp_pool.inc: the SPU pool, live
extern "C" void zp_pool_report(char* out, size_t size);

void lab_pool(int fd, const char* arg) {
    int n = 0, prio = -100;
    if (sscanf(arg, "%d %d", &n, &prio) >= 1) {
        zp_set_active(n, prio);
        printf("[lab] pool: %d threads run%s\n", n, prio != -100 ? ", extra threads' priority changed" : "");
        fflush(stdout);
    }
    char line[256];
    zp_pool_report(line, sizeof line);
    lab_say(fd, line);
}

void lab_sched(int fd, const char* arg) {
    if (!strncmp(arg, "rr", 2) || !strncmp(arg, "fifo", 4)) {
        spu_coop_set_sched(arg[0] == 'r');
        printf("[lab] sched: SPU threads to %s at their next turn\n", arg[0] == 'r' ? "round robin" : "FIFO");
        fflush(stdout);
    }
    const int s = spu_coop_sched();
    lab_say(fd, s == 1 ? "SPU threads: round robin\n" : s == 0 ? "SPU threads: FIFO\n" : "SPU threads: as made (FIFO)\n");
}

void lab_spusleep(int fd, const char* arg) {
    unsigned n = 0;
    if (sscanf(arg, "%u", &n) == 1) {
        spu_coop_set_sleep_every(n);
        printf("[lab] spusleep: every %u-th turn a sleep (0: never)\n", n);
        fflush(stdout);
    }
    char line[96];
    snprintf(line, sizeof line, "SPU threads: every %u-th turn a 50 us sleep (0: never)\n", spu_coop_sleep_every());
    lab_say(fd, line);
}

#if defined(__PROSPERO__)
void lab_pin(int fd, const char* arg) {
    static char out[24 * 1024];
    unsigned long long mask = 0;
    int used = 0;
    const char* name = nullptr;
    if (sscanf(arg, "%llx %n", &mask, &used) == 1 && arg[used]) name = arg + used;
    ps5_kit_pin(name, mask, out, sizeof out);
    if (name) {
        printf("[lab] pin: %s -> 0x%llx\n", name, mask);
        fflush(stdout);
    }
    lab_say(fd, out);
}
#endif

void lab_stats(int fd) {
    char line[320];
#if defined(PS3RECOMP_VKD3D)
    ps4_d3d12_present_stats_t a, b;
    ps4_d3d12_present_stats(&a);
    const uint32_t f0 = cellGcm_flip_request_count();
    const unsigned long long t0 = mono_us();
    sleep_ms(1000);
    ps4_d3d12_present_stats(&b);
    const uint32_t f1 = cellGcm_flip_request_count();
    const double secs = (double)(mono_us() - t0) / 1e6;
    snprintf(line, sizeof line, "now: %.1f frames shown/s, %.1f game flips/s (over %.2f s); %llu shown, %llu dropped in all\n",
             (double)(b.presents - a.presents) / secs, (double)(f1 - f0) / secs, secs, b.presents, b.dropped);
    lab_say(fd, line);
#endif
    char spin[900];
    spin_report(spin, sizeof spin);
    lab_say(fd, spin);
    lab_say(fd, "\n");
    lab_tail(fd, dpath("logs/gowa.log"), 40, keep_perf);
}

void lab_profile(int fd, const char* arg) {
    if (!strncmp(arg, "on", 2)) {
        ps4_hot_profiler_set_enabled(1);
        lab_say(fd, "profiler on (profile.log every 10 s)\n");
    } else if (!strncmp(arg, "off", 3)) {
        ps4_hot_profiler_set_enabled(0);
        lab_say(fd, "profiler off\n");
    } else {
        lab_tail(fd, dpath("profile.log"), 160, nullptr);
    }
}

// A file finished by another thread: its size the same for 300 ms (up to `wait_ms`)
long long settled_size(const char* path, int wait_ms) {
    long long last = -1;
    int same = 0;
    for (int t = 0; t < wait_ms; t += 100) {
        struct stat st;
        const long long size = stat(path, &st) == 0 ? (long long)st.st_size : -1;
        if (size > 0 && size == last) {
            if (++same >= 3) return size;
        } else {
            same = 0;
        }
        last = size;
        sleep_ms(100);
    }
    return -1;
}

void lab_send_file(int fd, const char* path, const char* name) {
    const long long size = settled_size(path, 15000);
    if (size <= 0) {
        char line[200];
        snprintf(line, sizeof line, "(no %s)\n", name);
        lab_say(fd, line);
        return;
    }
    const int f = open(path, O_RDONLY);
    if (f < 0) return;
    char head[200];
    snprintf(head, sizeof head, "file %s %lld\n", name, size);
    lab_say(fd, head);
    static char buf[256 * 1024];
    long long left = size;
    while (left > 0) {
        const ssize_t r = read(f, buf, left < (long long)sizeof buf ? (size_t)left : sizeof buf);
        if (r <= 0) break;
        lab_send(fd, buf, (size_t)r);
        left -= r;
    }
    close(f);
    unlink(path);  // the console keeps none: the PC has it
}

void lab_shot(int fd) {
    const int n = rsx_live_draw_request_shot();
    if (n < 0) {
        lab_say(fd, "(no frame dumps: LD_FRAME_DUMP is not set)\n");
        return;
    }
    char game[160], window[160], gname[64], wname[64];
    snprintf(window, sizeof window, "%s/shots/frame_%06d_window.ppm", data_dir(), n);
    snprintf(game, sizeof game, "%s/shots/frame_%06d.ppm", data_dir(), n);
    snprintf(wname, sizeof wname, "screen_%d.ppm", n);
    snprintf(gname, sizeof gname, "game_%d.ppm", n);
    lab_send_file(fd, window, wname);
    lab_send_file(fd, game, gname);
}

void* lab_thread(void* arg) {
    ps4_kit_name_thread("gowa lab");
    const int port = (int)(intptr_t)arg;
    const int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) return nullptr;
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (sockaddr*)&addr, sizeof addr) != 0 || listen(ls, 1) != 0) {
        printf("[lab] port %d: %s\n", port, strerror(errno));
        close(ls);
        return nullptr;
    }
    printf("[lab] listening on port %d (scripts/gowa-lab.py <console> stats|log|threads|profile|shot)\n", port);
    for (;;) {
        const int fd = accept(ls, nullptr, nullptr);
        if (fd < 0) {
            sleep_ms(100);
            continue;
        }
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        char cmd[256];
        size_t len = 0;
        for (;;) {
            const ssize_t r = recv(fd, cmd + len, 1, 0);
            if (r <= 0) break;
            if (cmd[len] == '\n' || len + 1 >= sizeof cmd) {
                cmd[len] = 0;
                if (len && cmd[len - 1] == '\r') cmd[len - 1] = 0;
                if (!strncmp(cmd, "stats", 5)) lab_stats(fd);
                else if (!strncmp(cmd, "log", 3)) lab_tail(fd, dpath("logs/gowa.log"), cmd[3] ? atoi(cmd + 4) : 80, nullptr);
                else if (!strncmp(cmd, "threads", 7)) ps4_kstate_report(fd, "lab", 500);
                else if (!strncmp(cmd, "profile", 7)) lab_profile(fd, cmd[7] ? cmd + 8 : "");
                else if (!strncmp(cmd, "shot", 4)) lab_shot(fd);
                else if (!strncmp(cmd, "pool", 4)) lab_pool(fd, cmd[4] ? cmd + 5 : "");
                else if (!strncmp(cmd, "sched", 5)) lab_sched(fd, cmd[5] ? cmd + 6 : "");
                else if (!strncmp(cmd, "spusleep", 8)) lab_spusleep(fd, cmd[8] ? cmd + 9 : "");
#if defined(__PROSPERO__)
                else if (!strncmp(cmd, "pin", 3)) lab_pin(fd, cmd[3] ? cmd + 4 : "");
#endif
                else if (!strncmp(cmd, "vkq", 3) && !vkd3d_gowa_get_inpass_stats)
                    lab_say(fd, "vkq: this build's vkd3d has no in-pass occlusion queries\n");
                else if (!strncmp(cmd, "vkq", 3)) {   // vkq [0|1]: vkd3d's in-pass occlusion queries, its counts
                    static uint64_t last[10];
                    static char out[768];
                    const char* a = cmd[3] ? cmd + 4 : "";
                    if (*a == '0' || *a == '1') {
                        vkd3d_gowa_set_inpass_queries(*a == '1');
                        printf("[lab] vkq %c\n", *a);
                        fflush(stdout);
                    }
                    uint64_t c[10] = {0}, d[10];
                    const unsigned n = vkd3d_gowa_get_inpass_stats(c, 10);
                    for (int i = 0; i < 10; i++) { d[i] = c[i] - last[i]; last[i] = c[i]; }
                    snprintf(out, sizeof out,
                             "vkq: in-pass queries %s (%u totals kept); since the last vkq: in-pass begins %llu, "
                             "old-path begins %llu (reused in the list %llu), cuts %llu, splits %llu, empty %llu, "
                             "prologue resets %llu in %llu prologues, render passes for draws %llu, split results "
                             "resolved %llu\n",
                             vkd3d_gowa_get_inpass_queries() ? "ON" : "off", n, (unsigned long long)d[0],
                             (unsigned long long)d[1], (unsigned long long)d[2], (unsigned long long)d[3],
                             (unsigned long long)d[4], (unsigned long long)d[5], (unsigned long long)d[6],
                             (unsigned long long)d[7], (unsigned long long)d[8], (unsigned long long)d[9]);
                    lab_say(fd, out);
                }
#if defined(__PROSPERO__)
                else if (!strncmp(cmd, "cpumode", 7)) {
                    static char out[1024];
                    ps5_kit_cpumode(cmd[7] ? cmd + 8 : "", out, sizeof out);
                    printf("[lab] cpumode %s: %s", cmd[7] ? cmd + 8 : "", out);
                    fflush(stdout);
                    lab_say(fd, out);
                }
#endif
                else if (!strncmp(cmd, "ppn", 3)) {   // ppn [on|off|+X,..|-X,..]: GOWA_PPN live (ppunative)
                    static char out[1536];
                    if (ppn_configure) {
                        ppn_configure(cmd[3] ? cmd + 4 : "", out, sizeof out);
                        if (cmd[3]) { printf("[lab] %s", out); fflush(stdout); }
                    } else snprintf(out, sizeof out, "ppn: this build has no native PPU functions\n");
                    lab_say(fd, out);
                }
                else if (!strncmp(cmd, "egpu", 4)) {   // egpu [0|1|2|reset|diag [n]|bin 0|1]: GOWA_EDGE_GPU (and _BIN) live, counts
                    static char out[4096];
                    edge_gpu_light_lab(cmd[4] ? cmd + 5 : "", out, sizeof out);
                    lab_say(fd, out);
                }
                else if (!strncmp(cmd, "occl", 4)) {   // occl [gov 0|1 | pct n | hold ms | trips n | timeout ms]
                    static char out[1024];
                    ld_oc_lab(cmd[4] ? cmd + 5 : "", out, sizeof out);
                    lab_say(fd, out);
                }
                else if (!strncmp(cmd, "edge", 4)) {
                    static char out[16384];
                    edge_native_lab(cmd[4] ? cmd + 5 : "", out, sizeof out);
                    lab_say(fd, out);
                }
#if defined(GOWA_PS5_PGO_GEN)
                else if (!strncmp(cmd, "pgo", 3)) {   // pgo [dump | reset | auto <s>]: the profile's counters
                    static char out[1024];
                    gowa_pgo_lab(cmd[3] ? cmd + 4 : "", out, sizeof out);
                    printf("[lab] %s", out);
                    fflush(stdout);
                    lab_say(fd, out);
                }
#endif
                else if (!strncmp(cmd, "quit", 4)) break;
                else lab_say(fd, "commands: stats, log [n], threads, profile [on|off], shot, pool [n [prio]], "
                                 "sched [rr|fifo], spusleep [n], edge [on|off|check [n]|reset], egpu [0|1|2|reset|diag [n]|bin 0|1], "
                                 "occl [gov 0|1|pct n|hold ms|trips n|timeout ms], vkq [0|1], ppn [on|off|+X|-X], quit\n");
                lab_say(fd, ".\n");
                len = 0;
                continue;
            }
            len++;
        }
        close(fd);
    }
    return nullptr;
}

// A game that shows no frame for GOWA_HANG_SECONDS (10; 0: never) after its first one: into
// /data/GOWA/hang.log the kernel's view of every thread twice a second apart (running, ready with no core,
// asleep in what; ps4-kit ps4_kstate.c), then every thread's stack (signals), and a second report a
// minute later if it still stands. This thread runs at priority 256, above every other, and touches
// neither the heap nor stdio's lock: v00.05 froze with every thread silent and its watchdog (at the
// default 700, and formatting with snprintf, which then took the stdio lock) never wrote a word.
void write_fd(int fd, const char* text) {
    size_t n = strlen(text);
    while (n) {
        const ssize_t w = write(fd, text, n);
        if (w <= 0) return;
        text += w;
        n -= (size_t)w;
    }
}

void* watchdog_thread(void*) {
#if defined(PS3RECOMP_VKD3D)
    ps4_kit_name_thread("gowa watchdog");
    ps4_kit_set_thread_priority(256);
    const char* e = getenv("GOWA_HANG_SECONDS");
    const int limit = e && *e ? atoi(e) : 10;
    if (limit <= 0) return nullptr;
    unsigned long long last = 0;
    int still = 0, dumps = 0;
    for (;;) {
        sleep_ms(1000);
        ps4_d3d12_present_stats_t p;
        ps4_d3d12_present_stats(&p);
        const unsigned long long seen = p.presents + p.dropped;
        if (seen != last) {
            last = seen;
            still = 0;
            dumps = 0;
            continue;
        }
        if (!seen) continue;  // no frame yet: the boot
        still++;
        if ((dumps == 0 && still >= limit) || (dumps == 1 && still >= limit + 60)) {
            // memory from the kernel only (the heap's own report takes its lock, which may be the one stuck)
            size_t flexible = 0, direct = 0;
            off_t at = 0;
            sceKernelAvailableFlexibleMemorySize(&flexible);
            sceKernelAvailableDirectMemorySize(0, (off_t)sceKernelGetDirectMemorySize(), 16384, &at, &direct);
            char reason[240];
            snprintf(reason, sizeof reason,
                     "no frame for %d s (after frame %llu); direct largest free %zu MiB, flexible free %zu MiB, "
                     "guest %llu MiB",
                     still, seen, direct >> 20, flexible >> 20,
                     (unsigned long long)(ps4_vm_committed_bytes() >> 20));
            char line[320];
            snprintf(line, sizeof line, "[ps4] watchdog: %s: the threads into hang.log\n", reason);
            write_fd(1, line);
            // the kernel's view, then every thread's code address (the busy ones answer: what they run), then the
            // guard's figures last: v00.16 froze with the guard itself stuck, and the watchdog waited for its table
            // lock before it wrote any stack (the dump ended after the kernel view)
            int fd = open(dpath("hang.log"), O_WRONLY | O_CREAT | O_APPEND, 0666);
            if (fd >= 0) {
                ps4_kstate_report(fd, reason, 1000);
                close(fd);
            }
            ps4_dump_thread_stacks(dpath("hang.log"), reason);
            fd = open(dpath("hang.log"), O_WRONLY | O_CREAT | O_APPEND, 0666);
            if (fd >= 0) {
                char cores[560];
                ps4_guard_report(cores, sizeof cores, 16);
                if (cores[0]) {
                    write_fd(fd, "== the starvation guard since the last status line: ");
                    write_fd(fd, cores);
                    write_fd(fd, "\n");
                }
                close(fd);
            }
            write_fd(1, "[ps4] watchdog: hang.log written\n");
            dumps++;
        }
    }
#endif
    return nullptr;
}

}  // namespace

// The heap (before any constructor runs: fields only). The guest's own memory is not in it: ps4_vm.c
// maps that from direct memory as the game touches it.
extern "C" void ps4_kit_configure_heap(ps4_kit_heap_options* o) {
    o->log_tag = "gowa";
    o->source_order = PS4_KIT_HEAP_DIRECT_FIRST;
    o->direct_max = 1024u << 20;
}

// v00.21: the game's threads stay off the core the system shares with the app. v00.19 froze 15 minutes in
// (hang.log, frame 5672): 35 threads ready with no core for 70 s, 33 of them queued on the kernel's core 1, where
// none of the app's threads ran. Threads raised to priority 500 got that core and ran; at 700 they did not, so
// something of the system's between the two holds it under load. A thread the kernel queues there stays queued
// until an idle core takes it, and the guard's raise to 500 keeps it in that same queue. Over every hang dump the
// app's threads ran on the kernel's cores 1-7, and ready threads were queued on core 1 88 times against at most 8
// on any other. The affinity mask (0x7f: seven bits) numbers the cores its own way, so a probe finds the bit: this
// thread on each bit alone, then the kernel view's core for it. GOWA_SHARED_CORE: the kernel's number of the core to
// keep off (default 1; -1: none); GOWA_CORES: a mask instead (hex). Threads made before this keep the full mask.
extern "C" int scePthreadSetaffinity(void* thread, uint64_t mask);
extern "C" int scePthreadGetaffinity(void* thread, uint64_t* mask);
extern "C" void* scePthreadSelf(void);
extern "C" int scePthreadGetprio(void* thread, int* prio);
extern "C" int scePthreadSetprio(void* thread, int prio);

int kernel_core_of(const char* name) {
    static ps4_kstate_thread_t th[192];
    const int n = ps4_kstate_read(th, 192);
    for (int i = 0; i < n; i++)
        if (!strcmp(th[i].name, name)) return th[i].oncpu == 0xff ? -1 : th[i].oncpu;
    return -1;
}

void keep_off_shared_core() {
    void* self = scePthreadSelf();
    uint64_t was = 0;
    scePthreadGetaffinity(self, &was);
    was &= 0x7F;
    if (!was) was = 0x7F;
    uint64_t keep = was;
    char map[128];
    int len = 0;
    map[0] = 0;
    const char* cores = getenv("GOWA_CORES");
    const char* sc = getenv("GOWA_SHARED_CORE");
    const int shared = sc && *sc ? atoi(sc) : 1;
    static const char kProbe[] = "gowa coreprobe";
    if (cores && *cores) {
        keep = strtoull(cores, nullptr, 16) & 0x7F;
        snprintf(map, sizeof map, "GOWA_CORES");
    } else if (shared >= 0 && ps4_kstate_init(kProbe) == 0) {
        ps4_kit_name_thread(kProbe);
        int prio = 0;
        const int got_prio = scePthreadGetprio(self, &prio) == 0;
        scePthreadSetprio(self, 500);   // above what holds the shared core under load: no wait to get there
        for (int b = 0; b < 7; b++) {
            if (!(was & (1ull << b)) || scePthreadSetaffinity(self, 1ull << b) != 0) continue;
            sched_yield();   // onto that core
            const int k = kernel_core_of(kProbe);
            if (len < (int)sizeof map - 12) len += snprintf(map + len, sizeof map - len, "%s%d->%d", len ? " " : "", b, k);
            if (k == shared) keep &= ~(1ull << b);
        }
        if (got_prio) scePthreadSetprio(self, prio);
    } else {
        snprintf(map, sizeof map, "no probe");
    }
    if (__builtin_popcountll(keep) < 5) keep = was;   // a failed probe or a bad mask: as it was
    scePthreadSetaffinity(self, keep);
    ps4_kit_set_new_thread_cores(keep);
    printf("[ps4] cores: the app's threads on mask 0x%llx (was 0x%llx; mask bit -> kernel core: %s; kept off the "
           "kernel's core %d, the one the system shares: GOWA_SHARED_CORE, GOWA_CORES)\n",
           (unsigned long long)keep, (unsigned long long)was, map, shared);
    fflush(stdout);
}

extern "C" const char* ps4_app_startup(void) {
    set_default("PS3_HDD0_ROOT", dpath("hdd0"));
    set_default("PS3_HDD1_ROOT", dpath("hdd1"));
#if defined(__PROSPERO__)
    {
        uint64_t mask = 0;
        scePthreadGetaffinity(scePthreadSelf(), &mask);
        printf("[ps4] cores: the title's threads on mask 0x%llx (%d cores; the PS5 build has no shared-core probe)\n",
               (unsigned long long)mask, __builtin_popcountll(mask));
        fflush(stdout);
    }
#else
    keep_off_shared_core();
#endif

    static char data_elf[256];
    snprintf(data_elf, sizeof data_elf, "%s/game/PS3_GAME/USRDIR/EBOOT.ELF", data_dir());
    const char* const kElfs[] = {
        "/app0/game/PS3_GAME/USRDIR/EBOOT.ELF",
        data_elf,
    };
    pthread_t status, watchdog;
    if (pthread_create(&status, nullptr, status_thread, nullptr) == 0) pthread_detach(status);
    if (pthread_create(&watchdog, nullptr, watchdog_thread, nullptr) == 0) pthread_detach(watchdog);

#if defined(GOWA_PS5_PGO_GEN)
    gowa_pgo_start(data_dir());   // <data>/pgo/gowa-<boot time>.profraw every GOWA_PGO_AUTO s, the lab's "pgo dump"
#endif
    // The lab (scripts/gowa-lab.py on the PC): stats, the log, the threads, the profiler, pictures. GOWA_LAB_PORT=0: off.
    {
        const char* lp = getenv("GOWA_LAB_PORT");
        const int port = lp && *lp ? atoi(lp) : 9334;
        pthread_t lab;
        if (port > 0 && pthread_create(&lab, nullptr, lab_thread, (void*)(intptr_t)port) == 0) pthread_detach(lab);
    }

    // The starvation guard (ps4-kit ps4_kstate.c): every 100 ms it reads the kernel's view of the threads,
    // and a thread that stood ready with no core and no CPU time for 200 ms runs at priority 500 until the
    // next look - what Windows' time slices and starvation boost gave the game's busy waits, which the PS4
    // has neither of: v00.04 and v00.05 froze with a thread starved behind spinning ones. GOWA_GUARD=0: off;
    // GOWA_GUARD_MS, GOWA_GUARD_STARVE_MS, GOWA_GUARD_PRIO. Its lines ("[guard] ...") go into the log.
    {
        const char* g = getenv("GOWA_GUARD");
        if (!(g && g[0] == '0')) {
            const char* ms = getenv("GOWA_GUARD_MS");
            const char* starve = getenv("GOWA_GUARD_STARVE_MS");
            const char* prio = getenv("GOWA_GUARD_PRIO");
            ps4_kit_start_starvation_guard(ms && *ms ? atoi(ms) : 100, starve && *starve ? atoi(starve) : 200,
                                           prio && *prio ? atoi(prio) : 500, 1);
        } else {
            printf("[ps4] starvation guard off (GOWA_GUARD=0)\n");
        }
    }

    for (const char* elf : kElfs) {
        if (exists(elf)) {
            printf("[ps4] booting %s\n", elf);
            return elf;
        }
    }
    printf("[ps4] the game is in neither /app0/game nor %s/game (PS3_GAME/USRDIR/EBOOT.ELF)\n", data_dir());
    return nullptr;
}

