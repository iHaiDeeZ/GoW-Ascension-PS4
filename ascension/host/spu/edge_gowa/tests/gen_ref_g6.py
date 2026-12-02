#!/usr/bin/env python3
"""The reference code for the joints job's natives (test_g6_*.c): lifted code copied out of
src/spu/jobmod_1bdd67b54c3b_e7F60/spu_recomp.c, so the natives are checked against what the game runs without them.

    python3 gen_ref_g6.py <spu_recomp.c> <out.inc> item ...

An item is
  fn:XXXXXXXX          the whole function at 0xXXXXXXXX as `static void ref_fn_XXXXXXXX(spu_context* ctx)`: its body
                       as lifted (the hooks' lines of tools/edge_hooks.py dropped, the loop registers' lines of
                       tools/spu_loop_regs.py kept); a call of another module function becomes a call of its ref_fn_
                       (it must be an item before this one), a transfer or an interrupt exit names ref_g6_tramp
                       (the test defines it; the tests never take those exits). SPU_RET, SPU_CALL_END and SPU_X_IRQ
                       stay: the test defines what they need.
  XXXXXXXX@loc_L       the single-block loop at loc_L in that function, as gen_ref.py does it: ref_L
  XXXXXXXX@loc_L:multi a loop of several blocks (gen_ref.py's multi mode)
  XXXXXXXX@loc_L:loopx a loop of several blocks with exits: ref_L_x, from the label until the code leaves the loop
                       (g6_ref_exit: where to; every register stored)
  XXXXXXXX@loc_L:pass  the same for one pass: ref_L_p; the back edge leaves too (g6_ref_exit 0)
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_ref  # noqa: E402  (multi())

MOD = "jobmod_1bdd67b54c3b_e7F60"
CALL = re.compile(MOD + r"_spu_func_([0-9A-F]{8})\(ctx\)")
NAME = re.compile(MOD + r"_spu_func_([0-9A-F]{8})")


def func_span(lines, hexaddr):
    head = f"void {MOD}_spu_func_{hexaddr}(spu_context* ctx) {{"
    lo = lines.index(head)
    hi = next(j for j in range(lo + 1, len(lines)) if lines[j] == "}")
    return lo, hi


def whole(lines, hexaddr, done):
    lo, hi = func_span(lines, hexaddr)
    res = [f"static void ref_fn_{hexaddr}(spu_context* ctx) {{"]
    for l in lines[lo + 1:hi]:
        if "/* EDGE_NATIVE */" in l:
            continue

        def call(m):
            if m.group(1) not in done:
                sys.exit(f"fn:{hexaddr} calls 0x{m.group(1)}: give fn:{m.group(1)} before it")
            return f"ref_fn_{m.group(1)}(ctx)"
        l = CALL.sub(call, l)
        l = NAME.sub("ref_g6_tramp", l)
        res.append(l)
    res.append("}")
    return res


def loopx(lines, hexaddr, lab, one=False):
    """a loop of several blocks with exits: the lifted code from its label to its back edge (the first `goto <label>;`),
    the interrupt polls taken out; a branch out of it, or the fall-through past the back edge, ends the function with
    every register stored and the exit's address in g6_ref_exit (the test defines it)"""
    lo, hi = func_span(lines, hexaddr)
    a = next(i for i in range(lo, hi) if lines[i] == f"{lab}:")
    b = next(i for i in range(a + 1, hi) if f"goto {lab};" in lines[i])
    body = [gen_ref.IRQ.sub("", l) for l in lines[a:b + 1] if "/* LOOPREGS */" not in l and "/* EDGE_NATIVE */" not in l]
    text = "\n".join(body)
    for bad in ("SPU_X_IRQ", "return", "g_spu_trampoline_fn", "SPU_CALL_END", "SPU_XFER"):
        if bad in text:
            sys.exit(f"{lab}: the loop body still has `{bad}`")
    labels = set(re.findall(r"^(loc_\w+):", text, re.M))
    outs = sorted(set(t for t in re.findall(r"goto (loc_\w+);", text) if t not in labels))
    for t in outs:
        text = text.replace(f"goto {t};", f"goto x_{t};")
    if one:   # one pass: the back edge leaves too, g6_ref_exit 0
        text = text.replace(f"goto {lab};", "{ g6_ref_exit = 0; goto x_end; }")
    after = next(re.match(r"^(loc_\w+):", lines[i]).group(1) for i in range(b + 1, hi) if re.match(r"^loc_\w+:", lines[i]))
    regs = ", ".join(f"_r{r} = spu_xz()" for r in range(128))
    store = " ".join(f"spu_xst(ctx, {r}, _r{r});" for r in range(128))
    res = [f"static void ref_{lab[4:]}_{'p' if one else 'x'}(spu_context* ctx) {{",
           f"    spu_xr {regs}; uint8_t* _ls = ctx->ls;",
           "    " + " ".join(f"_r{r} = spu_xld(ctx, {r});" for r in range(128))]
    res += text.split("\n")
    res.append(f"    g6_ref_exit = 0x{after[4:]}; goto x_end;")
    for t in outs:
        res.append(f"x_{t}: g6_ref_exit = 0x{t[4:]};")
        res.append("    goto x_end;")
    res += ["x_end:", "    " + store, "}"]
    return res


def loop(lines, hexaddr, lab):
    lo, hi = func_span(lines, hexaddr)
    if lab.endswith(":multi"):
        return gen_ref.multi(lines, lo, lab.split(":")[0], False)
    if lab.endswith(":loopx") or lab.endswith(":pass"):
        return loopx(lines, hexaddr, lab.split(":")[0], lab.endswith(":pass"))
    a = next(i for i in range(lo, hi) if lines[i] == f"{lab}:")
    b = next(i for i in range(a + 1, hi) if f"goto {lab};" in lines[i])
    body = [l for l in lines[a + 1:b] if "/* LOOPREGS */" not in l and "/* EDGE_NATIVE */" not in l]
    m = re.match(r"^\s*if \((.*?)\) \{", lines[b])
    if not m:
        sys.exit(f"{lab}: the back edge is not conditional: {lines[b][:120]}")
    regs = ", ".join(f"_r{r} = spu_xz()" for r in range(128))
    res = [f"static void ref_{lab[4:]}(spu_context* ctx) {{",
           f"    spu_xr {regs}; uint8_t* _ls = ctx->ls;",
           "    " + " ".join(f"_r{r} = spu_xld(ctx, {r});" for r in range(128)),
           "    for (;;) {"]
    res += ["    " + l for l in body]
    res += [f"        if ({m.group(1)}) continue;", "        break;", "    }",
            "    " + " ".join(f"spu_xst(ctx, {r}, _r{r});" for r in range(128)), "}"]
    return res


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    src, out = sys.argv[1], sys.argv[2]
    lines = open(src, encoding="utf-8", errors="replace").read().split("\n")
    res, done = [], set()
    for item in sys.argv[3:]:
        if item.startswith("fn:"):
            h = item[3:].upper()
            res += whole(lines, h, done)
            done.add(h)
        else:
            h, lab = item.split("@")
            res += loop(lines, h.upper(), lab)
    open(out, "w").write("/* generated by gen_ref_g6.py from the lift: do not edit */\n" + "\n".join(res) + "\n")
    print(f"{out}: {', '.join(sys.argv[3:])}")


if __name__ == "__main__":
    main()
