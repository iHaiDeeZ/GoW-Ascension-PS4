#!/usr/bin/env python3
"""The reference code for General6's noise natives (test_nz.c): lifted code copied out of
src/spu/jobmod_0be5cb89a80c_e41E8/spu_recomp.c, so the natives are checked against what the game runs without them.

    python3 gen_ref_nz.py <spu_recomp.c> <out.inc>

It writes
  ref_fn_00004930(ctx)  0x4930 as lifted, up to its transfer to 0x4AB0 (spu_native_hooks.py's zero-argument line and
                        the hooks' lines of tools/edge_hooks.py dropped): the state 0x4AB0 starts from
  ref_fn_00004AB0(ctx)  0x4AB0's noise block as lifted, from the entry to its SPU_RET (the code after it in the lifted
                        function is other code the merge put there, reached only by its own labels)
"""
import re
import sys

MOD = "jobmod_0be5cb89a80c_e41E8"


def func(lines, hexaddr):
    head = f"void {MOD}_spu_func_{hexaddr}(spu_context* ctx) {{"
    lo = lines.index(head)
    hi = next(j for j in range(lo + 1, len(lines)) if lines[j] == "}")
    return lo, hi


def keep(l):
    return "/* EDGE_NATIVE */" not in l and "gowa_g6_noise_4930(ctx)" not in l


def main():
    src, out = sys.argv[1], sys.argv[2]
    lines = open(src, encoding="utf-8").read().split("\n")
    res = []
    lo, hi = func(lines, "00004930")
    res.append("static void ref_fn_00004930(spu_context* ctx) {")
    xfer = 0
    for l in lines[lo + 1:hi]:
        if not keep(l):
            continue
        if f"SPU_XFER(ctx, 0x4AB0, {MOD}_spu_func_00004AB0)" in l:
            xfer += 1
            if xfer == 1:
                res.append("    return;")
            continue
        if MOD in l or "SPU_" in l.replace("SPU_RET", ""):
            sys.exit("0x4930: unexpected line: " + l)
        res.append(l)
    res.append("}")
    lo, hi = func(lines, "00004AB0")
    res.append("static void ref_fn_00004AB0(spu_context* ctx) {")
    for l in lines[lo + 1:hi]:
        if not keep(l):
            continue
        res.append(l)
        if "SPU_RET(ctx)" in l:
            break
        if re.search(r"goto|SPU_XFER|SPU_CALL|^loc_", l):
            sys.exit("0x4AB0: the block is not straight-line: " + l)
    else:
        sys.exit("0x4AB0: no SPU_RET")
    res.append("}")
    open(out, "w").write("\n".join(res) + "\n")


if __name__ == "__main__":
    main()
