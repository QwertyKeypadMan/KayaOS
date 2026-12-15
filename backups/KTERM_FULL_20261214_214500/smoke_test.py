#!/usr/bin/env python3
"""kterm.kapp birebir esitleme -- ilk duman testi."""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_FULL_20261214_214500")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "smoke_serial.log")
MONSOCK = "/tmp/kayaos-kterm-full-mon.sock"
QEMU_LOG = os.path.join(OUT, "smoke_qemu.log")
D1 = os.path.join(OUT, "smoke-1.ppm")
D2 = os.path.join(OUT, "smoke-2.ppm")

for p in (SERIAL, MONSOCK, QEMU_LOG, D1, D2):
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
        with open(SERIAL, "rb") as f:
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def wait_until(pred, timeout=10.0, desc=""):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if pred():
            return True
        time.sleep(0.1)
    if desc:
        print("  ZAMAN ASIMI: %s" % desc, flush=True)
    return False


deadline = time.time() + 240
while time.time() < deadline:
    if "[GUI] Dock hazir" in serial_text():
        break
    if q.poll() is not None:
        print("QEMU erken kapandi")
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


KEYMAP = {
    " ": "spc", "/": "slash", ".": "dot", "-": "minus", "=": "equal",
    "_": "shift-minus", ":": "shift-semicolon", ",": "comma",
}


def key_for(ch):
    if "A" <= ch <= "Z":
        return "shift-" + ch.lower()
    return KEYMAP.get(ch, ch)


def type_cmd(text, settle=0.8):
    for ch in text:
        hmp("sendkey " + key_for(ch), 0.04)
        time.sleep(0.025)
    hmp("sendkey ret", settle)


def stats():
    t = serial_text()
    return {
        "open": len(re.findall(r"\[KWIN\] Pencere acildi", t)),
        "close": len(re.findall(r"\[KWIN\] Pencere kapatildi", t)),
        "exit0": len(re.findall(r"Surec sonlandi \(PID: \d+, kod: 0\)", t)),
        "panic": len(re.findall(r"PANIC", t)),
        "pf": len(re.findall(r"Page Fault|page fault|CR2", t)),
        "start": len(re.findall(r"\[KTERM\] start pid=\d+ win=-?\d+", t)),
        "exit": t.count("[KTERM] exit"),
        "compat": len(re.findall(r"\[KCOMPAT\]", t)),
    }


ok = True


def require(cond, name, detail=""):
    global ok
    print("  %-46s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")), flush=True)
    if not cond:
        ok = False
    return cond


print("--- kterm.kapp acilisi ---", flush=True)
s0 = stats()["open"]
type_cmd("runapp /kterm.kapp", settle=2.0)
opened = wait_until(lambda: stats()["open"] > s0 and stats()["start"] > 0, 20.0, "kterm.kapp penceresi yok")
require(opened, "kterm.kapp acildi ve pencere acti")
time.sleep(0.8)
hmp("screendump " + D1, 0.8)
require(os.path.exists(D1) and os.path.getsize(D1) > 1000, "ilk screendump alindi")

print("--- komutlar ---", flush=True)
for cmd in ["help", "version", "pwd", "mem", "tree", "sndstat", "beep 440 100 50", "volume 50",
            "touch t.txt", "write t.txt merhaba", "append t.txt dunya", "cat t.txt",
            "mkdir d1", "cd d1", "pwd", "cd /", "rm d1", "runelf /hello.elf", "nettest 10.0.2.2 9"]:
    type_cmd(cmd, settle=0.9 if not cmd.startswith("runelf") else 2.0)

time.sleep(1.0)
hmp("screendump " + D2, 0.8)
print("--- istatistikler ---", flush=True)
st = stats()
print("  ", st, flush=True)
require(st["start"] >= 1, "kterm.kapp start logu")
require(st["panic"] == 0, "PANIC yok")
require(st["pf"] == 0, "Page Fault yok")
require(st["compat"] >= 3, "kcompat RAMFS loglari var")

print("--- cikis ---", flush=True)
type_cmd("exit", settle=1.5)
require(wait_until(lambda: stats()["exit"] >= 1, 8.0, "kterm exit logu yok"), "exit komutu")
require(wait_until(lambda: stats()["exit0"] >= 1, 8.0, "kod 0 sonlaniş yok"), "surec kod 0 ile sonlandi")
time.sleep(0.5)
st = stats()
require(st["close"] >= 1, "pencere kapatildi")
require(st["panic"] == 0 and st["pf"] == 0, "cikistan sonra da PANIC/PF yok")

q.terminate()
try:
    q.wait(timeout=5)
except Exception:
    q.kill()

print("SONUC:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
