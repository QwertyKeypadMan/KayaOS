#!/usr/bin/env python3
"""Hizli gorsel dogrulama: boot goruntusu + tek `runapp` sonrasi goruntu."""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
SERIAL = "/tmp/kayaos-m2v-serial.log"
MONSOCK = "/tmp/kayaos-m2v-mon.sock"
QEMU_LOG = "/tmp/kayaos-m2v-qemu.log"
DUMP_BEFORE = "/tmp/kayaos-m2v-before.ppm"
DUMP_AFTER = "/tmp/kayaos-m2v-after.ppm"
CMD = os.environ.get("M2V_CMD", "runapp /kmon.kapp")

for p in (SERIAL, MONSOCK, QEMU_LOG, DUMP_BEFORE, DUMP_AFTER):
    try:
        os.remove(p)
    except FileNotFoundError:
        pass

q = subprocess.Popen([
    "qemu-system-i386", "-m", "2048", "-smp", "1",
    "-cdrom", os.path.join(REPO, "build/kayaos.iso"),
    "-display", "none", "-vga", "std",
    "-serial", "file:" + SERIAL,
    "-monitor", "unix:%s,server,nowait" % MONSOCK,
    "-netdev", "user,id=n0", "-device", "virtio-net-pci,netdev=n0",
    "-audiodev", "id=snd0,driver=none", "-device", "AC97,audiodev=snd0",
    "-no-reboot",
], stdout=open(QEMU_LOG, "wb"), stderr=subprocess.STDOUT, cwd=REPO)


def serial_text():
    try:
        return open(SERIAL, "rb").read().decode("utf-8", "replace")
    except FileNotFoundError:
        return ""


deadline = time.time() + 180
while time.time() < deadline:
    if "[GUI] Dock hazir" in serial_text():
        break
    if q.poll() is not None:
        print("QEMU erken kapandi"); sys.exit(2)
    time.sleep(0.5)
else:
    print("Boot marker yok"); q.terminate(); sys.exit(3)

ms = None
for _ in range(100):
    try:
        ms = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ms.connect(MONSOCK)
        break
    except (FileNotFoundError, ConnectionRefusedError):
        ms = None
        time.sleep(0.1)


def hmp(line):
    ms.sendall((line + "\n").encode("ascii"))
    time.sleep(0.02)
    try:
        ms.setblocking(False)
        ms.recv(65536)
    except Exception:
        pass
    finally:
        ms.setblocking(True)


def stats(path):
    data = open(path, "rb").read()
    i = 0
    fields = []
    while len(fields) < 4:
        while data[i:i + 1].isspace():
            i += 1
        if data[i:i + 1] == b"#":
            while data[i:i + 1] not in (b"\n", b""):
                i += 1
            continue
        start = i
        while not data[i:i + 1].isspace():
            i += 1
        fields.append(data[start:i])
    i += 1
    w, h = int(fields[1]), int(fields[2])
    px = data[i:]
    nonblack = 0
    for off in range(0, w * h * 3, 3):
        if px[off] or px[off + 1] or px[off + 2]:
            nonblack += 1
    return w, h, nonblack


# 1) Boot goruntusu (uygulama calismadan once)
time.sleep(1.0)
hmp("screendump " + DUMP_BEFORE)
time.sleep(0.6)

# 2) Uygulamayi calistir
keymap = {" ": "spc", "/": "slash", ".": "dot"}
for ch in CMD:
    hmp("sendkey " + keymap.get(ch, ch))
    time.sleep(0.05)
hmp("sendkey ret")
time.sleep(2.5)

# 3) Son goruntu
hmp("screendump " + DUMP_AFTER)
time.sleep(0.8)

text = serial_text()
print("KAPP kuyruk :", len(re.findall(r"\[KAPP\].*kuyruga alindi", text)))
print("kod 0       :", len(re.findall(r"kod: 0", text)))
print("PANIC       :", len(re.findall(r"PANIC", text)))
print("page fault  :", len(re.findall(r"Page Fault|page fault|CR2", text)))
for label, path in (("once", DUMP_BEFORE), ("sonra", DUMP_AFTER)):
    w, h, nb = stats(path)
    print("%s: %dx%d  nonblack=%d  (%s)" % (label, w, h, nb, path))

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
