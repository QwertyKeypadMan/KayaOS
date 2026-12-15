#!/usr/bin/env python3
"""M3 ek test: uygulama penceresini kapatmadan cikarsa cekirdek temizliyor mu?"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
SERIAL = "/tmp/kayaos-m3own-serial.log"
MONSOCK = "/tmp/kayaos-m3own-mon.sock"
QEMU_LOG = "/tmp/kayaos-m3own-qemu.log"
DUMP = "/tmp/kayaos-m3own.ppm"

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

ms = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
ms.connect(MONSOCK)
ms.settimeout(0.4)


def hmp(line, wait=0.05):
    ms.sendall((line + "\n").encode("ascii"))
    time.sleep(wait)
    try:
        while True:
            if not ms.recv(65536):
                break
    except Exception:
        pass


KEYMAP = {" ": "spc", "/": "slash", ".": "dot"}


def type_cmd(text, settle=1.0):
    for ch in text:
        hmp("sendkey " + KEYMAP.get(ch, ch), 0.04)
        time.sleep(0.03)
    hmp("sendkey ret", settle)


type_cmd("runapp /kpanel.kapp", settle=2.5)
time.sleep(1.0)
hmp("screendump " + DUMP, 0.8)

t = serial_text()
opens = len(re.findall(r"\[KWIN\] Pencere acildi", t))
closes = len(re.findall(r"\[KWIN\] Pencere kapatildi", t))
owner = len(re.findall(r"Sahip cikti, pencere temizlendi", t))
exits = len(re.findall(r"Surec sonlandi \(PID: \d+, kod: 0\)", t))
panics = len(re.findall(r"PANIC", t))
pfs = len(re.findall(r"Page Fault|page fault|CR2", t))

print("acildi         :", opens)
print("kapandi        :", closes)
print("sahip temizligi:", owner)
print("kod 0          :", exits)
print("PANIC          :", panics)
print("page fault     :", pfs)
print("dump           :", os.path.getsize(DUMP) if os.path.exists(DUMP) else 0)
print("\n--- son satirlar ---")
for ln in t.splitlines()[-12:]:
    if ln.strip():
        print(ln)

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()

ok = opens == 1 and owner == 1 and exits >= 1 and panics == 0 and pfs == 0
print("\nOWNER-CLEANUP TEST:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
