# Native EDGE code from gow-ascension-pc

The `fn_*.h` and `pl_*.h` headers here are otavix010's, from the PC port
[gow-ascension-pc](https://github.com/otavix010/gow-ascension-pc) (`port/edge/`, MIT: `LICENSE` here), fetched
2026-12-01. They are native versions of loops and functions of the EDGE geometry job (their 1.04 ELF's job at
0x72DF80, our module 218, `src/spu/jobmod_7868e9b847d1_e6D98`) and of its vertex plugins (our `src/spu/pic_*`).
`tools/edge_hooks.py` hooks them into the lifted code; `../edge_hook.h` says how they run.

What is ours:

- `edge_comum.h` replaces theirs (MSVC's `<intrin.h>` and `_InterlockedIncrement`); `../edge_hook.h` supplies what
  their port gave them (`SPU_LS_BASE`, `SPU_SX_RZ`/`SPU_SX_DAZ`, the `_r` float ops, `g_spu_hot_reloc` as our
  `ctx->pic_delta`).
- `fn_0000B1A8.h`: `<immintrin.h>` in place of `<intrin.h>`.
- `pl_0074C580.h`: the `GOWA_EDGE_NATIVO_ON_DEF` guard around `gowa_edge_nativo_on` that their other headers have.

Everything else is as they wrote it.
