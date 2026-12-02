#!/usr/bin/env python3
"""Writes ../g6_r2_1bdd67b54c3b.h from g6_1bdd67b54c3b.h and the template tests/g6_r2_tpl.h:

  @A588ROWS@   g6_a588_run's statements (the slerp call, the normalization, the matrix, the inversion), every register
               store dropped (G6_F -> G6_W ...), fast ops only, ending in the matrix rows: one joint, 128-bit.
  @SLERP2@     g6_slerp_calc's statements and
  @A588ROWS2@  g6_a588_run's, for two joints at a time (one in each 128-bit half of a ymm): every G6_ macro, g6_ helper
               and _mm_ intrinsic replaced by its GY_ / gy_ / _mm256_ form, which the template defines lane for lane
               (the 128-bit halves never mix: shuffles, splats and the frest/frsqest/fi steps work within each half).

    python3 mk_g6r2.py <g6_1bdd67b54c3b.h> <g6_r2_tpl.h> <out.h>

The copies are checked: nothing of the 128-bit forms may be left in the 256-bit ones. tests/run_g6r2.sh regenerates
the header and fails when it differs from the tree's (the original's statements changed)."""
import re
import sys

src, tpl, out = sys.argv[1:4]
lines = open(src).read().split("\n")


def span(start_pred, stop_pred, after=0):
    a = next(i for i in range(after, len(lines)) if start_pred(lines[i]))
    b = next(i for i in range(a, len(lines)) if stop_pred(lines[i]))
    return a, b


# ---- the 128-bit copy of g6_a588_run (one joint) ----
a, b = span(lambda l: l.startswith("G6_INL int g6_a588_run("), lambda l: l == "    if (fast && g6_bad(acc))")
run = lines[a + 1:b]
assert run[0].strip() == "{"
run = run[1:]
res = []
for l in run:
    if "u128* g = ctx->gpr;" in l:
        res.append("    u128 dummy[128];   /* the register stores of the copied statements land here: dead, dropped */")
        res.append("    u128* g = dummy;")
        continue
    if "__m128i G[128], R[128], acc = _mm_setzero_si128();" in l:
        res.append("    __m128i G[128], R[128], acc = *pacc;")
        continue
    l2 = re.sub(r"\bG6_FF\(", "G6_WF(", l)
    l2 = re.sub(r"\bG6_FSH2\(", "G6_WSH2(", l2)
    l2 = re.sub(r"\bG6_FSH\(", "G6_WSH(", l2)
    l2 = re.sub(r"\bG6_F\(", "G6_W(", l2)
    res.append(l2)
rows1 = "\n".join(res)
for bad in ("G6_F(", "G6_FF(", "G6_FSH(", "ctx", "G6_LSW", "G6_LSR"):
    if bad in rows1:
        sys.exit(f"mk_g6r2: `{bad}` left in the 128-bit copy")

# ---- the 256-bit copies ----
SUBS = [
    (r"\bG6_F53F\(", "GY_WF("), (r"\bG6_F53SH2\(", "GY_WSH2("), (r"\bG6_F53SH\(", "GY_WSH("), (r"\bG6_F53\(", "GY_W("),
    (r"\bG6_FF\(", "GY_WF("), (r"\bG6_FSH2\(", "GY_WSH2("), (r"\bG6_FSH\(", "GY_WSH("), (r"\bG6_F\(", "GY_W("),
    (r"\bG6_WF\(", "GY_WF("), (r"\bG6_WSH2\(", "GY_WSH2("), (r"\bG6_WSH\(", "GY_WSH("), (r"\bG6_W\(", "GY_W("),
    (r"\bG6_(FA|FS|FM|FMZ|FMA|FNMS|FNMSZ|FMS|FCGTF|FI|SELB|K|SPLAT0|ROT1|ROT2|ROT3|K_C1B0|K_C1C0|K_C1D0|K_C1E0|PSH_i19|PSH_i70)\b",
     r"GY_\1"),
    (r"\b_mm_xor_si128\b", "_mm256_xor_si256"), (r"\b_mm_and_si128\b", "_mm256_and_si256"),
    (r"\b_mm_add_epi32\b", "_mm256_add_epi32"), (r"\b_mm_srai_epi32\b", "_mm256_srai_epi32"),
    (r"\b_mm_srli_epi32\b", "_mm256_srli_epi32"), (r"\b_mm_cmpeq_epi32\b", "_mm256_cmpeq_epi32"),
    (r"\b_mm_setzero_si128\b", "_mm256_setzero_si256"), (r"\b_mm_unpacklo_epi32\b", "_mm256_unpacklo_epi32"),
    (r"\b_mm_set1_epi8\b", "_mm256_set1_epi8"), (r"\b_mm_shuffle_epi8\b", "_mm256_shuffle_epi8"),
    (r"\b_mm_setr_epi32\(", "GY_SETR("), (r"\b_mm_cvtsi32_si128\(", "GY_CVT("),
    (r"\bg6_frsqest_s\(", "gy_frsqest_s("), (r"\bg6_frest_s\(", "gy_frest_s("), (r"\bg6_cflts0\(", "gy_cflts0("),
    (r"\bg6_csflt0\(", "gy_csflt0("), (r"\bg6_sidx\(", "gy_sidx("),
    (r"spu_xv\(spu_shufb\(spu_xu\((G\[\d+\])\), spu_xu\((G\[\d+\])\), spu_xu\((G\[\d+\])\)\)\)", r"gy_shufb(\1, \2, \3)"),
    (r"\b__m128i\b", "__m256i"),
]


def to256(body):
    out = []
    for l in body:
        if re.match(r"\s*#define G6_PSH_", l) or "u128* g = ctx->gpr;" in l:
            continue
        if "__m128i G[128], R[128], acc = _mm_setzero_si128();" in l:
            out.append("    __m256i G[128], R[128], acc = *pacc;")
            continue
        if "const int inv = g6_w0(G[16]) != 0;" in l:
            out.append("    const int inv = gy_flag(G[16]);   /* bit 0: the low joint inverts, bit 1: the high one */")
            continue
        if "g6_slerp_calc(G, R, g, &acc, fast, 1);" in l:
            out.append(l.replace("g6_slerp_calc(G, R, g, &acc, fast, 1);", "gy_slerp(G, R, &acc);"))
            continue
        for p, r in SUBS:
            l = re.sub(p, r, l)
        out.append(l)
    text = "\n".join(out)
    code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)   # the comments may name anything
    for bad in ("G6_", "g6_", "_mm_", "__m128i", "spu_", "ctx", "u128"):
        m = re.search(r"\b" + re.escape(bad) if bad[0] != "_" else re.escape(bad), code)
        if m:
            ctxl = code[max(0, m.start() - 60):m.start() + 60].replace("\n", " ")
            sys.exit(f"mk_g6r2: `{bad}` left in the 256-bit copy: ...{ctxl}...")
    return text


SUBS4 = [
    (r"\b__m256i\b", "y2"), (r"\bGY_", "GZ_"), (r"\bgy_", "gz_"),
    (r"\b_mm256_xor_si256\b", "y2_xor"), (r"\b_mm256_and_si256\b", "y2_and"), (r"\b_mm256_add_epi32\b", "y2_add"),
    (r"\b_mm256_srai_epi32\b", "y2_srai"), (r"\b_mm256_srli_epi32\b", "y2_srli"), (r"\b_mm256_cmpeq_epi32\b", "y2_cmpeq"),
    (r"\b_mm256_setzero_si256\b", "y2_zero"), (r"\b_mm256_unpacklo_epi32\b", "y2_unpacklo"),
    (r"\b_mm256_set1_epi8\b", "y2_set1_8"), (r"\b_mm256_shuffle_epi8\b", "y2_shuf8"),
]


def to512(text):
    """the 256-bit statements for two ymm at a time (four joints): every type, macro, helper and intrinsic as its y2
    form, which applies the 256-bit one to each of the two ymm -- the two chains interleaved, statement by statement"""
    for p, r in SUBS4:
        text = re.sub(p, r, text)
    text = text.replace("/* bit 0: the low joint inverts, bit 1: the high one */",
                        "/* bit k: joint k inverts (bits 0, 1 the first ymm, 2, 3 the second) */")
    code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    m = re.search(r"_mm256_|\bGY_|\bgy_|__m256i", code)
    if m:
        sys.exit(f"mk_g6r2: `{code[m.start():m.start() + 30]}` left in the four-joint copy")
    return text


a, b = span(lambda l: l.startswith("G6_INL void g6_slerp_calc("), lambda l: l == "    *pacc = acc;")
slerp = lines[a + 1:b]
assert slerp[0].strip() == "{" and "__m128i acc = *pacc;" in slerp[1]
slerp2 = to256(["    __m256i acc = *pacc;"] + slerp[2:])
a, b = span(lambda l: l.startswith("G6_INL int g6_a588_run("), lambda l: l == "    if (fast && g6_bad(acc))")
run = lines[a + 1:b]
assert run[0].strip() == "{"
rows2 = to256(run[1:])
slerp4, rows4 = to512(slerp2), to512(rows2)
t = open(tpl).read().replace("@A588ROWS@", rows1).replace("@SLERP2@", slerp2).replace("@A588ROWS2@", rows2)
t = t.replace("@SLERP4@", slerp4).replace("@A588ROWS4@", rows4)
open(out, "w").write(t)
print(f"{out}: g6_a588_run copied ({len(res)} lines); for two joints a ymm and for four (two ymm): g6_slerp_calc, "
      "g6_a588_run")
