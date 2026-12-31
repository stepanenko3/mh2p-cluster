#!/usr/bin/env python3
"""Drives the whole program on a computer: a picture sequence, a phone that writes the state file as dio_cluster.so
does, and a look at the file four times a second, as the JAR's.
    python3 test/drive.py WAZE_NAV FONT.ttf [--soak SECONDS]
Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later."""
import os, random, signal, subprocess, sys, tempfile, threading, time
sys.argv, args = [sys.argv[0], "x", "y"], sys.argv[1:]
import importlib.util
import numpy as np
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__))
code = open(os.path.join(here, "make_frames.py")).read().rsplit("\nmain()", 1)[0]
mf = {"__name__": "mf"}; exec(compile(code, "make_frames.py", "exec"), mf)
tool, font = args[:2]
soak = int(args[args.index("--soak") + 1]) if "--soak" in args else 0
d = tempfile.mkdtemp()
P = lambda n: os.path.join(d, n)
rnd = random.Random(5)
background = mf["draw_map"](rnd, False)


def picture(name, m, angle=0, unit="m"):
    im = background.copy()
    if name:
        r = random.Random(9)
        mf["card"](im, r, font, False, name, angle, str(m), unit, scale=1.0)
    return im


def show(im):
    b = b"P5\n%d %d\n255\n" % im.size + im.tobytes()
    for n in ("00000.pgm",):
        open(P("t"), "wb").write(b); os.rename(P("t"), P(n))


state = open(P("state"), "w+b", buffering=0)


def phone(app, rg, m=0, session=True):
    slot = "slot_0_iap_idx:n:3\nslot_0_type:n:1\nslot_0_driving_side:n:0\nslot_0_junction_type:n:0\nslot_0_exit_angle:n:-90\n" if rg else ""
    t = "@cluster_cp\nsession_active:b:%s\n" % ("true" if session else "false")
    if session:
        t += "route_state:n:1\ndestination:s:Home\ncurrent_road:s:\nsource_name:s:%s\ndistance_remaining:n:4000\ntime_remaining:n:500\neta:n:1\ndistance_units:n:0\nsource_supports_rg:n:%d\ndist_to_maneuver:n:%d\ndist_to_maneuver_units:n:0\nlane_guidance_showing:n:0\n" % (app, rg, m) + slot
    t += "slot_count:n:%d\ncurrent_slot:n:%d\nlane_active:b:false\n" % (rg, rg - 1)
    state.truncate(0); state.seek(0); state.write(t.encode())


def jar():
    """What the JAR would show: None or (type, metres)."""
    v = {}
    t = open(P("state")).read()
    if not t: return "keep"
    for l in t.split("\n"):
        k = l.split(":", 2)
        if len(k) == 3: v[k[0]] = k[2]
    if v.get("session_active") != "true" or v.get("source_supports_rg") != "1" or v.get("slot_count") != "1": return None
    m = int(v["dist_to_maneuver"])
    if m < 0: m = max(0, int(v["slot_0_distance"]))
    return int(v["slot_0_type"]), m - (m % 10 if m % 10 < 4 else 0)        # up to three metres more in turn, see wn_state.h


bad = checks = 0


def expect(what, want, within=4.0, hold=0.8):
    """want is shown within some seconds and stays for a while"""
    global bad, checks
    checks += 1; t0 = time.time(); since = None; g = None
    while time.time() - t0 < within + hold:
        n = jar(); g = g if n == "keep" else n
        since = (since or time.time()) if g == want else None
        if since and time.time() - since >= hold: return
        time.sleep(.05)
    bad += 1; print("FAIL %s: wanted %s, is %s" % (what, want, g))


flags = lambda on: [open(P(n), "w").close() if on else os.path.exists(P(n)) and os.unlink(P(n)) for n in ("session", "video")]
run = lambda mode, *x: subprocess.Popen([tool, "--mode=" + mode, "--source=" + d, "--state=" + P("state"), "--session=" + P("session"), "--video=" + P("video"), "--log=" + P("log"), "--every=200", *x])

show(picture("right", 300)); flags(True); phone("Waze", 0)
p = run("show")
if soak:
    t0 = time.time(); rss = []; k = 0
    names = [n for n in mf["NAMES"]]
    while time.time() - t0 < soak:
        k += 1; show(picture(names[(k // 40) % 12] if k % 200 > 20 else None, max(10, 400 - 10 * (k % 40))))
        if k % 5 == 0: phone("Google Maps" if (k // 400) % 4 == 3 else "Waze", 1 if (k // 400) % 4 == 3 else 0, 500)
        if k % 100 == 0: rss.append(int(subprocess.run(["ps", "-o", "rss=", "-p", str(p.pid)], capture_output=True, text=True).stdout))
        time.sleep(.1)
    p.send_signal(signal.SIGTERM); rc = p.wait(20)
    q = len(rss) // 4
    print("soak: %d s, %d pictures, memory %d KB in the second quarter, %d KB in the last, log %d B, exit %d" % (soak, k, max(rss[q:2 * q]), max(rss[-q:]), os.path.getsize(P("log")), rc))
    print(open(P("log")).read().splitlines()[-1]); sys.exit(rc != 0 or max(rss[-q:]) > max(rss[q:2 * q]) * 1.05)
expect("Waze's right turn", (2, 300), 8)
for m in (290, 280, 270): show(picture("right", m)); expect("counts down", (2, m), 2, .4)
phone("Waze", 0); expect("after the phone wrote over it", (2, 270), 1)
show(picture("right", 450)); expect("the next right turn", (2, 450))
show(picture("roundabout", 200, -90)); expect("roundabout", (28, 200))
show(picture("left", 1, 0, "km")); expect("km", (1, 1000))
show(picture(None, 0)); time.sleep(1.5); expect("card gone a moment", (1, 1000), .2, .5); expect("card gone", None, 4)
show(picture("left", 150)); expect("card back", (1, 150))
phone("Google Maps", 1, 500); expect("Google Maps takes over", (1, 500), .3, 3)
for m in (490, 480): phone("Google Maps", 1, m); expect("Google goes on", (1, m), .3, .5)
phone("Waze", 0); expect("Waze again: not at once", None, .3, 2); expect("then", (1, 150), 5)
flags(False); expect("CarPlay gone", None, 2)
flags(True); phone("Waze", 0); expect("CarPlay back", (1, 150), 8)
p.kill(); p.wait(); expect("a crash leaves it", (1, 150), .3, .3)
subprocess.run([tool, "--cleanup", "--state=" + P("state")], check=True); expect("cleaned", None, .3)
phone("Waze", 0); p = run("show"); expect("started again", (1, 150), 8)
p.send_signal(signal.SIGTERM); checks += 1; bad += p.wait(10) != 0; expect("ended", None, .3)
for mode in ("log", "probe"):
    phone("Waze", 0); before = open(P("state")).read(); p = run(mode, "--shots=" + P("shots")); time.sleep(10)
    p.send_signal(signal.SIGTERM); p.wait(10); checks += 1
    if open(P("state")).read() != before: bad += 1; print("FAIL %s wrote the state file" % mode)
checks += 1; log = open(P("log")).read()
if "would show" not in log or not os.listdir(P("shots")): bad += 1; print("FAIL log or picture missing")
if bad or "-v" in args: print(log[-6000:])
print("drive: %d checks, %d failed" % (checks, bad))
sys.exit(bad != 0)
