#!/usr/bin/env python3
import struct, zlib, sys
w = h = 512
rows = []
for y in range(h):
    row = bytearray([0])
    for x in range(w):
        # Dark navy background with a cyan USB-style mark.
        cx, cy = x - 256, y - 256
        inside = (abs(cx) < 42 and -150 < cy < 110) or (abs(cy + 150) < 42 and abs(cx) < 120)
        inside = inside or ((cx*cx + (cy-130)*(cy-130) < 48*48))
        if inside:
            row.extend((55, 190, 235, 255))
        else:
            row.extend((18, 30, 48, 255))
    rows.append(bytes(row))
def chunk(t, d):
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t+d) & 0xffffffff)
png = b"\x89PNG\r\n\x1a\n"
png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
png += chunk(b"IDAT", zlib.compress(b"".join(rows), 9))
png += chunk(b"IEND", b"")
open(sys.argv[1], "wb").write(png)
