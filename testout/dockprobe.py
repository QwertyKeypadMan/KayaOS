#!/usr/bin/env python3
"""Dock ikon konumlarini ve renk kumelerini PPM'den olcer."""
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


def centers(cols, gap=6):
    out = []
    if not cols:
        return out
    s = p = cols[0]
    for v in cols[1:]:
        if v - p > gap:
            out.append((s, p, (s + p) // 2))
            s = v
        p = v
    out.append((s, p, (s + p) // 2))
    return out


for name in sys.argv[1:]:
    w, h, b = read_ppm(name)
    print(name)
    ys = range(715, 762)
    blue = []
    red = []
    dark = []
    for x in range(340, 680):
        nb = nr = nd = 0
        for y in ys:
            o = (y * w + x) * 3
            R, G, B = b[o], b[o + 1], b[o + 2]
            if B > 140 and B > R + 50 and B > G + 30:
                nb += 1
            if R > 140 and R > G + 40 and R > B + 40:
                nr += 1
            if R + G + B > 450:
                nd += 1
        if nb >= 3:
            blue.append(x)
        if nr >= 3:
            red.append(x)
        if nd >= 3:
            dark.append(x)
    print("  blue(folder) x:", centers(blue))
    print("  red(term)    x:", centers(red))
    print("  bright       x:", centers(dark))
    # active underline (blue bar under dock ~y=752..760)
    ul = []
    for x in range(340, 680):
        for y in range(748, 764):
            o = (y * w + x) * 3
            R, G, B = b[o], b[o + 1], b[o + 2]
            if B > 140 and B > R + 40 and B > G + 10:
                ul.append(x)
                break
    print("  underline    x:", centers(ul))
