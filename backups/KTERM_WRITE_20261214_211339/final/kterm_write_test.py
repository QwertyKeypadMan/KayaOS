#!/usr/bin/env python3
"""kterm.kapp M8 -- RAMFS yazma komutlari testi.

Kapsam:
  - touch / write / append / cat (truncate + append + bosluklu metin)
  - mkdir / rm (basari, zaten var, dolu dizin, kok, olmayan hedef)
  - cd / pwd / .. ile alt dizinlerde islem
  - uygulama yeniden acildiginda RAMFS kaliciligi
  - PANIC / page fault yok
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs")
os.makedirs(OUT, exist_ok=True)

SERIAL = os.path.join(OUT, "kterm_write_serial.log")
MONSOCK = "/tmp/kayaos-kterm-write-mon.sock"
QEMU_LOG = os.path.join(OUT, "kterm_write_qemu.log")
D1 = os.path.join(OUT, "kterm_write-1.ppm")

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
        "touch": len(re.findall(r"\[KTERM\] file=\S+ size=\d+ mode=touch", t)),
        "write": len(re.findall(r"\[KTERM\] file=\S+ size=\d+ mode=write", t)),
        "append": len(re.findall(r"\[KTERM\] file=\S+ size=\d+ mode=append", t)),
        "mkdir": len(re.findall(r"\[KTERM\] mkdir path=\S+ rc=-?\d+", t)),
        "rm": len(re.findall(r"\[KTERM\] rm path=\S+ rc=-?\d+ gone=\d", t)),
        "cwd": len(re.findall(r"\[KTERM\] cwd=", t)),
    }


def last_cmd(name):
    t = serial_text()
    found = re.findall(r"\[KTERM\] cmd=%s out=(-?\d+) rc=(-?\d+) total=(\d+)" % re.escape(name), t)
    if not found:
        return None
    out, rc, total = found[-1]
    return int(out), int(rc), int(total)


def cmd_count(name):
    t = serial_text()
    return len(re.findall(r"\[KTERM\] cmd=%s out=-?\d+ rc=-?\d+ total=\d+" % re.escape(name), t))


def run_and_wait(text, name, count_before, timeout=8.0, settle=0.8):
    type_cmd(text, settle=settle)
    return wait_until(lambda: cmd_count(name) > count_before, timeout, "komut yok: " + text)


def wait_file_log(kind, size, path, timeout=8.0):
    pat = re.compile(r"\[KTERM\] file=%s size=%d mode=%s" % (re.escape(path), size, kind))
    return wait_until(lambda: pat.search(serial_text()) is not None, timeout,
                      "dosya logu yok: %s %s %d" % (kind, path, size))


def wait_mkdir(path, rc_neg, timeout=8.0):
    if rc_neg:
        pat = re.compile(r"\[KTERM\] mkdir path=%s rc=-\d+" % re.escape(path))
    else:
        pat = re.compile(r"\[KTERM\] mkdir path=%s rc=0\b" % re.escape(path))
    return wait_until(lambda: pat.search(serial_text()) is not None, timeout,
                      "mkdir logu yok: %s neg=%s" % (path, rc_neg))


def wait_rm(path, rc_neg, gone, timeout=8.0):
    if rc_neg:
        pat = re.compile(r"\[KTERM\] rm path=%s rc=-\d+ gone=%d" % (re.escape(path), gone))
    else:
        pat = re.compile(r"\[KTERM\] rm path=%s rc=0 gone=%d" % (re.escape(path), gone))
    return wait_until(lambda: pat.search(serial_text()) is not None, timeout,
                      "rm logu yok: %s neg=%s gone=%s" % (path, rc_neg, gone))


def require(cond, name, detail=""):
    print("  %-42s %s" % (name, "OK" if cond else "FAIL" + (" -- " + detail if detail else "")), flush=True)
    return cond


ok = True
DATA = "/Userspace/Data"

print("--- Faz 1: kterm.kapp acilisi ---", flush=True)
t0 = serial_text().count("[KTERM] READY")
type_cmd("runapp /kterm.kapp", settle=1.5)
ok &= require(wait_until(lambda: serial_text().count("[KTERM] READY") > t0, 20.0, "kterm baslamadi"),
              "kterm.kapp acildi")
time.sleep(0.5)
hmp("screendump " + D1, 0.8)
ok &= require(os.path.exists(D1) and os.path.getsize(D1) > 1000, "screendump alindi")

print("--- Faz 2: touch / write / append / cat ---", flush=True)
n = cmd_count("help")
ok &= require(run_and_wait("help", "help", n), "help")
r = last_cmd("help")
ok &= require(r is not None and r[0] >= 12 and r[1] == 0, "help yeni komutlari listeliyor")

type_cmd("cd /Userspace/Data")
ok &= require(wait_until(lambda: "[KTERM] cwd=" + DATA in serial_text(), 8.0, "cd yok"), "cd /Userspace/Data")

file1 = DATA + "/notlar.txt"

t1 = stats()["touch"]
n = cmd_count("touch")
ok &= require(run_and_wait("touch notlar.txt", "touch", n), "touch notlar.txt")
ok &= require(wait_file_log("touch", 0, file1), "touch size=0")
r = last_cmd("touch")
ok &= require(r is not None and r[1] == 0, "touch rc=0")

n = cmd_count("write")
ok &= require(run_and_wait("write notlar.txt merhaba", "write", n), "write notlar.txt merhaba")
ok &= require(wait_file_log("write", 7, file1), "write size=7 (merhaba)")
r = last_cmd("write")
ok &= require(r is not None and r[1] == 0, "write rc=0")

n = cmd_count("append")
ok &= require(run_and_wait("append notlar.txt dunya", "append", n), "append notlar.txt dunya")
ok &= require(wait_file_log("append", 12, file1), "append size=12 (merhaba+dunya)")
r = last_cmd("append")
ok &= require(r is not None and r[1] == 0, "append rc=0")

n = cmd_count("cat")
ok &= require(run_and_wait("cat notlar.txt", "cat", n), "cat notlar.txt (yazma sonrasi)")
r = last_cmd("cat")
ok &= require(r is not None and r[0] >= 1 and r[1] == 0, "cat icerik okudu")

n = cmd_count("write")
ok &= require(run_and_wait("write notlar.txt iki kelime", "write", n), "write notlar.txt iki kelime")
ok &= require(wait_file_log("write", 10, file1), "write size=10 (truncate + bosluk)")
r = last_cmd("write")
ok &= require(r is not None and r[1] == 0, "write tekrar rc=0")

t_before = stats()["touch"]
n = cmd_count("touch")
ok &= require(run_and_wait("touch notlar.txt", "touch", n), "touch mevcut dosya")
ok &= require(wait_file_log("touch", 10, file1), "touch mevcut boyutu korudu (size=10)")
r = last_cmd("touch")
ok &= require(r is not None and r[1] == 0, "touch mevcut rc=0")

n = cmd_count("touch")
type_cmd("touch", settle=0.7)
ok &= require(wait_until(lambda: cmd_count("touch") > n, 8.0, "touch kullanim yok"), "touch argumansiz")
r = last_cmd("touch")
ok &= require(r is not None and r[1] == -1, "touch argumansiz rc=-1")

print("--- Faz 3: mkdir / cd / alt dizin ---", flush=True)
dir1 = DATA + "/testdir"
n = cmd_count("mkdir")
ok &= require(run_and_wait("mkdir testdir", "mkdir", n), "mkdir testdir")
ok &= require(wait_mkdir(dir1, False), "mkdir testdir rc=0")
r = last_cmd("mkdir")
ok &= require(r is not None and r[1] == 0, "mkdir rc=0")

n = cmd_count("mkdir")
ok &= require(run_and_wait("mkdir testdir", "mkdir", n), "mkdir testdir (tekrar)")
ok &= require(wait_mkdir(dir1, True), "mkdir mevcut rc<0")
r = last_cmd("mkdir")
ok &= require(r is not None and r[1] == -1, "mkdir mevcut rc=-1")

n = cmd_count("touch")
type_cmd("touch testdir", settle=0.7)
ok &= require(wait_until(lambda: cmd_count("touch") > n, 8.0, "touch dizin yok"), "touch dizin hedefi")
r = last_cmd("touch")
ok &= require(r is not None and r[1] == -1, "touch dizin rc=-1")

type_cmd("cd testdir")
ok &= require(wait_until(lambda: "[KTERM] cwd=" + dir1 in serial_text(), 8.0, "cd testdir yok"), "cd testdir")

n = cmd_count("touch")
ok &= require(run_and_wait("touch ic.txt", "touch", n), "touch ic.txt (alt dizin)")
ok &= require(wait_file_log("touch", 0, dir1 + "/ic.txt"), "alt dizin touch size=0")

n = cmd_count("write")
ok &= require(run_and_wait("write ic.txt abc", "write", n), "write ic.txt abc")
ok &= require(wait_file_log("write", 3, dir1 + "/ic.txt"), "alt dizin write size=3")

type_cmd("cd ..")
ok &= require(wait_until(lambda: "[KTERM] cwd=" + DATA in serial_text(), 8.0, "cd .. yok"), "cd ..")

n = cmd_count("pwd")
ok &= require(run_and_wait("pwd", "pwd", n), "pwd")
r = last_cmd("pwd")
ok &= require(r is not None and r[0] == 1 and r[1] == 0, "pwd cikti")

n = cmd_count("mkdir")
ok &= require(run_and_wait("mkdir testdir/alt", "mkdir", n), "mkdir testdir/alt")
ok &= require(wait_mkdir(dir1 + "/alt", False), "mkdir alt rc=0")

print("--- Faz 4: rm ve hata durumlari ---", flush=True)
n = cmd_count("rm")
ok &= require(run_and_wait("rm testdir", "rm", n), "rm dolu dizin")
ok &= require(wait_rm(dir1, True, 0), "rm dolu dizin rc<0 gone=0")
r = last_cmd("rm")
ok &= require(r is not None and r[1] == -1, "rm dolu dizin rc=-1")

n = cmd_count("rm")
ok &= require(run_and_wait("rm testdir/ic.txt", "rm", n), "rm testdir/ic.txt")
ok &= require(wait_rm(dir1 + "/ic.txt", False, 1), "rm ic.txt rc=0 gone=1")
r = last_cmd("rm")
ok &= require(r is not None and r[1] == 0, "rm ic.txt rc=0")

n = cmd_count("rm")
ok &= require(run_and_wait("rm testdir/alt", "rm", n), "rm testdir/alt")
ok &= require(wait_rm(dir1 + "/alt", False, 1), "rm alt rc=0 gone=1")

n = cmd_count("rm")
ok &= require(run_and_wait("rm testdir", "rm", n), "rm bos dizin")
ok &= require(wait_rm(dir1, False, 1), "rm bos dizin rc=0 gone=1")
r = last_cmd("rm")
ok &= require(r is not None and r[1] == 0, "rm bos dizin rc=0")

n = cmd_count("rm")
ok &= require(run_and_wait("rm notlar.txt", "rm", n), "rm notlar.txt")
ok &= require(wait_rm(file1, False, 1), "rm notlar.txt rc=0 gone=1")
r = last_cmd("rm")
ok &= require(r is not None and r[1] == 0, "rm dosya rc=0")

n = cmd_count("rm")
ok &= require(run_and_wait("rm notlar.txt", "rm", n), "rm olmayan dosya")
ok &= require(wait_rm(file1, True, 1), "rm olmayan rc<0 gone=1")
r = last_cmd("rm")
ok &= require(r is not None and r[1] == -1, "rm olmayan rc=-1")

n = cmd_count("mkdir")
ok &= require(run_and_wait("mkdir yok/alt", "mkdir", n), "mkdir olmayan ebeveyn")
ok &= require(wait_mkdir(DATA + "/yok/alt", True), "mkdir olmayan ebeveyn rc<0")
r = last_cmd("mkdir")
ok &= require(r is not None and r[1] == -1, "mkdir olmayan ebeveyn rc=-1")

n = cmd_count("mkdir")
ok &= require(run_and_wait("mkdir /", "mkdir", n), "mkdir / (kok)")
ok &= require(wait_mkdir("/", True), "mkdir kok rc<0")
r = last_cmd("mkdir")
ok &= require(r is not None and r[1] == -1, "mkdir kok rc=-1")

rm_logs = stats()["rm"]
n = cmd_count("rm")
ok &= require(run_and_wait("rm /", "rm", n), "rm / (kok)")
r = last_cmd("rm")
ok &= require(r is not None and r[1] == -1, "rm kok rc=-1")
ok &= require(stats()["rm"] == rm_logs, "rm kok icin RAMFS cagrisi yok")

n = cmd_count("ls")
ok &= require(run_and_wait("ls", "ls", n), "ls (silme sonrasi)")
r = last_cmd("ls")
ok &= require(r is not None and r[1] == 0, "ls rc=0")

print("--- Faz 5: yeniden acilis ve RAMFS kaliciligi ---", flush=True)
persist = DATA + "/kalici.txt"
n = cmd_count("touch")
ok &= require(run_and_wait("touch kalici.txt", "touch", n), "touch kalici.txt")
n = cmd_count("write")
ok &= require(run_and_wait("write kalici.txt kalici", "write", n), "write kalici.txt kalici")
ok &= require(wait_file_log("write", 6, persist), "kalici.txt size=6")

e = stats()["exit"]
c = stats()["close"]
type_cmd("exit", settle=0.6)
ok &= require(wait_until(lambda: stats()["exit"] > e, 10.0, "exit yok"), "exit komutu")
ok &= require(wait_until(lambda: stats()["close"] > c, 10.0, "pencere kapanmadi"), "pencere kapandi")
ok &= require(wait_until(lambda: stats()["exit0"] >= 1, 5.0, "kod 0 yok"), "cikis kodu 0")

ready = stats()["ready"]
cwd_before = stats()["cwd"]
type_cmd("runapp /kterm.kapp", settle=1.5)
ok &= require(wait_until(lambda: stats()["ready"] > ready, 20.0, "ikinci acilis yok"), "kterm yeniden acildi")
type_cmd("cd /Userspace/Data")
ok &= require(wait_until(lambda: stats()["cwd"] > cwd_before, 8.0, "ikinci cd yok"),
              "ikinci cd /Userspace/Data")
n = cmd_count("cat")
ok &= require(run_and_wait("cat kalici.txt", "cat", n), "cat kalici.txt (yeniden acilis)")
r = last_cmd("cat")
ok &= require(r is not None and r[0] >= 1 and r[1] == 0, "RAMFS icerigi kalici")

n = cmd_count("rm")
ok &= require(run_and_wait("rm kalici.txt", "rm", n), "rm kalici.txt")
ok &= require(wait_rm(persist, False, 1), "kalici.txt silindi")

e = stats()["exit"]
c = stats()["close"]
type_cmd("exit", settle=0.6)
ok &= require(wait_until(lambda: stats()["exit"] > e, 10.0, "ikinci exit yok"), "ikinci exit")
ok &= require(wait_until(lambda: stats()["close"] > c, 10.0, "ikinci kapanis yok"), "ikinci pencere kapandi")
ok &= require(wait_until(lambda: stats()["exit0"] >= 2, 5.0, "ikinci kod 0 yok"), "ikinci cikis kodu 0")

time.sleep(0.8)
S = stats()
print("\n--- SONUC ---")
print("acilis/kapanis     : %d/%d" % (S["open"], S["close"]))
print("kterm READY/exit   : %d/%d" % (S["ready"], S["exit"]))
print("kod 0 cikis        : %d" % S["exit0"])
print("touch/write/append : %d/%d/%d" % (S["touch"], S["write"], S["append"]))
print("mkdir/rm loglari   : %d/%d" % (S["mkdir"], S["rm"]))
print("PANIC / page fault : %d / %d" % (S["panic"], S["pf"]))

ok &= (S["panic"] == 0 and S["pf"] == 0)
ok &= (S["touch"] >= 4 and S["write"] >= 4 and S["append"] >= 1)
ok &= (S["mkdir"] >= 5 and S["rm"] >= 7)

print("\nkterm WRITE TEST:", "PASS" if ok else "FAIL")

ms.close()
q.terminate()
try:
    q.wait(timeout=10)
except subprocess.TimeoutExpired:
    q.kill()
sys.exit(0 if ok else 1)
