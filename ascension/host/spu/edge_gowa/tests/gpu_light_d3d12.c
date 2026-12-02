/* The GPU lighting's compute shader (ps3kit/libs/video/rsx_edge_light_hlsl.h) on this PC's D3D12, against its C
 * reference (gpu_light_ref.h): random segments in the renderer's layout (converted vertexes, a float4 a slot; the
 * segment table and the records as rsx_edge_light.h writes them; the same root signature), one dispatch, the lit
 * buffer read back. Every slot the pass does not light must come back as it went in; ids 27-30 are compared with the
 * reference (F16 units, id 27's relative error). Windows only (clang-cl or cl; run_gpu_light_d3d12.ps1 builds it):
 *     gpu_light_d3d12.exe [warp] [bin] [segments]
 * A D3D12 implementation is free in rsqrt's and division's last bits and in fusing multiply-adds, so a few values
 * a unit apart are expected; the reference is the one the console's check mode compares with the SPU.
 * bin (v00.36): the second shader (rsx_edge_light_bin_hlsl.h, GOWA_EDGE_GPU_BIN): three segments in four have a record
 * with EGL_FLAG_BIN, a normal in slot 4 as the renderer reads the output piece's I16N and the tangent in slot 7, and S
 * is made in the shader (the reference: egl_bin_s on the normal at its bucket's middle); the others are as above, the
 * same shader taking them as the first one does. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "edge_gowa/gpu_light_ref.h"
#include "rsx_edge_light_hlsl.h"
#include "rsx_edge_light_bin_hlsl.h"

#define NSEG_MAX 2000u
static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frange(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static void unit(float v[3])
{
    float l;
    do { v[0] = frange(-1, 1); v[1] = frange(-1, 1); v[2] = frange(-1, 1); l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }
    while (l < 0.05f || l > 1.0f);
    l = 1.0f / sqrtf(l);
    v[0] *= l; v[1] *= l; v[2] *= l;
}
#define CHECK(x) do { HRESULT hr_ = (x); if (FAILED(hr_)) { printf("%s: hr 0x%08lX\n", #x, (unsigned long)hr_); return 2; } } while (0)

static ID3D12Resource* buffer(ID3D12Device* dev, D3D12_HEAP_TYPE heap, UINT64 bytes, D3D12_RESOURCE_FLAGS flags,
                              D3D12_RESOURCE_STATES st)
{
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = heap;
    D3D12_RESOURCE_DESC rd; memset(&rd, 0, sizeof rd);
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = bytes; rd.Height = 1; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = flags;
    ID3D12Resource* r = NULL;
    if (FAILED(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, st, NULL, &IID_ID3D12Resource, (void**)&r)))
        return NULL;
    return r;
}

int main(int argc, char** argv)
{
    int warp = 0, bin = 0;
    uint32_t nseg = 600;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "warp")) warp = 1;
        else if (!strcmp(argv[i], "bin")) bin = 1;
        else nseg = (uint32_t)atoi(argv[i]);
    }
    if (nseg < 1 || nseg > NSEG_MAX) nseg = 600;
    IDXGIFactory4* fac = NULL;
    CHECK(CreateDXGIFactory1(&IID_IDXGIFactory4, (void**)&fac));
    IUnknown* adapter = NULL;
    if (warp) CHECK(IDXGIFactory4_EnumWarpAdapter(fac, &IID_IDXGIAdapter, (void**)&adapter));
    ID3D12Device* dev = NULL;
    CHECK(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void**)&dev));
    if (warp) printf("D3D12 on WARP (software)\n");
    else {
        IDXGIAdapter1* a = NULL;
        DXGI_ADAPTER_DESC1 d;
        if (IDXGIFactory4_EnumAdapters1(fac, 0, &a) == S_OK) {
            IDXGIAdapter1_GetDesc1(a, &d);
            wprintf(L"D3D12 on %ls\n", d.Description);
            IDXGIAdapter1_Release(a);
        }
    }
    /* the shader, as the renderer compiles it */
    ID3DBlob* cs = NULL; ID3DBlob* er = NULL;
    const char* const hlsl = bin ? k_eg_hlsl_bin : k_eg_hlsl;
    if (bin) printf("the second shader (GOWA_EDGE_GPU_BIN: S made from the normal and the tangent)\n");
    if (FAILED(D3DCompile(hlsl, strlen(hlsl), bin ? "edge_gpu_light_bin" : "edge_gpu_light", NULL, NULL, "main", "cs_5_0",
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &er))) {
        printf("compile: %s\n", er ? (const char*)ID3D10Blob_GetBufferPointer(er) : "?");
        return 2;
    }
    /* the renderer's root signature (rsx_edge_light.h ld_eg_setup) */
    D3D12_ROOT_PARAMETER rp[4];
    memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; rp[0].Descriptor.ShaderRegister = 0;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; rp[1].Descriptor.ShaderRegister = 1;
    rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; rp[2].Descriptor.ShaderRegister = 0;
    rp[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[3].Constants.ShaderRegister = 0; rp[3].Constants.Num32BitValues = 2;
    for (int i = 0; i < 4; i++) rp[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rsd; memset(&rsd, 0, sizeof rsd); rsd.NumParameters = 4; rsd.pParameters = rp;
    ID3DBlob* sig = NULL;
    CHECK(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL));
    ID3D12RootSignature* rs = NULL;
    CHECK(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(sig), ID3D10Blob_GetBufferSize(sig), &IID_ID3D12RootSignature, (void**)&rs));
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
    pd.pRootSignature = rs; pd.CS.pShaderBytecode = ID3D10Blob_GetBufferPointer(cs); pd.CS.BytecodeLength = ID3D10Blob_GetBufferSize(cs);
    ID3D12PipelineState* pso = NULL;
    CHECK(ID3D12Device_CreateComputePipelineState(dev, &pd, &IID_ID3D12PipelineState, (void**)&pso));

    /* the data: segments of converted vertexes in the ring, then the table and the records */
    typedef struct { uint32_t off, nv, stride, slots, rec, nslot, bin; int s[16]; } seg_t;
    seg_t* segs = (seg_t*)calloc(nseg, sizeof(seg_t));
    egl_rec* recs = (egl_rec*)calloc(nseg, sizeof(egl_rec));
    const uint32_t ring_bytes = 64u << 20, tab_bytes = 4u << 20;
    uint8_t* ring = (uint8_t*)calloc(1, ring_bytes);
    uint8_t* tab = (uint8_t*)calloc(1, tab_bytes);
    uint32_t at = 256, rec_at = 32u * nseg;
    for (uint32_t i = 0; i < nseg; i++) {
        seg_t* s = &segs[i];
        /* the converted layout: a0 and a7 always, then any of 3 4 5 8 14 15 (attribute order = slot order) */
        static const int pick[7] = { 3, 4, 5, 8, 14, 15, 1 };
        int on[16]; memset(on, 0, sizeof on); on[0] = on[7] = 1;
        for (int k = 0; k < 7; k++) if (rnd() % 3) on[pick[k]] = 1;
        s->bin = bin && (i % 4u) != 3u;   /* (v00.36) a record with the tangent: the normal's slot is there */
        if (s->bin) on[4] = 1;
        int n = 0;
        for (int a = 0; a < 16; a++) s->s[a] = on[a] ? n++ : -1;
        s->nslot = (uint32_t)n;
        s->stride = 16u * (uint32_t)n;
        s->nv = 1u + rnd() % 700u;
        s->off = at;
        at += s->nv * s->stride + 16u * (rnd() % 4u);
        s->slots = (uint32_t)s->s[0] | (uint32_t)s->s[7] << 4 | (s->s[8] < 0 ? 15u : (uint32_t)s->s[8]) << 8 |
                   (s->s[14] < 0 ? 15u : (uint32_t)s->s[14]) << 12 | (s->s[15] < 0 ? 15u : (uint32_t)s->s[15]) << 16;
        if (bin) s->slots |= (s->s[4] < 0 ? 15u : (uint32_t)s->s[4]) << 20;
        /* the record: lights as in the SPU test */
        egl_rec* r = &recs[i];
        do {
            r->n0 = rnd() % 4u; r->n1 = rnd() % 13u; r->n2 = rnd() % 5u;
            if (i % 9 == 0) { r->n0 = rnd() % 8u; r->n1 = rnd() % 20u; r->n2 = rnd() % 8u; }
            if (i % 7 == 0) { r->n0 = rnd() % 10u; r->n1 = 20u + rnd() % 30u; r->n2 = rnd() % 12u; }   /* 33-64 (v00.31) */
        } while (r->n0 + r->n1 + r->n2 > EGL_MAX_LIGHTS);
        r->flags = ((rnd() & 1) ? 0x100u : 0u) | (s->bin ? EGL_FLAG_BIN : 0u);
        const float cx = frange(-200, 200), cy = frange(-20, 20), cz = frange(-200, 200), sz = frange(0.5f, 12.0f);
        const float inten = (float)(64u + rnd() % 192u) / 255.0f;
        for (uint32_t j = 0; j < r->n0 + r->n1 + r->n2; j++) {
            const float reach = frange(2.0f, 120.0f);
            r->light[j][0][0] = cx + frange(-reach, reach); r->light[j][0][1] = cy + frange(-reach, reach);
            r->light[j][0][2] = cz + frange(-reach, reach); r->light[j][0][3] = 1.0f / frange(3.0f, 150.0f);
            for (int k = 0; k < 3; k++) r->light[j][1][k] = frange(0.0f, 3.0f) * inten;
            r->light[j][1][3] = (rnd() % 16 == 0) ? 0.0f : frange(-1.0f, 1.5f) * inten;
            unit(r->light[j][2]);
            r->light[j][2][3] = 0.0f;
        }
        const uint32_t rb = EGL_REC_BYTES(r->n0 + r->n1 + r->n2);
        s->rec = rec_at;
        memcpy(tab + rec_at, r, rb);
        rec_at += (rb + 15u) & ~15u;
        const uint32_t e[8] = { s->off, s->nv, s->stride, s->slots, s->rec, 0, 0, 0 };
        memcpy(tab + 32u * i, e, 32);
        /* the vertexes: every slot random words; a0 a position, a7 a binormal (w 1) */
        for (uint32_t v = 0; v < s->nv; v++) {
            uint8_t* vx = ring + s->off + v * s->stride;
            for (uint32_t w = 0; w < s->stride / 4u; w++) { const uint32_t x = rnd(); memcpy(vx + 4u * w, &x, 4); }
            float p[4] = { cx + frange(-sz, sz), cy + frange(-sz, sz), cz + frange(-sz, sz), 1.0f }, b[4];
            unit(b); b[3] = 1.0f;
            memcpy(vx + 16u * (uint32_t)s->s[0], p, 16);
            memcpy(vx + 16u * (uint32_t)s->s[7], b, 16);
            if (s->bin) {   /* b is the tangent; the normal as the renderer reads the output piece's I16N, w the handedness */
                float nn[3], nw[4];
                unit(nn);
                const float d = nn[0] * b[0] + nn[1] * b[1] + nn[2] * b[2];
                for (int k = 0; k < 3; k++) nn[k] -= (rnd() % 8 ? 1.0f : 0.9f) * d * b[k];
                const float l = 1.0f / sqrtf(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2] + 1e-12f);
                for (int k = 0; k < 3; k++) nw[k] = egl_i16n_read(egl_i16n(nn[k] * l));
                nw[3] = egl_i16n_read(egl_i16n((rnd() & 1) ? 1.0f : -1.0f));
                memcpy(vx + 16u * (uint32_t)s->s[4], nw, 16);
            }
        }
    }
    if (at > ring_bytes || rec_at > tab_bytes) { printf("test data too big\n"); return 2; }
    ID3D12Resource* up_ring = buffer(dev, D3D12_HEAP_TYPE_UPLOAD, ring_bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
    ID3D12Resource* up_tab = buffer(dev, D3D12_HEAP_TYPE_UPLOAD, tab_bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
    ID3D12Resource* lit = buffer(dev, D3D12_HEAP_TYPE_DEFAULT, ring_bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    ID3D12Resource* rb = buffer(dev, D3D12_HEAP_TYPE_READBACK, ring_bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
    if (!up_ring || !up_tab || !lit || !rb) { printf("no buffers\n"); return 2; }
    void* m = NULL;
    CHECK(ID3D12Resource_Map(up_ring, 0, NULL, &m)); memcpy(m, ring, ring_bytes); ID3D12Resource_Unmap(up_ring, 0, NULL);
    CHECK(ID3D12Resource_Map(up_tab, 0, NULL, &m)); memcpy(m, tab, tab_bytes); ID3D12Resource_Unmap(up_tab, 0, NULL);

    D3D12_COMMAND_QUEUE_DESC qd; memset(&qd, 0, sizeof qd); qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue* q = NULL; CHECK(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void**)&q));
    ID3D12CommandAllocator* al = NULL; CHECK(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void**)&al));
    ID3D12GraphicsCommandList* L = NULL;
    CHECK(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, al, pso, &IID_ID3D12GraphicsCommandList, (void**)&L));
    /* as ld_eg_submit records it */
    D3D12_RESOURCE_BARRIER b; memset(&b, 0, sizeof b);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = lit; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER; b.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    ID3D12GraphicsCommandList_ResourceBarrier(L, 1, &b);
    ID3D12GraphicsCommandList_SetComputeRootSignature(L, rs);
    ID3D12GraphicsCommandList_SetComputeRootShaderResourceView(L, 0, ID3D12Resource_GetGPUVirtualAddress(up_ring));
    ID3D12GraphicsCommandList_SetComputeRootShaderResourceView(L, 1, ID3D12Resource_GetGPUVirtualAddress(up_tab));
    ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(L, 2, ID3D12Resource_GetGPUVirtualAddress(lit));
    const uint32_t cst[2] = { 0, nseg };
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(L, 3, 2, cst, 0);
    ID3D12GraphicsCommandList_Dispatch(L, nseg, 1, 1);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(L, 1, &b);
    ID3D12GraphicsCommandList_CopyBufferRegion(L, rb, 0, lit, 0, ring_bytes);
    CHECK(ID3D12GraphicsCommandList_Close(L));
    ID3D12Fence* f = NULL; CHECK(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void**)&f));
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    ID3D12CommandList* lists[1] = { (ID3D12CommandList*)L };
    const LARGE_INTEGER t0 = { 0 }; (void)t0;
    ID3D12CommandQueue_ExecuteCommandLists(q, 1, lists);
    CHECK(ID3D12CommandQueue_Signal(q, f, 1));
    CHECK(ID3D12Fence_SetEventOnCompletion(f, 1, ev));
    WaitForSingleObject(ev, 20000);
    if (ID3D12Fence_GetCompletedValue(f) != 1) { printf("the GPU did not finish (device removed: 0x%08lX)\n", (unsigned long)ID3D12Device_GetDeviceRemovedReason(dev)); return 2; }
    D3D12_RANGE all = { 0, ring_bytes };
    CHECK(ID3D12Resource_Map(rb, 0, &all, &m));
    const uint8_t* out = (const uint8_t*)m;

    long long units[5] = { 0, 0, 0, 0, 0 }, vals = 0, verts = 0, copy_bad = 0, rel[4] = { 0, 0, 0, 0 };
    uint32_t maxu = 0; double max27 = 0.0;
    for (uint32_t i = 0; i < nseg; i++) {
        const seg_t* s = &segs[i];
        for (uint32_t v = 0; v < s->nv; v++) {
            const uint8_t* src = ring + s->off + v * s->stride;
            const uint8_t* got = out + s->off + v * s->stride;
            verts++;
            for (int a = 0; a < 16; a++) {
                if (s->s[a] < 0 || a == 7 || a == 8 || a == 14 || a == 15) continue;
                if (memcmp(src + 16 * s->s[a], got + 16 * s->s[a], 16)) copy_bad++;
            }
            float V[3], S[3], o27[3], o28[3], o29[3], o30[3];
            memcpy(V, src + 16 * s->s[0], 12);
            memcpy(S, src + 16 * s->s[7], 12);
            if (s->bin) {   /* (v00.36) S from the normal at its bucket's middle and the tangent in a7 */
                float nw[4], N[4], T[3];
                memcpy(nw, src + 16 * s->s[4], 16);
                for (int k = 0; k < 4; k++) N[k] = egl_bin_mid(nw[k]);
                memcpy(T, S, 12);
                egl_bin_s(N, T, S);
            }
            egl_light_vertex(&recs[i], V, S, o27, o28, o29, o30);
            float g[4];
            memcpy(g, got + 16 * s->s[7], 16);
            for (int k = 0; k < 3; k++) {
                const double d = fabs((double)g[k] - o27[k]) / (fabs((double)o27[k]) > 1.0 ? fabs((double)o27[k]) : 1.0);
                rel[d < 1e-6 ? 0 : d < 1e-4 ? 1 : d < 1e-2 ? 2 : 3]++;
                if (d > max27) max27 = d;
            }
            if (g[3] != 1.0f) copy_bad++;
            const int sl[3] = { s->s[8], s->s[14], s->s[15] };
            const float* ref[3] = { o28, o29, o30 };
            for (int a = 0; a < 3; a++) {
                if (sl[a] < 0) continue;
                memcpy(g, got + 16 * sl[a], 16);
                if (g[3] != 1.0f) copy_bad++;
                for (int k = 0; k < 3; k++) {
                    const uint32_t u = egl_units(g[k], ref[a][k]);
                    units[u == 0 ? 0 : u == 1 ? 1 : u < 4 ? 2 : u < 16 ? 3 : 4]++;
                    vals++;
                    if (u > maxu) maxu = u;
                }
            }
        }
    }
    const double nv = vals ? (double)vals : 1.0, n27 = (double)(rel[0] + rel[1] + rel[2] + rel[3]);
    printf("%u segments, %lld vertexes: slots not lit copied wrong: %lld\n", nseg, verts, copy_bad);
    printf("ids 28-30, the shader against the C reference: %lld F16 values, %.3f%% the same, %.3f%% 1 unit, %.3f%% 2-3, "
           "%.4f%% 4-15, %.4f%% 16+ (at most %u)\n", vals, 100.0 * units[0] / nv, 100.0 * units[1] / nv,
           100.0 * units[2] / nv, 100.0 * units[3] / nv, 100.0 * units[4] / nv, maxu);
    printf("id 27 relative error: %.3f%% < 1e-6, %.3f%% < 1e-4, %.4f%% < 1e-2, %.4f%% more (largest %.3g)\n",
           100.0 * rel[0] / n27, 100.0 * rel[1] / n27, 100.0 * rel[2] / n27, 100.0 * rel[3] / n27, max27);
    return copy_bad || units[4] || rel[3] ? 1 : 0;
}
