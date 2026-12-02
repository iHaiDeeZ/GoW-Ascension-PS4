/* EDGE's vertex lighting on the GPU (v00.29, GOWA_EDGE_GPU=2; the SPU side: ascension host/spu/edge_gpu_light.c, the
 * design: the project's logs/agents/gpu-lighting-design.md). Included once into rsx_live_draw.c, after the GP_PULL code:
 * it uses g, dc, the rings and the flush's fence, and is only reached through the five calls listed at the end.
 *
 * A job whose lighting stage the SPU skipped puts its vertexes out with the binormal the stage would have read in id 27
 * (slot 7) and the mark of its record in vertex 0's ids 28-30 (slots 8, 14, 15). A draw of EDGE's lit vertex (54
 * bytes: slot 0 F32x3 +0, 4 I16N x4 +12, 5 X11Y11Z10 +20, 7 F32x3 +24, 8/14/15 F16x3 +36/+42/+48) whose vertex 0 has
 * the mark (ld_eg_note_draw, after the draw's upload): the title's lookup copies the record into this file's upload
 * buffer, the draw's converted vertexes (the vertex ring at g.vb_used, a float4 a slot) become a segment, and the draw
 * reads its vertexes from the lit buffer at the same offset (ld_eg_vb). At each submission of the batch (ld_flush,
 * ld_flush_async: ld_eg_take) a command list of its own goes first, in the same ExecuteCommandLists: the lit buffer to
 * UNORDERED_ACCESS, one dispatch over the batch's segments (rsx_edge_light_hlsl.h: a group a segment, the vertexes
 * copied with ids 27-30 lit), the lit buffer back to VERTEX_AND_CONSTANT_BUFFER. The walker's cost: a lit draw the
 * layout test, one 54-byte read, the record's copy (once a job: its draws share it), 32 bytes of segment, no per-vertex
 * work; a batch one more list in its submission (two barriers, a dispatch).
 *
 * The lit buffer is as big as the vertex ring and used at the ring's offsets, so it is free whenever the ring is
 * (LD_ASYNC_RINGS's halves); the segments and records take the same halves of a buffer of their own and start again
 * at every ld_rings_reset. Made at the first draw after the title asks (g_ld_eg_want); refused with LD_RECORDER,
 * LD_VTX_RAW, GP_PULL or without the compact vertex payload, whose draws do not take this path. A marked draw it cannot
 * light (no room, a refused record, a vertex program that reads no id 27) is drawn as it is and counted ([egpu] line).
 * GOWA_EDGE_GPU_DIAG (the title's env.txt) or the lab's "egpu diag [n]": [egpu-diag] lines for the first n refused
 * draws (the title's line before each says why) and for a few lit-layout draws that look like a skipped job's without
 * its mark; off by default (the walker's cost then: one load per unmarked lit-layout draw). */

/* the title's side (ascension host/spu/edge_gpu_light.c; the build without D3D12 has the same as stubs) */
volatile int g_ld_eg_want;                                                    /* GOWA_EDGE_GPU != 0 */
volatile int g_ld_eg_ready;                                                   /* the pass is there */
int (*volatile g_ld_eg_lookup)(const unsigned char* v0, void* out, unsigned cap);   /* the record of a marked vertex 0 */
volatile int g_ld_eg_diag;   /* GOWA_EDGE_GPU_DIAG / lab "egpu diag": [egpu-diag] lines left for refused draws */
/* v00.36, GOWA_EDGE_GPU_BIN (the binormal stage too): a record with EGL_FLAG_BIN (bit 31 of its flags) has the tangent
 * in id 27 and needs the second shader (rsx_edge_light_bin_hlsl.h: S from the normal in slot 4 and that tangent, then
 * the same lighting), made at the first draw after the title asks; a batch with such a segment is dispatched with it
 * (it takes the other records as the first shader does). The first shader's text and pack key do not change. */
volatile int g_ld_eg_bin_want;                                                /* GOWA_EDGE_GPU_BIN asked */
volatile int g_ld_eg_bin_ready;                                               /* the second shader is there */
#define EG_FLAG_BIN 0x80000000u    /* EGL_FLAG_BIN in the title's gpu_light_ref.h */

#include "rsx_edge_light_hlsl.h"       /* k_eg_hlsl */
#include "rsx_edge_light_bin_hlsl.h"   /* k_eg_hlsl_bin (v00.36) */

#define EG_UP_HALF (8u << 20)      /* a half of the upload buffer: segments, then records */
#define EG_SEG_AREA (1u << 20)     /* its segments: 32,768 of 32 bytes */
#define EG_REC_MAX 3088u           /* a record: 16 bytes and 48 a light, 64 lights at most */
#define EG_NALLOC 32u              /* command allocators for the pass's lists (free once their fence passed) */
#define EG_MARK_A 0x2A5Au          /* the mark's first two halves (egl_mark_make in the title's gpu_light_ref.h) */
#define EG_MARK_B 0x1C3Du

static struct {
    int state;                                   /* 0 not made, 1 ready, -1 refused or failed */
    ID3D12Resource* lit;                         /* the lit copies: default heap, VERT_BUFFER_SIZE, the ring's offsets */
    ID3D12Resource* up;                          /* segments and records: upload heap, two halves */
    u8* up_map;
    D3D12_GPU_VIRTUAL_ADDRESS lit_va, up_va;
    ID3D12RootSignature* rs;
    ID3D12PipelineState* pso;
    ID3D12GraphicsCommandList* list;
    ID3D12CommandAllocator* alloc[EG_NALLOC];
    u64 alloc_fence[EG_NALLOC];
    u32 alloc_next;
    u32 seg_at, seg_sent, seg_end, rec_at, rec_end;   /* this half's cursors (bytes from the buffer's start) */
    int cur; u32 cur_off, cur_epoch;             /* the draw being recorded is lit: its vertex-ring offset, epoch */
    u8 last_key[30]; u32 last_rec, last_epoch;   /* the last record copied: vertex 0's position and mark */
    u32 seg_last, seg_last_off, seg_last_epoch;  /* the last segment written: where, its ring offset, epoch */
    long long draws, verts, recs, disps, marked, refused, noinput, noroom, dropped, waits, suspect;
    int suspect_lines, diag_seen;                /* the diagnostic: unmarked-draw lines since armed; g_ld_eg_diag seen */
    long long w_draws, w_verts, w_recs, w_disps, w_marked, w_lost;   /* this report's window */
    LARGE_INTEGER t_rep;
    /* v00.36 (GOWA_EDGE_GPU_BIN) */
    ID3D12PipelineState* pso_bin;                /* the second shader's pipeline */
    int bin_state;                               /* 0 not made, 1 ready, -1 refused or failed */
    int batch_bin;                               /* a segment of this batch has a record with EG_FLAG_BIN */
    int last_bin;                                /* the last record copied has it */
    long long bin_draws, bin_nonormal, w_bin;    /* draws whose S the pass made; such records without a slot 4 */
} s_eg;

/* the cursors to the start of the current half (LD_ASYNC_RINGS: the pair's) */
static void ld_eg_cursors(void)
{
    const u32 h = ld_async_rings() ? (u32)s_async_ci : 0u;
    s_eg.seg_at = s_eg.seg_sent = h * EG_UP_HALF;
    s_eg.seg_end = s_eg.seg_at + EG_SEG_AREA;
    s_eg.rec_at = s_eg.seg_end;
    s_eg.rec_end = (h + 1u) * EG_UP_HALF;
    s_eg.last_epoch = 0;
}

static void ld_eg_setup(void)
{
    const char* why = NULL;
    if (g_ldr_flags < 0) ldr_init();
    if (g_ldr_flags) why = "LD_RECORDER is on";
    else if (!ld_vertex_compact_payload()) why = "the vertex payload is not the compact one";
    else if (ld_vtx_raw_enabled()) why = "LD_VTX_RAW is on";
    else if (s_gp_mode > 0) why = "GP_PULL is on";
    ID3DBlob* cs = NULL;
    ID3DBlob* er = NULL;
    if (!why && FAILED(D3DCompile(k_eg_hlsl, strlen(k_eg_hlsl), "edge_gpu_light", NULL, NULL, "main", "cs_5_0",
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &er))) {
        fprintf(stderr, "[egpu] the compute shader: %s%c", er ? (const char*)er->lpVtbl->GetBufferPointer(er) : "?", 10);
        why = "the compute shader did not compile";
    }
    if (er) er->lpVtbl->Release(er);
    if (!why) {
        D3D12_ROOT_PARAMETER rp[4];
        memset(rp, 0, sizeof rp);
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; rp[0].Descriptor.ShaderRegister = 0;
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; rp[1].Descriptor.ShaderRegister = 1;
        rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; rp[2].Descriptor.ShaderRegister = 0;
        rp[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rp[3].Constants.ShaderRegister = 0; rp[3].Constants.Num32BitValues = 2;
        for (int i = 0; i < 4; i++) rp[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC d;
        memset(&d, 0, sizeof d);
        d.NumParameters = 4; d.pParameters = rp;
        ID3DBlob* sig = NULL;
        if (FAILED(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL)) || !sig ||
            FAILED(g.dev->lpVtbl->CreateRootSignature(g.dev, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
                                                      &IID_ID3D12RootSignature, (void**)&s_eg.rs)))
            why = "root signature refused";
        if (sig) sig->lpVtbl->Release(sig);
    }
    if (!why) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd;
        memset(&pd, 0, sizeof pd);
        pd.pRootSignature = s_eg.rs;
        pd.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs);
        pd.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
        if (FAILED(g.dev->lpVtbl->CreateComputePipelineState(g.dev, &pd, &IID_ID3D12PipelineState, (void**)&s_eg.pso)))
            why = "compute pipeline refused";
    }
    if (cs) cs->lpVtbl->Release(cs);
    if (!why && !(s_eg.lit = gp_buffer(D3D12_HEAP_TYPE_DEFAULT, VERT_BUFFER_SIZE, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                       D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER)))
        why = "no memory for the lit buffer";
    if (!why && !(s_eg.up = gp_buffer(D3D12_HEAP_TYPE_UPLOAD, 2u * EG_UP_HALF, D3D12_RESOURCE_FLAG_NONE,
                                      D3D12_RESOURCE_STATE_GENERIC_READ)))
        why = "no memory for the records";
    if (!why) {
        void* m = NULL;
        D3D12_RANGE none = { 0, 0 };
        if (FAILED(s_eg.up->lpVtbl->Map(s_eg.up, 0, &none, &m)) || !m) why = "the records' buffer did not map";
        s_eg.up_map = (u8*)m;
    }
    if (!why && (FAILED(g.dev->lpVtbl->CreateCommandAllocator(g.dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                                              (void**)&s_eg.alloc[0])) ||
                 FAILED(g.dev->lpVtbl->CreateCommandList(g.dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, s_eg.alloc[0], NULL,
                                                         &IID_ID3D12GraphicsCommandList, (void**)&s_eg.list)) ||
                 FAILED(s_eg.list->lpVtbl->Close(s_eg.list))))
        why = "no command list";
    if (why) {
        s_eg.state = -1;
        fprintf(stderr, "[egpu] EDGE's lighting on the GPU: off (%s); the SPU lights as before%c", why, 10);
        return;
    }
    s_eg.list = lrs_wrap_list(s_eg.list);   /* LD_SPLIT (rsx_ld_split.h): recorded through the ring as g.list is */
    s_eg.lit_va = s_eg.lit->lpVtbl->GetGPUVirtualAddress(s_eg.lit);
    s_eg.up_va = s_eg.up->lpVtbl->GetGPUVirtualAddress(s_eg.up);
    ld_eg_cursors();
    QueryPerformanceCounter(&s_eg.t_rep);
    s_eg.state = 1;
    g_ld_eg_ready = 1;
    fprintf(stderr, "[egpu] EDGE's lighting on the GPU: ready (a compute pass before each batch's draws; lit buffer %u MB)%c",
            VERT_BUFFER_SIZE >> 20, 10);
}

/* v00.36 (GOWA_EDGE_GPU_BIN): the second shader, on the first pass's root signature, once the title asks. Until it is
 * there the title marks no record with EG_FLAG_BIN (g_ld_eg_bin_ready), so a failure here leaves the SPU making S. */
static void ld_eg_setup_bin(void)
{
    const char* why = NULL;
    ID3DBlob* cs = NULL;
    ID3DBlob* er = NULL;
    if (FAILED(D3DCompile(k_eg_hlsl_bin, strlen(k_eg_hlsl_bin), "edge_gpu_light_bin", NULL, NULL, "main", "cs_5_0",
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &er))) {
        fprintf(stderr, "[egpu] the binormal pass's shader: %s%c", er ? (const char*)er->lpVtbl->GetBufferPointer(er) : "?", 10);
        why = "its compute shader did not compile";
    }
    if (er) er->lpVtbl->Release(er);
    if (!why) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd;
        memset(&pd, 0, sizeof pd);
        pd.pRootSignature = s_eg.rs;
        pd.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs);
        pd.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
        if (FAILED(g.dev->lpVtbl->CreateComputePipelineState(g.dev, &pd, &IID_ID3D12PipelineState, (void**)&s_eg.pso_bin)))
            why = "its compute pipeline was refused";
    }
    if (cs) cs->lpVtbl->Release(cs);
    if (why) {
        s_eg.bin_state = -1;
        fprintf(stderr, "[egpu] the binormal stage on the GPU (GOWA_EDGE_GPU_BIN): off (%s); the SPU makes S as before%c", why, 10);
        return;
    }
    s_eg.bin_state = 1;
    g_ld_eg_bin_ready = 1;
    fprintf(stderr, "[egpu] the binormal stage on the GPU (GOWA_EDGE_GPU_BIN): ready (the second shader)%c", 10);
}

/* GOWA_EDGE_GPU_DIAG: id 27's |v|^2 at the draw's first four vertexes (54 bytes apart in guest memory; 1 for the
 * binormal a skipped job leaves in every vertex); 0 when they cannot be read */
static int ld_eg_diag_l2(float l2[4])
{
    const rsx_vertex_fetch_plan* fp = &dc.fetch_plan;
    const rsx_dsp_vertex_attr* a0 = &fp->attr[0].desc;
    const u8* v = fp->guest_ptr ? fp->guest_ptr(fp->guest_user, a0->location, fp->base_offset + a0->offset, 4u * 54u) : NULL;
    if (!v) return 0;
    for (int i = 0; i < 4; i++) {
        float s[3];
        for (int k = 0; k < 3; k++) {
            const u8* q = v + 54 * i + 24 + 4 * k;
            const u32 w = (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | q[3];
            memcpy(&s[k], &w, 4);
        }
        l2[i] = s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
    }
    return 1;
}
/* GOWA_EDGE_GPU_DIAG: the draw beside the title's [egpu-diag] line (the lookup prints the mark and the record) */
static void ld_eg_diag_draw(const char* what, const u8* v0, const rsx_vertex_layout_plan* L, u32 stride, u64 vb_bytes)
{
    const rsx_vertex_fetch_plan* fp = &dc.fetch_plan;
    const rsx_dsp_vertex_attr* a0 = &fp->attr[0].desc;
    char hex[54 * 2 + 1];
    for (int i = 0; i < 54; i++) snprintf(hex + 2 * i, 3, "%02X", v0[i]);
    float l2[4] = { -1.0f, -1.0f, -1.0f, -1.0f };
    ld_eg_diag_l2(l2);
    fprintf(stderr, "[egpu-diag] %s draw: frame %u, ring offset 0x%08X, %u vertexes of %u bytes (%u slots: a0 %d a7 %d a8 %d "
                    "a14 %d a15 %d); attribute 0 at location %u offset 0x%08X + base 0x%X, elements %u..%u%s; id 27 |v|^2 "
                    "at vertexes 0-3 %g %g %g %g (1 a binormal, -1 not read); vertex 0: %s%c",
            what, g_ld_frames, g.vb_used, stride ? (u32)(vb_bytes / stride) : 0u, stride, L ? (u32)L->count : 0u,
            L ? L->slot_by_attr[0] : -1, L ? L->slot_by_attr[7] : -1, L ? L->slot_by_attr[8] : -1,
            L ? L->slot_by_attr[14] : -1, L ? L->slot_by_attr[15] : -1, a0->location, a0->offset, fp->base_offset,
            fp->attr[0].stable_first, fp->attr[0].stable_last, fp->attr[0].stable_base ? "" : " (no stable base)",
            l2[0], l2[1], l2[2], l2[3], hex, 10);
}
/* GOWA_EDGE_GPU_DIAG: a lit-layout draw with no mark whose first four vertexes all carry a unit vector in id 27 -- the
 * binormal a skipped job leaves in every vertex: a skipped job's vertexes drawn without its mark (a draw that does not
 * start at the job's vertex 0, say; never expected). Vertex 0 alone would not do: a job the SPU lit can leave an
 * unused vertex 0 with the binormal of the skipped job before it. Counted while the diagnostic runs; the first 8 since
 * it was armed printed (a budget of their own: they never take the refused draws' lines). */
static void ld_eg_diag_unmarked(const u8* v0, const rsx_vertex_layout_plan* L, u32 stride, u64 vb_bytes)
{
    if (g_ld_eg_diag > s_eg.diag_seen) s_eg.suspect_lines = 0;   /* armed again */
    s_eg.diag_seen = g_ld_eg_diag;
    float l2[4];
    if (!ld_eg_diag_l2(l2)) return;
    for (int i = 0; i < 4; i++)
        if (!(l2[i] > 0.98f && l2[i] < 1.02f)) return;
    s_eg.suspect++;
    if (s_eg.suspect_lines >= 8) return;
    s_eg.suspect_lines++;
    ld_eg_diag_draw("UNMARKED (a binormal in id 27 at vertexes 0-3: a skipped job's vertexes without its mark?)", v0, L,
                    stride, vb_bytes);
}

/* After the draw's vertexes are in the vertex ring (at g.vb_used, vb_bytes of them; L the converted layout): a draw
 * of a job that skipped its lighting becomes a segment and is drawn from the lit buffer. */
static void ld_eg_note_draw(const rsx_vertex_layout_plan* L, u32 stride, u64 vb_bytes)
{
    s_eg.cur = 0;
    if (s_eg.state <= 0) {
        if (s_eg.state < 0 || !g_ld_eg_want) return;
        ld_eg_setup();
        if (s_eg.state <= 0) return;
    }
    if (__builtin_expect(s_eg.bin_state == 0 && g_ld_eg_bin_want, 0)) ld_eg_setup_bin();   /* v00.36 */
    if (dc.raw || !L || !stride || !vb_bytes) return;
    const rsx_vertex_fetch_plan* fp = &dc.fetch_plan;
    const rsx_dsp_vertex_attr* a0 = &fp->attr[0].desc;
    if (a0->type != RSX_VTX_TYPE_FLOAT || a0->size != 3 || a0->stride != 54 || a0->frequency > 1) return;   /* most draws */
    static const u8 k[6][4] = { { 4, RSX_VTX_TYPE_SNORM16, 4, 12 }, { 5, RSX_VTX_TYPE_CMP32, 0, 20 },
                                { 7, RSX_VTX_TYPE_FLOAT, 3, 24 }, { 8, RSX_VTX_TYPE_HALF, 3, 36 },
                                { 14, RSX_VTX_TYPE_HALF, 3, 42 }, { 15, RSX_VTX_TYPE_HALF, 3, 48 } };
    for (int i = 0; i < 6; i++) {
        const rsx_dsp_vertex_attr* d = &fp->attr[k[i][0]].desc;
        if (d->type != k[i][1] || (k[i][2] && d->size != k[i][2]) || d->stride != 54 || d->frequency > 1 ||
            d->location != a0->location || d->offset != a0->offset + k[i][3])
            return;
    }
    const u8* v0 = fp->guest_ptr ? fp->guest_ptr(fp->guest_user, a0->location, fp->base_offset + a0->offset, 54) : NULL;
    if (!v0) return;
    if (((u32)v0[36] << 8 | v0[37]) != EG_MARK_A || ((u32)v0[38] << 8 | v0[39]) != EG_MARK_B) {   /* the SPU lit it */
        if (g_ld_eg_diag > 0) ld_eg_diag_unmarked(v0, L, stride, vb_bytes);
        return;
    }
    s_eg.marked++; s_eg.w_marked++;
    const int s0 = L->slot_by_attr[0], s7 = L->slot_by_attr[7];
    const int s8 = L->slot_by_attr[8], s14 = L->slot_by_attr[14], s15 = L->slot_by_attr[15];
    const u32 nv = (u32)(vb_bytes / stride);
    if (s0 < 0 || s7 < 0 || L->count > 15u || stride != (u32)L->count * 16u || (u64)nv * stride != vb_bytes ||
        (g.vb_used & 3u)) {
        s_eg.noinput++;   /* no binormal to start from (the vertex program reads no id 27) */
        return;
    }
    /* the last segment is at this ring offset and not submitted yet: its draw was dropped after its upload (the
     * cursor did not move) and these vertexes are in its place; two segments over one place would race */
    const int again = s_eg.seg_at > s_eg.seg_sent && s_eg.seg_last == s_eg.seg_at - 32u &&
                      s_eg.seg_last_off == g.vb_used && s_eg.seg_last_epoch == g_ld_ring_epoch;
    if (!again && s_eg.seg_at + 32u > s_eg.seg_end) { s_eg.noroom++; return; }
    u32 rec;
    int bin;                                     /* v00.36: the record has the tangent in id 27 (EG_FLAG_BIN) */
    const int s4 = L->slot_by_attr[4];           /* (its S is made from the normal: the I16N in slot 4) */
    if (s_eg.last_epoch == g_ld_ring_epoch && !memcmp(s_eg.last_key, v0, 12) && !memcmp(s_eg.last_key + 12, v0 + 36, 18)) {
        rec = s_eg.last_rec;   /* the job's other draws */
        bin = s_eg.last_bin;
        if (bin && s4 < 0) { s_eg.noinput++; s_eg.bin_nonormal++; return; }
    } else {
        if (s_eg.rec_at + EG_REC_MAX > s_eg.rec_end) { s_eg.noroom++; return; }
        int (*look)(const unsigned char*, void*, unsigned) = g_ld_eg_lookup;
        const int n = look ? look(v0, s_eg.up_map + s_eg.rec_at, EG_REC_MAX) : 0;
        if (n < 16) {   /* a record written over, a mark that is not this job's: drawn as it is */
            s_eg.refused++;
            if (g_ld_eg_diag > 0) {
                g_ld_eg_diag--;
                s_eg.diag_seen = g_ld_eg_diag;
                ld_eg_diag_draw("refused", v0, L, stride, vb_bytes);
            }
            return;
        }
        u32 fl;
        memcpy(&fl, s_eg.up_map + s_eg.rec_at + 12u, 4);
        bin = (fl & EG_FLAG_BIN) != 0;
        if (bin && (s4 < 0 || s_eg.bin_state <= 0)) {   /* no normal to make S from: drawn as it is (not expected) */
            s_eg.noinput++; s_eg.bin_nonormal++;
            return;
        }
        rec = s_eg.rec_at;
        s_eg.rec_at += ((u32)n + 15u) & ~15u;
        memcpy(s_eg.last_key, v0, 12);
        memcpy(s_eg.last_key + 12, v0 + 36, 18);
        s_eg.last_rec = rec;
        s_eg.last_bin = bin;
        s_eg.last_epoch = g_ld_ring_epoch;
        s_eg.recs++; s_eg.w_recs++;
    }
    if (bin) { s_eg.batch_bin = 1; s_eg.bin_draws++; s_eg.w_bin++; }
    u32 seg[8];
    seg[0] = g.vb_used;
    seg[1] = nv;
    seg[2] = stride;
    seg[3] = (u32)s0 | (u32)s7 << 4 | (s8 < 0 ? 15u : (u32)s8) << 8 | (s14 < 0 ? 15u : (u32)s14) << 12 |
             (s15 < 0 ? 15u : (u32)s15) << 16 | (s4 < 0 ? 15u : (u32)s4) << 20;   /* (a4: v00.36's shader only) */
    seg[4] = rec;
    seg[5] = seg[6] = seg[7] = 0;
    const u32 at = again ? s_eg.seg_last : s_eg.seg_at;
    memcpy(s_eg.up_map + at, seg, sizeof seg);
    if (!again) s_eg.seg_at += 32u;
    s_eg.seg_last = at;
    s_eg.seg_last_off = g.vb_used;
    s_eg.seg_last_epoch = g_ld_ring_epoch;
    s_eg.cur = 1;
    s_eg.cur_off = g.vb_used;
    s_eg.cur_epoch = g_ld_ring_epoch;
    s_eg.draws++; s_eg.w_draws++;
    s_eg.verts += nv; s_eg.w_verts += nv;
}

/* The vertex buffer a draw binds (va: the vertex ring's, at g.vb_used): the lit copy for a lit draw. */
static D3D12_GPU_VIRTUAL_ADDRESS ld_eg_vb(D3D12_GPU_VIRTUAL_ADDRESS va)
{
    return (s_eg.cur && s_eg.cur_off == g.vb_used && s_eg.cur_epoch == g_ld_ring_epoch) ? s_eg.lit_va + g.vb_used : va;
}

static void ld_eg_report_tick(void)
{
    LARGE_INTEGER now, f;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&f);
    if ((now.QuadPart - s_eg.t_rep.QuadPart) < 5 * f.QuadPart) return;
    s_eg.t_rep = now;
    if (s_eg.w_marked)
        fprintf(stderr, "[egpu] per 5s: %lld draws lit on the GPU (%lld vertexes, %lld records, %lld dispatches); %lld marked; "
                        "marked but drawn as they are, in all: %lld (refused %lld, no id 27 input %lld, no room %lld; segments "
                        "lost %lld)%s%c",
                s_eg.w_draws, s_eg.w_verts, s_eg.w_recs, s_eg.w_disps, s_eg.w_marked, s_eg.noinput + s_eg.refused + s_eg.noroom,
                s_eg.refused, s_eg.noinput, s_eg.noroom, s_eg.dropped, g_ld_eg_diag > 0 ? "; diagnostic on" : "", 10);
    if (s_eg.w_bin || s_eg.bin_nonormal)   /* v00.36 */
        fprintf(stderr, "[egpu] per 5s: %lld of those with S made on the GPU (GOWA_EDGE_GPU_BIN); in all, records with the "
                        "tangent whose draw has no normal (slot 4) input: %lld (counted in no id 27 input; expected 0)%c",
                s_eg.w_bin, s_eg.bin_nonormal, 10);
    s_eg.w_draws = s_eg.w_verts = s_eg.w_recs = s_eg.w_disps = s_eg.w_marked = s_eg.w_bin = 0;
}

/* Before the batch's lists go to the queue (next_fence: the value its Signal will set): the pass over its segments as
 * a closed command list, which the caller executes first (NULL: none). */
static ID3D12CommandList* ld_eg_take(u64 next_fence)
{
    if (s_eg.state <= 0) return NULL;
    ld_eg_report_tick();
    if (s_eg.seg_at == s_eg.seg_sent) return NULL;
    const u32 k = s_eg.alloc_next % EG_NALLOC;
    if (!s_eg.alloc[k] &&
        FAILED(g.dev->lpVtbl->CreateCommandAllocator(g.dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                                     (void**)&s_eg.alloc[k]))) {
        s_eg.alloc[k] = NULL;
        s_eg.dropped += (s_eg.seg_at - s_eg.seg_sent) / 32u;
        s_eg.seg_sent = s_eg.seg_at;
        return NULL;
    }
    if (s_eg.alloc_fence[k] > g.fence->lpVtbl->GetCompletedValue(g.fence)) {
        s_eg.waits++;   /* (32 lists in flight: about never) */
        while (s_eg.alloc_fence[k] > g.fence->lpVtbl->GetCompletedValue(g.fence)) Sleep(0);
    }
    ID3D12CommandAllocator* a = s_eg.alloc[k];
    ID3D12GraphicsCommandList* L = s_eg.list;
    /* v00.36: a batch with a record that has the tangent in id 27 goes through the second shader (all of it) */
    ID3D12PipelineState* const pso = s_eg.batch_bin && s_eg.pso_bin ? s_eg.pso_bin : s_eg.pso;
    s_eg.batch_bin = 0;
    if (FAILED(ld_alloc_reset(a) /* LD_SPLIT: in order */) || FAILED(L->lpVtbl->Reset(L, a, pso))) {
        s_eg.dropped += (s_eg.seg_at - s_eg.seg_sent) / 32u;
        s_eg.seg_sent = s_eg.seg_at;
        return NULL;
    }
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof b);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = s_eg.lit;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    L->lpVtbl->ResourceBarrier(L, 1, &b);
    L->lpVtbl->SetComputeRootSignature(L, s_eg.rs);
    L->lpVtbl->SetComputeRootShaderResourceView(L, 0, g.vb->lpVtbl->GetGPUVirtualAddress(g.vb));
    L->lpVtbl->SetComputeRootShaderResourceView(L, 1, s_eg.up_va);
    L->lpVtbl->SetComputeRootUnorderedAccessView(L, 2, s_eg.lit_va);
    u32 first = s_eg.seg_sent / 32u, n = (s_eg.seg_at - s_eg.seg_sent) / 32u;
    while (n) {
        const u32 c = n > 65535u ? 65535u : n;
        const u32 cst[2] = { first, c };
        L->lpVtbl->SetComputeRoot32BitConstants(L, 3, 2, cst, 0);
        L->lpVtbl->Dispatch(L, c, 1, 1);
        first += c;
        n -= c;
    }
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    L->lpVtbl->ResourceBarrier(L, 1, &b);
    if (FAILED(L->lpVtbl->Close(L))) {
        fprintf(stderr, "[egpu] the pass's command list did not close: its draws are drawn unlit%c", 10);
        s_eg.dropped += (s_eg.seg_at - s_eg.seg_sent) / 32u;
        s_eg.seg_sent = s_eg.seg_at;
        return NULL;
    }
    s_eg.alloc_fence[k] = next_fence;
    s_eg.alloc_next++;
    s_eg.disps++; s_eg.w_disps++;
    s_eg.seg_sent = s_eg.seg_at;
    return (ID3D12CommandList*)L;
}

/* ld_rings_reset: the ring halves start again, these too (a segment not submitted by then is lost: counted) */
static void ld_eg_rings_reset(void)
{
    if (s_eg.state <= 0) return;
    if (s_eg.seg_at != s_eg.seg_sent) s_eg.dropped += (s_eg.seg_at - s_eg.seg_sent) / 32u;
    s_eg.batch_bin = 0;   /* (v00.36: those segments went) */
    ld_eg_cursors();
}

/* The lab's "egpu" (ascension host/spu/edge_gpu_light.c): the renderer's part. */
void rsx_eg_report(char* out, size_t size)
{
    if (!size) return;
    snprintf(out, size, "  renderer: pass %s; %lld draws lit on the GPU (%lld vertexes, %lld records, %lld dispatches), "
                        "%lld marked; marked but drawn as they are: refused %lld, no id 27 input %lld, no room %lld; segments "
                        "lost %lld; allocator waits %lld; diagnostic: %d lines left, unmarked draws with a binormal %lld\n",
             s_eg.state > 0 ? "ready" : s_eg.state < 0 ? "refused (see the log)" : "not made", s_eg.draws, s_eg.verts,
             s_eg.recs, s_eg.disps, s_eg.marked, s_eg.refused, s_eg.noinput, s_eg.noroom, s_eg.dropped, s_eg.waits,
             g_ld_eg_diag, s_eg.suspect);
    if (s_eg.bin_state || g_ld_eg_bin_want) {   /* v00.36 */
        const size_t o = strlen(out);
        if (o + 1 < size)
            snprintf(out + o, size - o, "  renderer, binormal pass (GOWA_EDGE_GPU_BIN): shader %s; %lld draws with S made on "
                                        "the GPU; records with the tangent drawn as they are for want of a normal input %lld\n",
                     s_eg.bin_state > 0 ? "ready" : s_eg.bin_state < 0 ? "refused (see the log)" : "not made",
                     s_eg.bin_draws, s_eg.bin_nonormal);
    }
}
/* The calls into this file: ld_eg_note_draw (the draw path, after the upload), ld_eg_vb (both vertex-buffer bindings),
 * ld_eg_take (ld_flush, ld_flush_async), ld_eg_rings_reset (ld_rings_reset), rsx_eg_report (the lab). */
