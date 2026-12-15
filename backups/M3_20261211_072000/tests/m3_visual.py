#!/usr/bin/env python3
"""M3 hizli gorsel test: kpanel penceresini ac, goruntu al, tus/fare dene."""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
SERIAL = "/tmp/kayaos-m3v-serial.log"
MONSOCK = "/tmp/kayaos-m3v-mon.sock"
QEMU_LOG = "/tmp/kayaos-m3v-qemu.log"
DUMP1 = "/tmp/kayaos-m3v-1.ppm"
DUMP2 = "/tmp/kayaos-m3v-2.ppm"

for p in (SERIAL, MONSOCK, QEMU_LOG, DUMP1, DUMP2):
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


def type_cmd(text, settle=0.4):
    keymap = {" ": "spc", "/": "slash", ".": "dot", "_": "shift-minus"}
    for ch in text:
        hmp("sendkey " + keymap.get(ch, ch))
        time.sleep(0.05)
    hmp("sendkey ret")
    time.sleep(settle)


type_cmd("runapp /kpanel.kapp", settle=2.5)
hmp("screendump " + DUMP1, 0.6)

# Kursor baslangicta (0,0). Pencere icerigine tasi ve tikla.
hmp("mouse_move 512 -384", 1.0)
hmp("mouse_button 1", 0.25)
hmp("mouse_button 0", 0.8)
hmp("screendump " + DUMP2, 0.6)

# r = yenile, q = cikis
hmp("sendkey r", 0.4)
hmp("sendkey q", 1.2)

text = serial_text()
for label, path in (("1", DUMP1), ("2", DUMP2)):
    print("dump%s: %d bayt" % (label, os.path.getsize(path) if os.path.exists(path) else 0))
print("KWIN acildi  :", len(re.findall(r"\[KWIN\] Pencere acildi", text)))
print("KWIN kapandi :", len(re.findall(r"\[KWIN\] Pencere kapatildi", text)))
print("KWIN tus     :", len(re.findall(r"\[KWIN\] Tus:", text)))
print("KWIN fare    :", len(re.findall(r"\[KWIN\] Fare:", text)))
print("kod 0        :", len(re.findall(r"kod: 0", text)))
print("PANIC        :", len(re.findall(r"PANIC", text)))
print("\n--- KWIN log ---")
for line in text.splitlines():
    if "KWIN" in line or "SCHEDULER" in line or "KAPP" in line:
        print(line)

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
