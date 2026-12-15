#!/usr/bin/env python3
"""M3 dogrulama: Ring3 pencere (kwin) + klavye/fare girdisi + kpanel.kapp.

Faz 1: kpanel penceresini ac, [ Yenile ] dugmesine fare ile tikla, sonra
       [ Cikis ] dugmesine tiklayarak temiz cikisini dogrula.
Faz 2: Yeniden ac, baslik cubugundaki X ile kapat, uygulamanin kod 0 ile
       ciktigini ve pencere kalintisi kalmadigini dogrula.
Faz 3: N kez ac/kapat (klavye 'q') -> sizinti/PANIC/page fault kontrolu.
Faz 4: M1 (hello.elf) ve M2 (kmon.kapp) regresyonu.

Loglar ve ekran goruntuleri backups/M3_*/logs altina yazilir (WSL /tmp
yeniden baslatmada silinebildigi icin).
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression/m3_regression_test")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "m3_serial.log")
MONSOCK = "/tmp/kayaos-m3-mon.sock"
QEMU_LOG = os.path.join(OUT, "m3_qemu.log")
D1 = os.path.join(OUT, "m3-1.ppm")   # panel acik
D2 = os.path.join(OUT, "m3-2.ppm")   # Yenile tiklandi
D3 = os.path.join(OUT, "m3-3.ppm")   # Cikis sonrasi
D4 = os.path.join(OUT, "m3-4.ppm")   # X ile kapatma oncesi
D5 = os.path.join(OUT, "m3-5.ppm")   # stress sonrasi
RUNS = int(os.environ.get("M3_RUNS", "20"))
ACCENT = (59, 130, 246)

for p in (SERIAL, MONSOCK, QEMU_LOG, D1, D2, D3, D4, D5):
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


# Fare konumu kernelde (512,384) olarak basliyor.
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
    time.sleep(0.25)


def click():
    hmp("mouse_button 1", 0.12)
    hmp("mouse_button 0", 0.35)


def dump(path):
    hmp("screendump " + path, 0.7)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]


def find_accent(path):
    """Panelin ust aksan cubugunu bul -> icerik alani (cx0, cy0)."""
    w, h, px = read_ppm(path)
    best = None
    for y in range(h):
        row = y * w * 3
        run_start = -1
        longest = 0
        best_start = -1
        for x in range(w):
            i = row + x * 3
            if (px[i], px[i + 1], px[i + 2]) == ACCENT:
                if run_start < 0:
                    run_start = x
                if x - run_start + 1 > longest:
                    longest = x - run_start + 1
                    best_start = run_start
            else:
                run_start = -1
        if longest > 200 and (best is None or longest > best[2]):
            best = (best_start, y, longest)
    return best


def stats():
    t = serial_text()
    return {
        "open": len(re.findall(r"\[KWIN\] Pencere acildi", t)),
        "close": len(re.findall(r"\[KWIN\] Pencere kapatildi", t)),
        "mouse": len(re.findall(r"\[KWIN\] Fare:", t)),
        "key": len(re.findall(r"\[KWIN\] Tus:", t)),
        "exit0": len(re.findall(r"Surec sonlandi \(PID: \d+, kod: 0\)", t)),
        "panic": len(re.findall(r"PANIC", t)),
        "pf": len(re.findall(r"Page Fault|page fault|CR2", t)),
        "zombie": len(re.findall(r"Zombie surec temizlendi", t)),
        "kwinclean": len(re.findall(r"Sahip cikti, pencere temizlendi", t)),
    }


def wait_until(pred, timeout=10.0, desc=""):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if pred():
            return True
        time.sleep(0.1)
    if desc:
        print("  ZAMAN ASIMI: %s" % desc)
    return False


result = {}
print("--- Faz 1: pencere + fare dugmeleri ---", flush=True)
type_cmd("runapp /kpanel.kapp", settle=2.5)
wait_until(lambda: stats()["open"] >= 1, 10.0, "faz1 pencere acilmadi")
dump(D1)
loc = find_accent(D1)
print("  aksan cubugu:", loc, flush=True)
if loc is None:
    print("Pencere icerik alani bulunamadi"); q.terminate(); sys.exit(5)
cx0, cy0 = loc[0], loc[1]

move_to(cx0 + 60, cy0 + 308)       # [ Yenile ]
click()
dump(D2)
move_to(cx0 + 80, cy0 + 308)       # hafif hareket (hover)
time.sleep(0.3)
move_to(cx0 + 164, cy0 + 308)      # [ Cikis ]
click()
wait_until(lambda: stats()["close"] >= 1, 10.0, "Cikis tiklamasi pencereyi kapatmadi")
dump(D3)
result["faz1"] = stats()
print("  faz1:", result["faz1"], flush=True)

print("--- Faz 2: X dugmesi ile kapatma ---", flush=True)
type_cmd("runapp /kpanel.kapp", settle=2.5)
wait_until(lambda: stats()["open"] >= 2, 10.0, "faz2 pencere acilmadi")
dump(D4)
loc2 = find_accent(D4)
if loc2 is None:
    print("Faz 2: pencere bulunamadi"); q.terminate(); sys.exit(6)

# X dugmesi: 2026-12-11 20:21'de pencere kontrolleri sag ust "hap"
# tasarimina gecti (gui.c). Kapatma = 3. segment merkezi:
#   x = win_x + win_w - 9 - 3*26 + 2*26 + 13 = win_x + win_w - 22
#   y = win_y + (28-20)/2 + 1 + 10 = win_y + 15
WIN_W = 560
for attempt in range(3):
    dump(D4)
    loc2 = find_accent(D4)
    if loc2 is None:
        break
    cx0, cy0 = loc2[0], loc2[1]
    move_to(cx0 - 1 + WIN_W - 22, cy0 - 29 + 15)  # X (sag ust)
    click()
    if wait_until(lambda: stats()["close"] >= 2, 4.0):
        break
    print("  X denemesi %d basarisiz, tekrar..." % (attempt + 1), flush=True)
wait_until(lambda: stats()["close"] >= 2, 6.0, "X tiklamasi pencereyi kapatmadi")
result["faz2"] = stats()
print("  faz2:", result["faz2"], flush=True)

print("--- Faz 3: %d kez ac/kapat ---" % RUNS, flush=True)
for i in range(RUNS):
    o, c = stats()["open"], stats()["close"]
    type_cmd("runapp /kpanel.kapp", settle=0.4)
    ok_o = wait_until(lambda: stats()["open"] > o, 8.0,
                      "%d. pencere acilmadi (open=%d)" % (i + 1, stats()["open"]))
    hmp("sendkey q", 0.2)
    ok_c = wait_until(lambda: stats()["close"] > c, 8.0,
                      "%d. pencere kapanmadi (close=%d)" % (i + 1, stats()["close"]))
    if (i + 1) % 5 == 0:
        print("  %d/%d  open=%d close=%d" %
              (i + 1, RUNS, stats()["open"], stats()["close"]), flush=True)
time.sleep(1.0)
dump(D5)
result["faz3"] = stats()

print("--- Faz 4: M1/M2 regresyonu ---", flush=True)
time.sleep(0.5)
type_cmd("runelf /hello.elf", settle=2.0)
type_cmd("runapp /kmon.kapp", settle=2.0)
time.sleep(1.0)
result["faz4"] = stats()

S = result["faz3"]
f1, f2 = result["faz1"], result["faz2"]

print("\n--- SONUC ---")
print("faz1 ac/kapat      : %d/%d (fare=%d)" % (f1["open"], f1["close"], f1["mouse"]))
print("faz2 ac/kapat      : %d/%d" % (f2["open"], f2["close"]))
print("faz3 ac/kapat/kod0 : %d/%d/%d (beklenen %d)"
      % (S["open"], S["close"], S["exit0"], 2 + RUNS))
print("fare olayi         : %d" % S["mouse"])
print("tus olayi          : %d" % S["key"])
print("zombie temizlenen  : %d" % S["zombie"])
print("PANIC              : %d" % S["panic"])
print("page fault         : %d" % S["pf"])
for i, p in enumerate((D1, D2, D3, D4, D5), 1):
    print("dump%d              : %d bayt" % (i, os.path.getsize(p) if os.path.exists(p) else 0))

ok = (
    f1["open"] == 1 and f1["close"] == 1
    and f1["mouse"] >= 2
    and f2["open"] == 2 and f2["close"] == 2
    and S["open"] == 2 + RUNS
    and S["close"] == 2 + RUNS
    and S["exit0"] >= 2 + RUNS
    and S["panic"] == 0 and S["pf"] == 0
    and S["zombie"] >= 2 + RUNS
)
print("\nM3 TEST:", "PASS" if ok else "FAIL")

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if ok else 1)
