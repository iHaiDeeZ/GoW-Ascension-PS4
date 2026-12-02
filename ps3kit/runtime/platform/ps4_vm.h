/*
 * ps3recomp - the guest address space on the PS4: see ps4_vm.c. Used by
 * runtime/memory/vm.h on __ORBIS__ only.
 */
#ifndef PS3RECOMP_PS4_VM_H
#define PS3RECOMP_PS4_VM_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* The 4 GB aligned window, reserved with no memory behind it; NULL on failure. */
uint8_t* ps4_vm_reserve(void);
/* Backs [addr, addr+size) with zeroed direct memory where it is not backed yet
 * (64 KiB granules, read/write). 0 or -1 (out of direct memory). */
int ps4_vm_commit(uint8_t* base, uint32_t addr, uint32_t size);
/* Sets the access of the backed host pages (16 KiB) covering the range. */
int ps4_vm_protect(uint8_t* base, uint32_t addr, uint32_t size, int prot);
int ps4_vm_is_committed(uint32_t addr);
uint64_t ps4_vm_committed_bytes(void);
uint32_t ps4_vm_mappings(void);
/* A fault inside the window backs its granule and retries (Windows' commit on
 * touch); other faults go to the previous handler. */
void ps4_vm_install_fault_commit(uint8_t* base);
uint32_t ps4_vm_fault_commits(void);
/* Faults on a granule another thread backed meanwhile, run again (the first-touch race). */
uint32_t ps4_vm_fault_retries(void);

/* LD_TEX_WATCH (rsx_live_draw.c): a write watch over guest pages (16 KiB), for the texture checks.
 * ps4_vm_watch_sync: write-protects the backed pages of [addr, addr+size) ("arms" them) and returns the newest
 * write generation among them: a page written since it was last armed gets a new generation, so a range whose
 * pages are all at or below the generation a caller saw at its last sync has not been written since. ~0u: some
 * page cannot be watched (not backed, guest-protected, a kernel read into it in flight): treat as written.
 * ps4_vm_watch_now: the current generation (what a caller keeps right after its sync).
 * ps4_vm_watch_io: around a read the kernel does into guest memory (fread/read: the kernel cannot write a
 * protected page, the read would fail): begin = 1 unprotects the range and keeps it unarmed, begin = 0 marks it
 * written and lets it be armed again. */
uint32_t ps4_vm_watch_sync(uint32_t addr, uint32_t size);
uint32_t ps4_vm_watch_now(void);
void ps4_vm_watch_io(uint32_t addr, uint64_t size, int begin);
/* faults taken, ranges armed, pages armed, pages found written, syncs refused (~0u) since the last call */
void ps4_vm_watch_stats(uint32_t out[5]);

#ifdef __cplusplus
}
#endif
#endif
