#!/usr/bin/env python3
"""Runs waze_nav's records through the JAR's own parser (jar.py).
    python3 test/jar_parser.py UNIT      UNIT: the program built from test/unit.c
Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later."""
import os, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jar
rec = lambda *a: subprocess.run([sys.argv[1], "record"] + [str(x) for x in a], capture_output=True, text=True, check=True).stdout
waze = ("@cluster_cp\nsession_active:b:true\nroute_state:n:1\ndestination:s:Home\nsource_name:s:Waze\nsource_supports_rg:n:0\ndist_to_maneuver:n:0\n"
        "slot_count:n:0\ncurrent_slot:n:-1\nlane_active:b:false\n")
google = waze.replace("Waze", "Google Maps").replace("rg:n:0", "rg:n:1").replace("maneuver:n:0", "maneuver:n:500").replace(
    "slot_count:n:0\ncurrent_slot:n:-1", "slot_0_iap_idx:n:3\nslot_0_type:n:1\nslot_0_driving_side:n:0\nslot_0_junction_type:n:0\nslot_0_exit_angle:n:-90\nslot_count:n:1\ncurrent_slot:n:0")
R, L = 8, 5                          # wn_turn numbers
steps = [
    ("waze", waze, []),
    ("right 300", rec(R, 0, 300, 1001) + "\n" * 200, ["start", "maneuver 2 angle 90 junction 0 side 0 road ''", "distance 300"]),
    ("right 290", rec(R, 0, 290, 1001), ["distance 290"]),
    ("right 450 next", rec(R, 0, 450, 1002), ["distance 450"]),
    ("right 0", rec(R, 0, 0, 1002), ["distance -2"]),       # a distance of 0 the JAR drops; what it makes of this one: drive-sim's chain
    ("roundabout", rec(12, -90, 200, 1003), ["maneuver 28 angle -90 junction 1 side 0 road ''", "distance 200"]),
    ("exit 3", rec(14, 3, 150, 1006), ["maneuver 3 angle 0 junction 1 side 0 road 'Exit 3'", "distance 150"]),
    ("uturn right", rec(11, 0, 120, 1004), ["maneuver 4 angle 180 junction 0 side 1 road ''", "distance 120"]),
    ("arrive far", rec(13, 0, 200, 1005), ["maneuver 3 angle 0 junction 0 side 0 road ''", "distance 200"]),
    ("arrive near", rec(13, 0, 60, 1005), ["maneuver 12 angle 0 junction 0 side 0 road ''", "distance 60"]),
    ("taken back", waze + "\n" * 90, ["stop"]),
    ("google", google, ["start", "maneuver 1 angle -90 junction 0 side 0 road ''", "distance 500", "lanes false"]),
    ("google, our lines behind", google + "\n\n" + rec(R, 0, 9, 1).split("lane_active:b:false\n")[1], []),
]
got = jar.run([[t for _, t, _ in steps]])[0]
bad = 0
for (n, _, want), g in zip(steps, got):
    if g != want: bad += 1; print("FAIL %s: wanted %s, got %s" % (n, want, g))
print("jar parser: %d records, %d wrong" % (len(steps), bad))
sys.exit(bad != 0)
