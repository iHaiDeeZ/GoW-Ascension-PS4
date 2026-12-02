#!/usr/bin/env python3
"""Natives for the SPU loops that close with an indirect branch to their own head (v00.34).

The SPU code of the SCREAM audio modules (src/spu/jobmod_31107645db58_e16A80, "aux": resampling, mixing,
interleaving; src/spu/jobmod_3a88c1cb87a9_e11A08, "mp3": the decoder's requantization and output) ends many of its
loops with `bi` on selb(head, link, done): the lifter sees a straight-line function that ends in SPU_XFER_IB, so
every pass leaves the function through spu_indirect_branch (a memo lookup and a tail call), stores the registers it
wrote to ctx->gpr and loads them back on the way in. This writes, from the lifted function:

  header  for each function, `static int <prefix>_<FUNC>(spu_context* ctx)`: every pass but the last in one C loop on
          register locals -- the lifted statements as they are (the same helper calls: the same bits), the loads and
          stores of ctx->gpr between passes and the dispatch gone, loop-invariant work hoisted by the compiler. For
          an "entrada_segue" hook at the function's entry (tools/edge_hooks.py): the lifted function then runs the
          last pass and makes the exit branch itself. Before each pass the exit test (the statements the branch
          target needs, on copies of the registers) says whether that pass is the last; the native stops before it.
          It also stops at a pending SPU interrupt (the lifted code takes it at the next branch) and after IBL_CAP
          passes (the lifted pass that follows branches back to the head, into the hook again). Returns 0 (nothing
          changed) when the first pass is the last or an interrupt is pending; else 1, with every register the body
          writes in ctx->gpr (the values the lifted passes leave) and ctx->steps counted on as the transfers would.
  refs    for the tests: each lifted function as it is (one pass; its exit branch as `ctx->pc = target`) and a table
          of the loops (name, native, reference, head, the register that holds the head).

    python3 gen_ibloop.py header <spu_recomp.c> <module> <prefix> FUNC...   > the natives (C)
    python3 gen_ibloop.py refs <spu_recomp.c> <module> <prefix> FUNC...     > the tests' references (C)
    python3 gen_ibloop.py info <spu_recomp.c> <module> FUNC...              the loops' registers and exit tests

A function is refused (the generator stops) when its body has labels, branches or calls, a statement this does not
know, a register loaded from ctx->gpr after the body wrote it, or an exit test that reads the local store; or when
its exit branch is not on selb(head register or ila(head), exit, condition).
"""
import re
import sys

PURE_BAD = ("spu_xls_read", "spu_xls_write", "ctx", "spu_rdch", "spu_wrch", "_ls")
DEF = re.compile(r"^_r(\d+) = (spu_xv\(.*\));$")
LD = re.compile(r"^_r(\d+) = spu_xld\(ctx, (\d+)\);$")
ST = re.compile(r"^spu_xst\(ctx, (\d+), _r(\d+)\);$")
WR = re.compile(r"^spu_xls_write\(ctx, _ls, (.*)\);$")
REG = re.compile(r"_r(\d+)\b")
SELB = re.compile(r"^spu_xv\(spu_selb\(spu_xu\(_r(\d+)\), spu_xu\(_r(\d+)\), spu_xu\(_r(\d+)\)\)\)$")
ILA = re.compile(r"^spu_xv\(spu_ila\(0x([0-9A-F]+)\)\)$")


def split_stmts(line):
    out, depth, cur = [], 0, ""
    for ch in line:
        cur += ch
        if ch in "({":
            depth += 1
        elif ch in ")}":
            depth -= 1
        elif ch == ";" and depth == 0:
            out.append(cur.strip())
            cur = ""
    if cur.strip():
        out.append(cur.strip())
    return out


def body_of(lines, mod, fn):
    head = f"void {mod}_spu_func_{fn}(spu_context* ctx) {{"
    lo = lines.index(head)
    hi = next(j for j in range(lo + 1, len(lines)) if lines[j] == "}")
    decl = lines[lo + 1]
    if not decl.lstrip().startswith("spu_xr "):
        sys.exit(f"{fn}: not an xregs lift")
    stmts = []
    for l in lines[lo + 2:hi]:
        if "/* EDGE_NATIVE */" in l:
            continue
        if re.match(r"^\s*loc_\w+:", l) or "goto " in l:
            sys.exit(f"{fn}: labels or branches in the body: {l.strip()[:100]}")
        for s in split_stmts(l):
            if s in ("/* nop */;", "/* branch hint (ignored) */;", ";"):
                continue
            stmts.append(s)
    k = next(i for i, s in enumerate(stmts) if "SPU_XFER_IB" in s)
    m = re.fullmatch(r"\{  SPU_XFER_IB\(ctx, spu_xw\(_r(\d+)\)\); \}", stmts[k])
    if not m:
        sys.exit(f"{fn}: the exit branch is not on a register: {stmts[k][:100]}")
    for s in stmts[k + 1:]:   # dead: the branch returns
        if not (s.startswith("{  SPU_XFER(ctx, 0x") or s == "{  SPU_RET(ctx); }"):
            sys.exit(f"{fn}: after the exit branch: {s[:100]}")
    return decl, stmts[:k], int(m.group(1))


def analyse(stmts, fn):
    """the statements as (kind, dst, expr); checks the lifter's register discipline"""
    ops, written = [], set()
    for s in stmts:
        m = LD.match(s)
        if m:
            r = int(m.group(1))
            if int(m.group(2)) != r or r in written:
                sys.exit(f"{fn}: r{r} loaded from ctx->gpr after a write in the pass ({s})")
            continue
        m = ST.match(s)
        if m:
            if m.group(1) != m.group(2):
                sys.exit(f"{fn}: odd store {s}")
            continue
        m = DEF.match(s)
        if m:
            if "SPU_" in m.group(2) or "spu_rdch" in m.group(2) or "spu_wrch" in m.group(2):
                sys.exit(f"{fn}: a channel or control statement: {s[:100]}")
            ops.append(("def", int(m.group(1)), m.group(2)))
            written.add(int(m.group(1)))
            continue
        m = WR.match(s)
        if m:
            ops.append(("st", None, m.group(1)))
            continue
        sys.exit(f"{fn}: unknown statement {s[:120]}")
    return ops, written


def exit_slice(ops, target, fn):
    """the statements the exit target needs, in order; their reads before any write are the pass's entry values"""
    need, take = {target}, []
    for i in range(len(ops) - 1, -1, -1):
        kind, dst, expr = ops[i]
        if kind == "def" and dst in need:
            for bad in PURE_BAD:
                if bad in expr:
                    sys.exit(f"{fn}: the exit test reads {bad}: {expr[:100]}")
            take.append(i)
            need.discard(dst)
            need |= {int(r) for r in REG.findall(expr)}
    return sorted(take), sorted(need)


def head_reg(ops, sl, target, fn):
    """the register that holds the head (selb's first operand), or -1 when the exit test sets it (ila)"""
    last = ops[sl[-1]]
    m = SELB.match(last[2])
    if last[1] != target or not m:
        sys.exit(f"{fn}: the exit branch is not on selb(head, exit, condition)")
    a = int(m.group(1))
    for i in sl[:-1]:
        if ops[i][1] == a:
            mm = ILA.match(ops[i][2])
            if not mm:
                sys.exit(f"{fn}: the head register is computed: {ops[i][2][:80]}")
            return -1, int(mm.group(1), 16)
    return a, None


def regs_of_decl(decl):
    return [int(r) for r in re.findall(r"_r(\d+) = spu_xz\(\)", decl)]


def emit_slice(o, ops, sl, ind):
    shadow = set()
    for i in sl:
        _, dst, expr = ops[i]
        e = REG.sub(lambda m: f"_s{m.group(1)}" if int(m.group(1)) in shadow else m.group(0), expr)
        if dst in shadow:
            o.append(f"{ind}_s{dst} = {e};")
        else:
            o.append(f"{ind}spu_xr _s{dst} = {e};")
            shadow.add(dst)


def native(lines, mod, fn, name):
    decl, stmts, target = body_of(lines, mod, fn)
    ops, written = analyse(stmts, fn)
    sl, slice_in = exit_slice(ops, target, fn)
    hreg, hconst = head_reg(ops, sl, target, fn)
    used = sorted(set(regs_of_decl(decl)))
    rest = [r for r in used if r not in slice_in]
    head = int(fn, 16)
    o = [f"/* 0x{fn}: {len(ops)} statements a pass */",
         f"static int {name}(spu_context* ctx)",
         "{",
         "    if (SPU_X_IRQ(ctx))",
         "        return 0;",
         "    " + " ".join(f"spu_xr _r{r} = spu_xld(ctx, {r});" for r in slice_in)]
    o.append("    {")
    emit_slice(o, ops, sl, "        ")
    o.append(f"        if ((spu_xw(_s{target}) & SPU_LS_MASK) != 0x{head:X}u)")
    o.append("            return 0;   /* the first pass is the last: the lifted code */")
    o.append("    }")
    o.append("    " + " ".join(f"spu_xr _r{r} = spu_xld(ctx, {r});" for r in rest))
    o.append("    uint8_t* _ls = ctx->ls;")
    o.append("    uint32_t _n = 0;")
    o.append("    for (;;) {")
    for kind, dst, expr in ops:
        if kind == "def":
            o.append(f"        _r{dst} = {expr};")
        else:
            o.append(f"        spu_xls_write(ctx, _ls, {expr});")
    o.append("        if (++_n >= (uint32_t)(IBL_CAP) || SPU_X_IRQ(ctx))")
    o.append("            break;")
    o.append("        {")
    emit_slice(o, ops, sl, "            ")
    o.append(f"            if ((spu_xw(_s{target}) & SPU_LS_MASK) != 0x{head:X}u)")
    o.append("                break;   /* the next pass is the last */")
    o.append("        }")
    o.append("    }")
    o.append("    " + " ".join(f"spu_xst(ctx, {r}, _r{r});" for r in sorted(written)))
    o.append("    ctx->steps += _n;")
    o.append("    return 1;")
    o.append("}")
    return "\n".join(o), hreg, hconst


def ref(lines, mod, fn, name):
    decl, stmts, target = body_of(lines, mod, fn)
    o = [f"static void {name}(spu_context* ctx)", "{", decl]
    o += ["    " + s for s in stmts]
    o.append(f"    ctx->pc = spu_xw(_r{target});")
    o.append("}")
    return "\n".join(o)


def info(lines, mod, fn):
    decl, stmts, target = body_of(lines, mod, fn)
    ops, written = analyse(stmts, fn)
    seen_w, live_in = set(), set()
    for kind, dst, expr in ops:
        for r in REG.findall(expr):
            if int(r) not in seen_w:
                live_in.add(int(r))
        if kind == "def":
            seen_w.add(dst)
    sl, slice_in = exit_slice(ops, target, fn)
    hreg, hconst = head_reg(ops, sl, target, fn)
    print(f"{fn}: {len(ops)} statements, exit r{target}, head " + (f"r{hreg}" if hreg >= 0 else f"ila 0x{hconst:X}"))
    for i in sl:
        print(f"   exit test: r{ops[i][1]} = {ops[i][2]}")
    print("   invariant:", " ".join(f"r{r}" for r in sorted(live_in - written)))
    print("   carried:", " ".join(f"r{r}" for r in sorted(live_in & written)))
    print("   temporaries:", " ".join(f"r{r}" for r in sorted(written - live_in)))


def main():
    what = sys.argv[1]
    src, mod = sys.argv[2], sys.argv[3]
    lines = open(src, encoding="utf-8", errors="replace").read().split("\n")
    if what == "info":
        for fn in sys.argv[4:]:
            info(lines, mod, fn)
        return
    prefix, fns = sys.argv[4], sys.argv[5:]
    if what == "header":
        guard = f"GOWA_IBL_{mod.split('_')[1].upper()}_H"
        out = [f"/* {mod}: its loops that close with an indirect branch to their own head, every pass but the\n"
               " * last (an \"entrada_segue\" hook each, tools/edge_hooks.py). Generated by host/spu/edge_gowa/tests/gen_ibloop.py\n"
               " * from the lift (its docstring says what these do): do not edit. tests/run_ibloops.sh regenerates this and fails\n"
               " * when a relift changed it; tests/test_ibloops.c checks every native against the lifted function. */\n"
               f"#ifndef {guard}\n#define {guard}\n#include <stdint.h>\n"
               "#ifndef IBL_CAP\n#define IBL_CAP 0x10000u   /* passes a call at most */\n#endif"]
        for fn in fns:
            text, _, _ = native(lines, mod, fn, f"{prefix}_{fn}")
            out.append(text)
        out.append("#endif")
        print("\n\n".join(out))
    elif what == "refs":
        out, rows = [], []
        for fn in fns:
            _, hreg, hconst = native(lines, mod, fn, "x")
            out.append(ref(lines, mod, fn, f"ref_{prefix}_{fn}"))
            rows.append(f'    {{ "{prefix}/{fn}", {prefix}_{fn}, ref_{prefix}_{fn}, 0x{int(fn, 16):X}u, {hreg} }},')
        print("\n\n".join(out))
        print(f"static const ibl_case k_{prefix}[] = {{\n" + "\n".join(rows) + "\n};")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
