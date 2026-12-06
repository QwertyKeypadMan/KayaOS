#!/usr/bin/env python3
# KayaOS process.c - iki gercek hata duzeltmesi (literal str.replace, hepsi-ya-da-hicbiri)
#  1) kprocess_suspend: operator onceligi hatasi -> pid'den bagimsiz HER hazir (READY)
#     surec askiya aliniyordu.
#  2) current_process NULL iken (scheduler henuz surec secmediyse) kill/suspend
#     NULL dereference ile cokuyordu.
# Kullanim: python3 patch_process_fixes.py src/kernel/process.c
import sys, shutil, os

if len(sys.argv) != 2 or not os.path.isfile(sys.argv[1]):
    print("Kullanim: python3 patch_process_fixes.py <process.c yolu>")
    sys.exit(1)

PATH = sys.argv[1]
with open(PATH, "r", encoding="utf-8") as f:
    content = f.read()

# (eski, yeni, beklenen_adet)
EDITS = [
    ("process_table[i].pid == pid && process_table[i].state == PROC_STATE_RUNNING || process_table[i].state == PROC_STATE_READY",
     "process_table[i].pid == pid && (process_table[i].state == PROC_STATE_RUNNING || process_table[i].state == PROC_STATE_READY)",
     1),
    ("if (current_process->pid == pid) {",
     "if (current_process && current_process->pid == pid) {",
     2),
]

if "current_process && current_process->pid == pid" in content:
    print("BILGI: duzeltmeler zaten uygulanmis, degisiklik yapilmadi.")
    sys.exit(0)

for old, _, expected in EDITS:
    n = content.count(old)
    if n != expected:
        print(f"HATA: anchor {n} kez bulundu ({expected} olmali): {old!r}")
        print("Dosya beklenenden farkli (scheduler degisiklikleri?) -- hicbir sey degistirilmedi.")
        sys.exit(1)

shutil.copy2(PATH, PATH + ".bak_procfix")
print(f"Yedek: {PATH}.bak_procfix")

for old, new, _ in EDITS:
    content = content.replace(old, new)

with open(PATH, "w", encoding="utf-8") as f:
    f.write(content)

print("OK: 2 duzeltme uygulandi (suspend onceligi + current_process NULL korumasi x2).")
