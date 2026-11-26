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

#ifdef __cplusplus
}
#endif
#endif
