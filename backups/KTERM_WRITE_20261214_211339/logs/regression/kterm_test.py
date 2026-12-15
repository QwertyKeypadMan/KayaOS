#!/usr/bin/env python3
"""kterm.kapp denemesi -- salt-okunur Ring3 terminal testi.

Kapsam:
  - kterm.kapp acilisi (builtin terminalden runapp ile)
  - help/pwd/cd/ls/cat/echo/tree/version/clear komutlari
  - runapp ile alt uygulama baslatma (kpanel) ve q ile kapatma
  - exit ile temiz kapanis (kod 0)
  - 3x ac/kapat stresi
  - PANIC / page fault yok
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression/kterm_test")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "kterm_serial.log")
MONSOCK = "/tmp/kayaos-kterm-mon.sock"
QEMU_LOG = os.path.join(OUT, "kterm_qemu.log")
D1 = os.path.join(OUT, "kterm-1.ppm")
RUNS = int(os.environ.get("KTERM_RUNS", "3"))

ACCENT = (139, 92, 246)

for p in (SERIAL, MONSOCK, QEMU_LOG, D1):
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


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]


def find_bar(path, want, tol=12):
    w, h, px = read_ppm(path)
    best = None
    for y in range(h):
        run = 0
        start = 0
        for x in range(w):
            i = (y * w + x) * 3
            if (px[i], px[i + 1], px[i + 2]) == ACCENT:
                if run == 0:
                    start = x
                run += 1
                if abs(run - want) <= tol and (best is None or run > best[2]):
                    best = (start, y, run)
            else:
                run = 0
    return best


def stats():
    t = serial_text()
    return {
        "open": len(re.findall(r"\[KWIN\] Pencere acildi", t)),
        "close": len(re.findall(r"\[KWIN\] Pencere kapatildi", t)),
        "exit0": len(re.findall(r"Surec sonlandi \(PID: \d+, kod: 0\)", t)),
        "panic": len(re.findall(r"PANIC", t)),
        "pf": len(re.findall(r"Page Fault|page fault|CR2", t)),
        "ready": t.count("[KTERM] READY"),
        "exit": t.count("[KTERM] exit"),
    }


def last_cmd(name):
    t = serial_text()
    found = re.findall(r"\[KTERM\] cmd=%s out=(-?\d+) rc=(-?\d+) total=(\d+)" % re.escape(name), t)
    if not found:
        return None
    out, rc, total = found[-1]
    return int(out), int(rc), int(total)


def require(cond, name, detail=""):
    print("  %-38s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")), flush=True)
    return cond


ok = True
t0 = serial_text().count("[KTERM] READY")

print("--- Faz 1: kterm.kapp acilisi ---", flush=True)
type_cmd("runapp /kterm.kapp", settle=1.5)
ok &= require(wait_until(lambda: serial_text().count("[KTERM] READY") > t0, 20.0, "kterm baslamadi"),
              "kterm.kapp acildi")
ok &= require(re.search(r"\[KTERM\] start pid=\d+ win=\d+", serial_text()) is not None,
              "start logu")
time.sleep(0.5)
hmp("screendump " + D1, 0.8)
loc = find_bar(D1, 618)
print("  pencere aksani:", loc, flush=True)
ok &= require(loc is not None, "pencere aksani (618px)")

print("--- Faz 2: salt-okunur komutlar ---", flush=True)
type_cmd("help")
ok &= require(wait_until(lambda: last_cmd("help") is not None, 8.0, "help yok"), "help")
r = last_cmd("help")
ok &= require(r is not None and r[0] >= 10 and r[1] == 0, "help cikti")

type_cmd("pwd")
ok &= require(wait_until(lambda: last_cmd("pwd") is not None, 8.0, "pwd yok"), "pwd")
r = last_cmd("pwd")
ok &= require(r is not None and r[0] == 1 and r[1] == 0, "pwd cikti")

type_cmd("cd /Userspace/Data")
ok &= require(wait_until(lambda: last_cmd("cd") is not None, 8.0, "cd yok"), "cd")
r = last_cmd("cd")
ok &= require(r is not None and r[1] == 0, "cd /Userspace/Data")

t = serial_text()
ok &= require("[KTERM] cwd=/Userspace/Data" in t, "prompt/cwd guncellendi")

type_cmd("ls")
ok &= require(wait_until(lambda: last_cmd("ls") is not None, 8.0, "ls yok"), "ls")
r = last_cmd("ls")
ok &= require(r is not None and r[0] >= 2 and r[1] == 0, "ls cikti")

type_cmd("cat motd")
ok &= require(wait_until(lambda: last_cmd("cat") is not None, 8.0, "cat yok"), "cat")
r = last_cmd("cat")
ok &= require(r is not None and r[0] >= 1 and r[1] == 0, "cat motd")

type_cmd("cat /System/Main/README.txt")
ok &= require(wait_until(lambda: serial_text().count("[KTERM] cmd=cat") >= 2, 8.0, "cat2 yok"),
              "cat mutlak yol")
r = last_cmd("cat")
ok &= require(r is not None and r[0] >= 1 and r[1] == 0, "cat README cikti")

type_cmd("tree /")
ok &= require(wait_until(lambda: last_cmd("tree") is not None, 10.0, "tree yok"), "tree")
r = last_cmd("tree")
ok &= require(r is not None and r[0] >= 4 and r[1] == 0, "tree cikti")

type_cmd("echo merhaba")
ok &= require(wait_until(lambda: last_cmd("echo") is not None, 8.0, "echo yok"), "echo")
r = last_cmd("echo")
ok &= require(r is not None and r[0] == 1 and r[1] == 0, "echo cikti")

type_cmd("version")
ok &= require(wait_until(lambda: last_cmd("version") is not None, 8.0, "version yok"), "version")
r = last_cmd("version")
ok &= require(r is not None and r[0] >= 2 and r[1] == 0, "version cikti")

type_cmd("bilinmeyenkomut")
ok &= require(wait_until(lambda: serial_text().count("[KTERM] cmd=bilinmeyenkomut") > 0, 8.0, "hata yok"),
              "bilinmeyen komut")
r = last_cmd("bilinmeyenkomut")
ok &= require(r is not None and r[1] == -1, "hata kodu -1")

type_cmd("clear")
ok &= require(wait_until(lambda: last_cmd("clear") is not None, 8.0, "clear yok"), "clear")
r = last_cmd("clear")
ok &= require(r is not None and r[2] == 0, "clear sonrasi bos")

print("--- Faz 3: runapp ile alt uygulama ---", flush=True)
o = stats()["open"]
type_cmd("runapp /kpanel.kapp", settle=1.5)
ok &= require(wait_until(lambda: re.search(r"\[KTERM\] spawn path=/kpanel\.kapp pid=(\d+)", serial_text()) is not None,
                         12.0, "spawn logu yok"), "runapp spawn")
ok &= require(wait_until(lambda: stats()["open"] > o, 15.0, "kpanel acilmadi"), "kpanel acildi")
hmp("sendkey q", 0.4)
ok &= require(wait_until(lambda: stats()["close"] >= 1, 12.0, "kpanel kapanmadi"), "kpanel kapatildi")

print("--- Faz 4: exit ile kapanis ---", flush=True)
e = stats()["exit"]
c = stats()["close"]
type_cmd("exit", settle=0.6)
ok &= require(wait_until(lambda: stats()["exit"] > e, 10.0, "exit yok"), "exit komutu")
ok &= require(wait_until(lambda: stats()["close"] > c, 10.0, "pencere kapanmadi"), "pencere kapandi")
ok &= require(wait_until(lambda: stats()["exit0"] >= 1, 5.0, "kod 0 yok"), "cikis kodu 0")

print("--- Faz 5: %d kez ac/kapat ---" % RUNS, flush=True)
for i in range(RUNS):
    ready = stats()["ready"]
    exited = stats()["exit"]
    c = stats()["close"]
    type_cmd("runapp /kterm.kapp", settle=1.2)
    ok_o = wait_until(lambda: stats()["ready"] > ready, 20.0, "%d. acilis yok" % (i + 1))
    if ok_o:
        type_cmd("exit", settle=0.6)
    ok_e = wait_until(lambda: stats()["exit"] > exited, 10.0, "%d. exit yok" % (i + 1))
    ok_c = wait_until(lambda: stats()["close"] > c, 10.0, "%d. kapanis yok" % (i + 1))
    ok &= require(ok_o and ok_e and ok_c, "stress %d/%d" % (i + 1, RUNS))

time.sleep(0.8)
S = stats()
print("\n--- SONUC ---")
print("acilis/kapanis     : %d/%d" % (S["open"], S["close"]))
print("kterm READY/exit   : %d/%d" % (S["ready"], S["exit"]))
print("kod 0 cikis        : %d" % S["exit0"])
print("PANIC / page fault : %d / %d" % (S["panic"], S["pf"]))
print("dump1              : %d bayt" % (os.path.getsize(D1) if os.path.exists(D1) else 0))

ok &= (S["panic"] == 0 and S["pf"] == 0)

print("\nkterm TEST:", "PASS" if ok else "FAIL")

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if ok else 1)
