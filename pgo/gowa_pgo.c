/*
 * The PS5 title's profile runtime for an instrumented build (ASCENSION_PGO=GEN, clang -fprofile-generate).
 *
 * The SDK has no compiler-rt profile library for x86_64-sie-ps5, so the title carries compiler-rt's own core
 * (compiler-rt/: LLVM 21.1.8's lib/profile, the counter walk, the raw writer and the value-profile nodes;
 * InstrProfData.inc from LLVM 22, raw format version 10 in both) and this file in place of its platform and file
 * layers: the section bounds lld gives the __llvm_prf_* sections, and a writer to /data/GOWA/pgo.
 *
 * The counters are only ever added to while the game runs; a dump copies them as they are (the other threads go
 * on counting, a count or two off in a 100 MB profile). A run is never ended by the title itself (the PS button
 * kills it), so:
 *   - every GOWA_PGO_AUTO seconds (env.txt; 120 by default, 0 off) a thread writes the whole profile;
 *   - the lab's "pgo dump" writes it now, "pgo reset" zeroes the counters (the boot and the menus out of the
 *     profile: reset once in the level), "pgo" says where things are;
 *   - at exit (atexit) once more.
 * Each write goes to <file>.tmp, then rename() over <file>: the file is always one whole snapshot of this boot's
 * counts. One file a boot (gowa-<boot time>.profraw), so the sessions of several boots add up when they are
 * merged (ps4/scripts/pgo-merge-ps4.sh); never merge two snapshots of one boot (each holds the one before it).
 *
 * compiler-rt: Apache License v2.0 with LLVM Exceptions (SPDX headers in its files).
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "InstrProfiling.h"
#include "InstrProfilingInternal.h"

/* ---- the platform layer (compiler-rt's InstrProfilingPlatformLinux.c without the build ids) ---------------- */
#define PROF_SECT_DECL(type, name)                                                                     \
    extern type __start_##name __attribute__((visibility("hidden"), weak));                          \
    extern type __stop_##name __attribute__((visibility("hidden"), weak));
PROF_SECT_DECL(__llvm_profile_data, __llvm_prf_data)
PROF_SECT_DECL(char, __llvm_prf_cnts)
PROF_SECT_DECL(char, __llvm_prf_names)
PROF_SECT_DECL(char, __llvm_prf_bits)
PROF_SECT_DECL(char, __llvm_prf_vns)
PROF_SECT_DECL(VTableProfData, __llvm_prf_vtab)
PROF_SECT_DECL(ValueProfNode, __llvm_prf_vnds)
PROF_SECT_DECL(__llvm_gcov_init_func_struct, __llvm_covinit)

COMPILER_RT_VISIBILITY const __llvm_profile_data* __llvm_profile_begin_data(void) { return &__start___llvm_prf_data; }
COMPILER_RT_VISIBILITY const __llvm_profile_data* __llvm_profile_end_data(void) { return &__stop___llvm_prf_data; }
COMPILER_RT_VISIBILITY const char* __llvm_profile_begin_names(void) { return &__start___llvm_prf_names; }
COMPILER_RT_VISIBILITY const char* __llvm_profile_end_names(void) { return &__stop___llvm_prf_names; }
COMPILER_RT_VISIBILITY const char* __llvm_profile_begin_vtabnames(void) { return &__start___llvm_prf_vns; }
COMPILER_RT_VISIBILITY const char* __llvm_profile_end_vtabnames(void) { return &__stop___llvm_prf_vns; }
COMPILER_RT_VISIBILITY const VTableProfData* __llvm_profile_begin_vtables(void) { return &__start___llvm_prf_vtab; }
COMPILER_RT_VISIBILITY const VTableProfData* __llvm_profile_end_vtables(void) { return &__stop___llvm_prf_vtab; }
COMPILER_RT_VISIBILITY char* __llvm_profile_begin_counters(void) { return &__start___llvm_prf_cnts; }
COMPILER_RT_VISIBILITY char* __llvm_profile_end_counters(void) { return &__stop___llvm_prf_cnts; }
COMPILER_RT_VISIBILITY char* __llvm_profile_begin_bitmap(void) { return &__start___llvm_prf_bits; }
COMPILER_RT_VISIBILITY char* __llvm_profile_end_bitmap(void) { return &__stop___llvm_prf_bits; }
COMPILER_RT_VISIBILITY ValueProfNode* __llvm_profile_begin_vnodes(void) { return &__start___llvm_prf_vnds; }
COMPILER_RT_VISIBILITY ValueProfNode* __llvm_profile_end_vnodes(void) { return &__stop___llvm_prf_vnds; }
COMPILER_RT_VISIBILITY ValueProfNode* CurrentVNode = &__start___llvm_prf_vnds;
COMPILER_RT_VISIBILITY ValueProfNode* EndVNode = &__stop___llvm_prf_vnds;
COMPILER_RT_VISIBILITY const __llvm_gcov_init_func_struct* __llvm_profile_begin_covinit(void) { return &__start___llvm_covinit; }
COMPILER_RT_VISIBILITY const __llvm_gcov_init_func_struct* __llvm_profile_end_covinit(void) { return &__stop___llvm_covinit; }
COMPILER_RT_VISIBILITY int __llvm_write_binary_ids(ProfDataWriter* Writer) { (void)Writer; return 0; }

/* Every instrumented object refers to it (the hook that pulls a runtime in); its value is never read. */
COMPILER_RT_VISIBILITY int INSTR_PROF_PROFILE_RUNTIME_VAR;

/* ---- the writer ------------------------------------------------------------------------------------------- */
#ifndef PGO_DIR
#define PGO_DIR "/data/GOWA/pgo"   /* -DPGO_DIR=...: the PC test (tests/pgo-host-test.sh) */
#endif
typedef struct {
    int fd;
    size_t used, total;
    int failed;
    char buf[1 << 20];
} pgo_out;

static int pgo_flush(pgo_out* o) {
    size_t at = 0;
    while (at < o->used) {
        const ssize_t w = write(o->fd, o->buf + at, o->used - at);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            o->failed = 1;
            return 1;
        }
        at += (size_t)w;
    }
    o->total += o->used;
    o->used = 0;
    return 0;
}

static int pgo_put(pgo_out* o, const void* data, size_t n) {
    const char* p = (const char*)data;
    while (n) {
        if (o->used == sizeof o->buf && pgo_flush(o)) return 1;
        size_t k = sizeof o->buf - o->used;
        if (k > n) k = n;
        if (p) memcpy(o->buf + o->used, p, k), p += k;
        else memset(o->buf + o->used, 0, k);
        o->used += k;
        n -= k;
    }
    return 0;
}

static uint32_t pgo_writer(ProfDataWriter* This, ProfDataIOVec* v, uint32_t n) {
    pgo_out* o = (pgo_out*)This->WriterCtx;
    for (uint32_t i = 0; i < n; i++) {
        /* Data null without UseZeroPadding is a seek over a gap the file writer leaves as zeroes: the same */
        if (pgo_put(o, v[i].Data, v[i].ElmSize * v[i].NumElm)) return 1;
    }
    return 0;
}

static pthread_mutex_t pgo_lock = PTHREAD_MUTEX_INITIALIZER;
static char pgo_dir[200] = PGO_DIR;  /* <the game's data folder>/pgo (gowa_pgo_start) */
static char pgo_file[256];          /* this boot's profile */
static unsigned pgo_dumps, pgo_resets, pgo_auto_s = 120;
static size_t pgo_last_bytes;
static double pgo_last_ms;
static time_t pgo_boot, pgo_last_reset;
static pgo_out pgo_o;               /* 1 MiB: static, the dump may run on a small stack */

static double pgo_now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void pgo_name(void) {
    if (pgo_file[0]) return;
    pgo_boot = time(NULL);
    struct tm tm;
    localtime_r(&pgo_boot, &tm);
    snprintf(pgo_file, sizeof pgo_file, "%s/gowa-%04d%02d%02d-%02d%02d%02d.profraw", pgo_dir, tm.tm_year + 1900,
             tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

/* Writes the profile to path (path.tmp, then renamed); 0 when it is there. */
static int pgo_write_locked(const char* path, char* msg, size_t size) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    mkdir(pgo_dir, 0777);   /* in the game's data folder, which is there */
    const double t0 = pgo_now_ms();
    pgo_o.fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (pgo_o.fd < 0) {
        snprintf(msg, size, "pgo: cannot open %s: %s\n", tmp, strerror(errno));
        return 1;
    }
    pgo_o.used = pgo_o.total = 0;
    pgo_o.failed = 0;
    ProfDataWriter w = {pgo_writer, &pgo_o};
    int r = lprofWriteData(&w, lprofGetVPDataReader(), 0);
    if (!r && !pgo_o.failed) r = pgo_flush(&pgo_o);
    if (close(pgo_o.fd) != 0) r = 1;
    if (r || pgo_o.failed) {
        snprintf(msg, size, "pgo: writing %s failed (%s)\n", tmp, strerror(errno));
        unlink(tmp);
        return 1;
    }
    if (rename(tmp, path) != 0) {
        snprintf(msg, size, "pgo: rename %s: %s\n", tmp, strerror(errno));
        return 1;
    }
    pgo_last_ms = pgo_now_ms() - t0;
    pgo_last_bytes = pgo_o.total;
    pgo_dumps++;
    snprintf(msg, size, "pgo: wrote %s (%.1f MB in %.0f ms)\n", path, pgo_last_bytes / 1048576.0, pgo_last_ms);
    return 0;
}

int gowa_pgo_dump(char* msg, size_t size) {
    pthread_mutex_lock(&pgo_lock);
    pgo_name();
    const int r = pgo_write_locked(pgo_file, msg, size);
    pthread_mutex_unlock(&pgo_lock);
    return r;
}

/* compiler-rt's own entry point (ps3kit's boot_main.cpp calls it under PS3_PGO_GEN; anything else may too) */
COMPILER_RT_VISIBILITY int __llvm_profile_write_file(void) {
    char msg[512];
    const int r = gowa_pgo_dump(msg, sizeof msg);
    fputs(msg, stdout);
    return r ? -1 : 0;
}

static void* pgo_auto_thread(void* arg) {
    (void)arg;
    for (;;) {
        for (unsigned s = 0; s < pgo_auto_s || !pgo_auto_s; s++) sleep(1);   /* re-read: the lab may change it */
        char msg[512];
        gowa_pgo_dump(msg, sizeof msg);
        printf("[pgo] auto %s", msg);
        fflush(stdout);
    }
    return NULL;
}

static void pgo_at_exit(void) {
    char msg[512];
    gowa_pgo_dump(msg, sizeof msg);
}

static size_t pgo_counter_bytes(void) {
    return (size_t)(__llvm_profile_end_counters() - __llvm_profile_begin_counters());
}

/* At boot (gowa_ps4.cpp's main, after env.txt), with the game's data folder (/data/GOWA): the file's name, the
 * auto thread, the exit hook. */
void gowa_pgo_start(const char* data_dir) {
    if (data_dir && *data_dir) snprintf(pgo_dir, sizeof pgo_dir, "%s/pgo", data_dir);
    const char* a = getenv("GOWA_PGO_AUTO");
    if (a && *a) pgo_auto_s = (unsigned)atoi(a);
    pthread_mutex_lock(&pgo_lock);
    pgo_name();
    pthread_mutex_unlock(&pgo_lock);
    atexit(pgo_at_exit);
    pthread_t t;
    if (pthread_create(&t, NULL, pgo_auto_thread, NULL) == 0) pthread_detach(t);
    const size_t nd = (size_t)(__llvm_profile_end_data() - __llvm_profile_begin_data());
    printf("[pgo] instrumented build: %zu functions, %.1f MB of counters, %.1f MB of names; profile %s every %u s "
           "(GOWA_PGO_AUTO), the lab's \"pgo dump|reset\"\n",
           nd, pgo_counter_bytes() / 1048576.0,
           (__llvm_profile_end_names() - __llvm_profile_begin_names()) / 1048576.0, pgo_file, pgo_auto_s);
    fflush(stdout);
}

/* The lab's "pgo [dump | reset | auto <s>]" */
void gowa_pgo_lab(const char* arg, char* out, size_t size) {
    while (*arg == ' ') arg++;
    if (!strncmp(arg, "dump", 4)) {
        gowa_pgo_dump(out, size);
        return;
    }
    if (!strncmp(arg, "reset", 5)) {
        pthread_mutex_lock(&pgo_lock);
        __llvm_profile_reset_counters();
        pgo_resets++;
        pgo_last_reset = time(NULL);
        pthread_mutex_unlock(&pgo_lock);
        snprintf(out, size, "pgo: counters zeroed (reset %u); the next dump holds only what runs from now\n",
                 pgo_resets);
        return;
    }
    if (!strncmp(arg, "auto", 4)) {
        pgo_auto_s = (unsigned)atoi(arg + 4);
        snprintf(out, size, "pgo: auto dump every %u s%s\n", pgo_auto_s, pgo_auto_s ? "" : " (off)");
        return;
    }
    pthread_mutex_lock(&pgo_lock);
    pgo_name();
    snprintf(out, size,
             "pgo: instrumented build; profile %s; %u dumps (last %.1f MB, %.0f ms), auto every %u s; %u resets "
             "(last %lds ago); counters %.1f MB, %zu functions\n"
             "     pgo dump | pgo reset | pgo auto <s>\n",
             pgo_file, pgo_dumps, pgo_last_bytes / 1048576.0, pgo_last_ms, pgo_auto_s, pgo_resets,
             pgo_resets ? (long)(time(NULL) - pgo_last_reset) : -1L, pgo_counter_bytes() / 1048576.0,
             (size_t)(__llvm_profile_end_data() - __llvm_profile_begin_data()));
    pthread_mutex_unlock(&pgo_lock);
}

/* compiler-rt's InstrProfilingUtil.c (the rest of it is the file layer's): the value-profile nodes are taken
 * by several threads at once */
COMPILER_RT_VISIBILITY uint32_t lprofBoolCmpXchg(void** Ptr, void* OldV, void* NewV) {
    return __sync_bool_compare_and_swap(Ptr, OldV, NewV);
}
COMPILER_RT_VISIBILITY void* lprofPtrFetchAdd(void** Mem, long ByteIncr) {
    return (void*)__sync_fetch_and_add((long*)Mem, ByteIncr);
}
