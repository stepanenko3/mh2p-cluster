#!/usr/bin/env python3
"""Writes wn_glyphs.h: 12x16 grey pictures of the characters a distance is made of.

    python3 make_glyphs.py Inter.ttf > ../wn_glyphs.h      (needs Pillow)

The pictures come from Inter (SIL Open Font License 1.1, Inter-OFL.txt).
Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
"""
import sys
from PIL import Image, ImageDraw, ImageFont

GW, GH, SIZE = 12, 16, 160
# text in the picture, what it reads as
CHARS = [(c, c) for c in "0123456789mkftiyd"] + [
    ("km", "km"), ("ft", "ft"), ("mi", "mi"), ("yd", "yd"), ("м", "m"), ("к", "k"), ("км", "km")]
WEIGHTS = (500, 600, 700)


def ink(font, text):
    im = Image.new("L", (SIZE * 4, SIZE * 2), 0)
    ImageDraw.Draw(im).text((SIZE // 2, SIZE + SIZE // 2), text, font=font, fill=255, anchor="ls")
    box = im.point(lambda v: 255 if v >= 128 else 0).getbbox()
    return im.crop(box), box


def main():
    out = []
    for wght in WEIGHTS:
        font = ImageFont.truetype(sys.argv[1], SIZE)
        axes = font.get_variation_axes()
        font.set_variation_by_axes([wght if b"eight" in a["name"] else a["maximum"] for a in axes])
        zero, zbox = ink(font, "0")
        height, base = zero.height, zbox[3]
        for text, means in CHARS:
            im, box = ink(font, text)
            px = list(im.resize((GW, GH), Image.BOX).tobytes())
            out.append((means, 100 * im.width // im.height, 100 * im.height // height,
                        100 * (box[3] - base) // height, px))
    print("/* Written by tools/make_glyphs.py from the font Inter (SIL OFL 1.1, tools/Inter-OFL.txt). Do not edit. */")
    print("#ifndef WN_GLYPHS_H\n#define WN_GLYPHS_H")
    print("#define WN_GW %d\n#define WN_GH %d\n#define WN_GLYPHS %d" % (GW, GH, len(out)))
    print("/* aspect: width/height, height: of a digit's, drop: below the base line; all in percent */")
    print("typedef struct { char text[3]; short aspect, height, drop; unsigned char px[WN_GW * WN_GH]; } wn_glyph;")
    print("static const wn_glyph wn_glyphs[WN_GLYPHS] = {")
    for means, a, h, d, px in out:
        print('{"%s",%d,%d,%d,{%s}},' % (means, a, h, d, ",".join(map(str, px))))
    print("};\n#endif")


main()
