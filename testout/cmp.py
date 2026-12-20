import sys
import zlib
import struct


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


def pix(buf, w, x, y):
    o = (y * w + x) * 3
    return buf[o], buf[o + 1], buf[o + 2]


def diff_region(a, b, r):
    w, h, ba = a
    _, _, bb = b
    x0, y0, x1, y1 = r
    n = 0
    first = None
    for y in range(y0, y1):
        for x in range(x0, x1):
            pa = pix(ba, w, x, y)
            pb = pix(bb, w, x, y)
            if pa != pb:
                n += 1
                if first is None:
                    first = (x, y, pa, pb)
    return n, first


A = read_ppm(sys.argv[1])
B = read_ppm(sys.argv[2])
if len(sys.argv) >= 7:
    region = tuple(int(v) for v in sys.argv[3:7])
else:
    region = (0, 0, A[0], A[1])

n, first = diff_region(A, B, region)
print("region", region, "differing pixels:", n)
if first:
    print("first diff at x=%d y=%d  a=%s b=%s" % first)
