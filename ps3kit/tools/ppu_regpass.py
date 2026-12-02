#!/usr/bin/env python3
"""Run ppu_lifter.py's emission post-passes (--cache-regs, --cg wb, --lean-stores) on an already lifted directory.

usage: python3 ppu_regpass.py IN_DIR OUT_DIR [--cache-regs] [--cg wb[,st,vx]] [--lean-stores]

IN_DIR is a CLASSIC lift (ppu_lifter.py without --cache-regs/--lean-stores/--cg), usually with the port's post-lift
hooks already applied. Each `void func_X(ppu_context* ctx) {` ... `}` body goes through exactly the passes the lifter
runs at emission (_cache_regs or _cg_pass_wb, then _lean_stores) and each chunk gets the same defines at its top.
Why: with --cg wb the registers are in ctx only where ctx is handed out, so a hook that calls the runtime with ctx in
the middle of a body (texstream, vram_trap, ...) must be part of the body when the pass runs (it is then a statement
that hands ctx out: written back before, reloaded after). Hooks applied to the classic spelling first, then this.

Without hooks, classic + this == the lifter's own output with the same flags (checked by --selftest-against DIR).
"""
import argparse
import glob
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ppu_lifter as L  # noqa: E402

HEAD_RE = re.compile(r'^void (?:__attribute__\(\(weak\)\) )?[A-Za-z0-9_]*func_[0-9A-Fa-f]+\(ppu_context\* ctx\) \{$')


def process(text, cache_regs, cg, lean):
    nl = "\r\n" if "\r\n" in text[:4096] else "\n"
    lines = text.split(nl)
    out = []
    i, n, nfun = 0, len(lines), 0
    while i < n:
        line = lines[i]
        out.append(line)
        i += 1
        if not HEAD_RE.match(line):
            continue
        j = i
        while j < n and lines[j] != "}":
            j += 1
        if j >= n:
            raise SystemExit("unterminated function: " + line)
        body = lines[i:j]
        if cache_regs:
            body = L._cg_pass_wb(body) if "wb" in cg else L._cache_regs(body)
        if lean:
            body = L._lean_stores(body)
        out.extend(body)
        nfun += 1
        i = j
    # The defines the lifter puts at the top of every chunk (_preamble_lines): --lean-stores's first, --cg's before it.
    top = []
    if cg:
        top += L._cg_source_defines(cg)
    if lean:
        top.append("#define PPU_LEAN_STORES 1   /* ppu_lifter.py --lean-stores: see ppu_recomp.h */")
    return nl.join(top + out), nfun


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("indir")
    ap.add_argument("outdir")
    ap.add_argument("--cache-regs", action="store_true")
    ap.add_argument("--cg", default="")
    ap.add_argument("--lean-stores", action="store_true")
    a = ap.parse_args()
    cg = set(o for o in a.cg.split(",") if o)
    for o in cg:
        if o not in L.CG_OPTS:
            ap.error("--cg: unknown option " + o)
    if "wb" in cg and not a.cache_regs:
        ap.error("--cg wb needs --cache-regs")
    files = sorted(glob.glob(os.path.join(a.indir, "ppu_recomp_*.cpp")))
    if not files:
        ap.error("no ppu_recomp_*.cpp in " + a.indir)
    os.makedirs(a.outdir, exist_ok=True)
    for f in os.listdir(a.indir):
        src = os.path.join(a.indir, f)
        if os.path.isfile(src) and not re.match(r"ppu_recomp_\d+\.cpp$", f):
            shutil.copy2(src, os.path.join(a.outdir, f))
    total = 0
    for f in files:
        text = open(f, encoding="latin-1", newline="").read()
        new, nfun = process(text, a.cache_regs, cg, a.lean_stores)
        dst = os.path.join(a.outdir, os.path.basename(f))
        tmp = dst + ".tmp"
        open(tmp, "w", encoding="latin-1", newline="").write(new)
        os.replace(tmp, dst)
        total += nfun
        print("%s: %d functions" % (os.path.basename(f), nfun), flush=True)
    print("ok: %d functions, %d files -> %s" % (total, len(files), a.outdir))


if __name__ == "__main__":
    main()
