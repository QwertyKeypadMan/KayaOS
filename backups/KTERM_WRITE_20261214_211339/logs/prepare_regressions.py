#!/usr/bin/env python3
import os
import re

REPO = "/mnt/c/Users/armutt/Downloads/OS-main/OS-main"
SRC = os.path.join(REPO, "backups/KTERM_20261214_124409/logs")
DST = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression")
os.makedirs(DST, exist_ok=True)

for name in ("kterm_test.py", "m3_regression_test.py", "m4_regression_test.py",
             "m5_regression_test.py", "m6_regression_test.py", "m7_regression_test.py"):
    with open(os.path.join(SRC, name), "r", encoding="utf-8") as f:
        txt = f.read()
    tag = name.replace("_test.py", "_test").replace(".py", "")
    outdir = os.path.join(DST, tag)
    os.makedirs(outdir, exist_ok=True)
    new = re.sub(r'^OUT = os\.path\.join\(REPO, "[^"]+"\)$',
                 'OUT = os.path.join(REPO, "backups/KTERM_WRITE_20261214_211339/logs/regression/%s")' % tag,
                 txt, flags=re.M)
    # M7 monitor socket adini digerleriyle cakismayacak sekilde birak (zaten farkli)
    with open(os.path.join(DST, name), "w", encoding="utf-8") as f:
        f.write(new)
    print("prepared", name, "->", outdir)
