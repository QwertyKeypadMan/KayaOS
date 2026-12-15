import sys
try:
    from PIL import Image
except ImportError:
    Image = None

src, dst = sys.argv[1], sys.argv[2]
if Image is not None:
    Image.open(src).save(dst)
    print("saved via PIL")
else:
    data = open(src, "rb").read()
    i = 0
    fields = []
    while len(fields) < 4:
        while data[i:i+1].isspace():
            i += 1
        if data[i:i+1] == b"#":
            while data[i:i+1] not in (b"\n", b""):
                i += 1
            continue
        start = i
        while not data[i:i+1].isspace():
            i += 1
        fields.append(data[start:i])
    i += 1
    magic, w, h, maxv = fields[0], int(fields[1]), int(fields[2]), int(fields[3])
    print(magic, w, h, maxv)
    # P6 -> BMP (24-bit)
    import struct
    row = w * 3
    pad = (4 - row % 4) % 4
    size = 54 + (row + pad) * h
    with open(dst, "wb") as f:
        f.write(b"BM")
        f.write(struct.pack("<IHHI", size, 0, 0, 54))
        f.write(struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, (row+pad)*h, 2835, 2835, 0, 0))
        px = data[i:]
        for y in range(h - 1, -1, -1):
            line = px[y*row:(y+1)*row]
            bgr = bytearray()
            for x in range(w):
                r, g, b = line[x*3:x*3+3]
                bgr += bytes((b, g, r))
            f.write(bytes(bgr))
            f.write(b"\x00" * pad)
    print("saved via BMP writer")
