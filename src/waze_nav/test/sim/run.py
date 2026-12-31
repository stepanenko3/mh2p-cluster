#!/usr/bin/env python3
"""Plays recorded drives through waze_nav, reads the state file with the JAR's own parser and scores what the box would
get against the recording's truth.
    python3 run.py DRIVES OUT SIM [--real] [--only=NAME[,NAME]] [--faults=FAULT[,FAULT]] [--every=MS] [--raw=FOLDER] [--same=OUT2] [--slow=MS] [--no-pictures]
DRIVES: folders from make_drive.py (or an own recording: frames.txt, truth.txt, frames/). SIM: built from sim.c.
--real: the real clock. FAULT mix1, mix2 ...: several at random times, a phone that writes more or less often, a slower or faster display.
--raw: do not run anything, score the outputs FOLDER/DRIVE.FAULT.out of another run (QEMU).
--slow: the slowest read (400): a turn goes 3 s after its card, and nothing goes while a picture is being read.
--same: also compares with the report in OUT2 (real time against the fast clock): the same turns in the same order, and when.
Writes OUT/report.html, OUT/report.json, OUT/raw/*.out. Exit 0 only when the threshold is met: no wrong manoeuvre,
98 % of the manoeuvres and of the distances right. Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later."""
import bisect, concurrent.futures as cf, json, os, random, shutil, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, ".."))
import jar
LOOK, HOLD, LAG = 250, 3000, 1500       # the JAR's look; the filter's hold; how old a shown distance may be
FAULTS = ["clean", "gone_2s", "gone_6s", "drops", "freeze", "late", "slow_read", "black", "blind", "call", "google", "google_card",
          "restart", "replug", "flap", "noname", "blink", "stuck", "window", "frozen", "norecord", "nosession", "config"]
# what the JAR hands on for a turn (CarPlayManeuverMapper's numbers), written down here a second time on purpose
WANT = {"straight": (3, 0), "keep_left": (13, -45), "keep_right": (14, 45), "slight_left": (49, -45), "left": (1, -90), "sharp_left": (47, -135),
        "slight_right": (50, 45), "right": (2, 90), "sharp_right": (48, 135), "uturn_left": (4, -180), "uturn_right": (4, 180)}


def want(turn, angle):
    """All (type, angle, street) that count as right for a turn."""
    if turn == "roundabout": return {(28, angle, "")}
    if turn == "exit_number": return {(3, 0, "Exit %d" % angle)}
    if turn == "arrive": return {(12, 0, ""), (3, 0, "")}       # far from the end: straight on
    if turn.startswith("keep"): return {WANT[turn] + ("",), WANT[turn.replace("keep", "slight")] + ("",)}     # a fork and a slight turn
    return {WANT[turn] + ("",)}


def fits(v, turn, angle):
    return v[:3] in want(turn, angle) or turn == "roundabout" and v[0] == 28 and abs(v[1] - angle) <= 11


def phone(app="Waze", rg=0, m=0, left=4000):
    t = ("@cluster_cp\nsession_active:b:true\nroute_state:n:1\ndestination:s:Home\ncurrent_road:s:\nsource_name:s:%s\ndistance_remaining:n:%d\n"
         "time_remaining:n:500\neta:n:1\ndistance_units:n:0\nsource_supports_rg:n:%d\ndist_to_maneuver:n:%d\ndist_to_maneuver_units:n:0\n"
         "lane_guidance_showing:n:0\n" % (app, left, rg, m))
    if rg: t += "slot_0_iap_idx:n:3\nslot_0_type:n:1\nslot_0_driving_side:n:0\nslot_0_junction_type:n:0\nslot_0_exit_angle:n:-90\n"
    return t + "slot_count:n:%d\ncurrent_slot:n:%d\nlane_active:b:false\n" % (rg, rg - 1)


def guided(a, t):
    """The metres the phone's own guidance that began at a gives at t. Never the same twice: the JAR hands on changes only."""
    return 700 + a // 125 % 397 * 10 - 50 * ((t - a) // 1000)


def build(src, name, fault, dst):
    """Writes dst/timeline.txt with one fault in it. Returns what is on the display, [(ms, picture, turn, angle, m, n)],
    the times (from, to) in which the phone guides itself, and those in which its video stands still."""
    base = os.path.join(src, name)
    fr = [l.split() for l in open(base + "/frames.txt")]
    tr = [l.split() for l in open(base + "/truth.txt")]
    assert [a[0] for a in fr] == [a[0] for a in tr]
    rows = [(int(a[0]), "%s/%s" % (name, a[1]), b[1], int(b[2]), int(b[3]), int(b[4])) for a, b in zip(fr, tr)]
    step = rows[-1][0] - rows[-2][0]
    end = rows[-1][0] + step
    rnd = random.Random(name + fault)
    app = ["Waze"]
    guides, off, still, ev, every, first, end0 = [], [], [], [(0, "map 1")], 2130, 40, end
    none = lambda k, t: (t, "extra/frames/%s.wns" % k, "none", 0, 0, 0)

    def cover(rows, kind, a, b):
        out, on = [], False
        for r in rows:
            if a <= r[0] < b:
                if not on: out.append(none(kind, r[0])); on = True
            else: out.append(r)
        return out
    plan = [(fault, max(9000, end * 45 // 100))]
    if fault.startswith("mix"):                 # some all the way, then one after another
        plan = [(f, 0) for f in ("drops", "late") if rnd.random() < .3]
        every, first = rnd.choice((330, 1000, 2130, 5170)), rnd.randint(1, 249)
        t = rnd.randint(5000, 12000)
        while t < end - 6000:
            plan.append((rnd.choice([f for f in FAULTS if f not in ("clean", "drops", "late", "slow_read", "noname", "blink", "stuck", "window", "frozen", "norecord", "nosession", "config")]), t)); t += rnd.randint(14000, 22000)
    for fault, mid in plan:
        if fault == "gone_2s": rows = cover(rows, "empty", mid, mid + 2000)
        if fault == "gone_6s": rows = cover(rows, "empty", mid, mid + 6000)
        if fault == "blink":                    # the card away for less than half a second, again and again
            for a in range(6000, end - 2000, 3000): rows = cover(rows, "empty", a, a + 400)
        if fault == "window":                   # the map's window itself away, as seen in a car: black, the card with it
            for a in range(6000, end - 2000, 4000): rows = cover(rows, "black", a, a + 900)
        if fault == "noname": app[0] = ""       # the phone does not say which app it is
        if fault == "flap":                     # another app guides for a moment, three times
            guides += [(mid + 2500 * i, mid + 2500 * i + 1000) for i in range(3)]
        if fault == "black": rows = cover(rows, "black", mid, mid + 5000)
        if fault == "call": rows = cover(rows, "call", mid, mid + 8000)
        if fault == "drops": rows = [r for i, r in enumerate(rows) if not i or rnd.random() > .4]
        if fault in ("freeze", "frozen", "config"):       # the video stops for 4 s, or nearly to the end; on a whole picture, not on one between two cards
            i = next((i for i in range(1, len(rows)) if rows[i][0] >= mid - 200 and rows[i][2:] == rows[i - 1][2:]), 0)
            a = rows[i][0]; b = a + 4000 if fault == "freeze" else max(a + 10000, end - 8000)
            rows = [r for r in rows if not a < r[0] < b]
            still.append((a, b)); ev += [(a, "video 2" if fault == "config" else "video 0"), (b, "video 1")]
        if fault == "late": rows = [rows[0]] + [(r[0] + 700,) + r[1:] for r in rows[1:]]; end = end0 + 700
        if fault == "blind": ev += [(mid, "blind 1"), (mid + 4000, "blind 0")]; off.append((mid, mid + 4000))
        stuck = mid if fault == "stuck" else 0          # fails until the display is opened anew: at once, but not twice in 30 s
        if stuck: off.append((mid, max(mid + 6000, 32500)))
        if fault in ("google", "google_card"):
            if fault == "google": rows = cover(rows, "google", mid, mid + 10000)
            guides.append((mid, mid + 10000))
        if fault == "norecord":                 # a new start of the car: no file until an app that guides comes
            ev.append((0, "nofile 1")); off.append((0, 5000)); every = 0; guides.append((mid, mid + 10000))
        if fault == "nosession":                # the phone connected, connects again with the map still on, and never says a word
            open_off = [(40, "state states/off"), (mid, "state states/off")]; ev += open_off; every = 0; off += [(0, 4500), (mid, mid + 4500)]
        if fault == "restart":                  # waze_nav.sh waits twice as long each time
            ev.append((mid + 130, "crash")); off.append((mid + 130, mid + 130 + (5000 << sum(e[1] == "crash" for e in ev))))
        if fault == "replug": ev += [(mid, "map 0"), (mid + 7000, "map 1")]; off.append((mid, mid + 7000))
    gone = [(m, m + 7000) for f, m in plan if f == "replug"]
    shutil.rmtree(dst, ignore_errors=True); os.makedirs(dst + "/states")
    if stuck: open(dst + "/stuck", "w").write(str(stuck))
    k = 0
    if fault == "nosession": open(dst + "/states/off", "w").write("@cluster_cp\nsession_active:b:false\n")
    for t in range(first, end, every) if every else ():              # the phone writes its route now and then: every time over our turn
        if any(a <= t < b for a, b in guides) or any(a <= t < b for a, b in gone): continue
        open(dst + "/states/w%d" % k, "w").write(phone(app[0], left=9000 - t // 20)); ev.append((t, "state states/w%d" % k)); k += 1
    for a, b in guides:
        for t in range(a, b, 1000):
            open(dst + "/states/g%d" % t, "w").write(phone("Google Maps", 1, guided(a, t))); ev.append((t, "state states/g%d" % t))
        open(dst + "/states/back", "w").write(phone(app[0])); ev.append((b, "state states/back"))
    for mid, _ in gone:
        open(dst + "/states/off", "w").write("@cluster_cp\nsession_active:b:false\nslot_count:n:0\ncurrent_slot:n:-1\nlane_active:b:false\n")
        ev.append((mid, "state states/off"))
    ev += [(r[0], "frame ../../drives/" + r[1]) for r in rows]
    ev.append((end + 4000, "end"))              # the last picture stays; long enough for a turn to go
    rows.append(none("empty", end)); ev.append((end, "frame ../../drives/extra/frames/empty.wns"))
    ev.sort(key=lambda e: e[0])
    open(dst + "/timeline.txt", "w").writelines("%d %s\n" % e for e in ev)
    return rows, guides, off, still, end + 4000


def outputs(text):
    states, reads, over = [], [], None
    for l in text.splitlines():
        p = l.split(" ", 2)
        if p[0] == "@S": states.append((int(p[1]), (p[2] if len(p) > 2 else "").replace("\\n", "\n")))
        elif p[0] == "@R": reads.append((int(p[1]), p[2]))
        elif p[0] == "@E": over = int(p[1])
    return states, reads, over


def hud(states, lines):
    """What the JAR hands on over time: [(ms, None or (type, angle, street, metres))]."""
    out, on, man, dist, passed = [], False, None, None, None
    # what HudTurnFeed and FarDistanceCarPlay make of it: 0 is dropped, and a new manoeuvre's distance that reads like the
    # last of the one before is taken for a repeat of that
    reads = lambda m: 0 if m < 0 else (m + 5) // 10 * 10 if m < 995 else (m + 50) // 100 * 100
    arrow = lambda v: ({49: 13, 50: 14}.get(v[0], v[0]),) + v[1:]
    for (t, _), ls in zip(states, lines):
        for l in ls:
            w = l.split()
            if w[0] == "start": on = True
            elif w[0] == "stop": on, man, dist, passed = False, None, None, None
            elif w[0] == "maneuver":
                new = (int(w[1]), int(w[3]), l.split("road '", 1)[1][:-1])
                if man and arrow(man) != arrow(new) and dist is not None: passed, dist = reads(dist), None
                man = new
            elif w[0] == "distance" and int(w[1]) and reads(int(w[1])) != passed: dist, passed = max(0, int(w[1])), None
        v = man + (dist,) if on and man else None
        if not out or out[-1][1] != v: out.append((t, v))
    return out


def score(rows, guides, off, still, end, shown, slow=400):
    """At every look of the JAR: is what it shows what the display said, or said a moment ago?"""
    times, st = [r[0] for r in rows], [t for t, _ in shown]
    now = lambda t: rows[max(0, bisect.bisect_right(times, t) - 1)]
    r = dict(looks=0, right=0, held=0, wrong=0, empty=0, silent=0, slant=0, dist=0, dist_right=0, no_dist=0, dist_err=[], late=[], missed=[], man=0, guide=0, guide_bad=0, stale=0)
    marks, first, seen = [], {}, {}
    begins = {}                                 # the first picture of each manoeuvre
    for x in rows:
        if x[2] != "none": begins.setdefault(x[5], x)
    for t in range(0, end, LOOK):
        i = bisect.bisect_right(st, t) - 1
        v = shown[i][1] if i >= 0 else None
        g = [x for x in guides if x[0] <= t < x[1]]
        if g or any(b <= t < b + 500 for _, b in guides):
            if g and t >= g[0][0] + 500:
                r["guide"] += 1
                if not (v and v[0] == 1 and v[3] == guided(g[0][0], t)): r["guide_bad"] += 1; marks.append((t, "wrong"))
                else: marks.append((t, "phone"))
            else: marks.append((t, "phone"))
            continue
        cur = now(t)
        blind = any(a <= t < b for a, b in off) or any(a + 2000 <= t < b for a, b in still)      # may it be empty?
        if cur[2] != "none" and not blind: seen.setdefault(cur[5], [t, t, cur]); seen[cur[5]][1] = t
        r["looks"] += 1
        if v is None:
            r["empty" if cur[2] == "none" or blind else "silent"] += 1
            marks.append((t, "empty" if cur[2] == "none" or blind else "silent")); continue
        if any(a + HOLD + slow <= t < b for a, b in still):     # the picture still says so, but it is an old one
            r["stale"] += 1; r["wrong"] += 1; marks.append((t, "wrong")); continue
        ok = cur[2] != "none" and fits(v, cur[2], cur[3])
        lo = max(0, bisect.bisect_right(times, t - HOLD - slow) - 1)
        past = rows[lo:bisect.bisect_right(times, t)]
        if ok and not blind:
            first.setdefault(cur[5], t)
            r["right"] += 1; r["dist"] += 1
            near = rows[max(0, bisect.bisect_right(times, t - LAG) - 1):bisect.bisect_right(times, t)]
            said = [x[4] for x in near if x[5] == cur[5]]
            m = next((v[3] - k for k in (0, 1, 2, 3, -1, -2, -3) if v[3] and v[3] - k in said), v[3])      # a few metres more in turn: wn_state.h
            if m is None: r["no_dist"] += 1; r["dist"] -= 1; marks.append((t, "nodist")); continue
            d_ok = m in said
            r["dist_right"] += d_ok; r["dist_err"].append(abs(m - cur[4]))
            marks.append((t, "right" if d_ok else "distance"))
        elif any(x[2] != "none" and fits(v, x[2], x[3]) for x in past): r["held"] += 1; marks.append((t, "held"))
        # a new card's first picture may still show the card before it (make_drive.py), also when a call hid that one until then
        elif any(x is begins.get(x[5]) and x[5] - 1 in begins and fits(v, *begins[x[5] - 1][2:4]) for x in past): r["held"] += 1; marks.append((t, "held"))
        elif v[0] == 28 and any(x[2] == "roundabout" and abs(v[1] - x[3]) <= 25 for x in past): r["slant"] += 1; marks.append((t, "held"))    # the right roundabout, its exit one step (22.5 degrees) aside
        else: r["wrong"] += 1; marks.append((t, "wrong"))
    for n, (a, b, c) in seen.items():
        r["man"] += 1
        if n in first: r["late"].append(first[n] - a)
        else: r["missed"].append("%s (%.1f s on the display)" % (c[2], (b - a) / 1000 + LOOK / 1000))
    return r, marks


def blinks(rows, shown):
    """How often did a turn go away from the head-up display while the map's window was away for a moment and the same turn
    was on the card before and after? Empty for a single look of the JAR is something else: the phone's own record, read
    before ours was back."""
    st, n = [t for t, _ in shown], 0
    for i in range(1, len(rows) - 1):
        if "/black." not in rows[i][1] or rows[i - 1][2] == "none" or rows[i - 1][5] != rows[i + 1][5] or rows[i + 1][0] - rows[i][0] > 1200: continue
        a = bisect.bisect_right(st, rows[i][0]) - 1; b = bisect.bisect_right(st, rows[i + 1][0]) - 1
        n += a >= 0 and shown[a][1] is not None and any(v is None and u[0] - t > LOOK for (t, v), u in zip(shown[a:b + 1], shown[a + 1:b + 2]))
    return n


def turns(h, least=1000, gap=2500):
    """The turns shown, one after another; a gap below that is the phone's record in between, or a display
    that could not be read. One shown for less than a second is left out: it may be in one run only."""
    out, gone = [], None                        # [from, turn, to]
    for i, (t, v) in enumerate(h):
        if v is None: gone = t; continue
        k, to = tuple(v[:3]), h[i + 1][0] if i + 1 < len(h) else t + 9999
        if out and out[-1][1][0] == k[0] and out[-1][1][2] == k[2] and abs(out[-1][1][1] - k[1]) <= 1 and (gone is None or t - gone < gap): out[-1][2] = to
        else: out.append([t, k, to])
        gone = None
    return [(a, k) for a, k, to in out if to - a >= least]


def same(a, b):
    b = dict(((x["drive"], x["fault"]), x) for x in b)
    n = bad = 0; apart = []
    long = lambda s: len([m for m in s["missed"] if float(m.split("(")[1].split()[0]) > 1])      # on the display for a second or less: chance
    for x in a:
        y = b.get((x["drive"], x["fault"]))
        if not y: continue
        n += 1
        for least, gap in ((1000, 2500), (1500, 2500), (1000, 3000)):      # one that lasts, or is away, just about so long: in one run it is, in the other not
            p, q = turns(x["hud"], least, gap), turns(y["hud"], least, gap)
            near = len(p) == len(q) and all(u[0] == v[0] and abs(u[1] - v[1]) <= 11 and u[2] == v[2] for (_, u), (_, v) in zip(p, q))
            if near: break
        sx, sy = x["score"], y["score"]
        if not near or sx["wrong"] != sy["wrong"] or long(sx) != long(sy) or sx["guide_bad"] != sy["guide_bad"]:
            bad += 1; print("DIFFERENT %s.%s: %s | %s" % (x["drive"], x["fault"], p, q))
        else: apart += [abs(s - t) for (s, _), (t, _) in zip(p, q)]
    print("compared with the other run: %d drives, %d different, turns shown at most %d ms apart" % (n, bad, max(apart or [0])))
    return dict(runs=n, different=bad, apart=max(apart or [0]))


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    o = dict((x[2:].split("=", 1) + ["1"])[:2] for x in sys.argv[1:] if x.startswith("--"))
    src, out, sim = os.path.abspath(a[0]), os.path.abspath(a[1]), a[2] if len(a) > 2 else None
    names = o["only"].split(",") if "only" in o else sorted(n for n in os.listdir(src) if os.path.exists(os.path.join(src, n, "truth.txt")))
    faults = o["faults"].split(",") if "faults" in o else FAULTS
    for n in ("raw", "runs"): os.makedirs(os.path.join(out, n), exist_ok=True)
    link = os.path.join(out, "drives")
    if os.path.islink(link): os.unlink(link)
    os.symlink(src, link)
    jobs = []
    for n in names:
        for f in faults:
            if n in ("negatives", "no_route") and f not in ("clean", "google", "google_card"): continue
            key = n + "." + f
            d = os.path.join(out, "runs", key)
            jobs.append((n, f, key, d) + build(src, n, f, d))
    if o.get("build"): return 0

    def go(j):
        w = j[3] + "/work"; os.makedirs(w, exist_ok=True)
        cmd = [sim, j[3], w, "--mode=show", "--log=" + w + "/log", "--every=" + o.get("every", "400")]
        if "real" in o: cmd.append("--real")
        if os.path.exists(j[3] + "/stuck"): cmd.append("--stuck=" + open(j[3] + "/stuck").read())
        cost = random.Random(j[2]).choice((5, 40, 90, 200, 400)) if j[1].startswith("mix") else 500 if j[1] == "slow_read" else 40
        cmd.append("--cost=%d" % cost)
        if "real" in o: cmd.pop(); cmd += ["--cost=500"] if j[1] == "slow_read" else []
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode: raise SystemExit("%s: exit %d\n%s" % (j[2], p.returncode, p.stderr[-2000:]))
        open(os.path.join(out, "raw", j[2] + ".out"), "w").write(p.stdout)
    if "raw" not in o:
        with cf.ThreadPoolExecutor(200 if "real" in o else os.cpu_count()) as ex: list(ex.map(go, jobs))
    raw = o.get("raw", os.path.join(out, "raw"))
    got = [outputs(open(os.path.join(raw, j[2] + ".out"), errors="replace").read()) for j in jobs]
    for j, g in zip(jobs, got):
        if g[2] is None: raise SystemExit(j[2] + ": the run did not reach its end")
    parsed = jar.run([[s for _, s in g[0]] for g in got])
    res = []
    for j, g, ls in zip(jobs, got, parsed):
        sh = hud(g[0], ls)
        r, marks = score(j[4], j[5], j[6], j[7], j[8], sh, int(o.get("slow", 400)))
        r["blinks"] = blinks(j[4], sh)
        res.append(dict(drive=j[0], fault=j[1], end=j[8], rows=j[4], reads=g[1], hud=sh, states=g[0], marks=marks, score=r))
    tot = dict((k, sum(x["score"][k] for x in res)) for k in ("man", "looks", "right", "held", "wrong", "silent", "slant", "dist", "dist_right", "no_dist", "guide", "guide_bad", "blinks", "stale"))
    tot["missed"] = sum(len(x["score"]["missed"]) for x in res)
    late = sorted(l for x in res for l in x["score"]["late"]); err = [e for x in res for e in x["score"]["dist_err"]]
    tot["late_mid"], tot["late_max"] = (late[len(late) // 2], late[-1]) if late else (0, 0)
    tot["err_mean"] = sum(err) / len(err) if err else 0
    shown = tot["right"] + tot["held"] + tot["wrong"]
    tot["man_pct"] = 100 * (shown - tot["wrong"]) / shown if shown else 100
    tot["dist_pct"] = 100 * tot["dist_right"] / tot["dist"] if tot["dist"] else 100
    bare = [x["drive"] + "." + x["fault"] for x in res if x["score"]["no_dist"] > 2]
    if bare: print("NO DISTANCE: a turn stood without its number in " + " ".join(bare))
    tot["pass"] = not bare and not tot["wrong"] and not tot["guide_bad"] and tot["man_pct"] >= 98 and tot["dist_pct"] >= 98 and bool(tot["dist"]) and not tot["blinks"]
    for x in res:
        s = x["score"]
        if s["wrong"] or s["missed"] or s["guide_bad"] or s["dist_right"] < .98 * s["dist"] or len(res) < 20:
            print("%-28s manoeuvres %d, missed %s; looks: right %d, held %d, wrong %d, silent %d; distance %d/%d, none %d; phone's own %d, disturbed %d" % (
                x["drive"] + "." + x["fault"], s["man"], s["missed"] or 0, s["right"], s["held"], s["wrong"], s["silent"], s["dist_right"], s["dist"], s["no_dist"], s["guide"], s["guide_bad"]))
    if tot["blinks"]: print("BLINKS: a turn went away with the map's window %d times" % tot["blinks"])
    if tot["stale"]: print("STALE: a turn of a video that stands still was shown at %d looks" % tot["stale"])
    if tot["slant"]: print("roundabouts with the exit 12 to 25 degrees aside: %d of %d looks" % (tot["slant"], tot["looks"]))
    print("%d runs, %d manoeuvres: %d missed; shown turns right %.2f %% (%d wrong), distances right %.2f %% (mean difference to the display %.0f m), first shown after %.1f s (at most %.1f s); phone's own guidance disturbed %d of %d: %s" % (
        len(res), tot["man"], tot["missed"], tot["man_pct"], tot["wrong"], tot["dist_pct"], tot["err_mean"], tot["late_mid"] / 1000, tot["late_max"] / 1000,
        tot["guide_bad"], tot["guide"], "PASS" if tot["pass"] else "FAIL"))
    json.dump(dict(total=tot, runs=[dict(drive=x["drive"], fault=x["fault"], score=x["score"], hud=x["hud"]) for x in res]), open(out + "/report.json", "w"))
    if "same" in o: tot["same"] = same(res, json.load(open(o["same"] + "/report.json"))["runs"])
    if "no-pictures" not in o:
        import report
        report.write(out, src, res, tot, "real" in o)
    return 0 if tot["pass"] and tot.get("same", {"different": 0})["different"] == 0 else 1


if __name__ == "__main__": sys.exit(main())
