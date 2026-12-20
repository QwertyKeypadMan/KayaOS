#!/usr/bin/env python3
"""HMP komut yardimini calisan QEMU monitorunden okur (hizli teshis)."""
import os
import socket
import subprocess
import sys
import time

sock = "/tmp/kayaos-probe-mon.sock"
try:
    os.remove(sock)
except FileNotFoundError:
    pass

q = subprocess.Popen([
    "qemu-system-i386", "-m", "64", "-display", "none", "-S",
    "-monitor", "unix:%s,server,nowait" % sock,
], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    for _ in range(50):
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.connect(sock)
            break
        except (FileNotFoundError, ConnectionRefusedError):
            time.sleep(0.1)
    else:
        print("monitor baglanamadi")
        sys.exit(1)
    time.sleep(0.2)
    s.setblocking(False)
    try:
        s.recv(65536)
    except Exception:
        pass
    s.setblocking(True)
    for cmd in sys.argv[1:]:
        s.sendall((cmd + "\n").encode("ascii"))
        time.sleep(0.3)
        s.setblocking(False)
        out = b""
        while True:
            try:
                chunk = s.recv(65536)
                if not chunk:
                    break
                out += chunk
            except BlockingIOError:
                break
        s.setblocking(True)
        print("CMD:", cmd)
        print(out.decode("utf-8", "replace"))
finally:
    q.terminate()
    try:
        q.wait(timeout=5)
    except subprocess.TimeoutExpired:
        q.kill()
