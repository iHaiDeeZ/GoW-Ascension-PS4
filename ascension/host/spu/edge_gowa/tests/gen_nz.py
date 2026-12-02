#!/usr/bin/env python3
"""General6's noise, jobmod_0be5cb89a80c_e41E8: the lifted code of the noise routine turned into intrinsics for
../nz_0be5cb89a80c.h, value for value. Two functions:
  nz_4ab0_body  0x4AB0's block (its entry to its SPU_RET: 767 statements, no branches, no stores)
  nz_4930_body  0x4930's block (to its transfer to 0x4AB0: the floors, the saves of r80-r94 / r126 and the back
                chain) followed by 0x4AB0's block, as the transfer runs them

    python3 gen_nz.py <spu_recomp.c> <out: nz_0be5cb89a80c_gen.h> [-v]

1. The statements become a graph of SSA values (an op on words of four lanes each; the registers the code reads
   before writing them are its entry values); a store is a node with an effect, kept in its place.
2. Which lanes of each value matter, backwards from the registers the code leaves (all four lanes of each) and the
   stores: a lanewise op needs the same lanes of its operands, a word shuffle the lanes it moves, an address or a
   rotation amount lane 0 only. Values no lane of which matters are left out: the lifted code's exact path for one
   of them would change nothing either.
3. A value of which only lane 0 matters, made by an integer op, is computed in a general register; a table load
   rotated by its own address (lqx + rotqby: perm[i]) whose lane 0 alone matters becomes a 32-bit load (the amount a
   multiple of 4: shown from the ops, and for an image base r126 - r73 taken at 0x4AB0's entry checked there).
4. The float tests: a float op whose operands have proved bounds gets the bound of its result (interval arithmetic:
   round toward zero never rounds a magnitude up) and no test; one with an operand without a bound (a coordinate, a
   bit op's result) is tested at run time, against CB (16: the points' fractions are in [0, 1]) or, in 0x4930's part
   (x - 0.99999994 for x < 0, as large as the coordinates), against BIG; data the float ops use (a word loaded from
   the local store, or r63/r65/r66 at 0x4AB0's entry, which 0x4930 loaded from the module's constants) is tested
   itself against CB, once for all its uses. Every proved bound must stay below 2^126, far from the suspect results
   (|r| >= 0x7F7FFFFF, the lift's own test, after which it redoes an op on its exact path); no tested value reaches
   them either: a suspect result (Inf, NaN, FLT_MAX and the rest) fails its test, and a float op with an exponent-255
   operand gives Inf or NaN on the host. Only the lanes that matter are tested.
5. The ops, exact as the lift's:
  shufb      by the splat 0x00010203 (r16: 0x4930's ila, checked at 0x4AB0's entry) -> word 0 splat; by the quads
             loaded from LS 0x8450 / 0x8480 (checked) -> words 1-4 / 2-5 of a:b; by cwd of r1 + k (r1 & 0xC checked
             0) -> a word insert. Any other control stops the generator.
  rotqby     pshufb by a table of the 16 rotations; of a value just loaded, of the raw line (byte swap included)
  loads      the raw line at (address & 0x3FFF0), byte-swapped by words; stores the same way back
  fa fs fm fma fms   the SSE/FMA op (raw) and pos0 (+ 0.0, the register's value: a zero is +0); float operands read
             the raw value (a float result does not depend on the sign of a zero operand once pos0 is applied, and
             the tests see magnitudes), everything else the pos0 value
  cflts 173  nz_cflts0; the integer ops as SSE ops or their 32-bit forms; cwd by spu_helpers.h's spu_cwd
Emission keeps the lift's order (it interleaves the four points; a depth-first order measured slower).
"""
import re
import struct
import sys

MOD = "jobmod_0be5cb89a80c_e41E8"
CB = 16.0          # the run-time bound of the fractions and of the data
BIG = struct.unpack("<f", struct.pack("<I", 0x7F7FFFFE))[0]   # the run-time bound of 0x4930's floats (the
                   # coordinates): any value the lift does not take for suspect (|r| < 0x7F7FFFFF)
DATA_ENTRIES = (63, 65, 66)   # at 0x4AB0's entry: 0x4930 loaded them from LS 0x84C0, 0x84E0, 0x84F0


def fbits(f):
    return struct.unpack("<I", struct.pack("<f", f))[0]


def block(path, fn, stop):
    lines = open(path).read().split("\n")
    head = f"void {MOD}_spu_func_{fn}(spu_context* ctx) {{"
    lo = lines.index(head)
    out = []
    for l in lines[lo + 1:]:
        if "/* EDGE_NATIVE */" in l or l.lstrip().startswith("spu_xr ") or "gowa_g6_noise_4930(ctx)" in l:
            continue
        if stop in l:
            return out
        l = re.sub(r"\s*spu_xst\(ctx, \d+, _r\d+\);", "", l)
        l = re.sub(r"_r(\d+) = spu_xld\(ctx, \d+\);\s*", "", l)
        l = l.strip()
        if l in ("", "/* nop */;", "/* branch hint (ignored) */;"):
            continue
        if re.search(r"goto|SPU_|^loc_", l):
            sys.exit(f"gen_nz: 0x{fn}: the block is not straight-line: " + l)
        out.append(l)
    sys.exit(f"gen_nz: 0x{fn}: no `{stop}`")


ST = re.compile(r"^_r(\d+) = spu_xv\(spu_(\w+)\((.*)\)\);$")
STW = re.compile(r"^spu_xls_write\(ctx, _ls, spu_xw\(_r(\d+)\) \+ (-?0x[0-9A-F]+|-?\d+), spu_xu\(_r(\d+)\)\);$")


def parse(stmts):
    res = []
    for s in stmts:
        mw = STW.match(s)
        if mw:
            res.append((None, "st", [("r", int(mw.group(1))), ("i", int(mw.group(2), 0)), ("r", int(mw.group(3)))]))
            continue
        m = ST.match(s)
        if not m:
            sys.exit("gen_nz: cannot parse: " + s)
        d, op, args = int(m.group(1)), m.group(2), m.group(3)
        if op == "xls_read":
            a = args.split(", ", 2)[2]
            m2 = re.fullmatch(r"spu_xw\(_r(\d+)\) \+ spu_xw\(_r(\d+)\)", a)
            m3 = re.fullmatch(r"spu_xw\(_r(\d+)\) \+ (-?0x[0-9A-F]+|-?\d+)", a)
            m4 = re.fullmatch(r"(0x[0-9A-F]+)", a)
            if m2:
                res.append((d, "ldx", [("r", int(m2.group(1))), ("r", int(m2.group(2)))]))
            elif m3:
                res.append((d, "ldo", [("r", int(m3.group(1))), ("i", int(m3.group(2), 0))]))
            elif m4:
                res.append((d, "lda", [("i", int(m4.group(1), 0))]))
            else:
                sys.exit("gen_nz: load " + a)
            continue
        al = []
        for x in args.split(", "):
            m5 = re.fullmatch(r"spu_xu\(_r(\d+)\)", x)
            al.append(("r", int(m5.group(1))) if m5 else ("i", int(x, 0)))
        res.append((d, op, al))
    return res


def sext(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


LANEWISE = {"add", "sub", "and", "andn", "or", "xor", "shl", "sra", "srl", "srlv", "cgt", "cflts",
            "fa", "fs", "fm", "fma", "fms", "p0", "bsw"}
SCALAR_OK = {"add", "sub", "and", "andn", "or", "xor", "shl", "sra", "srl", "srlv", "cgt"}
FLOAT = {"fa", "fs", "fm", "fma", "fms"}
SPLAT0 = 0x00010203


class Node:
    __slots__ = ("name", "op", "args", "imm", "demand", "scalar", "m4", "raw", "big")

    def __init__(self, name, op, args, imm=None):
        self.name, self.op, self.args, self.imm = name, op, args, imm
        self.demand, self.scalar, self.m4, self.raw, self.big = 0, False, False, None, False


class Gen:
    def __init__(self):
        self.nodes = []
        self.cur = {}      # register -> node (its pos0 / plain value)
        self.entry = {}
        self.consts = {}
        self.pic = None    # an image base r126 - r73 from the entry registers: checked a multiple of 4 at the entry
        self.r1off = {}    # node -> offset from the entry r1
        self.ldabs = {}    # node -> the absolute address of a constant-address load (its bswap node)
        self.cwdpos = {}   # cwd node -> the word it inserts at
        self.nfloat = 0
        self.big = False   # making 0x4930's part: its float tests use BIG

    def mk(self, op, args, imm=None):
        n = Node(f"v{len(self.nodes)}", op, args, imm)
        n.big = self.big
        self.nodes.append(n)
        return n

    def k(self, v):
        v &= 0xFFFFFFFF
        if v not in self.consts:
            n = self.mk("k", [], v)
            n.m4 = v % 4 == 0
            self.consts[v] = n
        return self.consts[v]

    def get(self, r):
        if r not in self.cur:
            n = self.mk("entry", [], r)
            self.entry[r] = n
            self.cur[r] = n
        return self.cur[r]

    def F(self, n):
        return n.raw or n

    def stmt(self, d, op, al):
        P = lambda i: self.get(al[i][1])
        I = lambda i: al[i][1]
        if op == "st":
            n = self.mk("st", [P(0), P(2)], I(1))
            n.demand = 15   # an effect: always made
            return
        if op in FLOAT:
            self.nfloat += 1
            cnt = 3 if op in ("fma", "fms") else 2
            r = self.mk(op, [self.F(P(i)) for i in range(cnt)])
            p = self.mk("p0", [r])
            p.raw = r
            self.cur[d] = p
            return
        if op == "shlqbyi":
            assert I(1) == 0
            self.cur[d] = P(0)
            return
        if op in ("rotqbyi", "shufb"):
            if op == "rotqbyi":
                n = I(1) & 15
                assert n % 4 == 0
                kind, srcs = ("shuf", [(i + n // 4) & 3 for i in range(4)]), [P(0)]
            else:
                a, b, c = P(0), P(1), P(2)
                if (c.op == "entry" and c.imm == 16) or (c.op == "k" and c.imm == SPLAT0):
                    kind, srcs = ("shuf", [0, 0, 0, 0]), [a]
                elif self.ldabs.get(c) == 0x8450:
                    kind, srcs = ("alignr", 1), [a, b]
                elif self.ldabs.get(c) == 0x8480:
                    kind, srcs = ("alignr", 2), [a, b]
                elif c in self.cwdpos:
                    kind, srcs = ("ins", self.cwdpos[c]), [a, b]
                else:
                    sys.exit(f"gen_nz: shufb by {c.name} ({c.op}): not a control the native knows")
            p = self.mk(kind[0], srcs, kind[1])
            if any(s.raw for s in srcs):
                p.raw = self.mk(kind[0], [self.F(s) for s in srcs], kind[1])
            self.cur[d] = p
            return
        if op == "a":
            n = self.mk("add", [P(0), P(1)])
            n.m4 = P(0).m4 and P(1).m4
        elif op == "ai":
            n = self.mk("add", [P(0), self.k(sext(I(1), 10))])
            n.m4 = P(0).m4 and sext(I(1), 10) % 4 == 0
            if P(0) in self.r1off or (P(0).op == "entry" and P(0).imm == 1):
                self.r1off[n] = self.r1off.get(P(0), 0) + sext(I(1), 10)
        elif op == "sf":
            n = self.mk("sub", [P(1), P(0)])
            if P(1).op == "entry" and P(1).imm == 126 and P(0).op == "entry" and P(0).imm == 73:
                assert self.pic is None
                self.pic = n
                n.m4 = True       # checked at the entry
            else:
                n.m4 = P(0).m4 and P(1).m4
        elif op == "sfi":
            n = self.mk("sub", [self.k(sext(I(1), 10)), P(0)])
        elif op == "and":
            n = self.mk("and", [P(0), P(1)])
            n.m4 = P(0).m4 or P(1).m4
        elif op == "andc":
            n = self.mk("andn", [P(0), P(1)])
            n.m4 = P(0).m4
        elif op == "or":
            n = self.mk("or", [P(0), P(1)])
            n.m4 = P(0).m4 and P(1).m4
        elif op == "andi":
            n = self.mk("and", [P(0), self.k(sext(I(1), 10))])
            n.m4 = P(0).m4 or sext(I(1), 10) % 4 == 0
        elif op == "xori":
            n = self.mk("xor", [P(0), self.k(sext(I(1), 10))])
        elif op == "shli":
            sh = I(1) & 0x3F
            if sh < 32:
                n = self.mk("shl", [P(0)], sh)
                n.m4 = sh >= 2 or P(0).m4
            else:
                n = self.k(0)
        elif op == "rotmai":
            n = self.mk("sra", [P(0)], min((0 - I(1)) & 0x3F, 31))
        elif op == "rotmi":
            sh = (0 - I(1)) & 0x3F
            n = self.mk("srl", [P(0)], sh) if sh < 32 else self.k(0)
        elif op == "rotm":
            n = self.mk("srlv", [P(0), P(1)])
        elif op == "cgti":
            n = self.mk("cgt", [P(0), self.k(sext(I(1), 10))])
        elif op == "il":
            n = self.k(sext(I(0), 16))
        elif op == "ila":
            n = self.k(I(0) & 0x3FFFF)
        elif op == "ilhu":
            n = self.k((I(0) & 0xFFFF) << 16)
        elif op == "iohl":
            n = self.mk("or", [P(0), self.k(I(1) & 0xFFFF)])
        elif op == "link":
            n = self.mk("kv", [], (I(0), 0, 0, 0))
            n.m4 = I(0) % 4 == 0
        elif op == "fsmbi":
            assert I(0) == 0
            n = self.k(0)
        elif op == "rotqby":
            src = P(0)
            n = self.mk("ldrot", [src.args[0], P(1)]) if src.op == "bsw" else self.mk("rotv", [src, P(1)])
        elif op == "cwd":
            n = self.mk("cwd", [P(0)], I(1))
            if P(0) in self.r1off:
                self.cwdpos[n] = ((self.r1off[P(0)] + I(1)) & 0xC) >> 2
        elif op == "cflts":
            assert I(1) == 173
            n = self.mk("cflts", [self.F(P(0))])   # truncation: a zero of either sign gives 0
        elif op in ("ldx", "ldo", "lda"):
            if op == "ldx":
                raw = self.mk("raw", [P(0), P(1)], 0)
            elif op == "ldo":
                raw = self.mk("raw", [P(0)], I(1))
            else:
                raw = self.mk("raw", [], I(0))
            n = self.mk("bsw", [raw])
            if op == "lda":
                self.ldabs[n] = I(0)
        else:
            sys.exit("gen_nz: op " + op)
        self.cur[d] = n

    def analyse(self, parts):
        for big, st in parts:
            self.big = big
            for d, op, al in st:
                self.stmt(d, op, al)
        self.big = False
        self.finals = sorted(r for r in self.cur if self.cur[r].op != "entry" or self.cur[r].imm != r)
        for r in self.finals:
            self.cur[r].demand = 15
        bit = lambda i: 1 << i
        for n in reversed(self.nodes):
            m = n.demand
            if not m:
                continue
            if n.op in LANEWISE:
                for a in n.args:
                    a.demand |= m
            elif n.op == "shuf":
                for i in range(4):
                    if m & bit(i):
                        n.args[0].demand |= bit(n.imm[i])
            elif n.op == "alignr":
                for i in range(4):
                    if m & bit(i):
                        j = i + n.imm
                        n.args[0 if j < 4 else 1].demand |= bit(j & 3)
            elif n.op == "ins":
                if m & bit(n.imm):
                    n.args[0].demand |= 1
                n.args[1].demand |= m & ~bit(n.imm)
            elif n.op == "ldrot":
                if m == 1 and n.args[1].m4:
                    n.scalar = True          # a 32-bit load: the raw line is not needed for it
                    for a in n.args[0].args:
                        a.demand |= 1
                else:
                    n.args[0].demand |= 15
                n.args[1].demand |= 1
            elif n.op == "rotv":
                n.args[0].demand |= 15
                n.args[1].demand |= 1
            elif n.op in ("raw", "cwd"):
                for a in n.args:
                    a.demand |= 1
            elif n.op == "st":
                n.args[0].demand |= 1
                n.args[1].demand |= 15
            elif n.op in ("k", "kv", "entry"):
                pass
            else:
                sys.exit("gen_nz: demand of " + n.op)
        for n in self.nodes:
            if n.demand == 1 and n.op in SCALAR_OK:
                n.scalar = True
        self.users = {}
        for n in self.nodes:
            if n.demand:
                for a in n.args:
                    self.users.setdefault(a, []).append(n)

    def bounds(self):
        self.bound, self.checked = {}, {}
        leaves = {}
        for n in self.nodes:
            a = [self.bound.get(x) for x in n.args]
            b = None
            lv = set()
            for x in n.args:
                lv |= leaves.get(x, set())
            if n.op == "bsw" or (n.op == "entry" and n.imm in DATA_ENTRIES):
                b, lv = CB, {n}
            elif n.op in ("k", "kv"):
                ws = [n.imm] if n.op == "k" else list(n.imm)
                if all(((w >> 23) & 0xFF) != 0xFF for w in ws):
                    b = max(0.0 if ((w >> 23) & 0xFF) == 0 else abs(struct.unpack("<f", struct.pack("<I", w))[0])
                            for w in ws)
            elif n.op in ("p0", "shuf"):
                b = a[0]
            elif n.op in ("alignr", "ins"):
                b = None if None in a else max(a)
            elif n.op in ("and", "andn"):   # bits cleared: the magnitude can only go down
                b = a[0] if n.op == "andn" else (None if a[0] is None and a[1] is None else
                                                  max(x for x in a if x is not None))
            elif n.op in FLOAT:
                if n.demand:
                    for x in lv:
                        self.checked.setdefault(x, CB)
                lv = set()
                if None in a:
                    b = BIG if n.big else CB
                    if n.demand:
                        self.checked[n] = b
                elif n.op in ("fa", "fs"):
                    b = a[0] + a[1]
                elif n.op == "fm":
                    b = a[0] * a[1]
                else:
                    b = a[0] * a[1] + a[2]
                if b >= 2.0 ** 126 and n.demand and n not in self.checked:
                    sys.exit(f"gen_nz: {n.name} ({n.op}) bounded by {b}: too large to leave untested")
            elif n.op not in ("p0", "shuf", "alignr", "ins", "and", "andn"):
                lv = set()
            self.bound[n] = b
            if lv:
                leaves[n] = lv

    # ---- emission ----
    def vec(self, n):
        if n.op == "k":
            return f"NZ_K(0x{n.imm:X}u)"
        if n.op == "kv":
            return "_mm_setr_epi32(" + ", ".join(f"(int)0x{w:X}u" for w in n.imm) + ")"
        if n.op == "entry":
            return f"e{n.imm}"
        return f"_mm_cvtsi32_si128((int){n.name})" if n.scalar else n.name

    def sc(self, n):
        if n.op == "k":
            return f"0x{n.imm:X}u"
        if n.op == "kv":
            return f"0x{n.imm[0]:X}u"
        if n.op == "entry":
            return f"nz_w0(e{n.imm})"
        return n.name if n.scalar else f"nz_w0({n.name})"

    def addr(self, raw):
        parts = [self.sc(x) for x in raw.args] + ([f"0x{raw.imm & 0xFFFFFFFF:X}u"] if raw.imm else [])
        return " + ".join(parts) if parts else "0u"

    def expr(self, n):
        a = n.args
        V, S = self.vec, self.sc
        if n.scalar:
            return {
                "add": lambda: f"{S(a[0])} + {S(a[1])}",
                "sub": lambda: f"{S(a[0])} - {S(a[1])}",
                "and": lambda: f"{S(a[0])} & {S(a[1])}",
                "andn": lambda: f"{S(a[0])} & ~{S(a[1])}",
                "or": lambda: f"{S(a[0])} | {S(a[1])}",
                "xor": lambda: f"{S(a[0])} ^ {S(a[1])}",
                "shl": lambda: f"{S(a[0])} << {n.imm}",
                "sra": lambda: f"(uint32_t)((int32_t){S(a[0])} >> {n.imm})",
                "srl": lambda: f"{S(a[0])} >> {n.imm}",
                "srlv": lambda: f"nz_srlv1({S(a[0])}, {S(a[1])})",
                "cgt": lambda: f"((int32_t){S(a[0])} > (int32_t){S(a[1])} ? 0xFFFFFFFFu : 0u)",
                "ldrot": lambda: f"nz_lw(ls, {self.addr(a[0])}, {S(a[1])})",
            }[n.op]()
        splat_sc = lambda x: f"_mm_set1_epi32((int){S(x)})"
        return {
            "raw": lambda: f"nz_raw(ls, {self.addr(n)})",
            "add": lambda: f"_mm_add_epi32({V(a[0])}, {V(a[1])})",
            "sub": lambda: f"_mm_sub_epi32({V(a[0])}, {V(a[1])})",
            "and": lambda: f"_mm_and_si128({V(a[0])}, {V(a[1])})",
            "andn": lambda: f"_mm_andnot_si128({V(a[1])}, {V(a[0])})",
            "or": lambda: f"_mm_or_si128({V(a[0])}, {V(a[1])})",
            "xor": lambda: f"_mm_xor_si128({V(a[0])}, {V(a[1])})",
            "shl": lambda: f"_mm_slli_epi32({V(a[0])}, {n.imm})",
            "sra": lambda: f"_mm_srai_epi32({V(a[0])}, {n.imm})",
            "srl": lambda: f"_mm_srli_epi32({V(a[0])}, {n.imm})",
            "srlv": lambda: f"nz_srlv({V(a[0])}, {V(a[1])})",
            "cgt": lambda: f"_mm_cmpgt_epi32({V(a[0])}, {V(a[1])})",
            "shuf": lambda: (splat_sc(a[0]) if n.imm == [0, 0, 0, 0] and a[0].scalar else
                             f"_mm_shuffle_epi32({V(a[0])}, _MM_SHUFFLE({n.imm[3]}, {n.imm[2]}, {n.imm[1]}, {n.imm[0]}))"),
            "alignr": lambda: f"_mm_alignr_epi8({V(a[1])}, {V(a[0])}, {4 * n.imm})",
            "ins": lambda: (f"_mm_blend_epi32({V(a[1])}, {splat_sc(a[0])}, {1 << n.imm})" if a[0].scalar else
                            f"_mm_blend_epi32({V(a[1])}, _mm_shuffle_epi32({V(a[0])}, 0), {1 << n.imm})"),
            "rotv": lambda: f"_mm_shuffle_epi8({V(a[0])}, nz_rot[{S(a[1])} & 15u])",
            "ldrot": lambda: f"_mm_shuffle_epi8({V(a[0])}, nz_ldrot[{S(a[1])} & 15u])",
            "bsw": lambda: f"_mm_shuffle_epi8({V(a[0])}, NZ_BSWAP)",
            "cwd": lambda: f"spu_xv(spu_cwd(spu_xu({V(a[0])}), {n.imm}))",
            "cflts": lambda: f"nz_cflts0({V(a[0])})",
            "p0": lambda: f"nz_p0({V(a[0])})",
            "fa": lambda: f"nz_fa_r({V(a[0])}, {V(a[1])})",
            "fs": lambda: f"nz_fs_r({V(a[0])}, {V(a[1])})",
            "fm": lambda: f"nz_fm_r({V(a[0])}, {V(a[1])})",
            "fma": lambda: f"nz_fma_r({V(a[0])}, {V(a[1])}, {V(a[2])})",
            "fms": lambda: f"nz_fms_r({V(a[0])}, {V(a[1])}, {V(a[2])})",
        }[n.op]()

    def check_line(self, n):
        acc = "accb" if self.checked[n] == BIG else "acc"
        lanes = "" if n.demand == 15 else \
            ", _mm_setr_epi32(" + ", ".join("-1" if n.demand >> i & 1 else "0" for i in range(4)) + ")"
        return f"    {acc} = nz_acc{'_m' if lanes else ''}({acc}, {self.vec(n)}{lanes});"

    def lines(self):
        out = []
        for n in self.nodes:
            if not n.demand or n.op in ("k", "kv", "entry"):
                continue
            if n.op == "raw" and all(u.scalar for u in self.users.get(n, [])):
                continue
            if n.op == "st":
                out.append(f"    nz_sw(ls, {self.sc(n.args[0])} + 0x{n.imm & 0xFFFFFFFF:X}u, {self.vec(n.args[1])});")
                continue
            t = "uint32_t" if n.scalar else "__m128i"
            out.append(f"    const {t} {n.name} = {self.expr(n)};")
            if n in self.checked:
                out.append(self.check_line(n))
        return out

    def function(self, name, entry_check):
        body = self.lines()
        ins = sorted(set([r for r, n in self.entry.items() if n.demand] + [1] + ([126, 73] if self.pic else []) +
                         [int(x) for x in re.findall(r"\be(\d+)\b", entry_check)]))
        o = [f"NZ_INL int {name}(spu_context* ctx)", "{",
             "    u128* const g = ctx->gpr;",
             "    uint8_t* const ls = ctx->ls;"]
        o += [f"    const __m128i e{r} = nz_ld(&g[{r}]);" for r in ins]
        pic = " || ((nz_w0(e126) - nz_w0(e73)) & 3u)" if self.pic else ""
        o.append(f"    if (!{entry_check}{pic}) return 0;")
        o.append("    __m128i acc = _mm_setzero_si128();")
        if any(b == BIG for b in self.checked.values()):
            o.append("    __m128i accb = _mm_setzero_si128();")
        for n in self.checked:
            if n.op == "entry":
                o.append(self.check_line(n))
        o += body
        test = f"nz_over(acc, 0x{fbits(CB):08X}u)"
        if any(b == BIG for b in self.checked.values()):
            test += f" || nz_over(accb, 0x{fbits(BIG):08X}u)"
        o.append(f"    if ({test}) return 0;")
        o += [f"    nz_st(&g[{r}], {self.vec(self.cur[r])});" for r in self.finals]
        o += ["    return 1;", "}"]
        return o

    def stats(self, name):
        live = [n for n in self.nodes if n.demand and n.op not in ("k", "kv", "entry", "st")]
        print(f"gen_nz: {name}: {len(live)} values made ({sum(n.scalar for n in live)} in general registers), "
              f"{sum(n.op in FLOAT for n in live)} float ops, {len(self.checked)} values tested at run time, "
              f"{sum(n.op == 'st' for n in self.nodes)} stores, {len(self.finals)} registers written; the largest "
              f"proved bound of a float op {max(b for n, b in self.bound.items() if b is not None and n.demand and n.op in FLOAT and n not in self.checked):.3g}")
        if "-v" in sys.argv:
            for n, b in self.checked.items():
                print(f"  tested against {b:g}:", n.name, n.op, [x.name + ":" + x.op for x in n.args], "lanes", n.demand)


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    b4ab0 = parse(block(sys.argv[1], "00004AB0", "SPU_RET(ctx)"))
    b4930 = parse(block(sys.argv[1], "00004930", "SPU_XFER(ctx, 0x4AB0,"))
    o = ["/* Generated by host/spu/edge_gowa/tests/gen_nz.py from the lifted 0x4930 and 0x4AB0 of",
         " * src/spu/jobmod_0be5cb89a80c_e41E8/spu_recomp.c (tests/run_nz.sh regenerates it and checks it is this file):",
         " * do not edit. nz_0be5cb89a80c.h includes it after the helpers it names. */"]
    g = Gen()
    g.analyse([(False, b4ab0)])
    g.bounds()
    o += g.function("nz_4ab0_body", "nz_entry_ok(ls, e1, e16)")
    g.stats("0x4AB0")
    h = Gen()
    h.analyse([(True, b4930), (False, b4ab0)])
    h.bounds()
    o.append("")
    o += h.function("nz_4930_body", f"nz_entry_ok(ls, e1, NZ_K(0x{SPLAT0:08X}u)) || !nz_stack_ok(e1)")
    h.stats("0x4930 + 0x4AB0")
    open(sys.argv[2], "w").write("\n".join(o) + "\n")


if __name__ == "__main__":
    main()
