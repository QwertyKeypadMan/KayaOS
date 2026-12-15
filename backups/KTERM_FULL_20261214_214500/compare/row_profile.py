#!/usr/bin/env python3
import os

BASE = os.path.dirname(os.path.abspath(__file__))


def load(path):
    f = open(path, "rb")
    assert f.readline().strip() == b"P6"
    line = f.readline()
    while line.startswith(b"#"):
        line = f.readline()
    w, h = map(int, line.split())
    f.readline()
    return w, h, f.read()


def rows_with_ink(name, rect):
    w, h, d = load(os.path.join(BASE, name + ".ppm"))
    x0, y0, x1, y1 = rect
    out = []
    for y in range(y0, y1 + 1):
        ink = 0
        for x in range(x0, x1 + 1):
            off = (y * w + x) * 3
            p = d[off:off + 3]
            if p != bytes((24, 25, 38)):
                ink += 1
        if ink > 2:
            out.append((y - y0, ink))
    return out


for name, rect in [("kapp_dirs", (313, 293, 750, 542)), ("builtin_dirs", (293, 273, 730, 522))]:
    rows = rows_with_ink(name, rect)
    # group consecutive rows
    groups = []
    cur = []
    prev = None
    for y, ink in rows:
        if prev is not None and y != prev + 1:
            groups.append((cur[0][0], cur[-1][0], sum(i for _, i in cur)))
            cur = []
        cur.append((y, ink))
        prev = y
    if cur:
        groups.append((cur[0][0], cur[-1][0], sum(i for _, i in cur)))
    print(name, groups)
