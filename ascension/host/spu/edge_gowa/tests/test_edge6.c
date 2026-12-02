/* test_edge6: host/spu/edge6.c on a synthetic EDGE output buffer info, on the PC (Linux, WSL).
 * A 4 GB guest window (as the runtime's vm.h makes it), the title's ring lines 0-3 as the job finds them, an SPU
 * context per lane; checks the lines made for SPUs 4-5, the atomic hook's moves and the label hook. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "spu_context.h"

uint8_t* vm_base;
uint32_t ppu_hle_inject_base = 0x2F000000u;
uint32_t ppu_vm_size;
uint8_t g_vm_page_bitmap[65536 / 8];
/* the runtime's side (cellGcmSys.c, cellSpurs.c, spu_channels.c, rsx_live_draw.c) */
void (*g_gcm_init_hook)(void);
int (*g_gcm_label_hook)(uint32_t, uint32_t, int);
uint32_t (*g_edge6_atomic_hook)(spu_context*, uint32_t, uint32_t, uint32_t);
volatile int g_edge6_ready, g_edge6_prio = 8, g_edge6_maxcont, g_edge6_mask = 0x30;
volatile int g_edge6_on = 1;
void (*g_edge6_window_cb)(int on);
static uint32_t s_mapped_ea, s_mapped_size;
uint32_t gcm_map_extra(uint32_t ea, uint32_t size) { s_mapped_ea = ea; s_mapped_size = size; return 0x10000000u; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t rd(uint32_t ea) { const uint8_t* p = vm_base + ea; return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void wr(uint32_t ea, uint32_t v) { uint8_t* p = vm_base + ea; p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void lsw(spu_context* c, uint32_t a, uint32_t v) { c->ls[a] = v >> 24; c->ls[a + 1] = v >> 16; c->ls[a + 2] = v >> 8; c->ls[a + 3] = v; }

int main(void)
{
    /* the guest window, 4 GB aligned (vm.h's POSIX path) */
    uint8_t* raw = mmap(NULL, 0x200000000ull, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (raw == MAP_FAILED) { printf("mmap failed\n"); return 2; }
    vm_base = (uint8_t*)(((uintptr_t)raw + 0xFFFFFFFFull) & ~0xFFFFFFFFull);
    mprotect(vm_base + 0x10000000u, 0x01000000u, PROT_READ | PROT_WRITE);   /* the title's heap: the info */
    mprotect(vm_base + 0x2F000000u, 0x8000u, PROT_READ | PROT_WRITE);       /* the label window */
    setenv("EDGE6", "1", 1); setenv("EDGE6_LOG", "1", 1); setenv("EDGE6_DUMP", "1", 1);
    CHECK(g_gcm_init_hook != NULL, "no init hook");
    g_gcm_init_hook();
    CHECK(s_mapped_ea == 0x2E000000u && s_mapped_size == 0x01000000u, "mapped 0x%X 0x%X", s_mapped_ea, s_mapped_size);
    CHECK(g_edge6_atomic_hook && g_gcm_label_hook, "hooks not set");

    /* the title's info: shared line, then lines 0-3 */
    const uint32_t info = 0x10ABC000u, lw = 0x2F000000u;
    wr(info + 0, 0x16000000u); wr(info + 4, 0x06000000u); wr(info + 8, 0x16100000u); wr(info + 12, 0x16000000u);
    for (int k = 0; k < 4; k++) {
        const uint32_t l = info + 0x80 + 0x80 * k, a = 0x14257900u + 0x2C0000u * k, b = 0x15000000u + 0x40000u * k;
        wr(l + 0, a); wr(l + 4, 0x04257900u + 0x2C0000u * k); wr(l + 8, a + 0x2C0000u); wr(l + 12, a + 0x1000u);
        wr(l + 16, 1); wr(l + 20, lw + 0xC90u + 16u * k); wr(l + 24, a + 0x800u);
        wr(l + 28, lw + 0xCE0u + 16u * k); wr(l + 32, b); wr(l + 36, 0x40000u); wr(l + 40, b + 0x100u);
        wr(l + 44, b + 0x200u); wr(l + 48, 0x05000000u + 0x40000u * k); wr(l + 52, 0xDEAD0000u + k);
    }
    /* contexts on lanes 0 and 4 running an EDGE job of workload 15 */
    spu_context* c[6];
    for (int s = 0; s < 6; s++) {
        c[s] = calloc(1, sizeof(spu_context));
        c[s]->ls = c[s]->ls_store;
        c[s]->resident_ovl = 218;
        lsw(c[s], 0x1C8, (uint32_t)s); lsw(c[s], 0x1DC, 15); lsw(c[s], 0x10650, info);
    }
    /* a PM atomic while the module is resident, elsewhere: untouched */
    CHECK(g_edge6_atomic_hook(c[0], 0xD0, 0x10000080u, 0x10C00) == 0x10000080u, "PM atomic moved");
    /* lane 0's ring line: untouched, and the info is made */
    CHECK(g_edge6_atomic_hook(c[0], 0xD0, info + 0x80, 0x10C00) == info + 0x80, "lane 0 moved");
    CHECK(g_edge6_ready == (1 << 15), "ready 0x%X", g_edge6_ready);
    /* lane 4 and 5: onto our lines */
    const uint32_t l4 = g_edge6_atomic_hook(c[4], 0xD0, info + 0x280, 0x10C00);
    const uint32_t l5 = g_edge6_atomic_hook(c[5], 0xB0, info + 0x300, 0x10C00);
    CHECK(l4 == 0x2E000000u && l5 == 0x2E000080u, "lines 0x%08X 0x%08X", l4, l5);
    /* lane 4 with another lane's line EA (not its own): untouched */
    CHECK(g_edge6_atomic_hook(c[4], 0xD0, info + 0x80, 0x10C00) == info + 0x80, "lane 4, line 0: moved");
    /* a context with another module resident: untouched */
    c[4]->resident_ovl = 204;
    CHECK(g_edge6_atomic_hook(c[4], 0xD0, info + 0x280, 0x10C00) == info + 0x280, "other module moved");
    c[4]->resident_ovl = 218;
    /* our lines: rings in the region, IO offsets of their EAs, empty, labels at lane 0/1's offsets in our page */
    for (int j = 0; j < 2; j++) {
        const uint32_t l = j ? l5 : l4;
        const uint32_t a0 = rd(l), aio = rd(l + 4), a1 = rd(l + 8), acur = rd(l + 12), loc = rd(l + 16), la = rd(l + 20);
        const uint32_t cached = rd(l + 24), lb = rd(l + 28), b0 = rd(l + 32), bsz = rd(l + 36), bf = rd(l + 40);
        const uint32_t bcur = rd(l + 44), bio = rd(l + 48), spare = rd(l + 52);
        printf("SPU %d: A %08X..%08X io %08X cur %08X loc %u label %08X cached %08X | B %08X +%X fence %08X cur %08X io %08X label %08X | %08X\n",
               4 + j, a0, a1, aio, acur, loc, la, cached, b0, bsz, bf, bcur, bio, lb, spare);
        CHECK(a0 >= 0x2E000000u && a1 <= 0x2F000000u && a1 - a0 == 0x200000u, "ring A %08X..%08X", a0, a1);
        CHECK(aio == 0x10000000u + (a0 - 0x2E000000u), "ring A io");
        CHECK(acur == a0 && cached == 0 && loc == 1, "ring A state");
        CHECK((la & 0xFFF) == (0xC90u + 16u * j) && la >= 0x2E000000u && la < 0x2F000000u, "label A %08X", la);
        CHECK(rd(la) == a0, "label A value %08X", rd(la));
        CHECK(bsz == 0x40000u && bf == b0 + bsz && bcur == b0 && bio == 0x10000000u + (b0 - 0x2E000000u), "ring B");
        CHECK((lb & 0xFFF) == (0xCE0u + 16u * j) && rd(lb) == b0, "label B %08X", lb);
        CHECK(spare == 0xDEAD0000u, "spare word %08X", spare);
        /* the rings do not overlap the lines, the labels or each other */
        CHECK(a0 >= 0x2E000000u + 0x1000u + 8 * 0x1000u, "ring A over the lines/labels");
    }
    CHECK(rd(l4) + 0x200000u <= rd(l4 + 32) || rd(l4 + 32) + 0x40000u <= rd(l4), "rings overlap");
    /* labels: a release of SPU 4's ring A at lane 0's offset with a value in our ring: ours */
    const uint32_t a4 = rd(l4), la4 = rd(l4 + 20);
    CHECK(g_gcm_label_hook(0xC90u, a4 + 0x1000u, 0) == 1, "release not taken");
    CHECK(rd(la4) == a4 + 0x1000u, "our label %08X", rd(la4));
    CHECK(rd(lw + 0xC90u) == 0, "lane 0's label written");
    /* lane 0's own release (its ring's value): not ours */
    CHECK(g_gcm_label_hook(0xC90u, 0x14257900u + 0x2000u, 0) == 0, "lane 0's release taken");
    /* the end of our ring is ours too; one past is not */
    CHECK(g_gcm_label_hook(0xC90u, a4 + 0x200000u, 0) == 1, "ring end");
    CHECK(g_gcm_label_hook(0xC90u, a4 + 0x200001u, 0) == 0, "past the end");
    /* the offset must match: SPU 4's value at SPU 1's offset is not ours */
    CHECK(g_gcm_label_hook(0xCA0u, a4 + 0x10u, 0) == 0, "wrong offset taken");
    /* acquire: ours, equal 2, not yet 1 */
    const uint32_t b4 = rd(l4 + 32), lb4 = rd(l4 + 28);
    CHECK(g_gcm_label_hook(0xCE0u, b4 + 0x80u, 0) == 1, "B release");
    CHECK(rd(lb4) == b4 + 0x80u, "our B label");
    CHECK(g_gcm_label_hook(0xCE0u, b4 + 0x80u, 1) == 2, "acquire equal");
    CHECK(g_gcm_label_hook(0xCE0u, b4 + 0x100u, 1) == 1, "acquire not yet");
    CHECK(g_gcm_label_hook(0xCE0u, 0x15000000u + 0x80u, 1) == 0, "lane 0's acquire taken");
    /* the offset can come with high bits (the walker's whole register): masked */
    CHECK(g_gcm_label_hook(0x10CE0u, b4 + 0x80u, 1) == 2, "masked offset");
    /* a second workload on the same info: ready too */
    lsw(c[1], 0x1DC, 16);
    CHECK(g_edge6_atomic_hook(c[1], 0xD0, info + 0x100, 0x10C00) == info + 0x100, "lane 1 moved");
    CHECK(g_edge6_ready == ((1 << 15) | (1 << 16)), "ready 0x%X", g_edge6_ready);
    /* a second info, its lines made too */
    const uint32_t info2 = 0x10ABD000u;
    memcpy(vm_base + info2, vm_base + info, 0x280);
    for (int k = 0; k < 4; k++) wr(info2 + 0x80 + 0x80 * k + 20, lw + 0xD40u + 16u * k);
    lsw(c[2], 0x10650, info2); lsw(c[2], 0x1DC, 17);
    CHECK(g_edge6_atomic_hook(c[2], 0xD0, info2 + 0x180, 0x10C00) == info2 + 0x180, "lane 2 moved");
    CHECK(g_edge6_ready == ((1 << 15) | (1 << 16) | (1 << 17)), "ready 0x%X", g_edge6_ready);
    lsw(c[5], 0x10650, info2);
    CHECK(g_edge6_atomic_hook(c[5], 0xD0, info2 + 0x300, 0x10C00) == 0x2E000180u, "info 2 lane 5 line 0x%08X",
          g_edge6_atomic_hook(c[5], 0xD0, info2 + 0x300, 0x10C00));
    /* a bad info (a label that is no RSX label): refused, said once, nothing moved */
    const uint32_t info3 = 0x10ABE000u;
    memcpy(vm_base + info3, vm_base + info, 0x280);
    wr(info3 + 0x80 + 20, 0x12345670u);
    lsw(c[3], 0x10650, info3); lsw(c[3], 0x1DC, 15);
    CHECK(g_edge6_atomic_hook(c[3], 0xD0, info3 + 0x200, 0x10C00) == info3 + 0x200, "lane 3 moved");
    lsw(c[4], 0x10650, info3);
    CHECK(g_edge6_atomic_hook(c[4], 0xD0, info3 + 0x280, 0x10C00) == info3 + 0x280, "bad info moved");
    /* ... and its workload (15) is off SPUs 4-5 for good, even with its good info again */
    CHECK(g_edge6_ready == ((1 << 16) | (1 << 17)), "ready after a bad info 0x%X", g_edge6_ready);
    lsw(c[3], 0x10650, info);
    CHECK(g_edge6_atomic_hook(c[3], 0xD0, info + 0x200, 0x10C00) == info + 0x200, "lane 3 moved");
    CHECK(g_edge6_ready == ((1 << 16) | (1 << 17)), "ready again 0x%X", g_edge6_ready);
    /* SPU 4 with the good info still gets its line (a job SPURS started there before) */
    lsw(c[4], 0x10650, info);
    CHECK(g_edge6_atomic_hook(c[4], 0xD0, info + 0x280, 0x10C00) == 0x2E000000u, "lane 4 line after the ban");
    /* an info whose SPU 0 ring A is in RSX local memory: refused */
    const uint32_t info4 = 0x10ABF000u;
    memcpy(vm_base + info4, vm_base + info, 0x280);
    wr(info4 + 0x80 + 0, 0xC0100000u); wr(info4 + 0x80 + 4, 0x00100000u); wr(info4 + 0x80 + 8, 0xC03C0000u);
    wr(info4 + 0x80 + 12, 0xC0101000u);
    lsw(c[0], 0x10650, info4); lsw(c[0], 0x1DC, 20);
    CHECK(g_edge6_atomic_hook(c[0], 0xD0, info4 + 0x80, 0x10C00) == info4 + 0x80, "lane 0 moved (info 4)");
    lsw(c[5], 0x10650, info4);
    CHECK(g_edge6_atomic_hook(c[5], 0xD0, info4 + 0x300, 0x10C00) == info4 + 0x300, "local-memory info moved");
    CHECK(g_edge6_ready == ((1 << 16) | (1 << 17)), "ready (info 4) 0x%X", g_edge6_ready);
    /* three more good infos: the third made, the fourth with a smaller ring A, the fifth refused (no room) */
    const uint32_t info5 = 0x10AC0000u, info6 = 0x10AC1000u, info7 = 0x10AC2000u;
    const uint32_t infos[3] = { info5, info6, info7 };
    uint32_t lines4[3];
    for (int i = 0; i < 3; i++) {
        memcpy(vm_base + infos[i], vm_base + info, 0x280);
        lsw(c[1], 0x10650, infos[i]); lsw(c[1], 0x1DC, 21 + i);
        CHECK(g_edge6_atomic_hook(c[1], 0xD0, infos[i] + 0x100, 0x10C00) == infos[i] + 0x100, "lane 1 moved (%d)", i);
        lsw(c[4], 0x10650, infos[i]);
        lines4[i] = g_edge6_atomic_hook(c[4], 0xD0, infos[i] + 0x280, 0x10C00);
    }
    CHECK(lines4[0] == 0x2E000200u && rd(lines4[0] + 8) - rd(lines4[0]) == 0x200000u, "info 5: line %08X ring A %X",
          lines4[0], rd(lines4[0] + 8) - rd(lines4[0]));
    CHECK(lines4[1] == 0x2E000300u && rd(lines4[1] + 8) - rd(lines4[1]) == 0x80000u, "info 6: line %08X ring A %X",
          lines4[1], rd(lines4[1] + 8) - rd(lines4[1]));
    CHECK(rd(lines4[1] + 8) <= 0x2F000000u && rd(lines4[1] + 40) <= 0x2F000000u, "info 6: rings past the region");
    CHECK(lines4[2] == info7 + 0x280u, "info 7 (no room): line %08X", lines4[2]);
    /* the last made rings' labels work */
    const uint32_t a6 = rd(lines4[1]);
    CHECK(g_gcm_label_hook(0xC90u, a6 + 0x80u, 0) == 1 && rd(rd(lines4[1] + 20)) == a6 + 0x80u, "info 6 label");
    if (g_edge6_window_cb) g_edge6_window_cb(1);
    printf("%s (%d failures)\n", fails ? "FAILED" : "all passed", fails);
    return fails != 0;
}
