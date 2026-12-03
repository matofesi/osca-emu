#!/usr/bin/env python3
"""Reads an lctiming screenshot: for each band, which ruler rows it covers.

Usage: lctiming_read.py SCREEN.png [--scale-y N]
Works on the emulator's PNG (1 image row per raster line) and on captures scaled by an integer
factor (give --scale-y, e.g. 2 for line-doubled output; the x scale is found automatically).
"""
import sys
from PIL import Image

def main():
    path = sys.argv[1]
    sy = int(sys.argv[sys.argv.index('--scale-y') + 1]) if '--scale-y' in sys.argv else 1
    im = Image.open(path).convert('RGB')
    w, h = im.size
    px = im.load()
    white = lambda p: p[0] > 160 and p[1] > 160 and p[2] > 160
    red = lambda p: p[0] > 160 and p[1] < 90 and p[2] < 90
    # Marker rows (multiple of 8) have a solid line at lowres x 72-111; row 0 starts the ruler.
    # Find the ruler's left edge and the x scale from the longest white run on any row.
    runs = []  # (length, start) of the longest white run on each row
    for y in range(h):
        x, longest = 0, (0, 0)
        while x < w:
            if white(px[x, y]):
                s = x
                while x < w and white(px[x, y]):
                    x += 1
                longest = max(longest, (x - s, s))
            x += 1
        if longest[0]:
            runs.append(longest)
    m = max(r[0] for r in runs)
    # The filled right half is 160 lowres pixels, the marker 40: prefer runs about a quarter of the
    # longest (when the right half shows), else the longest.
    quarter = [r for r in runs if m / 5 < r[0] < m / 3]
    run, start = max(quarter) if quarter else max(runs)
    sx = run / 40.0          # the marker line is 40 lowres pixels
    left = start - 72 * sx   # lowres x 0 of the window
    col = lambda lx: int(left + lx * sx + sx / 2)
    rows = []
    for y in range(0, h, sy):
        bits = [white(px[col(8 * k + 3), y]) for k in range(8)]
        n = 0
        for b in bits:
            n = n * 2 + b
        rows.append((y, n, red(px[col(130), y]), white(px[col(240), y])))
    # The ruler row shown on an image row: rows with no bits set are row 0 or outside the window;
    # only report rows inside a decoded sequence.
    def band(name, pred):
        on = [(y, n) for y, n, r, lit in rows if pred(r, lit)]
        if not on:
            print(f'{name}: not found')
            return
        groups, cur = [], [on[0]]
        for a, b in zip(on, on[1:]):
            if b[0] - a[0] <= sy:
                cur.append(b)
            else:
                groups.append(cur)
                cur = [b]
        groups.append(cur)
        for g in groups:
            print(f'{name}: ruler rows {g[0][1]}..{g[-1][1]} ({len(g)} lines)')
    band('band 1 palette (wait $58..$60)', lambda r, lit: r)
    lit_groups = lambda r, lit: lit
    band('bands 2/3 bitmap (wait $88..$90 vidctrl, $B8..$C0 location)', lit_groups)

if __name__ == '__main__':
    main()
