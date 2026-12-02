/* PS4 v00.22: LD_TEX_HASH2's SSE2 form against its scalar reference (and AVX2 where the CPU has it): every size
 * 0..4200 at several alignments, random data. The block is rsx_live_draw.c's own, extracted by run_tex_hash2.sh. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
#include <immintrin.h>
static int IsProcessorFeaturePresent(int f) { (void)f; return 1; }
#include "th2_block.inc"
static u64 rng_s = 0x123456789ABCDEFull;
static u64 rnd(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 7; rng_s ^= rng_s << 17; return rng_s; }
int main(void)
{
    static u8 buf[8192 + 64];
    long checks = 0, wrong = 0;
    for (int round = 0; round < 20; round++) {
        for (size_t i = 0; i < sizeof buf; i++) buf[i] = (u8)rnd();
        for (u32 span = 0; span <= 4200; span++) {
            const u8* p = buf + (round % 16);
            const u64 r = ld_th2_hash_scalar(p, span), s = ld_th2_hash_sse2(p, span);
            checks++;
            if (r != s) { if (wrong < 10) fprintf(stderr, "WRONG span %u: scalar %016llx sse2 %016llx\n", span, (unsigned long long)r, (unsigned long long)s); wrong++; }
#if defined(__AVX2__)
            const u64 a = ld_th2_hash_avx2(p, span);
            checks++;
            if (r != a) wrong++;
#endif
        }
    }
    printf("LD_TEX_HASH2 SSE2 (and AVX2) vs scalar: %ld checks, %ld wrong\n", checks, wrong);
    return wrong != 0;
}
