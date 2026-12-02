/* ../edge_lut.h: the vpermd table lookups against the gathers, for the natives' three tables, on every index in
 * every lane position and on random index vectors. run: bash host/spu/edge_gowa/tests/run_lut.sh */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "../edge_lut.h"
#include "../../edge_otavix/pl_00752710.h"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }

static int check(const char* name, const uint32_t* t, uint32_t n)
{
    int bad = 0;
    for (long k = 0; k < 2000000 && bad < 5; k++) {
        uint32_t ix[8];
        for (int i = 0; i < 8; i++) ix[i] = k < 8 * (long)n ? (uint32_t)((k / 8 + i) % n) : rnd() % n;
        const __m256i idx = _mm256_loadu_si256((const __m256i*)ix);
        g_edge_vperm = 1;
        const __m256i a = n == 32 ? edge_lut32(t, idx) : edge_lut64(t, idx);
        g_edge_vperm = 0;
        const __m256i b = n == 32 ? edge_lut32(t, idx) : edge_lut64(t, idx);
        uint32_t x[8], y[8];
        _mm256_storeu_si256((__m256i*)x, a);
        _mm256_storeu_si256((__m256i*)y, b);
        for (int i = 0; i < 8; i++)
            if (x[i] != y[i] || x[i] != t[ix[i]]) {
                printf("%s: index %u lane %d: vpermd %08X gather %08X table %08X\n", name, ix[i], i, x[i], y[i], t[ix[i]]);
                bad++;
                break;
            }
    }
    printf("%s: %s\n", name, bad ? "WRONG" : "the same as the gather on every index");
    return bad;
}

int main(void)
{
    int bad = 0;
    bad += check("spu_frest_fraction_lut[32]", spu_frest_fraction_lut, 32);
    bad += check("spu_frsqest_fraction_lut[64]", spu_frsqest_fraction_lut, 64);
    bad += check("pl752_lut[64]", pl752_lut, 64);
    return bad ? 1 : 0;
}
