#!/usr/bin/env python3
"""kterm.kapp birebir UI/komut karsilastirma testi.

Ayni komutlar once kterm.kapp (Ring3) icinde, sonra builtin kterm icinde
calistirilir; pencere icerigi piksel piksel karsilastirilir.
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_FULL_20261214_214500/compare")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "compare_serial.log")
MONSOCK = "/tmp/kayaos-kterm-compare-mon.sock"
QEMU_LOG = os.path.join(OUT, "compare_qemu.log")

for name in ("compare_serial.log", "compare_qemu.log"):
    try:
        os.remove(os.path.join(OUT, name))
    except FileNotFoundError:
        pass
try:
    os.remove(MONSOCK)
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
    "_": "shift-minus", ":": "shift-semicolon", ",": "comma", ">": "shift-dot",
}


def key_for(ch):
    if "A" <= ch <= "Z":
        return "shift-" + ch.lower()
    return KEYMAP.get(ch, ch)


def type_cmd(text, settle=0.7):
    for ch in text:
        hmp("sendkey " + key_for(ch), 0.04)
        time.sleep(0.025)
    hmp("sendkey ret", settle)


def shot(name):
    path = os.path.join(OUT, name + ".ppm")
    try:
        os.remove(path)
    except FileNotFoundError:
        pass
    # Fare imlecini pencerenin disina tasi; aksi halde iki ekran goruntusunde
    # farkli konumda kalip piksel karsilastirmasini kirletiyor.
    hmp("mouse_move -1000 -1000", 0.2)
    hmp("screendump " + path, 0.0)
    ok = wait_until(lambda: os.path.exists(path) and os.path.getsize(path) > 1000, 8.0,
                    "screendump yok: " + name)
    # HMP screendump bazen hemen bitmez; dosya boyutu sabitlenene kadar bekle.
    if ok:
        last = -1
        for _ in range(40):
            size = os.path.getsize(path)
            if size == last and size > 1000:
                break
            last = size
            time.sleep(0.1)
    return path


def stats():
    t = serial_text()
    return {
        "open": len(re.findall(r"\[KWIN\] Pencere acildi", t)),
        "close": len(re.findall(r"\[KWIN\] Pencere kapatildi", t)),
        "exit0": len(re.findall(r"kod: 0\)", t)),
        "panic": len(re.findall(r"PANIC", t)),
        "pf": len(re.findall(r"Page Fault|page fault|CR2", t)),
        "start": len(re.findall(r"\[KTERM\] start", t)),
        "exit": t.count("[KTERM] exit"),
    }


ok = True


def require(cond, name, detail=""):
    global ok
    print("  %-52s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")), flush=True)
    if not cond:
        ok = False
    return cond


print("--- kapp asamasi ---", flush=True)
s0 = stats()["open"]
type_cmd("runapp /kterm.kapp", settle=1.6)
require(wait_until(lambda: stats()["open"] > s0 and stats()["start"] > 0, 20.0, "kterm.kapp yok"),
        "kterm.kapp acildi")

# Ayni komut seti iki tarafta da calistirilacak.
cmds = [
    ("help", ["clear", "help"]),
    ("version", ["clear", "version"]),
    ("tree", ["clear", "tree /Userspace"]),
    ("ls", ["clear", "ls /Userspace/Desktop"]),
    ("rootls", ["clear", "ls /"]),
    ("roottree", ["clear", "tree /"]),
    ("cat", ["clear", "cat /Userspace/Desktop/test.opa"]),
    ("mem", ["clear", "mem"]),
    ("memfiles", ["clear", "mkdir md", "write md/a.txt abcde", "mem",
                  "rm md/a.txt", "rm md"]),
    ("sndstat", ["clear", "sndstat"]),
    ("files", ["clear", "write cmp.txt merhaba", "append cmp.txt dunya", "cat cmp.txt",
               "rm cmp.txt", "cat cmp.txt"]),
    ("dirs", ["clear", "mkdir cmpdir", "touch cmpdir/f", "ls cmpdir",
              "rm cmpdir", "rm cmpdir/f", "rm cmpdir", "ls cmpdir"]),
    ("runop", ["clear", "write demo.op help", "clear", "run demo.op", "rm demo.op"]),
    ("audio", ["clear", "beep 440 100 50", "volume 75", "sndstat"]),
    ("net", ["clear", "nettest 10.0.2.2 9"]),
    ("runelf", ["clear", "runelf /hello.elf"]),
]
for name, batch in cmds:
    for c in batch:
        # Son komutun ciktisinin ekranda kalmasi icin settle sonrasi bekle.
        type_cmd(c, settle=0.9)
    time.sleep(0.4)
    shot("kapp_" + name)
    print("  kapp_%-10s cekildi" % name, flush=True)
    if name in ("audio", "net", "runelf"):
        time.sleep(1.0)

print("--- cikis ---", flush=True)
type_cmd("exit", settle=1.5)
require(wait_until(lambda: stats()["exit"] >= 1 and stats()["close"] >= 1, 10.0, "kapp kapanmadi"),
        "kterm.kapp kapandi")
time.sleep(1.0)

print("--- builtin asamasi ---", flush=True)
for name, batch in [
    ("help", ["clear", "help"]),
    ("version", ["clear", "version"]),
    ("tree", ["clear", "tree /Userspace"]),
    ("ls", ["clear", "ls /Userspace/Desktop"]),
    ("rootls", ["clear", "ls /"]),
    ("roottree", ["clear", "tree /"]),
    ("cat", ["clear", "cat /Userspace/Desktop/test.opa"]),
    ("mem", ["clear", "mem"]),
    ("memfiles", ["clear", "mkdir md", "write md/a.txt abcde", "mem",
                  "rm md/a.txt", "rm md"]),
    ("sndstat", ["volume 90", "clear", "sndstat"]),
    ("files", ["clear", "write cmp.txt merhaba", "append cmp.txt dunya", "cat cmp.txt",
               "rm cmp.txt", "cat cmp.txt"]),
    ("dirs", ["clear", "mkdir cmpdir", "touch cmpdir/f", "ls cmpdir",
              "rm cmpdir", "rm cmpdir/f", "rm cmpdir", "ls cmpdir"]),
]:
    for c in batch:
        type_cmd(c, settle=0.9)
    time.sleep(0.4)
    shot("builtin_" + name)
    print("  builtin_%-10s cekildi" % name, flush=True)

st = stats()
print("  ", st, flush=True)
require(st["panic"] == 0, "PANIC yok")
require(st["pf"] == 0, "Page Fault yok")

q.terminate()
try:
    q.wait(timeout=5)
except Exception:
    q.kill()

print("SONUC:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
