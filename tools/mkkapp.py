#!/usr/bin/env python3
"""mkkapp.py -- ELF32 executable'i KayaOS .kapp paketine cevirir.

Kullanim:
    mkkapp.py <girdi.elf> <cikti.kapp> [uygulama-adi]

.kapp v1 bicimi (include/kernel/kapp.h ile birebir):
    kapp_header_t   (56 bayt, '<IHHIII32sI')
    kapp_segment_t  (20 bayt, '<IIIII') * segment_count
    segment verileri (offset'ler dosya basindan)
"""
from __future__ import annotations

import struct
import sys

KAPP_MAGIC = 0x5050414B
KAPP_VERSION = 1
KAPP_ABI = 1
KAPP_MAX_SEGMENTS = 8
HEADER_FMT = "<IHHIII32sI"
HEADER_SIZE = struct.calcsize(HEADER_FMT)      # 56
SEGMENT_FMT = "<IIIII"
SEGMENT_SIZE = struct.calcsize(SEGMENT_FMT)    # 20
PT_LOAD = 1
PF_X, PF_W, PF_R = 0x1, 0x2, 0x4


def fail(msg: str) -> "NoReturn":
    print(f"[mkkapp] HATA: {msg}", file=sys.stderr)
    raise SystemExit(1)


def align_up(value: int, alignment: int = 16) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def main() -> int:
    if len(sys.argv) not in (3, 4):
        print("kullanim: mkkapp.py <girdi.elf> <cikti.kapp> [uygulama-adi]", file=sys.stderr)
        return 2

    src_path, dst_path = sys.argv[1], sys.argv[2]
    app_name = sys.argv[3] if len(sys.argv) == 4 else "app"

    data = open(src_path, "rb").read()
    if len(data) < 52 or data[:4] != b"\x7fELF":
        fail("girdi bir ELF dosyasi degil")
    if data[4] != 1 or data[5] != 1:
        fail("yalnizca ELF32 little-endian destekleniyor")

    e_entry = struct.unpack_from("<I", data, 24)[0]
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]

    if e_phoff == 0 or e_phnum == 0:
        fail("program header tablosu yok")

    segs = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        if off + 32 > len(data):
            fail("program header tablosu dosya sinirini asiyor")
        (p_type, p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz,
         p_flags, _p_align) = struct.unpack_from("<8I", data, off)
        if p_type != PT_LOAD or p_memsz == 0:
            continue
        if p_memsz < p_filesz:
            fail(f"segment {i}: memsz < filesz")
        if p_offset + p_filesz > len(data):
            fail(f"segment {i}: dosya siniri asildi")
        segs.append({
            "vaddr": p_vaddr,
            "offset": p_offset,
            "filesz": p_filesz,
            "memsz": p_memsz,
            "flags": p_flags,
        })

    if not segs:
        fail("yuklenebilir PT_LOAD segmenti bulunamadi")
    if len(segs) > KAPP_MAX_SEGMENTS:
        fail(f"segment sayisi {len(segs)} > {KAPP_MAX_SEGMENTS}")

    cursor = HEADER_SIZE + SEGMENT_SIZE * len(segs)
    placed = []
    for s in segs:
        cursor = align_up(cursor, 16)
        placed.append((s, cursor))
        cursor += s["filesz"]

    image = bytearray(cursor)

    name_bytes = app_name.encode("ascii", "replace")[:31]
    struct.pack_into(
        HEADER_FMT, image, 0,
        KAPP_MAGIC, KAPP_VERSION, KAPP_ABI,
        e_entry, len(segs), 0,
        name_bytes + b"\x00" * (32 - len(name_bytes)),
        0,
    )

    table_pos = HEADER_SIZE
    for s, out_off in placed:
        struct.pack_into(
            SEGMENT_FMT, image, table_pos,
            s["vaddr"], out_off, s["filesz"], s["memsz"], s["flags"],
        )
        table_pos += SEGMENT_SIZE

    for s, out_off in placed:
        image[out_off:out_off + s["filesz"]] = data[s["offset"]:s["offset"] + s["filesz"]]

    with open(dst_path, "wb") as f:
        f.write(image)

    print(f"[mkkapp] {src_path} -> {dst_path} "
          f"({len(image)} bayt, {len(segs)} segment, giris 0x{e_entry:08X})")
    for s, out_off in placed:
        print(f"          seg vaddr=0x{s['vaddr']:08X} off=0x{out_off:X} "
              f"filesz={s['filesz']} memsz={s['memsz']} flags=0x{s['flags']:X}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
