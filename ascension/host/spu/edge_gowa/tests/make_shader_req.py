#!/usr/bin/env python3
"""The console's D3DCompile request for the GPU lighting's compute shader (ps4-kit gpu/ps4_d3dcompile.c build_request:
the same body, so the same key): <dir>/src/<key>.req, which ps4-kit's d3dcompile-helper.py compiles on Windows
(`py -3 d3dcompile-helper.py compile <dir> <req>`) into <dir>/dxbc/<key>.dxbc, and the next package's pack carries.

    python3 make_shader_req.py <edge_gpu_light.hlsl> <dir>
    python3 make_shader_req.py <edge_gpu_light_bin.hlsl> <dir> edge_gpu_light_bin   (v00.36: the D3DCompile name)
"""
import os
import struct
import sys

PROTOCOL = 1
REQ = 0x51433344                       # "D3CQ"
OPTIMIZATION_LEVEL3 = 0x8000           # vkd3d_d3dcompiler.h, as rsx_edge_light.h passes it
NAME, ENTRY, PROFILE = b"edge_gpu_light", b"main", b"cs_5_0"


def fnv1a(data):
    h = 0xcbf29ce484222325
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def main():
    src, out = sys.argv[1], sys.argv[2]
    name = sys.argv[3].encode() if len(sys.argv) > 3 else NAME
    source = open(src, "rb").read().replace(b"\r\n", b"\n")
    body = struct.pack("<9I", PROTOCOL, OPTIMIZATION_LEVEL3, 0, 0, len(PROFILE), len(ENTRY), 0, len(source), len(name))
    body += PROFILE + ENTRY + source + name
    key, check = fnv1a(body), fnv1a(body[::-1])
    os.makedirs(os.path.join(out, "src"), exist_ok=True)
    path = os.path.join(out, "src", f"{key:016x}.req")
    open(path, "wb").write(struct.pack("<IIQQ", REQ, len(body), key, check) + body)
    print(f"{path}: key {key:016x}, check {check:016x}, {len(source)} bytes of HLSL")


if __name__ == "__main__":
    main()
