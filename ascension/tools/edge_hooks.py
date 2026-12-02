"""Hooks native EDGE code into the lifted EDGE job and its vertex plugins, after every relift (host/spu/edge_hook.h
says how they run).

    python3 tools/edge_hooks.py apply [src/spu] [--check]   idempotent: an earlier run's lines come out first
    python3 tools/edge_hooks.py remove [src/spu]

The modules: src/spu/jobmod_7868e9b847d1_e6D98 (image 218, the per-draw EDGE geometry job) and the vertex plugins it
runs, src/spu/pic_XXXXXXXX. Most natives are otavix010's (gow-ascension-pc, port/edge, MIT), kept as they are in
host/spu/edge_otavix/ (a header named without a folder is theirs); ours are in host/spu/edge_gowa/; their table of hooks is their scripts_edge/edge_nativo.py, in their lift's names:
gowajm_0072DF80_spu_func_X__b is jobmod_7868e9b847d1_e6D98_spu_func_X here (the same local-store addresses), and
their plugin gowapl_E at 0x30000 + o is our pic_(E - 0x32C80) at 0x20000 + o (their 1.04 ELF has the plugins 0x32C80
further on; the offsets of the plugins' loop functions are the same here). Their hooks at plugin entries our lift has
no function for (0x30014, 0x30020...: their runtime enters there) are left out.

Every line this adds ends in /* EDGE_NATIVE */. Kinds:
  antes          just before a loop's label, on the way in: if the native did the work, reload the register locals
                 from ctx->gpr and go to `destino`: a label after the loop (one that is there, or "<label>_fim", which
                 `fim` puts right after the loop's back edge), or the loop's own label for a native that does every
                 pass but the last and leaves that one to the lifted code
  multi          the native returns 0 (the lifted code goes on) or k: reload and go to destinos[k-1]; `pos` "antes":
                 before the label, else just after it
  depois_rotulo  just after a label: the native moves the state on and the lifted code goes on from it (reloaded)
  entrada        at a function's entry: the native does the whole function (SPU_RET)
  entrada_segue  at a function's entry: the native does part of it and the lifted code goes on (reloaded)
At a label (a block boundary) every SPU register is current in ctx->gpr (the lifter stores each one at its last write
in a block), except at the head of a loop tools/spu_loop_regs.py took: there the loop's registers (its marker line's
loads) are stored first.

On a PLAIN lift (SPU_LIFT_XREGS unset: no register locals; scripts/relift-spu-wb.sh, the write-back lift of
ASCENSION_SPU_WB) the hooks go in in a plain spelling: no reloads, the comparison points naming ctx, the `_fim` labels
bare. ps3kit/tools/spu_regpass.py runs next and makes each hook line a sync point of its register pass (every dirty
register stored before it, every local reloaded after it): with write-back registers ctx->gpr is NOT current at a
label, so a hook must never be added to a lift after its register pass (this refuses a file spu_regpass.py made).

--check (the check build, EDGE_NATIVE_CHECK=1; without tools/spu_loop_regs.py's loop pass) also adds the comparison
points of GOWA_EDGE=2 for the "antes" hooks: at `destino` for a native that does the whole loop, and for one that
leaves the last pass, at the loop head once the lifted loop reaches the native's registers (EDGE_POST_MATCH) and
after the back edge if it never does (EDGE_POST_MISS). A shipped build has none: the hook and the native.
"""
import os
import re
import sys

JOB = "jobmod_7868e9b847d1_e6D98"
RJ = "jobmod_636f5313aac6_e10CF8"   # RenderJobs (v00.27)
G6 = "jobmod_1bdd67b54c3b_e7F60"   # the joints job (v00.28)
SA = "jobmod_31107645db58_e16A80"   # SCREAM aux, the audio mixer (v00.34)
SM = "jobmod_3a88c1cb87a9_e11A08"   # SCREAM mp3, the decoder (v00.34)
BF = "jobmod_bf8bf67dc387_e6978"   # (v00.35: its 0x4048, boxes against five-plane records)
NZ = "jobmod_0be5cb89a80c_e41E8"   # General6's noise job (v00.52: its noise body 0x4AB0)
MARK = "/* EDGE_NATIVE */"
LOOPMARK = "/* LOOPREGS */"
INC_AFTER = '#include "../../runtime/spu/spu_helpers.h"'


def J(name, cab, nat, fn, mod=JOB, **kw):
    return dict(name=name, mod=mod, cab=cab, nat=nat, fn=fn, **kw)


def P(name, their_ea, cab, nat, off, kind="entrada"):
    """a plugin hook: their plugin at EA `their_ea`, its function at 0x30000 + off"""
    return dict(name=name, mod="pic_%08X" % (their_ea - 0x32C80), cab=cab, nat=nat, fn="%08X" % (0x20000 + off),
                kind=kind)


# In the order of the ids (the lab's "edge" lists them so; GOWA_EDGE_OFF takes their names).
HOOKS = [
    # ---- v00.19: module 218's loops ----
    # 0x73E0: stream A's w over stream B, in place, 128 bytes a pass
    J("73E0/83E8", "fn_000073E0_83e8.h", "fn_000073E0_83e8_nativo", "000073E0",
      rotulo="loc_000083E8", destino="loc_000083E8_fim", fim="loc_000083E8"),
    # 0x73E0: marks by u16 index, offsets by running sum, word 3 by a counter: passes 0..n-2, the last one lifted
    J("73E0/75D8", "fn_000073E0_lacos.h", "fn_000073E0_75d8_nativo", "000073E0", rotulo="loc_000075D8", destino="loc_000075D8"),
    J("73E0/7670", "fn_000073E0_lacos.h", "fn_000073E0_7670_nativo", "000073E0", rotulo="loc_00007670", destino="loc_00007670"),
    J("73E0/7828", "fn_000073E0_lacos.h", "fn_000073E0_7828_nativo", "000073E0", rotulo="loc_00007828", destino="loc_00007828"),
    # 0xD640: the triangle cull (the decision in AVX2 for 8 triangles at a time, the data path as the original)
    J("D640/D92C", "fn_0000D640.h", "fn_0000D640_laco_nativo", "0000D640", rotulo="loc_0000D92C", destino="loc_0000DB70"),
    # 0xF538: vertices by the 4x4 matrix
    J("F538/F620", "fn_0000F538.h", "fn_0000F538_nativo", "0000F538",
      rotulo="loc_0000F620", destino="loc_0000F620_fim", fim="loc_0000F620"),
    # 0xA880: normals (cross product and normalization)
    J("A880/A950", "fn_0000A880.h", "fn_0000A880_nativo", "0000A880",
      rotulo="loc_0000A950", destino="loc_0000A950_fim", fim="loc_0000A950"),
    # 0xD250: projection, viewport and clip codes of the vertices
    J("D250/D4DC", "fn_0000D250.h", "fn_0000D250_nativo", "0000D250",
      rotulo="loc_0000D4DC", destino="loc_0000D4DC_fim", fim="loc_0000D4DC"),
    # ---- v00.21: the rest of module 218 ----
    # 0xE550 (skinning): the EC08 loop but its last pass; 2: the last pair too, past the loop
    J("E550/EC08", "fn_0000E550_ec08.h", "fn_0000E550_ec08_nativo", "0000E550", kind="multi", pos="antes",
      rotulo="loc_0000EC08", destinos=["loc_0000EC08", "loc_0000EDE8"]),
    # 0xE550: normal and tangent by each vertex's 3x3 matrix, the whole F104 loop
    J("E550/F104", "fn_0000E550_f104.h", "fn_0000E550_f104_nativo", "0000E550", kind="multi", pos="antes",
      rotulo="loc_0000F104", destinos=["loc_0000F3FC"]),
    # 0xDCC0 (the triangles' indices): E3C4 the rebuild in SIMD, E210 indices by mask, E134 the delta decode,
    # E30C an unaligned copy, DE6C/DFF0 the packed indices to u16 (widths <= 8 and 9..16)
    J("DCC0/E3C4", "fn_0000DCC0_e3c4.h", "fn_0000DCC0_e3c4_nativo", "0000DCC0",
      rotulo="loc_0000E3C4", destino="loc_0000E3C4_fim", fim="loc_0000E3C4"),
    J("DCC0/E210", "fn_0000DCC0_e210.h", "fn_0000DCC0_e210_nativo", "0000DCC0",
      rotulo="loc_0000E210", destino="loc_0000E210_fim", fim="loc_0000E210"),
    J("DCC0/E134", "fn_0000DCC0_e134.h", "fn_0000DCC0_e134_nativo", "0000DCC0",
      rotulo="loc_0000E134", destino="loc_0000E134_fim", fim="loc_0000E134"),
    J("DCC0/E30C", "fn_0000DCC0_e30c.h", "fn_0000DCC0_e30c_nativo", "0000DCC0",
      rotulo="loc_0000E30C", destino="loc_0000E30C_fim", fim="loc_0000E30C"),
    J("DCC0/DE6C", "fn_0000DCC0_de6c.h", "fn_0000DCC0_de6c_nativo", "0000DCC0", rotulo="loc_0000DE6C", destino="loc_0000E0E4"),
    J("DCC0/DFF0", "fn_0000DCC0_dff0.h", "fn_0000DCC0_dff0_nativo", "0000DCC0", rotulo="loc_0000DFF0", destino="loc_0000E0E4"),
    # 0xCC98: CE60 a memmove 4 bytes up; CDBC the variable-size entries (the passes that go on); CD1C the 16-byte records
    J("CC98/CE60", "fn_0000CC98_ce60.h", "fn_0000CC98_ce60_nativo", "0000CC98",
      rotulo="loc_0000CE60", destino="loc_0000CE60_fim", fim="loc_0000CE60"),
    J("CC98/CDBC", "fn_0000CC98_cdbc.h", "fn_0000CC98_cdbc_nativo", "0000CC98", kind="depois_rotulo", rotulo="loc_0000CDBC"),
    J("CC98/CD1C", "fn_0000CC98_ccd0.h", "fn_0000CC98_ccd0_nativo", "0000CC98", kind="depois_rotulo", rotulo="loc_0000CD1C"),
    # 0x8930: the compaction of the 8-byte records (every entry; 2: on to 8D50) and its first pass
    J("8930/8B90", "fn_00008930.h", "fn_00008930_nativo", "00008930", kind="multi", pos="antes",
      rotulo="loc_00008B90", destinos=["loc_00008B90", "loc_00008D50"]),
    J("8930/8988", "fn_00008930_8988.h", "fn_00008930_8988_nativo", "00008930", rotulo="loc_00008988", destino="loc_00008988"),
    # 0x9090: the two loops filling the buffer with 0xFF000000 | address; the draw into the command buffer and the
    # decision after it (9570, 9888 or 9958)
    J("9090/9620", "fn_00009090_lacos.h", "fn_00009090_9620_nativo", "00009090",
      rotulo="loc_00009620", destino="loc_00009620_fim", fim="loc_00009620"),
    J("9090/96E0", "fn_00009090_lacos.h", "fn_00009090_96e0_nativo", "00009090",
      rotulo="loc_000096E0", destino="loc_000096E0_fim", fim="loc_000096E0"),
    J("9090/9458", "fn_00009090_9458.h", "fn_00009090_9458_nativo", "00009090", kind="multi",
      rotulo="loc_00009458", destinos=["loc_00009570", "loc_00009888", "loc_00009958"]),
    # whole functions: B1A8/B2D0/B3D0 command-buffer records (24, 12, 60 bytes), BFB8 the batch state, BBC8 the
    # in-place normalize of a stream
    J("B1A8", "fn_0000B1A8.h", "fn_0000B1A8_nativo", "0000B1A8", kind="entrada"),
    J("B2D0", "fn_0000B2D0.h", "fn_0000B2D0_nativo", "0000B2D0", kind="entrada"),
    J("B3D0", "fn_0000B3D0.h", "fn_0000B3D0_nativo", "0000B3D0", kind="entrada"),
    J("BFB8", "fn_0000BFB8.h", "fn_0000BFB8_nativo", "0000BFB8", kind="entrada"),
    J("BBC8", "fn_0000BBC8.h", "fn_0000BBC8_nativo", "0000BBC8", kind="entrada"),
    # ---- v00.21: the vertex plugins (their EA, the function's offset) ----
    P("pl74C580", 0x74C580, "pl_0074C580.h", "pl_0074C580_nativo", 0x000),          # 54-byte vertex packer
    P("pl752710", 0x752710, "pl_00752710.h", "pl_00752710_inteiro", 0x000),         # position + vectors unpack
    P("pl752710/2E8", 0x752710, "pl_00752710.h", "pl_00752710_nativo", 0x2E8),      # ...its loop
    P("pl755540/310", 0x755540, "pl_00755540.h", "pl_00755540_nativo", 0x310),      # u16 positions -> float4
    P("pl74EF90/4A0", 0x74EF90, "pl_0074EF90.h", "pl_0074EF90_nativo", 0x4A0),      # u16 position + 2 vectors
    P("pl75C570", 0x75C570, "pl_0075C570.h", "pl_0075C570_inteiro", 0x000),         # float4 -> packed float3
    P("pl75C570/0D0", 0x75C570, "pl_0075C570.h", "pl_0075C570_nativo", 0x0D0, kind="entrada_segue"),
    P("pl7538C0", 0x7538C0, "pl_atributos.h", "pl_007538C0_nativo", 0x000),        # vertex attribute registers
    P("pl756C40", 0x756C40, "pl_atributos.h", "pl_00756C40_nativo", 0x000),
    P("pl75CA80", 0x75CA80, "pl_atributos.h", "pl_0075CA80_nativo", 0x000),
    P("pl757930", 0x757930, "pl_00757930.h", "pl_00757930_inteiro", 0x000),        # 15-byte vertex, 1 vector
    P("pl757930/230", 0x757930, "pl_00757930.h", "pl_00757930_nativo", 0x230),
    P("pl751450/3D8", 0x751450, "pl_00751450.h", "pl_00751450_nativo", 0x3D8),      # bitfield position + 1 vector
    P("pl755A20", 0x755A20, "pl_00755A20.h", "pl_00755A20_inteiro", 0x000),         # position + vector + RGBA
    P("pl755A20/2B8", 0x755A20, "pl_00755A20.h", "pl_00755A20_nativo", 0x2B8),
    P("pl74D7E0", 0x74D7E0, "pl_0074D7E0.h", "pl_0074D7E0_nativo", 0x000),          # 46-byte vertex packer
    P("pl74CEC0", 0x74CEC0, "pl_0074CEC0.h", "pl_0074CEC0_nativo", 0x000),          # 50-byte vertex packer
    P("pl754B80/310", 0x754B80, "pl_00755540.h", "pl_00754B80_nativo", 0x310),      # 9-byte u16 positions
    P("pl75AF20", 0x75AF20, "pl_0075AF20.h", "pl_0075AF20_inteiro", 0x000),         # float3 copiers
    P("pl75AF20/160", 0x75AF20, "pl_0075AF20.h", "pl_0075AF20_nativo", 0x160),
    P("pl75B470", 0x75B470, "pl_0075AF20.h", "pl_0075B470_inteiro", 0x000),
    P("pl75B470/154", 0x75B470, "pl_0075AF20.h", "pl_0075B470_nativo", 0x154),
    P("pl75B710", 0x75B710, "pl_0075AF20.h", "pl_0075B710_inteiro", 0x000),
    P("pl75B710/154", 0x75B710, "pl_0075B710.h", "pl_0075B710_nativo", 0x154),
    P("pl75AA40", 0x75AA40, "pl_0075AA40.h", "pl_0075AA40_nativo", 0x000),          # 16-byte vertex, 11:11:10
    P("pl758B20", 0x758B20, "pl_00758B20.h", "pl_00758B20_nativo", 0x000),          # 28-byte vertex
    P("pl758E70", 0x758E70, "pl_00758E70.h", "pl_00758E70_nativo", 0x000),          # 24-byte vertex
    P("pl74BA80", 0x74BA80, "pl_0074BA80.h", "pl_0074BA80_nativo", 0x000),          # 58-byte vertex packer
    P("pl755F80", 0x755F80, "pl_00755F80.h", "pl_00755F80_nativo", 0x000),          # 36-byte vertex
    P("pl751B20/358", 0x751B20, "pl_00751B20.h", "pl_00751B20_nativo", 0x358),      # position + 2 vectors + colour
    # ---- v00.23: ours (host/spu/edge_gowa/), 0x73E0's vertex lighting: the per-light loop and its second pass,
    # every pass native, eight vertices an AVX2 instruction (tests/test_73e0_lights.c: bit for bit the lifted loops)
    J("73E0/7BB4", "edge_gowa/fn_000073E0_lights.h", "gowa_73E0_7bb4", "000073E0", rotulo="loc_00007BB4", destino="loc_00007DC0"),
    J("73E0/7ED8", "edge_gowa/fn_000073E0_lights.h", "gowa_73E0_7ed8", "000073E0", rotulo="loc_00007ED8", destino="loc_00008058"),
    # ---- v00.29: ours, 0x73E0's outer lighting loop around those two, every pass but the last (the lifted code does
    # that one, through the two hooks above); eight vertices a pass, both light loops inlined
    # (edge_gowa/fn_000073E0_outer.h; tests/test_73e0_outer.c: bit for bit the lifted loop)
    J("73E0/79B0", "edge_gowa/fn_000073E0_outer.h", "gowa_73E0_79b0", "000073E0", rotulo="loc_000079B0", destino="loc_000079B0"),
    # ---- v00.30: EDGE lighting on the GPU (GOWA_EDGE_GPU / lab egpu; 0 = off: returns 0, the stage runs) ----
    J("73E0/GPU", "edge_gowa/gpu_light.h", "edge_gpu_light_73e0", "000073E0", kind="entrada"),
    # ---- v00.27: RenderJobs (636f5313aac6) 0x6A48's two loops, every pass but the last (edge_gowa/rj_00006A48.h) ----
    J("RJ/6D90", "edge_gowa/rj_00006A48.h", "rj_6a48_6d90", "00006A48", mod=RJ, rotulo="loc_00006D90", destino="loc_00006D90"),
    J("RJ/6CF0", "edge_gowa/rj_00006A48.h", "rj_6a48_6cf0", "00006A48", mod=RJ, rotulo="loc_00006CF0", destino="loc_00006CF0"),
    # ---- v00.28: the joints job's fill loop, every pass but the last (edge_gowa/g6_1bdd67b54c3b.h) ----
    # (v00.35: the fill as a block, edge_gowa/g6_r2_1bdd67b54c3b.h; g6_9f48_9fb8 stays in g6_1bdd67b54c3b.h)
    J("G6/9FB8", "edge_gowa/g6_r2_1bdd67b54c3b.h", "g6_9f48_9fb8_fill", "00009F48", mod=G6, rotulo="loc_00009FB8", destino="loc_00009FB8"),
    # ---- v00.33: the joints job, ours (edge_gowa/g6_1bdd67b54c3b.h): 0x53E0 (the slerp) and 0xA588 (a joint's rotation:
    # the slerp, normalized, to a 3x3 matrix, 0xA7A0's inverse; its call of 0x53E0 inlined) whole; 0x5C40 (the distance
    # constraints) and 0x4138 (particles against planes) every pass but the last; 0x4ED0 (points against a capsule,
    # contacts included) at every arrival at its label, every pass but the last (tests/run_g6.sh: bit for bit the lift)
    J("G6/53E0", "edge_gowa/g6_1bdd67b54c3b.h", "g6_53e0", "000053E0", mod=G6, kind="entrada"),
    J("G6/A588", "edge_gowa/g6_1bdd67b54c3b.h", "g6_a588", "0000A588", mod=G6, kind="entrada"),
    J("G6/5C40", "edge_gowa/g6_1bdd67b54c3b.h", "g6_59c0_5c40", "000059C0", mod=G6, rotulo="loc_00005C40", destino="loc_00005C40"),
    J("G6/4138", "edge_gowa/g6_1bdd67b54c3b.h", "g6_40b8_4138", "000040B8", mod=G6, rotulo="loc_00004138", destino="loc_00004138"),
    J("G6/4ED0", "edge_gowa/g6_1bdd67b54c3b.h", "g6_4450_4ed0", "00004450", mod=G6, kind="depois_rotulo", rotulo="loc_00004ED0"),
    # ---- v00.32: EDGE point lights 0x6AC8, the whole loop nest (edge_gowa/fn_00006AC8_points.h) ----
    J("6AC8/6BE0", "edge_gowa/fn_00006AC8_points.h", "gowa_6AC8_6be0", "00006AC8", rotulo="loc_00006BE0", destino="loc_00006F98"),
    # ---- v00.34: the SCREAM audio jobs (ours). Their loops that close with an indirect branch to their own head (one
    # lifted function a pass, each pass out through spu_indirect_branch): every pass but the last in one C loop, the
    # lifted statements as they are, generated from the lift by edge_gowa/tests/gen_ibloop.py (edge_gowa/ibl_*.h;
    # tests/run_ibloops.sh regenerates and checks them); "entrada_segue": the lifted function does the last pass ----
    J("SA/19E80", "edge_gowa/ibl_31107645db58.h", "ibl_sa_00019E80", "00019E80", mod=SA, kind="entrada_segue"),
    J("SA/1A300", "edge_gowa/ibl_31107645db58.h", "ibl_sa_0001A300", "0001A300", mod=SA, kind="entrada_segue"),
    J("SA/1F000", "edge_gowa/ibl_31107645db58.h", "ibl_sa_0001F000", "0001F000", mod=SA, kind="entrada_segue"),
    J("SA/1F140", "edge_gowa/ibl_31107645db58.h", "ibl_sa_0001F140", "0001F140", mod=SA, kind="entrada_segue"),
    J("SA/1A100", "edge_gowa/ibl_31107645db58.h", "ibl_sa_0001A100", "0001A100", mod=SA, kind="entrada_segue"),
    J("SA/1A740", "edge_gowa/ibl_31107645db58.h", "ibl_sa_0001A740", "0001A740", mod=SA, kind="entrada_segue"),
    J("SA/19340", "edge_gowa/ibl_31107645db58.h", "ibl_sa_00019340", "00019340", mod=SA, kind="entrada_segue"),
    J("SA/1EE40", "edge_gowa/ibl_31107645db58.h", "ibl_sa_0001EE40", "0001EE40", mod=SA, kind="entrada_segue"),
    J("SA/19500", "edge_gowa/ibl_31107645db58.h", "ibl_sa_00019500", "00019500", mod=SA, kind="entrada_segue"),
    J("SA/196C0", "edge_gowa/ibl_31107645db58.h", "ibl_sa_000196C0", "000196C0", mod=SA, kind="entrada_segue"),
    J("SM/14500", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_00014500", "00014500", mod=SM, kind="entrada_segue"),
    J("SM/14080", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_00014080", "00014080", mod=SM, kind="entrada_segue"),
    J("SM/14E40", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_00014E40", "00014E40", mod=SM, kind="entrada_segue"),
    J("SM/13F00", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_00013F00", "00013F00", mod=SM, kind="entrada_segue"),
    J("SM/1A1C0", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_0001A1C0", "0001A1C0", mod=SM, kind="entrada_segue"),
    J("SM/1A080", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_0001A080", "0001A080", mod=SM, kind="entrada_segue"),
    J("SM/14B80", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_00014B80", "00014B80", mod=SM, kind="entrada_segue"),
    J("SM/14280", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_00014280", "00014280", mod=SM, kind="entrada_segue"),
    J("SM/19EC0", "edge_gowa/ibl_3a88c1cb87a9.h", "ibl_sm_00019EC0", "00019EC0", mod=SM, kind="entrada_segue"),
    # ---- v00.34: SCREAM aux 0x5268's loop (a power of four quadwords of samples through log2/exp2 polynomials), every
    # pass but the last, at every arrival at its test (edge_gowa/sa_00005268.h; tests/run_sa_5268.sh) ----
    J("SA/5268", "edge_gowa/sa_00005268.h", "sa_5268_5584", "00005268", mod=SA, kind="depois_rotulo", rotulo="loc_00005584"),
    # ---- v00.35: the joints job's skinning blend 0x7520 (in 0x73E0), every pass but the last, its calls of 0xA588
    # inlined and done four joints at a time (edge_gowa/g6_r2_1bdd67b54c3b.h; tests/run_g6r2.sh) ----
    J("G6/7520", "edge_gowa/g6_r2_1bdd67b54c3b.h", "g6_73e0_7520", "000073E0", mod=G6, rotulo="loc_00007520", destino="loc_00007520"),
    # ---- v00.35: module bf8bf67dc387's 0x4048 loop (a box against a run of five-plane records until one holds it),
    # every pass but the last, at every arrival at the pass, five planes at a time (edge_gowa/bf_00004048.h;
    # tests/run_bf_4048.sh) ----
    J("BF/40A8", "edge_gowa/bf_00004048.h", "bf_4048_40a8", "00004048", mod=BF, kind="depois_rotulo", rotulo="loc_000040A8"),
    # ---- v00.36: EDGE's binormal stage on the GPU (GOWA_EDGE_GPU_BIN / lab "egpu bin"; host/spu/edge_gpu_light.c): at
    # every arrival at 0xA880's loc_0000A928 (its loop's entry, after the accessors gave the arrays), a job the GPU pass
    # will light skips the loop: on to loc_0000AD48, which returns the eighth array in r3 as the loop's end does; 0 =
    # the loop runs (and hook 6, otavix's native, at its head). After the label, so the arrival from loc_0000AD80 (the
    # eighth array made by 0x5DE8, the common case) runs it too ----
    J("A880/GPU", "edge_gowa/gpu_bin.h", "edge_gpu_bin_a928", "0000A880", kind="multi", rotulo="loc_0000A928",
      destinos=["loc_0000AD48"]),
    # ---- v00.37: plugin 0x74EF90's loop, ours (edge_gowa/pl74e_rapido.h: otavix's steps with the selection precomputed
    # and kept per SPU context, positions two at a time; tests/run_pl74e.sh: bit for bit theirs, 1.35x). An entry hook
    # placed after theirs in this list, so before theirs in the code: GOWA_EDGE_OFF=pl74EF90/R brings theirs back ----
    P("pl74EF90/R", 0x74EF90, "edge_gowa/pl74e_rapido.h", "pl74e_r_nativo", 0x4A0),
    # ---- v00.52: General6's noise job (0be5cb89a80c), ours (edge_gowa/nz_0be5cb89a80c.h; tests/run_nz.sh): 0x4AB0, the
    # body of the noise routine 0x4930 (Perlin's improved noise, four points a call), whole: the lifted block value for
    # value (nz_0be5cb89a80c_gen.h, generated from the lift by tests/gen_nz.py), the integer index chain in general
    # registers, the float tests only where the bounds are not proved ----
    J("NZ/4AB0", "edge_gowa/nz_0be5cb89a80c.h", "nz_4ab0", "00004AB0", mod=NZ, kind="entrada"),
    # and 0x4930 (the floors, the saves) with 0x4AB0 in one, the call back to its caller without the drain step of the
    # transfer between them (it declines where that step would do more: an interrupt pending, a direct transfer); after
    # g6_noise.c's zero-argument shortcut at the same entry
    J("NZ/4930", "edge_gowa/nz_0be5cb89a80c.h", "nz_4930", "00004930", mod=NZ, kind="entrada"),
]


def func_span(lines, name):
    head = f"void {name}(spu_context* ctx) {{"
    for i, l in enumerate(lines):
        if l == head:
            for j in range(i + 1, len(lines)):
                if lines[j] == "}":
                    return i, j
    sys.exit(f"edge_hooks: no function {name}")


def find(lines, lo, hi, pred, what):
    for i in range(lo, hi):
        if pred(lines[i]):
            return i
    sys.exit(f"edge_hooks: {what} not found")


def decl_line(lines, lo, fname):
    for k in range(lo + 1, lo + 4):
        if lines[k].lstrip().startswith("spu_xr "):
            return k
    sys.exit(f"edge_hooks: {fname}: no register locals (not an xregs lift?)")


def loop_regs_at(lines, li):
    """the registers of a loop tools/spu_loop_regs.py took, if the label at li heads one: its marker line's loads"""
    k = li - 1
    while k > 0 and MARK in lines[k]:
        k -= 1
    if LOOPMARK in lines[k]:
        return sorted(int(n) for n in re.findall(r"_r(\d+) = spu_xld\(ctx, \d+\);", lines[k]))
    return []


REGPASS_MARK = "/* SPU_REGPASS"   # ps3kit/tools/spu_regpass.py ran after the hooks: never hook such a file
PIC_LINE = "    const uint32_t _pic = ctx->pic_delta; (void)_pic;"
NATIVE_ENTRY_RE = re.compile(r"^    (?:if \(\w+\(ctx\)\) SPU_RET\(ctx\);|\w+\(ctx\);)$")   # spu_native_hooks.py's line
FIM_RE = re.compile(r"^loc_[0-9A-Fa-f]+_fim:$")


def is_plain(lines):
    """a PLAIN lift (SPU_LIFT_XREGS unset): no register locals anywhere. The hooks then go in in their plain spelling
    (nothing cached, so no reloads; the _fim labels bare, so the pass sees them as labels), and spu_regpass.py, run
    next, makes every hook line a sync point: dirty registers stored before it, locals reloaded after it."""
    return not any(l.startswith("    spu_xr ") for l in lines)


def apply_module(lines, mod, hooks, check):
    plain = is_plain(lines)
    cabs = []
    for _, h in hooks:
        if h["cab"] not in cabs:
            cabs.append(h["cab"])
    k = find(lines, 0, len(lines), lambda l: l.strip() == INC_AFTER, f"{mod}: the spu_helpers.h include")
    add = [f'#include "edge_hook.h" {MARK}']
    add += [f'#include "{c if "/" in c else "edge_otavix/" + c}" {MARK}' for c in cabs]
    add.append("__attribute__((constructor)) static void edge_hook_names_register(void) { " +
               " ".join(f'edge_hook_name({hid}, "{h["name"]}");' for hid, h in hooks) + f" }} {MARK}")
    lines[k + 1:k + 1] = add
    for hid, h in hooks:
        fname = f"{mod}_spu_func_{h['fn']}"
        lo, hi = func_span(lines, fname)
        if plain:
            # the first statement: after the PIC base and spu_native_hooks.py's entry line (as after the locals)
            dl = lo
            while dl + 1 < hi and (lines[dl + 1] == PIC_LINE or NATIVE_ENTRY_RE.match(lines[dl + 1])):
                dl += 1
            reload = ""
        else:
            dl = decl_line(lines, lo, fname)
            regs = [int(r) for r in re.findall(r"_r(\d+) = spu_xz\(\)", lines[dl])]
            reload = " ".join(f"_r{r} = spu_xld(ctx, {r});" for r in regs)
        kind = h.get("kind", "antes")
        call = f"edge_hook({hid}, {h['nat']}, ctx)"
        if kind in ("entrada", "entrada_segue"):
            if plain and kind == "entrada_segue":
                lines.insert(dl + 1, f"    (void){call}; {MARK}")
            else:
                then = "SPU_RET(ctx);" if kind == "entrada" else reload
                lines.insert(dl + 1, f"    if ({call}) {{ {then} }} {MARK}")
            print(f"{h['name']}: {fname}, at the entry ({kind})")
            continue
        rot = h["rotulo"]
        li = find(lines, lo, hi, lambda l: l == f"{rot}:", f"{fname}: {rot}")
        before = kind == "antes" or (kind == "multi" and h.get("pos") == "antes")
        pre = ""
        if not before:   # inside the loop this label may head: its registers out first
            w = loop_regs_at(lines, li)
            pre = " ".join(f"spu_xst(ctx, {n}, _r{n});" for n in w) + " " if w else ""
        if kind == "antes":
            text = (f"    if ({call}) {{ goto {h['destino']}; }} {MARK}" if plain else
                    f"    if ({call}) {{ {reload} goto {h['destino']}; }} {MARK}")
        elif kind == "multi":
            outs = " ".join(f"if (_k == {n + 1}) goto {d};" for n, d in enumerate(h["destinos"]))
            text = (f"    {{ const int _k = {call}; if (_k) {{ {outs} }} }} {MARK}" if plain else
                    f"    {{ {pre}const int _k = {call}; if (_k) {{ {reload} {outs} }} }} {MARK}")
        elif kind == "depois_rotulo":
            text = (f"    (void){call}; {MARK}" if plain else
                    f"    {{ {pre}if ({call}) {{ {reload} }} }} {MARK}")
        else:
            sys.exit(f"edge_hooks: {h['name']}: unknown kind {kind}")
        if before:
            prev = lines[li - 1].strip()
            if prev.startswith("goto ") or re.fullmatch(r"\{[^{}]*\bgoto loc_\w+; \}", prev):
                print(f"edge_hooks: warning: {h['name']}: nothing falls into {rot}; the hook would never run")
            lines.insert(li, text)
            li += 1
        else:
            lines.insert(li + 1, text)
        if kind == "antes":
            lo, hi = func_span(lines, fname)
            back = find(lines, li + 1, hi, lambda l: f"goto {rot};" in l, f"{fname}: the back edge to {rot}")
            if h.get("fim"):
                # plain: a bare label line (remove() knows it by FIM_RE), so the register pass sees a label there
                lines.insert(back + 1, f"{h['fim']}_fim:" if plain else f"{h['fim']}_fim: ; {MARK}")
                lo, hi = func_span(lines, fname)
            # the comparison points read ctx: plain, they name it, so the register pass stores before them
            cx = "(void)ctx; " if plain else ""
            if check and h["destino"] == rot:
                lines.insert(back + 1, f"    {cx}EDGE_POST_MISS({hid}); {MARK}")
                lines.insert(li + 1, f"    {cx}EDGE_POST_MATCH({hid}); {MARK}")
            elif check:
                d = h["destino"]
                di = find(lines, lo, hi, lambda l: l == f"{d}:" or l == f"{d}: ; {MARK}", f"{fname}: {d}")
                lines.insert(di + 1, f"    {cx}EDGE_POST_AT({hid}, 1); {MARK}")
        where = "before" if before else "after"
        print(f"{h['name']}: {fname}, {where} {rot} ({kind}){' with the loop registers stored first' if pre else ''}")
    return lines


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if not args or args[0] not in ("apply", "remove"):
        sys.exit(__doc__)
    root = args[1] if len(args) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "spu")
    mods = []
    for hid, h in enumerate(HOOKS):
        if h["mod"] not in mods:
            mods.append(h["mod"])
    for mod in mods:
        path = os.path.join(root, mod, "spu_recomp.c")
        text = open(path, encoding="utf-8", newline="").read()
        if text.startswith(REGPASS_MARK):
            sys.exit(f"edge_hooks: {path}: spu_regpass.py already ran on this lift (its registers are not in ctx at "
                     f"the hooks' labels); hooks go in before it: scripts/relift-spu-wb.sh")
        nl = "\r\n" if "\r\n" in text else "\n"
        lines = [l for l in text.split(nl) if MARK not in l and not FIM_RE.match(l)]
        removed = text.count(MARK)
        if args[0] == "apply":
            lines = apply_module(lines, mod, [(i, h) for i, h in enumerate(HOOKS) if h["mod"] == mod],
                                 "--check" in sys.argv)
        out = nl.join(lines)
        if out != text:
            tmp = path + ".tmp-edge"
            open(tmp, "w", encoding="utf-8", newline="").write(out)
            os.replace(tmp, path)
        print(f"{mod}: {removed} lines out, {out.count(MARK)} in")


if __name__ == "__main__":
    main()
