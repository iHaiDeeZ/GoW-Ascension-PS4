/* PS4 v00.22: ppu_vmx.h's four-lane float ops (vmaddfp/vnmsubfp without FMA: round-to-odd; vaddfp, vsubfp, vrefp,
 * vrsqrtefp, vcfsx, the compares: now built without FMA too) against the byte loops (the _ref forms, libm's fmaf),
 * bit for bit, with NJ on and off, on random words and special ones (zeros, denormals, Inf, NaNs, FLT_MAX, and
 * near-cancelling and near-midpoint multiply-adds).
 *   clang-22 -O2 -march=btver2 -mno-sse4a -ffp-contract=off test_vmx_simd.c -I.. -lm && ./a.out   (and -march=x86-64-v3) */
#include <stdio.h>
#include <stdlib.h>
#include "ppu_vmx.h"

static uint64_t s = 0x2545F4914F6CDD1Dull;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static uint32_t special(void)
{
    static const uint32_t sp[] = {0, 0x80000000u, 1, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x7F7FFFFFu,
                                  0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00001u, 0x7F800001u,
                                  0x3F800000u, 0xBF800000u, 0x33800000u, 0x4B000000u};
    return sp[rnd() % (sizeof sp / sizeof sp[0])];
}
static uint32_t word(void)
{
    switch (rnd() % 6) {
    case 0: return special();
    case 1: { uint32_t e = 100u + (uint32_t)(rnd() % 56u); return (uint32_t)(rnd() & 0x807FFFFFu) | e << 23; }
    default: return (uint32_t)rnd();
    }
}
static void put(uint8_t* v, int i, uint32_t w) { vmx_sw(v, i, w); }
static long checks, wrong;
static void cmp(const char* op, const uint8_t* x, const uint8_t* y, uint32_t vscr)
{
    checks++;
    if (memcmp(x, y, 16)) {
        if (wrong < 12) {
            fprintf(stderr, "WRONG %s nj=%d:", op, !!(vscr & VMX_NJ));
            for (int i = 0; i < 4; i++) fprintf(stderr, " %08x/%08x", vmx_w(x, i), vmx_w(y, i));
            fprintf(stderr, "\n");
        }
        wrong++;
    }
}
int main(int argc, char** argv)
{
    const long n = argc > 1 ? atol(argv[1]) : 4000000;
    for (long t = 0; t < n; t++) {
        uint8_t a[16], b[16], c[16], r1[16], r2[16];
        for (int i = 0; i < 4; i++) {
            const uint32_t wa = word(), wc = word();
            uint32_t wb = word();
            const int mode = (int)(rnd() % 5);
            if (mode == 4) {   /* a*c a float midpoint (a * small odd), b a tiny power of two: the sum rounds to the
                                * midpoint in double, so only round-to-odd gets the fused answer */
                const uint32_t e = 110u + (uint32_t)(rnd() % 30u);
                const uint32_t xa = (uint32_t)(rnd() & 0x807FFFFFu) | e << 23;
                const float cf = (float)(2u * (uint32_t)(rnd() % 32u) + 3u);
                const double p = (double)vmx_f(xa) * (double)cf;
                const float bf = (float)ldexp((rnd() & 1) ? p : -p, -(int)(30u + (uint32_t)(rnd() % 40u)));
                put(a, i, xa); put(b, i, vmx_u(bf)); put(c, i, vmx_u(cf));
                continue;
            }
            if (mode == 0) {   /* b near -(a*c): cancellation */
                const float p = vmx_f(wa) * vmx_f(wc);
                uint32_t u = vmx_u(p) ^ 0x80000000u;
                if ((u & 0x7F800000u) != 0x7F800000u) u += (uint32_t)((int)(rnd() % 9u) - 4);
                wb = u;
            } else if (mode == 1) {   /* a*c + b near a midpoint between two floats: the double rounding case */
                const double p = (double)vmx_f(wa) * (double)vmx_f(wc);
                const float pf = (float)p;
                const double half_ulp = (double)(nextafterf(pf, __builtin_inff()) - pf) / 2.0;
                const double target = (double)pf + half_ulp * (double)((int)(rnd() % 5u) - 2) / 2.0;
                const float bf = (float)(target - p);
                wb = vmx_u(bf);
            }
            put(a, i, wa); put(b, i, wb); put(c, i, wc);
        }
        for (int nj = 0; nj < 2; nj++) {
            const uint32_t vscr = nj ? VMX_NJ : 0;
            vmx_vmaddfp(r1, a, b, c, vscr); vmx_vmaddfp_ref(r2, a, b, c, vscr); cmp("vmaddfp", r1, r2, vscr);
            vmx_vnmsubfp(r1, a, b, c, vscr); vmx_vnmsubfp_ref(r2, a, b, c, vscr); cmp("vnmsubfp", r1, r2, vscr);
            vmx_vaddfp(r1, a, b, vscr); vmx_vaddfp_ref(r2, a, b, vscr); cmp("vaddfp", r1, r2, vscr);
            vmx_vsubfp(r1, a, b, vscr); vmx_vsubfp_ref(r2, a, b, vscr); cmp("vsubfp", r1, r2, vscr);
            vmx_vrefp(r1, b, vscr); vmx_vrefp_ref(r2, b, vscr); cmp("vrefp", r1, r2, vscr);
            vmx_vrsqrtefp(r1, b, vscr); vmx_vrsqrtefp_ref(r2, b, vscr); cmp("vrsqrtefp", r1, r2, vscr);
        }
        const unsigned u = (unsigned)(rnd() & 31);
        vmx_vcfsx(r1, b, u); vmx_vcfsx_ref(r2, b, u); cmp("vcfsx", r1, r2, 0);
        uint32_t k1, k2;
        k1 = vmx_vcmpeqfp(r1, a, b); k2 = vmx_vcmpeqfp_ref(r2, a, b); cmp("vcmpeqfp", r1, r2, 0); if (k1 != k2) wrong++;
        k1 = vmx_vcmpgefp(r1, a, b); k2 = vmx_vcmpgefp_ref(r2, a, b); cmp("vcmpgefp", r1, r2, 0); if (k1 != k2) wrong++;
        k1 = vmx_vcmpgtfp(r1, a, b); k2 = vmx_vcmpgtfp_ref(r2, a, b); cmp("vcmpgtfp", r1, r2, 0); if (k1 != k2) wrong++;
        memcpy(b, (rnd() & 1) ? a : b, 16);
        k1 = vmx_vcmpequw(r1, a, b); k2 = vmx_vcmpequw_ref(r2, a, b); cmp("vcmpequw", r1, r2, 0); if (k1 != k2) wrong++;
    }
#if defined(__FMA__)
    const char* form = "FMA instruction";
#else
    const char* form = "no FMA: round-to-odd";
#endif
    printf("ppu_vmx four-lane ops (%s) vs the byte loops: %ld checks, %ld wrong\n", form, checks, wrong);
    return wrong != 0;
}
