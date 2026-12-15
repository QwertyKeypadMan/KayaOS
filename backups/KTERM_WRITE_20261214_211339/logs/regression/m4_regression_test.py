#!/usr/bin/env python3
"""M4 dogrulama: piksel canvas API (kaya_canvas_*) + FreeType cizimi.

Faz 1: kcanvas.kapp acilir, animasyon bir sure calisir, ekran goruntusu alinir.
Faz 2: canvas icerik alanina sol tik -> [KWIN] Fare olayi + sari isaret halkasi.
Faz 3: q ile kapanis (kod 0).
Faz 4: 10 kez ac/kapat (canvas tampon yeniden kullanimi, sizinti/PANIC yok).
Faz 5: kpanel regresyonu (M3 hala acilip kapaniyor).
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression/m4_regression_test")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "m4_serial.log")
MONSOCK = "/tmp/kayaos-m4-mon.sock"
QEMU_LOG = os.path.join(OUT, "m4_qemu.log")
D1 = os.path.join(OUT, "m4-1.ppm")
D2 = os.path.join(OUT, "m4-2.ppm")
D3 = os.path.join(OUT, "m4-3.ppm")
RUNS = int(os.environ.get("M4_RUNS", "10"))

CANVAS_TOP = (27, 36, 56)      # 0x1B2438 (canvas 0. satir = izgara cizgisi)
CYAN = (34, 211, 238)          # 0x22D3EE
PINK = (244, 114, 182)         # 0xF472B6
YELLOW = (251, 191, 36)        # 0xFBBF24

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
        return open(SERIAL, "rb").read().decode("utf-8", "replace")
    except FileNotFoundError:
        return ""


def count(pat):
    return len(re.findall(pat, serial_text()))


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
    time.sleep(0.25)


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


def find_canvas_top(path):
    """Canvas'in 0. satirini (izgara 0x1B2438) bul -> (x0, y0, uzunluk)."""
    w, h, px = read_ppm(path)
    t = CANVAS_TOP
    best = None
    for y in range(h):
        run = 0
        start = 0
        for x in range(w):
            i = (y * w + x) * 3
            if (px[i], px[i + 1], px[i + 2]) == t:
                if run == 0:
                    start = x
                run += 1
                if run > 400 and (best is None or run > best[2]):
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
        "mouse": len(re.findall(r"\[KWIN\] Fare:", t)),
        "key": len(re.findall(r"\[KWIN\] Tus:", t)),
        "exit0": len(re.findall(r"Surec sonlandi \(PID: \d+, kod: 0\)", t)),
        "panic": len(re.findall(r"PANIC", t)),
        "pf": len(re.findall(r"Page Fault|page fault|CR2", t)),
        "zombie": len(re.findall(r"Zombie surec temizlendi", t)),
    }


print("--- Faz 1: kcanvas acilis + animasyon ---", flush=True)
type_cmd("runapp /kcanvas.kapp", settle=2.5)
wait_until(lambda: stats()["open"] >= 1, 10.0, "kcanvas penceresi acilmadi")
time.sleep(1.2)
dump(D1)
loc = find_canvas_top(D1)
print("  canvas ust satiri:", loc, flush=True)
if loc is None:
    print("Canvas bulunamadi"); q.terminate(); sys.exit(5)
x0, y0 = loc[0], loc[1]
cyan = color_count(D1, CYAN)
pink = color_count(D1, PINK)
print("  cyan px=%d pink px=%d" % (cyan, pink), flush=True)
result = {"faz1": stats()}

print("--- Faz 2: canvas icine sol tik ---", flush=True)
move_to(x0 + 200, y0 + 200)
click()
ok_mouse = wait_until(lambda: stats()["mouse"] >= 1, 5.0, "fare olayi gelmedi")
time.sleep(0.6)
dump(D2)
yellow = color_count(D2, YELLOW)
print("  fare olayi=%s sari px=%d" % (ok_mouse, yellow), flush=True)

print("--- Faz 3: q ile kapanis ---", flush=True)
hmp("sendkey q", 0.3)
ok_close = wait_until(lambda: stats()["close"] >= 1, 8.0, "q pencereyi kapatmadi")
time.sleep(0.5)
dump(D3)
result["faz3"] = stats()

print("--- Faz 4: %d kez ac/kapat ---" % RUNS, flush=True)
for i in range(RUNS):
    o, c = stats()["open"], stats()["close"]
    type_cmd("runapp /kcanvas.kapp", settle=0.5)
    ok_o = wait_until(lambda: stats()["open"] > o, 8.0, "%d. acilis yok" % (i + 1))
    hmp("sendkey q", 0.25)
    ok_c = wait_until(lambda: stats()["close"] > c, 8.0, "%d. kapanis yok" % (i + 1))
    if (i + 1) % 5 == 0:
        print("  %d/%d open=%d close=%d" % (i + 1, RUNS,
                                            stats()["open"], stats()["close"]), flush=True)
time.sleep(1.0)

print("--- Faz 5: kpanel regresyonu ---", flush=True)
type_cmd("runapp /kpanel.kapp", settle=2.0)
wait_until(lambda: stats()["open"] >= RUNS + 2, 8.0, "kpanel acilmadi")
hmp("sendkey q", 0.3)
wait_until(lambda: stats()["close"] >= RUNS + 2, 8.0, "kpanel kapanmadi")
time.sleep(0.5)

S = stats()
f1 = result["faz1"]
print("\n--- SONUC ---")
print("ilk acilis/kapanis : %d/%d" % (f1["open"], f1["close"]))
print("fare olayi         : %d" % S["mouse"])
print("toplam ac/kapat    : %d/%d (beklenen %d)" % (S["open"], S["close"], RUNS + 2))
print("kod 0 cikis        : %d" % S["exit0"])
print("zombie temizlenen  : %d" % S["zombie"])
print("PANIC / page fault : %d / %d" % (S["panic"], S["pf"]))
print("canvas cyan/pink   : %d / %d" % (cyan, pink))
print("tik isareti sari   : %d" % yellow)
for i, p in enumerate((D1, D2, D3), 1):
    print("dump%d              : %d bayt" % (i, os.path.getsize(p) if os.path.exists(p) else 0))

ok = (
    f1["open"] == 1
    and f1["close"] == 0
    and S["mouse"] >= 1
    and S["open"] == RUNS + 2
    and S["close"] == RUNS + 2
    and S["exit0"] >= RUNS + 2
    and S["panic"] == 0 and S["pf"] == 0
    and cyan > 200 and pink > 200
    and yellow > 50
)
print("\nM4 TEST:", "PASS" if ok else "FAIL")

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if ok else 1)
