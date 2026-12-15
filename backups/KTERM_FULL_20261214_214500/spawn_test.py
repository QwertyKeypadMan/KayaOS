#!/usr/bin/env python3
"""kterm.kapp icinden runapp (kaya_spawn) testi."""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_FULL_20261214_214500/spawn")
os.makedirs(OUT, exist_ok=True)
SERIAL = os.path.join(OUT, "spawn_serial.log")
MONSOCK = "/tmp/kayaos-kterm-spawn-mon.sock"
QEMU_LOG = os.path.join(OUT, "spawn_qemu.log")
for p in (SERIAL, MONSOCK, QEMU_LOG):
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
    "-audiodev", "id=snd0,driver=none", "-device", "AC97,audiodev=snd0",
    "-no-reboot",
], stdout=open(QEMU_LOG, "wb"), stderr=subprocess.STDOUT, cwd=REPO)


def text():
    try:
        return open(SERIAL, "rb").read().decode("utf-8", "replace")
    except OSError:
        return ""


def wait_until(pred, timeout=10.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if pred():
            return True
        time.sleep(0.1)
    return False


deadline = time.time() + 240
while time.time() < deadline and "[GUI] Dock hazir" not in text():
    if q.poll() is not None:
        sys.exit(2)
    time.sleep(0.5)

ms = None
for _ in range(100):
    try:
        ms = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ms.connect(MONSOCK)
        break
    except (FileNotFoundError, ConnectionRefusedError):
        ms = None
        time.sleep(0.1)
assert ms is not None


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


def type_cmd(s, settle=0.8):
    for ch in s:
        hmp("sendkey " + (("shift-" + ch.lower()) if "A" <= ch <= "Z" else KEYMAP.get(ch, ch)), 0.04)
        time.sleep(0.025)
    hmp("sendkey ret", settle)


def count(pattern):
    return len(re.findall(pattern, text()))


ok = True


def require(cond, name):
    global ok
    print("  %-46s %s" % (name, "OK" if cond else "FAIL"), flush=True)
    ok &= bool(cond)


print("--- runapp testi ---", flush=True)
type_cmd("runapp /kterm.kapp", 1.5)
require(wait_until(lambda: "[KTERM] start" in text(), 20.0), "kterm.kapp acildi")
o0, c0 = count(r"\[KWIN\] Pencere acildi"), count(r"\[KWIN\] Pencere kapatildi")
type_cmd("runapp /kpanel.kapp", 1.5)
require(wait_until(lambda: count(r"\[KWIN\] Pencere acildi") > o0, 15.0), "kpanel cocuk pencere acti")
time.sleep(0.5)
# Yeni pencere odakta; q ile kapat.
type_cmd("q", 1.2)
require(wait_until(lambda: count(r"\[KWIN\] Pencere kapatildi") > c0, 15.0), "kpanel q ile kapandi")
time.sleep(0.6)
type_cmd("exit", 1.2)
require(wait_until(lambda: "[KTERM] exit" in text(), 10.0), "kterm exit")
require(wait_until(lambda: "kod: 0)" in text(), 10.0), "surec kod 0")
require("PANIC" not in text() and "Page Fault" not in text(), "PANIC/PF yok")

q.terminate()
try:
    q.wait(timeout=5)
except Exception:
    q.kill()
print("SONUC:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
