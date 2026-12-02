#!/usr/bin/env python3
"""Native code at the entry of chosen lifted SPU functions (after the SPU lift; src/spu is generated, so this runs
again after every lift: prepare.sh step 5, relift scripts).

tools/spu_native_hooks.json names, per lifted module (a folder of src/spu), the function and the native routine
(host/spu/*.c) called at its entry:
  "name"   the routine runs first (void name(spu_context*)), then the lifted code;
  "?name"  the routine may take the whole function: int name(spu_context*), nonzero = the function returns to its
           link (SPU_RET) at once.
Only function entries: a function whose code the lifter also merged into another function (a loc_XXXXXXXX label
there, entered by goto) would bypass the hook on that way, so that is refused.

    python3 tools/spu_native_hooks.py <src/spu>
Idempotent (a hooked function is left as it is).
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    spu_dir = sys.argv[1]
    hooks = json.load(open(os.path.join(HERE, "spu_native_hooks.json"), encoding="utf-8"))
    for module, funcs in sorted(hooks.items()):
        if module.startswith("_"):
            continue   # comments
        path = os.path.join(spu_dir, module, "spu_recomp.c")
        if not os.path.exists(path):
            sys.exit("spu_native_hooks: no lifted module %s (%s)" % (module, path))
        src = open(path, encoding="utf-8").read()
        if src.startswith("/* SPU_REGPASS"):
            sys.exit("spu_native_hooks: %s: spu_regpass.py already ran on this lift; entry hooks go in before it "
                     "(scripts/relift-spu-wb.sh)" % path)
        changed = False
        for func, native in sorted(funcs.items()):
            takes = native.startswith("?")
            name = native.lstrip("?")
            call = ("    if (%s(ctx)) SPU_RET(ctx);\n" if takes else "    %s(ctx);\n") % name
            head = "void %s(spu_context* ctx) {\n" % func
            if src.count(head) != 1:
                sys.exit("spu_native_hooks: %s not found once in %s" % (func, module))
            # its loop's own back edge may carry its label inside it; anywhere else the label means a copy
            label = "\nloc_%s:\n" % func[-8:]
            own0 = src.index(head)
            own1 = src.find("\n}\n", own0)
            pos = src.find(label)
            while pos >= 0:
                if not (own0 < pos < own1):
                    sys.exit("spu_native_hooks: %s's code is also merged into another function (%s): an entry hook "
                             "would miss that way in (make it a function of its own: tools/jobmods_extra_funcs.json)"
                             % (func, label.strip()))
                pos = src.find(label, pos + 1)
            at = src.index(head) + len(head)
            if src.startswith(call, at):
                print("spu_native_hooks: %s -> %s (already)" % (func, name))
                continue
            src = src[:at] + call + src[at:]
            changed = True
            print("spu_native_hooks: %s -> %s" % (func, name))
        if changed:
            decls = "".join(("int %s(spu_context* ctx);\n" if n.startswith("?") else "void %s(spu_context* ctx);\n")
                            % n.lstrip("?") for n in sorted(set(funcs.values())))
            m = re.search(r"^void \w+\(spu_context\* ctx\) \{$", src, re.M)
            if not m:
                sys.exit("spu_native_hooks: no function in %s" % module)
            if decls not in src:
                src = src[:m.start()] + "/* tools/spu_native_hooks.py */\n" + decls + "\n" + src[m.start():]
            with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f:
                f.write(src)
            os.replace(path + ".tmp", path)


if __name__ == "__main__":
    main()
