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
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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
    // default) smooths the finished frame instead. PS3_PATCHES in env.txt picks other patches (the list
    // replaces this one: "Disable MLAA|Unlock FPS" for both).
    set_default("PS3_PATCHES", "Disable MLAA");

    // Scheduling. The PS4 gives threads of one priority no turns (a busy thread keeps its core until it
    // blocks) and never boosts a starved one, unlike Windows, which the title's defaults were tuned on.
    //   SPURS_KERNEL_SPIN: the title's "auto" spins the SPURS kernel on a core of its own from 8 cores up and
    //     not below (the core is one the SPU workers need: 4 cores 23.8 -> 35.2 fps); the runtime's PS4 build
    //     took the PS4 for a big CPU and spun it on one of its 7.
    //   New threads start at the default 700 rather than their creator's priority; the runtime's
    //   SetThreadPriority levels now map to PS4 priorities around it (ps3kit win32_compat.c, PS3_PS4_PRIO=0: off).
    set_default("SPURS_KERNEL_SPIN", "0");
    ps4_kit_set_new_thread_priority(700);

    // New pipelines. The renderer's "floor zero" holds a frame until every pipeline its draws need is built, so no
    // frame is shown with a draw missing. A pipeline is built on the PS4 by RADV on a Jaguar core that the SPU
    // workers share: v00.06's menu held frames 1-6 s at a time (frame 1131: 6.4 s for 23 pipelines). Off here: a
    // draw whose pipeline is still building is left out of the frame, and after LD_PSO_MAX_SKIP_MS (250) the frame
    // waits for it, up to LD_PSO_FORCE_MS (100) a frame - a few frames with a missing draw the first time a
    // console sees it (the GPU driver's cache keeps them for the next run), never a stall of seconds.
    // LD_FLOOR_ZERO=1 in env.txt: the hold again.
    set_default("LD_FLOOR_ZERO", "0");

    // The kit's hot-spot profiler: every 10 s profile.log names the functions the threads spend their time in
    // (lifted PPU and SPU functions by guest address, the runtime's own): the list of code worth making native.
    // On by default for now (~50 samples a second a thread); GOWA_PROFILER=0 in env.txt: off.
    const char* prof = getenv("GOWA_PROFILER");
    if (!(prof && prof[0] == '0')) ps4_hot_profiler_set_enabled(1);
}

// Memory, for the status line: the largest free block of direct memory, the free flexible memory.
extern "C" int32_t sceKernelAvailableFlexibleMemorySize(size_t* size);
extern "C" int32_t sceKernelAvailableDirectMemorySize(off_t start, off_t end, size_t align, off_t* start_out,
                                                      size_t* size_out);
extern "C" size_t sceKernelGetDirectMemorySize(void);
extern "C" uint64_t ps4_vm_committed_bytes(void);  // ps3kit runtime/platform/ps4_vm.c: the guest's backed memory
// ps3kit runtime/spu/spu_interp.c: the SPU code run by the interpreter since the last call (none lifted for it)
extern "C" void spu_interp_report(char* out, size_t size, int top);

// Sleeps the whole `ms` on the monotonic clock: the kit's profiler and thread dumps signal every thread, and a
// signal ends sleep()/nanosleep() early (v00.07's status line came every few hundred ms instead of every 10 s,
// and the watchdog's seconds ran ahead of the clock).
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
                         "[ps4] status: memory: direct largest free %zu MiB, flexible free %zu MiB, guest %llu MiB, "
                         "%s; stacks %u (%u live, %u starts waited for one; %u growth faults, %llu MiB)",
                         direct >> 20, flexible >> 20, (unsigned long long)(ps4_vm_committed_bytes() >> 20), heap,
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
            const int fd = open("/data/GOWA/hang.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
            if (fd >= 0) {
                ps4_kstate_report(fd, reason, 1000);
                char cores[560];
                ps4_guard_report(cores, sizeof cores, 16);
                if (cores[0]) {
                    write_fd(fd, "== the starvation guard since the last status line: ");
                    write_fd(fd, cores);
                    write_fd(fd, "\n");
                }
                close(fd);
            }
            ps4_dump_thread_stacks("/data/GOWA/hang.log", reason);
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

