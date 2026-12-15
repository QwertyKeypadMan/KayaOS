#!/usr/bin/env python3
"""M5 kabul testi -- kapp Runtime v2.

Kapsam:
  - argv: runapp /kruntime.kapp alpha beta
  - heap: malloc/free/realloc + istatistik
  - FS: stat + readdir
  - girdi: key down/up, shift/ctrl modifier, fare hareketi, tik, odak
  - surec: spawn + wait (kchild -> kod 42)
  - regresyon: kpanel ve kcanvas hala acilip kapaniyor
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression/m5_regression_test")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "m5_serial.log")
MONSOCK = "/tmp/kayaos-m5-mon.sock"
QEMU_LOG = os.path.join(OUT, "m5_qemu.log")
D1 = os.path.join(OUT, "m5-1.ppm")
D2 = os.path.join(OUT, "m5-2.ppm")
D3 = os.path.join(OUT, "m5-3.ppm")
RUNS = int(os.environ.get("M5_RUNS", "5"))

ACCENT = (59, 130, 246)

for p in (SERIAL, MONSOCK, QEMU_LOG, D1, D2, D3):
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
        # QEMU yazarken Windows paylasimli dosya gecici olarak kilitlenebilir.
        return ""


def wait_until(pred, timeout=10.0, desc=""):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if pred():
            return True
        time.sleep(0.1)
    if desc:
        print("  ZAMAN ASIMI: %s" % desc)
    return False


deadline = time.time() + 240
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
if ms is None:
    print("Monitor socket yok"); q.terminate(); sys.exit(4)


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


KEYMAP = {" ": "spc", "/": "slash", ".": "dot", "_": "shift-minus"}


def type_cmd(text, settle=1.0):
    for ch in text:
        hmp("sendkey " + KEYMAP.get(ch, ch), 0.04)
        time.sleep(0.03)
    hmp("sendkey ret", settle)


CURSOR = [512, 384]


def move_to(tx, ty, step=20):
    while CURSOR[0] != tx or CURSOR[1] != ty:
        dx = tx - CURSOR[0]
        dy = ty - CURSOR[1]
        sx = max(-step, min(step, dx))
        sy = max(-step, min(step, dy))
        hmp("mouse_move %d %d" % (sx, sy), 0.12)
        CURSOR[0] += sx
        CURSOR[1] += sy
    time.sleep(0.3)


def click():
    hmp("mouse_button 1", 0.12)
    hmp("mouse_button 0", 0.35)


def dump(path):
    hmp("screendump " + path, 0.8)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]


def find_accent_bar(path, want=458, tol=12):
    """Baslik aksan cubugunu bul -> (x0, y, uzunluk)."""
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


def color_count(path, rgb):
    w, h, px = read_ppm(path)
    n = 0
    for i in range(0, len(px) - 2, 3):
        if px[i] == rgb[0] and px[i + 1] == rgb[1] and px[i + 2] == rgb[2]:
            n += 1
    return n


def stats():
    t = serial_text()
    return {
        "open": len(re.findall(r"\[KWIN\] Pencere acildi", t)),
        "close": len(re.findall(r"\[KWIN\] Pencere kapatildi", t)),
        "key": len(re.findall(r"\[KWIN\] Tus:", t)),
        "mouse": len(re.findall(r"\[KWIN\] Fare:", t)),
        "exit0": len(re.findall(r"Surec sonlandi \(PID: \d+, kod: 0\)", t)),
        "panic": len(re.findall(r"PANIC", t)),
        "pf": len(re.findall(r"Page Fault|page fault|CR2", t)),
        "zombie": len(re.findall(r"Zombie surec temizlendi", t)),
    }


def require(cond, name, detail=""):
    print("  %-34s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")))
    return cond


print("--- Faz 1: argv + heap + fs + odak ---", flush=True)
type_cmd("runapp /kruntime.kapp alpha beta", settle=2.5)
wait_until(lambda: "[M5] start" in serial_text(), 15.0, "kruntime baslamadi")
time.sleep(0.8)
dump(D1)
t = serial_text()
loc = find_accent_bar(D1)
print("  pencere aksani:", loc, flush=True)
ok = True
ok &= require(bool(re.search(r"\[M5\] start pid=\d+ argc=3", t)), "argc=3")
ok &= require("[M5] argv[1]=alpha" in t and "[M5] argv[2]=beta" in t, "argv[1..2]")
ok &= require("[M5] cmdline=/kruntime.kapp alpha beta" in t, "cmdline")
ok &= require("[M5] heap ok used_after=0" in t, "heap malloc/free/realloc")
ok &= require(bool(re.search(r"\[M5\] stat /kpanel\.kapp size=\d+ type=1", t)), "stat /kpanel.kapp")
ok &= require(bool(re.search(r"\[M5\] readdir / count=[1-9]", t)), "readdir /")
ok &= require("[M5] selftest heap=PASS" in t, "selftest PASS")
ok &= require("[M5] FOCUS 1" in t, "focus olayi")

print("--- Faz 2: klavye basma/birakma + modifier ---", flush=True)
hmp("sendkey a", 0.4)
ok &= require(wait_until(lambda: "[M5] KEY down ch=a" in serial_text(), 5.0, "key down yok"), "key down a")
ok &= require(wait_until(lambda: "[M5] KEY up ch=a" in serial_text(), 5.0, "key up yok"), "key up a")

hmp("sendkey shift-a", 0.6)
ok &= require(wait_until(lambda: re.search(r"\[M5\] KEY down ch=A sc=30 mods=1", serial_text()) is not None,
                         5.0, "shift mods yok"), "shift mods=1")
hmp("sendkey ctrl-b", 0.6)
ok &= require(wait_until(lambda: re.search(r"\[M5\] KEY down ch=b sc=48 mods=2", serial_text()) is not None,
                         5.0, "ctrl mods yok"), "ctrl mods=2")

print("--- Faz 3: fare hareketi + tik ---", flush=True)
if loc is None:
    print("  pencere bulunamadi, fare testi atlandi")
    ok = False
else:
    x0, ay, _ = loc
    y0 = ay + 1
    move_to(x0 + 210, y0 + 90)
    ok &= require(wait_until(lambda: "[M5] MOVE" in serial_text(), 5.0, "MOVE yok"), "mouse move")
    click()
    ok &= require(wait_until(lambda: "[M5] CLICK" in serial_text(), 5.0, "CLICK yok"), "mouse click")
    time.sleep(0.4)
    dump(D2)

print("--- Faz 4: spawn + wait ---", flush=True)
hmp("sendkey s", 0.4)
ok &= require(wait_until(lambda: "[M5-CHILD] pid=" in serial_text(), 12.0, "cocuk baslamadi"), "cocuk surec")
ok &= require(wait_until(lambda: "[M5] wait pid=" in serial_text(), 12.0, "wait donmedi"), "wait")
t = serial_text()
ok &= require("[M5-CHILD] argv[1]=42" in t and "[M5-CHILD] argv[2]=test" in t, "cocuk argv")
ok &= require(re.search(r"\[M5\] wait pid=\d+ code=42", t) is not None, "cikis kodu 42")

print("--- Faz 5: q ile kapanis ---", flush=True)
o, c = stats()["open"], stats()["close"]
hmp("sendkey q", 0.3)
ok &= require(wait_until(lambda: stats()["close"] > c, 8.0, "q kapatmadi"), "q kapatma")
ok &= require(wait_until(lambda: stats()["open"] == o and stats()["exit0"] >= 1, 3.0, ""), "kod 0")

print("--- Faz 6: %d kez ac/kapat (runtime) ---" % RUNS, flush=True)
for i in range(RUNS):
    o, c = stats()["open"], stats()["close"]
    type_cmd("runapp /kruntime.kapp", settle=0.6)
    ok_o = wait_until(lambda: stats()["open"] > o, 12.0, "%d. acilis yok" % (i + 1))
    hmp("sendkey q", 0.25)
    ok_c = wait_until(lambda: stats()["close"] > c, 12.0, "%d. kapanis yok" % (i + 1))
    ok &= require(ok_o and ok_c, "stress %d/%d" % (i + 1, RUNS))

print("--- Faz 7: kpanel + kcanvas regresyonu ---", flush=True)
for path in ("/kpanel.kapp", "/kcanvas.kapp"):
    o, c = stats()["open"], stats()["close"]
    type_cmd("runapp " + path, settle=2.0)
    ok &= require(wait_until(lambda: stats()["open"] > o, 12.0, path + " acilmadi"), path + " acilis")
    hmp("sendkey q", 0.3)
    ok &= require(wait_until(lambda: stats()["close"] > c, 12.0, path + " kapanmadi"), path + " kapanis")

time.sleep(0.8)
S = stats()
expected = 1 + RUNS + 2
print("\n--- SONUC ---")
print("acilis/kapanis     : %d/%d (beklenen %d)" % (S["open"], S["close"], expected))
print("kod 0 cikis        : %d" % S["exit0"])
print("zombie temizlenen  : %d" % S["zombie"])
print("kernel tus olayi   : %d" % S["key"])
print("fare tik olayi     : %d" % S["mouse"])
print("PANIC / page fault : %d / %d" % (S["panic"], S["pf"]))
for i, p in enumerate((D1, D2, D3), 1):
    print("dump%d              : %d bayt" % (i, os.path.getsize(p) if os.path.exists(p) else 0))

ok &= (S["open"] == expected and S["close"] == expected)
ok &= (S["exit0"] >= expected)
ok &= (S["panic"] == 0 and S["pf"] == 0)

print("\nM5 TEST:", "PASS" if ok else "FAIL")

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if ok else 1)
