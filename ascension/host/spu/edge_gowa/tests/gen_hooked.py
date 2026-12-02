#!/usr/bin/env python3
"""The EDGE module (218) as the game would build it with the GPU lighting's hook, for test_gpu_light.c: a copy of
src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c with tools/edge_hooks.py's hooks put in again, its HOOKS list plus

    J("73E0/GPU", "edge_gowa/gpu_light.h", "edge_gpu_light_73e0", "000073E0", kind="entrada")

at the end (the entry tools/edge_hooks.py gets in v00.29). Neither the lift nor tools/edge_hooks.py is changed: this
imports the tool and writes the copy elsewhere. Hooks whose header is not there yet are left out (with a note).

    python3 gen_hooked.py <ascension dir> <out.c> [extra include dir ...]
"""
import importlib.util
import os
import sys


def main():
    asc, out = sys.argv[1], sys.argv[2]
    inc = [os.path.join(asc, "host", "spu")] + sys.argv[3:]
    spec = importlib.util.spec_from_file_location("edge_hooks", os.path.join(asc, "tools", "edge_hooks.py"))
    eh = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(eh)
    hooks = list(eh.HOOKS)
    if not any(h["nat"] == "edge_gpu_light_73e0" for h in hooks):
        hooks.append(eh.J("73E0/GPU", "edge_gowa/gpu_light.h", "edge_gpu_light_73e0", "000073E0", kind="entrada"))
    mine = []
    for i, h in enumerate(hooks):
        if h["mod"] != eh.JOB:
            continue
        cab = h["cab"] if "/" in h["cab"] else "edge_otavix/" + h["cab"]
        if not any(os.path.exists(os.path.join(d, cab)) for d in inc):
            print(f"gen_hooked: {h['name']}: {cab} is not there: left out")
            continue
        mine.append((i, h))
    path = os.path.join(asc, "src", "spu", eh.JOB, "spu_recomp.c")
    text = open(path, encoding="utf-8", newline="").read()
    nl = "\r\n" if "\r\n" in text else "\n"
    lines = [l for l in text.split(nl) if eh.MARK not in l]
    lines = eh.apply_module(lines, eh.JOB, mine, False)
    open(out, "w", encoding="utf-8", newline="").write(nl.join(lines))
    gpu = [i for i, h in mine if h["nat"] == "edge_gpu_light_73e0"]
    print(f"gen_hooked: {out}: {len(mine)} hooks, the GPU lighting's id {gpu[0] if gpu else '-'}")


if __name__ == "__main__":
    main()
