#!/usr/bin/env python3
"""Uploads your extracted God of War: Ascension disc (game/PS3_GAME, with the European EBOOT.ELF beside
EBOOT.BIN) to /data/GOWA/game on your PS4.

The Gears of War 2 port's uploader: one connection for every file; folders are created as needed; a file
already on the console with the same size is skipped, so an interrupted upload resumes where it stopped.
Run it from Windows (uploads sent from inside WSL were undone on the console, see ps4-kit's
scripts/upload.sh):

    py ps4/scripts/upload-game.py [source] --host <your PS4's IP> [--port 2121] [--dest /data/GOWA/game]

source defaults to ps4/game/ (your disc's PS3_GAME folder, with the European EBOOT.ELF
ps4/scripts/setup.sh makes copied in as PS3_GAME/USRDIR/EBOOT.ELF). The data is your game: never upload it anywhere else.
"""
import argparse
import ftplib
import os
import posixpath
import sys
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def remote_sizes(ftp, path):
    """name -> size of the files in a remote folder ({} if it does not exist). LIST shows full sizes
    of files past 4 GiB on GoldHEN's server (only SIZE wraps)."""
    lines = []
    try:
        ftp.retrlines("LIST " + path, lines.append)
    except ftplib.error_perm:
        return {}
    sizes = {}
    for line in lines:
        parts = line.split(None, 8)
        if len(parts) == 9 and not line.startswith("d"):
            try:
                sizes[parts[8]] = int(parts[4])
            except ValueError:
                pass
    return sizes


def connect(host, port):
    ftp = ftplib.FTP()
    ftp.connect(host, port, timeout=60)
    ftp.login()
    ftp.voidcmd("TYPE I")
    return ftp


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source", nargs="?", default=os.path.join(HERE, "game"))
    ap.add_argument("--host", default=os.environ.get("PS4_HOST"), help="the PS4's IP address (default: PS4_HOST)")
    ap.add_argument("--port", type=int, default=int(os.environ.get("PS4_FTP_PORT", "2121")))
    ap.add_argument("--dest", default="/data/GOWA/game")
    a = ap.parse_args()
    if not a.host:
        ap.error("give your PS4's address: --host <IP> (or set PS4_HOST)")
    elf = os.path.join(a.source, "PS3_GAME", "USRDIR", "EBOOT.ELF")
    if not os.path.isfile(elf):
        sys.exit(f"no PS3_GAME/USRDIR/EBOOT.ELF in {a.source} (the European EBOOT.ELF: ps4/scripts/setup.sh)")

    plan = []  # (local path, remote folder, name, size)
    for d, dirs, files in os.walk(a.source):
        dirs.sort()
        rel = os.path.relpath(d, a.source).replace(os.sep, "/")
        rdir = a.dest if rel == "." else posixpath.join(a.dest, rel)
        for f in sorted(files):
            p = os.path.join(d, f)
            plan.append((p, rdir, f, os.path.getsize(p)))
    total = sum(s for *_, s in plan)
    print(f"{len(plan)} files, {total / 2**30:.2f} GB -> ftp://{a.host}:{a.port}{a.dest}", flush=True)

    ftp = connect(a.host, a.port)
    known_dirs, listing = set(), {}
    sent = skipped = done_bytes = 0
    t0 = last = time.time()
    for k, (p, rdir, name, size) in enumerate(plan):
        if rdir not in known_dirs:
            parts = rdir.strip("/").split("/")
            for i in range(1, len(parts) + 1):
                sub = "/" + "/".join(parts[:i])
                if sub in known_dirs:
                    continue
                try:
                    ftp.mkd(sub)
                except ftplib.error_perm:
                    pass  # already there
                known_dirs.add(sub)
            listing[rdir] = remote_sizes(ftp, rdir)
        if listing.get(rdir, {}).get(name) == size:
            skipped += 1
        else:
            # MemoryError and WinError 10055 (no socket buffer space): the PC ran short of memory (another
            # program's), not the console; wait longer for it to pass. 256 KiB blocks ask for less at once.
            for attempt in range(8):
                try:
                    with open(p, "rb") as fh:
                        ftp.storbinary("STOR " + posixpath.join(rdir, name), fh, blocksize=1 << 18)
                    break
                except (MemoryError, *ftplib.all_errors) as e:
                    print(f"  retry {name}: {type(e).__name__} {e}", flush=True)
                    try:
                        ftp.close()
                    except Exception:
                        pass
                    time.sleep(3 if attempt < 2 else 30)
                    for _ in range(10):   # the reconnect can hit the same shortage
                        try:
                            ftp = connect(a.host, a.port)
                            break
                        except (MemoryError, *ftplib.all_errors) as e2:
                            print(f"  reconnect: {type(e2).__name__} {e2}", flush=True)
                            time.sleep(30)
            else:
                sys.exit(f"could not upload {p}")
            sent += 1
        done_bytes += size
        now = time.time()
        if now - last > 30 or k == len(plan) - 1:
            last = now
            rate = done_bytes / max(now - t0, 1e-6) / 2**20
            print(f"  {k + 1}/{len(plan)} files ({sent} sent, {skipped} already there), "
                  f"{done_bytes / 2**30:.2f}/{total / 2**30:.2f} GB, {rate:.1f} MiB/s", flush=True)
    ftp.quit()
    print(f"done in {(time.time() - t0) / 60:.1f} min: {sent} sent, {skipped} already there", flush=True)


if __name__ == "__main__":
    main()
