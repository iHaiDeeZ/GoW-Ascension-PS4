"""Give the PPU's busy waits for SPU work a way to let go of their core (the PS4 build: ascension/ps4/gowa_ps4.cpp).

usage: python tools/spinwait_patch.py src/recomp-lean

On the PS3 the PPU has its own core, so the game waits for its SPU jobs by spinning. On the PS4 the PPU's thread
shares 6.5 cores with the four threads that run the SPU work, and its spin takes one of them from the work it waits
for: in v00.08's profile ~35% of the main thread's running samples were func_00466E28's two loops (the minimum of
a job list's 16-bit progress counters against a target; then cellSpursGetWorkloadInfo until a flag clears).
This puts `ppu_spin_backoff(site);` at each loop's retry label: a few quick re-checks, then sched_yield (a ready
SPU worker on this core runs), then 50 us sleeps (the core is free whatever the thread's priority). The values
read and their order stay as they were: a re-check only comes later. Idempotent; run it again after a relift.
"""
import glob
import os
import sys

DECL = 'extern "C" void ppu_spin_backoff(int site);   /* tools/spinwait_patch.py */'
# function -> [(retry label, site)]
SITES = {
    "func_00466E28": [("loc_00466EA8", 0), ("loc_00466FE8", 1)],
    # v00.12: the same wait on another path, the minimum of seven 16-bit progress counters against r5 with only
    # the PPU spin hint (or 31,31,31) at its retry label: 43% of the main thread's samples in v00.11's profile
    "func_00466274": [("loc_0046627C", 2)],
    # v00.40: the PPU main thread's waits for SPU work in the PS5 corridor (v00.39's profile). These are on the
    # frame's critical path and the main thread has a core of its own (ps5_kit.c's placement), so they never yield
    # or sleep: ppu_spin_backoff counts their time (the status line) and pauses (sites 3-5: GOWA_SPIN_MAIN).
    #   3: func_003E8298 (the frame's top function) loops while the halfword at [[r30+0xC]+0xE0] is non-zero
    #      (the spin another port's notes describe: 15% of their main thread; 1.2% of ours there)
    "func_003E8298": [("loc_003E8900", 3)],
    #   4: func_00416A00 waits for one job graph node, running the graph's scheduler (func_00416328: scans
    #      every node's dependency counters, which the SPU jobs clear) on each turn
    "func_00416A00": [("loc_00416A34", 4)],
    #   5: func_00416600 runs a whole job graph to the end the same way
    "func_00416600": [("loc_00416644", 5)],
}


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    done = set()
    for d in sys.argv[1:]:
        for path in sorted(glob.glob(os.path.join(d, "ppu_recomp_*.cpp"))):
            text = open(path, encoding="latin-1", newline="").read()
            changed = False
            for fn, labels in SITES.items():
                head = "void %s(ppu_context* ctx) {" % fn
                i = text.find(head)
                if i < 0:
                    continue
                k = text.find("\n")
                nl = "\r\n" if k > 0 and text[k - 1] == "\r" else "\n"
                end = text.find(nl + "}" + nl, i)
                for label, site in labels:
                    stmt = "        ppu_spin_backoff(%d);   /* tools/spinwait_patch.py */" % site
                    j = text.find(nl + label + ":" + nl, i, end)
                    if j < 0:
                        sys.exit("%s: %s has no %s" % (path, fn, label))
                    j += len(nl + label + ":" + nl)
                    if text[j:j + len(stmt)] == stmt:
                        done.add((fn, label))
                        continue
                    text = text[:j] + stmt + nl + text[j:]
                    end += len(stmt) + len(nl)
                    changed = True
                    done.add((fn, label))
                if DECL not in text[:i]:
                    text = text[:i] + DECL + nl + text[i:]
                    changed = True
            if changed:
                open(path, "w", encoding="latin-1", newline="").write(text)
                print("%s: spin waits hooked" % path)
    want = {(fn, label) for fn, labels in SITES.items() for label, _ in labels}
    if done != want:
        sys.exit("not hooked: %s" % sorted(want - done))
    print("ok: %d spin waits" % len(done))


if __name__ == "__main__":
    main()
