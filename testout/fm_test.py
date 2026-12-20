#!/usr/bin/env python3
"""filemanager.kapp testi.

Boot eder, fare/klavye ile adim adim komut calistirir, ekran goruntusu alir.
Fare QEMU PS/2 uzerinden *goreli* hareket ettigi icin konum izlenir ve
60 px'lik parcalar halinde gonderilir. Tekerlek QMP input-send-event ile
wheel-up / wheel-down dugme olaylari olarak enjekte edilir (PS/2 surucusu
bunlari 4 baytlik IntelliMouse paketine cevirir).
"""
import json
import os
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "testout")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "fm_serial.log")
MONSOCK = "/tmp/kayaos-fm-mon.sock"
QMPSOCK = "/tmp/kayaos-fm-qmp.sock"
QEMU_LOG = os.path.join(OUT, "fm_qemu.log")

for name in (SERIAL, QEMU_LOG):
    try:
        os.remove(name)
    except FileNotFoundError:
        pass
try:
    os.remove(MONSOCK)
except FileNotFoundError:
    pass
try:
    os.remove(QMPSOCK)
except FileNotFoundError:
    pass

q = subprocess.Popen([
    "qemu-system-i386", "-m", "2048", "-smp", "1",
    "-cdrom", os.path.join(REPO, "build/kayaos.iso"),
    "-display", "none", "-vga", "std",
    "-serial", "file:" + SERIAL,
    "-monitor", "unix:%s,server,nowait" % MONSOCK,
    "-qmp", "unix:%s,server,nowait" % QMPSOCK,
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


def wait_until(pred, timeout=10.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if pred():
            return True
        time.sleep(0.1)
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

qs = None
for _ in range(100):
    try:
        qs = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        qs.connect(QMPSOCK)
        break
    except (FileNotFoundError, ConnectionRefusedError):
        qs = None
        time.sleep(0.1)
if qs is None:
    print("QMP socket yok")
    q.terminate()
    sys.exit(5)

qmp_r = qs.makefile("rb")
qmp_w = qs.makefile("wb")


def qmp_read():
    line = qmp_r.readline()
    if not line:
        return None
    return json.loads(line.decode("utf-8", "replace"))


def qmp_exec(obj):
    qmp_w.write(json.dumps(obj).encode("utf-8") + b"\n")
    qmp_w.flush()
    while True:
        r = qmp_read()
        if r is None:
            return None
        if "return" in r or "error" in r:
            if "error" in r:
                print("QMP error:", r)
            return r


qmp_read()  # QMP greeting
qmp_exec({"execute": "qmp_capabilities"})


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


GX, GY = 512, 384   # boot'ta fare ekranin ortasinda


def move_by(dx, dy):
    global GX, GY
    while dx != 0 or dy != 0:
        # Kucuk adim + bekleme: PS/2 cikis kuyrugu 4 baytlik IntelliMouse
        # paketlerinde 4 paket tutar; hizli 50px'lik yigin paket kaybi
        # yapip ilk tiklamayi bosa dusurebiliyor.
        sx = max(-24, min(24, dx))
        sy = max(-24, min(24, dy))
        hmp("mouse_move %d %d" % (sx, sy), 0.07)
        dx -= sx
        dy -= sy
        GX += sx
        GY += sy
    time.sleep(0.08)


def moveto(x, y):
    move_by(x - GX, y - GY)


def click(x, y, settle=0.35):
    moveto(x, y)
    hmp("mouse_button 1", 0.06)
    move_by(1, 0)
    move_by(-1, 0)
    hmp("mouse_button 0", 0.0)
    time.sleep(settle)


def dclick(x, y, settle=0.5):
    """Cift tik: iki basim arasi ~130 ms (40 ms < dt < 400 ms penceresi)."""
    moveto(x, y)
    hmp("mouse_button 1", 0.07)
    hmp("mouse_button 0", 0.05)
    hmp("mouse_button 1", 0.07)
    hmp("mouse_button 0", 0.0)
    time.sleep(settle)


def wheel(dz, settle=0.3):
    """QMP ile tekerlek: dz>0 yukari, dz<0 asagi (her adim 1 dis)."""
    btn = "wheel-up" if dz > 0 else "wheel-down"
    for _ in range(abs(dz)):
        for down in (True, False):
            qmp_exec({"execute": "input-send-event",
                      "arguments": {"events": [
                          {"type": "btn",
                           "data": {"down": down, "button": btn}}]}})
        time.sleep(0.06)
    time.sleep(settle)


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


def rawshot(name):
    path = os.path.join(OUT, name + ".ppm")
    try:
        os.remove(path)
    except FileNotFoundError:
        pass
    hmp("screendump " + path, 0.0)
    ok = wait_until(lambda: os.path.exists(path) and os.path.getsize(path) > 1000, 8.0)
    if ok:
        last = -1
        for _ in range(40):
            size = os.path.getsize(path)
            if size == last and size > 1000:
                break
            last = size
            time.sleep(0.1)
    return path


def shot(name):
    moveto(1, 1)   # imleci her karede ayni yere park et
    time.sleep(0.15)
    return rawshot(name)


def stats():
    t = serial_text()
    return {
        "kwin_open": t.count("[KWIN] Pencere acildi"),
        "fm_start": t.count("[FILEMANAGER] start"),
        "fm_exit": t.count("[FILEMANAGER] exit"),
        "kapp": t.count("[KAPP] '"),
        "wheel_log": t.count("[KWIN] Tekerlek"),
        "imouse": t.count("[MOUSE] IntelliMouse algilandi"),
        "panic": t.count("PANIC"),
        "pf": t.count("Page Fault") + t.count("CR2"),
    }


steps = sys.argv[1:] if len(sys.argv) > 1 else []
print("steps:", steps)

for st in steps:
    if st.startswith("cmd:"):
        type_cmd(st[4:])
    elif st.startswith("runapp:"):
        type_cmd("runapp " + st[7:])
    elif st.startswith("click:"):
        _, xs, ys = st.split(":")
        click(int(xs), int(ys))
    elif st.startswith("dclick:"):
        _, xs, ys = st.split(":")
        dclick(int(xs), int(ys))
    elif st.startswith("wheel:"):
        wheel(int(st[6:]))
    elif st.startswith("wheelraw:"):
        hmp("mouse_move 0 0 %d" % int(st[9:]), 0.0)
        time.sleep(0.25)
    elif st.startswith("key:"):
        hmp("sendkey " + st[4:], 0.4)
    elif st.startswith("shot:"):
        shot(st[5:])
    elif st.startswith("raw:"):
        rawshot(st[4:])
    elif st.startswith("wait:"):
        time.sleep(float(st[5:]))
    elif st.startswith("move:"):
        _, xs, ys = st.split(":")
        moveto(int(xs), int(ys))
    elif st == "stats":
        print(stats())

print("FINAL STATS:", stats())
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
