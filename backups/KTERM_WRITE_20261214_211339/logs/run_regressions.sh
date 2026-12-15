#!/usr/bin/env bash
set -u
cd /mnt/c/Users/armutt/Downloads/OS-main/OS-main || exit 1
LOG=backups/KTERM_WRITE_20261214_211339/logs
mkdir -p "$LOG/regression"
RES="$LOG/regression/summary.txt"
: > "$RES"

run_one() {
    tag="$1"; shift
    echo "===== $tag =====" | tee -a "$RES"
    "$@" > "$LOG/regression/${tag}_stdout.log" 2>&1
    rc=$?
    echo "EXIT=$rc" | tee -a "$RES"
    tail -12 "$LOG/regression/${tag}_stdout.log" | tee -a "$RES"
    return 0
}

run_one kterm python3 "$LOG/regression/kterm_test.py"
M7_RUNS=1 run_one m7 python3 "$LOG/regression/m7_regression_test.py"
run_one m6 python3 "$LOG/regression/m6_regression_test.py"
run_one m5 python3 "$LOG/regression/m5_regression_test.py"
run_one m4 python3 "$LOG/regression/m4_regression_test.py"
run_one m3 python3 "$LOG/regression/m3_regression_test.py"
echo "ALL_DONE" | tee -a "$RES"
