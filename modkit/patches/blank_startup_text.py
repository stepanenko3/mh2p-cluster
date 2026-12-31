#!/usr/bin/env python3
"""blank_startup_text.py <jar> - no text in the current-street field when a phone starts guiding.

initClusterDefaults() of CarPlayClusterIntegration and AndroidAutoClusterIntegration sends
"(c)2026 fifthBro / https://fifthbro.github.io/" to Audi's current-street field for 5 s, on an Audi over the turn on the
head-up display. The sources in lsd/ send an empty string there; the released classes are older. This makes them do the
same: the char array the text is decoded into gets the length 0 and the loop that fills it no rounds. Four bytes per
class, same length, every other class untouched. The credits stay where people read them: README.md, docs/.

Refuses a jar whose code is not exactly the expected one; a jar already done is left alone.
"""
import os
import sys
import zipfile

CLASSES = ("de/audi/app/terminalmode/smartphone/carplay/CarPlayClusterIntegration.class",
           "de/audi/app/terminalmode/smartphone/androidauto2/nav/AndroidAutoClusterIntegration.class")
# bipush 77, istore_3, <aload_2, arraylength>, newarray char, astore 4, iconst_0, istore 5, iload 5, <aload_2,
# arraylength>, if_icmpge +21, aload 4, iload 5, aload_2, iload 5, baload, iload_3, ixor, i2c, castore
HEAD, MID, TAIL = bytes.fromhex("104d3e"), bytes.fromhex("bc053a040336051505"), bytes.fromhex("a2001519041505 2c1505331d829255")
LENGTH, ZERO = bytes.fromhex("2cbe"), bytes.fromhex("0300")     # aload_2, arraylength -> iconst_0, nop
OLD, NEW = (HEAD + x + MID + x + TAIL for x in (LENGTH, ZERO))


def main(jar):
    done = 0
    with zipfile.ZipFile(jar) as z:
        entries = [(i, z.read(i)) for i in z.infolist()]
    names = [i.filename for i, _ in entries]
    for c in CLASSES:
        if names.count(c) != 1:
            sys.exit(f"error: {jar}: {c} is there {names.count(c)} times")
    out = []
    for info, data in entries:
        if info.filename in CLASSES:
            if data.count(NEW) == 1 and OLD not in data:
                done += 1
            elif data.count(OLD) == 1 and NEW not in data:
                data = data.replace(OLD, NEW)
            else:
                sys.exit(f"error: {jar}: {info.filename} is not the expected class, nothing written")
        out.append((info, data))
    if done == len(CLASSES):
        print("startup text: already empty")
        return
    tmp = jar + ".new"
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
        for info, data in out:
            z.writestr(info, data)
    os.replace(tmp, jar)
    print("startup text: empty in 2 classes")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
