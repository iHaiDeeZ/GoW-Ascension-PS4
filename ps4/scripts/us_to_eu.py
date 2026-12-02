#!/usr/bin/env python3
"""The European EBOOT.ELF (BCES01741 1.00) from the US disc's (BCUS98232 1.00).

  us_to_eu.py <gowa tree> <US EBOOT.elf> <out EBOOT.ELF>

Both discs carry the same program; the US build's code sits 16 bytes later. The
conversion data and its md5 checks are the EU port's own
(ascension/launcher/app/us_eboot.py in bc160201983/GoW-Ascension-Recomp, MIT):
every address the port's patches, lift hooks and SPU tables use is the EU one.
"""
import hashlib
import importlib.util
import os
import sys


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    tree, src, dst = sys.argv[1:4]
    mod_path = os.path.join(tree, 'ascension', 'launcher', 'app', 'us_eboot.py')
    spec = importlib.util.spec_from_file_location('us_eboot', mod_path)
    us_eboot = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(us_eboot)
    data = open(src, 'rb').read()
    md5 = hashlib.md5(data).hexdigest()
    if md5 == us_eboot.EU_MD5:
        out = data
        print('already the European EBOOT.ELF')
    else:
        out = us_eboot.to_eu(data)
        print('converted the US EBOOT.ELF (md5 %s) to the European one' % md5)
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    with open(dst, 'wb') as f:
        f.write(out)
    print('%s md5 %s' % (dst, hashlib.md5(out).hexdigest()))
    return 0


if __name__ == '__main__':
    sys.exit(main())
