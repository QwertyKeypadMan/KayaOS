#!/usr/bin/env python3
"""kterm.kapp reboot/halt testi.

- halt: cekirdek panic ekrani + "Kullanici istegi ile sistem durduruldu."
- reboot: QEMU -no-reboot ile kapanir (0x64/0xFE reset).
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_FULL_20261214_214500/power")
os.makedirs(OUT, exist_ok=True)


def serial_text(path):
    try:
        with open(path, "rb") as f:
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


KEYMAP = {" ": "spc", "/": "slash", ".": "dot", "-": "minus"}


def key_for(ch):
    if "A" <= ch <= "Z":
        return "shift-" + ch.lower()
    return KEYMAP.get(ch, ch)


class VM:
    def __init__(self, tag):
        self.tag = tag
        self.serial = os.path.join(OUT, tag + "_serial.log")
        self.mon = "/tmp/kayaos-kterm-power-%s.sock" % tag
        self.qlog = os.path.join(OUT, tag + "_qemu.log")
        for p in (self.serial, self.mon, self.qlog):
            try:
                os.remove(p)
            except FileNotFoundError:
                pass
        self.q = subprocess.Popen([
            "qemu-system-i386", "-m", "2048", "-smp", "1",
            "-cdrom", os.path.join(REPO, "build/kayaos.iso"),
            "-display", "none", "-vga", "std",
            "-serial", "file:" + self.serial,
            "-monitor", "unix:%s,server,nowait" % self.mon,
            "-audiodev", "id=snd0,driver=none", "-device", "AC97,audiodev=snd0",
            "-no-reboot",
        ], stdout=open(self.qlog, "wb"), stderr=subprocess.STDOUT, cwd=REPO)
        self.ms = None

    def text(self):
        return serial_text(self.serial)

    def boot(self):
        deadline = time.time() + 240
        while time.time() < deadline:
            if "[GUI] Dock hazir" in self.text():
                break
            if self.q.poll() is not None:
                raise RuntimeError("QEMU erken kapandi")
            time.sleep(0.5)
        else:
            raise RuntimeError("boot marker yok")
        for _ in range(100):
            try:
                self.ms = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.ms.connect(self.mon)
                return
            except (FileNotFoundError, ConnectionRefusedError):
                self.ms = None
                time.sleep(0.1)
        raise RuntimeError("monitor yok")

    def hmp(self, line, wait=0.05):
        self.ms.sendall((line + "\n").encode("ascii"))
        time.sleep(wait)
        try:
            self.ms.setblocking(False)
            self.ms.recv(65536)
        except Exception:
            pass
        finally:
            self.ms.setblocking(True)

    def type_cmd(self, text, settle=1.2):
        for ch in text:
            self.hmp("sendkey " + key_for(ch), 0.04)
            time.sleep(0.025)
        self.hmp("sendkey ret", settle)

    def shot(self, name):
        path = os.path.join(OUT, name + ".ppm")
        try:
            os.remove(path)
        except FileNotFoundError:
            pass
        self.hmp("screendump " + path, 0.8)
        wait_until(lambda: os.path.exists(path) and os.path.getsize(path) > 1000, 8.0)
        return path

    def close(self):
        self.q.terminate()
        try:
            self.q.wait(timeout=5)
        except Exception:
            self.q.kill()


ok = True


def require(cond, name, detail=""):
    global ok
    print("  %-50s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")), flush=True)
    if not cond:
        ok = False
    return cond


def ppm_pixel(path, x, y):
    with open(path, "rb") as f:
        assert f.readline().strip() == b"P6"
        line = f.readline()
        while line.startswith(b"#"):
            line = f.readline()
        w, h = map(int, line.split())
        f.readline()
        data = f.read()
    off = (y * w + x) * 3
    return tuple(data[off:off + 3])


print("--- halt testi ---", flush=True)
vm = VM("halt")
try:
    vm.boot()
    vm.type_cmd("runapp /kterm.kapp", settle=1.6)
    require(wait_until(lambda: "[KTERM] start" in vm.text(), 20.0), "kterm.kapp acildi")
    vm.type_cmd("halt", settle=1.5)
    require(wait_until(lambda: "[KCOMPAT] halt istegi" in vm.text(), 10.0),
            "halt syscall'u gonderildi")
    shot = vm.shot("halt_screen")
    time.sleep(0.5)
    corner = ppm_pixel(shot, 10, 10)
    require(corner == (160, 0, 0), "panic ekrani tam ekran kirmizi", str(corner))
    require("halt reddedildi" not in vm.text(), "halt reddedilmedi")
finally:
    vm.close()

print("--- reboot testi ---", flush=True)
vm = VM("reboot")
try:
    vm.boot()
    vm.type_cmd("runapp /kterm.kapp", settle=1.6)
    require(wait_until(lambda: "[KTERM] start" in vm.text(), 20.0), "kterm.kapp acildi")
    vm.type_cmd("reboot", settle=1.5)
    require(wait_until(lambda: vm.q.poll() is not None, 15.0), "reboot sonrasi QEMU kapandi")
finally:
    vm.close()

print("SONUC:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
