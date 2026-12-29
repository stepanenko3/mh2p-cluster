#!/usr/bin/env python3
"""Draws whole drives for the simulator: the 1920x720 cockpit with gauges, a map that moves and a turn card, once as the
phone's H.264 would show it. Own shapes, no photos.
    python3 make_drive.py OUT FONT.ttf PACK [NAME ...]        PACK: the program built from pack.c; no name: all drives
The drive "extra" holds the single pictures run.py puts in for its faults.
Writes OUT/NAME/frames/*.wns, frames.txt (ms, file), truth.txt (ms, turn, angle, metres, number of the manoeuvre: what
the card on the picture says, from this script, never from the reader). Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later."""
import math, os, random, shutil, subprocess, sys
import numpy as np
from PIL import Image, ImageDraw
here = os.path.dirname(os.path.abspath(__file__))
code = open(os.path.join(here, "../make_frames.py")).read().rsplit("\nmain()", 1)[0]
mf = {"__name__": "mf"}; exec(compile(code, "make_frames.py", "exec"), mf)
FPS = 5
mf["W"], mf["H"] = 1920, 720
VIEWS = {"large": (500, 155, 940, 410), "small": (624, 158, 672, 400)}      # the hook's view areas

# legs: turn, angle, from m, to m, seconds. None: no card for so many seconds. ("view", x) and ("day", x) switch.
DRIVES = {
    "turns_large": ("large", False, 1, [("left", 0, 320, 0, 14), ("right", 0, 480, 0, 16), ("slight_left", 0, 260, 0, 10), ("sharp_right", 0, 180, 0, 8), ("keep_right", 0, 650, 300, 10)]),
    "turns_small_day": ("small", True, 2, [("right", 0, 300, 0, 13), ("left", 0, 420, 0, 15), ("keep_left", 0, 340, 0, 12), ("slight_right", 0, 240, 0, 9), ("straight", 0, 900, 600, 9)]),
    "twins": ("large", False, 3, [("right", 0, 200, 0, 10), ("right", 0, 260, 0, 11), ("right", 0, 90, 0, 6), ("left", 0, 300, 0, 11), ("left", 0, 120, 0, 7)]),
    "roundabouts": ("large", True, 4, [("roundabout", 0, 350, 0, 13), ("roundabout", 90, 280, 0, 11), ("roundabout", -90, 400, 0, 15), ("number", 3, 300, 0, 12), ("right", 0, 200, 60, 7)]),
    "uturn": ("small", False, 5, [("uturn_left", 0, 380, 0, 14), ("right", 0, 520, 0, 17), ("uturn_left", 0, 150, 0, 8), ("left", 0, 300, 200, 6)]),
    "motorway": ("large", False, 6, [("straight", 0, 3400, 2300, 30), ("keep_right", 0, 2200, 900, 32), ("slight_right", 0, 800, 0, 24)]),
    "reroute": ("large", False, 7, [("left", 0, 800, 520, 11), (None, 0, 0, 0, 1.4), ("right", 0, 300, 0, 13), ("uturn_left", 0, 600, 450, 7), (None, 0, 0, 0, 5), ("left", 0, 350, 0, 14)]),
    "arrival": ("small", False, 8, [("right", 0, 240, 0, 10), ("flag", 0, 400, 0, 18), (None, 0, 0, 0, 8)]),
    "views": ("large", False, 9, [("left", 0, 900, 700, 8), ("view", "small"), ("left", 0, 690, 480, 9), ("day", True), ("left", 0, 470, 250, 9), ("view", "large"), ("left", 0, 240, 0, 10), ("right", 0, 300, 150, 7)]),
    "standing": ("small", False, 11, [("left", 0, 300, 120, 8), ("left", 0, 120, 120, 30), ("left", 0, 120, 0, 7), ("right", 0, 200, 100, 6)]),
    "no_route": ("large", False, 10, [(None, 0, 0, 0, 25)]),
}
TRUTH = {"flag": "arrive", "number": "exit_number"}


def label(m):
    """The number on the card for m metres, and what it stands for."""
    if m >= 1000: v = round(m / 100); return ("%d" % (v // 10) if v % 10 == 0 else "%d.%d" % (v // 10, v % 10)), "km", v * 100
    s = 50 if m >= 500 else 10
    v = max(10, int(math.ceil(m / s)) * s)
    return "%d" % v, "m", v


class At(random.Random):
    """Randomness whose card lies where it is told."""
    at = (10, 8)
    def randint(self, a, b): return self.at[0] if a == 10 else self.at[1] if a == 8 else super().randint(a, b)


def world(rnd, day):
    mf["W"], mf["H"] = 2400, 1500
    im = mf["draw_map"](rnd, day)
    mf["W"], mf["H"] = 1920, 720
    return im


def cockpit(font, view, maps, day, t, speed):
    im = Image.new("L", (1920, 720), 6)
    d = ImageDraw.Draw(im)
    x, y, w, h = VIEWS[view]
    o = int(40 * t) % 900
    big = view == "large"
    m = (0, 90, 1920, 640) if big else (x - 20, y - 30, x + w + 20, y + h + 60)
    im.paste(maps[day].crop((200 + o // 3, o, 200 + o // 3 + m[2] - m[0], o + m[3] - m[1])), m[:2])
    for cx, text in ((250, "%d" % (speed / 20)), (1670, "%d" % speed)):
        r = 130 if big else 290
        d.ellipse((cx - r, 380 - r, cx + r, 380 + r), fill=4, outline=120, width=5)
        for k in range(9):
            a = math.radians(-120 + 30 * k)
            d.line((cx + r * .85 * math.sin(a), 380 - r * .85 * math.cos(a), cx + r * .97 * math.sin(a), 380 - r * .97 * math.cos(a)), fill=200, width=4)
        d.text((cx, 380), text, font=mf["fonts"](font, 500, 70 if big else 110), fill=235, anchor="mm")
    d.text((960, 40), "10:25", font=mf["fonts"](font, 500, 34), fill=200, anchor="mm")
    d.text((960, 690), "%d km      +7 \u00b0C      640 km" % (18200 + t / 50), font=mf["fonts"](font, 500, 30), fill=190, anchor="mm")
    return im


def pictures(out, font, pack, name):
    """extra: empty, black, call, google; negatives: every picture without a turn that make_frames.py knows, 1.2 s each."""
    d = os.path.join(out, name)
    shutil.rmtree(d, ignore_errors=True); os.makedirs(d + "/frames")
    kinds = {"empty": 0, "black": 1, "call": 3, "google": 6}
    ims = []
    for i in kinds.values() if name == "extra" else range(42):
        r = At(100 + i); r.at = (1000, 155) if i % 2 else (740, 158)
        ims.append(np.array(mf["negative"](r, font, i)[0]))
    q = subprocess.Popen([pack, d + "/frames"], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
    for im in ims: q.stdin.write(b"P5\n1920 720\n255\n" + mf["h264"]([im] * 5, 24)[-1].tobytes())
    q.stdin.close()
    if q.wait(): raise SystemExit("pack failed")
    if name == "extra":
        for i, k in enumerate(kinds): os.rename(d + "/frames/%05d.wns" % i, d + "/frames/%s.wns" % k)
        return
    with open(d + "/frames.txt", "w") as f: f.writelines("%d frames/%05d.wns\n" % (i * 1200, i) for i in range(len(ims)))
    with open(d + "/truth.txt", "w") as f: f.writelines("%d none 0 0 0\n" % (i * 1200) for i in range(len(ims)))
    print("%s: %d pictures" % (name, len(ims)), flush=True)


def draw(out, font, pack, name):
    if name in ("extra", "negatives"): return pictures(out, font, pack, name)
    view, day, seed, legs = DRIVES[name]
    d = os.path.join(out, name)
    shutil.rmtree(d, ignore_errors=True); os.makedirs(d + "/frames")
    rnd = random.Random(seed)
    maps = {False: world(rnd, False), True: world(rnd, True)}
    frames, truth, t, n, last = [], [], 0.0, 0, None
    for leg in legs:
        if leg[0] == "view": view = leg[1]; continue
        if leg[0] == "day": day = leg[1]; continue
        turn, angle, a, b, secs = leg
        if turn is None: last = None
        elif (turn, angle) != (last or ("", 0, 0))[:2] or a > last[2]: n += 1
        for k in range(int(secs * FPS)):
            m = a + (b - a) * k / (secs * FPS)
            im = cockpit(font, view, maps, day, t, 3.6 * (a - b) / secs if turn else 0)
            if turn:
                num, unit, v = label(m)
                r = At(seed)
                x, y, w, h = VIEWS[view]
                s = .95 if view == "large" else .8
                r.at = (x + w - int(440 * s), y) if view == "large" else (x + (w - int(440 * s)) // 2, y)
                more = turn if turn in ("flag", "number") else None
                mf["card"](im, r, font, False, "" if more else turn, angle, num, unit, scale=s, more=more)
                truth.append((t, TRUTH.get(turn, turn), angle, v, n))
            else: truth.append((t, "none", 0, 0, 0))
            frames.append((t, np.array(im)))
            t += 1 / FPS
        if turn: last = (turn, angle, b)
    q = subprocess.Popen([pack, d + "/frames"], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
    for k in range(0, len(frames), 60):
        for f in mf["h264"]([f for _, f in frames[k:k + 60]], 24): q.stdin.write(b"P5\n1920 720\n255\n" + f.tobytes())
    q.stdin.close()
    if q.wait(): raise SystemExit("pack failed")
    with open(d + "/frames.txt", "w") as f: f.writelines("%d frames/%05d.wns\n" % (round(t * 1000), i) for i, (t, _) in enumerate(frames))
    with open(d + "/truth.txt", "w") as f: f.writelines("%d %s %d %d %d\n" % ((round(r[0] * 1000),) + r[1:]) for r in truth)
    print("%s: %d pictures, %.0f s, %d manoeuvres" % (name, len(frames), t, n), flush=True)


if __name__ == "__main__":
    out, font, pack = sys.argv[1:4]
    for name in sys.argv[4:] or list(DRIVES) + ["negatives", "extra"]: draw(out, font, pack, name)
