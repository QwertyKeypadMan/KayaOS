#!/usr/bin/env python3
"""M7 hizli duman testi: boot + kshm + sonuc."""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = "/mnt/c/Users/armutt/AppData/Local/Temp/opencode"
SERIAL = os.path.join(OUT, "m7_smoke_serial.log")
MONSOCK = "/tmp/kayaos-m7-smoke.sock"
QEMU_LOG = os.path.join(OUT, "m7_smoke_qemu.log")
DUMP = os.path.join(OUT, "m7_smoke.ppm")

for p in (SERIAL, MONSOCK, QEMU_LOG, DUMP):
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


def text():
    try:
        with open(SERIAL, "rb") as f:
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


deadline = time.time() + 240
while time.time() < deadline:
    if "[GUI] Dock hazir" in text():
        break
    if q.poll() is not None:
        print("QEMU erken kapandi")
        print(text()[-2000:])
        sys.exit(2)
    time.sleep(0.5)
else:
    print("Boot marker yok")
    q.terminate()
    sys.exit(3)

ms = None
for _ in range(100):
    try:
        ms = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ms.connect(MONSOCK)
        break
    except (FileNotFoundError, ConnectionRefusedError):
        ms = None
        time.sleep(0.1)
if ms is None:
    print("Monitor socket yok")
    q.terminate()
    sys.exit(4)


def hmp(line, wait=0.05):
    ms.sendall((line + "\n").encode("ascii"))
    time.sleep(wait)
    try:
        ms.setblocking(False)
        ms.recv(65536)
    except Exception:
        pass
    finally:
        ms.setblocking(True)


KEYMAP = {" ": "spc", "/": "slash", ".": "dot", "-": "minus"}


def type_cmd(cmd, settle=1.0):
    for ch in cmd:
        hmp("sendkey " + KEYMAP.get(ch, ch), 0.04)
        time.sleep(0.03)
    hmp("sendkey ret", settle)


print("boot OK, kshm calistiriliyor", flush=True)
type_cmd("runapp /kshm.kapp", settle=2.0)

deadline = time.time() + 180
result = None
while time.time() < deadline:
    t = text()
    if "[M7] PASS" in t:
        result = "PASS"
        break
    if "[M7] FAIL" in t:
        result = "FAIL"
        break
    if "PANIC" in t:
        result = "PANIC"
        break
    if q.poll() is not None:
        result = "QEMU-CLOSED"
        break
    time.sleep(0.3)

time.sleep(0.5)
hmp("screendump " + DUMP, 0.8)
print("sonuc:", result, flush=True)
print("--- M7 satirlari ---")
for line in text().splitlines():
    if "[M7" in line or "PANIC" in line or "PAGE FAULT" in line or "kod: -" in line:
        print(line)
print("--- son 15 satir ---")
print("\n".join(text().splitlines()[-15:]))
print("dump:", os.path.getsize(DUMP) if os.path.exists(DUMP) else 0)

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if result == "PASS" else 1)
