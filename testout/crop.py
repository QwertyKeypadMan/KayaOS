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


def write_ppm(path, w, h, rgb):
    open(path, "wb").write(b"P6\n%d %d\n255\n" % (w, h) + bytes(rgb))


src, dst = sys.argv[1], sys.argv[2]
x0, y0, x1, y1 = (int(v) for v in sys.argv[3:7])
w, h, rgb = read_ppm(src)
out = bytearray()
for y in range(y0, y1):
    o = (y * w + x0) * 3
    out.extend(rgb[o:o + (x1 - x0) * 3])
write_ppm(dst, x1 - x0, y1 - y0, out)
print(dst, x1 - x0, y1 - y0)
