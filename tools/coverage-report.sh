#!/bin/sh
# Summarize gcov line and branch coverage for libtam.a and libtam-render.a.
# Expects build/cov/*.gcda and build/cov-render/*.gcda to exist after running
# the coverage test suite. Writes .gcov files into build/cov/gcov/ so the
# repository root stays clean.
set -eu

GCOV=${GCOV:-gcov}
outdir="build/cov/gcov"
mkdir -p "$outdir"
rm -f "$outdir"/*.gcov

python3 - "$GCOV" "$outdir" "$@" <<'PY'
import os
import re
import subprocess
import sys

gcov = sys.argv[1]
outdir = sys.argv[2]
sources = sys.argv[3:]

rows = []
tot_lines = 0
tot_lines_hit = 0
tot_branches = 0
tot_branches_exec = 0
tot_branches_taken = 0

file_re = re.compile(r"^File '(.+)'$")
lines_re = re.compile(r"^Lines executed:([0-9.]+)% of ([0-9]+)$")
br_exec_re = re.compile(r"^Branches executed:([0-9.]+)% of ([0-9]+)$")
br_taken_re = re.compile(r"^Taken at least once:([0-9.]+)% of ([0-9]+)$")

for src in sources:
    if src.startswith("src/render/"):
        objdir = "build/cov-render"
    else:
        objdir = "build/cov"
    base = os.path.splitext(os.path.basename(src))[0]
    gcno = os.path.join(objdir, base + ".gcno")
    if not os.path.exists(gcno):
        continue
    proc = subprocess.run(
        [gcov, "-b", "-o", os.path.abspath(objdir), src],
        capture_output=True,
        text=True,
        check=True,
    )
    for fname in os.listdir("."):
        if fname.endswith(".gcov"):
            os.replace(fname, os.path.join(outdir, fname))
    cur_file = None
    line_pct = None
    line_cnt = 0
    br_exec_pct = 0.0
    br_cnt = 0
    br_taken_pct = 0.0
    matched = False
    for line in proc.stdout.splitlines():
        m = file_re.match(line)
        if m:
            cur_file = m.group(1)
            matched = cur_file.endswith("/" + src) or cur_file == src
            continue
        if not matched:
            continue
        m = lines_re.match(line)
        if m:
            line_pct = float(m.group(1))
            line_cnt = int(m.group(2))
            continue
        m = br_exec_re.match(line)
        if m:
            br_exec_pct = float(m.group(1))
            br_cnt = int(m.group(2))
            continue
        m = br_taken_re.match(line)
        if m:
            br_taken_pct = float(m.group(1))
            continue

    if line_pct is None:
        continue
    tot_lines += line_cnt
    tot_lines_hit += round(line_cnt * line_pct / 100.0)
    tot_branches += br_cnt
    tot_branches_exec += round(br_cnt * br_exec_pct / 100.0)
    tot_branches_taken += round(br_cnt * br_taken_pct / 100.0)
    rows.append((br_taken_pct, line_pct, src, line_cnt, br_cnt, br_exec_pct))

rows.sort(key=lambda r: (r[0], r[1], r[2]))

print(f"{'Source':<30} {'Lines':>8} {'(n)':>6} {'BrExec':>8} {'BrTaken':>8} {'(n)':>6}")
print("-" * 72)
for br_taken, line_pct, src, line_cnt, br_cnt, br_exec in rows:
    print(f"{src:<30} {line_pct:7.1f}% {line_cnt:6d} {br_exec:7.1f}% {br_taken:7.1f}% {br_cnt:6d}")
print("-" * 72)
ov_line = (100.0 * tot_lines_hit / tot_lines) if tot_lines else 0.0
ov_br_exec = (100.0 * tot_branches_exec / tot_branches) if tot_branches else 0.0
ov_br_taken = (100.0 * tot_branches_taken / tot_branches) if tot_branches else 0.0
print(f"{'TOTAL':<30} {ov_line:7.1f}% {tot_lines:6d} {ov_br_exec:7.1f}% {ov_br_taken:7.1f}% {tot_branches:6d}")
print(f"\nDetailed .gcov files written to {outdir}/")
PY
