#!/usr/bin/env python3
"""ppunative_patch.py LIFT_DIR FUNCS_FILE: the entry hook of each listed lifted function -> its native version.

    void func_002A434C(ppu_context* ctx) {
        if (__atomic_load_n(&g_ppn_on[0], __ATOMIC_RELAXED)) { ppn_002A434C(ctx); return; }   /* ppunative */

Run it on the CLASSIC lift with the other hooks, before ppu_regpass.py (relift-ppu-wb-ppn.sh does): the line
hands ctx out, so the register pass treats it as a sync point (nothing is dirty at entry). ppunative_gen.py then
writes ppn_X from the finished body without this line. Idempotent.
"""
import glob
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from ppunative_gen import read_funcs, HOOK_MARK  # noqa: E402


def main():
    lift, funcs = sys.argv[1], read_funcs(sys.argv[2])
    want = {a: k for k, a in enumerate(funcs)}
    done = set()
    for path in sorted(glob.glob(os.path.join(lift, "ppu_recomp_*.cpp"))):
        text = open(path, encoding="latin-1", newline="").read()
        nl = "\r\n" if "\r\n" in text[:4096] else "\n"
        changed = False
        for a, k in want.items():
            head = "void func_%s(ppu_context* ctx) {" % a
            i = text.find(nl + head + nl)
            if i < 0:
                continue
            i += len(nl)
            j = i + len(head) + len(nl)
            stmt = "    if (__atomic_load_n(&g_ppn_on[%d], __ATOMIC_RELAXED)) { ppn_%s(ctx); return; }   %s" % (k, a, HOOK_MARK)
            done.add(a)
            if text[j:j + len(stmt)] == stmt:
                continue
            decl = 'extern "C" unsigned char g_ppn_on[]; void ppn_%s(ppu_context* ctx);   %s' % (a, HOOK_MARK)
            text = text[:i] + decl + nl + text[i:j] + stmt + nl + text[j:]
            changed = True
        if changed:
            open(path, "w", encoding="latin-1", newline="").write(text)
    miss = [a for a in funcs if a not in done]
    if miss:
        sys.exit("not hooked (no such lifted function): %s" % " ".join(miss))
    print("ok: %d native entry hooks" % len(done))


if __name__ == "__main__":
    main()
