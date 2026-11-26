/*
 * ps3recomp - the guest address space on the PS4 (__ORBIS__ only)
 *
 * The POSIX path reserves 8 GB PROT_NONE and mprotects guest ranges in as they
 * are used. Neither half works on the PS4: an anonymous mmap there is backed by
 * flexible memory (the app's pool is about 1 GiB and the system's own
 * allocations share it), and mprotect cannot give access to a reservation that
 * has no memory behind it.
 *
 * So the 4 GB window is reserved with sceKernelReserveVirtualRange at a fixed,
 * 4 GB aligned address well away from libkernel's area and from the ps4-kit
 * heap (its hints are at 24-64 GB), and each guest range is backed with direct
 * memory the first time it is committed, in 64 KiB granules. A granule is
 * mapped once and stays mapped; vm_protect changes the access of mapped
 * granules only (16 KiB host pages, the PS4's).
 *
 * The truncation identity the HLE relies on (guest = (u32)host) holds because
 * the window is 4 GB aligned, as on every other host.
 */
#if defined(__ORBIS__)

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/mman.h>

#include "ps4_vm.h"

int32_t sceKernelReserveVirtualRange(void** addr, size_t len, int32_t flags, size_t alignment);
int32_t sceKernelAllocateDirectMemory(int64_t start, int64_t end, size_t len, size_t align, int32_t type,
                                      int64_t* phys);
int32_t sceKernelMapDirectMemory(void** addr, size_t len, int32_t prot, int32_t flags, int64_t phys,
                                 size_t align);
int32_t sceKernelMprotect(const void* addr, size_t len, int prot);
int32_t sceKernelMunmap(void* addr, size_t len);
size_t  sceKernelGetDirectMemorySize(void);

#define PS4VM_SIZE      0x100000000ull           /* the guest's 4 GB */
#define PS4VM_GRANULE   0x10000u                  /* 64 KiB: what a commit maps at least */
#define PS4VM_GRANULES  (uint32_t)(PS4VM_SIZE / PS4VM_GRANULE)
#define PS4VM_PAGE      0x4000u                   /* the host page (mprotect granularity) */
#define PS4VM_RUN_MAX   (32u << 20)               /* the largest direct memory block asked for at once */
#define PS4VM_MAP_FIXED 0x10
#define PS4VM_WB_ONION  0                         /* CPU-cached, coherent: the guest's memory is CPU memory */

static uint8_t         s_mapped[PS4VM_GRANULES / 8];   /* 1 bit per granule: backed */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t        s_committed;                     /* bytes backed so far */
static uint32_t        s_maps;                          /* direct memory mappings made */

/* The last failure to back a range, reported once s_lock is let go: a print with the lock held could wait
 * for good on the stdio lock of a thread whose own guest-memory fault waits for s_lock (and from the fault
 * handler, stdio is no place to be at all). kind: 1 the map failed, 2 out of direct memory. */
static volatile uint32_t s_fail_kind, s_fail_addr, s_fail_kib, s_fail_rc;

static inline int  granule_mapped(uint32_t g) { return (s_mapped[g >> 3] >> (g & 7)) & 1; }
static inline void granule_set(uint32_t g)    { s_mapped[g >> 3] |= (uint8_t)(1u << (g & 7)); }

uint8_t* ps4_vm_reserve(void)
{
    /* Fixed first: 4 GB aligned by construction. */
    static const uint64_t hints[] = { 0x2000000000ull, 0x3000000000ull, 0x7000000000ull, 0x9000000000ull };
    for (unsigned i = 0; i < sizeof hints / sizeof hints[0]; i++) {
        void* at = (void*)(uintptr_t)hints[i];
        if (sceKernelReserveVirtualRange(&at, (size_t)PS4VM_SIZE, PS4VM_MAP_FIXED, PS4VM_PAGE) == 0) {
            if ((uintptr_t)at == hints[i]) {
                printf("[vm] PS4: guest window reserved at %p (4 GB)\n", at);
                return (uint8_t*)at;
            }
            sceKernelMunmap(at, (size_t)PS4VM_SIZE);
        }
    }
    /* Else twice the size anywhere, and the aligned window inside it. */
    void* raw = (void*)(uintptr_t)0x2000000000ull;
    if (sceKernelReserveVirtualRange(&raw, (size_t)(PS4VM_SIZE * 2), 0, PS4VM_PAGE) != 0) {
        printf("[vm] PS4: no 8 GB of address space for the guest window\n");
        return NULL;
    }
    const uintptr_t a = ((uintptr_t)raw + (uintptr_t)PS4VM_SIZE - 1) & ~((uintptr_t)PS4VM_SIZE - 1);
    if (a > (uintptr_t)raw) sceKernelMunmap(raw, a - (uintptr_t)raw);
    const uintptr_t end = (uintptr_t)raw + (uintptr_t)(PS4VM_SIZE * 2);
    if (end > a + PS4VM_SIZE) sceKernelMunmap((void*)(a + (uintptr_t)PS4VM_SIZE), end - (a + (uintptr_t)PS4VM_SIZE));
    printf("[vm] PS4: guest window reserved at %p (4 GB, aligned inside %p)\n", (void*)a, raw);
    return (uint8_t*)a;
}

/* Zeroes a block of direct memory before it is mapped at its guest address: mapped where the kernel likes,
 * cleared, unmapped (the block stays allocated). Zeroing it in place, after the fixed map, lost writes: another
 * thread can use the granule without faulting as soon as it is mapped, and the memset then wiped what it wrote
 * (the same race corrupted SSBU, TOTK and BOTW's guest memory). 0 when done; else the caller zeroes in place. */
static int zero_phys(int64_t phys, size_t len)
{
    void* tmp = NULL;
    if (sceKernelMapDirectMemory(&tmp, len, PROT_READ | PROT_WRITE, 0, phys, PS4VM_GRANULE) != 0 || !tmp)
        return -1;
    memset(tmp, 0, len);
    sceKernelMunmap(tmp, len);
    return 0;
}

/* Backs [g0, g1) with direct memory, in runs of at most PS4VM_RUN_MAX. */
static int map_run(uint8_t* base, uint32_t g0, uint32_t g1)
{
    while (g0 < g1) {
        uint32_t n = g1 - g0;
        if (n > PS4VM_RUN_MAX / PS4VM_GRANULE) n = PS4VM_RUN_MAX / PS4VM_GRANULE;
        for (;;) {
            const size_t len = (size_t)n * PS4VM_GRANULE;
            int64_t phys = 0;
            int32_t r = sceKernelAllocateDirectMemory(0, (int64_t)sceKernelGetDirectMemorySize(), len, PS4VM_GRANULE,
                                                      PS4VM_WB_ONION, &phys);
            if (r == 0) {
                void* at = base + (uint64_t)g0 * PS4VM_GRANULE;
                const int zeroed = zero_phys(phys, len) == 0;
                r = sceKernelMapDirectMemory(&at, len, PROT_READ | PROT_WRITE, PS4VM_MAP_FIXED, phys, PS4VM_GRANULE);
                if (r == 0) {
                    if (!zeroed) memset(at, 0, len);   /* no scratch window: in place, as before */
                    for (uint32_t g = g0; g < g0 + n; g++) granule_set(g);
                    s_committed += len;
                    s_maps++;
                    break;
                }
                s_fail_kind = 1;
                s_fail_addr = (uint32_t)((uint64_t)g0 * PS4VM_GRANULE);
                s_fail_kib = (uint32_t)(len >> 10);
                s_fail_rc = (uint32_t)r;
                return -1;
            }
            if (n == 1) {
                s_fail_kind = 2;
                s_fail_addr = (uint32_t)((uint64_t)g0 * PS4VM_GRANULE);
                s_fail_kib = PS4VM_GRANULE >> 10;
                s_fail_rc = (uint32_t)r;
                return -1;
            }
            n /= 2;   /* fragmented: smaller blocks */
        }
        g0 += n;
    }
    return 0;
}

/* The failure map_run kept: raw = from the fault handler (a plain write to the log's descriptor). */
static void report_failure(int raw)
{
    char line[200];
    const int n = s_fail_kind == 1
        ? snprintf(line, sizeof line, "[vm] PS4: map of %u KiB at guest 0x%08X failed: %08X\n", s_fail_kib,
                   s_fail_addr, s_fail_rc)
        : snprintf(line, sizeof line, "[vm] PS4: out of direct memory at guest 0x%08X (%llu MiB backed in %u maps): "
                   "%08X\n", s_fail_addr, (unsigned long long)(s_committed >> 20), s_maps, s_fail_rc);
    if (n <= 0) return;
    if (raw) (void)!write(2, line, (size_t)n < sizeof line ? (size_t)n : sizeof line - 1);
    else fputs(line, stdout);
}

static int commit_range(uint8_t* base, uint32_t addr, uint32_t size)
{
    if (!base || !size) return 0;
    const uint64_t end = (uint64_t)addr + size;
    const uint32_t g0 = addr / PS4VM_GRANULE;
    const uint32_t g1 = (uint32_t)((end + PS4VM_GRANULE - 1) / PS4VM_GRANULE);
    int rc = 0;
    pthread_mutex_lock(&s_lock);
    for (uint32_t g = g0; g < g1 && rc == 0; ) {
        if (granule_mapped(g)) { g++; continue; }
        uint32_t e = g;
        while (e < g1 && !granule_mapped(e)) e++;
        rc = map_run(base, g, e);
        g = e;
    }
    pthread_mutex_unlock(&s_lock);
    return rc;
}

int ps4_vm_commit(uint8_t* base, uint32_t addr, uint32_t size)
{
    const int rc = commit_range(base, addr, size);
    if (rc) report_failure(0);
    return rc;
}

int ps4_vm_protect(uint8_t* base, uint32_t addr, uint32_t size, int prot)
{
    if (!base || !size) return 0;
    const uint64_t a0 = (uint64_t)addr & ~(uint64_t)(PS4VM_PAGE - 1);
    const uint64_t a1 = ((uint64_t)addr + size + PS4VM_PAGE - 1) & ~(uint64_t)(PS4VM_PAGE - 1);
    int rc = 0;
    pthread_mutex_lock(&s_lock);
    /* Mapped stretches only: the kernel refuses a range with a hole in it. */
    for (uint64_t a = a0; a < a1; ) {
        const uint32_t g = (uint32_t)(a / PS4VM_GRANULE);
        if (!granule_mapped(g)) { a = ((uint64_t)g + 1) * PS4VM_GRANULE; continue; }
        uint64_t e = a;
        while (e < a1 && granule_mapped((uint32_t)(e / PS4VM_GRANULE)))
            e = (e / PS4VM_GRANULE + 1) * PS4VM_GRANULE;
        if (e > a1) e = a1;
        if (sceKernelMprotect(base + a, (size_t)(e - a), prot) != 0) rc = -1;
        a = e;
    }
    pthread_mutex_unlock(&s_lock);
    return rc;
}

int ps4_vm_is_committed(uint32_t addr)
{
    return granule_mapped(addr / PS4VM_GRANULE);
}

/* ---------------------------------------------------------------------------
 * Commit on first touch, as Windows does it (boot_main.cpp's vm_commit_veh):
 * a fault inside the window backs the 64 KiB granule it hit and the access
 * runs again. Any other fault goes to whoever handled the signal before (the
 * ps4-kit crash handler). Installed after the kit's handler (a constructor),
 * so it runs first.
 * -----------------------------------------------------------------------*/
#include <signal.h>

static uint8_t*         s_fault_base;
static struct sigaction s_prev_segv, s_prev_bus;
static volatile uint32_t s_fault_commits;
static volatile uint32_t s_fault_retries;     /* faults on a granule another thread had backed meanwhile */
static _Thread_local uintptr_t t_retried_at;  /* the address this thread last ran again (one retry each) */

static void ps4_vm_fault(int sig, siginfo_t* si, void* uctx)
{
    const uintptr_t at = (uintptr_t)(si ? si->si_addr : 0);
    const uintptr_t base = (uintptr_t)s_fault_base;
    if (base && at >= base && at < base + (uintptr_t)PS4VM_SIZE) {
        const uint32_t addr = (uint32_t)(at - base);
        if (!granule_mapped(addr / PS4VM_GRANULE)) {
            if (commit_range(s_fault_base, addr & ~(PS4VM_GRANULE - 1), PS4VM_GRANULE) == 0) {
                __atomic_add_fetch(&s_fault_commits, 1, __ATOMIC_RELAXED);
                t_retried_at = 0;
                return;   /* backed now: the instruction runs again */
            }
            report_failure(1);   /* then the crash handler: a crash report, not a silent stop */
        } else if (t_retried_at != at) {
            /* Backed already: another thread backed this granule between this thread's fault and the look above
             * (two first touches of one granule at once). Run the access again, as Windows' handler does (its
             * VirtualAlloc commit succeeds on a committed page). GoW Ascension v00.08 and v00.10 crashed here:
             * memcpy in _cellSpursLFQueuePushBody (a fios thread filling a SPURS queue) at guest 0xCC650000 and
             * 0xCBCA0000, granule boundaries, SEGV_ACCERR. A second fault at the same address is a real
             * protection fault (a stack guard page) and goes on to the crash handler. */
            t_retried_at = at;
            __atomic_add_fetch(&s_fault_retries, 1, __ATOMIC_RELAXED);
            return;
        }
        t_retried_at = 0;
        /* A protection fault or no memory left: not ours. */
    }
    const struct sigaction* prev = sig == SIGBUS ? &s_prev_bus : &s_prev_segv;
    if ((prev->sa_flags & SA_SIGINFO) && prev->sa_sigaction) { prev->sa_sigaction(sig, si, uctx); return; }
    if (prev->sa_handler != SIG_DFL && prev->sa_handler != SIG_IGN && prev->sa_handler) { prev->sa_handler(sig); return; }
    signal(sig, SIG_DFL);   /* the access faults again and ends the process */
}

void ps4_vm_install_fault_commit(uint8_t* base)
{
    s_fault_base = base;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = ps4_vm_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, &s_prev_segv);
    sigaction(SIGBUS, &sa, &s_prev_bus);
    printf("[vm] PS4: guest pages are backed on first touch (64 KiB granules)\n");
}

uint32_t ps4_vm_fault_commits(void) { return s_fault_commits; }
uint32_t ps4_vm_fault_retries(void) { return s_fault_retries; }

uint64_t ps4_vm_committed_bytes(void) { return s_committed; }
uint32_t ps4_vm_mappings(void) { return s_maps; }

#endif /* __ORBIS__ */
