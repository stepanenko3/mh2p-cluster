#!/usr/bin/env python3
"""score.py DIR TOOL [--show]: runs the reader over DIR/*.pgm and compares with DIR/truth.txt. GPL-3.0-or-later."""
import subprocess, sys, os, collections
d, tool = sys.argv[1:3]
truth = [l.rstrip("\n").split("|") for l in open(os.path.join(d, "truth.txt"))]
out = subprocess.run([tool] + [os.path.join(d, t[0]) for t in truth], capture_output=True, text=True, check=True).stdout
right = wrong = silent = 0
bad = collections.Counter()
for t, l in zip(truth, out.splitlines()):
    name, status, turn, angle, m, text, why = l.split("|")
    if status != "ok":
        if t[1] == "none": right += 1; continue
        silent += 1; bad[t[1] + ": " + status + " " + why] += 1; good = False
    else:
        # a fork and a slight turn look the same on the car's display too
        good = turn.replace('keep', 'slight') == t[1].replace('keep', 'slight') and m == t[3] and (turn not in ("roundabout", "exit_number") or abs(int(angle) - int(t[2])) <= (11 if turn == "roundabout" else 0))
        if good: right += 1; continue
        wrong += 1; bad["WRONG %s %s %s -> %s %s %s" % (t[1], t[2], t[3], turn, angle, m)] += 1
    if "--show" in sys.argv: print(os.path.basename(name), t, l.split("|")[1:])
n = len(truth)
print("%s: %d pictures, right %d (%.1f %%), silent %d, WRONG %d" % (d, n, right, 100 * right / n, silent, wrong))
for k, v in bad.most_common(12): print("   %3d  %s" % (v, k))
# --need=PERCENT: what must be right, a wrong reading always fails; --quiet-ok: --need=0
need = 100 if truth[0][1] == "none" else 0 if "--quiet-ok" in sys.argv else 98
for a in sys.argv:
    if a.startswith("--need="): need = int(a[7:])
sys.exit(0 if wrong == 0 and right * 100 >= need * n else 1)
