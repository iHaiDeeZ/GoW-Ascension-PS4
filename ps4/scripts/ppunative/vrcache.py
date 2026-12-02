#!/usr/bin/env python3
"""vrcache.py BODIES OUT: native versions (ppn_X) of lifted PPU functions (write-back lift, hooks applied).

What changes against the lifted body, nothing else:
  - every VMX register the body uses lives in a local (ppu_vr v_N), loaded from ctx at entry and stored back to
    ctx before each statement that hands ctx out (calls, DRAIN_TRAMPOLINE, hooks) and before every return / the
    end; reloaded after each such statement. VSCR the same (vscr_). The lift keeps them in ctx->vr: every vector
    op is a load and a store through ctx, which (no strict aliasing) the compiler cannot keep in registers across
    guest stores.
  - the byte loops of vperm, lvlx and lvrx become SIMD helpers with the same result (ppn_ops.h).
  - the VMX helpers are always inlined (the lift's --cg vx; the native source defines VMX_INL).
GPRs/FPRs/CR/XER/CTR are untouched (the write-back lift already keeps them in locals), so ctx is identical at every
point anything else can see it, and guest memory is accessed by the same helpers in the same order.
"""
import re
import sys

VPERM = re.compile(r"\{ uint8_t\* a = \(uint8_t\*\)&(v_\d+); uint8_t\* b = \(uint8_t\*\)&(v_\d+); uint8_t\* c = \(uint8_t\*\)&(v_\d+); "
                   r"uint8_t\* d = \(uint8_t\*\)&(v_\d+); uint8_t tmp\[16\]; for \(int i = 0; i < 16; i\+\+\) \{ uint8_t sel = c\[i\] & 0x1F; "
                   r"tmp\[i\] = \(sel < 16\) \? a\[sel\] : b\[sel - 16\]; \} memcpy\(d, tmp, 16\); \}")
LVLX = re.compile(r"\{ uint64_t ea = (.*?); uint32_t sh = \(uint32_t\)\(ea & 0xF\); uint8_t\* m = vm_base \+ \(uint32_t\)\(ea & ~0xFULL\); "
                  r"uint8_t\* d = \(uint8_t\*\)&(v_\d+); for \(int i = 0; i < 16; i\+\+\) d\[i\] = \(sh \+ \(uint32_t\)i < 16\) \? m\[sh \+ i\] : 0; \}")
LVRX = re.compile(r"\{ uint64_t ea = (.*?); uint32_t sh = \(uint32_t\)\(ea & 0xF\); uint8_t\* m = vm_base \+ \(uint32_t\)\(ea & ~0xFULL\); "
                  r"uint8_t\* d = \(uint8_t\*\)&(v_\d+); for \(int i = 0; i < 16; i\+\+\) d\[i\] = \(\(uint32_t\)i >= 16u - sh\) \? m\[i - \(int\)\(16u - sh\)\] : 0; \}")
SYNC = re.compile(r"\(ctx[,)]|DRAIN_TRAMPOLINE")


def transform(addr, body, log=print):
    lines = body.split("\n")
    vrs = sorted({int(n) for n in re.findall(r"ctx->vr\[(\d+)\]", body)})
    uses_vscr = "ctx->vscr" in body
    if not vrs:
        log("func_%s: no VMX registers, skipped" % addr)
        return None, None
    flush = " ".join("memcpy(&ctx->vr[%d], &v_%d, 16);" % (n, n) for n in vrs) + (" ctx->vscr = vscr_;" if uses_vscr else "")
    load = " ".join("memcpy(&v_%d, &ctx->vr[%d], 16);" % (n, n) for n in vrs) + (" vscr_ = ctx->vscr;" if uses_vscr else "")
    o = ["void ppn_%s(ppu_context* ctx) {" % addr,
         "    ppu_vr " + ", ".join("v_%d" % n for n in vrs) + ";" + ("  uint32_t vscr_;" if uses_vscr else ""),
         "    " + load]
    nv = nl = nr = ns = nret = 0
    for ln in lines:
        ln = re.sub(r"ctx->vr\[(\d+)\]", r"v_\1", ln)
        ln = ln.replace("ctx->vscr", "vscr_")
        ln, k = VPERM.subn(r"ppn_vperm(&\4, &\1, &\2, &\3);", ln); nv += k
        ln, k = LVLX.subn(r"ppn_lvlx(&\2, \1);", ln); nl += k
        ln, k = LVRX.subn(r"ppn_lvrx(&\2, \1);", ln); nr += k
        ind = ln[:len(ln) - len(ln.lstrip())]
        if SYNC.search(ln):
            # Flush before, reload after (the fall-through). A path that leaves the line by goto must not have
            # called anything that can change ctx->vr on the way (the switch dispatch's jump-table cases goto
            # before its default's call; the port's hooks only read GPRs). A path that returns needs nothing.
            tail = ln[SYNC.search(ln).start():]
            hooks_only = not re.search(r"\b(func_[0-9A-F]+|ps3_indirect_call(_to)?|ps3_hle_call|lv2_syscall|DRAIN_TRAMPOLINE|ppu_mt\w+|ppu_mcrfs)\b", ln)
            if "goto" in tail and not hooks_only:
                log("func_%s: a call followed by a goto, skipped: %s" % (addr, ln.strip()))
                return None, None
            o += [ind + "{ " + flush + " }", ln, ind + "{ " + load + " }"]; ns += 1
            continue
        if "return;" in ln:
            o += [ind + "{ " + flush + " }", ln]; nret += 1
            continue
        if re.search(r"\bctx\b(?!->)", ln):
            log("func_%s: ctx used another way, skipped: %s" % (addr, ln.strip()))
            return None, None
        o.append(ln)
    o += ["    { " + flush + " }", "}", ""]
    st = (addr, len(vrs), nv, nl, nr, ns, nret)
    log("func_%s: %d VRs, vperm %d, lvlx %d, lvrx %d, sync points %d, returns %d" % st)
    return "\n".join(o), st


def main():
    src, out = sys.argv[1], sys.argv[2]
    text = open(src, encoding="latin-1").read()
    funcs = re.findall(r"^void func_([0-9A-F]+)\(ppu_context\* ctx\) \{\n(.*?)\n\}\n", text, re.S | re.M)
    res = []
    for addr, body in funcs:
        code, st = transform(addr, body)
        if code:
            res.append(code)
    open(out, "w", encoding="latin-1").write("\n".join(res))
    print("%d natives -> %s" % (len(res), out))


if __name__ == "__main__":
    main()
