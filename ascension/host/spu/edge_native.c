/* The runtime side of the native EDGE hooks (edge_hook.h; tools/edge_hooks.py puts them in the lifted source): the
 * switch, the counts, check mode and the lab's "edge" command. */
#include "edge_hook.h"

int g_edge_mode = -1;
/* v00.27: the natives' fast paths (fn_000073E0_lights.h: the same results without the exact ops' clamps when
 * a call's inputs are all finite); GOWA_EDGE_FAST=0 or the lab's "edge fast 0": the exact paths only */
int g_edge_fast = 1;
uint64_t g_edge_off[EDGE_HOOK_MAX / 64];
__attribute__((aligned(64))) edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];

static const char* s_names[EDGE_HOOK_MAX];
static int s_count;
static unsigned s_every = 1;
static int s_init;   /* 0 not yet, 1 being read, 2 read */

void edge_hook_name(int id, const char* name)
{
    if (id < 0 || id >= EDGE_HOOK_MAX)
        return;
    s_names[id] = name;
    if (id >= s_count)
        s_count = id + 1;
}

static const char* hook_name(int id) { return (id >= 0 && id < s_count && s_names[id]) ? s_names[id] : "?"; }

static int any_off(void)
{
    for (int i = 0; i < EDGE_HOOK_MAX / 64; i++)
        if (g_edge_off[i])
            return 1;
    return 0;
}

/* "73E0,D640/D92C": the hooks whose names start with one of these (or "all"), as bits in m */
static void hooks_named(const char* list, uint64_t* m)
{
    for (int i = 0; i < EDGE_HOOK_MAX / 64; i++)
        m[i] = 0;
    while (list && *list) {
        const char* end = strchr(list, ',');
        const size_t n = end ? (size_t)(end - list) : strlen(list);
        for (int id = 0; id < s_count; id++)
            if ((n == 3 && !strncmp(list, "all", 3)) || (n && !strncmp(hook_name(id), list, n)))
                m[id >> 6] |= 1ull << (id & 63);
        list = end ? end + 1 : NULL;
    }
}

static void edge_init(void)
{
    int mode = 1;
    const char* e = getenv("GOWA_EDGE");
    if (e && *e)
        mode = !strcmp(e, "check") ? 2 : atoi(e);
    if (mode < 0 || mode > 2)
        mode = 1;
#if !EDGE_NATIVE_CHECK
    if (mode == 2) {
        printf("[edge] GOWA_EDGE=2: the comparison is in the check build only (EDGE_NATIVE_CHECK=1); natives on\n");
        mode = 1;
    }
#endif
    const char* every = getenv("GOWA_EDGE_CHECK_EVERY");
    if (every && atoi(every) > 0)
        s_every = (unsigned)atoi(every);
    hooks_named(getenv("GOWA_EDGE_OFF"), g_edge_off);
    const char* fast = getenv("GOWA_EDGE_FAST");
    if (fast && *fast)
        __atomic_store_n(&g_edge_fast, atoi(fast) != 0, __ATOMIC_RELEASE);
    const char* fp = getenv("SPU_FAST_FP");
    if (fp && fp[0] == '0' && mode) {
        printf("[edge] SPU_FAST_FP=0: the native EDGE loops count on the SPU float mode; off\n");
        mode = 0;
    }
    printf("[edge] native EDGE hooks: %d (otavix010's natives); GOWA_EDGE=%d (1 on, 0 off, 2 check every %u), "
           "GOWA_EDGE_FAST=%d%s%s\n", s_count, mode, s_every, g_edge_fast, any_off() ? "; GOWA_EDGE_OFF=" : "",
           any_off() ? getenv("GOWA_EDGE_OFF") : "");
    fflush(stdout);
    __atomic_store_n(&g_edge_mode, mode, __ATOMIC_RELEASE);
}

#if EDGE_NATIVE_CHECK
/* ---- check mode (the check build only) ---- */
typedef struct edge_chk {
    int id, k;                /* the hook whose native's result waits for the lifted code (-1: none), its exit */
    uint64_t w[2];            /* the registers the native changed */
    u128 g0[128], gn[128];    /* the registers before, and as the native left them */
    uint8_t* ls0;             /* the local store before, */
    uint8_t* lsn;             /* and as the native left it */
} edge_chk;

static SPU_THREAD_LOCAL edge_chk* t_chk;

static edge_chk* chk(void)
{
    edge_chk* c = t_chk;
    if (!c) {
        c = (edge_chk*)calloc(1, sizeof *c);
        if (!c)
            return NULL;
        c->ls0 = (uint8_t*)malloc(SPU_LS_SIZE);
        c->lsn = (uint8_t*)malloc(SPU_LS_SIZE);
        if (!c->ls0 || !c->lsn) {
            free(c->ls0); free(c->lsn); free(c);
            return NULL;
        }
        c->id = -1;
        t_chk = c;
    }
    return c;
}

static int reg_eq(const u128* a, const u128* b) { return !memcmp(a, b, sizeof *a); }

static void put_reg(const char* what, const u128* r)
{
    printf(" %s %08X %08X %08X %08X", what, r->_u32[0], r->_u32[1], r->_u32[2], r->_u32[3]);
}

static void put_line(const char* what, const uint8_t* p)
{
    printf(" %s", what);
    for (int i = 0; i < 16; i++)
        printf("%s%02X", (i && !(i & 3)) ? " " : "", p[i]);
}

/* The lifted code (ctx) against what the native made (c): registers in `regs` (NULL: all), the whole local store. */
static void compare(int id, edge_chk* c, spu_context* ctx, int k, const uint64_t* regs)
{
    edge_hook_stat* s = &g_edge_stat[id];
    s->checked++;
    int bad = 0;
    if (k != c->k) {
        s->bad_k++;
        bad = 1;
    }
    uint64_t rd[2] = { 0, 0 };
    for (int i = 0; i < 128; i++)
        if ((!regs || (regs[i >> 6] >> (i & 63) & 1u)) && !reg_eq(&ctx->gpr[i], &c->gn[i]))
            rd[i >> 6] |= 1ull << (i & 63);
    s->regs_or[0] |= rd[0];
    s->regs_or[1] |= rd[1];
    uint32_t lines = 0, first = ~0u;
    if (memcmp(ctx->ls, c->lsn, SPU_LS_SIZE))
        for (uint32_t a = 0; a < SPU_LS_SIZE; a += 16)
            if (memcmp(ctx->ls + a, c->lsn + a, 16)) {
                if (first == ~0u)
                    first = a;
                lines++;
            }
    if (lines) {
        s->bad_ls++;
        s->ls_lines += lines;
        bad = 1;
    }
    if (!bad)
        s->ok++;
    if ((bad || rd[0] || rd[1]) && s->reported < 6) {
        s->reported++;
        printf("[edge-check] %s: exit lifted %d native %d; %u local-store lines differ", hook_name(id), k, c->k, lines);
        if (lines) {
            printf(", the first at 0x%05X:", first);
            put_line("lifted", ctx->ls + first);
            put_line("native", c->lsn + first);
        }
        int shown = 0;
        for (int i = 0; i < 128 && shown < 8; i++)
            if (rd[i >> 6] >> (i & 63) & 1u) {
                printf("\n[edge-check]   r%d", i);
                put_reg("lifted", &ctx->gpr[i]);
                put_reg("native", &c->gn[i]);
                put_reg("before", &c->g0[i]);
                shown++;
            }
        printf("\n");
        fflush(stdout);
    }
}

static int check_pre(int id, edge_native_fn fn, spu_context* ctx)
{
    edge_hook_stat* s = &g_edge_stat[id];
    if (EDGE_OFF(id))
        return 0;
    const uint64_t n = s->calls++;
    if (s_every > 1 && n % s_every)
        return 0;
    edge_chk* c = chk();
    if (!c)
        return 0;
    if (c->id >= 0) {   /* the lifted code never got to the last one's comparison point (an interrupt exit, a switch) */
        g_edge_stat[c->id].lost++;
        c->id = -1;
    }
    memcpy(c->g0, ctx->gpr, sizeof c->g0);
    memcpy(c->ls0, ctx->ls, SPU_LS_SIZE);
    const int r = fn(ctx);
    if (!r) {
        s->declined++;
        if (memcmp(ctx->gpr, c->g0, sizeof c->g0) || memcmp(ctx->ls, c->ls0, SPU_LS_SIZE)) {
            s->dirty++;
            if (s->reported < 6) {
                s->reported++;
                printf("[edge-check] %s: the native returned 0 but changed the state (put back)\n", hook_name(id));
                fflush(stdout);
            }
            memcpy(ctx->gpr, c->g0, sizeof c->g0);
            memcpy(ctx->ls, c->ls0, SPU_LS_SIZE);
        }
        return 0;
    }
    s->done++;
    memcpy(c->gn, ctx->gpr, sizeof c->gn);
    memcpy(c->lsn, ctx->ls, SPU_LS_SIZE);
    c->w[0] = c->w[1] = 0;
    for (int i = 0; i < 128; i++)
        if (!reg_eq(&c->gn[i], &c->g0[i]))
            c->w[i >> 6] |= 1ull << (i & 63);
    memcpy(ctx->gpr, c->g0, sizeof c->g0);
    memcpy(ctx->ls, c->ls0, SPU_LS_SIZE);
    c->id = id;
    c->k = r;
    return 0;   /* the lifted code runs; its comparison point compares */
}
#endif

int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx)
{
    int mode = __atomic_load_n(&g_edge_mode, __ATOMIC_ACQUIRE);
    if (mode < 0) {
        int z = 0;
        if (!__atomic_compare_exchange_n(&s_init, &z, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return 0;   /* another thread is reading the settings: the lifted code this once */
        edge_init();
        __atomic_store_n(&s_init, 2, __ATOMIC_RELEASE);
        mode = g_edge_mode;
    }
    if (mode == 1)
        return edge_hook(id, fn, ctx);
#if EDGE_NATIVE_CHECK
    if (mode == 2)
        return check_pre(id, fn, ctx);
#endif
    return 0;
}

#if EDGE_NATIVE_CHECK
void edge_check_at(int id, int k, spu_context* ctx)
{
    edge_chk* c = t_chk;
    if (!c || c->id != id)
        return;
    c->id = -1;
    compare(id, c, ctx, k, NULL);
}

void edge_check_match(int id, spu_context* ctx)
{
    edge_chk* c = t_chk;
    if (!c || c->id != id)
        return;
    for (int i = 0; i < 128; i++)
        if ((c->w[i >> 6] >> (i & 63) & 1u) && !reg_eq(&ctx->gpr[i], &c->gn[i]))
            return;   /* not this pass yet */
    c->id = -1;
    compare(id, c, ctx, c->k, c->w);   /* the loop's temporaries are the last pass's: only what the native changed */
}

void edge_check_miss(int id, spu_context* ctx)
{
    edge_chk* c = t_chk;
    if (!c || c->id != id)
        return;
    c->id = -1;
    edge_hook_stat* s = &g_edge_stat[id];
    s->checked++;
    s->nomatch++;
    if (s->reported < 6) {
        s->reported++;
        printf("[edge-check] %s: the lifted loop ended without reaching the native's registers", hook_name(id));
        int shown = 0;
        for (int i = 0; i < 128 && shown < 6; i++)
            if (c->w[i >> 6] >> (i & 63) & 1u) {
                printf("\n[edge-check]   r%d", i);
                put_reg("lifted", &ctx->gpr[i]);
                put_reg("native", &c->gn[i]);
                put_reg("before", &c->g0[i]);
                shown++;
            }
        printf("\n");
        fflush(stdout);
    }
}
#endif

/* ---- the lab's "edge" ----
 *   edge                       the hooks and their counts
 *   edge on | off | check [n]  the mode (check: every n-th call of a hook)
 *   edge disable <names>       these hooks off (names or their starts, comma-separated; "all")
 *   edge enable <names>        on again
 *   edge reset                 the counts to zero */
void edge_native_lab(const char* arg, char* out, size_t size)
{
    size_t o = 0;
#define EDGE_OUT(...) do { if (o < size) { const int w_ = snprintf(out + o, size - o, __VA_ARGS__); if (w_ > 0) o += (size_t)w_; } } while (0)
    out[0] = 0;
    if (!arg)
        arg = "";
    if (!strncmp(arg, "hle", 3)) {   /* EDGE_HLE, the merged job (edge_hle.c): "edge hle [on|off]" */
        extern void edge_hle_lab(const char* arg, char* out, size_t size) __attribute__((weak));
        if (edge_hle_lab) edge_hle_lab(arg + 3, out, size);
        else snprintf(out, size, "edge hle: not in this build\n");
        return;
    }
    if (!strncmp(arg, "on", 2) || !strncmp(arg, "off", 3) || !strncmp(arg, "check", 5)) {
        if (s_init != 2) {   /* settle the settings first, so the env does not overwrite this later */
            int z = 0;
            if (__atomic_compare_exchange_n(&s_init, &z, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                edge_init();
                __atomic_store_n(&s_init, 2, __ATOMIC_RELEASE);
            }
        }
        if (arg[0] == 'c') {
#if EDGE_NATIVE_CHECK
            const int n = atoi(arg + 5);
            s_every = n > 0 ? (unsigned)n : 1u;
            __atomic_store_n(&g_edge_mode, 2, __ATOMIC_RELEASE);
#else
            EDGE_OUT("edge: no comparison in this build (the check build: EDGE_NATIVE_CHECK=1)\n");
#endif
        } else {
            __atomic_store_n(&g_edge_mode, arg[1] == 'n' ? 1 : 0, __ATOMIC_RELEASE);
        }
        printf("[edge] lab: %s\n", arg);
        fflush(stdout);
    } else if (!strncmp(arg, "disable ", 8)) {
        uint64_t m[EDGE_HOOK_MAX / 64];
        hooks_named(arg + 8, m);
        for (int i = 0; i < EDGE_HOOK_MAX / 64; i++)
            g_edge_off[i] |= m[i];
    } else if (!strncmp(arg, "enable ", 7)) {
        uint64_t m[EDGE_HOOK_MAX / 64];
        hooks_named(arg + 7, m);
        for (int i = 0; i < EDGE_HOOK_MAX / 64; i++)
            g_edge_off[i] &= ~m[i];
    } else if (!strncmp(arg, "fast", 4)) {   /* edge fast 0|1: the natives' fast paths (v00.27) */
        if (arg[4] == ' ')
            __atomic_store_n(&g_edge_fast, atoi(arg + 5) != 0, __ATOMIC_RELEASE);
        printf("[edge] lab: fast paths %s\n", g_edge_fast ? "on" : "off");
        fflush(stdout);
    } else if (!strncmp(arg, "reset", 5)) {
        for (int i = 0; i < EDGE_HOOK_MAX; i++)
            memset((void*)&g_edge_stat[i], 0, sizeof g_edge_stat[i]);
    }
#if !EDGE_NATIVE_CHECK
    EDGE_OUT("edge: mode %d (1 on, 0 off), fast paths %d, %d hooks:", g_edge_mode, g_edge_fast, s_count);
    for (int id = 0; id < s_count; id++)
        EDGE_OUT(" %s%s", hook_name(id), EDGE_OFF(id) ? " (off)" : "");
    EDGE_OUT("\n");
#else
    EDGE_OUT("edge: mode %d (1 on, 0 off, 2 check every %u), %d hooks\n", g_edge_mode, s_every, s_count);
    EDGE_OUT("  id name          state       calls        done    declined | checked     ok bad-ls bad-exit nomatch lost dirty  registers that differed\n");
    for (int id = 0; id < s_count; id++) {
        const edge_hook_stat* s = &g_edge_stat[id];
        EDGE_OUT("  %2d %-13s %-5s %11llu %11llu %11llu | %7llu %6llu %6llu %8llu %7llu %4llu %5llu ", id, hook_name(id),
                 EDGE_OFF(id) ? "off" : "on", (unsigned long long)s->calls, (unsigned long long)s->done,
                 (unsigned long long)s->declined, (unsigned long long)s->checked, (unsigned long long)s->ok,
                 (unsigned long long)s->bad_ls, (unsigned long long)s->bad_k, (unsigned long long)s->nomatch,
                 (unsigned long long)s->lost, (unsigned long long)s->dirty);
        int any = 0;
        for (int i = 0; i < 128; i++)
            if (s->regs_or[i >> 6] >> (i & 63) & 1u) {
                EDGE_OUT("%sr%d", any ? "," : "", i);
                any = 1;
            }
        EDGE_OUT("%s\n", any ? "" : "-");
    }
#endif
#undef EDGE_OUT
}
