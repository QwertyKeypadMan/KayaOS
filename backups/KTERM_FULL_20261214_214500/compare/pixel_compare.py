#!/usr/bin/env python3
import os
import sys

BASE = os.path.dirname(os.path.abspath(__file__))


def load(path):
    f = open(path, "rb")
    assert f.readline().strip() == b"P6"
    line = f.readline()
    while line.startswith(b"#"):
        line = f.readline()
    w, h = map(int, line.split())
    f.readline()
    data = f.read()
    assert len(data) == w * h * 3, (len(data), w, h)
    return w, h, data


def find_bg_rect(name):
    w, h, d = load(os.path.join(BASE, name + ".ppm"))
    bg = bytes((24, 25, 38))
    best = None
    for y in range(240, 560):
        start = None
        for x in range(200, 820):
            off = (y * w + x) * 3
            isbg = d[off:off + 3] == bg
            if isbg and start is None:
                start = x
            if not isbg and start is not None:
                if best is None or x - start > best[1] - best[0]:
                    best = (start, x - 1)
                start = None
        if start is not None and (best is None or 819 - start > best[1] - best[0]):
            best = (start, 819)
    rect = None
    if best:
        x = (best[0] + best[1]) // 2
        ys = [yy for yy in range(h) if d[(yy * w + x) * 3:(yy * w + x) * 3 + 3] == bg]
        rect = (best[0], min(ys), best[1], max(ys))
    print(name, w, h, "bg rect", rect)
    return rect


def crop(d, w, rect):
    x0, y0, x1, y1 = rect
    rows = []
    for y in range(y0, y1 + 1):
        off = (y * w + x0) * 3
        rows.append(d[off:off + (x1 - x0 + 1) * 3])
    return b"".join(rows)


def compare_pair(a_name, b_name, rows=200):
    wa, ha, da = load(os.path.join(BASE, a_name + ".ppm"))
    wb, hb, db = load(os.path.join(BASE, b_name + ".ppm"))
    ra = find_bg_rect(a_name)
    rb = find_bg_rect(b_name)
    if not ra or not rb:
        print("rect bulunamadi")
        return False
    ca = crop(da, wa, ra)
    cb = crop(db, wb, rb)
    cw = ra[2] - ra[0] + 1
    ch = ra[3] - ra[1] + 1
    assert cw == rb[2] - rb[0] + 1 and ch == rb[3] - rb[1] + 1, (cw, ch)

    limit = min(rows, ch)
    diff = 0
    first = None
    maxv = 0
    for y in range(limit):
        for x in range(cw):
            off = (y * cw + x) * 3
            pa = ca[off:off + 3]
            pb = cb[off:off + 3]
            if pa != pb:
                diff += 1
                maxv = max(maxv, max(abs(pa[i] - pb[i]) for i in range(3)))
                if first is None:
                    first = (x, y, tuple(pa), tuple(pb))
    print("%s vs %s rows=%d: farkli piksel=%d maxdiff=%d ilk=%s" %
          (a_name, b_name, limit, diff, maxv, first))
    return diff == 0


def compare_pair_full(a_name, b_name):
    """Tüm içerik: yalnızca yanıp sönen imleç şeridi (x=55..63) maskelenir."""
    wa, ha, da = load(os.path.join(BASE, a_name + ".ppm"))
    wb, hb, db = load(os.path.join(BASE, b_name + ".ppm"))
    ra = find_bg_rect(a_name)
    rb = find_bg_rect(b_name)
    ca = crop(da, wa, ra)
    cb = crop(db, wb, rb)
    cw = ra[2] - ra[0] + 1
    ch = ra[3] - ra[1] + 1
    diff = 0
    first = None
    maxv = 0
    for y in range(ch):
        for x in range(cw):
            if 55 <= x <= 63:
                continue
            off = (y * cw + x) * 3
            pa = ca[off:off + 3]
            pb = cb[off:off + 3]
            if pa != pb:
                diff += 1
                maxv = max(maxv, max(abs(pa[i] - pb[i]) for i in range(3)))
                if first is None:
                    first = (x, y, tuple(pa), tuple(pb))
    print("%s vs %s TAM: farkli piksel=%d maxdiff=%d ilk=%s" %
          (a_name, b_name, diff, maxv, first))
    return diff == 0


if __name__ == "__main__":
    ok = True
    for name in ("help", "version", "tree", "ls", "rootls", "roottree", "cat", "mem",
                 "memfiles", "sndstat", "files", "dirs"):
        # Çıktı satırlarını karşılaştır; imleç satırını dışla.
        rows = 72
        if name in ("version", "ls"):
            rows = 8
        elif name == "mem":
            rows = 28
        elif name in ("help", "tree", "files"):
            rows = 65
        elif name == "dirs":
            rows = 95
        elif name == "memfiles":
            rows = 150
        elif name in ("rootls", "roottree"):
            rows = 180
        ok &= compare_pair("kapp_" + name, "builtin_" + name, rows)
        ok &= compare_pair_full("kapp_" + name, "builtin_" + name)
    print("SONUC:", "PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)
