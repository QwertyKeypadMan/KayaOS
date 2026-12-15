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


def profile(name, rect):
    w, h, d = load(os.path.join(BASE, name + ".ppm"))
    x0, y0, x1, y1 = rect
    print(name)
    for y in range(y0, y1 + 1):
        ink = 0
        for x in range(x0, x1 + 1):
            off = (y * w + x) * 3
            if d[off:off + 3] != bytes((24, 25, 38)):
                ink += 1
        print("%3d %4d" % (y - y0, ink))


profile("kapp_dirs", (313, 293, 750, 542))
profile("builtin_dirs", (293, 273, 730, 522))
