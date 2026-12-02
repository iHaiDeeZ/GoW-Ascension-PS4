"""Undoes tools/spu_loop_regs.py: the lifted source as the lift (and its rewrite passes) left it.

    python3 tools/spu_loop_regs_undo.py <src/spu or a copy> [--out <dir>]   (--out: write the result there instead)

Each loop the pass took has its marker line of loads before the label (W, the registers the loop writes). Undone:
the marker lines; the stores the pass put in the loop's exits (gotos out, the interrupt exit) and the loads it put on
the gotos into the loop; and the stores of W the lift had in the loop: the lifter stores a register right after its
last write in a run of pure statements, and a run ends at a statement with a goto, so each segment of the loop body
up to and including a line with a goto gets back the store after the last write of each W register in it. The loads
of W the pass took off the loop's exit edges cannot come back (the pass does not note them); tools/spu_loop_regs.py
--check-undo counts them on a lift (none in module 218's 95 loops).
"""
import glob
import os
import re
import sys

MARK = "/* LOOPREGS */"
LABEL = re.compile(r"^(loc_[0-9A-Fa-f]+):$")
FUNC = re.compile(r"^(?:static [\w ]*?)?void (\w+)\(spu_context\* ctx\) \{$")
XLD = re.compile(r"_r(\d+) = spu_xld\(ctx, (\d+)\);")
WRITE = r"_r{n} = spu_xv\("


def st(w):
    return " ".join(f"spu_xst(ctx, {n}, _r{n});" for n in sorted(w))


def ld(w):
    return " ".join(f"_r{n} = spu_xld(ctx, {n});" for n in sorted(w))


def undo_function(body):
    # the loops: a marker line of loads right before a label
    loops = []
    for i, l in enumerate(body):
        if MARK in l and l.strip().startswith("{ _r") and i + 1 < len(body) and LABEL.match(body[i + 1]):
            w = {int(a) for a, b in XLD.findall(l) if a == b}
            loops.append((LABEL.match(body[i + 1]).group(1), w))
    if not loops:
        return body
    # the stores the pass put in the exits (an exit into another loop also had that loop's loads after them), then
    # the loads it put on the gotos into a loop (exact text the pass made)
    for lab, w in loops:
        s_w = st(w)
        for i, l in enumerate(body):
            if s_w in l:
                l = re.sub(r"\{ " + re.escape(s_w) + r" (goto loc_[0-9A-Fa-f]+;) \}", r"\1", l)
                l = re.sub(r"\{ " + re.escape(s_w) + r" ((?:_r\d+ = spu_xld\(ctx, \d+\); )+goto loc_[0-9A-Fa-f]+;) \}",
                           r"{ \1 }", l)
                l = l.replace(f"if (SPU_X_IRQ(ctx)) {{ {s_w}", "if (SPU_X_IRQ(ctx)) {")
                body[i] = l
    for lab, w in loops:
        for i, l in enumerate(body):
            body[i] = l.replace(f"{{ {ld(w)} goto {lab}; }}", f"goto {lab};")
    # put back the lift's stores of W in each loop
    for lab, w in loops:
        a = next(i for i, l in enumerate(body) if l == f"{lab}:")
        b = next(i for i in range(a + 1, len(body)) if f"goto {lab};" in body[i])
        seg_start = a + 1
        for i in range(a + 1, b + 1):
            if "goto " in body[i] or i == b:
                end = i if i < b else b - 1
                for n in sorted(w):
                    rx = re.compile(WRITE.format(n=n))
                    last = None
                    for k in range(seg_start, end + 1):
                        if rx.search(body[k]):
                            last = k
                    if last is not None:
                        line = body[last]
                        ms = list(rx.finditer(line))
                        pos = ms[-1].start()
                        semi = line.index("; ", pos) if "; " in line[pos:] else line.index(";", pos)
                        if line[semi:semi + 2] == "; ":
                            body[last] = line[:semi + 2] + f"spu_xst(ctx, {n}, _r{n});" + line[semi + 2:]
                        else:
                            body[last] = line[:semi + 1] + f" spu_xst(ctx, {n}, _r{n});" + line[semi + 1:]
                seg_start = i + 1
    return [l for l in body if MARK not in l]


def undo_text(text):
    lines = text.split("\n")
    out = []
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
        out.extend(undo_function(lines[i + 1:j]))
        i = j
    return "\n".join(out)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out_dir = sys.argv[sys.argv.index("--out") + 1] if "--out" in sys.argv else None
    if out_dir:
        args = [a for a in args if a != out_dir]
    root = args[0] if args else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "spu")
    n = 0
    for path in sorted(glob.glob(os.path.join(root, "*", "spu_recomp.c"))):
        text = open(path, encoding="utf-8", newline="").read()
        if MARK not in text:
            continue
        new = undo_text(text)
        dest = os.path.join(out_dir, os.path.basename(os.path.dirname(path)), "spu_recomp.c") if out_dir else path
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        tmp = dest + ".tmp-undo"
        open(tmp, "w", encoding="utf-8", newline="").write(new)
        os.replace(tmp, dest)
        n += 1
    print(f"spu_loop_regs_undo: {n} files")


if __name__ == "__main__":
    main()
