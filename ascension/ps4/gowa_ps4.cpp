// God of War: Ascension on the PS4: the app's shell around ps3recomp's boot harness.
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

#include <atomic>

#include "ps4_kit.h"
#include "ps4_kit_diag.h"
#if defined(PS3RECOMP_VKD3D)
#include "ps4_d3d12.h"
#endif

// The kit's crash log, boot trace and hang reports go to the app's own folder.
PS4_DIAG_DATA_DIR("/data/GOWA");

namespace {

constexpr const char* kData = "/data/GOWA";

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
}

// The log: stdout and stderr both into one file, line-buffered so a kill loses at most a line. Not
// freopen: musl's moves the new file onto the stream's descriptor with dup3, which the PS4's kernel
// lacks; v00.01's freopen created gowa.log and failed, and the whole log went nowhere. open + dup2, as
// Blur and Skylanders do.
void open_log() {
    char path[256], prev[256];
    snprintf(path, sizeof path, "%s/logs/gowa.log", kData);
    snprintf(prev, sizeof prev, "%s/logs/gowa.prev.log", kData);
    if (exists(path)) {
        unlink(prev);
        rename(path, prev);
    }
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        ps4_boot_tracef("gowa: %s cannot be created (errno %d)", path, errno);
        return;
    }
    const int out = dup2(fd, 1), err = dup2(fd, 2);
    if (fd > 2) close(fd);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IOLBF, 0);
    ps4_boot_tracef("gowa: log %s (stdout %d, stderr %d)", path, out, err);
    const time_t now = time(nullptr);
    printf("[ps4] God of War: Ascension (PS4) log, %s", ctime(&now));
    printf("[ps4] CPU %u MHz\n", ps4_kit_cpu_mhz());
    pro_check();
}

// Before main and the runtime's own static constructors (their prints land in the log too), after the
// kit's (101).
__attribute__((constructor(200))) void gowa_early() {
    make_dir(kData);
    make_dir("/data/GOWA/logs");
    make_dir("/data/GOWA/hdd0");
    make_dir("/data/GOWA/hdd1");
    open_log();
    load_env_file("/data/GOWA/env.txt");
    // Relative paths (the trophy cache's gamedata/..., the renderer's caches) under the app's folder: the
    // working directory was the read-only package's, and v00.02's trophy cache writes failed there.
    if (chdir(kData) != 0) printf("[ps4] chdir %s: %s\n", kData, strerror(errno));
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
    set_default("LD_TEX_CACHE_MB", "512");

#if defined(PS3RECOMP_VKD3D)
    // Shaders. The renderer writes HLSL and compiles it with D3DCompile; vkd3d's HLSL compiler refused
    // its first compute shader (v00.03: GetDimensions on a RWTexture2D) and takes seconds a shader on the
    // Jaguar. The kit's D3DCompile takes Microsoft's compiler's bytecode instead: the package's pack, this
    // console's cache, or a helper on the PC (ps4-kit scripts/d3dcompile-helper.py serve <console>) that
    // the app waits for (10 s) at the first shader neither has. The GPU driver's own compiles of them
    // (DXBC -> SPIR-V -> GCN) go into Mesa's disk cache: once a console, not once a run.
    make_dir("/data/GOWA/mesacache");
    set_default("MESA_SHADER_CACHE_DIR", "/data/GOWA/mesacache");
    ps4_d3dcompile_setup("/data/GOWA/d3dcompile", "/app0/shaders/d3dcompile.pack", 9333);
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
    // PS3_PATCHES in env.txt picks other patches (the list replaces this one, '|' between names).
    set_default("PS3_PATCHES", "Disable SPU MLAA - God of War: Ascension (01)|Disable Motion Blur");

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
    set_default("PS3_RENDER_SCALE", "100");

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
    set_default("SPURS_KERNEL_SPIN", "0");
    ps4_kit_set_new_thread_priority(700);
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
    set_default("ZP_ACTIVE", "5");
    set_default("ZP_PRIO_FROM", "4");
    set_default("ZP_PRIO", "0");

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
    make_dir("/data/GOWA/shots");
    set_default("LD_FRAME_DUMP", "/data/GOWA/shots");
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
        // which threads had the cores (the starvation guard's looks, every 100 ms) and which it raised
        char cores[560];
        ps4_guard_report(cores, sizeof cores, 10);
        if (cores[0]) printf("[ps4] status: %s\n", cores);
        char interp[400];
        spu_interp_report(interp, sizeof interp, 6);
        printf("[ps4] status: %s\n", interp);
        {   // the SPU threads' turns given away (SPU_YIELD_US) since the last status line
            static long long last_yields, last_sleeps;
            const long long y = spu_coop_yields(), s = spu_coop_sleeps();
            printf("[ps4] status: SPU threads gave their core away %lld times (SPU_YIELD_US), %lld of them with a "
                   "50 us sleep (SPU_YIELD_SLEEP)\n", y - last_yields, s - last_sleeps);
            last_yields = y;
            last_sleeps = s;
        }
        char spin[320];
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
std::atomic<unsigned long long> g_spin_calls[4], g_spin_yields[4], g_spin_sleeps[4];
int s_spin_on = -1;
thread_local unsigned long long t_spin_last_us[4], t_spin_n[4];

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
    }
    if (!s_spin_on) return;
    const int k = site & 3;
    g_spin_calls[k].fetch_add(1, std::memory_order_relaxed);
    const unsigned long long now = mono_us();
    if (now - t_spin_last_us[k] > 2000) t_spin_n[k] = 0;  // a new wait
    t_spin_last_us[k] = now;
    const unsigned long long n = ++t_spin_n[k];
    if (n <= 64) {  // a job about to finish: re-check at once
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
    t_spin_last_us[k] = mono_us();  // the sleep is part of the same wait
}

namespace {

// "PPU spin waits: site 0 N calls (Y yields, S sleeps), ..." since the last call (the status line)
void spin_report(char* out, size_t size) {
    static unsigned long long last[4][3];
    int n = snprintf(out, size, "PPU spin waits (GOWA_SPIN_YIELD):");
    for (int k = 0; k < 2 && n > 0 && (size_t)n < size; k++) {
        const unsigned long long c = g_spin_calls[k].load(), y = g_spin_yields[k].load(), sl = g_spin_sleeps[k].load();
        n += snprintf(out + n, size - (size_t)n, " site %d %llu calls (%llu yields, %llu sleeps)%s", k, c - last[k][0],
                      y - last[k][1], sl - last[k][2], k ? "" : ",");
        last[k][0] = c;
        last[k][1] = y;
        last[k][2] = sl;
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
    char spin[320];
    spin_report(spin, sizeof spin);
    lab_say(fd, spin);
    lab_say(fd, "\n");
    lab_tail(fd, "/data/GOWA/logs/gowa.log", 40, keep_perf);
}

void lab_profile(int fd, const char* arg) {
    if (!strncmp(arg, "on", 2)) {
        ps4_hot_profiler_set_enabled(1);
        lab_say(fd, "profiler on (profile.log every 10 s)\n");
    } else if (!strncmp(arg, "off", 3)) {
        ps4_hot_profiler_set_enabled(0);
        lab_say(fd, "profiler off\n");
    } else {
        lab_tail(fd, "/data/GOWA/profile.log", 160, nullptr);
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
    snprintf(window, sizeof window, "/data/GOWA/shots/frame_%06d_window.ppm", n);
    snprintf(game, sizeof game, "/data/GOWA/shots/frame_%06d.ppm", n);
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
                else if (!strncmp(cmd, "log", 3)) lab_tail(fd, "/data/GOWA/logs/gowa.log", cmd[3] ? atoi(cmd + 4) : 80, nullptr);
                else if (!strncmp(cmd, "threads", 7)) ps4_kstate_report(fd, "lab", 500);
                else if (!strncmp(cmd, "profile", 7)) lab_profile(fd, cmd[7] ? cmd + 8 : "");
                else if (!strncmp(cmd, "shot", 4)) lab_shot(fd);
                else if (!strncmp(cmd, "pool", 4)) lab_pool(fd, cmd[4] ? cmd + 5 : "");
                else if (!strncmp(cmd, "quit", 4)) break;
                else lab_say(fd, "commands: stats, log [n], threads, profile [on|off], shot, pool [n [prio]], quit\n");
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
            int fd = open("/data/GOWA/hang.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
            if (fd >= 0) {
                ps4_kstate_report(fd, reason, 1000);
                close(fd);
            }
            ps4_dump_thread_stacks("/data/GOWA/hang.log", reason);
            fd = open("/data/GOWA/hang.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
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

extern "C" const char* ps4_app_startup(void) {
    set_default("PS3_HDD0_ROOT", "/data/GOWA/hdd0");
    set_default("PS3_HDD1_ROOT", "/data/GOWA/hdd1");

    static const char* const kElfs[] = {
        "/app0/game/PS3_GAME/USRDIR/EBOOT.ELF",
        "/data/GOWA/game/PS3_GAME/USRDIR/EBOOT.ELF",
    };
    pthread_t status, watchdog;
    if (pthread_create(&status, nullptr, status_thread, nullptr) == 0) pthread_detach(status);
    if (pthread_create(&watchdog, nullptr, watchdog_thread, nullptr) == 0) pthread_detach(watchdog);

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
    printf("[ps4] the game is in neither /app0/game nor /data/GOWA/game (PS3_GAME/USRDIR/EBOOT.ELF)\n");
    return nullptr;
}

