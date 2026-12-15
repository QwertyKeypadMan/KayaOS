#!/usr/bin/env python3
"""M7 kabul testi -- demand paging + guard page + paylasimli bellek.

Kapsam:
  - brk ve anonim mmap sayfalarinda demand paging (VMA hemen, sayfa tembel)
  - guard page ihlalinin sureci -11 ile oldurmesi (PANIC yok)
  - gecersiz kullanici erisiminin sureci oldurmesi
  - adlandirilmis shm: create/map/verify/unmap/destroy
  - surecler arasi shm: ebeveyn yazar, cocuk dogrular, isaret koyar
  - q ile kapanis, 5x stres, M3/M4/M5/M6 regresyonu
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression/m7_regression_test")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "m7_serial.log")
MONSOCK = "/tmp/kayaos-m7-mon.sock"
QEMU_LOG = os.path.join(OUT, "m7_qemu.log")
D1 = os.path.join(OUT, "m7-1.ppm")
RUNS = int(os.environ.get("M7_RUNS", "5"))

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
        print("  ZAMAN ASIMI: %s" % desc)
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


KEYMAP = {" ": "spc", "/": "slash", ".": "dot", "-": "minus", "=": "equal"}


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
        "kill11": len(re.findall(r"Surec sonlandi \(PID: \d+, kod: -11\)", t)),
        "panic": len(re.findall(r"PANIC", t)),
        "pf": len(re.findall(r"Page Fault|page fault|CR2", t)),
        "oom": len(re.findall(r"fiziksel bellek tukendi|frame_alloc basarisiz", t)),
    }


def require(cond, name, detail=""):
    print("  %-36s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")))
    return cond


ok = True

print("--- Faz 1: kshm acilisi + M7 testleri ---", flush=True)
type_cmd("runapp /kshm.kapp", settle=2.0)
ok &= require(wait_until(lambda: "[M7] start" in serial_text(), 15.0, "kshm baslamadi"),
              "kshm basladi")
ok &= require(wait_until(lambda: ("[M7] PASS" in serial_text() or "[M7] FAIL" in serial_text()),
                         180.0, "M7 testleri bitmedi"), "testler bitti")
time.sleep(0.5)
hmp("screendump " + D1, 0.8)
loc = find_bar(D1, 538)
print("  pencere aksani:", loc, flush=True)

t = serial_text()
ok &= require(re.search(r"\[m7\] heap=0x[0-9a-f]+ brk=0x[0-9a-f]+ limit=0xfebf000 guard=0xfebf000", t.lower()) is not None,
              "heap limit == guard")
ok &= require(re.search(r"\[M7\] brk demand pages=(\d+) faults=(\d+)", t) is not None and
              int(re.search(r"\[M7\] brk demand pages=(\d+)", t).group(1)) >= 64,
              "brk demand paging")
ok &= require(re.search(r"\[M7\] mmap demand pages=(\d+) faults=(\d+)", t) is not None and
              int(re.search(r"\[M7\] mmap demand pages=(\d+)", t).group(1)) >= 64,
              "mmap demand paging")
ok &= require("[M7] shm local OK" in t, "shm local")
ok &= require(re.search(r"\[M7-CHILD\] shm id=\d+ addr=0x[0-9A-Fa-f]+ verify=ok", t) is not None,
              "cocuk shm dogrulama")
ok &= require(re.search(r"\[m7\] child shm code=0 marker=0x0*5a", t.lower()) is not None,
              "shm cross-process")
ok &= require("[M7] shm cross-process OK" in t, "shm paylasim")
ok &= require(re.search(r"\[M7\] guard page ihlali @ 0x0FEBF000", t) is not None,
              "guard page fault")
ok &= require(re.search(r"\[M7\] guard child code=-11", t) is not None, "guard kill -11")
ok &= require(re.search(r"\[M7\] gecersiz kullanici erisimi @ 0x30000000", t) is not None,
              "gecersiz erisim fault")
ok &= require(re.search(r"\[M7\] invalid access child code=-11", t) is not None,
              "gecersiz erisim kill -11")
ok &= require("[M7] PASS" in t, "M7 PASS")
ok &= require(loc is not None, "pencere aksani (538px)")

print("--- Faz 2: q ile kapanis ---", flush=True)
c = stats()["close"]
hmp("sendkey q", 0.3)
ok &= require(wait_until(lambda: stats()["close"] > c, 8.0, "q kapatmadi"), "q kapatma")
ok &= require(wait_until(lambda: stats()["exit0"] >= 1, 3.0, ""), "kod 0")

print("--- Faz 3: %d kez ac/kapat (tam M7 kosusu) ---" % RUNS, flush=True)
for i in range(RUNS):
    o, c = stats()["open"], stats()["close"]
    passes = serial_text().count("[M7] PASS")
    type_cmd("runapp /kshm.kapp", settle=0.6)
    ok_o = wait_until(lambda: stats()["open"] > o, 15.0, "%d. acilis yok" % (i + 1))
    ok_p = wait_until(lambda: serial_text().count("[M7] PASS") > passes, 180.0,
                      "%d. PASS yok" % (i + 1))
    hmp("sendkey q", 0.25)
    ok_c = wait_until(lambda: stats()["close"] > c, 12.0, "%d. kapanis yok" % (i + 1))
    ok &= require(ok_o and ok_p and ok_c, "stress %d/%d" % (i + 1, RUNS))

print("--- Faz 4: kpanel/kcanvas/kmem/kruntime regresyonu ---", flush=True)
for path, marker in (("/kpanel.kapp", None),
                     ("/kcanvas.kapp", None),
                     ("/kmem.kapp", "[M6] PASS"),
                     ("/kruntime.kapp", None)):
    o, c = stats()["open"], stats()["close"]
    before = serial_text().count(marker) if marker else 0
    type_cmd("runapp " + path, settle=2.0)
    ok_o = wait_until(lambda: stats()["open"] > o, 12.0, path + " acilmadi")
    ok_m = True
    if marker:
        ok_m = wait_until(lambda: serial_text().count(marker) > before, 120.0,
                          path + " marker yok")
    hmp("sendkey q", 0.3)
    ok_c = wait_until(lambda: stats()["close"] > c, 12.0, path + " kapanmadi")
    ok &= require(ok_o and ok_m and ok_c, path)

time.sleep(0.8)
S = stats()
expected = 1 + RUNS + 4
print("\n--- SONUC ---")
print("acilis/kapanis     : %d/%d (beklenen %d)" % (S["open"], S["close"], expected))
print("kod 0 cikis        : %d" % S["exit0"])
print("kod -11 kill       : %d (guard + gecersiz erisim)" % S["kill11"])
print("PANIC / page fault : %d / %d" % (S["panic"], S["pf"]))
print("frame/OOM hatasi   : %d" % S["oom"])
print("dump1              : %d bayt" % (os.path.getsize(D1) if os.path.exists(D1) else 0))

ok &= (S["open"] == expected and S["close"] == expected)
ok &= (S["exit0"] >= expected)
ok &= (S["kill11"] >= 2 * (1 + RUNS))
ok &= (S["panic"] == 0 and S["pf"] == 0 and S["oom"] == 0)

print("\nM7 TEST:", "PASS" if ok else "FAIL")

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if ok else 1)
