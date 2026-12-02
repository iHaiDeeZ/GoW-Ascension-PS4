/* EDGE6: the EDGE geometry jobs (module 218, SPURS workloads 15-17) on SPUs 4 and 5 as well.
 *
 * The title gives its EDGE job lists priority 0 on SPUs 4 and 5 ("never there"), and sets up EDGE's per-SPU output
 * state for SPUs 0-3 only. An EDGE job finds its SPU's state through the job's output buffer info (word 0 of its
 * parameters, LS 0x10650 once main has copied them):
 *
 *   info + 0x000         the shared buffer: start, its RSX offset, end, current, location, failed size
 *   info + 0x80 + 0x80*n SPU n's ring line (spuNum, LS 0x1C8), 128 bytes, only ever by GETLLAR/PUTLLUC:
 *     +0x00 ring A start   +0x04 its RSX (IO) offset  +0x08 end  +0x0C current  +0x10 location
 *     +0x14 ring A label (an RSX label's EA: the GPU's position in the ring, released by each draw's hole)
 *     +0x18 the label's last value read (0: read it)
 *     +0x1C ring B label (fragment programs)  +0x20 ring B start  +0x24 its size  +0x28 its fence  +0x2C current
 *     +0x30 ring B's RSX offset
 *   (the jobs' 0x41A0 checks both rings' room, 0xC628 allocates the vertex/index output in ring A or the shared
 *   buffer, 0x67C0 puts a program in ring B; the hole's end releases each ring's label with the new position:
 *   SET_SEMAPHORE_OFFSET(label & 0xFF0) + TEXTURE_READ_SEMAPHORE_RELEASE, and after a ring B wrap the hole makes the
 *   FIFO wait for it, NV406E SEMAPHORE_OFFSET/ACQUIRE).
 * A job on SPU 4 or 5 would use lines 4 and 5, which the title never made: whatever lies there.
 *
 * This file gives SPUs 4 and 5 their own:
 *   - region: EA 0x2E000000 (EDGE6_MB, default and at most 16 MB: ascension_defaults.cpp keeps the GCM label window
 *     at 0x2F000000), mapped into the RSX's IO space at 0x10000000 when GCM starts (cellGcmSys.c gcm_map_extra),
 *     committed as rings are made (a few MB an info);
 *   - ring lines, one per (info, SPU 4/5), made the first time an info is seen on SPUs 0-3: ring A and ring B as
 *     big as SPU 0's (ring A at most EDGE6_RING_KB, default 2048, halved down to 256 KB when the region runs short),
 *     empty, their location and spare words as SPU 0's (so SPU 0's rings must be main memory, as ours are: an info
 *     whose rings are in RSX local memory is refused); every atomic an EDGE job on SPU 4/5 makes on its line (info +
 *     0x80 + 0x80*spu) is moved onto ours (spu_channels.c g_edge6_atomic_hook). An info that cannot have lines
 *     (said once, [edge6] ... stays on SPUs 0-3) keeps the workloads that use it off SPUs 4-5 for good;
 *   - labels: the job writes `label & 0xFF0` into the hole, so a label must have the offset of some RSX label; ours
 *     borrow the offsets of SPU 0's and SPU 1's labels (SPU 4 -> 0, SPU 5 -> 1) and are told apart by their value,
 *     a position inside one of OUR rings (SPU 0's and 1's values lie in theirs): such a release goes to our label in
 *     the region instead of the RSX label, and such an acquire compares with it (rsx_commands.c, cellGcmSys.c
 *     g_gcm_label_hook). The title's labels are never written by us.
 * Then cellSpurs.c gives EDGE workload w priority EDGE6_PRIO (default 8) on SPUs 4 and 5 (EDGE6_MASK, 0x30) once bit
 * w of g_edge6_ready is set: once the info its jobs use has its lines here. EDGE6_MAXCONT=n: their max contention
 * while on (0: as SPURS_MAXCONT says).
 *
 * Switches (env.txt; ascension_defaults.cpp sets EDGE6=0 until it is measured on the console):
 *   EDGE6=1        on; 0: off (nothing is mapped or hooked; EDGE on SPUs 0-3 as the title set it up)
 *   EDGE6_AB=1     on and off in turns, one [draws] window each (rsx_live_draw.c, g_edge6_on; EDGE6_AB_START=n: n
 *                  windows off first). Off windows only stop SPURS starting EDGE on SPUs 4-5; the hooks stay.
 *   EDGE6_LOG=1    every 5 s ([edge6] lines, with the [draws] window): jobs' line operations on SPUs 4/5, label
 *                  releases and acquires taken, refusals
 *   EDGE6_DUMP=1   the title's lines 0-3 of each info as found, the lines made, every label request
 *                  (cellGcmSys.c cellGcmGetLabelAddress)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "vm.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include "win32_compat.h"   /* VirtualQuery on POSIX hosts and the PS4/PS5 */
#endif

/* ---- the runtime's hooks (ps3kit) ---- */
extern void (*g_gcm_init_hook)(void);                                        /* cellGcmSys.c */
extern uint32_t gcm_map_extra(uint32_t ea, uint32_t size);                   /* cellGcmSys.c */
extern int (*g_gcm_label_hook)(uint32_t off, uint32_t value, int acquire);  /* rsx_commands.c, cellGcmSys.c */
extern uint32_t (*g_edge6_atomic_hook)(spu_context* ctx, uint32_t cmd, uint32_t ea, uint32_t lsa);   /* spu_channels.c */
extern volatile int g_edge6_ready, g_edge6_prio, g_edge6_maxcont, g_edge6_mask;   /* cellSpurs.c */
extern volatile int g_edge6_on;                                              /* rsx_live_draw.c (EDGE6_AB) */
extern void (*g_edge6_window_cb)(int on);                                    /* rsx_live_draw.c: the window ends */

#define E6_IMG 218                     /* the EDGE job module's image (jobmods_register.c) */
#define E6_BASE 0x2E000000u
#define E6_MAX_INFO 8
#define E6_LINES_SIZE 0x1000u          /* the lines: 2 a info, 128 bytes each */
#define E6_LABEL_PAGES (E6_BASE + E6_LINES_SIZE)   /* a 4 KB page of labels a info */
#define E6_RINGS (E6_LABEL_PAGES + E6_MAX_INFO * 0x1000u)

typedef struct {
    uint32_t lo, hi;                   /* the ring's EAs: a release value inside is ours */
    uint32_t off;                      /* the borrowed label offset (& 0xFF0) */
    uint32_t label;                    /* our label's EA */
} e6_ring;

typedef struct {
    uint32_t info;                     /* the title's output buffer info */
    uint32_t line[2];                  /* our lines for SPUs 4 and 5 */
    uint32_t wids;                     /* the workloads seen using it */
} e6_info;

static int s_mode = -1;                /* -1 not read, 0 off, 1 on */
static int s_log, s_dump;
static uint32_t s_size;                /* the region's size */
static uint32_t s_io = 0xFFFFFFFFu;    /* its IO offset */
static uint32_t s_next;                /* the next free byte of the region (rings) */
static e6_info s_info[E6_MAX_INFO];
static volatile int s_ninfo;
static e6_ring s_ring[E6_MAX_INFO * 4];
static volatile int s_nring;
#define E6_MAX_BAD 16
static uint32_t s_bad[E6_MAX_BAD];     /* infos that could not be given lines (each said once) */
static volatile int s_nbad;
static volatile uint32_t s_banned;     /* workloads that used such an info: never on SPUs 4-5 again */
static volatile long s_lock;
static volatile long long s_n_moved[2], s_n_rel, s_n_acq, s_n_unknown, s_n_seen;

static inline uint32_t rd32(uint32_t ea)
{
    const uint8_t* p = vm_base + ea;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static inline void wr32(uint32_t ea, uint32_t v)
{
    uint8_t* p = vm_base + ea;
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static inline uint32_t ls32(const uint8_t* ls, uint32_t a)
{
    const uint8_t* p = ls + (a & (SPU_LS_SIZE - 4));
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
/* Is [ea, ea + size) committed guest memory? Per 64 KB granule: the runtime's committed-page bitmap (spu_dma.h
 * mfc_ea_range_committed seeds it at the DMA and atomics the SPUs make there), then the VM itself -- on the PS4/PS5
 * the VM's own granule table (ps4_vm.c): the win32 shim's VirtualQuery has no region query there and calls every
 * address free (v00.38: every info "not mapped", EDGE6 never armed) -- elsewhere VirtualQuery. */
extern uint8_t g_vm_page_bitmap[65536 / 8];
#if defined(__ORBIS__)
extern int ps4_vm_is_committed(uint32_t addr);
#endif
static int e6_committed(uint32_t ea, uint32_t size)
{
    if (!vm_base || !size || (uint64_t)ea + size > 0x100000000ull) return 0;
    for (uint64_t p = ea & ~0xFFFFull; p < (uint64_t)ea + size; p += 0x10000u) {
        const uint32_t g = (uint32_t)(p >> 16);
        if ((g_vm_page_bitmap[g >> 3] >> (g & 7)) & 1) continue;
#if defined(__ORBIS__)
        if (!ps4_vm_is_committed((uint32_t)p)) return 0;
#else
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(vm_base + p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return 0;
#endif
    }
    return 1;
}
/* What we commit, the MFC's bitmap learns too (its first DMA or atomic there then needs no VM query). */
static int e6_commit(uint32_t addr, uint32_t size)
{
    if (vm_commit(addr, size) != 0) return -1;
    for (uint32_t g = addr >> 16; g <= (addr + size - 1) >> 16; g++)
        __atomic_or_fetch(&g_vm_page_bitmap[g >> 3], (uint8_t)(1u << (g & 7)), __ATOMIC_RELAXED);
    return 0;
}
static void lock(void) { while (__atomic_exchange_n(&s_lock, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause(); }
static void unlock(void) { __atomic_store_n(&s_lock, 0, __ATOMIC_RELEASE); }

/* Room in the region for n bytes (128-aligned), committed. 0: none left. */
static uint32_t e6_alloc(uint32_t n)
{
    n = (n + 127u) & ~127u;
    if (!n || s_next + n > E6_BASE + s_size || s_next + n < s_next) return 0;
    const uint32_t a = s_next;
    if (e6_commit(a & ~0xFFFu, ((a + n + 0xFFFu) & ~0xFFFu) - (a & ~0xFFFu)) != 0) return 0;
    s_next += n;
    return a;
}

static void dump_line(const char* what, uint32_t ea)
{
    if (!s_dump) return;
    fprintf(stderr, "[edge6] %s line 0x%08X:", what, ea);
    for (int w = 0; w < 16; w++) fprintf(stderr, " %08X", rd32(ea + 4u * w));
    fprintf(stderr, "\n");
}

/* The title's line k of info: is it what an EDGE ring line looks like? */
static int line_ok(uint32_t info, int k, const char** why)
{
    const uint32_t l = info + 0x80u + 0x80u * (uint32_t)k;
    const uint32_t a0 = rd32(l), aio = rd32(l + 4), a1 = rd32(l + 8), acur = rd32(l + 12), alab = rd32(l + 20);
    const uint32_t blab = rd32(l + 28), b0 = rd32(l + 32), bsz = rd32(l + 36), bcur = rd32(l + 44), bio = rd32(l + 48);
    const uint32_t lw = VM_HLE_INJECT_BASE;
    if (a0 != a1) {
        if (a0 > a1) { *why = "ring A start past its end"; return 0; }
        if ((a0 & 0xFFFFFu) != (aio & 0xFFFFFu)) { *why = "ring A's RSX offset is not its EA's"; return 0; }
        if (acur < a0 || acur > a1) { *why = "ring A's current pointer outside it"; return 0; }
        if (alab < lw || alab >= lw + 0x1000u || (alab & 15u)) { *why = "ring A's label is no RSX label"; return 0; }
    }
    if (bsz) {
        if ((b0 & 0xFFFFFu) != (bio & 0xFFFFFu)) { *why = "ring B's RSX offset is not its EA's"; return 0; }
        if (bcur < b0 || bcur > b0 + bsz) { *why = "ring B's current pointer outside it"; return 0; }
        if (blab < lw || blab >= lw + 0x1000u || (blab & 15u)) { *why = "ring B's label is no RSX label"; return 0; }
    }
    return 1;
}

static int e6_bad(uint32_t info)
{
    const int n = __atomic_load_n(&s_nbad, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) if (s_bad[i] == info) return 1;
    return 0;
}

/* Lines for SPUs 4 and 5 of this info (with s_lock held). NULL: it cannot have them (said once an info). */
static e6_info* e6_build(uint32_t info, uint32_t wid)
{
    for (int i = 0; i < s_ninfo; i++)
        if (s_info[i].info == info) { s_info[i].wids |= 1u << (wid & 31); return &s_info[i]; }
    if (e6_bad(info)) return NULL;
    const char* why = 0;
    const uint32_t l0 = info + 0x80u, l1 = info + 0x100u;
    uint32_t offA[2] = { 0, 0 }, offB[2] = { 0, 0 }, sizeA0 = 0, sizeB0 = 0, sizeA = 0;
    if (s_ninfo >= E6_MAX_INFO) why = "too many output buffer infos";
    else if ((info & 127u) || !info || (uint64_t)info + 0x300u > 0xFFFFFFFFull) why = "info not 128-byte aligned";
    else if (!e6_committed(info, 0x280u)) why = "info not mapped";
    for (int k = 0; !why && k < 4; k++) {
        if (!line_ok(info, k, &why)) break;
        dump_line("title's", info + 0x80u + 0x80u * (uint32_t)k);
    }
    if (!why) {
        /* the labels SPUs 4 and 5 borrow the offsets of: SPU 0's and SPU 1's (each must be a label of its own) */
        offA[0] = rd32(l0 + 20) & 0xFF0u; offA[1] = rd32(l1 + 20) & 0xFF0u;
        offB[0] = rd32(l0 + 28) & 0xFF0u; offB[1] = rd32(l1 + 28) & 0xFF0u;
        sizeA0 = rd32(l0 + 8) - rd32(l0); sizeB0 = rd32(l0 + 36);
        if (sizeA0 && (offA[0] == offA[1] || offA[0] == offB[0] || offA[0] == offB[1] || offA[1] == offB[0] ||
                       offA[1] == offB[1]))
            why = "SPU 0's and 1's labels are not four distinct labels";
        if (!why && sizeB0 && offB[0] == offB[1]) why = "SPU 0's and 1's ring B labels are one label";
        /* Ours are main memory (the region, at IO 0x10000000) and the lines keep SPU 0's location word: so must
         * SPU 0's rings be (RSX local memory is at 0xC0000000). */
        if (!why && sizeA0 && rd32(l0) >= 0xC0000000u) why = "SPU 0's ring A is in RSX local memory";
        if (!why && sizeB0 && rd32(l0 + 32) >= 0xC0000000u) why = "SPU 0's ring B is in RSX local memory";
    }
    if (!why) {
        /* ring A as big as SPU 0's, at most EDGE6_RING_KB (default 2048); halved down to 256 KB while two of each
         * ring do not fit in what is left of the region (a later info gets smaller rings, not none) */
        const char* e = getenv("EDGE6_RING_KB");
        const uint32_t cap = (e && atoi(e) > 0 ? (uint32_t)atoi(e) : 2048u) << 10;
        sizeA = (sizeA0 > cap ? cap : sizeA0) & ~127u;
        const uint64_t room = (uint64_t)E6_BASE + s_size - s_next, b = ((uint64_t)sizeB0 + 127u) & ~127ull;
        while (sizeA > (256u << 10) && 2u * ((uint64_t)sizeA + b) > room) sizeA = (sizeA >> 1) & ~127u;
        if (sizeA0 && sizeA < 128u) why = "SPU 0's ring A is too small";
        else if (2u * ((uint64_t)sizeA + b) > room) why = "no room left in the region (EDGE6_MB)";
    }
    e6_info* I = &s_info[s_ninfo];
    uint32_t ln[2] = { 0, 0 }, ra[2] = { 0, 0 }, rb[2] = { 0, 0 };
    const uint32_t page = E6_LABEL_PAGES + 0x1000u * (uint32_t)s_ninfo;
    for (int j = 0; j < 2 && !why; j++) {
        ln[j] = E6_BASE + 0x100u * (uint32_t)s_ninfo + 0x80u * (uint32_t)j;
        if ((sizeA0 && !(ra[j] = e6_alloc(sizeA))) || (sizeB0 && !(rb[j] = e6_alloc(sizeB0))))
            why = "the region could not be committed";
    }
    if (!why && (e6_commit(page, 0x1000u) != 0 || e6_commit(E6_BASE, E6_LINES_SIZE) != 0))
        why = "the region could not be committed";
    if (why) {
        if (s_nbad < E6_MAX_BAD) {
            s_bad[s_nbad] = info;
            __atomic_store_n(&s_nbad, s_nbad + 1, __ATOMIC_RELEASE);
            fprintf(stderr, "[edge6] output buffer info 0x%08X (workload %u): %s -- workload %u stays on SPUs 0-3\n",
                    info, wid, why, wid);
        }
        return NULL;
    }
    /* the lines: SPU 0's words but for the rings, which start empty (the label at the start: nothing in flight) */
    for (int j = 0; j < 2; j++) {
        const uint32_t d = ln[j];
        memcpy(vm_base + d, vm_base + l0, 128);
        if (sizeA0) {
            const uint32_t la = page + offA[j];
            wr32(d + 0, ra[j]); wr32(d + 4, s_io + (ra[j] - E6_BASE)); wr32(d + 8, ra[j] + sizeA); wr32(d + 12, ra[j]);
            wr32(d + 20, la); wr32(d + 24, 0);
            wr32(la, ra[j]);
            e6_ring* R = &s_ring[s_nring];
            R->lo = ra[j]; R->hi = ra[j] + sizeA; R->off = offA[j]; R->label = la;
        }
        if (sizeB0) {
            const uint32_t lb = page + offB[j];
            wr32(d + 28, lb); wr32(d + 32, rb[j]); wr32(d + 36, sizeB0); wr32(d + 40, rb[j] + sizeB0);
            wr32(d + 44, rb[j]); wr32(d + 48, s_io + (rb[j] - E6_BASE));
            wr32(lb, rb[j]);
            e6_ring* R = &s_ring[s_nring + (sizeA0 ? 1 : 0)];
            R->lo = rb[j]; R->hi = rb[j] + sizeB0; R->off = offB[j]; R->label = lb;
        }
        /* the label hook may see them from now on (the walker reads s_nring) */
        __atomic_store_n(&s_nring, s_nring + (sizeA0 ? 1 : 0) + (sizeB0 ? 1 : 0), __ATOMIC_RELEASE);
        dump_line(j ? "SPU 5's" : "SPU 4's", d);
    }
    I->info = info; I->line[0] = ln[0]; I->line[1] = ln[1]; I->wids = 1u << (wid & 31);
    __atomic_store_n(&s_ninfo, s_ninfo + 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[edge6] output buffer info 0x%08X (workload %u): SPUs 4 and 5 get lines 0x%08X 0x%08X, ring A "
                    "%u KB (SPU 0's %u KB), ring B %u KB, labels at the offsets of SPU 0's and 1's (0x%03X 0x%03X, "
                    "0x%03X 0x%03X); region used to 0x%08X\n",
            info, wid, ln[0], ln[1], sizeA >> 10, sizeA0 >> 10, sizeB0 >> 10, offA[0], offA[1], offB[0], offB[1],
            s_next);
    return I;
}

/* Every atomic line operation with a committed EA (spu_channels.c, the lock-line lock not taken). */
static uint32_t e6_atomic(spu_context* ctx, uint32_t cmd, uint32_t ea, uint32_t lsa)
{
    (void)cmd; (void)lsa;
    if (ctx->resident_ovl != E6_IMG) return ea;
    const uint8_t* ls = ctx->ls;
    const uint32_t spu = ls32(ls, 0x1C8);
    const uint32_t info = ls32(ls, 0x10650);
    if (spu > 5 || ea != info + 0x80u + 0x80u * spu) return ea;   /* not the job's own ring line */
    const uint32_t wid = ls32(ls, 0x1DC) & 31u;
    const int n = __atomic_load_n(&s_ninfo, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) {
        if (s_info[i].info != info) continue;
        if (spu >= 4) {
            if (s_log) __atomic_add_fetch(&s_n_moved[spu - 4], 1, __ATOMIC_RELAXED);
            return s_info[i].line[spu - 4];
        }
        if ((__atomic_load_n(&s_info[i].wids, __ATOMIC_RELAXED) >> wid) & 1) return ea;
        break;   /* a workload new to this info: noted below */
    }
    /* an info not seen yet, or a workload new to it: its lines (SPUs 0-3 see every info first, as SPURS starts EDGE
     * on 4-5 only for the workloads whose info has them; another info on 4-5 is made here, or refused). A workload
     * with an info that cannot have lines is off SPUs 4-5 for good (s_banned): its jobs there would find the
     * title's memory at their line. */
    const e6_info* I = NULL;
    if (!e6_bad(info)) {
        lock();
        I = e6_build(info, wid);
        if (!I) s_banned |= 1u << wid;
        if (wid >= 15 && wid <= 17) {
            if (I && !((s_banned >> wid) & 1)) __atomic_or_fetch(&g_edge6_ready, (int)(1u << wid), __ATOMIC_RELEASE);
            else __atomic_and_fetch(&g_edge6_ready, ~(int)(1u << wid), __ATOMIC_RELEASE);
        }
        unlock();
    } else if (!((s_banned >> wid) & 1)) {
        lock();
        s_banned |= 1u << wid;
        if (wid >= 15 && wid <= 17) __atomic_and_fetch(&g_edge6_ready, ~(int)(1u << wid), __ATOMIC_RELEASE);
        unlock();
    }
    if (s_log && I) __atomic_add_fetch(&s_n_seen, 1, __ATOMIC_RELAXED);
    if (spu < 4) return ea;
    if (I) {
        if (s_log) __atomic_add_fetch(&s_n_moved[spu - 4], 1, __ATOMIC_RELAXED);
        return I->line[spu - 4];
    }
    /* SPU 4/5 with an info that cannot have lines: whatever the title has there, as without EDGE6 (said once) */
    __atomic_add_fetch(&s_n_unknown, 1, __ATOMIC_RELAXED);
    { static volatile int said; if (!__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED))
        fprintf(stderr, "[edge6] SPU %u ran an EDGE job of info 0x%08X (workload %u) that has no lines here: its line "
                        "0x%08X is the title's memory\n", spu, info, wid, ea); }
    return ea;
}

/* An RSX label release (acquire = 0) or FIFO acquire (1) at offset off with value v: one of ours? Release: write it
 * to our label; acquire: 1 + (our label == v). 0: not ours, the walker goes on as before. */
static int e6_label(uint32_t off, uint32_t v, int acquire)
{
    const int n = __atomic_load_n(&s_nring, __ATOMIC_ACQUIRE);
    off &= 0xFF0u;
    for (int i = 0; i < n; i++) {
        const e6_ring* R = &s_ring[i];
        if (v < R->lo || v > R->hi || off != R->off) continue;
        if (!acquire) {
            wr32(R->label, v);
            if (s_log) __atomic_add_fetch(&s_n_rel, 1, __ATOMIC_RELAXED);
            return 1;
        }
        if (s_log) __atomic_add_fetch(&s_n_acq, 1, __ATOMIC_RELAXED);
        return 1 + (rd32(R->label) == v);
    }
    return 0;
}

static void e6_window(int on)
{
    if (!s_log) return;
    fprintf(stderr, "[edge6] window %s: ready 0x%X infos %d rings %d; line operations moved for SPU 4 %lld, SPU 5 %lld; "
                    "labels: releases %lld acquires %lld; new infos %lld, refused %lld\n",
            on < 0 ? "WARM" : on ? "ON" : "OFF", (unsigned)g_edge6_ready, s_ninfo, s_nring,
            __atomic_exchange_n(&s_n_moved[0], 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_n_moved[1], 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_n_rel, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_n_acq, 0, __ATOMIC_RELAXED),
            __atomic_exchange_n(&s_n_seen, 0, __ATOMIC_RELAXED), __atomic_exchange_n(&s_n_unknown, 0, __ATOMIC_RELAXED));
}

/* GCM's init (cellGcmSys.c), before the title maps anything: the region's IO window, and the hooks. */
static void e6_gcm_init(void)
{
    if (s_mode >= 0) return;   /* once: a second GCM init keeps the window and the hooks */
    const char* e = getenv("EDGE6");
    s_mode = e && *e && *e != '0';
    if (!s_mode) return;
    s_log = (e = getenv("EDGE6_LOG")) && *e == '1';
    s_dump = (e = getenv("EDGE6_DUMP")) && *e == '1';
    uint32_t mb = (e = getenv("EDGE6_MB")) && atoi(e) > 0 ? (uint32_t)atoi(e) : 16u;
    if (mb > 16u) mb = 16u;
    if (mb < 2u) mb = 2u;
    s_size = mb << 20;
    if (E6_BASE + s_size > VM_HLE_INJECT_BASE && E6_BASE < VM_HLE_INJECT_BASE + 0x8000u) {
        fprintf(stderr, "[edge6] the GCM label window (0x%08X) lies in 0x%08X..0x%08X -- off\n", VM_HLE_INJECT_BASE,
                E6_BASE, E6_BASE + s_size);
        s_mode = 0;
        return;
    }
    s_io = gcm_map_extra(E6_BASE, s_size);
    if (s_io == 0xFFFFFFFFu) {
        fprintf(stderr, "[edge6] the IO window for 0x%08X (%u MB) could not be mapped -- off\n", E6_BASE, mb);
        s_mode = 0;
        return;
    }
    s_next = E6_RINGS;
    if ((e = getenv("EDGE6_PRIO")) && atoi(e) >= 1 && atoi(e) <= 15) g_edge6_prio = atoi(e);
    if ((e = getenv("EDGE6_MAXCONT")) && atoi(e) >= 0 && atoi(e) <= 8) g_edge6_maxcont = atoi(e);
    if ((e = getenv("EDGE6_MASK")) && *e) g_edge6_mask = (int)strtoul(e, NULL, 0) & 0x30;
    g_edge6_window_cb = e6_window;
    g_gcm_label_hook = e6_label;
    __atomic_store_n(&g_edge6_atomic_hook, e6_atomic, __ATOMIC_RELEASE);
    fprintf(stderr, "[edge6] on: region 0x%08X (%u MB) at IO 0x%08X; EDGE workloads 15-17 on SPUs 0x%X at priority %d "
                    "once their output buffer info has lines here%s\n", E6_BASE, mb, s_io, g_edge6_mask, g_edge6_prio,
            getenv("EDGE6_AB") && *getenv("EDGE6_AB") == '1' ? " (EDGE6_AB: in turns)" : "");
}

__attribute__((constructor)) static void e6_register(void)
{
    g_gcm_init_hook = e6_gcm_init;
}
