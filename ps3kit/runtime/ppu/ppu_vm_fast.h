/* PPU_VM_FAST: cheaper inline guest-access fast paths for a PPU_LEAN_STORES lift on x86-64.
 *
 * ppu_recomp.h includes this file in place of its own vm_read*_inl / vm_write*_inl / vm_stk_* definitions when the
 * lifted sources are built with -DPPU_VM_FAST (CMake: ASCENSION_PPU_VM_FAST) on x86-64, the lift is a
 * PPU_LEAN_STORES one and neither PPU_VM_INL_CHECKS nor PPU_NO_INLINE_LOADS/STORES is set. Every access gives the
 * same value, writes the same bytes and goes out of line under the same run-time conditions as the definitions it
 * replaces (the differences below are the cases where the out-of-line path is provably the same as the inline one).
 *
 * What changed, per access:
 *
 *  1. One move, byte swap folded in. The old fast paths had two copies of each access: an aligned one as a relaxed
 *     __atomic load/store (single-copy atomic, as on Cell) and an unaligned one through memcpy. On x86-64 both are
 *     one plain MOV of the same width, but the atomic form also stops LLVM from folding the byte swap into the move
 *     (MOVBE, which Zen 2 has), and the two copies left a dead `test` and often a branch behind. Here each access
 *     is one volatile access of a 1-byte-aligned type: a single MOV/MOVBE of exactly that width (x86-64 does it
 *     at any alignment and the compiler never splits, merges, drops or caches a volatile access), so aligned
 *     accesses stay single-copy atomic and spin-reads stay reads. Volatile orders these accesses among themselves
 *     at least as strictly as the relaxed atomics did.
 *
 *  2. Loads: the gcm ref-poll word (vm_inl_hle) is checked by 32-bit loads only. vm_read32 is the only
 *     out-of-line load that does anything at that word (GCM_REFPOLL: cellGcm_ref_on_poll before the read);
 *     vm_read8/16/64 there are plain reads, which the inline path is. Everything else in the out-of-line loads
 *     (null page, raw-SPU windows, end of mapping) is outside vm_inl_span, and the read diagnostics set
 *     vm_inl_span to 0.
 *
 *  3. Stores: the span check and the SPU reservation check only. The ref-poll word is not special to any
 *     out-of-line store (ppu_loader.cpp vm_write8..64: barrier watch, wtrace and the null page are diagnostics or
 *     outside the span, the raw-SPU registers are above 0xE0000000), so a store there inline writes what the
 *     out-of-line one would. The SPU_WTRACE window test is gone: vm_inl_refresh() (ppu_loader.cpp) sets vm_st_span
 *     to 0 while SPU_WTRACE is armed (it is also in the write-diagnostic list), so every store already goes out of
 *     line to the trace then; as plain globals the two wtrace words were re-read after every guest store.
 *
 *  4. The reservation bitmap is read as the aligned 32-bit word that holds the line's bit (bit l & 31 of word l >> 5,
 *     little-endian: the same bit as bit l & 7 of byte l >> 3), so the shift count needs no mask and the word is
 *     the shift's memory operand. An access that crosses into the next line still checks that line's bit too.
 *
 *  5. lvx / stvx (vm_raw_ld16 / vm_raw_st16): one move per doubleword; stvx gated like the scalar stores (below).
 *
 * Not changed: the byte-reversed accesses (VM_RAW_LD/ST), dcbz, stvlx/stvrx and vm_stk_run_ok (they keep the
 * definitions above this point in ppu_recomp.h), what is inlined (loads always, stores the compiler's call), the
 * out-of-line paths and every run-time switch (vm_inl_span, vm_st_span, vm_inl_hle, g_ppu_stk_map). */
#pragma once

#if !defined(__x86_64__)
#  error "ppu_vm_fast.h relies on x86-64 doing an unaligned access as one move; build without PPU_VM_FAST"
#endif

#ifdef __cplusplus
extern "C" {
#endif
extern int           vm_store_inline_ok;
extern int           g_spu_coh_armed;
extern unsigned char g_spu_coh_bitmap[];
extern uint32_t      g_barrier_sync_watch;
extern const unsigned char* const g_ppu_stk_map;
#ifdef __cplusplus
}
#endif

typedef uint16_t ppu_vm_u16 __attribute__((aligned(1), may_alias));
typedef uint32_t ppu_vm_u32 __attribute__((aligned(1), may_alias));
typedef uint64_t ppu_vm_u64 __attribute__((aligned(1), may_alias));
#define PPU_VM_LD(T, p)    (*(volatile const T*)(p))
#define PPU_VM_ST(T, p, v) (*(volatile T*)(p) = (v))

/* ---- loads ---- */
PPU_MEM_INL int vm_inl_ok(uint32_t ea, uint32_t n)
{
    (void)n;
    return __builtin_expect((uint32_t)(ea - 0x10000u) < vm_inl_span, 1);
}
PPU_MEM_INL uint8_t vm_read8_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_inl_ok(ea, 1)) return PPU_VM_LD(uint8_t, PPU_VB + ea);
    return vm_read8(a);
}
PPU_MEM_INL uint16_t vm_read16_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_inl_ok(ea, 2)) return __builtin_bswap16(PPU_VM_LD(ppu_vm_u16, PPU_VB + ea));
    return vm_read16(a);
}
PPU_MEM_INL uint32_t vm_read32_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (__builtin_expect(!vm_inl_ok(ea, 4), 0)) return vm_read32(a);
    if (__builtin_expect(ea == vm_inl_hle, 0)) {
        /* A block of its own (the empty asm keeps it from being merged with the one above): the two tests then
         * stay two compare-and-branch pairs instead of being folded into setcc/setcc/or and one branch. */
        __asm__ volatile("");
        return vm_read32(a);
    }
    return __builtin_bswap32(PPU_VM_LD(ppu_vm_u32, PPU_VB + ea));
}
PPU_MEM_INL uint64_t vm_read64_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_inl_ok(ea, 8)) return __builtin_bswap64(PPU_VM_LD(ppu_vm_u64, PPU_VB + ea));
    return vm_read64(a);
}
#define vm_read8(a)  vm_read8_inl(a)
#define vm_read16(a) vm_read16_inl(a)
#define vm_read32(a) vm_read32_inl(a)
#define vm_read64(a) vm_read64_inl(a)

/* ---- the reservation bitmap ---- */
/* Is a line an n-byte access at ea touches (128-byte lines; the second only when the access crosses into it)
 * marked in `map` (one bit per line, 4-byte aligned, at least 4 MiB)? */
PPU_MEM_INL uint32_t vm_coh_hit(const unsigned char* map, uint32_t ea, uint32_t n)
{
    uint32_t w;
    memcpy(&w, map + ((ea >> 12) << 2), 4);   /* lines 32k .. 32k+31; line l is bit l & 31 */
    uint32_t hit = w >> ((ea >> 7) & 31u);
    if (n > 1 && __builtin_expect((ea & 127u) > 128u - n, 0)) {
        const uint32_t l1 = ((ea >> 7) + 1u) & 0x1FFFFFFu;
        hit |= (uint32_t)map[l1 >> 3] >> (l1 & 7);
    }
    return hit & 1u;
}

/* ---- stores ---- */
PPU_MEM_INL int vm_st_inl_ok(uint32_t ea, uint32_t n)
{
    return __builtin_expect((uint32_t)(ea - 0x10000u) < vm_st_span, 1) && !vm_coh_hit(g_spu_coh_bitmap, ea, n);
}
static inline void vm_write8_inl(uint64_t a, uint8_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 1)) { PPU_VM_ST(uint8_t, PPU_VB + ea, v); return; }
    vm_write8(a, v);
}
static inline void vm_write16_inl(uint64_t a, uint16_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 2)) { PPU_VM_ST(ppu_vm_u16, PPU_VB + ea, __builtin_bswap16(v)); return; }
    vm_write16(a, v);
}
static inline void vm_write32_inl(uint64_t a, uint32_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 4)) { PPU_VM_ST(ppu_vm_u32, PPU_VB + ea, __builtin_bswap32(v)); return; }
    vm_write32(a, v);
}
static inline void vm_write64_inl(uint64_t a, uint64_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 8)) { PPU_VM_ST(ppu_vm_u64, PPU_VB + ea, __builtin_bswap64(v)); return; }
    vm_write64(a, v);
}
#define vm_write8(a, v)  vm_write8_inl(a, v)
#define vm_write16(a, v) vm_write16_inl(a, v)
#define vm_write32(a, v) vm_write32_inl(a, v)
#define vm_write64(a, v) vm_write64_inl(a, v)

/* ---- lvx / stvx (vm_raw_ld16 / vm_raw_st16 above, by name: the lifter masks ea to the quadword) ---- */
/* Two doubleword moves each way, as before (each single-copy atomic when aligned), without the aligned/memcpy
 * split. The store's gate: the store span and the reservation bitmap, where it was the SPU_WTRACE window (re-read
 * after every store) and g_spu_coh_armed (likewise) before. vm_st_raw_slow (ppu_loader.cpp) is a plain store
 * where no line is reserved and no trace is armed, so a store it now gets because the span is 0 (a write
 * diagnostic: they never looked at vector stores) or ea is outside the span writes the same bytes; SPU_WTRACE
 * armed sets the span to 0, so traced stores reach the trace as before. g_spu_coh_armed is dropped as the scalar
 * stores dropped it: it only says whether any bit is set yet, and the bit is set before the flag. */
PPU_MEM_INL void vm_raw_ld16_fast(void* dst, uint64_t ea)
{
    uint64_t lo = PPU_VM_LD(ppu_vm_u64, vm_base + (uint32_t)ea), hi = PPU_VM_LD(ppu_vm_u64, vm_base + (uint32_t)(ea + 8));
    memcpy(dst, &lo, 8); memcpy((uint8_t*)dst + 8, &hi, 8);
}
PPU_MEM_INL void vm_raw_st16_fast(uint64_t ea, const void* src)
{
    const uint32_t e = (uint32_t)ea;
    if (__builtin_expect((uint32_t)(e - 0x10000u) < vm_st_span, 1) && !vm_coh_hit(g_spu_coh_bitmap, e, 16) && !(e & 7u)) {
        uint64_t lo, hi; memcpy(&lo, src, 8); memcpy(&hi, (const uint8_t*)src + 8, 8);
        PPU_VM_ST(ppu_vm_u64, vm_base + e, lo);
        PPU_VM_ST(ppu_vm_u64, vm_base + e + 8, hi);
    } else vm_st_raw_slow(e, src, 16);
}
#define vm_raw_ld16(dst, ea) vm_raw_ld16_fast(dst, ea)
#define vm_raw_st16(ea, src) vm_raw_st16_fast(ea, src)

/* ---- guest-stack stores (ppu_lifter.py --lean-stores: r1 + displacement; see ppu_recomp.h) ---- */
PPU_MEM_INL void vm_stk_put8(uint8_t* b, uint32_t ea, uint8_t v)   { PPU_VM_ST(uint8_t, b + ea, v); }
PPU_MEM_INL void vm_stk_put16(uint8_t* b, uint32_t ea, uint16_t v) { PPU_VM_ST(ppu_vm_u16, b + ea, __builtin_bswap16(v)); }
PPU_MEM_INL void vm_stk_put32(uint8_t* b, uint32_t ea, uint32_t v) { PPU_VM_ST(ppu_vm_u32, b + ea, __builtin_bswap32(v)); }
PPU_MEM_INL void vm_stk_put64(uint8_t* b, uint32_t ea, uint64_t v) { PPU_VM_ST(ppu_vm_u64, b + ea, __builtin_bswap64(v)); }
#define PPU_STK_ONE(N, T) \
PPU_MEM_INL void vm_stk_write##N(uint64_t a, T v) \
{ uint8_t* const b = vm_base; const unsigned char* const map = g_ppu_stk_map; \
  if (__builtin_expect(!vm_coh_hit(map, (uint32_t)a, N / 8), 1)) vm_stk_put##N(b, (uint32_t)a, v); \
  else (vm_write##N)(a, v); } \
PPU_MEM_INL void vm_stk_write##N##g(int ok, uint64_t a, T v) \
{ uint8_t* const b = vm_base; \
  if (__builtin_expect(ok, 1)) vm_stk_put##N(b, (uint32_t)a, v); else (vm_write##N)(a, v); }
PPU_STK_ONE(8, uint8_t)
PPU_STK_ONE(16, uint16_t)
PPU_STK_ONE(32, uint32_t)
PPU_STK_ONE(64, uint64_t)
#undef PPU_STK_ONE
/* len <= 2048 (the lifter caps a run there): at most 17 lines, so the bits fit the 32-bit word read at the first
 * line's byte, and below 0xFFFF0000 the run neither wraps nor reads past the 4 MiB map. (Unchanged.) */
PPU_MEM_INL int vm_stk_run_ok(uint64_t a, uint32_t len)
{
    const uint32_t ea = (uint32_t)a;
    const unsigned char* const map = g_ppu_stk_map;
    if (!__builtin_expect(ea < 0xFFFF0000u, 1)) return 0;
    const uint32_t l0 = ea >> 7, l1 = (ea + len - 1u) >> 7;
    uint32_t w; memcpy(&w, map + (l0 >> 3), 4);   /* little-endian: line l0 + j is bit (l0 & 7) + j */
    return !((w >> (l0 & 7)) & ((2u << (l1 - l0)) - 1u));
}
