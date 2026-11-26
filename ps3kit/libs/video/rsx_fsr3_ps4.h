/* The PS4 (PS3RECOMP_VKD3D): no AMD FSR 3 (its DLLs are Windows-only). Written from rsx_fsr3.h by the
 * port's tools: the same s_fsr3 state the renderer and the in-game menu read (AMD's types as void*), the
 * portable helpers, and every FSR 3 entry point as "not available". Do not edit by hand. */
#ifndef RSX_FSR3_H
#define RSX_FSR3_H
#include <stdbool.h>
#include <wchar.h>
#include <wctype.h>

#define FSR3_LISTS 3
static struct {
    int want;                     /* FSR3_FG=1 asked for */
    int on;                       /* proxy + context made */
    HMODULE dll;
    void *Create, *Destroy, *Configure;
    void *Query, *Dispatch;
    void *sc_ctx, *fg_ctx;
    void* proxy;
    ID3D12Device* dev; ID3D12CommandQueue* q;
    ID3D12CommandAllocator* alloc[FSR3_LISTS]; ID3D12GraphicsCommandList* list;
    ID3D12Fence* fence; HANDLE ev; unsigned long long fv[FSR3_LISTS], fnext; unsigned ai;
    ID3D12Resource* depth; ID3D12Resource* mv;     /* R32_FLOAT (inverted: 0 = far), R16G16_FLOAT pixels */
    unsigned w, h;                                 /* display = render size (af-0) */
    unsigned long long frame_id, last_us, win_us;
    int was_enabled;
    unsigned win_game, win_gen, win_off, fails;
    /* af-1: the scene's camera and depth, taken at the frame's first depth-EQUAL colour draw (the pre-pass has laid
     * the whole depth by then, and the EQUAL pass writes none): FSR3_FG_CAMERA (default 1 with FSR3_FG). */
    int cam_on;                   /* -1 unread */
    int have;                     /* this frame has a scene camera + depth */
    double m[16], mprev[16];      /* clip = M * world (row-major M[r*4+c]); columns are c264..c267 */
    int have_prev;
    float s[3], t[3];             /* the guest viewport (window = ndc * s + t) */
    float hx, hy;                 /* host pixels per guest viewport pixel */
    unsigned dw, dh;              /* the depth copy's size (host pixels) */
    ID3D12Resource* rawdepth;     /* the depth snapshot's copy, R32_FLOAT, NON_PIXEL_SHADER_RESOURCE */
    ID3D12RootSignature* rs; ID3D12PipelineState* pso; ID3D12DescriptorHeap* heap;
    int cs_failed;
    unsigned win_scene, resets;
    float near_, far_, fovy, pos[3], up[3], right[3], fwd[3];
    /* af-3: moving objects from the title's own motion-blur velocity draws (FSR3_OBJECTS=1, needs motion blur on):
     * their vertex programs read the previous frame's position (v7) through c335..c338; each such draw is drawn a
     * second time, unstretched and unclamped (c467.x = 0, c466.z = huge in a copy of its constants), into vel, a float
     * target cleared to FSR3_VEL_NONE where nothing moved. Its texcoord 0 = (cur - prev ndc) * c466.y + c466.y. */
    int obj_on;
    ID3D12Resource* vel; ID3D12DescriptorHeap* vel_rtv; unsigned vel_w, vel_h;
    unsigned long long vel_stamp;  /* frame_id + 1 of the frame the target was cleared for */
    int vel_have;                  /* this frame has velocity draws in vel */
    float c466y;
    unsigned win_vel_draws, win_vel_skip;
    unsigned win_vel_noreuse;      /* af-final: velocity draws kept off LD_DRAW_REUSE's fast path (so they get their twin) */
    unsigned obj_seen, novel_scene; /* af-final guard: any velocity draw yet; scene frames in a row without one */
    /* the floor: FSR3_FG_FLOOR (default 25; 0 none) game frames a second over 1.5 s, twice in a row, turns generation
     * off (passthrough) until the rate is 2 over it again (Ascension-R's rule: avoid generating from a low base) */
    float floor_fps; int below; unsigned long long fl_us; unsigned fl_n, fl_low; unsigned win_floor;
    /* 0.1.26: the floor's second trip turns generation off for the session (it flipped on and off before: the RX 580
     * tester went 60 -> 7 fps with generation on) */
    unsigned fl_trips; int fl_stuck;
    /* af-7: upscaling */
    int scale_want, scale_on, native;
    void* up_ctx;
    ID3D12Resource* upout;          /* bb size, R8G8B8A8_UNORM, rests in UNORDERED_ACCESS */
    int phases, jit_index, jit_advance;
    float jx, jy, cap_jx, cap_jy;   /* current jitter (render pixels); the one the captured scene used */
    unsigned long long mv_stamp, cam_stamp, up_last_us;
    int cam_reset, up_prev_ok;
    unsigned win_up, win_up_skip;
    /* in-game menu (rsx_ingame_menu.h, ovl): frame generation switched off by the player (the proxy stays and passes
     * real frames through); frames left for which generation is held because the menu's panel is on screen; the pace
     * frame generation chose at start and the limit the player had before it (frames a second, 0 = none); totals of
     * frames with / without generation and of upscaled frames since start (the menu's proof lines). */
    int user_off, menu_hold;
    int live_init;                /* the upscaler is being made by the menu, not by the start-up switches */
    double fg_cap, user_cap;
    unsigned long long tot_gen, tot_off, tot_up, tot_vel;
    /* ovl3: this frame's generation decision (fsr3_fg_decide; made once per frame, also by the in-game overlay layer
     * before it draws) and the UI layer handed to AMD's swap chain (fsr3_fg_ui: the panel + FPS counter, composed by
     * the swap chain onto the real AND the generated frame, so they never go through frame generation) */
    unsigned long long dec_stamp; int dec_enable, dec_game, dec_hold;
    ID3D12Resource* ui_res; unsigned long long ui_stamp; int ui_reg, ui_fail;
} s_fsr3;
#define FSR3_VEL_NONE 30000.0f

static unsigned long long fsr3_now_us(void)
{
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (unsigned long long)((double)c.QuadPart * 1e6 / (double)f.QuadPart);
}

static int fsr3_env_on(const char* n) { const char* e = getenv(n); return e && e[0] && e[0] != '0'; }

/* af-final: whether a game patch is on, asked from the game itself (host/ascension_patches.cpp's
 * ascension_patch_on, which applies the table's defaults when the launcher sets no PS3_PATCHES). A build without it
 * links fsr3_patch_unknown in its place (-1: unknown), and then the PS3_PATCHES text decides as before. */
int ascension_patch_on(const char* name);
int fsr3_patch_unknown(const char* name) { (void)name; return -1; }
static int fsr3_patch(const char* name, const char* text)
{
    const int r = ascension_patch_on(name);
    if (r >= 0) return r;
    const char* pt = getenv("PS3_PATCHES");
    return pt && strstr(pt, text) ? 1 : 0;
}

static int fsr3_dll_load(void) { return 0; }
static int fsr3_fg_load(void) { return 0; }
static int fsr3_raw(unsigned w, unsigned h) { (void)w; (void)h; return 0; }
static int fsr3_vel_target(unsigned w, unsigned h) { (void)w; (void)h; return 0; }
static int fsr3_fg_make_swapchain(void* factory, ID3D12Device* dev, ID3D12CommandQueue* q, HWND hwnd,
                                  DXGI_SWAP_CHAIN_DESC1* scd, IDXGISwapChain1** out)
{ (void)factory; (void)dev; (void)q; (void)hwnd; (void)scd; (void)out; return 0; }
static int fsr3_fg_decide(int game) { (void)game; return 0; }
static int fsr3_fg_ui(ID3D12Resource* res) { (void)res; return 0; }
static void fsr3_fg_before_present(int game) { (void)game; }
static void fsr3_frame_held(void) {}
static void fsr3_scale_init(ID3D12Device* dev, ID3D12CommandQueue* q, unsigned rw, unsigned rh, unsigned bw, unsigned bh)
{ (void)dev; (void)q; (void)rw; (void)rh; (void)bw; (void)bh; }
static void fsr3_jitter_for_draw(int prepass, float* ox, float* oy) { (void)prepass; *ox = 0.0f; *oy = 0.0f; }
static int fsr3_upscale(ID3D12GraphicsCommandList* l, ID3D12Resource* src, unsigned sw, unsigned sh)
{ (void)l; (void)src; (void)sw; (void)sh; return 0; }
static void fsr3_scale_shutdown(void) {}
static void fsr3_ppms_begin(ID3D12Device* dev, ID3D12CommandQueue* q, ID3D12GraphicsCommandList* l)
{ (void)dev; (void)q; (void)l; }
static void fsr3_ppms_end(ID3D12GraphicsCommandList* l, const char* what) { (void)l; (void)what; }
static void fsr3_upscale_done(ID3D12GraphicsCommandList* l) { (void)l; }
#endif
