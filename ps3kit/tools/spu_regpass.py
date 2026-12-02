#!/usr/bin/env python3
"""The SPU lifter's register pass (spu_lifter.py xregs_registers) run on an existing PLAIN lift, after its hooks.

    python3 spu_regpass.py <spu dir> --mode wbl|wb|hya [--out <dir>]   every <image>/spu_recomp.c (in place without --out)
    python3 spu_regpass.py --check <spu dir>                           the checks below on a tree this made; exit 1 if not

Modes (spu_lifter.py xregs_registers): wb stores a register only at the flush points below; wbl (ASCENSION_SPU_WB's
lift) stores it right after its last write before a flush point (fewer stores and less code than wb; never more
stores on a path than wb); hya is today's src/spu form.

Why. With SPU_LIFT_XREGS=wb/wbl the SPU registers live in C locals and reach ctx->gpr only where something else can look
at them: the pass's "generic" lines (calls, channel ops, stops: anything else handed ctx), exits, and the interrupt
exit of back edges. Unlike hya (stored at the last write in each block), ctx->gpr is NOT current at a label. Every
hook that reads or writes ctx->gpr in the middle of a function (ascension/tools/edge_hooks.py's natives,
spu_native_hooks.py's) must therefore be in the body BEFORE this pass runs, in its plain spelling (a line that hands
ctx out, with no register locals of its own): the pass then treats it as a generic line -- every dirty register
stored before it, every local reloaded after it, a goto out of it loading what its target wants. So the pipeline is

    plain lift (SPU_LIFT_XREGS unset) -> spu_native_hooks.py -> edge_hooks.py apply (plain spelling) ->
    spu_regpass.py --mode wbl -> spu_lift_rewrite.py

(scripts/relift-spu-wb.sh). Self-test: plain + this pass with --mode hya is byte for byte the lifter's own
SPU_LIFT_XREGS=hya output.

Guards, so it cannot go wrong silently:
  * every file this writes starts with MARK; this pass refuses a file that has it, or has register locals already;
  * edge_hooks.py, spu_native_hooks.py and spu_loop_regs.py refuse a file with MARK (a hook added after the pass
    would read stale registers);
  * --check (CMake runs it at configure for ASCENSION_SPU_WB): every function body line that still touches ctx
    beyond the pass's own register moves must be a line the pass emitted as a sync point (generic bracket, exit,
    interrupt exit of a back edge); a hook added afterwards by hand or by an old script is reported by line.
"""
import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import spu_lifter  # noqa: E402

MARK = "/* SPU_REGPASS"
HEAD_RE = re.compile(r"^void (?:__attribute__\(\(weak\)\) )?(\w+)\(spu_context\* ctx\) \{$")
PIC_LINE = "    const uint32_t _pic = ctx->pic_delta; (void)_pic;"
STUBS = "/* Indirect-dispatch stubs"
TABLE = "/* Function table */"


def split_functions(lines):
    """yield (head index, end index) of every lifted function (not the dispatch stubs)"""
    i = 0
    n = len(lines)
    while i < n:
        l = lines[i]
        if l.startswith(STUBS) or l == TABLE:
            return
        if HEAD_RE.match(l):
            j = i + 1
            while lines[j] != "}":
                j += 1
            yield i, j
            i = j + 1
            continue
        i += 1


def regpass_text(text, mode, path):
    if MARK in text:
        sys.exit(f"spu_regpass: {path}: already made by this pass (relift: scripts/relift-spu-wb.sh)")
    lines = text.split("\n")
    out = []
    last = 0
    nfun = 0
    for h, e in split_functions(lines):
        out.extend(lines[last:h + 1])
        raw = lines[h + 1:e]
        pre = [l for l in raw if l == PIC_LINE]
        body = [l for l in raw if l != PIC_LINE]
        for l in body:
            if l.strip().startswith("spu_xr ") or "spu_xld(ctx," in l or "/* LOOPREGS */" in l:
                sys.exit(f"spu_regpass: {path}: {lines[h]} already has register locals: give it a PLAIN lift")
        stripped = [l.strip() for l in body]
        res = spu_lifter.xregs_registers(stripped, mode)
        out.extend(pre)
        if res is stripped:                      # no register used: as the lifter emits it
            out.extend(body)
        else:
            out.extend(b if b.endswith(":") else f"    {b}" for b in res)
        last = e
        nfun += 1
    out.extend(lines[last:])
    head = (f"{MARK} mode={mode}: ps3kit/tools/spu_regpass.py ran on the plain lift after its hooks; never add hooks "
            f"to this file: relift (scripts/relift-spu-wb.sh) */")
    return head + "\n" + "\n".join(out), nfun


# ---- --check -------------------------------------------------------------------------------------------------------
# what the pass itself puts in a body that mentions ctx (register moves, the LS base, the interrupt test)
_SAFE_RE = re.compile(r"spu_xld\(ctx, \d+\)|spu_xst\(ctx, \d+, _r\d+\)|spu_xls_(?:read|write)\(ctx, _ls,|"
                      r"SPU_X_IRQ\(ctx\)|uint8_t\* _ls = ctx->ls;|_ls = ctx->ls;|"
                      r"const uint32_t _pic = ctx->pic_delta;")
_EXIT_TAIL_RE = re.compile(r"(?:ctx->int_enable = \d; )?(?:ctx->pc = [^;]+; g_spu_trampoline_fn = [^;]+; return;|"
                           r"SPU_RET\(ctx\);|SPU_RET_REG\(ctx, \d+\);|SPU_XFER\(ctx, [^;]+\);|SPU_XFER_IB\(ctx, [^;]+\);)"
                           r" \}$")
_STORES = r"(?:spu_xst\(ctx, \d+, _r\d+\); )*"


def check_line(b):
    """None if b is fine in a wb body, else why not"""
    s = b.strip()
    rest = _SAFE_RE.sub("", s)
    if "ctx" not in rest:
        return None
    if s.startswith("{ ") and s.endswith(" _ls = ctx->ls; }"):
        return None                              # generic: stores, the statement, (reloads come lazily)
    if "if (SPU_X_IRQ(ctx)) { " in s:
        return None                              # a back edge: its interrupt exit stores
    # an exit: `[loads] [if (c)] { stores exit }` (spu_lift_rewrite may have made it SPU_XFER)
    m = re.match(r"^(?:_r\d+ = spu_xld\(ctx, \d+\); )*(?:if \((.*)\) )?\{ " + _STORES + r"(.*)$", s)
    if m and _EXIT_TAIL_RE.search(s):
        cond = m.group(1) or ""
        if "ctx" not in _SAFE_RE.sub("", spu_lifter._XR_PURE_CTX_RE.sub("", cond)):
            return None
    m = re.match(r"^(?:_r\d+ = spu_xld\(ctx, \d+\); )*if \((.*?)\) \{ " + _STORES + r"[^{}]*\breturn; \}$", s)
    if m and "ctx" not in _SAFE_RE.sub("", m.group(1)):
        return None                              # condret
    return "touches ctx outside a sync point the pass made"


def check_tree(root):
    bad = 0
    files = sorted(glob.glob(os.path.join(root, "*", "spu_recomp.c")))
    if not files:
        sys.exit(f"spu_regpass --check: no lifted images in {root}")
    for path in files:
        text = open(path, encoding="utf-8").read()
        if not text.startswith(MARK + " mode=wb"):
            print(f"{path}: not made by spu_regpass.py --mode wb")
            bad += 1
            continue
        lines = text.split("\n")
        for h, e in split_functions(lines):
            body = lines[h + 1:e]
            has_locals = any(l.strip().startswith("spu_xr ") for l in body)
            for k, l in enumerate(body):
                if not has_locals:
                    continue                     # no register cached: everything is in ctx
                why = check_line(l)
                if why:
                    bad += 1
                    if bad <= 40:
                        print(f"{path}:{h + 2 + k}: {why}: {l.strip()[:160]}")
    print(f"spu_regpass --check: {len(files)} files, {bad} problem(s)")
    return bad == 0


def main():
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    if a[0] == "--check":
        sys.exit(0 if check_tree(a[1]) else 1)
    root = a[0]
    mode = a[a.index("--mode") + 1] if "--mode" in a else sys.exit("spu_regpass: --mode wb|hya")
    if mode not in ("wb", "wbl", "hya", "hy", "wt"):
        sys.exit(f"spu_regpass: mode {mode}?")
    dst = a[a.index("--out") + 1] if "--out" in a else root
    files = sorted(glob.glob(os.path.join(root, "*", "spu_recomp.c")))
    tot = 0
    for path in files:
        text = open(path, encoding="utf-8", newline="").read()
        if "\r\n" in text:
            sys.exit(f"spu_regpass: {path}: CRLF")
        new, nf = regpass_text(text, mode, path)
        tot += nf
        op = os.path.join(dst, os.path.relpath(path, root))
        os.makedirs(os.path.dirname(op), exist_ok=True)
        tmp = op + ".tmp-regpass"
        with open(tmp, "w", encoding="utf-8", newline="") as f:
            f.write(new)
        os.replace(tmp, op)
    print(f"spu_regpass: {len(files)} files, {tot} functions, mode {mode}")


if __name__ == "__main__":
    main()
