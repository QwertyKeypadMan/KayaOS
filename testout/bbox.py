#!/usr/bin/env python3
"""PPM tarayicisi: verilen y satirinda koyu piksel araliklarini yazar."""
import sys


def read_ppm(path):
    data = open(path, "rb").read()
    idx = 2
    vals = []
    while len(vals) < 3:
        while data[idx:idx + 1].isspace():
            idx += 1
        start = idx
        while not data[idx:idx + 1].isspace():
            idx += 1
        vals.append(int(data[start:idx]))
    idx += 1
    w, h, _ = vals
    return w, h, data[idx:]


def runs(path, y, thresh=150):
    w, h, buf = read_ppm(path)
    runs = []
    start = None
    for x in range(w):
        o = (y * w + x) * 3
        dark = (buf[o] + buf[o + 1] + buf[o + 2]) < thresh
        if dark and start is None:
            start = x
        elif not dark and start is not None:
            if x - start > 20:
                runs.append((start, x - 1))
            start = None
    if start is not None and w - start > 20:
        runs.append((start, w - 1))
    return runs


def col_runs(path, x, thresh=150):
    w, h, buf = read_ppm(path)
    runs = []
    start = None
    for y in range(h):
        o = (y * w + x) * 3
        dark = (buf[o] + buf[o + 1] + buf[o + 2]) < thresh
        if dark and start is None:
            start = y
        elif not dark and start is not None:
            if y - start > 20:
                runs.append((start, y - 1))
            start = None
    if start is not None and h - start > 20:
        runs.append((start, h - 1))
    return runs


for p in sys.argv[1:]:
    print(p)
    for y in (150, 194, 200, 220, 260, 300, 500):
        print("  y=%d dark x-runs:" % y, runs(p, y))
