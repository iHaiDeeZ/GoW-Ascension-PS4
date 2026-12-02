"""The instrumented title's profiles (GOWA_PGO=gen builds) from the console to the PC, by FTP.

    py -3 ps4/scripts/pgo-fetch.py --host <your PS4's IP> [--port 2121] [--dump] [--delete] [--out DIR]

Every .profraw in /data/GOWA/pgo (one a boot: gowa-<boot time>.profraw, the last whole snapshot of that boot's
counters) into ps4/logs/pgo/<today>/ (or --out). --dump: first the lab's "pgo dump" (the game running), so the
running boot's file is up to date. --delete: the console's copies removed once fetched (the next training starts
clean). .tmp files (a write cut short) are skipped. Then, in WSL: bash ps4/scripts/pgo-merge-ps4.sh <that folder>.
"""
import argparse
import ftplib
import os
import socket
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)   # ps4/
REMOTE = "/data/GOWA/pgo"


def lab(host, cmd, timeout=120):
    with socket.create_connection((host, 9334), timeout=6) as s:
        s.sendall(cmd.encode() + b"\n")
        s.settimeout(timeout)
        data = b""
        while not data.endswith(b"\n.\n"):
            chunk = s.recv(65536)
            if not chunk:
                break
            data += chunk
    return data.decode(errors="replace").rstrip("\n.").strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=2121)
    ap.add_argument("--dump", action="store_true", help="the lab's 'pgo dump' first")
    ap.add_argument("--delete", action="store_true", help="remove the console's copies once fetched")
    ap.add_argument("--out", default=os.path.join(ROOT, "logs", "pgo", time.strftime("%Y%m%d")))
    a = ap.parse_args()
    if a.dump:
        try:
            print(lab(a.host, "pgo dump"))
        except OSError as e:
            print(f"lab: {e} (the game is not running? the files there are from its last automatic write)")
    f = ftplib.FTP()
    f.connect(a.host, a.port, timeout=60)
    f.login()
    f.voidcmd("TYPE I")
    try:
        names = [n.rsplit("/", 1)[-1] for n in f.nlst(REMOTE)]
    except ftplib.error_perm as e:
        sys.exit(f"no {REMOTE} on the console ({e}): was the instrumented build run?")
    names = sorted(n for n in names if n.endswith(".profraw"))
    if not names:
        sys.exit(f"no .profraw in {REMOTE}")
    os.makedirs(a.out, exist_ok=True)
    total = 0
    for n in names:
        dst = os.path.join(a.out, n)
        with open(dst + ".part", "wb") as fh:
            f.retrbinary(f"RETR {REMOTE}/{n}", fh.write, blocksize=1 << 20)
        os.replace(dst + ".part", dst)
        size = os.path.getsize(dst)
        total += size
        print(f"{n}: {size / 1048576:.1f} MB")
        if a.delete:
            f.delete(f"{REMOTE}/{n}")
    f.quit()
    print(f"{len(names)} profile(s), {total / 1048576:.1f} MB in {a.out}")
    wsl = a.out.replace("\\", "/")
    if len(wsl) > 1 and wsl[1] == ":":
        wsl = "/mnt/" + wsl[0].lower() + wsl[2:]
    print(f'next (WSL): bash ps4/scripts/pgo-merge-ps4.sh "{wsl}"')


if __name__ == "__main__":
    main()
