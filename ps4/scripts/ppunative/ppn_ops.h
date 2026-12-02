/* ppn_ops.h -- SIMD forms of the lifted VMX byte loops (ppunative). Each gives exactly the bytes its loop gave.
 * Vector registers are held as raw big-endian guest bytes (ppu_vmx.h), byte i of the register = byte i in memory. */
#ifndef PPN_OPS_H
#define PPN_OPS_H
#include <immintrin.h>
#include <stdint.h>
#include <string.h>

#define PPN_INL static inline __attribute__((always_inline))

/* vperm: d[i] = (c[i] & 0x1F) < 16 ? a[c[i] & 15] : b[c[i] & 15] */
PPN_INL void ppn_vperm(void* d, const void* a, const void* b, const void* c)
{
    const __m128i A = _mm_loadu_si128((const __m128i*)a), B = _mm_loadu_si128((const __m128i*)b);
    const __m128i C = _mm_loadu_si128((const __m128i*)c);
    const __m128i idx = _mm_and_si128(C, _mm_set1_epi8(0x0F));
    const __m128i useb = _mm_cmpeq_epi8(_mm_and_si128(C, _mm_set1_epi8(0x10)), _mm_set1_epi8(0x10));
    _mm_storeu_si128((__m128i*)d, _mm_blendv_epi8(_mm_shuffle_epi8(A, idx), _mm_shuffle_epi8(B, idx), useb));
}

/* lvlx: d[i] = sh + i < 16 ? m[sh + i] : 0, m = the quadword holding ea (read raw from vm_base, as the loop) */
PPN_INL void ppn_lvlx(void* d, uint64_t ea)
{
    const uint32_t sh = (uint32_t)(ea & 0xF);
    const __m128i q = _mm_loadu_si128((const __m128i*)(vm_base + (uint32_t)(ea & ~0xFULL)));
    __m128i idx = _mm_add_epi8(_mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15), _mm_set1_epi8((char)sh));
    idx = _mm_or_si128(idx, _mm_cmpgt_epi8(idx, _mm_set1_epi8(15)));   /* past the quadword: high bit -> 0 */
    _mm_storeu_si128((__m128i*)d, _mm_shuffle_epi8(q, idx));
}

/* lvrx: d[i] = i >= 16 - sh ? m[i - (16 - sh)] : 0 */
PPN_INL void ppn_lvrx(void* d, uint64_t ea)
{
    const uint32_t sh = (uint32_t)(ea & 0xF);
    if (!sh) { _mm_storeu_si128((__m128i*)d, _mm_setzero_si128()); return; }   /* the loop reads nothing then */
    const __m128i q = _mm_loadu_si128((const __m128i*)(vm_base + (uint32_t)(ea & ~0xFULL)));
    /* i + sh - 16: negative (high bit set) -> 0 */
    const __m128i idx = _mm_add_epi8(_mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15),
                                     _mm_set1_epi8((char)((int)sh - 16)));
    _mm_storeu_si128((__m128i*)d, _mm_shuffle_epi8(q, idx));
}

#endif
