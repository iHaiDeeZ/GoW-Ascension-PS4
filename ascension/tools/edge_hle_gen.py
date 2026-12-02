#!/usr/bin/env python3
"""EDGE_HLE: the EDGE geometry job (module 218) as merged host code, generated from its lift (host/spu/edge_hle.h says
how it runs; host/spu/edge_hle.c is the runtime side).

    python3 tools/edge_hle_gen.py [src/spu] [-o host/spu/edge_hle_merged.c] [--check]

Reads src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c as it is built (relifted, tools/spu_loop_regs.py and
tools/edge_hooks.py applied: run this after them) and writes host/spu/edge_hle_merged.c. --check only says whether
the file on disk is what this lift makes (exit 1 when it is not).

What it does. The lifter cuts every SPU function into many C functions ("pieces"): one at each call target, one after
each brsl to the next instruction (the PIC base), after each interrupt enable or disable (`brsl r2, .+4; ai r2, r2, 8;
bid/bie r2`), at each loop head that takes an interrupt, at the extra entries of tools/jobmods_extra_funcs.json... A
piece ends in a transfer: it sets ctx->pc and g_spu_trampoline_fn and returns to the drain loop (spu_drain.c), which
checks for an interrupt and calls the next piece; an interrupt toggle goes through spu_indirect_branch's lookup.

Here every function the module calls (and the job's entry 0xAD98) becomes ONE C function, ehg_<entry>, holding every
piece reachable from its entry by those transfers, each piece's statements copied as they are. A transfer between two
pieces of the same function becomes a goto, with the drain step's own work done in place: ctx->pc, the drain's return
point, and the interrupt check -- a pending interrupt is taken right there, at the same point the drain loop takes it,
through a nested drain that comes back to the goto (eh_irq_land in host/spu/edge_hle.c). A direct call to another
module function calls its merged function (the same call bracket); everything else -- returns, calls through a
register (the job manager's API, the vertex plugins), transfers to code outside the function -- is what the lift
does. So the merged job makes the same register and local-store writes, channel operations and transfers in the same
order as the lifted one, taking interrupts at the same points, and only leaves out the drain's round trips.

Each piece also gets a stub, ehs_<pc>, registered for image 218 at its address ahead of the lifted function (first
registration wins in spu_lookup): the job manager's call of the job entry, an interrupt's return and any other
branch into a piece find the merged code through it -- or the lifted piece, with EDGE_HLE off.
"""
import hashlib
import os
import re
import sys

JOB = "jobmod_7868e9b847d1_e6D98"
PFX = JOB + "_spu_func_"
ENTRY = 0xAD98                 # the job's entry (crt0), called by the job manager
MAIN_RET = 0xAE44              # main returns here (the crt0 plants it in r0 and branches to main)
OUT_DEFAULT = os.path.join("host", "spu", "edge_hle_merged.c")

head_re = re.compile(r"^void " + PFX + r"([0-9A-F]{8})\(spu_context\* ctx\) \{$")
xfer_re = re.compile(r"SPU_XFER\(ctx, 0x([0-9A-F]+), " + PFX + r"([0-9A-F]{8})\);")
irq_re = re.compile(r"ctx->pc = 0x([0-9A-F]+); g_spu_trampoline_fn = " + PFX + r"([0-9A-F]{8}); return;")
ib_re = re.compile(r"SPU_XFER_IB\(ctx, ([^;]*)\);")
call_re = re.compile(PFX + r"([0-9A-F]{8})\(ctx\); SPU_CALL_END\(ctx, 0x([0-9A-F]+), _si\);")
label_re = re.compile(r"\bloc_([0-9A-F]{8}(?:_fim)?)\b")
ret_re = re.compile(r"SPU_RET\(ctx\);")
idiom_ld = "_r2 = spu_xld(ctx, 2); _r2 = spu_xv(spu_ai(spu_xu(_r2), 8)); spu_xst(ctx, 2, _r2);"
# the same in a write-back lift (ASCENSION_SPU_WB, ps3kit/tools/spu_regpass.py): r2 is stored at the exit, inside its
# braces, before the transfer the merge turns into EHG_XFER_IB1
idiom_ld_wb = "_r2 = spu_xld(ctx, 2); _r2 = spu_xv(spu_ai(spu_xu(_r2), 8));"


def parse(text):
    lines = text.split("\n")
    pieces = {}
    i = 0
    while i < len(lines):
        m = head_re.match(lines[i])
        if not m:
            i += 1
            continue
        a = int(m.group(1), 16)
        j = i + 1
        while lines[j] != "}":
            j += 1
        if a in pieces:
            sys.exit(f"edge_hle_gen: piece {a:#x} twice")
        pieces[a] = lines[i + 1:j]
        i = j + 1
    includes = [l for l in lines if l.startswith("#include") and "/* EDGE_NATIVE */" in l]
    return pieces, includes


def idiom_target(body):
    """`ai r2, r2, 8; bid/bie r2` (the piece an interrupt toggle's `brsl r2, .+4` lands on): the address after it"""
    if len(body) == 3 and body[1].strip() in (idiom_ld, idiom_ld_wb) and "SPU_XFER_IB(ctx, spu_xw(_r2));" in body[2]:
        return True
    return False


def edges(pieces):
    succ = {}
    calls = set()
    idiom = set()
    for a, body in pieces.items():
        s = set()
        t = "\n".join(body)
        for m in xfer_re.finditer(t):
            s.add(int(m.group(2), 16))
        for m in irq_re.finditer(t):
            s.add(int(m.group(2), 16))
        for m in call_re.finditer(t):
            calls.add(int(m.group(1), 16))
        if idiom_target(body) and a + 8 in pieces:
            idiom.add(a)
            s.add(a + 8)
        succ[a] = s
    return succ, calls, idiom


def groups_of(pieces, succ, entries):
    groups = {}
    for e in sorted(entries):
        seen = {e}
        order = [e]
        wl = [e]
        while wl:
            p = wl.pop()
            for t in sorted(succ.get(p, ())):
                if t in pieces and t not in seen:
                    seen.add(t)
                    order.append(t)
                    wl.append(t)
        groups[e] = (seen, [e] + sorted(x for x in seen if x != e))
    return groups


def emit_piece(a, body, g_entry, members, idiom, owner, main_ret_in_group):
    out = []
    pre = f"L{a:08X}_loc_"
    for k, line in enumerate(body):
        l = label_re.sub(lambda m: pre + m.group(1), line)

        def xfer(m):
            pc, fn = int(m.group(1), 16), int(m.group(2), 16)
            if fn in members:
                return f"EHG_XFER(ctx, 0x{pc:X}u, P_{fn:08X});"
            return f"EHG_OUT(ctx, 0x{pc:X}u, {stub_or_lifted(fn, owner)});"

        def irq(m):
            pc, fn = int(m.group(1), 16), int(m.group(2), 16)
            if fn in members:
                return f"EHG_IRQ(ctx, 0x{pc:X}u, P_{fn:08X});"
            return f"EHG_OUT(ctx, 0x{pc:X}u, {stub_or_lifted(fn, owner)});"

        def ib(m):
            expr = m.group(1)
            if a in idiom and (a + 8) in members:
                return f"EHG_XFER_IB1(ctx, {expr}, 0x{a + 8:X}u, P_{a + 8:08X});"
            return f"EHG_OUT_IB(ctx, {expr});"

        def call(m):
            fn, ret = int(m.group(1), 16), int(m.group(2), 16)
            return f"ehg_{fn:08X}(ctx, 0x{fn:X}u, 0x{ret:X}u); SPU_CALL_END(ctx, 0x{ret:X}, _si);"

        l = xfer_re.sub(xfer, l)
        l = irq_re.sub(irq, l)
        l = ib_re.sub(ib, l)
        l = call_re.sub(call, l)
        if main_ret_in_group:
            l = ret_re.sub(f"EHG_RET_TO(ctx, 0x{MAIN_RET:X}u, P_{MAIN_RET:08X});", l)
        if PFX in l:
            sys.exit(f"edge_hle_gen: piece {a:#x}: a reference to the lift left unconverted:\n{line}")
        if "g_spu_trampoline_fn" in l or "SPU_XFER" in l:
            sys.exit(f"edge_hle_gen: piece {a:#x}: an exit left unconverted:\n{line}")
        out.append(l)
    return out


def stub_or_lifted(fn, owner):
    return f"ehs_{fn:08X}" if fn in owner else f"{PFX}{fn:08X}"


def generate(src_path, header_inc=None):
    text = open(src_path, encoding="utf-8", newline="").read()
    nl = "\r\n" if "\r\n" in text else "\n"
    text = text.replace("\r\n", "\n")
    pieces, includes = parse(text)
    succ, calls, idiom = edges(pieces)
    entries = set(c for c in calls if c in pieces) | {ENTRY}
    missing = [c for c in calls if c not in pieces]
    if missing:
        sys.exit(f"edge_hle_gen: call targets with no piece: {[hex(c) for c in missing]}")
    groups = groups_of(pieces, succ, entries)
    # the stub of each piece calls the function that has it: its own, else the lowest entry's
    owner = {}
    for e in sorted(groups):
        for p in groups[e][1]:
            if p == e or p not in owner:
                owner[p] = e if (p == e or p not in entries) else p
    for e in entries:
        owner[e] = e
    src_hash = hashlib.sha1(text.encode()).hexdigest()[:16]
    o = []
    o.append(f"/* GENERATED by tools/edge_hle_gen.py from src/spu/{JOB}/spu_recomp.c (sha1 {src_hash}...): do not edit.")
    o.append(" * EDGE_HLE: the EDGE geometry job's functions with their lifted pieces merged (host/spu/edge_hle.h). */")
    o.append("/* module 218 is built with the approximate float ops (CMakeLists.txt, ASCENSION_SPU_APPROX_IMAGES): so is its")
    o.append(" * merged copy, whatever the flags of host/spu say (EDGE_HLE_FLOAT_AS_BUILT: as the flags say -- the exact-float")
    o.append(" * run of host/spu/edge_gowa/tests/run_edge_hle.sh builds both copies exact) */")
    o.append("#if !defined(EDGE_HLE_FLOAT_AS_BUILT)")
    o.append("#if defined(SPU_XFLOAT_RESULT_CHECK)")
    o.append("#undef SPU_XFLOAT_RESULT_CHECK")
    o.append("#endif")
    o.append("#if !defined(SPU_XFLOAT_APPROX)")
    o.append("#define SPU_XFLOAT_APPROX 1")
    o.append("#endif")
    o.append("#endif")
    o.append(f'#include "{header_inc or f"../../src/spu/{JOB}/spu_recomp.h"}"')
    o.append('#include "spu_helpers.h"')
    for inc in includes:
        o.append(inc.replace("/* EDGE_NATIVE */", "/* as the lift (tools/edge_hooks.py) */"))
    o.append('#include "edge_hle.h"')
    o.append("")
    o.append(f"#define EDGE_HLE_SRC_HASH \"{src_hash}\"")
    o.append(f"const char g_edge_hle_src_hash[] = EDGE_HLE_SRC_HASH;")
    o.append("")
    for e in sorted(groups):
        o.append(f"static void ehg_{e:08X}(spu_context* ctx, uint32_t at, uint32_t dr);")
    o.append("")
    stats = []
    for e in sorted(groups):
        members, order = groups[e]
        o.append(f"/* 0x{e:X}: {len(order)} pieces */")
        o.append(f"static __attribute__((noinline)) void ehg_{e:08X}(spu_context* ctx, uint32_t at, uint32_t dr)")
        o.append("{")
        o.append("    EHG_ENTER(ctx, dr);")
        o.append(f"    if (__builtin_expect(at == 0x{e:X}u, 1)) goto P_{e:08X};")
        o.append("    switch (at) {")
        for p in order[1:]:
            o.append(f"    case 0x{p:X}u: goto P_{p:08X};")
        o.append("    default: break;")
        o.append("    }")
        o.append("    EHG_BAD_ENTRY(ctx, at);")
        o.append("    return;")
        main_ret = e == ENTRY and MAIN_RET in members
        for p in order:
            o.append(f"P_{p:08X}: {{")
            o.extend(emit_piece(p, pieces[p], e, members, idiom, owner, main_ret))
            o.append("    }")
            o.append("    EHG_FALLOFF(ctx);")
            o.append("    return;")
        o.append("}")
        o.append("")
        stats.append((e, len(order)))
    # stubs
    o.append("/* The stubs: registered for image 218 ahead of the lifted pieces (edge_hle.c). */")
    for p in sorted(owner):
        mac = "EHG_STUB_ENTRY" if p == ENTRY else "EHG_STUB"
        o.append(f"static void ehs_{p:08X}(spu_context* ctx) {{ {mac}(ctx, 0x{p:X}u, ehg_{owner[p]:08X}, {PFX}{p:08X}); }}")
    o.append("")
    o.append("const edge_hle_stub g_edge_hle_stubs[] = {")
    for p in sorted(owner):
        o.append(f"    {{ 0x{p:X}u, ehs_{p:08X}, {PFX}{p:08X} }},")
    o.append("    { 0, 0, 0 }")
    o.append("};")
    o.append(f"const int g_edge_hle_nstubs = {len(owner)};")
    o.append(f"const int g_edge_hle_nfuncs = {len(groups)};")
    o.append("")
    o.append("/* The merged functions and their entries (host/spu/edge_gowa/tests/test_edge_hle.c). */")
    o.append("void edge_hle_test_funcs(uint32_t* entries, void (**fns)(spu_context*, uint32_t, uint32_t), int* n)")
    o.append("{")
    o.append("    int k = 0;")
    for e in sorted(groups):
        o.append(f"    entries[k] = 0x{e:X}u; fns[k++] = ehg_{e:08X};")
    o.append("    *n = k;")
    o.append("}")
    o.append("")
    return nl.join(o) + nl, stats, len(owner), len(pieces)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("-")]
    out = OUT_DEFAULT
    if "-o" in sys.argv:
        out = sys.argv[sys.argv.index("-o") + 1]
        args = [a for a in args if a != out]
    here = os.path.dirname(os.path.abspath(__file__))
    asc = os.path.dirname(here)
    root = args[0] if args else os.path.join(asc, "src", "spu")
    if not os.path.isabs(out):
        out = os.path.join(asc, out)
    src = os.path.join(root, JOB, "spu_recomp.c")
    # the lift's header, as seen from the output (../../src/spu/... for the default; src/spu-wb for ASCENSION_SPU_WB)
    try:
        inc = os.path.relpath(os.path.join(root, JOB, "spu_recomp.h"), os.path.dirname(out)).replace(os.sep, "/")
    except ValueError:      # another drive (Windows)
        inc = os.path.abspath(os.path.join(root, JOB, "spu_recomp.h")).replace(os.sep, "/")
    text, stats, nstubs, npieces = generate(src, inc)
    if "--check" in sys.argv:
        old = open(out, encoding="utf-8", newline="").read() if os.path.exists(out) else ""
        same = old == text
        print(f"edge_hle_gen: {out} {'is' if same else 'is NOT'} what the lift makes")
        sys.exit(0 if same else 1)
    old = open(out, encoding="utf-8", newline="").read() if os.path.exists(out) else None
    what = "up to date" if old == text else "written"
    if old != text:   # only when it changes (the build runs this at every configure: no rebuild for nothing)
        tmp = out + ".tmp"
        open(tmp, "w", encoding="utf-8", newline="").write(text)
        os.replace(tmp, out)
    print(f"edge_hle_gen: {os.path.basename(out)} {what}: {len(stats)} functions, {sum(n for _, n in stats)} pieces "
          f"merged ({npieces} in the lift), {nstubs} stubs")


if __name__ == "__main__":
    main()
