#!/usr/bin/env python3
"""M2 dogrulama: .kapp yukleyici + libkaya + kmon Ring3 uygulamasi.

- Boot eder, terminale N kez `runapp /kmon.kapp` gonderir.
- Ardindan 2 kez `runelf /hello.elf` gondererek M1 yolunun bozulmadigini kontrol eder.
- Seri logdan KAPP kuyruk/çıkış kodlarini, PANIC ve page fault izlerini sayar.
- Son olarak screendump alir (gorsel kanit).
"""
import os
import re
import socket
import subprocess
import sys
import time

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
SERIAL = "/tmp/kayaos-m2-serial.log"
MONSOCK = "/tmp/kayaos-m2-mon.sock"
QEMU_LOG = "/tmp/kayaos-m2-qemu.log"
DUMP = os.environ.get("M2_DUMP", "/tmp/kayaos-m2.ppm")
RUNS = int(os.environ.get("M2_RUNS", "5"))
ELF_RUNS = int(os.environ.get("M2_ELF_RUNS", "2"))

for p in (SERIAL, MONSOCK, QEMU_LOG, DUMP):
    try:
        os.remove(p)
    except FileNotFoundError:
        pass

cmd = [
    "qemu-system-i386",
    "-m", "2048",
    "-smp", "1",
    "-cdrom", os.path.join(REPO, "build/kayaos.iso"),
    "-display", "none",
    "-vga", "std",
    "-serial", "file:" + SERIAL,
    "-monitor", "unix:%s,server,nowait" % MONSOCK,
    "-netdev", "user,id=n0",
    "-device", "virtio-net-pci,netdev=n0",
    "-audiodev", "id=snd0,driver=none",
    "-device", "AC97,audiodev=snd0",
    "-no-reboot",
]

print("QEMU baslatiliyor...", flush=True)
with open(QEMU_LOG, "wb") as qlog:
    q = subprocess.Popen(cmd, stdout=qlog, stderr=subprocess.STDOUT, cwd=REPO)

    def serial_text():
        try:
            with open(SERIAL, "rb") as f:
                return f.read().decode("utf-8", "replace")
        except FileNotFoundError:
            return ""

    deadline = time.time() + 180
    while time.time() < deadline:
        if q.poll() is not None:
            print("QEMU erken kapandi:", open(QEMU_LOG, "rb").read().decode("utf-8", "replace")[-2000:])
            sys.exit(2)
        if "[GUI] Dock hazir" in serial_text():
            break
        time.sleep(0.5)
    else:
        print("Boot marker bulunamadi. Son seri log:")
        print(serial_text()[-3000:])
        q.terminate()
        sys.exit(3)

    print("Boot tamam.", flush=True)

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
        print("Monitor socket baglanamadi")
        q.terminate()
        sys.exit(4)

    def hmp(cmdline):
        ms.sendall((cmdline + "\n").encode("ascii"))
        time.sleep(0.02)
        try:
            ms.setblocking(False)
            ms.recv(65536)
        except Exception:
            pass
        finally:
            ms.setblocking(True)

    def type_cmd(text, settle=1.0):
        keymap = {" ": "spc", "/": "slash", ".": "dot", "_": "shift-minus"}
        for ch in text:
            hmp("sendkey " + keymap.get(ch, ch))
            time.sleep(0.05)
        hmp("sendkey ret")
        time.sleep(settle)

    start = time.time()
    for run in range(RUNS):
        type_cmd("runapp /kmon.kapp", settle=1.2)
        print("  kapp %d/%d" % (run + 1, RUNS), flush=True)

    time.sleep(2.0)

    for run in range(ELF_RUNS):
        type_cmd("runelf /hello.elf", settle=1.2)
        print("  elf %d/%d" % (run + 1, ELF_RUNS), flush=True)

    time.sleep(2.0)

    # Negatif testler: bozuk .kapp dosyalari yuklenmemeli, PANIC olmamali.
    type_cmd("runapp /bad_magic.kapp", settle=1.0)
    type_cmd("runapp /bad_version.kapp", settle=1.0)
    time.sleep(1.5)

    # kapp'in RAMFS'e yazdigi raporu terminalde goster (gorsel dogrulama).
    type_cmd("cat /kmon.txt", settle=1.5)

    elapsed = time.time() - start

    try:
        hmp("screendump " + DUMP)
        time.sleep(0.8)
    except Exception:
        pass

    text = serial_text()
    kapp_queued = len(re.findall(r"\[KAPP\].*kuyruga alindi", text))
    kapp_fail = len(re.findall(r"\[KAPP\] (?!.*kuyruga alindi)", text))
    bad_magic = len(re.findall(r"\[KAPP\] Gecersiz imza", text))
    bad_version = len(re.findall(r"\[KAPP\] Desteklenmeyen surum", text))
    elf_queued = len(re.findall(r"\[ELF\].*kuyruga alindi", text))
    exits = len(re.findall(r"Surec sonlandi \(PID: \d+, kod: (\d+)\)", text))
    zero_exits = len(re.findall(r"Surec sonlandi \(PID: \d+, kod: 0\)", text))
    panics = len(re.findall(r"PANIC", text))
    pagefaults = len(re.findall(r"Page Fault|page fault|CR2", text))
    dump_size = os.path.getsize(DUMP) if os.path.exists(DUMP) else 0

    print("\n--- SONUC ---")
    print("calisma suresi       : %.1f s" % elapsed)
    print("seri log boyutu      : %d bayt" % len(text))
    print("kapp kuyruga alindi  : %d  (beklenen %d)" % (kapp_queued, RUNS))
    print("kapp hata satiri     : %d  (beklenen 2)" % kapp_fail)
    print("  gecersiz imza      : %d" % bad_magic)
    print("  kotu surum         : %d" % bad_version)
    print("elf kuyruga alindi   : %d  (beklenen %d)" % (elf_queued, ELF_RUNS))
    print("surec sonlandi       : %d" % exits)
    print("  kod: 0             : %d" % zero_exits)
    print("PANIC                : %d" % panics)
    print("page fault izi       : %d" % pagefaults)
    print("screendump boyutu    : %d bayt" % dump_size)

    print("\n--- SERI LOG (son 50 satir) ---")
    lines = [ln for ln in text.splitlines() if ln.strip()]
    print("\n".join(lines[-50:]))

    ms.close()
    q.terminate()
    try:
        q.wait(timeout=10)
    except subprocess.TimeoutExpired:
        q.kill()

    need_exits = RUNS + ELF_RUNS
    ok = (
        kapp_queued == RUNS
        and bad_magic == 1
        and bad_version == 1
        and kapp_fail == 2
        and elf_queued == ELF_RUNS
        and exits >= need_exits
        and zero_exits >= RUNS
        and panics == 0
        and pagefaults == 0
    )
    print("\nM2 TEST:", "PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)
