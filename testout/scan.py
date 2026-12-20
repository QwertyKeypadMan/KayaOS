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


path = sys.argv[1]
w, h, rgb = read_ppm(path)


def pix(x, y):
    o = (y * w + x) * 3
    return rgb[o], rgb[o + 1], rgb[o + 2]


def scan_col(x, y0, y1):
    prev = None
    start = y0
    for y in range(y0, y1):
        c = pix(x, y)
        if prev is None:
            prev = c
            start = y
        elif max(abs(c[i] - prev[i]) for i in range(3)) > 12:
            if y - start >= 3:
                print("  y %4d..%4d  %s" % (start, y - 1, prev))
            prev = c
            start = y
    if y1 - start >= 3:
        print("  y %4d..%4d  %s" % (start, y1 - 1, prev))


print("column x=515:")
scan_col(515, 500, h)
print("column x=460:")
scan_col(460, 500, h)
