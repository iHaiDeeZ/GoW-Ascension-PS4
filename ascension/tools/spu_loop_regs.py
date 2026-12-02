"""Lifted SPU loops keep their registers in the C locals for the whole loop (v00.20, the PS5).

The lifter's register-local form (ps3kit/tools/spu_lifter.py, xregs "hya") stores a register to ctx->gpr at its last
write in a basic block, so at every block boundary ctx->gpr is current. In a loop whose body is one block, that is a
store of every register the loop writes on every pass: 0x73E0's 0x7BB4 loop of module 218 (the EDGE job; 10% of all
samples at the user's save, v00.19) writes 54 registers a pass and stores all 54, each pass. otavix010's PC port
(gow-ascension-pc, scripts_edge/laco_local.py) gives such loops register locals of their own; this does the same in
our lift, for every such loop of every lifted module:

  * a loop here: a label and the one line that branches back to it, with nothing between them that is not pure
    (no label, no call, no channel or MFC operation, no stop, no return): straight code plus exits (gotos out);
  * the registers it writes (W) are loaded once on the way in (from ctx->gpr, current there: a block boundary), live
    in the locals while it runs, and are stored where control leaves it: the fall-through after a conditional back
    edge, each goto out, and the interrupt exit of the back edge (the trampoline restarts the loop from ctx->gpr);
  * inside the loop, the stores of W and the reloads of W go (the locals are always current).
Every place that reads ctx->gpr still finds it current: after the loop, at its exits, at the interrupt exit.

    python3 tools/spu_loop_regs.py [src/spu] [--dry]     every module; idempotent (a done loop has its marker)

Run after a lift (and its rewrite passes) and before tools/edge_hooks.py, whose hooks sit outside loops.
"""
import glob
import os
import re
import sys

MARK = "/* LOOPREGS */"
LABEL = re.compile(r"^(loc_[0-9A-Fa-f]+):$")
FUNC = re.compile(r"^(?:static [\w ]*?)?void (\w+)\(spu_context\* ctx\) \{$")
XST = re.compile(r"spu_xst\(ctx, (\d+), _r(\d+)\);")
XLD = re.compile(r"_r(\d+) = spu_xld\(ctx, (\d+)\);")
GOTO = re.compile(r"\bgoto (loc_[0-9A-Fa-f]+);")
IRQ = re.compile(r"if \(SPU_X_IRQ\(ctx\)\) \{[^{}]*\}")


def pure(s):
    """No ctx but the register and local-store forms, no return (spu_lifter.py's _xr_is_pure, on xregs lines)."""
    s = XST.sub("", s)
    s = XLD.sub("", s)
    s = s.replace("spu_xls_read(ctx, _ls,", "(").replace("spu_xls_write(ctx, _ls,", "(")
    return "ctx" not in s and "return" not in s


def split_irq(s):
    """(text before the interrupt exit, the exit, text after) of a back-edge line; ("", "", s) without one."""
    m = IRQ.search(s)
    if not m:
        return "", "", s
    return s[:m.start()], m.group(0), s[m.end():]


def regs_of(rx, s, w=None):
    return {int(a) for a, b in rx.findall(s) if a == b and (w is None or int(a) in w)}


def plan_loops(body):
    """The loops of one function this pass can take: [(head line, back-edge line, label, W)]."""
    labels = {}
    for i, l in enumerate(body):
        m = LABEL.match(l)
        if m:
            labels[m.group(1)] = i
    backs = {}
    for i, l in enumerate(body):
        for t in GOTO.findall(l):
            if t in labels and labels[t] < i:
                backs.setdefault(t, []).append(i)
    plans = []
    for lab, bl in backs.items():
        a, b = labels[lab], bl[-1]
        if len(bl) != 1 or (a > 0 and MARK in body[a - 1]):
            continue                      # more than one way back (not one block), or done already
        ok = True
        for i in range(a + 1, b + 1):
            s = body[i].strip()
            if LABEL.match(s) or MARK in s or "EDGE_" in s:
                ok = False
                break
            if i == b:
                pre, irq, post = split_irq(s)
                if not pure(pre + post) or (irq and "return;" not in irq):
                    ok = False
                    break
            elif not pure(s) or lab in GOTO.findall(s):
                ok = False
                break
        if not ok:
            continue
        w = set()
        for i in range(a + 1, b + 1):
            s = body[i]
            if i == b:
                pre, _, post = split_irq(s)
                s = pre + post
            w |= regs_of(XST, s)
        if w:
            plans.append((a, b, lab, w))
    return plans


def transform_function(body, stats):
    plans = plan_loops(body)
    if not plans:
        return body
    heads = {lab: (a, b, w) for a, b, lab, w in plans}
    region = {}
    for a, b, lab, w in plans:
        for i in range(a, b + 1):
            region[i] = (a, b, lab, w)

    def st(w):
        return " ".join(f"spu_xst(ctx, {n}, _r{n});" for n in sorted(w))

    def ld(w):
        return " ".join(f"_r{n} = spu_xld(ctx, {n});" for n in sorted(w))

    def drop(s, w):
        s = XST.sub(lambda m: "" if m.group(1) == m.group(2) and int(m.group(1)) in w else m.group(0), s)
        return XLD.sub(lambda m: "" if m.group(1) == m.group(2) and int(m.group(1)) in w else m.group(0), s)

    def edges(s, own):
        """every goto: out of the loop `own` (if any) stores its W first; into a loop head, that loop's W loads"""
        def rep(m):
            t = m.group(1)
            if own and t == own[2]:
                return m.group(0)                       # the back edge
            pre = st(own[3]) + " " if own else ""
            post = ld(heads[t][2]) + " " if t in heads else ""
            if not pre and not post:
                return m.group(0)
            return f"{{ {pre}{post}goto {t}; }}"
        return GOTO.sub(rep, s)

    out = []
    for i, line in enumerate(body):
        m = LABEL.match(line)
        if m and m.group(1) in heads:
            out.append(f"    {{ {ld(heads[m.group(1)][2])} }} {MARK}")   # the fall-through into the loop
            out.append(line)
            continue
        own = region.get(i)
        indent = line[:len(line) - len(line.lstrip())]
        s = line.strip()
        if own is None:
            new = edges(s, None)
            out.append(indent + new if new != s else line)
            continue
        a, b, lab, w = own
        stats["stores"] += len(regs_of(XST, split_irq(s)[0] + split_irq(s)[2] if i == b else s, w))
        if i < b:
            new = edges(drop(s, w), own)
            out.append(indent + (new if new.strip() else ";"))
            continue
        pre, irq, post = split_irq(s)
        if irq:
            irq = irq.replace("if (SPU_X_IRQ(ctx)) {", f"if (SPU_X_IRQ(ctx)) {{ {st(w)}", 1)
        out.append(indent + edges(drop(pre, w), own) + irq + edges(drop(post, w), own))
        if not (s.startswith("{") or s.startswith("goto ")):   # a conditional back edge falls out of the loop
            out.append(f"    {{ {st(w)} }} {MARK}")
        stats["loops"] += 1
    return out


def transform_file(path, dry):
    text = open(path, encoding="utf-8", newline="").read()
    if text.startswith("/* SPU_REGPASS"):
        # a wb lift (ps3kit/tools/spu_regpass.py) keeps loop registers in locals already; this pass's stores and its
        # marker lines would also confuse the hooks' sync points: refuse rather than do something half right
        sys.exit(f"spu_loop_regs: {path}: made by spu_regpass.py (wb): nothing to do here, and nothing may be added")
    if "spu_xst(" not in text:
        return 0, 0
    lines = text.split("\n")
    out = []
    stats = {"loops": 0, "stores": 0}
    i = 0
    while i < len(lines):
        m = FUNC.match(lines[i])
        if not m:
            out.append(lines[i])
            i += 1
            continue
        j = i + 1
        while j < len(lines) and lines[j] != "}":
            j += 1
        out.append(lines[i])
        out.extend(transform_function(lines[i + 1:j], stats))
        i = j
    new = "\n".join(out)
    if new != text and not dry:
        tmp = path + ".tmp-loopregs"
        open(tmp, "w", encoding="utf-8", newline="").write(new)
        os.replace(tmp, path)
    return stats["loops"], stats["stores"]


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    dry = "--dry" in sys.argv
    root = args[0] if args else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "spu")
    total_l = total_s = 0
    for path in sorted(glob.glob(os.path.join(root, "*", "spu_recomp.c"))):
        loops, stores = transform_file(path, dry)
        if loops:
            print(f"{os.path.basename(os.path.dirname(path))}: {loops} loops, {stores} stores a pass out")
        total_l += loops
        total_s += stores
    print(f"spu_loop_regs: {total_l} loops, {total_s} register stores a pass taken out of them{' (dry run)' if dry else ''}")


if __name__ == "__main__":
    main()
