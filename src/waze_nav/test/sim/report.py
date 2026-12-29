"""The page of run.py: the pictures of a drive, what was read, the state file, what the JAR makes of it, a simple drawing
of a head-up display and a time line. An imitation: how Audi really draws it, only the car shows.
Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later."""
import concurrent.futures as cf, json, os, subprocess, tempfile
here = os.path.dirname(os.path.abspath(__file__))


def pictures(out, src, names):
    """drives' .wns as .jpg under OUT/pictures (kept when they are there and newer)."""
    from PIL import Image
    tool = os.path.join(out, "unshot")
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu99", "-O2", "-I", here + "/../..", here + "/../../tools/unshot.c", here + "/../../wn_shot.c", here + "/../../wn_reader.c", "-lm", "-o", tool], check=True)
    todo = []
    for n in sorted(names):
        s, d = os.path.join(src, n), os.path.join(out, "pictures", n)
        j = d[:-4] + ".jpg"
        if not os.path.exists(j) or os.path.getmtime(j) < os.path.getmtime(s): todo.append((s, j))

    def some(part):
        with tempfile.TemporaryDirectory() as d:
            for i, (s, _) in enumerate(part): os.symlink(s, "%s/%d.wns" % (d, i))
            subprocess.run([tool] + ["%s/%d.wns" % (d, i) for i in range(len(part))], check=True, stdout=subprocess.DEVNULL)
            for i, (_, j) in enumerate(part):
                os.makedirs(os.path.dirname(j), exist_ok=True)
                Image.open("%s/%d.wns.pgm" % (d, i)).resize((960, 360)).save(j, quality=70)
    with cf.ThreadPoolExecutor(os.cpu_count()) as ex: list(ex.map(some, [todo[i:i + 40] for i in range(0, len(todo), 40)]))


def write(out, src, res, tot, real):
    pictures(out, src, {r[1] for x in res for r in x["rows"]})
    data = []
    for x in res:
        s = x["score"]
        reads = [[t, " ".join(r.split(" ")[1:])] for t, r in x["reads"]]
        data.append(dict(drive=x["drive"], fault=x["fault"], end=x["end"], rows=[[r[0], r[1][:-4] + ".jpg"] + list(r[2:]) for r in x["rows"]], reads=reads, hud=x["hud"],
                         states=[[t, b.rstrip()[:1500]] for t, b in x["states"]], marks=x["marks"],
                         score=dict((k, s[k]) for k in ("man", "right", "held", "wrong", "silent", "dist", "dist_right", "no_dist", "guide", "guide_bad", "missed")),
                         late=max(s["late"] or [0]), err=round(sum(s["dist_err"]) / len(s["dist_err"])) if s["dist_err"] else 0))
    page = open(here + "/report.html", encoding="utf-8").read()
    page = page.replace("/*DATA*/null", json.dumps(dict(total=tot, real=real, runs=data), ensure_ascii=False).replace("</", "<\\/"))
    open(out + "/report.html", "w", encoding="utf-8").write(page)
    print("page: " + out + "/report.html")
