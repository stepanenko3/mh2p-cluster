#!/usr/bin/env python3
"""Draws whole drives for the simulator: the 1920x720 cockpit with gauges, a map that moves and a turn card, once as the
phone's H.264 would show it. Own shapes, no photos.
    python3 make_drive.py OUT FONT.ttf PACK [NAME ...]        PACK: the program built from pack.c; no name: all drives;
                                                              r17: the random drive number 17; s17: the random long
                                                              one, with everything the named drives have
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

# legs: turn, angle, from m, to m, seconds. None: no card for so many seconds. ("view", x) and ("day", x) switch, so do
# ("place", dx, dy): the card moves, ("dim", x): a darker display, ("size", x): the card's scale,
# ("over", x): "alert", another card of Waze's over this one, "half", one over its lower half, "toast", one beside it.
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
    "city": ("large", False, 21, [(t, 0, m, 0, m / 11) for t, m in (("left", 60), ("right", 45), ("right", 80), ("left", 35), ("slight_right", 90), ("left", 50), ("sharp_left", 70), ("straight", 60), ("right", 40), ("keep_left", 110), ("right", 55), ("left", 75))]),
    "jam": ("small", True, 22, [("right", 0, a, b, s) for a, b, s in ((420, 400, 9), (400, 400, 12), (400, 360, 8), (360, 360, 15), (360, 350, 5), (350, 120, 14), (120, 110, 9), (110, 0, 12))] + [("left", 0, 90, 60, 10)]),
    "fast": ("large", False, 23, [("keep_right", 0, 5200, 2700, 45), ("keep_right", 0, 2700, 0, 48), ("slight_left", 0, 900, 0, 16), ("straight", 0, 12000, 11000, 18)]),
    "tunnel": ("small", True, 24, [("left", 0, 800, 640, 8), ("day", False), ("dim", .55), ("left", 0, 640, 420, 11), ("dim", 1), ("day", True), ("left", 0, 420, 200, 11), ("day", False), ("left", 0, 200, 0, 10), ("day", True), ("right", 0, 300, 100, 10)]),
    "miles": ("large", False, 25, [("right", 0, 2600, 1500, 28), ("right", 0, 1500, 0, 45), ("left", 0, 400, 0, 17), ("roundabout", 45, 300, 0, 13), ("uturn_left", 0, 150, 0, 9)], {"units": "ft"}),
    "circles": ("small", True, 26, [("roundabout", a, 170, 0, 9) for a in (0, 45, 90, 135, -45, -90, -135, 90, 90, 0)]),
    "gps_jumps": ("large", False, 27, [("left", 0, 400, 300, 7), ("left", 0, 460, 330, 8), ("left", 0, 360, 200, 9), ("left", 0, 260, 120, 8), ("left", 0, 150, 0, 9), ("right", 0, 220, 100, 8), ("right", 0, 160, 0, 9)]),
    # a new turn as far away as the last one was, and 0 m, moving and for long
    "equals": ("large", False, 32, [("left", 0, 60, 0, 6), ("left", 0, 0, 0, 5), ("right", 0, 0, 0, 5), ("left", 0, 40, 0, 4), ("right", 0, 10, 10, 6), ("left", 0, 60, 25, 4), ("right", 0, 30, 30, 5),
        ("left", 0, 400, 291, 5), ("roundabout", 90, 300, 300, 5), ("left", 0, 1300, 1060, 5), ("right", 0, 1100, 1100, 5), ("number", 2, 200, 91, 6), ("number", 3, 100, 100, 5), ("uturn_left", 0, 0, 0, 5)]),
    # a new turn that is at 0 m from its first picture on, after any distance, and for long (seen in a car: 15.8 s without a number)
    "zero": ("large", False, 34, [("uturn_left", 0, 170, 120, 5), ("right", 0, 0, 0, 12), ("left", 0, 1300, 1200, 5), ("uturn_left", 0, 0, 0, 5), ("right", 0, 0, 0, 5), ("left", 0, 30, 10, 4), ("right", 0, 0, 0, 5),
        ("number", 2, 0, 0, 5), ("left", 0, 12000, 11900, 5), ("roundabout", 90, 0, 0, 5)]),
    "lost": ("large", True, 28, [("left", 0, 200, 0, 9), ("uturn_left", 0, 300, 220, 5), ("right", 0, 90, 0, 6), ("right", 0, 140, 60, 5), ("uturn_left", 0, 500, 420, 6), ("left", 0, 260, 0, 13), ("right", 0, 330, 150, 9)]),
    "stops": ("small", False, 29, [("right", 0, 260, 0, 11), ("flag", 0, 320, 30, 14), (None, 0, 0, 0, 7), ("left", 0, 1400, 1200, 10), ("left", 0, 1200, 900, 14), (None, 0, 0, 0, 4), ("flag", 0, 200, 30, 10), (None, 0, 0, 0, 5)]),
    "moving_card": ("large", False, 30, [("left", 0, 900, 760, 8), ("place", 160, 40), ("left", 0, 760, 600, 9), ("place", 480, 10), ("left", 0, 600, 420, 9), ("size", .8), ("left", 0, 420, 250, 9), ("size", 1.2), ("place", 0, 80), ("left", 0, 250, 0, 13), ("right", 0, 200, 80, 8)]),
    "alerts": ("large", False, 31, [("right", 0, 900, 780, 7), ("over", "alert"), ("right", 0, 780, 700, 5), ("over", None), ("right", 0, 700, 500, 10), ("over", "half"), ("right", 0, 500, 420, 5), ("over", "toast"), ("right", 0, 420, 250, 9), ("over", None), ("right", 0, 250, 0, 13), ("over", "alert"), ("left", 0, 600, 520, 6), ("over", None), ("left", 0, 520, 300, 11)]),
}
TRUTH = {"flag": "arrive", "number": "exit_number"}


def random_drive(k):
    """Legs with any turn, speed and gap; metres, or miles and feet; card forms, sizes and places of their own."""
    r = random.Random(1000003 * k)
    o = dict(units=r.choice(("m", "m", "mi", "ft")), scale=r.uniform(.8, 1.2), dx=r.randint(0, 200), dy=r.randint(0, 90), tall=r.random() < .3,
             form=r.choice((None, None, "swept", "open head")), crf=r.choice((18, 24, 28)), white=r.random() < .3)
    legs = []; t = 0
    while t < 55:
        q = r.random()
        if q < .08: legs.append((None, 0, 0, 0, r.choice((1, 2.4, 5)))); t += legs[-1][4]; continue
        if q < .13: legs.append(("view", r.choice(("large", "small")))); continue
        if q < .17: legs.append(("day", r.random() < .5)); continue
        turn = r.choice(mf["NAMES"] + ["left", "right", "roundabout", "number", "flag"])
        v = r.uniform(5, 14) if r.random() < .8 else r.uniform(20, 36)
        s = r.uniform(5, 16); b = 0 if r.random() < .7 else r.randint(50, 900)
        if r.random() < .1: v = 0                     # standing
        if turn == "flag" and b + v * s < 30: b = 30
        legs.append((turn, r.choice((0, 45, 90, 135, -45, -90, -135)) if turn == "roundabout" else r.randint(1, 5) if turn == "number" else 0, b + v * s, b, s)); t += s
    view, day = r.choice(("large", "small")), r.random() < .4
    o["change"] = r.choice((None, "fade", "tear", "both"))
    return (view, day, k, legs, o)


def long_drive(k):
    """Three minutes with everything: town, motorway, jams, tunnels, alerts over the card, a card that moves, jumps of the distance."""
    r = random.Random(7000003 * k)
    view, day, _, _, o = random_drive(k + 5000)
    legs = []; t = 0
    while t < 180:
        q = r.random()
        if q < .05: legs.append((None, 0, 0, 0, r.choice((.6, 1.6, 4, 7)))); t += legs[-1][4]; continue
        if q < .09: legs.append(("view", r.choice(("large", "small")))); continue
        if q < .13: legs.append(("day", r.random() < .5)); continue
        if q < .16: legs.append(("dim", r.choice((.5, .7, 1)))); continue
        if q < .19: legs.append(("place", r.randint(0, 200), r.randint(0, 90))); continue
        turn = r.choice(mf["NAMES"] + ["left", "right", "left", "right", "roundabout", "number", "flag"])
        angle = r.choice((0, 45, 90, 135, -45, -90, -135)) if turn == "roundabout" else r.randint(1, 5) if turn == "number" else 0
        v = r.uniform(5, 14) if r.random() < .75 else r.uniform(22, 55)
        d = r.uniform(30, 120) if r.random() < .35 else r.uniform(120, 900); end = 30 if turn == "flag" else 0
        d = max(d, v * 3 + end)
        while d > end and t < 190:                      # one turn in pieces: drive, crawl, stand, an alert, a jump back
            s = min(r.uniform(3, 12), (d - end) / v); q = r.random(); b = d - v * s
            if q < .1: b, s = d, r.uniform(3, 15)
            over = r.choice(("alert", "half", "toast")) if .1 <= q < .18 else None
            if over: legs.append(("over", over))
            if s >= .4: legs.append((turn, angle, d, b, s)); t += s
            if over: legs.append(("over", None))
            d = b + (r.uniform(20, 90) if .18 <= q < .23 and b > 60 else 0)
            if s < .4: break
            if r.random() < .06: break                  # another way
    return (view, day, k, legs, o)


def alert(im, box, row, kind, font, day):
    """Another card of Waze's: what lies ahead, with metres of its own."""
    x, y, w, h = box
    if kind == "half": y += int(row * .45)      # over the arrow's row, not only over the street below it
    if kind == "toast": y += h + 14
    d = ImageDraw.Draw(im); bg, ink = (255, 12) if day else (24, 255)
    d.rounded_rectangle((x - 6, y - 4, x + w + 6, y + h + 6), int(h * .22), fill=bg)
    cx, cy, k = x + h * .55, y + h * .5, h * .3
    d.polygon([(cx, cy - k), (cx + k, cy + k * .8), (cx - k, cy + k * .8)], fill=170)
    d.text((cx, cy + k * .2), "!", font=mf["fonts"](font, 700, int(k)), fill=0, anchor="mm")
    d.text((x + h * 1.1, y + h * .45), "300 m", font=mf["fonts"](font, 600, int(h * .34)), fill=ink, anchor="ls")
    d.text((x + h * 1.1, y + h * .85), "Hazard ahead", font=mf["fonts"](font, 500, int(h * .26)), fill=ink, anchor="ls")


def label(m, units="m"):
    """The number on the card for m metres, and what it stands for."""
    if units != "m":
        if m >= 160: v = max(1, round(m / 160.9344)); return "%d.%d" % (v // 10, v % 10), "mi", int(v * 160.9344 + .5)
        s = 50 if units == "ft" else 25
        v = max(s, int(math.ceil(m / .3048 / s)) * s); return "%d" % v, "ft", int(v * .3048 + .5)
    if m == 0: return "0", "m", 0
    if m >= 1000: v = round(m / 100); return ("%d" % (v // 10) if v % 10 == 0 else "%d.%d" % (v // 10, v % 10)), "km", v * 100
    s = 50 if m >= 500 else 10
    v = max(10, int(math.ceil(m / s)) * s)
    return "%d" % v, "m", v


def between(frames, truth, how, r):
    """What the display holds while the card changes: "fade", the old and the new picture mixed; "tear", the top of the one
    and the rest of the other. The truth goes by the one of which there is more."""
    was, said = [f for _, f in frames], list(truth)
    for i in range(1, len(frames)):
        if said[i][1:] == said[i - 1][1:]: continue
        a, b = was[i - 1], was[i]
        if (how if how != "both" else r.choice(("fade", "tear"))) == "fade":
            k = r.uniform(.15, .85); old = k < .5; f = (a * (1 - k) + b * k + .5).astype(np.uint8)
        else:
            y = r.randint(130, 290); old = y < 210; f = np.concatenate((b[:y], a[y:]))
        frames[i] = (frames[i][0], f)
        if old: truth[i] = (truth[i][0],) + said[i - 1][1:]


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
    what = DRIVES.get(name) or (long_drive if name[0] == "s" else random_drive)(int(name[1:]))
    view, day, seed, legs, o = what if len(what) == 5 else what + ({},)
    o = dict(o); dim, over = 1, None
    d = os.path.join(out, name)
    shutil.rmtree(d, ignore_errors=True); os.makedirs(d + "/frames")
    rnd = random.Random(seed)
    maps = {False: world(rnd, False), True: world(rnd, True)}
    frames, truth, t, n, last = [], [], 0.0, 0, None
    for leg in legs:
        if leg[0] == "view": view = leg[1]; continue
        if leg[0] == "day": day = leg[1]; continue
        if leg[0] == "place": o["dx"], o["dy"] = leg[1:]; continue
        if leg[0] == "size": o["scale"] = leg[1]; continue
        if leg[0] == "dim": dim = leg[1]; continue
        if leg[0] == "over": over = leg[1]; continue
        turn, angle, a, b, secs = leg
        if turn is None: last = None
        elif (turn, angle) != (last or ("", 0, 0))[:2] or a > last[2]: n += 1
        for k in range(int(secs * FPS)):
            m = a + (b - a) * k / (secs * FPS)
            im = cockpit(font, view, maps, day, t, 3.6 * (a - b) / secs if turn else 0)
            if turn:
                num, unit, v = label(m, o.get("units", "m"))
                r = At(seed)
                x, y, w, h = VIEWS[view]
                s = o.get("scale", 1) * (.95 if view == "large" else .8)
                r.at = (x + w - int(440 * s), y) if view == "large" else (x + (w - int(440 * s)) // 2, y)
                r.at = (r.at[0] + (-1 if view == "large" else 0) * o.get("dx", 0), r.at[1] + o.get("dy", 0))
                more = turn if turn in ("flag", "number") else o.get("form")
                mf["card"](im, r, font, o.get("white", False), "" if turn in ("flag", "number") else turn, angle, num, unit, scale=s, more=more, tall=o.get("tall", False))
                if over: alert(im, r.at + (int(440 * s), int((190 if o.get("tall") else 108) * s)), int(108 * s), over, font, o.get("white", False))
                truth.append((t, "none", 0, 0, 0) if over in ("alert", "half") else (t, TRUTH.get(turn, turn), angle, v, n))
            else: truth.append((t, "none", 0, 0, 0))
            frames.append((t, np.array(im) if dim == 1 else (np.array(im) * dim).astype(np.uint8)))
            t += 1 / FPS
        if turn: last = (turn, angle, b)
    if o.get("change"): between(frames, truth, o["change"], random.Random(seed))
    q = subprocess.Popen([pack, d + "/frames"], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
    for k in range(0, len(frames), 60):
        for f in mf["h264"]([f for _, f in frames[k:k + 60]], o.get("crf", 24)): q.stdin.write(b"P5\n1920 720\n255\n" + f.tobytes())
    q.stdin.close()
    if q.wait(): raise SystemExit("pack failed")
    with open(d + "/frames.txt", "w") as f: f.writelines("%d frames/%05d.wns\n" % (round(t * 1000), i) for i, (t, _) in enumerate(frames))
    with open(d + "/truth.txt", "w") as f: f.writelines("%d %s %d %d %d\n" % ((round(r[0] * 1000),) + r[1:]) for r in truth)
    print("%s: %d pictures, %.0f s, %d manoeuvres" % (name, len(frames), t, n), flush=True)


if __name__ == "__main__":
    out, font, pack = sys.argv[1:4]
    for name in sys.argv[4:] or list(DRIVES) + ["negatives", "extra"]: draw(out, font, pack, name)
