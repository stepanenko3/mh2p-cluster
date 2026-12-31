#!/usr/bin/env python3
"""Draws cockpit pictures with a turn card, for the reader's tests: own shapes, own maps, no photos.

    python3 make_frames.py OUT FONT.ttf [--count N] [--seed S] [--h264] [--negative | --signs | --light | --more | --small | --lanes |
                           --roads | --bare | --glass | --glow | --day | --half | --night | --messages]

Writes OUT/*.pgm and OUT/truth.txt (name|turn|angle|metres). Needs Pillow and numpy, --h264 also PyAV.
Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
"""
import argparse, math, os, random
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

SS = 4                      # drawn larger, then shrunk
W, H = 960, 440             # the part of the 1920x720 picture around the card


def arc(cx, cy, r, a0, a1, n=24):
    """angles in degrees, 0 up, clockwise"""
    return [(cx + r * math.sin(math.radians(a0 + (a1 - a0) * i / n)),
             cy - r * math.cos(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


HALF = ("half right", "half left", "wave", "zigzag", "step", "corner")


def turn_shape(name, angle=0):
    """(way, dim ways): points in a box of about 1 x 1, y down; the way ends at the head's base."""
    m = -1 if "left" in name else 1
    f = lambda pts: [(m * x, y) for x, y in pts]
    if name == "straight":
        return [(0, 1), (0, .28)], []
    if name.startswith("slight"):
        return f([(-.2, 1), (-.2, .62)] + [(-.17, .54), (.12, .25)]), []
    if name.startswith("bend"):         # a slight turn as the lanes show it: a bow, its head 60 degrees aside
        return f([(-.2, 1)] + arc(.22, .5, .42, -90, -30)), []
    if name.startswith("keep"):
        # a fork; its way out points about 50 degrees aside (as waze-hud's author read it off a car)
        return f([(-.2, 1), (-.2, .62), (-.16, .52), (.12, .3)]), [f([(-.2, .62), (-.2, .1)])]
    if name in ("left", "right"):
        return f([(-.4, 1)] + arc(.02, .62, .42, -90, 0) + [(.16, .2)]), []
    if name.startswith("sharp"):
        return f([(-.35, 1), (-.35, .3)] + arc(-.17, .25, .18, -90, 40, 10) + [(.22, .52)]), []
    if name.startswith("uturn"):
        return f([(-.3, 1), (-.3, .32)] + arc(0, .32, .3, -90, 90) + [(.3, .5)]), []
    if name == "hook":                  # a U-turn whose way in ends above the head
        return arc(0, .28, .26, 150, -90) + [(-.26, .75)], []
    if name == "open ring":             # three quarters round, the rest not visible
        return [(0, 1), (0, .68)] + arc(0, .42, .26, 180, 450, 40) + [(.36, .42)], []
    if name in HALF:                    # a small roundabout of which only the way through shows, and lines that only look like it
        m, k, end = (-1 if name.endswith("left") else 1), .2, [(0, .3), (0, .24)]
        if name.startswith("half"): mid = arc(0, .54, k, 180, 0)
        elif name == "wave": mid = arc(0, .7, .15, 180, 0) + arc(0, .4, .15, 180, 360)
        elif name == "zigzag": mid = [(0, .82), (.24, .66), (-.2, .5), (0, .32)]
        elif name == "step": mid = [(0, .72), (.24, .72), (.24, .36), (0, .36)]
        else: mid = [(0, .8), (.42, .56), (0, .32)]                     # corner
        return [(m * x, y) for x, y in [(0, 1)] + mid + end], []
    if name in ("back", "back left"):   # the way back through a roundabout: the bright way begins on the ring, the rest of it is dim
        k, c, r = (1 if name == "back" else -1), (.08, .34), .27
        way, rest = arc(c[0], c[1], r, 140, -90, 40) + [(c[0] - r, .76)], arc(c[0], c[1], r, 140, 270, 20)
        return [(k * x, y) for x, y in way], [[(k * x, y) for x, y in rest]]
    if name == "roundabout":
        c, r = (0, .42), .26
        # right-hand traffic: in at the bottom (180), counter-clockwise to the exit
        end = angle if angle < 180 else angle - 360
        way = [(0, 1), (0, c[1] + r)] + arc(c[0], c[1], r, 180, end if end < 180 else end, 40)
        out = [(c[0] + k * math.sin(math.radians(angle)), c[1] - k * math.cos(math.radians(angle))) for k in (r, r + .1)]
        ring = arc(c[0], c[1], r, 0, 360, 60)
        return way + out, [ring]
    raise ValueError(name)


def draw_line(d, pts, w, fill):
    d.line(pts, fill=fill, width=int(w), joint="curve")
    for x, y in (pts[0], pts[-1]):
        d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=fill)


def draw_more(im, name, x, y, size, ink, dim, rnd, font, number=1):
    """Shapes seen in real captures that the plain set has not (drawn anew here)."""
    d = ImageDraw.Draw(im)
    if name == "flag":                  # a chequered ball with a pin on it
        r = size * .42
        ball = Image.new("L", im.size, 0)
        ImageDraw.Draw(ball).ellipse((x - r, y - r, x + r, y + r), fill=255)
        chk = Image.new("L", im.size, im.getpixel((int(x), int(y))))
        c, q = ImageDraw.Draw(chk), r / 2.4
        for i in range(-4, 4):
            for j in range(-4, 4):
                if (i + j) % 2:
                    c.polygon([(x + (i + u) * q + (j + v) * q * .2, y + (j + v) * q - (i + u) * q * .2)
                               for u, v in ((0, 0), (1, 0), (1, 1), (0, 1))], fill=ink)
        im.paste(chk, (0, 0), ball)
        d.ellipse((x - r, y - r, x + r, y + r), outline=ink, width=int(size * .04))
        d.ellipse((x + r * .3, y + r * .3, x + r * 1.1, y + r * 1.1), fill=dim)
    elif name == "number":              # a ring of arcs with the exit's number
        r, w = size * .36, int(size * .1)
        for k in range(3):
            d.arc((x - r, y - r, x + r, y + r), k * 120 + 10, k * 120 + 95, fill=ink, width=w)
        d.text((x, y), str(number), font=fonts(font, 500, int(size * .36)), fill=ink, anchor="mm")


SIGNS = ("warning", "warning line", "bang", "round bang", "limit", "no entry", "camera", "police", "car", "pin", "parking", "lights", "cone", "tool", "flag line", "clock")


def draw_sign(im, name, x, y, size, ink, bg, rnd, font):
    """What Waze puts on its other cards, where a turn's arrow would be: a warning, a camera, police, a place."""
    d = ImageDraw.Draw(im)
    s = size * rnd.uniform(.45, 1.35) / 2
    fill = rnd.choice((ink, rnd.randint(90, 200), rnd.randint(90, 200)))        # colours are greys here
    on = rnd.choice((bg, 0, 255)) if fill not in (0, 255) else 255 - fill
    line = max(3, int(s * rnd.uniform(.14, .26)))
    P = lambda *q: [(x + a * s, y + b * s) for a, b in q]
    B = lambda a, b, c, e: (x + a * s, y + b * s, x + c * s, y + e * s)
    say = lambda t, size, fill, dy=0: d.text((x, y + dy * s), t, font=fonts(font, 700, int(size * s)), fill=fill, anchor="mm")
    if name == "warning": d.polygon(P((0, -1), (1.1, .9), (-1.1, .9)), fill=fill); say("!", 1.3, on, .25)
    elif name == "warning line": d.line(P((0, -1), (1.1, .9), (-1.1, .9), (0, -1), (1.1, .9)), fill=ink, width=line, joint="curve"); say("!", 1.2, ink, .25)
    elif name == "bang": say("!", 2.6, ink)
    elif name == "round bang": d.ellipse(B(-1, -1, 1, 1), fill=fill); say("!", 1.6, on)
    elif name == "limit": d.ellipse(B(-1, -1, 1, 1), fill=255, outline=fill if fill != 255 else 100, width=line); say(str(rnd.randint(1, 13) * 10), .9, 0)
    elif name == "no entry": d.ellipse(B(-1, -1, 1, 1), fill=fill); d.rectangle(B(-.65, -.2, .65, .2), fill=on)
    elif name == "camera": d.rounded_rectangle(B(-1, -.6, 1, .7), int(.2 * s), fill=fill); d.rectangle(B(-.4, -.85, .4, -.5), fill=fill); d.ellipse(B(-.45, -.4, .45, .5), fill=on)
    elif name == "police": d.polygon(P((0, -1), (.9, -.7), (.8, .3), (0, 1), (-.8, .3), (-.9, -.7)), fill=fill); say("*", 2, on, .3)
    elif name == "car": d.rounded_rectangle(B(-1, -.2, 1, .5), int(.2 * s), fill=fill); d.polygon(P((-.6, -.2), (-.4, -.7), (.4, -.7), (.6, -.2)), fill=fill); d.ellipse(B(-.75, .3, -.25, .8), fill=ink); d.ellipse(B(.25, .3, .75, .8), fill=ink)
    elif name == "pin": d.ellipse(B(-.7, -1, .7, .4), fill=fill); d.polygon(P((-.62, 0), (.62, 0), (0, 1.1)), fill=fill); d.ellipse(B(-.28, -.58, .28, -.02), fill=on)
    elif name == "parking": d.rounded_rectangle(B(-.9, -.9, .9, .9), int(.25 * s), fill=fill); say("P", 1.6, on)
    elif name == "lights": d.rounded_rectangle(B(-.45, -1, .45, 1), int(.2 * s), fill=fill); [d.ellipse(B(-.25, k - .25, .25, k + .25), fill=on) for k in (-.62, 0, .62)]
    elif name == "cone": d.polygon(P((-.15, -1), (.15, -1), (.7, .8), (-.7, .8)), fill=fill); d.rectangle(B(-1, .8, 1, 1), fill=fill); d.rectangle(B(-.38, .05, .38, .3), fill=on)
    elif name == "tool": d.line(P((-.8, .8), (.4, -.4)), fill=ink, width=line * 2); d.ellipse(B(0, -1, 1, 0), outline=ink, width=line)
    elif name == "flag line": d.line(P((-.6, 1), (-.6, -1)), fill=ink, width=line); d.polygon(P((-.6, -1), (.8, -.6), (-.6, -.1)), fill=ink)
    else: d.ellipse(B(-1, -1, 1, 1), outline=ink, width=line); d.line(P((0, -.6), (0, 0), (.45, .3)), fill=ink, width=line)


def draw_turn(im, name, angle, x, y, size, ink, dim, rnd, open_head=False, swept=False):
    d = ImageDraw.Draw(im)
    way, dims = turn_shape(name, angle)
    w = size * rnd.uniform(.115, .14)
    P = lambda pts: [(x + px * size, y + (py - .5) * size) for px, py in pts]
    for q in dims:
        draw_line(d, P(q), w, dim)
    way = P(way)
    draw_line(d, way, w, ink)
    (x0, y0), (x1, y1) = way[-2], way[-1]
    k = math.hypot(x1 - x0, y1 - y0)
    ux, uy = (x1 - x0) / k, (y1 - y0) / k
    hw, hl = size * rnd.uniform(.17, .2), size * rnd.uniform(.24, .28)
    if open_head:                       # two barbs, as other apps draw it
        t = (x1 + ux * hl * .6, y1 + uy * hl * .6)
        draw_line(d, [way[-1], t], w, ink)
        for q in (-1, 1):
            draw_line(d, [t, (t[0] - (ux - q * uy) * size * .32, t[1] - (uy + q * ux) * size * .32)], w, ink)
        return
    if swept:                           # filled, its barbs drawn back beside the line
        P = lambda a, b: (x1 + (ux * a - uy * b) * size, y1 + (uy * a + ux * b) * size)
        head = [P(.2, 0), P(-.06, .24), P(-.1, .2), P(0, .06), P(0, -.06), P(-.1, -.2), P(-.06, -.24)]
        d.polygon(head, fill=ink)
        draw_line(d, head + head[:1], w * .3, ink)
        return
    tri = [(x1 - uy * hw, y1 + ux * hw), (x1 + uy * hw, y1 - ux * hw), (x1 + ux * hl, y1 + uy * hl)]
    d.polygon(tri, fill=ink)
    draw_line(d, tri + tri[:1], w * .3, ink)


def draw_map(rnd, day):
    land, water, park, road = ((238, 205, 215, 255) if day else (33, 72, 95, 105))
    im = Image.new("L", (W, H), land + rnd.randint(-8, 8))
    d = ImageDraw.Draw(im)
    for _ in range(rnd.randint(2, 5)):
        cx, cy, r = rnd.randint(0, W), rnd.randint(0, H), rnd.randint(60, 260)
        d.polygon([(cx + r * rnd.uniform(.5, 1.3) * math.cos(a), cy + r * rnd.uniform(.4, 1) * math.sin(a))
                   for a in np.linspace(0, 6.28, rnd.randint(5, 11))], fill=rnd.choice((water, park)))
    for _ in range(rnd.randint(5, 14)):
        a = [(rnd.randint(-50, W + 50), rnd.randint(-50, H + 50)) for _ in range(rnd.randint(2, 4))]
        d.line(a, fill=road, width=rnd.randint(3, 13), joint="curve")
    d.line([(rnd.randint(0, W), H), (rnd.randint(0, W), rnd.randint(0, H)), (rnd.randint(0, W), 0)], fill=170, width=14, joint="curve")
    return im


def glass(rnd, font, name, angle, num, unit, glow=False, by_day=False):
    """What the phone draws over the cockpit's map: a card that lets a little of the map through, its edge a line of one
    pixel, by day as white as the land around it; the arrival's line in a card of its own under it. glow: the route runs under the card near the arrow and darkens the
    white around it, by some 35 greys and without an edge. by_day: it runs right under a roundabout's number; the flag has no dark rim then,
    and on the last metres it stands in the middle of the card, above the distance."""
    middle = by_day and name == "flag" and rnd.random() < .5
    glow = glow or by_day
    day = glow or rnd.random() < .6
    im = Image.new("L", (W, H), 251 if day else 42)
    d = ImageDraw.Draw(im)
    for _ in range(rnd.randint(8, 20)):
        a = [(rnd.randint(-50, W + 50), rnd.randint(-50, H + 50)) for _ in range(rnd.randint(2, 4))]
        if rnd.random() < .4 and len(a) > 2: d.polygon(a, fill=rnd.choice((227, 219, 232)) if day else rnd.choice((50, 64, 90)))
        else: d.line(a, fill=rnd.choice((227, 193, 212)) if day else rnd.choice((75, 90, 105)), width=rnd.randint(3, 26), joint="curve")
    ink, base, k = (0, 250, .06) if day else (255, 58, .12)
    dim = rnd.choice((40, 24, 4, 0))        # the roads not to take: hardly to be seen on most of these cards
    cw, street = rnd.choice((426, 480)), rnd.random() < .7
    ch = rnd.choice((176, 186, 208)) if street else rnd.choice((76, 118))
    if middle: ch, street = 122, False
    x, y = rnd.randint(4, W - cw - 4), rnd.randint(4, H - ch - 180)
    im = im.convert("F")
    for n, (h, top) in enumerate(((ch, y), (58, y + ch + rnd.randint(40, 110)))):
        rad = min(h // 2, 52)
        under = np.asarray(im.crop((x, top, x + cw, top + h)).convert("L").filter(ImageFilter.GaussianBlur(18)), float)
        big = Image.new("L", (cw * SS, h * SS), 0)
        ImageDraw.Draw(big).rounded_rectangle((0, 0, cw * SS - 1, h * SS - 1), rad * SS, fill=255)
        mask = np.asarray(big.resize((cw, h), Image.BOX), float) / 255
        inner = Image.new("L", (cw * SS, h * SS), 0)
        ImageDraw.Draw(inner).rounded_rectangle((SS, SS, (cw - 1) * SS - 1, (h - 1) * SS - 1), (rad - 1) * SS, fill=255)
        line = mask - np.asarray(inner.resize((cw, h), Image.BOX), float) / 255
        ground = base + (under - (246 if day else 48)) * k
        if glow and not n:
            gy, gx = np.mgrid[0:h, 0:cw]
            far = ((gx - rnd.uniform(110, 240)) / rnd.uniform(130, 240)) ** 2 + ((gy - rnd.uniform(0, h * .45)) / rnd.uniform(34, 70)) ** 2
            deep = rnd.uniform(32, 40)
            if by_day:
                far = ((gx - rnd.uniform(20, 110)) / rnd.uniform(90, 200)) ** 2 + ((gy - rnd.uniform(20, 80)) / rnd.uniform(30, 60)) ** 2
                deep = rnd.uniform(32, 44)
            ground = ground - 6 - deep / (1 + np.exp((np.sqrt(far) - 1) * rnd.uniform(3, 5)))
            if by_day: ground = seen_through(ground, 294 - 240 + cw // 2 if middle else 60, rnd, font)
        was = np.asarray(im.crop((x, top, x + cw, top + h)), float)
        edge = was * (.75 if day else 1.15)                     # by day hardly any at the top and the foot
        if day: edge[:2] = was[:2] * .925; edge[-2:] = was[-2:] * .925
        out = was * (1 - mask) + ground * (mask - line) + edge * line
        sheet = Image.new("L", (cw * SS, h * SS), 0)            # the ink's share, so that it can be pale
        sd, bold = ImageDraw.Draw(sheet), lambda z: fonts(font, 600, z * SS)
        if n:
            sd.text((cw * SS // 2, h * SS // 2), "15:%02d ETA   %d min   %.1f km" % (rnd.randint(10, 59), rnd.randint(2, 40), rnd.uniform(1, 30)), font=bold(26), fill=255, anchor="mm")
        else:
            cy = 62 if street else h // 2
            sd.text(((50 if middle else 112) * SS, (102 if middle else cy + 13) * SS), num + " " + unit, font=bold(36), fill=255, anchor="ls")
            if street:
                for i, t in enumerate(("Main Street", "Old Bridge > Harbour")[:1 if h < 200 else 2]): sd.text((33 * SS, (cy + 62 + i * 33) * SS - 6), t, font=bold(28), fill=255, anchor="ls")
            if name == "flag" and by_day: pass
            elif name == "number":        # three arcs, each fading out to its end
                r = 20
                for a in range(3):
                    for t in range(0, 88, 2):
                        sd.arc([(60 - r) * SS, (cy - r) * SS, (60 + r) * SS, (cy + r) * SS], 40 + a * 120 + t, 43 + a * 120 + t, fill=int(255 * min(1, max(.02, (t - 22) / 30.))), width=7 * SS)
                sd.text((60 * SS, cy * SS), str(angle), font=fonts(font, 400, 22 * SS), fill=255, anchor="mm")
            else: draw_turn(sheet, name, angle, 60 * SS, cy * SS, 50 * SS, 255, dim, rnd)
        share = np.asarray(sheet.resize((cw, h), Image.BOX), float) / 255
        out = out * (1 - share) + ink * share
        if name == "flag" and by_day and not n: out = day_flag(out, cw // 2 - 6 if middle else 60, 35 if middle else cy, rnd)
        im.paste(Image.fromarray(out.astype(np.float32)), (x, top))
    return Image.fromarray(np.clip(np.round(np.asarray(im)), 0, 255).astype(np.uint8))


def night(rnd, font, name, angle, num, unit, high):
    """The phone's grey card by night, as a Q8's cockpit showed it. With the bright route under the arrow its ground gets lighter
    there by some 25 greys, without an edge, and it is as grey as the land around it; high: three lines of a street's name."""
    land, base = (58, 62) if not high else (48, 52)
    im = Image.new("L", (W, H), land)
    d = ImageDraw.Draw(im)
    for _ in range(rnd.randint(4, 12)):
        d.line([(rnd.randint(-50, W + 50), rnd.randint(-50, H + 50)) for _ in range(rnd.randint(2, 4))], fill=rnd.choice((33, 40, 74)), width=rnd.randint(3, 22), joint="curve")
    cw, ch = 328, 248 if high else 74
    x, y = rnd.randint(40, W - cw - 40), rnd.randint(40, H - ch - 40)
    if high:                                    # lighter land, and a block as grey as the card beside its upper edge: a sharp corner that is not the card's
        d.rectangle((x - 60, y - 60, x + cw + 60, y + ch + 60), fill=rnd.randint(78, 84))
        d.rectangle((x - rnd.randint(20, 40), y, x + 40, y + rnd.randint(90, 200)), fill=rnd.randint(44, 56))
    gx = x + rnd.randint(68, 118)
    if not high:                                # the route, striped as on a bridge
        for k in range(-60, ch + 60, 9): d.line((gx + k * .12 - 9, y + k, gx + k * .12 + 9, y + k), fill=230, width=6)
    big = Image.new("L", (cw * SS, ch * SS), 0)
    ImageDraw.Draw(big).rounded_rectangle((0, 0, cw * SS - 1, ch * SS - 1), 36 * SS, fill=255)
    mask = np.asarray(big.resize((cw, ch), Image.BOX), float) / 255
    yy, xx = np.mgrid[0:ch, 0:cw]
    ground = np.full((ch, cw), float(base))
    if not high: ground += rnd.uniform(22, 28) * np.exp(-((xx + x - gx - yy * .12) / rnd.uniform(22, 30)) ** 2)
    ground[:2] += 14; ground[-2:] += 14
    sheet = Image.new("L", (cw * SS, ch * SS), 0)
    sd, cy = ImageDraw.Draw(sheet), 62 if high else ch // 2
    sd.text((158 * SS, (cy + 13) * SS), num + " " + unit, font=fonts(font, 600, 36 * SS), fill=255, anchor="ls")
    if high:
        for i, t in enumerate(("Old", "Harbour Bridge", "Street")): sd.text((31 * SS, (cy + 74 + i * 33) * SS), t, font=fonts(font, 600, 28 * SS), fill=255, anchor="ls")
    draw_turn(sheet, name, angle, 86 * SS, cy * SS, 52 * SS, 255, 0, rnd)
    share = np.asarray(sheet.resize((cw, ch), Image.BOX), float) / 255
    was = np.asarray(im.crop((x, y, x + cw, y + ch)), float)
    out = was * (1 - mask) + (ground * (1 - share) + 255 * share) * mask
    im.paste(Image.fromarray(np.round(out).astype(np.uint8)), (x, y))
    return im


def seen_through(ground, cx, rnd, font):
    """What else of the map glass lets through, near the icon at cx: the streets, by some greys, and the black sign with a
    street's name as an even patch with pale letters."""
    h, w = ground.shape
    im = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(im)
    for _ in range(rnd.randint(2, 6)):
        d.line([(rnd.randint(0, w), rnd.randint(0, h)) for _ in range(2)], fill=rnd.randint(50, 130), width=rnd.randint(6, 26))
    ground = ground - np.asarray(im.filter(ImageFilter.GaussianBlur(3)), float) / 10
    if rnd.random() < .6:
        x, y = cx + rnd.randint(-110, 10), rnd.randint(-30, h - 50)
        im = Image.new("L", (w, h), 0)
        ImageDraw.Draw(im).rounded_rectangle((x, y, x + rnd.randint(110, 170), y + 66), 8, fill=255)
        ground = ground - np.asarray(im.filter(ImageFilter.GaussianBlur(6)), float) / 255 * rnd.uniform(30, 42)
        im = Image.new("L", (w, h), 0)
        ImageDraw.Draw(im).text((x + 10, y + 8), "Rue de la\nCroix", font=fonts(font, 600, 22), fill=255)
        ground = ground + np.asarray(im.filter(ImageFilter.GaussianBlur(1)), float) / 255 * rnd.uniform(4, 12)
    return ground


def day_flag(out, cx, cy, rnd):
    """The flag by day: dark fields, three across in slanted rows, on a white disc with a faint edge, and a pin over it."""
    k, r = 8, rnd.uniform(29, 31.5)
    f, up, lean, start = r * rnd.uniform(.53, .59), r * rnd.uniform(.64, .70), rnd.uniform(.25, .36), rnd.uniform(-.1, .1)
    y, x = (np.mgrid[0:out.shape[0] * k, 0:out.shape[1] * k] + .5) / k
    x -= cx; y -= cy
    far = np.hypot(x, y)
    field = (np.floor(x / f + .5 + start) + np.floor((y + lean * x) / up + .15)) % 2 == 0
    a = np.repeat(np.repeat(out, k, 0), k, 1)
    a = np.where((far < r + 1.5) & (far > r + .5), a * .9, a)
    a = np.where(far <= r + .5, 252, a)
    a = np.where((far < r - 2) & field, 55, a)
    px, py = x - r * .72, y - r * .55
    pin = (np.hypot(px, py) < 12) | ((py >= 0) & (py < 19) & (np.abs(px) < (19 - py) * .55))
    a = np.where(pin, 140, a)
    a = np.where(np.hypot(px, py) < 5, 250, a)
    return a.reshape(out.shape[0], k, out.shape[1], k).mean((1, 3))


def fonts(path, weight, size):
    f = ImageFont.truetype(path, size)
    try:
        f.set_variation_by_axes([weight if b"eight" in a["name"] else min(a["maximum"], max(a["minimum"], size / SS))
                                 if b"ptical" in a["name"] else a["default"] for a in f.get_variation_axes()])
    except OSError:
        pass
    return f


def distance(rnd):
    k = rnd.random()
    if k < .55:
        m = rnd.choice([10 * rnd.randint(1, 30), 50 * rnd.randint(1, 19)])
        return "%d" % m, "m", m
    if k < .85:
        v = rnd.randint(10, 99)
        return "%d%s%d" % (v // 10, rnd.choice(".,"), v % 10), "km", v * 100
    v = rnd.randint(2, 20)
    return "%d" % v, "km", v * 1000


def card(im, rnd, font, day_card, name, angle, num, unit, scale=None, extra=None, more=None, tall=False):
    """Pastes a card; returns the picture."""
    s = scale or rnd.uniform(.8, 1.25)
    small = rnd.random() < .5
    cw, ch = int(440 * s), int((190 if tall else 108) * s)
    bg, ink, dim = (255, 12, 165) if day_card else (0, 255, 95)
    big = Image.new("L", (cw * SS, ch * SS), bg)
    f = fonts(font, rnd.choice((600, 700)), int(46 * s * SS))
    tx, base = int((190 if small else 170) * s * SS), int(70 * s * SS)
    d = ImageDraw.Draw(big)
    if num:
        text = num + rnd.choice((" ", "\u2009", "\u00a0")) + unit
        d.text((tx, base), text, font=f, fill=ink, anchor="ls")
        if extra:
            d.text((tx + f.getlength(text) + 12 * s * SS, base), extra, font=f, fill=ink, anchor="ls")
    if tall:                            # the street under the distance
        d.text((60 * s * SS, 145 * s * SS), "Main Street 12", font=fonts(font, 600, int(36 * s * SS)), fill=ink, anchor="ls")
    at = (100 * s * SS, 54 * s * SS, 66 * s * SS)
    if more in ("flag", "number"):
        draw_more(big, more, *at, ink, dim, rnd, font, angle)
    elif more in SIGNS:
        draw_sign(big, more, *at, ink, bg, rnd, font)
    elif name:
        draw_turn(big, name, angle, *at, ink, dim, rnd, more == "open head", more == "swept")
    mask = Image.new("L", big.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, big.width - 1, big.height - 1), int(rnd.uniform(.12, .2) * ch * SS if tall else rnd.uniform(.36, .49) * ch * SS), fill=255)
    x, y = rnd.randint(10, W - cw - 10), rnd.randint(8, H - ch - 10)
    # half a pixel off the grid, as a scaled picture is
    shift = Image.new("L", ((cw + 1) * SS, (ch + 1) * SS), bg)
    smask = Image.new("L", shift.size, 0)
    o = (rnd.randint(0, SS - 1), rnd.randint(0, SS - 1))
    shift.paste(big, o); smask.paste(mask, o)
    im.info['card'] = (x, y, cw, ch, int(1000 * s), tx // SS)
    im.paste(shift.resize((cw + 1, ch + 1), Image.BOX), (x, y), smask.resize((cw + 1, ch + 1), Image.BOX))
    return im


def screen_card(im, rnd, font, kind, name, angle, num, unit):
    """The card of a whole CarPlay screen: small corners and the street below the distance. "above": the icon over the distance; "strip": with "and then" and
    the next turn in a grey strip under a square foot; "grey": a card that lets the wallpaper through."""
    s = rnd.uniform(.8, 1.2)
    above = kind == "above"
    cw, ch, st = int(420 * s), int((280 if above else 190) * s), int(88 * s) if kind == "strip" else 0
    k = s * SS
    if kind == "grey":
        # the Dashboard: beside the map, on the wallpaper
        lo, hi, wall = rnd.randint(60, 95), rnd.randint(60, 95), rnd.randint(8, 30)
        im.paste(Image.fromarray(np.tile(np.linspace(wall, wall + 12, W), (H, 1)).round().astype(np.uint8)))
        big = Image.fromarray(np.tile(np.linspace(lo, hi, cw * SS), (ch * SS, 1)).round().astype(np.uint8))
    else:
        big = Image.new("L", (cw * SS, (ch + st) * SS), 0)
    d = ImageDraw.Draw(big)
    if st:
        d.rectangle((0, ch * SS, cw * SS, (ch + st) * SS), fill=64)
        d.rectangle((0, ch * SS, cw * SS, ch * SS + int(2 * k)), fill=110)
        d.text((30 * k, (ch + st * .65) * SS), "and then", font=fonts(font, 500, int(34 * k)), fill=255, anchor="ls")
        draw_turn(big, "left" if name == "right" else "right", 0, 370 * k, (ch + st * .5) * SS, 34 * k, 255, 120, rnd)
    if name in ("flag", "number"):
        draw_more(big, name, 80 * k, 70 * k, 78 * k, 255, 135, rnd, font, angle)
    else:
        draw_turn(big, name, angle, 80 * k, 70 * k, 74 * k, 255, 135 if kind == "grey" else 95, rnd)
    down = 100 if above else 0          # a narrow card: the icon stands above the distance
    d.text(((30 if above else 165) * k, (88 + down) * k), num + " " + unit, font=fonts(font, 600, int(50 * k)), fill=255, anchor="ls")
    d.text((30 * k, (158 + down) * k), rnd.choice(("Main Street 12", "Exit 53: Airport", "E40 Lviv")), font=fonts(font, 500, int(36 * k)), fill=255, anchor="ls")
    mask = Image.new("L", big.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, big.width - 1, big.height - 1), int((rnd.uniform(16, 24) if kind == "grey" else rnd.uniform(9, 14)) * k), fill=255)
    size = (cw, ch + st)
    im.paste(big.resize(size, Image.BOX), (rnd.randint(10, W - cw - 10), rnd.randint(8, H - ch - st - 10)), mask.resize(size, Image.BOX))
    return im


def lanes_card(im, rnd, font, num, unit):
    """The lanes in place of the arrow: a row of them at the card's foot, those to take bright. Returns what it says; a row
    that says nothing sure (all dim or all bright, straight on, two different ways) is none."""
    s = rnd.uniform(.6, 1.2)            # the arrows are 26 to 60 pixels high
    day, k = rnd.random() < .3, s * SS
    cw, ch, st = int(420 * s), int(170 * s), int(78 * s)
    bg, ink = (rnd.randint(185, 255), 10) if day else (0, 255)
    strip = bg if rnd.random() < .5 else bg - 14 if day else rnd.choice((28, 45, 64))
    dim = strip + int((ink - strip) * rnd.uniform(.25, .6))
    big = Image.new("L", (cw * SS, (ch + st) * SS), bg)
    d = ImageDraw.Draw(big)
    d.rectangle((0, ch * SS, cw * SS, (ch + st) * SS), fill=strip)
    if rnd.random() < .6: d.rectangle((0, ch * SS, cw * SS, ch * SS + int(2 * k)), fill=(bg + ink) // 2)
    d.text((40 * k, 66 * k), num + " " + unit, font=fonts(font, 600, int(50 * k)), fill=ink, anchor="ls")
    d.text((40 * k, 126 * k), rnd.choice(("Main Street 12", "Exit 53: Airport", "E40 Lviv")), font=fonts(font, 600, int(38 * k)), fill=ink, anchor="ls")
    ways = ("left", "slight_left", "straight", "slight_right", "right", "uturn_left")
    kind = rnd.choice(("one", "one", "one", "two", "two", "dim", "bright", "straight", "mixed", "text"))
    turn = "none"
    if kind == "text":
        d.text((40 * k, (ch + st * .65) * SS), rnd.choice(("and then", "towards Lviv", "1 7 4 T Y")), font=fonts(font, 500, int(40 * k)), fill=ink, anchor="ls")
    else:
        n = rnd.randint(2, 5)
        row, lit = [rnd.choice(ways) for _ in range(n)], [False] * n
        at = rnd.randrange(n)
        if kind in ("one", "two"):
            turn = row[at] = rnd.choice([w for w in ways if w != "straight"]); lit[at] = True
            if kind == "two" and n > 2: row[(at + 1) % n] = turn; lit[(at + 1) % n] = True
        elif kind == "bright": lit = [True] * n
        elif kind == "straight": row[at] = "straight"; lit[at] = True
        elif kind == "mixed":
            n = max(n, 3); row, lit = (row + ["left", "right"])[:n], [False] * n
            row[0], row[1], lit[0], lit[1] = "left", "straight", True, True
        for i, (w, on) in enumerate(zip(row, lit)):
            x = (cw * (i + .5) / n) * SS
            if w.startswith("slight") and rnd.random() < .6: w = w.replace("slight", "bend")
            draw_turn(big, w, 0, x, (ch + st * .5) * SS, 48 * k, ink if on else dim, dim, rnd)
            if i: d.rectangle((cw * i / n * SS - k, (ch + st * .62) * SS, cw * i / n * SS + k, (ch + st * .78) * SS), fill=(strip + ink) // 2)
    mask = Image.new("L", big.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, big.width - 1, big.height - 1), int(rnd.uniform(10, 20) * k), fill=255)
    size = (cw, ch + st)
    im.paste(big.resize(size, Image.BOX), (rnd.randint(10, W - cw - 10), rnd.randint(8, H - ch - st - 10)), mask.resize(size, Image.BOX))
    return turn, kind


def h264(frames, crf):
    import av, io
    buf = io.BytesIO()
    c = av.open(buf, "w", format="h264")
    st = c.add_stream("libx264", rate=15)
    st.width, st.height, st.pix_fmt = W, H, "yuv420p"
    st.options = {"crf": str(crf), "preset": "veryfast", "g": "30"}
    for a in frames:
        # the phone sends 16..235; the unit shows it stretched to 0..255 again
        y = np.vstack([np.round(16 + a.astype(float) * 219 / 255).astype(np.uint8), np.full((H // 2, W), 128, np.uint8)])
        c.mux(st.encode(av.VideoFrame.from_ndarray(y, format="yuv420p")))
    c.mux(st.encode())
    c.close()
    buf.seek(0)
    return [np.clip(np.round((f.to_ndarray()[:H, :W].astype(float) - 16) * 255 / 219), 0, 255).astype(np.uint8)
            for f in av.open(buf, format="h264").decode(video=0)]


NAMES = ["straight", "keep_left", "keep_right", "slight_left", "left", "sharp_left", "slight_right", "right",
         "sharp_right", "uturn_left", "uturn_right", "roundabout"]


def negative(rnd, font, i):
    day = rnd.random() < .5
    im = draw_map(rnd, day)
    kind = ("map", "black", "arrival", "call", "text only", "arrow only", "green card", "square", "noise", "speed",
            "media", "minutes", "trip", "text above")[i % 14]
    if kind == "black":
        im = Image.new("L", (W, H), 0)
    elif kind == "arrival":
        card(im, rnd, font, day, None, 0, "7:08", "arrival")
    elif kind == "minutes":
        card(im, rnd, font, day, rnd.choice(NAMES), 90, "39", "min", extra="11 km")
    elif kind in ("trip", "text above"):    # the trip's bar with its X in a disc, or a line of writing over a distance
        s, x, y = rnd.uniform(.8, 1.2), rnd.randint(10, 400), rnd.randint(8, 250)
        d, g = ImageDraw.Draw(im), rnd.choice((0, 30, 40))
        d.rounded_rectangle((x, y, x + 400 * s, y + 120 * s), int(24 * s), fill=g)
        left = x + (120 if kind == "trip" else 24) * s
        if kind == "trip":
            d.ellipse((x + 16 * s, y + 20 * s, x + 96 * s, y + 100 * s), fill=g + 35)
            d.text((x + 56 * s, y + 60 * s), rnd.choice(("X", "x", "2")), font=fonts(font, 500, int(44 * s)), fill=255, anchor="mm")
        d.text((left, y + 50 * s), rnd.choice(("8 min", "7:08", "O", "12")), font=fonts(font, 600, int(rnd.choice((38, 56)) * s)), fill=255, anchor="ls")
        d.text((left, y + 102 * s), rnd.choice(("2.3 km", "10:25 \u2022 2.3 km", "300 m")), font=fonts(font, 600, int(38 * s)), fill=255, anchor="ls")
    elif kind == "call":
        card(im, rnd, font, False, None, 0, "Anna", "mobile")
    elif kind == "text only":
        card(im, rnd, font, day, None, 0, "300", "m")
    elif kind == "arrow only":
        card(im, rnd, font, day, rnd.choice(NAMES), 90, "", "")
    elif kind == "green card":          # Google's: no black, no white
        a = np.array(card(Image.new("L", (W, H), 0), rnd, font, False, rnd.choice(NAMES), 90, "300", "m")).astype(int)
        im = Image.fromarray(np.clip(np.maximum(a, 78), 0, 255).astype(np.uint8))
    elif kind == "square":
        ImageDraw.Draw(im).rectangle((200, 100, 640, 208), fill=0)
        ImageDraw.Draw(im).text((370, 170), "300 m", font=fonts(font, 600, 46), fill=255, anchor="ls")
        draw_turn(im, "right", 0, 300, 154, 66, 255, 95, rnd)
    elif kind == "noise":
        im = Image.fromarray(np.random.default_rng(i).integers(0, 256, (H, W), dtype=np.uint8))
    elif kind == "speed":
        card(im, rnd, font, False, None, 0, str(rnd.randint(1, 180)), "km/h")
    elif kind == "media":
        card(im, rnd, font, False, "right", 0, "Track 5", "m", extra="live")
    return im, kind


def roads(im, rnd):
    """Roads as dark as the card that run into it, as on a map by night."""
    x, y, w, h = im.info["card"][:4]
    out = im.copy(); d = ImageDraw.Draw(out)
    for _ in range(rnd.randint(1, 3)):
        side, t, far, wide = rnd.randint(0, 3), rnd.uniform(.1, .9), rnd.randint(60, 300), rnd.randint(6, 26)
        a = (x + w * t, y + 3 if side == 0 else y + h - 3) if side < 2 else (x + 3 if side == 2 else x + w - 3, y + h * t)
        to = ((0, -far), (0, far), (-far, 0), (far, 0))[side]; lean = rnd.uniform(-.6, .6) * far
        d.line((a, (a[0] + to[0] + (lean if side < 2 else 0), a[1] + to[1] + (lean if side > 1 else 0))), fill=rnd.randint(0, 3), width=wide)
    card = im.crop((x, y, x + w, y + h)); mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), h // 2, fill=255)
    out.paste(card, (x, y), mask)
    out.info.update(im.info)
    return out


def bare(rnd, font, kind, name, angle, num, unit):
    """Cards without a whole outline: the right end cut off, a message as wide as the screen with the app's sign before the
    arrow, a grey card on a ground of its own grey."""
    day = rnd.random() < .5
    im = draw_map(rnd, day)
    if kind == "cut":
        card(im, rnd, font, rnd.random() < .5, name, angle, num, unit)
        x, y, w, h = im.info["card"][:4]
        ImageDraw.Draw(im).rectangle((x + w - rnd.randint(4, 16), 0, W, H), fill=rnd.choice((0, 20)))
        return im
    s = rnd.uniform(.8, 1.2); size = lambda v: int(v * s)
    d = ImageDraw.Draw(im)
    if kind == "message":
        x, y, w, h, bg, ink, dim, at = 10, rnd.randint(8, 40), W - 20, size(128), rnd.randint(222, 236), 8, 150, 180
        d.rounded_rectangle((x, y, x + w, y + h), size(24), fill=bg)
        if rnd.random() < .6:           # the map shines through: the ground gets lighter or darker on the way, without an edge
            by, start, full = rnd.choice((-1, 1)) * rnd.randint(18, 34), rnd.randint(180, 420), rnd.randint(150, 400)
            if by > 0: bg -= by
            shade = Image.new("L", im.size); shade.putdata([min(255, max(0, bg + by * min(1, max(0, (i - start) / full)))) for i in range(im.width)] * im.height)
            shape = Image.new("L", im.size, 0); ImageDraw.Draw(shape).rounded_rectangle((x, y, x + w, y + h), size(24), fill=255)
            im.paste(shade, (0, 0), shape)
        a, b = x + size(28), y + size(30)
        d.rounded_rectangle((a, b, a + size(68), b + size(68)), size(16), fill=165)
        d.ellipse((a + size(14), b + size(16), a + size(54), b + size(50)), fill=255, outline=20, width=2)
        d.text((x + size(236), y + size(104)), "Main Street", font=fonts(font, 400, size(38)), fill=ink, anchor="ls")
        base = y + size(56)
    else:                               # "blend"
        bg, ink, dim, at = rnd.randint(50, 80), 250, bg_dim(rnd), 80
        w, h = size(420), size(200); x, y = rnd.randint(20, W - w - 20), rnd.randint(20, H - h - 20)
        im.paste(rnd.choice((130, 160)), (0, 0, W, H))
        d.rounded_rectangle((x, y, x + w, y + h), size(24), fill=bg)
        d.rectangle((x + w // 2, y + h - size(30), W, H), fill=bg + rnd.randint(-4, 4))
        d.text((x + size(30), y + size(158)), "Main Street", font=fonts(font, 600, size(34)), fill=170, anchor="ls")
        base = y + size(96)
    # a message's arrow stands beside both its lines, a card's beside the distance
    draw_turn(im, name, angle, x + size(at), base + (size(rnd.randint(-16, 8)) if kind == "message" else -size(16)), size(66), ink, dim, rnd)
    d.text((x + size(at + 70), base), num + " " + unit, font=fonts(font, 600, size(46)), fill=ink, anchor="ls")
    return im


def bg_dim(rnd): return rnd.randint(120, 135)


def message(rnd, font, name, angle, num, unit):
    """A message over another app's screen: what lies under it shines through as soft blots, so the ground beside the arrow
    is not the one beside the digits. With the flag, the ring with its number and the ring's dim half as well."""
    from PIL import ImageFilter
    day = rnd.random() < .5
    im = Image.new("L", (W, H), rnd.choice((0, 25, 60) if not day else (150, 200, 240)))
    d = ImageDraw.Draw(im)
    for i in range(8):                  # an app's signs
        a, b = 170 + i % 4 * 200, 70 + i // 4 * 190
        d.rounded_rectangle((a, b, a + 100, b + 100), 22, fill=rnd.randint(20, 220)); d.ellipse((a + 25, b + 25, a + 75, b + 75), fill=255)
    s = rnd.uniform(.72, 1.02); size = lambda v: int(v * s)
    x, y, h = rnd.choice((10, 110)), rnd.randint(4, 20), size(132); w = W - 10 - x
    bg, ink, dim = (242, 0, 165) if day else (44, 255, 110)
    glass = Image.blend(im.filter(ImageFilter.GaussianBlur(26)), Image.new("L", im.size, bg), rnd.uniform(.78, .92))
    shape = Image.new("L", im.size, 0); ImageDraw.Draw(shape).rounded_rectangle((x, y, x + w, y + h), size(30), fill=255)
    im.paste(glass, (0, 0), shape)
    a, b = x + size(28), y + size(28)
    d.rounded_rectangle((a, b, a + size(76), b + size(76)), size(18), fill=165)
    d.ellipse((a + size(16), b + size(18), a + size(60), b + size(58)), fill=255)
    at = x + size(186)             # the middle of the arrow
    if name in ("flag", "number"): draw_more(im, name, at, y + h // 2, size(66), ink, dim, rnd, font, max(1, angle))
    else: draw_turn(im, name, angle, at, y + h // 2, size(66), ink, dim, rnd)
    d.text((x + size(250), y + size(58)), num + " " + unit, font=fonts(font, 600, size(46)), fill=ink, anchor="ls")
    d.text((x + size(250), y + size(108)), rnd.choice(("Main Street", "A34", "Oak Hill Rd")), font=fonts(font, 400, size(40)), fill=ink, anchor="ls")
    return im


def main():
    p = argparse.ArgumentParser()
    p.add_argument("out"); p.add_argument("font")
    p.add_argument("--count", type=int, default=240); p.add_argument("--seed", type=int, default=1)
    p.add_argument("--light", action="store_true", help="white cards on a day map")
    p.add_argument("--h264", action="store_true"); p.add_argument("--negative", action="store_true")
    p.add_argument("--more", action="store_true", help="shapes and cards found in real captures")
    p.add_argument("--small", action="store_true", help="a cockpit's small map: cards of 60 to 80 %, also in miles, some dimmed")
    p.add_argument("--lanes", action="store_true", help="the lanes in place of the arrow")
    p.add_argument("--signs", action="store_true", help="other cards with a distance: a warning, a camera, police; no turn")
    p.add_argument("--roads", action="store_true", help="roads as dark as the card run into it")
    p.add_argument("--bare", action="store_true", help="cards without a whole outline: cut off, a wide message, grey on grey")
    p.add_argument("--glass", action="store_true", help="the phone's cockpit cards: a little of the map shines through, the arrival's line below")
    p.add_argument("--half", action="store_true", help="a small roundabout without its dim half, and lines that look like it")
    p.add_argument("--back", action="store_true", help="the way back through a roundabout, on every kind of card")
    p.add_argument("--glow", action="store_true", help="the same by day, the route shining through beside the arrow")
    p.add_argument("--day", action="store_true", help="the same, the route right under the number of a roundabout's exit, and the flag as drawn by day")
    p.add_argument("--night", action="store_true", help="the phone's grey card by night: the bright route under it, or three lines of a street's name")
    p.add_argument("--messages", action="store_true", help="messages on glass over another app")
    p.add_argument("--poor", action="store_true", help="any of them as a worse screen shows it: white at 235, dimmed, blurred")
    a = p.parse_args()
    rnd = random.Random(a.seed)
    os.makedirs(a.out, exist_ok=True)
    frames, truth = [], []
    for i in range(a.count):
        if a.negative:
            im, kind = negative(rnd, a.font, i)
            truth.append("none|0|0|" + kind)
        elif a.night:
            name = ("left", "right", "straight", "slight_left", "slight_right")[i % 5]
            num, unit, m = distance(rnd)
            im = night(rnd, a.font, name, 0, num, unit, i // 5 % 2)
            truth.append("%s|0|%d|%s %s|%s" % (name, m, num, unit, ("glow", "high")[i // 5 % 2]))
        elif a.messages:
            name = (NAMES + ["roundabout", "flag", "number"])[i % (len(NAMES) + 3)]
            angle = rnd.choice((-90, -45, 0, 45, 90)) if name == "roundabout" else 1 + i % 9 if name == "number" else 0
            num, unit, m = distance(rnd)
            im = message(rnd, a.font, name, angle, num, unit)
            truth.append("%s|%d|%d|%s %s|%s" % ({"flag": "arrive", "number": "exit_number"}.get(name, name), angle, m, num, unit, name))
        elif a.bare:
            name, kind = NAMES[i % len(NAMES)], ("cut", "message", "blend")[i % 3]
            angle = rnd.choice((-90, -45, 0, 45, 90)) if name == "roundabout" else 0
            num, unit, m = distance(rnd)
            im = bare(rnd, a.font, kind, name, angle, num, unit)
            truth.append("%s|%d|%d|%s %s|%s" % (name, angle, m, num, unit, kind))
        elif a.glass or a.glow or a.day:
            name = ("number", "number", "flag")[i % 3] if a.day else (NAMES + ["number", "half right"])[i % (len(NAMES) + 2)]
            angle = rnd.choice((-90, -45, 0, 45, 90)) if name == "roundabout" else 1 + rnd.randint(0, 6) if name == "number" else 0
            num, unit, m = distance(rnd)
            im = glass(rnd, a.font, name, angle, num, unit, a.glow, a.day)
            if a.day and i % 4 == 3: im = im.point(lambda v: v * .5)        # a white card dimmed to a middle grey
            truth.append("%s|%d|%d|%s %s|%s" % ({"flag": "arrive", "number": "exit_number", "half right": "roundabout"}.get(name, name), angle, m, num, unit, name))
        elif a.back:
            name = ("back", "back", "back left")[i % 3]
            num, unit, m = distance(rnd)
            if i % 4 < 2: im = glass(rnd, a.font, name, 0, num, unit, i % 4 == 1, False)
            else: im = card(draw_map(rnd, rnd.random() < .5), rnd, a.font, i % 4 == 3, name, 0, num, unit, scale=rnd.uniform(.7, 1.2), tall=rnd.random() < .5)
            truth.append("roundabout|%d|%d|%s %s|%s" % (-180 if name == "back" else 180, m, num, unit, ("glass", "glow", "dark", "light")[i % 4]))
        elif a.half:
            name = HALF[i % len(HALF)]
            num, unit, m = distance(rnd)
            im = card(draw_map(rnd, rnd.random() < .5), rnd, a.font, a.light, name, 0, num, unit, tall=rnd.random() < .5)
            truth.append("%s|0|%d|%s %s|%s" % (("roundabout", m, num, unit, name) if name.startswith("half") else ("none", 0, num, unit, name)))
        elif a.signs:
            num, unit, m = distance(rnd)
            day, sign = rnd.random() < .5, SIGNS[i % len(SIGNS)]
            im = card(draw_map(rnd, day), rnd, a.font, day, "", 0, num, unit, scale=rnd.uniform(.62, 1.25), more=sign, tall=rnd.random() < .3)
            truth.append("none|0|0|" + sign)
        elif a.lanes:
            num, unit, m = distance(rnd)
            if rnd.random() < .2: m = rnd.randint(41, 90) * 25; num, unit, m = "%d,%03d" % (m // 1000, m % 1000), "ft", int(m * .3048 + .5)
            im = draw_map(rnd, rnd.random() < .5)
            turn, kind = lanes_card(im, rnd, a.font, num, unit)
            truth.append("%s|0|%d|%s %s|%s" % (turn, m if turn != "none" else 0, num, unit, kind))
        elif a.small:
            name = (NAMES + ["number"])[i % (len(NAMES) + 1)]
            angle = rnd.choice((-90, -45, 0, 45, 90)) if name == "roundabout" else 1 + i % 5 if name == "number" else 0
            num, unit, m = distance(rnd)
            if rnd.random() < .5: v = rnd.choice((.1, .2, .3, .4, .6, .7, .8, .9, 1.2, 1.5, 2.8, 4.7, 9.5, 11, 34)); num, unit, m = "%g" % v, "mi", int(v * 1609.344 + .5)
            im = card(draw_map(rnd, rnd.random() < .5), rnd, a.font, False, "" if name == "number" else name, angle, num, unit,
                      scale=rnd.uniform(.62, .8), more="number" if name == "number" else None)
            dim = rnd.choice((1, 1, .75, .5)); im = im.point(lambda z: int(z * dim))
            truth.append("%s|%d|%d|%s %s|%s" % ("exit_number" if name == "number" else name, angle, m, num, unit, name))
        elif a.more:
            name, angle, more, tall, t = (
                ("", 0, "flag", False, "arrive"), ("hook", 0, None, False, "uturn_left"),
                ("open ring", 90, None, False, "roundabout"), ("", 1 + i // 18 % 9, "number", False, "exit_number"),
                ("left", 0, "open head", False, "left"), ("right", 0, "open head", False, "right"),
                ("right", 0, None, True, "right"), ("roundabout", -90, None, True, "roundabout"),
                ("left", 0, "swept", False, "left"), ("right", 0, "swept", False, "right"),
                ("right", 0, "strip", True, "right"), ("slight_left", 0, "strip", True, "slight_left"),
                ("left", 0, "grey", True, "left"), ("roundabout", 90, "grey", True, "roundabout"),
                ("flag", 0, "above", True, "arrive"), ("number", 1 + i // 18 % 9, "above", True, "exit_number"),
                ("right", 0, "above", True, "right"), ("uturn_left", 0, "above", True, "uturn_left"))[i % 18]
            num, unit, m = distance(rnd)
            im = draw_map(rnd, rnd.random() < .5)
            if more in ("strip", "grey", "above"):
                screen_card(im, rnd, a.font, more, name, angle, num, unit)
            else:
                card(im, rnd, a.font, False, name, angle, num, unit, more=more, tall=tall)
            truth.append("%s|%d|%d|%s %s|%s" % (t, angle, m, num, unit, more or name))
        else:
            day = a.light or rnd.random() < .5
            name = NAMES[i % len(NAMES)]
            angle = rnd.choice((-135, -90, -45, 0, 45, 90, 135)) if name == "roundabout" else 0
            num, unit, m = distance(rnd)
            cyr = rnd.random() < .25
            im = card(draw_map(rnd, day), rnd, a.font, a.light, name, angle, num,
                      {"m": "м", "km": "км"}[unit] if cyr else unit)
            if a.roads: im = roads(im, rnd)
            truth.append("%s|%d|%d|%s %s|%s" % (name, angle, m, num, unit, ",".join(map(str, im.info["card"]))))
        if a.poor:
            dim = rnd.uniform(.5, .95)
            if i // 3 % 3 == 0: im = im.point(lambda z: 16 + int(z * 219 / 255 + .5))
            elif i // 3 % 3 == 1: im = im.point(lambda z: int(z * dim))
            else: im = im.filter(ImageFilter.GaussianBlur(rnd.uniform(.6, 1)))
        frames.append(np.array(im))
    if a.h264:
        for k in range(0, len(frames), 12):
            frames[k:k + 12] = h264(frames[k:k + 12], rnd.choice((20, 24, 28)))
    with open(os.path.join(a.out, "truth.txt"), "w") as t:
        for i, (f, tr) in enumerate(zip(frames, truth)):
            n = "f%04d.pgm" % i
            with open(os.path.join(a.out, n), "wb") as o:
                o.write(b"P5\n%d %d\n255\n" % (W, H)); o.write(f.tobytes())
            t.write(n + "|" + tr + "\n")


main()
