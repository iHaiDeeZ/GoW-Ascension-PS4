"""Keep the lifted PPU code's pending tail call in the guest thread's context instead of a thread-local (PS5 build).

usage: python tools/tramp_ctx_patch.py src/recomp-lean

A lifted function that ends in a jump to another fragment sets g_trampoline_fn and returns; every call site drains it
(DRAIN_TRAMPOLINE, after every guest call). g_trampoline_fn is thread-local, and the PS5 build has only emulated TLS
(-femulated-tls): each lifted function that makes a call pays __emutls_get_address -> pthread_getspecific once per
run (clang keeps the address for the rest of the function). In v00.39's corridor profile those two were ~4% of the
PPU main thread's samples, the thread the frame waits for.

The pending call belongs to the guest thread, and its ppu_context is the thread's own: every lifted function gets the
caller's ctx, and everything that runs lifted code drains with the ctx it ran it with (runtime/ppu/ppu_loader.cpp's
dispatch, thread entry, guest calls and ppu_run; host/ascension_vram_guard.cpp). So with PPU_TRAMP_CTX set (CMake
ASCENSION_PPU_TRAMP_CTX) the generated code's `g_trampoline_fn` is `ctx->tramp_fn`: this puts that in each lifted
file in place of the thread-local's declaration, and the field into the lift's ppu_recomp.h (runtime/ppu/
ppu_context.h has it too). Without PPU_TRAMP_CTX the files build as before. Idempotent; run it again after a relift.
"""
import glob
import os
import sys

DECL = 'extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);'
MARK = "/* tools/tramp_ctx_patch.py */"
FIELD ="    void   (*tramp_fn)(void*);  /* the pending cross-fragment tail call (PPU_TRAMP_CTX): tools/tramp_ctx_patch.py */"
VRSAVE = "    uint32_t vrsave;"
HDR_MACRO = """
/* tools/tramp_ctx_patch.py: where a pending cross-fragment tail call waits. PPU_TRAMP_CTX: in the guest thread's
 * ppu_context (no thread-local access: the PS5 build's TLS is emulated, a call per lifted function); otherwise the
 * thread-local g_trampoline_fn. Host code that runs lifted code drains PPU_TRAMP(the ctx it ran it with). */
#ifndef PPU_TRAMP
#  if defined(PPU_TRAMP_CTX) && PPU_TRAMP_CTX
#    define PPU_TRAMP(c) ((c)->tramp_fn)
#  else
#    define PPU_TRAMP(c) g_trampoline_fn
#  endif
#endif
"""


def patch_header(path, nl):
    text = open(path, encoding="latin-1", newline="").read()
    changed = False
    if "tramp_fn" not in text:
        i = text.find(VRSAVE)
        if i < 0:
            sys.exit("%s: no `%s` in ppu_context" % (path, VRSAVE.strip()))
        j = text.find(nl, i) + len(nl)
        text = text[:j] + FIELD + nl + text[j:]
        changed = True
    if "define PPU_TRAMP(c)" not in text:
        k = text.find("extern \"C\" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);")
        k = text.find("#endif", k)
        if k < 0:
            sys.exit("%s: no g_trampoline_fn declaration" % path)
        k = text.find(nl, k) + len(nl)
        text = text[:k] + HDR_MACRO.replace("\n", nl) + text[k:]
        changed = True
    if changed:
        open(path, "w", encoding="latin-1", newline="").write(text)
        print("%s: tramp_fn field and PPU_TRAMP" % path)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    n_done = 0
    for d in sys.argv[1:]:
        files = sorted(glob.glob(os.path.join(d, "ppu_recomp_*.cpp")))
        if not files:
            sys.exit("%s: no ppu_recomp_*.cpp" % d)
        first = open(files[0], encoding="latin-1", newline="").read(4096)
        k = first.find("\n")
        nl = "\r\n" if k > 0 and first[k - 1] == "\r" else "\n"
        repl = nl.join([
            "#if defined(PPU_TRAMP_CTX) && PPU_TRAMP_CTX   " + MARK,
            "#define g_trampoline_fn (ctx->tramp_fn)   /* every user is a lifted function's body: its own ctx */",
            "#else",
            DECL,
            "#endif",
        ])
        for path in files:
            text = open(path, encoding="latin-1", newline="").read()
            if MARK in text:
                n_done += 1
                continue
            at = text.find(nl + DECL + nl)
            if at < 0:
                sys.exit("%s: no `%s` line" % (path, DECL))
            if text.find(nl + DECL + nl, at + 1) >= 0:
                sys.exit("%s: two declarations" % path)
            text = text[:at + len(nl)] + repl + text[at + len(nl) + len(DECL):]
            open(path, "w", encoding="latin-1", newline="").write(text)
            n_done += 1
        patch_header(os.path.join(d, "ppu_recomp.h"), nl)
    print("ok: %d lifted files keep the pending tail call in ctx under PPU_TRAMP_CTX" % n_done)


if __name__ == "__main__":
    main()
