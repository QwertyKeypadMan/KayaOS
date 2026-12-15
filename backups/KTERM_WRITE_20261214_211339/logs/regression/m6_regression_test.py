#!/usr/bin/env python3
"""M6 kabul testi -- mmap/brk + gercek dinamik heap.

Kapsam:
  - brk tabanli heap'in 1.5 MB'a kadar buyumesi
  - free/coalescing, trim ile brk'nin geri kuculmesi
  - realloc ve serbest blok yeniden kullanimi
  - anonim mmap/munmap, sifir sayfalar, adres yeniden kullanimi
  - meminfo muhasebesi
  - kapanis, stres ve M3/M4/M5 regresyonu (kpanel/kcanvas/kruntime)
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression/m6_regression_test")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "m6_serial.log")
MONSOCK = "/tmp/kayaos-m6-mon.sock"
QEMU_LOG = os.path.join(OUT, "m6_qemu.log")
D1 = os.path.join(OUT, "m6-1.ppm")
RUNS = int(os.environ.get("M6_RUNS", "5"))

ACCENT = (59, 130, 246)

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


KEYMAP = {" ": "spc", "/": "slash", ".": "dot", "-": "minus"}


def type_cmd(text, settle=1.0):
    for ch in text:
        hmp("sendkey " + KEYMAP.get(ch, ch), 0.04)
        time.sleep(0.03)
    hmp("sendkey ret", settle)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]


def find_accent_bar(path, want, tol=12):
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
        "oom": len(re.findall(r"fiziksel bellek tukendi|frame_alloc basarisiz", t)),
    }


def require(cond, name, detail=""):
    print("  %-34s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")))
    return cond


print("--- Faz 1: kmem acilisi + dinamik bellek testleri ---", flush=True)
type_cmd("runapp /kmem.kapp", settle=2.0)
ok = True
ok &= require(wait_until(lambda: "[M6] start" in serial_text(), 15.0, "kmem baslamadi"), "kmem basladi")
ok &= require(wait_until(lambda: ("[M6] PASS" in serial_text() or "[M6] FAIL" in serial_text()),
                         120.0, "bellek testleri bitmedi"), "testler bitti")
time.sleep(0.5)
hmp("screendump " + D1, 0.8)
loc = find_accent_bar(D1, 518)
print("  pencere aksani:", loc, flush=True)
t = serial_text()
ok &= require(bool(re.search(r"\[M6\] meminfo heap=0x0*[0-9a-fA-F]+ brk=0x0*[0-9a-fA-F]+ limit=0x[0-9a-fA-F]+", t)),
              "meminfo")
ok &= require("[M6] heap initial total=0 blocks=0" in t, "heap sifir baslangic")
m = re.search(r"\[M6\] heap grow total=(\d+) blocks=(\d+) used=(\d+) chunks=(\d+)", t)
ok &= require(m is not None and int(m.group(1)) >= 24 * 65536 and int(m.group(4)) == 24,
              "heap 1.5MB buyume", m.group(0) if m else "")
ok &= require("[M6] heap pattern OK" in t, "heap desen")
ok &= require(re.search(r"\[M6\] heap free used=0 blocks=1", t) is not None, "free/coalescing")
ok &= require(re.search(r"\[M6\] trim returned=\d+ total=0", t) is not None, "brk trim")
ok &= require("[M6] realloc OK size=96000" in t, "realloc")
ok &= require(re.search(r"\[M6\] reuse addr=0x[0-9A-Fa-f]+ reuse=1", t) is not None, "blok reuse")
ok &= require(re.search(r"\[M6\] mmap addr=0x[0-9A-Fa-f]+ size=262144 zero=ok", t) is not None,
              "mmap sifir sayfa")
ok &= require("[M6] mmap pattern OK" in t, "mmap desen")
ok &= require(re.search(r"\[M6\] mmap unmap rc=0", t) is not None, "munmap")
ok &= require(re.search(r"\[M6\] mmap reuse addr=0x[0-9A-Fa-f]+ same=1", t) is not None,
              "mmap adres reuse")
ok &= require("[M6] PASS" in t, "M6 PASS")

print("--- Faz 2: q ile kapanis ---", flush=True)
o, c = stats()["open"], stats()["close"]
hmp("sendkey q", 0.3)
ok &= require(wait_until(lambda: stats()["close"] > c, 8.0, "q kapatmadi"), "q kapatma")
ok &= require(wait_until(lambda: stats()["exit0"] >= 1, 3.0, ""), "kod 0")

print("--- Faz 3: %d kez ac/kapat ---" % RUNS, flush=True)
for i in range(RUNS):
    o, c = stats()["open"], stats()["close"]
    passes = serial_text().count("[M6] PASS")
    type_cmd("runapp /kmem.kapp", settle=0.6)
    ok_o = wait_until(lambda: stats()["open"] > o, 15.0, "%d. acilis yok" % (i + 1))
    ok_p = wait_until(lambda: serial_text().count("[M6] PASS") > passes, 120.0,
                      "%d. PASS yok" % (i + 1))
    hmp("sendkey q", 0.25)
    ok_c = wait_until(lambda: stats()["close"] > c, 12.0, "%d. kapanis yok" % (i + 1))
    ok &= require(ok_o and ok_p and ok_c, "stress %d/%d" % (i + 1, RUNS))

print("--- Faz 4: kpanel/kcanvas/kruntime regresyonu ---", flush=True)
for path in ("/kpanel.kapp", "/kcanvas.kapp", "/kruntime.kapp"):
    o, c = stats()["open"], stats()["close"]
    type_cmd("runapp " + path, settle=2.0)
    ok &= require(wait_until(lambda: stats()["open"] > o, 12.0, path + " acilmadi"), path + " acilis")
    hmp("sendkey q", 0.3)
    ok &= require(wait_until(lambda: stats()["close"] > c, 12.0, path + " kapanmadi"), path + " kapanis")

time.sleep(0.8)
S = stats()
expected = 1 + RUNS + 3
print("\n--- SONUC ---")
print("acilis/kapanis     : %d/%d (beklenen %d)" % (S["open"], S["close"], expected))
print("kod 0 cikis        : %d" % S["exit0"])
print("PANIC / page fault : %d / %d" % (S["panic"], S["pf"]))
print("frame/OOM hatasi   : %d" % S["oom"])
print("dump1              : %d bayt" % (os.path.getsize(D1) if os.path.exists(D1) else 0))

ok &= (S["open"] == expected and S["close"] == expected)
ok &= (S["exit0"] >= expected)
ok &= (S["panic"] == 0 and S["pf"] == 0 and S["oom"] == 0)

print("\nM6 TEST:", "PASS" if ok else "FAIL")

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if ok else 1)
