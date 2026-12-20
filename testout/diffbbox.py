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


def pix(buf, w, x, y):
    o = (y * w + x) * 3
    return buf[o], buf[o + 1], buf[o + 2]


A = read_ppm(sys.argv[1])
B = read_ppm(sys.argv[2])
w = A[0]
n = 0
x0 = y0 = 10 ** 9
x1 = y1 = -1
for y in range(A[1]):
    for x in range(w):
        if pix(A[2], w, x, y) != pix(B[2], w, x, y):
            n += 1
            x0 = min(x0, x)
            y0 = min(y0, y)
            x1 = max(x1, x)
            y1 = max(y1, y)
print("diff pixels:", n, "bbox:", (x0, y0, x1, y1))
