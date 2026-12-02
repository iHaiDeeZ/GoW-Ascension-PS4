#!/usr/bin/env python3
"""
gen_ld_split.py -- generate rsx_ld_split.h, LD_SPLIT: the RSX walker's Direct3D 12 recording on a
second thread ("rsx record"). Edit this file, not the header.

    python3 ascension/tools/gen_ld_split.py ps3kit/libs/video/rsx_ld_split.h

Design (logs/agents/walker-split-report.md in the project):
  * Every command list the walker records into is a PROXY (lrs_wrap_list): an object with the
    ID3D12GraphicsCommandList1 vtable whose methods append a record (opcode + arguments, arrays copied)
    to a single-producer ring instead of calling vkd3d. LD_CL(...) and direct g.list->lpVtbl calls
    both land there, so nothing that records into a list can go around it.
  * The queue's ExecuteCommandLists / Signal / Wait, command-allocator Reset, the render-target and
    depth-stencil view writes (the CPU descriptors OMSetRenderTargets / Clear*View read when they are
    RECORDED) and the release of objects records may still name go through the same ring
    (ld_q_exec, ld_q_signal, ld_q_wait, ld_alloc_reset, lrs_create_rtv/dsv, ld_obj_release).
  * One consumer thread executes the records in order on the real objects: vkd3d and RADV see exactly
    the calls, arguments and order the walker made; only the thread differs.
  * Everything else stays on the walker as before: fence reads and waits, resource creation, Map,
    shader-visible descriptor writes (read by the GPU at execution, after the submission), Present
    (after lrs_wait_queue: the frame's submission has been made).
  * Methods the renderer never calls (CopyTiles, ClearUnorderedAccessView*, ExecuteIndirect, ...) are
    not encoded: they drain the ring and call the real list on the calling thread (correct, counted).

LD_SPLIT=1 on (default off). LD_SPLIT_RING_MB (8), LD_SPLIT_SPIN_US (40: the recorder's spin before it
sleeps), LD_SPLIT_CHECK=1 (every record hashed at the call and again where it reaches D3D12, sequence
numbers checked, the producer thread checked), LD_SPLIT_LOG=<file> (a canonical text log of every call
that reaches D3D12 through the proxies and wrappers, split on or off: two runs compare with diff).
"""
import sys

# ----------------------------------------------------------------------------------------------------
# Parameter kinds:
#   ("u32", ctype, name)            4-byte value (UINT, INT, FLOAT, BOOL, enums; UINT8 widened)
#   ("u64", ctype, name)            8-byte plain value (offsets, sizes)
#   ("obj", ctype, name)            COM object pointer (logged as an id)
#   ("va",  ctype, name)            D3D12_GPU_VIRTUAL_ADDRESS
#   ("gpuh", ctype, name)           D3D12_GPU_DESCRIPTOR_HANDLE (by value)
#   ("cpuh", ctype, name)           D3D12_CPU_DESCRIPTOR_HANDLE (by value)
#   ("arr", elem, name, count_expr) const elem* with count_expr elements, may be NULL
#   ("one", elem, name)             const elem* (one element), may be NULL
#   ("blob", "void", name, bytes)   const void* with bytes bytes, may be NULL
# Element types in arrays have a logger (LOGGERS below).
# ----------------------------------------------------------------------------------------------------
L1 = "List1"   # the method is on ID3D12GraphicsCommandList1: the record names the list's List1 interface

DEFERRED = [
    ("Close", "HRESULT", []),
    ("Reset", "HRESULT", [("obj", "ID3D12CommandAllocator*", "allocator"), ("obj", "ID3D12PipelineState*", "initial_state")]),
    ("ClearState", "void", [("obj", "ID3D12PipelineState*", "pipeline_state")]),
    ("DrawInstanced", "void", [("u32", "UINT", "vertex_count"), ("u32", "UINT", "instance_count"),
                               ("u32", "UINT", "start_vertex"), ("u32", "UINT", "start_instance")]),
    ("DrawIndexedInstanced", "void", [("u32", "UINT", "index_count"), ("u32", "UINT", "instance_count"),
                                      ("u32", "UINT", "start_index"), ("u32", "INT", "base_vertex"),
                                      ("u32", "UINT", "start_instance")]),
    ("Dispatch", "void", [("u32", "UINT", "x"), ("u32", "UINT", "y"), ("u32", "UINT", "z")]),
    ("CopyBufferRegion", "void", [("obj", "ID3D12Resource*", "dst"), ("u64", "UINT64", "dst_offset"),
                                  ("obj", "ID3D12Resource*", "src"), ("u64", "UINT64", "src_offset"),
                                  ("u64", "UINT64", "byte_count")]),
    ("CopyTextureRegion", "void", [("one", "D3D12_TEXTURE_COPY_LOCATION", "dst"), ("u32", "UINT", "dst_x"),
                                   ("u32", "UINT", "dst_y"), ("u32", "UINT", "dst_z"),
                                   ("one", "D3D12_TEXTURE_COPY_LOCATION", "src"), ("one", "D3D12_BOX", "src_box")]),
    ("CopyResource", "void", [("obj", "ID3D12Resource*", "dst"), ("obj", "ID3D12Resource*", "src")]),
    ("ResolveSubresource", "void", [("obj", "ID3D12Resource*", "dst"), ("u32", "UINT", "dst_sub"),
                                    ("obj", "ID3D12Resource*", "src"), ("u32", "UINT", "src_sub"),
                                    ("u32", "DXGI_FORMAT", "format")]),
    ("IASetPrimitiveTopology", "void", [("u32", "D3D12_PRIMITIVE_TOPOLOGY", "topology")]),
    ("RSSetViewports", "void", [("u32", "UINT", "count"), ("arr", "D3D12_VIEWPORT", "viewports", "count")]),
    ("RSSetScissorRects", "void", [("u32", "UINT", "count"), ("arr", "D3D12_RECT", "rects", "count")]),
    ("OMSetBlendFactor", "void", [("arr", "FLOAT", "blend_factor", "4")]),
    ("OMSetStencilRef", "void", [("u32", "UINT", "stencil_ref")]),
    ("SetPipelineState", "void", [("obj", "ID3D12PipelineState*", "pipeline_state")]),
    ("ResourceBarrier", "void", [("u32", "UINT", "count"), ("arr", "D3D12_RESOURCE_BARRIER", "barriers", "count")]),
    ("SetDescriptorHeaps", "void", [("u32", "UINT", "count"), ("arr", "ID3D12DescriptorHeap*", "heaps", "count")]),
    ("SetComputeRootSignature", "void", [("obj", "ID3D12RootSignature*", "root_signature")]),
    ("SetGraphicsRootSignature", "void", [("obj", "ID3D12RootSignature*", "root_signature")]),
    ("SetComputeRootDescriptorTable", "void", [("u32", "UINT", "index"), ("gpuh", "D3D12_GPU_DESCRIPTOR_HANDLE", "base")]),
    ("SetGraphicsRootDescriptorTable", "void", [("u32", "UINT", "index"), ("gpuh", "D3D12_GPU_DESCRIPTOR_HANDLE", "base")]),
    ("SetComputeRoot32BitConstant", "void", [("u32", "UINT", "index"), ("u32", "UINT", "data"), ("u32", "UINT", "dst_offset")]),
    ("SetGraphicsRoot32BitConstant", "void", [("u32", "UINT", "index"), ("u32", "UINT", "data"), ("u32", "UINT", "dst_offset")]),
    ("SetComputeRoot32BitConstants", "void", [("u32", "UINT", "index"), ("u32", "UINT", "count"),
                                              ("blob", "void", "data", "(size_t)count * 4u"), ("u32", "UINT", "dst_offset")]),
    ("SetGraphicsRoot32BitConstants", "void", [("u32", "UINT", "index"), ("u32", "UINT", "count"),
                                               ("blob", "void", "data", "(size_t)count * 4u"), ("u32", "UINT", "dst_offset")]),
    ("SetComputeRootConstantBufferView", "void", [("u32", "UINT", "index"), ("va", "D3D12_GPU_VIRTUAL_ADDRESS", "address")]),
    ("SetGraphicsRootConstantBufferView", "void", [("u32", "UINT", "index"), ("va", "D3D12_GPU_VIRTUAL_ADDRESS", "address")]),
    ("SetComputeRootShaderResourceView", "void", [("u32", "UINT", "index"), ("va", "D3D12_GPU_VIRTUAL_ADDRESS", "address")]),
    ("SetGraphicsRootShaderResourceView", "void", [("u32", "UINT", "index"), ("va", "D3D12_GPU_VIRTUAL_ADDRESS", "address")]),
    ("SetComputeRootUnorderedAccessView", "void", [("u32", "UINT", "index"), ("va", "D3D12_GPU_VIRTUAL_ADDRESS", "address")]),
    ("SetGraphicsRootUnorderedAccessView", "void", [("u32", "UINT", "index"), ("va", "D3D12_GPU_VIRTUAL_ADDRESS", "address")]),
    ("IASetIndexBuffer", "void", [("one", "D3D12_INDEX_BUFFER_VIEW", "view")]),
    ("IASetVertexBuffers", "void", [("u32", "UINT", "start_slot"), ("u32", "UINT", "count"),
                                    ("arr", "D3D12_VERTEX_BUFFER_VIEW", "views", "count")]),
    ("OMSetRenderTargets", "void", [("u32", "UINT", "count"),
                                    ("arr", "D3D12_CPU_DESCRIPTOR_HANDLE", "rtvs", "(single ? (count ? 1u : 0u) : count)"),
                                    ("u32", "BOOL", "single"), ("one", "D3D12_CPU_DESCRIPTOR_HANDLE", "dsv")]),
    ("ClearDepthStencilView", "void", [("cpuh", "D3D12_CPU_DESCRIPTOR_HANDLE", "dsv"), ("u32", "D3D12_CLEAR_FLAGS", "flags"),
                                       ("u32", "FLOAT", "depth"), ("u32", "UINT8", "stencil"), ("u32", "UINT", "count"),
                                       ("arr", "D3D12_RECT", "rects", "count")]),
    ("ClearRenderTargetView", "void", [("cpuh", "D3D12_CPU_DESCRIPTOR_HANDLE", "rtv"), ("arr", "FLOAT", "color", "4"),
                                       ("u32", "UINT", "count"), ("arr", "D3D12_RECT", "rects", "count")]),
    ("BeginQuery", "void", [("obj", "ID3D12QueryHeap*", "heap"), ("u32", "D3D12_QUERY_TYPE", "type"), ("u32", "UINT", "index")]),
    ("EndQuery", "void", [("obj", "ID3D12QueryHeap*", "heap"), ("u32", "D3D12_QUERY_TYPE", "type"), ("u32", "UINT", "index")]),
    ("ResolveQueryData", "void", [("obj", "ID3D12QueryHeap*", "heap"), ("u32", "D3D12_QUERY_TYPE", "type"),
                                  ("u32", "UINT", "start"), ("u32", "UINT", "count"), ("obj", "ID3D12Resource*", "dst"),
                                  ("u64", "UINT64", "dst_offset")]),
    ("OMSetDepthBounds", "void", [("u32", "FLOAT", "lo"), ("u32", "FLOAT", "hi")], L1),
]

# Never called by the renderer today: drain, then the real list on the calling thread (exact, counted).
# (name, return type, [(C type, name)], List1?)
FALLBACK = [
    ("CopyTiles", "void", [("ID3D12Resource*", "a"), ("const D3D12_TILED_RESOURCE_COORDINATE*", "b"),
                           ("const D3D12_TILE_REGION_SIZE*", "c"), ("ID3D12Resource*", "d"), ("UINT64", "e"),
                           ("D3D12_TILE_COPY_FLAGS", "f")]),
    ("ExecuteBundle", "void", [("ID3D12GraphicsCommandList*", "a")]),
    ("SOSetTargets", "void", [("UINT", "a"), ("UINT", "b"), ("const D3D12_STREAM_OUTPUT_BUFFER_VIEW*", "c")]),
    ("ClearUnorderedAccessViewUint", "void", [("D3D12_GPU_DESCRIPTOR_HANDLE", "a"), ("D3D12_CPU_DESCRIPTOR_HANDLE", "b"),
                                              ("ID3D12Resource*", "c"), ("const UINT*", "d"), ("UINT", "e"),
                                              ("const D3D12_RECT*", "f")]),
    ("ClearUnorderedAccessViewFloat", "void", [("D3D12_GPU_DESCRIPTOR_HANDLE", "a"), ("D3D12_CPU_DESCRIPTOR_HANDLE", "b"),
                                               ("ID3D12Resource*", "c"), ("const FLOAT*", "d"), ("UINT", "e"),
                                               ("const D3D12_RECT*", "f")]),
    ("DiscardResource", "void", [("ID3D12Resource*", "a"), ("const D3D12_DISCARD_REGION*", "b")]),
    ("SetPredication", "void", [("ID3D12Resource*", "a"), ("UINT64", "b"), ("D3D12_PREDICATION_OP", "c")]),
    ("SetMarker", "void", [("UINT", "a"), ("const void*", "b"), ("UINT", "c")]),
    ("BeginEvent", "void", [("UINT", "a"), ("const void*", "b"), ("UINT", "c")]),
    ("EndEvent", "void", []),
    ("ExecuteIndirect", "void", [("ID3D12CommandSignature*", "a"), ("UINT", "b"), ("ID3D12Resource*", "c"),
                                 ("UINT64", "d"), ("ID3D12Resource*", "e"), ("UINT64", "f")]),
    ("AtomicCopyBufferUINT", "void", [("ID3D12Resource*", "a"), ("UINT64", "b"), ("ID3D12Resource*", "c"), ("UINT64", "d"),
                                      ("UINT", "e"), ("ID3D12Resource* const*", "f"),
                                      ("const D3D12_SUBRESOURCE_RANGE_UINT64*", "g")], L1),
    ("AtomicCopyBufferUINT64", "void", [("ID3D12Resource*", "a"), ("UINT64", "b"), ("ID3D12Resource*", "c"), ("UINT64", "d"),
                                        ("UINT", "e"), ("ID3D12Resource* const*", "f"),
                                        ("const D3D12_SUBRESOURCE_RANGE_UINT64*", "g")], L1),
    ("SetSamplePositions", "void", [("UINT", "a"), ("UINT", "b"), ("D3D12_SAMPLE_POSITION*", "c")], L1),
    ("ResolveSubresourceRegion", "void", [("ID3D12Resource*", "a"), ("UINT", "b"), ("UINT", "c"), ("UINT", "d"),
                                          ("ID3D12Resource*", "e"), ("UINT", "f"), ("D3D12_RECT*", "g"),
                                          ("DXGI_FORMAT", "h"), ("D3D12_RESOLVE_MODE", "i")], L1),
    ("SetViewInstanceMask", "void", [("UINT", "a")], L1),
    ("GetPrivateData", "HRESULT", [("REFGUID", "a"), ("UINT*", "b"), ("void*", "c")]),
    ("SetPrivateData", "HRESULT", [("REFGUID", "a"), ("UINT", "b"), ("const void*", "c")]),
    ("SetPrivateDataInterface", "HRESULT", [("REFGUID", "a"), ("const IUnknown*", "b")]),
    ("SetName", "HRESULT", [("const WCHAR*", "a")]),
]

# Loggers for array / pointer element types (canonical text: object ids, heap[index], buffer+offset).
LOGGERS = {
    "D3D12_VIEWPORT": "lrs_lg_viewport",
    "D3D12_RECT": "lrs_lg_rect",
    "FLOAT": "lrs_lg_float",
    "D3D12_RESOURCE_BARRIER": "lrs_lg_barrier",
    "ID3D12DescriptorHeap*": "lrs_lg_heapptr",
    "D3D12_VERTEX_BUFFER_VIEW": "lrs_lg_vbv",
    "D3D12_INDEX_BUFFER_VIEW": "lrs_lg_ibv",
    "D3D12_CPU_DESCRIPTOR_HANDLE": "lrs_lg_cpuh_p",
    "D3D12_TEXTURE_COPY_LOCATION": "lrs_lg_copyloc",
    "D3D12_BOX": "lrs_lg_box",
}

OUT = []
def P(s=""):
    OUT.append(s)


def is_l1(m):
    return len(m) > 3 and m[3] == L1


def cparam(p):
    k = p[0]
    if k in ("u32", "u64", "obj", "va", "gpuh", "cpuh"):
        return f"{p[1]} {p[2]}"
    if k in ("arr", "one"):
        el = p[1]
        if el.endswith("*"):
            return f"{el} const* {p[2]}"
        return f"const {el}* {p[2]}"
    if k == "blob":
        return f"const void* {p[2]}"
    raise ValueError(k)


def plist(params):
    return ", ".join(cparam(p) for p in params)


def alist(params):
    return ", ".join(p[2] for p in params)


def ptr_kinds(params):
    return [p for p in params if p[0] in ("arr", "one", "blob")]


def gen_layout(params):
    """Static offsets of the fixed part (after the 16-byte header): the list pointer at 0, then
    8-byte values (aligned), 4-byte values and one u32 count/nul word per pointer parameter."""
    off = 8
    lay = {}
    for p in params:
        if p[0] in ("u64", "obj", "va", "gpuh", "cpuh"):
            off = (off + 7) & ~7
            lay[p[2]] = (off, 8)
            off += 8
    for p in params:
        if p[0] == "u32":
            lay[p[2]] = (off, 4)
            off += 4
        elif p[0] in ("arr", "one", "blob"):
            lay[p[2]] = (off, 4)   # element count (bytes for blob); 0xFFFFFFFF = NULL
            off += 4
    fixed = (off + 7) & ~7
    return lay, fixed


def emit_header():
    P("/* rsx_ld_split.h -- GENERATED by ascension/tools/gen_ld_split.py; edit the generator.")
    P(" *")
    P(" * LD_SPLIT=1: the RSX walker's Direct3D 12 recording runs on a second thread, \"rsx record\". The walker")
    P(" * records into PROXY command lists (lrs_wrap_list) whose methods append each call -- opcode, arguments,")
    P(" * arrays copied -- to a single-producer ring; the recorder executes the records in order on the real")
    P(" * objects, so vkd3d and RADV see the same calls with the same arguments in the same order, on another")
    P(" * thread. The queue's ExecuteCommandLists / Signal / Wait (ld_q_exec / ld_q_signal / ld_q_wait),")
    P(" * command-allocator Reset (ld_alloc_reset), render-target / depth-stencil view writes (lrs_create_rtv /")
    P(" * lrs_create_dsv: OMSetRenderTargets and Clear*View read those CPU descriptors when RECORDED) and the")
    P(" * release of objects a record may still name (ld_obj_release, a proxy's last Release) go through the")
    P(" * same ring. Fence reads and waits, resource creation, Map, shader-visible descriptor writes (read by")
    P(" * the GPU when it runs the list, after the submission) and Present stay on the walker; Present first")
    P(" * waits until the frame's queue operations have been made (lrs_wait_queue). Command-list methods the")
    P(" * renderer never calls drain the ring and call the real list on the calling thread (counted).")
    P(" *   LD_SPLIT=1                  on (default off: no proxy, every wrapper is the direct call)")
    P(" *   LD_SPLIT_RING_MB=<n>        the ring (default 8)")
    P(" *   LD_SPLIT_SPIN_US=<us>       the recorder spins this long for work before it sleeps (default 40)")
    P(" *   LD_SPLIT_CHECK=1            each record hashed at the call and again where it reaches D3D12,")
    P(" *                               sequence numbers and the recording thread checked ([split] CHECK lines)")
    P(" *   LD_SPLIT_LOG=<file>         every call that reaches D3D12 through the proxies and the wrappers, as")
    P(" *                               canonical text (object ids, heap[index], buffer+offset), split on or off:")
    P(" *                               the logs of two runs of the same input compare with diff")
    P(" *   LD_SPLIT_AB=<seconds>       on and off in turns in one session (ON first; OFF: the proxies pass every call")
    P(" *                               to D3D12 on the walker); [split] window ON|OFF lines mark the switches")
    P(" *   g_ld_split_want             a live switch for the lab: -1 as above, 0 off, 1 on (taken at the next Present)")
    P(" * [split] every 5 s: records, the recorder's busy time per draw, ring high-water, waits either way.")
    P(" * Include once, from rsx_live_draw.c, after rsx_ld_recorder.h (g, ps3_qpc_us, the Win32 layer). */")
    P("#ifndef RSX_LD_SPLIT_H")
    P("#define RSX_LD_SPLIT_H")
    P("#include <stdint.h>")
    P("#include <string.h>")
    P("#include <stdio.h>")
    P("#include <stdlib.h>")
    P("#include <immintrin.h>")
    P("")


RUNTIME_STATE = r'''
/* ---- records -------------------------------------------------------------------------------------- */
#define LRS_HDR 16u
#define LRS_ALIGN(n) (((n) + 15u) & ~(u32)15u)
typedef struct { uint16_t op, flags; uint32_t size; uint32_t seq, hash; } lrs_hdr;   /* size: the whole record */
enum {
    LRS_OP_WRAP = 1,                /* padding to the ring's end */
    LRS_OP_Q_EXEC = 200, LRS_OP_Q_SIGNAL, LRS_OP_Q_WAIT,
    LRS_OP_A_RESET = 210,
    LRS_OP_D_RTV = 220, LRS_OP_D_DSV,
    LRS_OP_RELEASE = 230,
    LRS_OP_NOTE = 240               /* a mark in the stream (harness / log) */
};

/* ---- the proxy list ------------------------------------------------------------------------------- */
#define LRS_MAGIC 0x5250534Cu   /* "LSPR" */
typedef struct {
    const ID3D12GraphicsCommandList1Vtbl* lpVtbl;
    ID3D12GraphicsCommandList* real;      /* the list (the caller's reference moved here) */
    ID3D12GraphicsCommandList1* real1;    /* its ID3D12GraphicsCommandList1, or NULL */
    volatile LONG ref;
    u32 magic;
} lrs_list;
static const ID3D12GraphicsCommandList1Vtbl s_lrs_vtbl;
static inline int lrs_is_proxy(const void* l) { return l && *(const void* const*)l == (const void*)&s_lrs_vtbl; }
static inline ID3D12GraphicsCommandList* lrs_real(ID3D12GraphicsCommandList* l)
{
    return lrs_is_proxy(l) ? ((lrs_list*)l)->real : l;
}

/* ---- state ---------------------------------------------------------------------------------------- */
typedef struct { volatile u64 v; char pad[56]; } lrs_line;
/* Three groups on cache lines of their own: what both threads only read (set at the start), the producer's (the
 * walker writes them at every record) and the consumer's (the recorder writes them at every record) -- one line
 * shared by both would move between the two cores at every record. */
static struct {
    int mode;                   /* -1 not read; 0 off; 1 on */
    volatile int active;        /* 1: proxies and wrappers record; 0: they call the real objects */
    int check, logging, spin_us;
    u8* ring; u32 size; u64 mask;
    DWORD walker_tid;
    HANDLE thread, c_ev, p_ev;
    volatile int stop;
    int in_direct;              /* inside lrs_direct_enter ... leave */
    /* failure of a call the recorder made (Close, Reset, an allocator's Reset, Signal): written once */
    volatile LONG fail; HRESULT fail_hr; const char* fail_what;
    /* the producer (the walker) */
    _Alignas(64) u64 w, w_rec, pub, r_seen, qpos;
    u32 seq;                    /* every record's number (LD_SPLIT_CHECK compares them; wraps) */
    u64 p_records, p_bytes, p_pubs, p_syncs, p_wakes, p_fallbacks, p_passthru, p_direct;
    u64 p_full_n, p_full_us, p_qwait_n, p_qwait_us, p_drain_n, p_drain_us, p_create_drains;
    /* the consumer (the recorder); read by the walker for the 5 s line (aligned 64-bit, relaxed) */
    _Alignas(64) volatile u64 c_records, c_busy_us, c_batches, c_sleeps, c_timeouts, c_hiwater, c_exec, c_signal;
    volatile u64 c_bad_hash, c_bad_seq, c_foreign_push;
    u32 c_seq;
    _Alignas(64) char end_;
} s_lrs = { .mode = -1 };
static lrs_line s_lrs_wpub __attribute__((aligned(64)));    /* published write position (producer -> consumer) */
static lrs_line s_lrs_r __attribute__((aligned(64)));       /* executed position (consumer -> producer) */
static lrs_line s_lrs_csleep __attribute__((aligned(64)));  /* the consumer sleeps / may sleep */
static lrs_line s_lrs_pwait __attribute__((aligned(64)));   /* the producer waits for this position (0: no) */

static void lrs_log_open(void);
static void lrs_exec(const u8* rec);
static inline int lrs_on(void) { return s_lrs.active; }
static void lrs_fail(HRESULT hr, const char* what)
{
    if (__atomic_load_n(&s_lrs.fail, __ATOMIC_ACQUIRE)) return;
    s_lrs.fail_hr = hr; s_lrs.fail_what = what;
    __atomic_store_n(&s_lrs.fail, 1, __ATOMIC_RELEASE);
}
/* 1 and the HRESULT / call when a call the recorder made failed (the walker then fails as it would have) */
static int lrs_failed(HRESULT* hr, const char** what)
{
    if (!__atomic_load_n(&s_lrs.fail, __ATOMIC_ACQUIRE)) return 0;
    *hr = s_lrs.fail_hr; *what = s_lrs.fail_what;
    return 1;
}

/* ---- the ring: producer side ----------------------------------------------------------------------- */
static void lrs_wake_consumer(void) { s_lrs.p_wakes++; SetEvent(s_lrs.c_ev); }
/* Make everything recorded visible to the recorder (release), waking it if it sleeps. The cheap form
 * (per draw call / every 2 KB) may miss a consumer that goes to sleep at that very moment: its sleep is
 * bounded (1 ms). lrs_publish_sync never misses it (queue operations and every wait use it). */
static inline void lrs_publish(void)
{
    if (s_lrs.w == s_lrs.pub) return;
    s_lrs.pub = s_lrs.w;
    __atomic_store_n(&s_lrs_wpub.v, s_lrs.w, __ATOMIC_RELEASE);
    s_lrs.p_pubs++;
    if (__atomic_load_n(&s_lrs_csleep.v, __ATOMIC_RELAXED)) lrs_wake_consumer();
}
static void lrs_publish_sync(void)
{
    s_lrs.pub = s_lrs.w;
    __atomic_store_n(&s_lrs_wpub.v, s_lrs.w, __ATOMIC_SEQ_CST);
    s_lrs.p_syncs++;
    if (__atomic_load_n(&s_lrs_csleep.v, __ATOMIC_SEQ_CST)) lrs_wake_consumer();
}
/* The walker waits until the recorder has executed everything before ring position pos. */
static void lrs_wait_pos(u64 pos, u64* n, u64* us)
{
    extern unsigned long long ps3_qpc_us(void);
    if (__atomic_load_n(&s_lrs_r.v, __ATOMIC_ACQUIRE) >= pos) return;
    lrs_publish_sync();
    const unsigned long long t0 = ps3_qpc_us();
    for (unsigned s = 0;; s++) {
        if (__atomic_load_n(&s_lrs_r.v, __ATOMIC_ACQUIRE) >= pos) break;
        if (s < 4096u) { _mm_pause(); continue; }
        __atomic_store_n(&s_lrs_pwait.v, pos, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&s_lrs_r.v, __ATOMIC_SEQ_CST) < pos) WaitForSingleObject(s_lrs.p_ev, 1);
        __atomic_store_n(&s_lrs_pwait.v, 0, __ATOMIC_RELAXED);
        if (__atomic_load_n(&s_lrs.stop, __ATOMIC_ACQUIRE) == 2) break;   /* the recorder is gone */
    }
    (*n)++; *us += ps3_qpc_us() - t0;
}
/* Room for a record of size bytes (a multiple of 16) at the write position; returns where it goes. */
static u8* lrs_reserve_slow(u32 size);
static inline u8* lrs_reserve(u32 size)
{
    const u64 w = s_lrs.w;
    const u32 off = (u32)(w & s_lrs.mask);
    if (__builtin_expect(off + size > s_lrs.size || w + size - s_lrs.r_seen > s_lrs.size, 0))
        return lrs_reserve_slow(size);
    s_lrs.w_rec = w;
    return s_lrs.ring + off;
}
static u8* lrs_reserve_slow(u32 size)
{
    u64 w = s_lrs.w;
    u32 off = (u32)(w & s_lrs.mask);
    const u32 pad = off + size > s_lrs.size ? s_lrs.size - off : 0u;
    if (w + pad + size - s_lrs.r_seen > s_lrs.size) {
        s_lrs.r_seen = __atomic_load_n(&s_lrs_r.v, __ATOMIC_ACQUIRE);
        if (w + pad + size - s_lrs.r_seen > s_lrs.size) {
            lrs_wait_pos(w + pad + size - s_lrs.size, &s_lrs.p_full_n, &s_lrs.p_full_us);
            s_lrs.r_seen = __atomic_load_n(&s_lrs_r.v, __ATOMIC_ACQUIRE);
        }
    }
    if (pad) {   /* no record wraps: a WRAP record fills the ring's end */
        lrs_hdr* h = (lrs_hdr*)(s_lrs.ring + off);
        h->op = LRS_OP_WRAP; h->flags = 0; h->size = pad; h->seq = ++s_lrs.seq; h->hash = 0;
        w += pad; off = 0;
        s_lrs.w = w;
    }
    s_lrs.w_rec = w;
    return s_lrs.ring + off;
}
static void lrs_check_thread(void);
#define LRS_PUB_BYTES 2048u
static inline void lrs_commit(u8* p, u32 size, u32 op, u32 hash)
{
    lrs_hdr* h = (lrs_hdr*)p;
    h->op = (uint16_t)op; h->flags = 0; h->size = size; h->seq = ++s_lrs.seq; h->hash = hash;
    s_lrs.w = s_lrs.w_rec + size;
    s_lrs.p_records++; s_lrs.p_bytes += size;
    if (__builtin_expect(s_lrs.check, 0)) lrs_check_thread();
    if (s_lrs.w - s_lrs.pub >= LRS_PUB_BYTES) lrs_publish();
}
static inline void lrs_put(u8* p, u32 off, const void* v, u32 n) { memcpy(p + off, v, n); }
static inline u32 lrs_get32(const u8* p, u32 off) { u32 v; memcpy(&v, p + off, 4); return v; }
static inline u64 lrs_get64(const u8* p, u32 off) { u64 v; memcpy(&v, p + off, 8); return v; }
/* everything recorded so far is executed */
static void lrs_drain(void)
{
    if (!s_lrs.active || !s_lrs.thread) return;
    lrs_wait_pos(s_lrs.w, &s_lrs.p_drain_n, &s_lrs.p_drain_us);
}
/* the queue operations recorded so far are made (before Present: the frame is on the queue) */
static void lrs_wait_queue(void)
{
    if (!s_lrs.active || !s_lrs.thread) return;
    lrs_wait_pos(s_lrs.qpos, &s_lrs.p_qwait_n, &s_lrs.p_qwait_us);
}
/* A walker event the guest can see (a label, a report, a flip, the end of a pass): what is recorded
 * goes to the recorder now (the walker may stop for a while). */
static inline void lrs_publish_pending(void) { if (s_lrs.active && s_lrs.w != s_lrs.pub) lrs_publish(); }

/* ---- hashing (LD_SPLIT_CHECK) and the thread check -------------------------------------------------- */
typedef struct { u64 h; } lrs_hs;
static inline void lrs_hb(lrs_hs* s, const void* p, size_t n)
{
    const unsigned char* b = (const unsigned char*)p;
    for (size_t i = 0; i < n; i++) s->h = (s->h ^ b[i]) * 1099511628211ull;
}
static inline u32 lrs_hfin(const lrs_hs* s) { return (u32)(s->h ^ (s->h >> 32)) | 1u; }
static void lrs_check_thread(void)
{
    if (GetCurrentThreadId() != s_lrs.walker_tid) {
        if (s_lrs.c_foreign_push++ < 8)
            fprintf(stderr, "[split] CHECK: a record made on thread %lu, not the walker (%lu)%c",
                    (unsigned long)GetCurrentThreadId(), (unsigned long)s_lrs.walker_tid, 10);
    }
}
static const char* lrs_op_name(u32 op);
static void lrs_bad_hash(u32 op, u32 seq, u32 want, u32 got)
{
    if (s_lrs.c_bad_hash++ < 8)
        fprintf(stderr, "[split] CHECK MISMATCH: record %u (%s): hash at the call %08x, as executed %08x%c",
                seq, lrs_op_name(op), want, got, 10);
}
'''

LOGGING = r'''
/* ---- LD_SPLIT_LOG: canonical text of every call that reaches D3D12 --------------------------------- */
static FILE* s_lrs_log;
static struct { const void* k; u32 id; } s_lrs_ids[65536];
static u32 s_lrs_nid;
typedef struct { u64 cpu0, gpu0; u32 step, n; char name[12]; } lrs_lheap;
typedef struct { u64 va0, bytes; char name[12]; } lrs_lbuf;
static lrs_lheap s_lrs_heaps[16]; static u32 s_lrs_nheaps;
static lrs_lbuf s_lrs_bufs[32]; static u32 s_lrs_nbufs;
static inline u32 lrs_idslot(const void* k) { u64 h = (u64)(uintptr_t)k; h ^= h >> 29; h *= 0x9E3779B97F4A7C15ull; return (u32)(h >> 48); }
/* An object's id: its first appearance in the log (a released object's slot is forgotten). */
static u32 lrs_id(const void* k)
{
    if (!k) return 0;
    for (u32 i = lrs_idslot(k), n = 0; n < 65536u; n++, i = (i + 1u) & 65535u) {
        if (s_lrs_ids[i].k == k) return s_lrs_ids[i].id;
        if (!s_lrs_ids[i].k) { s_lrs_ids[i].k = k; s_lrs_ids[i].id = ++s_lrs_nid; return s_lrs_nid; }
    }
    return 0xFFFFFFFFu;
}
static void lrs_id_forget(const void* k)
{
    for (u32 i = lrs_idslot(k), n = 0; n < 65536u; n++, i = (i + 1u) & 65535u) {
        if (s_lrs_ids[i].k == k) { s_lrs_ids[i].k = (const void*)(uintptr_t)1; return; }   /* a tombstone */
        if (!s_lrs_ids[i].k) return;
    }
}
/* Named descriptor heaps and buffers: handles as heap[index], addresses as buffer+offset. */
static void lrs_log_heap(const char* name, ID3D12DescriptorHeap* h, u32 step, u32 n, int gpu)
{
    if (!h || s_lrs_nheaps >= 16) return;
    lrs_lheap* e = &s_lrs_heaps[s_lrs_nheaps++];
    D3D12_CPU_DESCRIPTOR_HANDLE c; D3D12_GPU_DESCRIPTOR_HANDLE gh;
    h->lpVtbl->GetCPUDescriptorHandleForHeapStart(h, &c); e->cpu0 = (u64)c.ptr;
    e->gpu0 = 0;
    if (gpu) { h->lpVtbl->GetGPUDescriptorHandleForHeapStart(h, &gh); e->gpu0 = gh.ptr; }
    e->step = step; e->n = n;
    snprintf(e->name, sizeof e->name, "%s", name);
}
static void lrs_log_buffer(const char* name, ID3D12Resource* r, u64 bytes)
{
    if (!r || s_lrs_nbufs >= 32) return;
    lrs_lbuf* e = &s_lrs_bufs[s_lrs_nbufs++];
    e->va0 = r->lpVtbl->GetGPUVirtualAddress(r); e->bytes = bytes;
    snprintf(e->name, sizeof e->name, "%s", name);
}
static void lrs_lg_obj(const void* p) { fprintf(s_lrs_log, " #%u", lrs_id(p)); }
static void lrs_lg_u32(u32 v) { fprintf(s_lrs_log, " %u", v); }
static void lrs_lg_u64(u64 v) { fprintf(s_lrs_log, " %llu", (unsigned long long)v); }
static void lrs_lg_va(u64 va)
{
    if (!va) { fprintf(s_lrs_log, " va0"); return; }
    for (u32 i = 0; i < s_lrs_nbufs; i++)
        if (va >= s_lrs_bufs[i].va0 && va - s_lrs_bufs[i].va0 < s_lrs_bufs[i].bytes) {
            fprintf(s_lrs_log, " %s+%llu", s_lrs_bufs[i].name, (unsigned long long)(va - s_lrs_bufs[i].va0)); return;
        }
    fprintf(s_lrs_log, " va#%u", lrs_id((const void*)(uintptr_t)va));
}
static void lrs_lg_gpuh(u64 h)
{
    for (u32 i = 0; i < s_lrs_nheaps; i++)
        if (s_lrs_heaps[i].gpu0 && h >= s_lrs_heaps[i].gpu0 && (h - s_lrs_heaps[i].gpu0) / s_lrs_heaps[i].step < s_lrs_heaps[i].n) {
            fprintf(s_lrs_log, " %s[%llu]", s_lrs_heaps[i].name, (unsigned long long)((h - s_lrs_heaps[i].gpu0) / s_lrs_heaps[i].step));
            return;
        }
    fprintf(s_lrs_log, " gh#%u", lrs_id((const void*)(uintptr_t)h));
}
static void lrs_lg_cpuh(u64 h)
{
    for (u32 i = 0; i < s_lrs_nheaps; i++)
        if (h >= s_lrs_heaps[i].cpu0 && (h - s_lrs_heaps[i].cpu0) / s_lrs_heaps[i].step < s_lrs_heaps[i].n) {
            fprintf(s_lrs_log, " %s[%llu]", s_lrs_heaps[i].name, (unsigned long long)((h - s_lrs_heaps[i].cpu0) / s_lrs_heaps[i].step));
            return;
        }
    fprintf(s_lrs_log, " ch#%u", lrs_id((const void*)(uintptr_t)h));
}
static void lrs_lg_f(FLOAT f) { u32 b; memcpy(&b, &f, 4); fprintf(s_lrs_log, " f%08x", b); }
static void lrs_lg_viewport(const D3D12_VIEWPORT* v)
{ lrs_lg_f(v->TopLeftX); lrs_lg_f(v->TopLeftY); lrs_lg_f(v->Width); lrs_lg_f(v->Height); lrs_lg_f(v->MinDepth); lrs_lg_f(v->MaxDepth); }
static void lrs_lg_rect(const D3D12_RECT* r) { fprintf(s_lrs_log, " (%ld,%ld,%ld,%ld)", (long)r->left, (long)r->top, (long)r->right, (long)r->bottom); }
static void lrs_lg_float(const FLOAT* f) { lrs_lg_f(*f); }
static void lrs_lg_barrier(const D3D12_RESOURCE_BARRIER* b)
{
    fprintf(s_lrs_log, " {t%u f%u", (u32)b->Type, (u32)b->Flags);
    if (b->Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
        fprintf(s_lrs_log, " #%u s%u %x>%x", lrs_id(b->Transition.pResource), b->Transition.Subresource,
                (u32)b->Transition.StateBefore, (u32)b->Transition.StateAfter);
    else if (b->Type == D3D12_RESOURCE_BARRIER_TYPE_ALIASING)
        fprintf(s_lrs_log, " #%u #%u", lrs_id(b->Aliasing.pResourceBefore), lrs_id(b->Aliasing.pResourceAfter));
    else fprintf(s_lrs_log, " #%u", lrs_id(b->UAV.pResource));
    fprintf(s_lrs_log, "}");
}
static void lrs_lg_heapptr(ID3D12DescriptorHeap* const* h) { lrs_lg_obj(*h); }
static void lrs_lg_vbv(const D3D12_VERTEX_BUFFER_VIEW* v) { lrs_lg_va(v->BufferLocation); lrs_lg_u32(v->SizeInBytes); lrs_lg_u32(v->StrideInBytes); }
static void lrs_lg_ibv(const D3D12_INDEX_BUFFER_VIEW* v) { lrs_lg_va(v->BufferLocation); lrs_lg_u32(v->SizeInBytes); lrs_lg_u32((u32)v->Format); }
static void lrs_lg_cpuh_p(const D3D12_CPU_DESCRIPTOR_HANDLE* h) { lrs_lg_cpuh((u64)h->ptr); }
static void lrs_lg_copyloc(const D3D12_TEXTURE_COPY_LOCATION* c)
{
    fprintf(s_lrs_log, " {#%u t%u", lrs_id(c->pResource), (u32)c->Type);
    if (c->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX) fprintf(s_lrs_log, " s%u", c->SubresourceIndex);
    else {
        const D3D12_PLACED_SUBRESOURCE_FOOTPRINT* f = &c->PlacedFootprint;
        fprintf(s_lrs_log, " o%llu f%u %ux%ux%u p%u", (unsigned long long)f->Offset, (u32)f->Footprint.Format,
                f->Footprint.Width, f->Footprint.Height, f->Footprint.Depth, f->Footprint.RowPitch);
    }
    fprintf(s_lrs_log, "}");
}
static void lrs_lg_box(const D3D12_BOX* b) { fprintf(s_lrs_log, " [%u,%u,%u,%u,%u,%u]", b->left, b->top, b->front, b->right, b->bottom, b->back); }
static void lrs_lg_begin(const char* name, const void* obj) { fprintf(s_lrs_log, "%s #%u", name, lrs_id(obj)); }
static void lrs_lg_end(void) { fputc(10, s_lrs_log); }
static void lrs_log_open(void)
{
    const char* p = getenv("LD_SPLIT_LOG");
    if (!p || !p[0]) return;
    s_lrs_log = fopen(p, "w");
    if (!s_lrs_log) { fprintf(stderr, "[split] LD_SPLIT_LOG: cannot write %s%c", p, 10); return; }
    setvbuf(s_lrs_log, NULL, _IOFBF, 1u << 20);
    s_lrs.logging = 1;
    fprintf(stderr, "[split] LD_SPLIT_LOG: every D3D12 call through the proxies and wrappers into %s%c", p, 10);
}
'''


def enc_size_expr(params, fixed):
    parts = [str(fixed)]
    for p in ptr_kinds(params):
        n = p[2]
        if p[0] == "arr":
            parts.append(f"({n} ? (((u32)({p[3]}) * (u32)sizeof(*{n}) + 7u) & ~7u) : 0u)")
        elif p[0] == "one":
            parts.append(f"({n} ? (((u32)sizeof(*{n}) + 7u) & ~7u) : 0u)")
        elif p[0] == "blob":
            parts.append(f"({n} ? (((u32)({p[3]}) + 7u) & ~7u) : 0u)")
    return " + ".join(parts)


def emit_deferred(m):
    name, ret, params = m[0], m[1], m[2]
    l1 = is_l1(m)
    lay, fixed = gen_layout(params)
    LT = "ID3D12GraphicsCommandList1*" if l1 else "ID3D12GraphicsCommandList*"
    op = f"LRS_L_{name}"
    args = alist(params)
    # hash of the arguments (the same canonical bytes on both sides)
    P(f"static u32 lrs_h_{name}({plist(params) if params else 'void'})")
    P("{")
    P(f"    lrs_hs s = {{ 1469598103934665603ull ^ {op} }};")
    for p in params:
        k, n = p[0], p[2]
        if k in ("u32", "u64", "obj", "va", "gpuh", "cpuh"):
            P(f"    lrs_hb(&s, &{n}, sizeof {n});")
        elif k == "arr":
            P(f"    {{ const u32 c_ = {n} ? (u32)({p[3]}) : 0xFFFFFFFFu; lrs_hb(&s, &c_, 4); if ({n}) lrs_hb(&s, {n}, (size_t)c_ * sizeof *{n}); }}")
        elif k == "one":
            P(f"    {{ const u32 c_ = {n} ? 1u : 0xFFFFFFFFu; lrs_hb(&s, &c_, 4); if ({n}) lrs_hb(&s, {n}, sizeof *{n}); }}")
        elif k == "blob":
            P(f"    {{ const u32 c_ = {n} ? (u32)({p[3]}) : 0xFFFFFFFFu; lrs_hb(&s, &c_, 4); if ({n}) lrs_hb(&s, {n}, c_); }}")
    P("    return lrs_hfin(&s);")
    P("}")
    # encoder
    P(f"static void lrs_e_{name}({LT} L{', ' + plist(params) if params else ''})")
    P("{")
    P(f"    const u32 size = LRS_ALIGN(LRS_HDR + {enc_size_expr(params, fixed)});")
    P("    u8* p = lrs_reserve(size);")
    P("    u8* q = p + LRS_HDR;")
    P("    memcpy(q, &L, 8);")
    for p in params:
        k, n = p[0], p[2]
        off, sz = lay[n]
        if k in ("u64", "obj", "va", "gpuh", "cpuh"):
            P(f"    memcpy(q + {off}, &{n}, 8);")
        elif k == "u32":
            if p[1] == "UINT8":
                P(f"    {{ const u32 v_ = {n}; memcpy(q + {off}, &v_, 4); }}")
            else:
                P(f"    memcpy(q + {off}, &{n}, 4);")
    P(f"    u32 at = {fixed};")
    for p in ptr_kinds(params):
        k, n = p[0], p[2]
        off, _ = lay[n]
        if k == "arr":
            P(f"    {{ const u32 c_ = {n} ? (u32)({p[3]}) : 0xFFFFFFFFu; memcpy(q + {off}, &c_, 4);")
            P(f"      if ({n} && c_) {{ memcpy(q + at, {n}, (size_t)c_ * sizeof *{n}); at += ((u32)(c_ * sizeof *{n}) + 7u) & ~7u; }} }}")
        elif k == "one":
            P(f"    {{ const u32 c_ = {n} ? 1u : 0xFFFFFFFFu; memcpy(q + {off}, &c_, 4);")
            P(f"      if ({n}) {{ memcpy(q + at, {n}, sizeof *{n}); at += ((u32)sizeof *{n} + 7u) & ~7u; }} }}")
        elif k == "blob":
            P(f"    {{ const u32 c_ = {n} ? (u32)({p[3]}) : 0xFFFFFFFFu; memcpy(q + {off}, &c_, 4);")
            P(f"      if ({n} && c_) {{ memcpy(q + at, {n}, c_); at += (c_ + 7u) & ~7u; }} }}")
    P("    (void)at;")
    hash_call = f"lrs_h_{name}({args})" if params else f"lrs_h_{name}()"
    P(f"    lrs_commit(p, size, {op}, __builtin_expect(s_lrs.check, 0) ? {hash_call} : 0u);")
    if name in ("DrawInstanced", "DrawIndexedInstanced", "Dispatch"):
        P("    lrs_publish();   /* a draw's records go to the recorder together */")
    P("}")


def emit_logger_line(name, params, objexpr):
    """C statements that log one call (s_lrs_log open), the argument variables in scope."""
    s = [f"lrs_lg_begin(\"{name}\", {objexpr});"]
    for p in params:
        k, n = p[0], p[2]
        if k == "u32":
            if p[1] == "FLOAT":
                s.append(f"lrs_lg_f({n});")
            else:
                s.append(f"lrs_lg_u32((u32){n});")
        elif k == "u64":
            s.append(f"lrs_lg_u64((u64){n});")
        elif k == "obj":
            s.append(f"lrs_lg_obj({n});")
        elif k == "va":
            s.append(f"lrs_lg_va((u64){n});")
        elif k == "gpuh":
            s.append(f"lrs_lg_gpuh((u64){n}.ptr);")
        elif k == "cpuh":
            s.append(f"lrs_lg_cpuh((u64){n}.ptr);")
        elif k in ("arr", "one"):
            el = p[1]
            cnt = p[3] if k == "arr" else "1"
            if el in LOGGERS:
                s.append(f"if (!{n}) fprintf(s_lrs_log, \" null\"); else {{ fprintf(s_lrs_log, \" [\"); "
                         f"for (u32 i_ = 0; i_ < (u32)({cnt}); i_++) {LOGGERS[el]}(&{n}[i_]); fprintf(s_lrs_log, \" ]\"); }}")
            else:
                raise ValueError("no logger for " + el)
        elif k == "blob":
            s.append(f"if (!{n}) fprintf(s_lrs_log, \" null\"); else {{ fprintf(s_lrs_log, \" <\"); "
                     f"for (u32 i_ = 0; i_ < (u32)({p[3]}) / 4u; i_++) {{ u32 w_; memcpy(&w_, (const u8*){n} + i_ * 4u, 4); fprintf(s_lrs_log, \" %08x\", w_); }} fprintf(s_lrs_log, \" >\"); }}")
    s.append("lrs_lg_end();")
    return " ".join(s)


def emit_decoder_case(m):
    name, ret, params = m[0], m[1], m[2]
    l1 = is_l1(m)
    lay, fixed = gen_layout(params)
    LT = "ID3D12GraphicsCommandList1*" if l1 else "ID3D12GraphicsCommandList*"
    P(f"    case LRS_L_{name}: {{")
    P(f"        {LT} L; memcpy(&L, q, 8);")
    for p in params:
        k, n = p[0], p[2]
        off, _ = lay[n]
        if k in ("u64", "obj", "va", "gpuh", "cpuh"):
            P(f"        {p[1]} {n}; memcpy(&{n}, q + {off}, 8);")
        elif k == "u32":
            if p[1] == "UINT8":
                P(f"        const UINT8 {n} = (UINT8)lrs_get32(q, {off});")
            else:
                P(f"        {p[1]} {n}; memcpy(&{n}, q + {off}, 4);")
    if ptr_kinds(params):
        P(f"        u32 at = {fixed};")
    for p in ptr_kinds(params):
        k, n = p[0], p[2]
        off, _ = lay[n]
        if k == "arr":
            el = p[1]
            ct = f"{el} const*" if el.endswith("*") else f"const {el}*"
            P(f"        const u32 {n}_c = lrs_get32(q, {off});")
            P(f"        {ct} {n} = {n}_c == 0xFFFFFFFFu ? NULL : ({ct})(q + at);")
            P(f"        if ({n}) at += ((u32)({n}_c * sizeof *{n}) + 7u) & ~7u;")
        elif k == "one":
            el = p[1]
            P(f"        const {el}* {n} = lrs_get32(q, {off}) == 0xFFFFFFFFu ? NULL : (const {el}*)(q + at);")
            P(f"        if ({n}) at += ((u32)sizeof *{n} + 7u) & ~7u;")
        elif k == "blob":
            P(f"        const u32 {n}_c = lrs_get32(q, {off});")
            P(f"        const void* {n} = {n}_c == 0xFFFFFFFFu ? NULL : (const void*)(q + at);")
            P(f"        if ({n}) at += ({n}_c + 7u) & ~7u;")
    if ptr_kinds(params):
        P("        (void)at;")
    args = alist(params)
    P(f"        if (s_lrs.check) {{ const u32 h_ = lrs_h_{name}({args}); if (h_ != h->hash) lrs_bad_hash(h->op, h->seq, h->hash, h_); }}")
    P(f"        if (s_lrs.logging) {{ {emit_logger_line(name, params, 'L')} }}")
    call = f"L->lpVtbl->{name}(L{', ' + args if args else ''})"
    if ret == "HRESULT":
        P(f"        const HRESULT hr_ = {call};")
        P(f"        if (FAILED(hr_)) lrs_fail(hr_, \"{name}\");")
    else:
        P(f"        {call};")
    P("        break; }")


def emit_proxy(m):
    name, ret, params = m[0], m[1], m[2]
    l1 = is_l1(m)
    real = "self_->real1" if l1 else "self_->real"
    args = alist(params)
    sig = f"ID3D12GraphicsCommandList1* This{', ' + plist(params) if params else ''}"
    P(f"static {ret} STDMETHODCALLTYPE lrs_px_{name}({sig})")
    P("{")
    P("    lrs_list* self_ = (lrs_list*)This;")
    if l1:
        P("    if (!self_->real1) return;")
    P("    if (__builtin_expect(s_lrs.active, 1)) {")
    P(f"        lrs_e_{name}({real}{', ' + args if args else ''});")
    if ret == "HRESULT":
        P("        return S_OK;")
    else:
        P("        return;")
    P("    }")
    P("    s_lrs.p_passthru++;")
    P(f"    if (s_lrs.logging) {{ {emit_logger_line(name, params, real)} }}")
    call = f"{real}->lpVtbl->{name}({real}{', ' + args if args else ''})"
    if ret == "HRESULT":
        P(f"    return {call};")
    else:
        P(f"    {call};")
    P("}")


def emit_fallback(m):
    name, ret, params = m[0], m[1], m[2]
    l1 = is_l1(m)
    real = "self_->real1" if l1 else "self_->real"
    args = ", ".join(n for _, n in params)
    sig = "ID3D12GraphicsCommandList1* This" + "".join(f", {t} {n}" for t, n in params)
    P(f"static {ret} STDMETHODCALLTYPE lrs_px_{name}({sig})")
    P("{")
    P("    lrs_list* self_ = (lrs_list*)This;")
    if l1:
        if ret == "void":
            P("    if (!self_->real1) return;")
        else:
            P("    if (!self_->real1) return E_NOINTERFACE;")
    P(f"    lrs_fallback(\"{name}\");")
    P(f"    if (s_lrs.logging) {{ lrs_lg_begin(\"{name} (direct)\", {real}); lrs_lg_end(); }}")
    call = f"{real}->lpVtbl->{name}({real}{', ' + args if args else ''})"
    if ret == "void":
        P(f"    {call};")
    else:
        P(f"    return {call};")
    P("}")


SPECIAL = r'''
/* ---- the proxy's IUnknown and the methods that never record ---------------------------------------- */
static const GUID LRS_IID_UNKNOWN = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID LRS_IID_OBJECT = { 0xc4fec28f, 0x7966, 0x4e95, { 0x9f, 0x94, 0xf4, 0x31, 0xcb, 0x56, 0xc3, 0xb8 } };
static const GUID LRS_IID_CHILD = { 0x905db94b, 0xa00c, 0x4140, { 0x9d, 0xf5, 0x2b, 0x64, 0xca, 0x9e, 0xa3, 0x57 } };
static const GUID LRS_IID_CLIST = { 0x7116d91c, 0xe7e4, 0x47ce, { 0xb8, 0xc6, 0xec, 0x81, 0x68, 0xf4, 0x37, 0xe5 } };
static const GUID LRS_IID_GLIST = { 0x5b160d0f, 0xac1b, 0x4185, { 0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55 } };
static const GUID LRS_IID_GLIST1 = { 0x553103fb, 0x1fe7, 0x4557, { 0xbb, 0x38, 0x94, 0x6d, 0x7d, 0x0e, 0x7c, 0xa7 } };
static int lrs_guid_eq(const GUID* a, const GUID* b) { return memcmp(a, b, sizeof *a) == 0; }
static ULONG STDMETHODCALLTYPE lrs_px_AddRef(ID3D12GraphicsCommandList1* This)
{
    return (ULONG)InterlockedIncrement(&((lrs_list*)This)->ref);
}
static void ld_obj_release(IUnknown* o);
static ULONG STDMETHODCALLTYPE lrs_px_Release(ID3D12GraphicsCommandList1* This)
{
    lrs_list* self_ = (lrs_list*)This;
    const LONG r = InterlockedDecrement(&self_->ref);
    if (r == 0) {
        /* records still name the real list: released after them, on the recorder (or now when passing through) */
        if (self_->real1) ld_obj_release((IUnknown*)self_->real1);
        ld_obj_release((IUnknown*)self_->real);
        self_->magic = 0; self_->lpVtbl = NULL;
        free(self_);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE lrs_px_QueryInterface(ID3D12GraphicsCommandList1* This, REFIID riid, void** out)
{
    lrs_list* self_ = (lrs_list*)This;
    const GUID* g_ = (const GUID*)riid;
    if ((lrs_guid_eq(g_, &LRS_IID_GLIST1) && self_->real1) || lrs_guid_eq(g_, &LRS_IID_GLIST) || lrs_guid_eq(g_, &LRS_IID_CLIST) ||
        lrs_guid_eq(g_, &LRS_IID_CHILD) || lrs_guid_eq(g_, &LRS_IID_OBJECT) || lrs_guid_eq(g_, &LRS_IID_UNKNOWN)) {
        lrs_px_AddRef(This);
        *out = This;
        return S_OK;
    }
    static int said;
    if (said++ < 4) fprintf(stderr, "[split] QueryInterface of a proxy command list for an interface it does not have%c", 10);
    *out = NULL;
    return E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE lrs_px_GetDevice(ID3D12GraphicsCommandList1* This, REFIID riid, void** device)
{
    lrs_list* self_ = (lrs_list*)This;
    return self_->real->lpVtbl->GetDevice(self_->real, riid, device);   /* immutable: any thread */
}
static D3D12_COMMAND_LIST_TYPE STDMETHODCALLTYPE lrs_px_GetType(ID3D12GraphicsCommandList1* This)
{
    lrs_list* self_ = (lrs_list*)This;
    return self_->real->lpVtbl->GetType(self_->real);
}
/* A method that is not recorded: everything before it executed, then the real list on this thread. */
static void lrs_fallback(const char* name)
{
    if (!s_lrs.active) return;
    s_lrs.p_fallbacks++;
    if (s_lrs.p_fallbacks <= 4) fprintf(stderr, "[split] %s: not recorded; the ring drained and the real list called%c", name, 10);
    lrs_drain();
}
'''


QUEUE = r'''
/* ---- queue, allocator, views, lifetime --------------------------------------------------------------- */
static void lrs_note_queue_op(void) { s_lrs.qpos = s_lrs.w; lrs_publish_sync(); }
#define LRS_MAX_LISTS 4200u
/* ExecuteCommandLists: the proxies' real lists, in order. */
static void ld_q_exec(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* lists)
{
    if (!s_lrs.active) {
        static ID3D12CommandList* real[LRS_MAX_LISTS];
        ID3D12CommandList* const* use = lists;
        int any = 0;
        for (UINT i = 0; i < n; i++) any |= lrs_is_proxy(lists[i]);
        if (any && n <= LRS_MAX_LISTS) {
            for (UINT i = 0; i < n; i++) real[i] = (ID3D12CommandList*)lrs_real((ID3D12GraphicsCommandList*)lists[i]);
            use = real;
        }
        if (s_lrs.logging) { lrs_lg_begin("ExecuteCommandLists", q); for (UINT i = 0; i < n; i++) lrs_lg_obj(use[i]); lrs_lg_end(); }
        q->lpVtbl->ExecuteCommandLists(q, n, use);
        return;
    }
    const u32 size = LRS_ALIGN(LRS_HDR + 16u + 8u * n);
    u8* p = lrs_reserve(size);
    u8* d = p + LRS_HDR;
    memcpy(d, &q, 8); memcpy(d + 8, &n, 4);
    lrs_hs s = { 1469598103934665603ull ^ LRS_OP_Q_EXEC };
    for (UINT i = 0; i < n; i++) {
        ID3D12CommandList* r = (ID3D12CommandList*)lrs_real((ID3D12GraphicsCommandList*)lists[i]);
        memcpy(d + 16u + 8u * i, &r, 8);
        if (s_lrs.check) lrs_hb(&s, &r, 8);
    }
    lrs_commit(p, size, LRS_OP_Q_EXEC, s_lrs.check ? lrs_hfin(&s) : 0u);
    lrs_note_queue_op();
}
static HRESULT lrs_q_fence_op(u32 op, ID3D12CommandQueue* q, ID3D12Fence* f, UINT64 v)
{
    if (!s_lrs.active) {
        if (s_lrs.logging) { lrs_lg_begin(op == LRS_OP_Q_SIGNAL ? "Signal" : "Wait", q); lrs_lg_obj(f); lrs_lg_u64(v); lrs_lg_end(); }
        return op == LRS_OP_Q_SIGNAL ? q->lpVtbl->Signal(q, f, v) : q->lpVtbl->Wait(q, f, v);
    }
    const u32 size = LRS_ALIGN(LRS_HDR + 24u);
    u8* p = lrs_reserve(size);
    memcpy(p + LRS_HDR, &q, 8); memcpy(p + LRS_HDR + 8, &f, 8); memcpy(p + LRS_HDR + 16, &v, 8);
    lrs_commit(p, size, op, s_lrs.check ? (u32)(v * 2654435761u) | 1u : 0u);
    lrs_note_queue_op();
    return S_OK;
}
static HRESULT ld_q_signal(ID3D12CommandQueue* q, ID3D12Fence* f, UINT64 v) { return lrs_q_fence_op(LRS_OP_Q_SIGNAL, q, f, v); }
static HRESULT ld_q_wait(ID3D12CommandQueue* q, ID3D12Fence* f, UINT64 v) { return lrs_q_fence_op(LRS_OP_Q_WAIT, q, f, v); }
/* Reset of a command allocator: in order with the lists recorded into it (the walker resets one only after
 * the fence of its last list passed, as before). */
static HRESULT ld_alloc_reset(ID3D12CommandAllocator* a)
{
    if (!s_lrs.active) {
        if (s_lrs.logging) { lrs_lg_begin("AllocatorReset", a); lrs_lg_end(); }
        return a->lpVtbl->Reset(a);
    }
    const u32 size = LRS_ALIGN(LRS_HDR + 8u);
    u8* p = lrs_reserve(size);
    memcpy(p + LRS_HDR, &a, 8);
    lrs_commit(p, size, LRS_OP_A_RESET, s_lrs.check ? 0x5A5A5A5Bu : 0u);
    return S_OK;
}
/* The last reference to an object records may still name: dropped after them. */
static void ld_obj_release(IUnknown* o)
{
    if (!o) return;
    if (!s_lrs.active) {
        if (s_lrs.logging) { lrs_lg_begin("Release", o); lrs_lg_end(); lrs_id_forget(o); }
        o->lpVtbl->Release(o);
        return;
    }
    const u32 size = LRS_ALIGN(LRS_HDR + 8u);
    u8* p = lrs_reserve(size);
    memcpy(p + LRS_HDR, &o, 8);
    lrs_commit(p, size, LRS_OP_RELEASE, s_lrs.check ? 0x3C3C3C3Du : 0u);
}
/* Render-target and depth-stencil views: CPU descriptors that OMSetRenderTargets and Clear*View read when
 * recorded, so they are written in order with the recording. */
static void lrs_view_op(u32 op, ID3D12Device* dev, ID3D12Resource* res, const void* desc, u32 desc_bytes, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    const u32 size = LRS_ALIGN(LRS_HDR + 32u + desc_bytes);
    u8* p = lrs_reserve(size);
    u8* d = p + LRS_HDR;
    const u32 has = desc != NULL;
    memcpy(d, &dev, 8); memcpy(d + 8, &res, 8); memcpy(d + 16, &h, 8); memcpy(d + 24, &has, 4);
    if (has) memcpy(d + 32, desc, desc_bytes);
    lrs_hs s = { 1469598103934665603ull ^ op };
    if (s_lrs.check) { lrs_hb(&s, &res, 8); lrs_hb(&s, &h, 8); lrs_hb(&s, &has, 4); if (has) lrs_hb(&s, desc, desc_bytes); }
    lrs_commit(p, size, op, s_lrs.check ? lrs_hfin(&s) : 0u);
}
static void lrs_lg_view(const char* name, ID3D12Resource* res, const void* desc, u32 bytes, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    lrs_lg_begin(name, res); lrs_lg_cpuh((u64)h.ptr);
    if (!desc) fprintf(s_lrs_log, " null");
    else for (u32 i = 0; i + 4u <= bytes; i += 4u) { u32 w_; memcpy(&w_, (const u8*)desc + i, 4); fprintf(s_lrs_log, " %08x", w_); }
    lrs_lg_end();
}
static void lrs_create_rtv(ID3D12Device* dev, ID3D12Resource* res, const D3D12_RENDER_TARGET_VIEW_DESC* d, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    if (s_lrs.active) { lrs_view_op(LRS_OP_D_RTV, dev, res, d, (u32)sizeof *d, h); return; }
    if (s_lrs.logging) lrs_lg_view("CreateRenderTargetView", res, d, (u32)sizeof *d, h);
    dev->lpVtbl->CreateRenderTargetView(dev, res, d, h);
}
static void lrs_create_dsv(ID3D12Device* dev, ID3D12Resource* res, const D3D12_DEPTH_STENCIL_VIEW_DESC* d, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    if (s_lrs.active) { lrs_view_op(LRS_OP_D_DSV, dev, res, d, (u32)sizeof *d, h); return; }
    if (s_lrs.logging) lrs_lg_view("CreateDepthStencilView", res, d, (u32)sizeof *d, h);
    dev->lpVtbl->CreateDepthStencilView(dev, res, d, h);
}
/* A mark in the stream (the log shows where it is; nothing executes). */
static void lrs_note(u32 v)
{
    if (!s_lrs.active) { if (s_lrs.logging) { fprintf(s_lrs_log, "note %u%c", v, 10); } return; }
    const u32 size = LRS_ALIGN(LRS_HDR + 8u);
    u8* p = lrs_reserve(size);
    memcpy(p + LRS_HDR, &v, 4);
    lrs_commit(p, size, LRS_OP_NOTE, s_lrs.check ? v | 1u : 0u);
}
'''


CONSUMER = r'''
/* ---- the recorder ----------------------------------------------------------------------------------- */
static void lrs_exec_special(const lrs_hdr* h, const u8* q)
{
    switch (h->op) {
    case LRS_OP_Q_EXEC: {
        ID3D12CommandQueue* qu; u32 n; memcpy(&qu, q, 8); memcpy(&n, q + 8, 4);
        ID3D12CommandList* const* lists = (ID3D12CommandList* const*)(q + 16);
        if (s_lrs.check) {
            lrs_hs s = { 1469598103934665603ull ^ LRS_OP_Q_EXEC };
            for (u32 i = 0; i < n; i++) lrs_hb(&s, &lists[i], 8);
            if (lrs_hfin(&s) != h->hash) lrs_bad_hash(h->op, h->seq, h->hash, lrs_hfin(&s));
        }
        if (s_lrs.logging) { lrs_lg_begin("ExecuteCommandLists", qu); for (u32 i = 0; i < n; i++) lrs_lg_obj(lists[i]); lrs_lg_end(); }
        /* a list that failed to close is not executed (the walker fails at its next flush, as it would have) */
        if (!__atomic_load_n(&s_lrs.fail, __ATOMIC_ACQUIRE)) qu->lpVtbl->ExecuteCommandLists(qu, n, lists);
        s_lrs.c_exec++;
        break; }
    case LRS_OP_Q_SIGNAL: case LRS_OP_Q_WAIT: {
        ID3D12CommandQueue* qu; ID3D12Fence* f; UINT64 v;
        memcpy(&qu, q, 8); memcpy(&f, q + 8, 8); memcpy(&v, q + 16, 8);
        if (s_lrs.check && ((u32)(v * 2654435761u) | 1u) != h->hash) lrs_bad_hash(h->op, h->seq, h->hash, (u32)(v * 2654435761u) | 1u);
        if (s_lrs.logging) { lrs_lg_begin(h->op == LRS_OP_Q_SIGNAL ? "Signal" : "Wait", qu); lrs_lg_obj(f); lrs_lg_u64(v); lrs_lg_end(); }
        /* always: a waiter on v must not hang */
        const HRESULT hr = h->op == LRS_OP_Q_SIGNAL ? qu->lpVtbl->Signal(qu, f, v) : qu->lpVtbl->Wait(qu, f, v);
        if (FAILED(hr)) lrs_fail(hr, h->op == LRS_OP_Q_SIGNAL ? "Signal" : "Wait");
        s_lrs.c_signal++;
        break; }
    case LRS_OP_A_RESET: {
        ID3D12CommandAllocator* a; memcpy(&a, q, 8);
        if (s_lrs.logging) { lrs_lg_begin("AllocatorReset", a); lrs_lg_end(); }
        const HRESULT hr = a->lpVtbl->Reset(a);
        if (FAILED(hr)) lrs_fail(hr, "allocator Reset");
        break; }
    case LRS_OP_RELEASE: {
        IUnknown* o; memcpy(&o, q, 8);
        if (s_lrs.logging) { lrs_lg_begin("Release", o); lrs_lg_end(); lrs_id_forget(o); }
        o->lpVtbl->Release(o);
        break; }
    case LRS_OP_D_RTV: case LRS_OP_D_DSV: {
        ID3D12Device* dev; ID3D12Resource* res; D3D12_CPU_DESCRIPTOR_HANDLE hd; u32 has;
        memcpy(&dev, q, 8); memcpy(&res, q + 8, 8); memcpy(&hd, q + 16, 8); memcpy(&has, q + 24, 4);
        const void* desc = has ? (const void*)(q + 32) : NULL;
        const u32 bytes = h->op == LRS_OP_D_RTV ? (u32)sizeof(D3D12_RENDER_TARGET_VIEW_DESC) : (u32)sizeof(D3D12_DEPTH_STENCIL_VIEW_DESC);
        if (s_lrs.check) {
            lrs_hs s = { 1469598103934665603ull ^ h->op };
            lrs_hb(&s, &res, 8); lrs_hb(&s, &hd, 8); lrs_hb(&s, &has, 4); if (has) lrs_hb(&s, desc, bytes);
            if (lrs_hfin(&s) != h->hash) lrs_bad_hash(h->op, h->seq, h->hash, lrs_hfin(&s));
        }
        if (h->op == LRS_OP_D_RTV) {
            if (s_lrs.logging) lrs_lg_view("CreateRenderTargetView", res, desc, bytes, hd);
            dev->lpVtbl->CreateRenderTargetView(dev, res, (const D3D12_RENDER_TARGET_VIEW_DESC*)desc, hd);
        } else {
            if (s_lrs.logging) lrs_lg_view("CreateDepthStencilView", res, desc, bytes, hd);
            dev->lpVtbl->CreateDepthStencilView(dev, res, (const D3D12_DEPTH_STENCIL_VIEW_DESC*)desc, hd);
        }
        break; }
    case LRS_OP_NOTE: {
        u32 v; memcpy(&v, q, 4);
        if (s_lrs.logging) fprintf(s_lrs_log, "note %u%c", v, 10);
        break; }
    default:
        fprintf(stderr, "[split] bad record op %u at seq %u%c", (unsigned)h->op, h->seq, 10);
        abort();
    }
}
static DWORD WINAPI lrs_main(LPVOID unused)
{
    (void)unused;
    extern unsigned long long ps3_qpc_us(void);
    ps3_host_thread_name("rsx record");
    u64 r = 0;
    for (;;) {
        u64 w = __atomic_load_n(&s_lrs_wpub.v, __ATOMIC_ACQUIRE);
        if (r == w) {
            /* nothing to do: spin a while (the walker records every few microseconds), then sleep */
            const unsigned long long s0 = ps3_qpc_us();
            for (unsigned k = 0;; k++) {
                w = __atomic_load_n(&s_lrs_wpub.v, __ATOMIC_ACQUIRE);
                if (w != r) break;
                if ((k & 63u) == 63u && ps3_qpc_us() - s0 >= (unsigned long long)s_lrs.spin_us) break;
                _mm_pause(); _mm_pause();
            }
            if (w == r) {
                if (__atomic_load_n(&s_lrs.stop, __ATOMIC_ACQUIRE)) break;
                __atomic_store_n(&s_lrs_csleep.v, 1, __ATOMIC_SEQ_CST);
                if (__atomic_load_n(&s_lrs_wpub.v, __ATOMIC_SEQ_CST) == r) {
                    s_lrs.c_sleeps++;
                    if (WaitForSingleObject(s_lrs.c_ev, 1) != WAIT_OBJECT_0) s_lrs.c_timeouts++;
                }
                __atomic_store_n(&s_lrs_csleep.v, 0, __ATOMIC_RELAXED);
                continue;
            }
        }
        if (w - r > s_lrs.c_hiwater) s_lrs.c_hiwater = w - r;
        const unsigned long long t0 = ps3_qpc_us();
        while (r != w) {
            const u8* rec = s_lrs.ring + (r & s_lrs.mask);
            const lrs_hdr* h = (const lrs_hdr*)rec;
            if (s_lrs.check) {
                if (h->seq != s_lrs.c_seq + 1u && s_lrs.c_bad_seq++ < 8)
                    fprintf(stderr, "[split] CHECK: record %u after %u (lost or repeated)%c", h->seq, s_lrs.c_seq, 10);
                s_lrs.c_seq = h->seq;
            }
            if (h->op != LRS_OP_WRAP) lrs_exec(rec);
            r += h->size;
            s_lrs.c_records++;
            __atomic_store_n(&s_lrs_r.v, r, __ATOMIC_RELEASE);
            const u64 pw = __atomic_load_n(&s_lrs_pwait.v, __ATOMIC_RELAXED);
            if (pw && r >= pw) SetEvent(s_lrs.p_ev);
            if (r == w) w = __atomic_load_n(&s_lrs_wpub.v, __ATOMIC_ACQUIRE);
        }
        s_lrs.c_batches++;
        s_lrs.c_busy_us += ps3_qpc_us() - t0;
        /* the walker may wait for this position and have gone to sleep since the check above */
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        { const u64 pw = __atomic_load_n(&s_lrs_pwait.v, __ATOMIC_RELAXED); if (pw && r >= pw) SetEvent(s_lrs.p_ev); }
    }
    if (s_lrs_log) fflush(s_lrs_log);
    __atomic_store_n(&s_lrs.stop, 2, __ATOMIC_RELEASE);
    return 0;
}

/* ---- the walker's side: start, proxies, direct sections, shutdown, the 5 s line ---------------------- */
/* Read LD_SPLIT once (the walker, at the end of rsx_live_draw_init). 1: proxies from now on. */
static int lrs_init(void)
{
    if (s_lrs.mode >= 0) return s_lrs.mode;
    s_lrs.mode = 0;
    const char* e = getenv("LD_SPLIT");
    const char* c = getenv("LD_SPLIT_CHECK");
    s_lrs.check = c && c[0] == '1';
    lrs_log_open();
    if (!(e && e[0] == '1')) {
        if (s_lrs.logging) fprintf(stderr, "[split] off; LD_SPLIT_LOG logs the direct calls (proxies passing through)%c", 10);
        return 0;
    }
    if (g_ldr_flags < 0) ldr_init();
    if (g_ldr_flags) { fprintf(stderr, "[split] LD_SPLIT needs LD_RECORDER off: not on%c", 10); return 0; }
    const char* rm = getenv("LD_SPLIT_RING_MB");
    u32 mb = rm ? (u32)atoi(rm) : 8u;
    if (mb < 1u) mb = 1u;
    if (mb > 256u) mb = 256u;
    u32 size = 1u << 20;
    while (size < (mb << 20)) size <<= 1;
    const char* sp = getenv("LD_SPLIT_SPIN_US");
    s_lrs.spin_us = sp ? atoi(sp) : 40;
    if (s_lrs.spin_us < 0) s_lrs.spin_us = 0;
    s_lrs.ring = (u8*)_aligned_malloc(size, 64);
    s_lrs.c_ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    s_lrs.p_ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!s_lrs.ring || !s_lrs.c_ev || !s_lrs.p_ev) { fprintf(stderr, "[split] no ring / events: not on%c", 10); return 0; }
    memset(s_lrs.ring, 0, size);
    s_lrs.size = size; s_lrs.mask = (u64)size - 1u;
    s_lrs.walker_tid = GetCurrentThreadId();
    s_lrs.thread = CreateThread(NULL, 4u << 20, lrs_main, NULL, 0, NULL);   /* the walker's 4 MB: vkd3d may build a pipeline here */
    if (!s_lrs.thread) { fprintf(stderr, "[split] no recorder thread: not on%c", 10); return 0; }
    SetThreadPriority(s_lrs.thread, GetThreadPriority(GetCurrentThread()));   /* the walker's */
    s_lrs.mode = 1;
    s_lrs.active = 1;
    fprintf(stderr, "[split] LD_SPLIT=1: D3D12 recording on the \"rsx record\" thread (ring %u MB, spin %d us%s)%c",
            size >> 20, s_lrs.spin_us, s_lrs.check ? ", LD_SPLIT_CHECK" : "", 10);
    return 1;
}
/* The list a walker records into: a proxy with LD_SPLIT (or LD_SPLIT_LOG), the list itself otherwise. The
 * caller's reference moves to the proxy. */
static ID3D12GraphicsCommandList* lrs_wrap_list(ID3D12GraphicsCommandList* real)
{
    if (!real || (s_lrs.mode != 1 && !s_lrs.logging) || lrs_is_proxy(real)) return real;   /* (in an OFF window too: every list stays a proxy) */
    lrs_list* x = (lrs_list*)calloc(1, sizeof *x);
    if (!x) return real;
    x->lpVtbl = &s_lrs_vtbl;
    x->real = real;
    x->ref = 1;
    x->magic = LRS_MAGIC;
    if (FAILED(real->lpVtbl->QueryInterface(real, &LRS_IID_GLIST1, (void**)&x->real1))) x->real1 = NULL;
    return (ID3D12GraphicsCommandList*)x;
}
/* Creating a command list opens it on an allocator now: one whose Reset may still be in the ring must be
 * reset first (the ring drained). */
static void lrs_before_create_list(void) { if (s_lrs.active) { s_lrs.p_create_drains++; lrs_drain(); } }
/* A direct section: the ring drained, then the real objects on the calling thread until lrs_direct_leave, exactly
 * as without LD_SPLIT. For the paths that may run on another thread than the walker (movie frames, the movie mode
 * switch, OCCL_STRESS_FOREIGN's flush; the walker must not record meanwhile, as before) and that may let go of
 * objects without a fence (the movie overlay's buffers): rare, so always direct. Not nested. */
static int lrs_direct_enter(void)
{
    if (!s_lrs.active) return 0;
    s_lrs.p_direct++;
    s_lrs.in_direct = 1;
    lrs_drain();
    __atomic_store_n(&s_lrs.active, 0, __ATOMIC_SEQ_CST);
    return 1;
}
static void lrs_direct_leave(int entered) { if (entered) { s_lrs.in_direct = 0; __atomic_store_n(&s_lrs.active, 1, __ATOMIC_SEQ_CST); } }
static void lrs_shutdown(void)
{
    if (!s_lrs.thread) { if (s_lrs_log) fflush(s_lrs_log); return; }
    lrs_drain();
    __atomic_store_n(&s_lrs.stop, 1, __ATOMIC_SEQ_CST);
    SetEvent(s_lrs.c_ev);
    WaitForSingleObject(s_lrs.thread, 2000);
    CloseHandle(s_lrs.thread);
    s_lrs.thread = NULL;
    __atomic_store_n(&s_lrs.active, 0, __ATOMIC_SEQ_CST);   /* anything later: the real objects */
    if (s_lrs_log) fflush(s_lrs_log);
    fprintf(stderr, "[split] at the end: %llu records (%.1f MB), recorder busy %.1f ms, %llu submits, walker waits: ring full "
                    "%llu, before Present %llu (%.1f ms), drains %llu (%.1f ms); fallbacks %llu, direct sections %llu; CHECK %s: "
                    "hash mismatches %llu, sequence errors %llu, records from another thread %llu%c",
            (unsigned long long)s_lrs.p_records, (double)s_lrs.p_bytes / 1048576.0, (double)s_lrs.c_busy_us / 1000.0,
            (unsigned long long)s_lrs.c_exec, (unsigned long long)s_lrs.p_full_n, (unsigned long long)s_lrs.p_qwait_n,
            (double)s_lrs.p_qwait_us / 1000.0, (unsigned long long)s_lrs.p_drain_n, (double)s_lrs.p_drain_us / 1000.0,
            (unsigned long long)s_lrs.p_fallbacks, (unsigned long long)s_lrs.p_direct, s_lrs.check ? "on" : "off",
            (unsigned long long)s_lrs.c_bad_hash, (unsigned long long)s_lrs.c_bad_seq, (unsigned long long)s_lrs.c_foreign_push, 10);
}
/* The lab's switch (a title may set it live): -1 as LD_SPLIT / LD_SPLIT_AB say; 0 off: the ring drained, the
 * proxies pass every call to D3D12 on the walker as without LD_SPLIT; 1 on. Taken at the next Present. */
volatile int g_ld_split_want = -1;
static int s_lrs_ab_s = -1;   /* LD_SPLIT_AB=<seconds>: on and off in turns (an A/B in one session), ON first */
static int s_lrs_on_ = 1;     /* the window now */
static unsigned long long s_lrs_ab_t0;
/* The walker at every Present, after lrs_wait_queue (between two frames, nothing recorded for the next): the A/B and
 * the lab's switch. Off = the direct calls (the proxies stay, passing through: one predictable branch a call). */
static void lrs_frame(void)
{
    extern unsigned long long ps3_qpc_us(void);
    if (!s_lrs.thread || s_lrs.in_direct) return;   /* (not inside a direct section: a movie frame's Present) */
    if (s_lrs_ab_s < 0) { const char* e = getenv("LD_SPLIT_AB"); s_lrs_ab_s = e ? atoi(e) : 0; if (s_lrs_ab_s < 0) s_lrs_ab_s = 0; }
    int want = s_lrs_on_;
    const unsigned long long now = ps3_qpc_us();
    if (s_lrs_ab_s > 0) {
        if (!s_lrs_ab_t0) s_lrs_ab_t0 = now;
        if (now - s_lrs_ab_t0 >= (unsigned long long)s_lrs_ab_s * 1000000ull) { s_lrs_ab_t0 = now; want = !s_lrs_on_; }
    }
    const int lab = g_ld_split_want;
    if (lab == 0 || lab == 1) want = lab;
    if (want == s_lrs_on_) return;
    if (!want) { lrs_drain(); __atomic_store_n(&s_lrs.active, 0, __ATOMIC_SEQ_CST); }
    else __atomic_store_n(&s_lrs.active, 1, __ATOMIC_SEQ_CST);
    s_lrs_on_ = want;
    fprintf(stderr, "[split] window %s from here (%s)%c", want ? "ON: the recorder thread makes the D3D12 calls"
                                                               : "OFF: the walker makes them, as without LD_SPLIT",
            (lab == 0 || lab == 1) ? "the lab" : "LD_SPLIT_AB", 10);
}
/* [split] every 5 s (the walker, at a present). */
static void lrs_tick(void)
{
    extern unsigned long long ps3_qpc_us(void);
    extern volatile long long g_ld_draws_total;
    if (!s_lrs.thread) return;
    static unsigned long long t0;
    static u64 a[24];
    const unsigned long long now = ps3_qpc_us();
    if (!t0) { t0 = now; }
    if (now - t0 < 5000000ull) return;
    const u64 v[24] = { s_lrs.p_records, s_lrs.p_bytes, s_lrs.p_pubs, s_lrs.p_syncs, s_lrs.p_wakes,
                        s_lrs.p_full_n, s_lrs.p_full_us, s_lrs.p_qwait_n, s_lrs.p_qwait_us, s_lrs.p_drain_n,
                        s_lrs.p_drain_us, s_lrs.p_fallbacks, s_lrs.p_passthru,
                        __atomic_load_n(&s_lrs.c_records, __ATOMIC_RELAXED), __atomic_load_n(&s_lrs.c_busy_us, __ATOMIC_RELAXED),
                        __atomic_load_n(&s_lrs.c_batches, __ATOMIC_RELAXED), __atomic_load_n(&s_lrs.c_sleeps, __ATOMIC_RELAXED),
                        __atomic_load_n(&s_lrs.c_timeouts, __ATOMIC_RELAXED), (u64)g_ld_draws_total,
                        __atomic_load_n(&s_lrs.c_exec, __ATOMIC_RELAXED), __atomic_load_n(&s_lrs.c_signal, __ATOMIC_RELAXED),
                        s_lrs.p_create_drains, s_lrs.p_direct, 0 };
    u64 d[24];
    for (int i = 0; i < 24; i++) d[i] = v[i] - a[i];
    const double secs = (double)(now - t0) / 1e6;
    const u64 draws = d[18];
    const u64 hw = __atomic_exchange_n(&s_lrs.c_hiwater, 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[split] per 5s (window %s): %llu records (%.1f MB, %.1f a draw over %llu draws); recorder busy %.0f ms (%.0f%%, "
                    "%.2f us a draw), %llu batches, %llu sleeps (%llu timed out); ring high-water %llu KB of %u MB; walker "
                    "waits: ring full %llu (%.1f ms), before Present %llu (%.1f ms), drains %llu (%.1f ms); %llu submits, "
                    "%llu signals; %llu publishes (%llu synced, %llu wakes); fallbacks %llu, passed through %llu, list "
                    "creations drained %llu, direct sections %llu%s%c",
            s_lrs.active ? "ON" : "OFF", (unsigned long long)d[0], (double)d[1] / 1048576.0, draws ? (double)d[0] / (double)draws : 0.0,
            (unsigned long long)draws, (double)d[14] / 1000.0, (double)d[14] / (secs * 1e4),
            draws ? (double)d[14] / (double)draws : 0.0, (unsigned long long)d[15], (unsigned long long)d[16],
            (unsigned long long)d[17], (unsigned long long)(hw >> 10), s_lrs.size >> 20,
            (unsigned long long)d[5], (double)d[6] / 1000.0, (unsigned long long)d[7], (double)d[8] / 1000.0,
            (unsigned long long)d[9], (double)d[10] / 1000.0, (unsigned long long)d[19], (unsigned long long)d[20],
            (unsigned long long)d[2], (unsigned long long)d[3], (unsigned long long)d[4], (unsigned long long)d[11],
            (unsigned long long)d[12], (unsigned long long)d[21], (unsigned long long)d[22],
            s_lrs.check ? "; CHECK on" : "", 10);
    if (s_lrs.check)
        fprintf(stderr, "[split] CHECK totals: hash mismatches %llu, sequence errors %llu, records from another thread %llu%c",
                (unsigned long long)s_lrs.c_bad_hash, (unsigned long long)s_lrs.c_bad_seq,
                (unsigned long long)s_lrs.c_foreign_push, 10);
    for (int i = 0; i < 24; i++) a[i] = v[i];
    t0 = now;
}
'''


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    emit_header()
    # opcodes of the list methods
    P("/* ---- opcodes of the recorded list methods ---- */")
    P("enum {")
    for i, m in enumerate(DEFERRED):
        P(f"    LRS_L_{m[0]} = {16 + i},")
    P("    LRS_L_END_")
    P("};")
    P(RUNTIME_STATE)
    P("/* the value types the records carry at a fixed size */")
    for t in ("UINT", "INT", "FLOAT", "BOOL", "UINT64", "D3D12_GPU_VIRTUAL_ADDRESS", "D3D12_PRIMITIVE_TOPOLOGY",
              "D3D12_CLEAR_FLAGS", "D3D12_QUERY_TYPE", "DXGI_FORMAT"):
        P(f"_Static_assert(sizeof({t}) == {8 if t in ('UINT64', 'D3D12_GPU_VIRTUAL_ADDRESS') else 4}, \"LD_SPLIT record field {t}\");")
    for t in ("D3D12_GPU_DESCRIPTOR_HANDLE", "D3D12_CPU_DESCRIPTOR_HANDLE", "void*"):
        P(f"_Static_assert(sizeof({t}) == 8, \"LD_SPLIT record field {t}\");")
    P(LOGGING)
    P("static const char* lrs_op_name(u32 op)")
    P("{")
    P("    switch (op) {")
    for m in DEFERRED:
        P(f"    case LRS_L_{m[0]}: return \"{m[0]}\";")
    for op, nm in (("LRS_OP_WRAP", "wrap"), ("LRS_OP_Q_EXEC", "ExecuteCommandLists"), ("LRS_OP_Q_SIGNAL", "Signal"),
                   ("LRS_OP_Q_WAIT", "Wait"), ("LRS_OP_A_RESET", "allocator Reset"), ("LRS_OP_D_RTV", "CreateRenderTargetView"),
                   ("LRS_OP_D_DSV", "CreateDepthStencilView"), ("LRS_OP_RELEASE", "Release"), ("LRS_OP_NOTE", "note")):
        P(f"    case {op}: return \"{nm}\";")
    P("    default: return \"?\";")
    P("    }")
    P("}")
    P("")
    P("/* ---- recorded list methods: argument hash, encoder ---- */")
    for m in DEFERRED:
        emit_deferred(m)
    P(QUEUE)
    P(SPECIAL)
    P("/* ---- the proxy's recorded methods ---- */")
    for m in DEFERRED:
        emit_proxy(m)
    P("/* ---- the proxy's methods that are not recorded (drain, then the real list) ---- */")
    for m in FALLBACK:
        emit_fallback(m)
    P("static const ID3D12GraphicsCommandList1Vtbl s_lrs_vtbl = {")
    for nm in ("QueryInterface", "AddRef", "Release", "GetDevice", "GetType"):
        P(f"    .{nm} = lrs_px_{nm},")
    for m in DEFERRED + FALLBACK:
        P(f"    .{m[0]} = lrs_px_{m[0]},")
    P("};")
    P("")
    P("/* ---- the recorder's executor ---- */")
    P("static void lrs_exec(const u8* rec)")
    P("{")
    P("    const lrs_hdr* h = (const lrs_hdr*)rec;")
    P("    const u8* q = rec + LRS_HDR;")
    P("    switch (h->op) {")
    for m in DEFERRED:
        emit_decoder_case(m)
    P("    default: lrs_exec_special(h, q); break;")
    P("    }")
    P("}")
    P(CONSUMER)
    P("#endif /* RSX_LD_SPLIT_H */")
    text = "\n".join(OUT) + "\n"
    # lrs_exec_special is used by lrs_exec before its definition: forward declaration
    text = text.replace("static void lrs_exec(const u8* rec);\n", "static void lrs_exec(const u8* rec);\nstatic void lrs_exec_special(const lrs_hdr* h, const u8* q);\n", 1)
    open(sys.argv[1], "w", newline="\n").write(text)
    print(f"{sys.argv[1]}: {len(DEFERRED)} recorded methods, {len(FALLBACK)} drained, {text.count(chr(10))} lines")


if __name__ == "__main__":
    main()
