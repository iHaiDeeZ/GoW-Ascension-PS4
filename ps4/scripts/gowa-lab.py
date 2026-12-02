"""The game's lab (ascension/ps4/gowa_ps4.cpp, port 9334): performance and pictures from the running game.

  py -3 ps4/scripts/gowa-lab.py <console> stats            frames shown / game flips over a second, the latest status,
                                                       fps, perf, pacing and hitch lines
  py -3 ps4/scripts/gowa-lab.py <console> log [n]          the log's last n lines (80)
  py -3 ps4/scripts/gowa-lab.py <console> threads          the kernel's view of every thread
  py -3 ps4/scripts/gowa-lab.py <console> profile [on|off] the hot-spot profiler; alone: its latest window
  py -3 ps4/scripts/gowa-lab.py <console> shot             the next frame, as the screen shows it and as the game
                                                       presented it: logs/shots/<time>_screen.png, _game.png
  py -3 ps4/scripts/gowa-lab.py <console> pool [n [prio]]  the SPU pool, live (v00.16): n threads run, the rest park;
                                                       prio = the extra threads' level (-1 below the game's
                                                       threads, 0 as theirs, 99 as placed); alone: as it is
  py -3 ps4/scripts/gowa-lab.py <console> pin [mask name]  (PS5, v00.10) threads whose names start with `name` on the
                                                       logical processors in hex `mask`, now and when named later
                                                       ("pin 1 P1 main", "pin 1550 SPU worker"); alone: the rules
                                                       and every thread's processors

The game takes one client at a time.
"""
import os
import socket
import struct
import sys
import time
import zlib

PORT = 9334
HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(os.path.dirname(HERE), 'logs', 'shots')   # ps4/logs/shots


def ppm_to_png(data: bytes) -> bytes:
    """A binary PPM (P6, maxval 255) as a PNG (8-bit RGB)."""
    fields, pos = [], 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b'#':
            pos = data.index(b'\n', pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        fields.append(data[pos:end])
        pos = end
    pos += 1  # the one whitespace after maxval
    if fields[0] != b'P6' or fields[3] != b'255':
        raise ValueError('not a P6 PPM with maxval 255')
    w, h = int(fields[1]), int(fields[2])
    rgb = data[pos:pos + w * h * 3]
    raw = b''.join(b'\x00' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(kind, body):
        c = kind + body
        return struct.pack('>I', len(body)) + c + struct.pack('>I', zlib.crc32(c) & 0xFFFFFFFF)

    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    host, command = sys.argv[1], ' '.join(sys.argv[2:])
    s = socket.create_connection((host, PORT), timeout=60)
    s.sendall(command.encode() + b'\n')
    buf = b''
    stamp = time.strftime('%Y%m%d-%H%M%S')

    def need(n):
        nonlocal buf
        while len(buf) < n:
            more = s.recv(1 << 20)
            if not more:
                raise EOFError('the game closed the connection')
            buf += more

    while True:
        while b'\n' not in buf:
            more = s.recv(1 << 16)
            if not more:
                return
            buf += more
        line, buf = buf.split(b'\n', 1)
        text = line.decode('utf-8', 'replace')
        if text == '.':
            break
        if text.startswith('file '):
            _, name, size = text.split(' ', 2)
            size = int(size)
            need(size)
            data, buf = buf[:size], buf[size:]
            os.makedirs(SHOTS, exist_ok=True)
            base = os.path.join(SHOTS, '%s_%s' % (stamp, os.path.splitext(name)[0].split('_')[0]))
            try:
                out = base + '.png'
                open(out, 'wb').write(ppm_to_png(data))
            except Exception as e:  # keep the raw file if it isn't a PPM we read
                out = base + '.ppm'
                open(out, 'wb').write(data)
                print('(%s: %s)' % (name, e))
            print('saved %s (%d bytes from the console)' % (out, size))
            continue
        print(text)
    s.close()


if __name__ == '__main__':
    main()
