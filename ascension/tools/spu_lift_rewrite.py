#!/usr/bin/env python3
"""The lifter's three exit/channel rewrites applied to an existing SPU lift (src/spu), as a fresh lift with them on
would emit (ps3kit tools/spu_lifter.py: direct_exits, calltail_brackets, chfast_channels):

  SPU_LIFT_DIRECT   a trampoline exit becomes SPU_XFER / SPU_XFER_IB: with SPU_DIRECT=1 at run time it tail-calls
                    its target when the drain loop's step would do nothing else (not in PIC pieces: their natives
                    redirect the trampoline their lifted entries leave)
  SPU_LIFT_CALLTAIL the end of a call bracket becomes SPU_CALL_END: spu_drain_call's fast case and the image restore
                    inline
  SPU_LIFT_CHFAST   MFC parameter channel writes and status reads as spu_wrch_k / spu_rdch_k: the field store or
                    load inline

    python3 tools/spu_lift_rewrite.py <src/spu> [--no-direct] [--no-calltail] [--no-chfast]
Idempotent (a rewritten line no longer matches). Run after a lift and after tools/spu_native_hooks.py.
"""
import glob
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
KIT_TOOLS = os.path.join(HERE, "..", "..", "ps3kit", "tools")
sys.path.insert(0, os.path.abspath(KIT_TOOLS))
import spu_lifter  # noqa: E402


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    root = sys.argv[1]
    flags = set(sys.argv[2:])
    files = sorted(glob.glob(os.path.join(root, "*", "spu_recomp.c")))
    totals = [0, 0, 0]
    for path in files:
        pic = os.path.basename(os.path.dirname(path)).startswith("pic_")
        lines = open(path, encoding="utf-8").read().split("\n")
        out = []
        n = [0, 0, 0]
        for line in lines:
            new = line
            if "--no-direct" not in flags and not pic:
                new = spu_lifter.direct_exits([new])[0]
                if new != line:
                    n[0] += 1
            if "--no-calltail" not in flags:
                b = spu_lifter.calltail_brackets([new])[0]
                if b != new:
                    n[1] += 1
                new = b
            if "--no-chfast" not in flags:
                b = spu_lifter.chfast_channels([new])[0]
                if b != new:
                    n[2] += 1
                new = b
            out.append(new)
        if any(n):
            with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f:
                f.write("\n".join(out))
            os.replace(path + ".tmp", path)
        totals = [a + b for a, b in zip(totals, n)]
    print("spu_lift_rewrite: %d files; direct exits %d, call ends %d, fast channels %d"
          % (len(files), totals[0], totals[1], totals[2]))


if __name__ == "__main__":
    main()
