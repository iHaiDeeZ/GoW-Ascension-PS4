/* SPU integer ops under SPU_HELPERS2: the exact SSE4.1 forms (and AVX2's for the variable word shifts) against
 * the scalar forms they replace, bit for bit, on edge cases and random inputs. The pattern of
 * test_spu_helpers2.c: one file, compiled three times (the header can be included once per TU):
 *   clang <flags> -DINT_SIDE=1 -DSPU_HELPERS2 -c test_spu_int_sse.c -o int_on.o
 *   clang <flags> -DINT_SIDE=0                -c test_spu_int_sse.c -o int_off.o
 *   clang <flags> -DINT_MAIN test_spu_int_sse.c int_on.o int_off.o -o test_spu_int_sse
 * flags: -O2 -msse4.1 (the PS4's set: SSE forms only) or -march=znver2 (the PS5's: the AVX2 shifts too),
 *   -DSPU_LS_NO_HOOKS -I<ps3kit>/runtime/spu -I<ps3kit>/include
 * Usage: test_spu_int_sse [millions of random vectors per op, default 2]. Exit code 0 = no difference. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INT_OPS(X)                                                                                         \
    X(a, B) X(sf, B) X(ceq, B) X(cgt, B) X(clgt, B) X(and, B) X(or, B) X(xor, B) X(nand, B) X(nor, B)      \
    X(andc, B) X(orc, B) X(eqv, B) X(absdb, B) X(avgb, B) X(ceqb, B) X(cgtb, B) X(clgtb, B) X(ceqh, B)    \
    X(cgth, B) X(clgth, B) X(ah, B) X(sfh, B) X(mpyhh, B) X(mpys, B) X(cg, B) X(bg, B)                    \
    X(shl, S) X(rot, S) X(rotm, S) X(rotma, S)                                                             \
    X(ai, J) X(sfi, J) X(andi, J) X(ori, J) X(xori, J) X(ceqi, J) X(cgti, J) X(clgti, J) X(andhi, J)      \
    X(andbi, J) X(ceqbi, J) X(cgtbi, J) X(clgtbi, J) X(ceqhi, J) X(cgthi, J) X(clgthi, J) X(ahi, J)        \
    X(sfhi, J) X(mpyi, J) X(mpyui, J) X(iohl, J)                                                           \
    X(shli, I) X(rotmi, I) X(rotmhi, I) X(rothmi, I) X(rothi, I) X(roti, I) X(rotmahi, I) X(rotmai, I)    \
    X(mpya, C) X(addx, C) X(sfx, C) X(cgx, C) X(bgx, C)

#if defined(INT_SIDE)
#include "spu_helpers.h"
#if INT_SIDE
#  define INT_NAME(op) on_##op
#  if !SPU_H2
#    error "SPU_HELPERS2 did not take effect (needs SSE4.1)"
#  endif
#else
#  define INT_NAME(op) off_##op
#endif
#define INT_B(op) void INT_NAME(op)(const u128* a, const u128* b, int i, u128* r) { (void)i; *r = spu_##op(*a, *b); }
#define INT_S(op) INT_B(op)
#define INT_I(op) void INT_NAME(op)(const u128* a, const u128* b, int i, u128* r) { (void)b; *r = spu_##op(*a, i); }
#define INT_J(op) INT_I(op)
#define INT_C(op) void INT_NAME(op)(const u128* a, const u128* b, int i, u128* r) { (void)i; u128 c;              \
    c._u32[0] = b->_u32[3] ^ (uint32_t)i; c._u32[1] = b->_u32[0]; c._u32[2] = b->_u32[1]; c._u32[3] = b->_u32[2]; \
    *r = spu_##op(*a, *b, c); }
#define INT_DEF(op, kind) INT_##kind(op)
INT_OPS(INT_DEF)

#elif defined(INT_MAIN)
typedef struct { _Alignas(16) uint32_t w[4]; } q;
typedef void (*int_fn)(const q*, const q*, int, q*);
#define INT_DECL(op, kind) void on_##op(const q*, const q*, int, q*); void off_##op(const q*, const q*, int, q*);
INT_OPS(INT_DECL)
typedef struct { const char* name; int_fn on, off; char kind; } int_op;
#define INT_ENT(op, kind) { #op, on_##op, off_##op, #kind[0] },
static const int_op k_ops[] = { INT_OPS(INT_ENT) };

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static uint32_t word(void)
{
    static const uint32_t k[] = { 0, 1, 2, 3, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0x8001, 0xFFFF, 0x10000,
                                  0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFF, 0xFFFFFFFE, 0x7F7F7F7F, 0x80808080,
                                  0xFF00FF00, 0x00FF00FF, 0x7FFF8000, 0x80007FFF, 0xFFFF0000, 0x0000FFFF };
    switch (rnd() % 8) {
    case 0: case 1: return k[rnd() % (sizeof k / sizeof k[0])];
    case 2: return rnd() & 0xFF;
    case 3: return (uint32_t)((int32_t)(rnd() & 0xFFFF) - 0x8000);
    case 4: return rnd() >> (rnd() & 31);
    case 5: return ~(rnd() >> (rnd() & 31));
    default: return rnd() ^ (rnd() << 16);
    }
}
static void fill(q* v) { for (int i = 0; i < 4; i++) v->w[i] = word(); }

int main(int argc, char** argv)
{
    const long long n = (argc > 1 ? atoll(argv[1]) : 2) * 1000000ll;
    int bad_ops = 0;
    for (size_t o = 0; o < sizeof k_ops / sizeof k_ops[0]; o++) {
        const int_op* op = &k_ops[o];
        long long diffs = 0, runs = 0;
        q a, b, r1, r2;
        for (long long t = 0; t < n; t++) {
            fill(&a); fill(&b);
            int imm = 0;
            if (op->kind == 'I') {          /* i7: every value swept first, then random */
                imm = (int)(t & 0x7F) - 64;
                if (t & 0x10000) imm = (int)(rnd() & 0x7F) - 64;
            } else if (op->kind == 'J') {   /* the lifter's i10/i16 immediates, and any int */
                switch (t & 3) {
                case 0: imm = (int)(t >> 2 & 0x3FF) - 512; break;
                case 1: imm = (int)(int16_t)rnd(); break;
                case 2: imm = (int)(rnd() & 0xFFFF); break;
                default: imm = (int)word(); break;
                }
            } else if (op->kind == 'S') {   /* shift counts 0..127 in every word, swept */
                for (int w = 0; w < 4; w++) b.w[w] = (t & 1) ? (uint32_t)((t >> 1) + w * 37) & 0x7F : b.w[w];
            }
            op->on(&a, &b, imm, &r1);
            op->off(&a, &b, imm, &r2);
            runs++;
            if (memcmp(&r1, &r2, sizeof r1)) {
                if (diffs < 5)
                    printf("  %s a=%08X %08X %08X %08X b=%08X %08X %08X %08X i=%d: new %08X %08X %08X %08X old %08X %08X %08X %08X\n",
                           op->name, a.w[0], a.w[1], a.w[2], a.w[3], b.w[0], b.w[1], b.w[2], b.w[3], imm,
                           r1.w[0], r1.w[1], r1.w[2], r1.w[3], r2.w[0], r2.w[1], r2.w[2], r2.w[3]);
                diffs++;
            }
        }
        printf("%-8s %lld vectors, %lld differences\n", op->name, runs, diffs);
        if (diffs) bad_ops++;
    }
    printf("%s\n", bad_ops ? "DIFFERENCES FOUND" : "all identical");
    return bad_ops ? 1 : 0;
}
#endif
