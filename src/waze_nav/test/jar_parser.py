#!/usr/bin/env python3
"""Runs waze_nav's records through the JAR's own parseAndApply(), cut out of CarPlayClusterIntegration.java with
everything it calls on Audi's side replaced by a line of output. Needs Docker (a JDK 8 image).
    python3 test/jar_parser.py UNIT      UNIT: the program built from test/unit.c
Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later."""
import os, re, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "../../../lsd/de/audi/app/terminalmode/smartphone/carplay/CarPlayClusterIntegration.java"), encoding="utf-8").read()


def method(sig):
    i = src.index(sig); d = 0; j = src.index("{", i)
    k = j; q = None
    while True:                      # braces outside of comments and strings
        two = src[k:k + 2]
        if q is None and two == "/*": k = src.index("*/", k) + 2; continue
        if q is None and two == "//": k = src.index("\n", k); continue
        c = src[k]
        if q: 
            if c == "\\": k += 1
            elif c == q: q = None
        elif c in "\"'": q = c
        elif c == "{": d += 1
        elif c == "}":
            d -= 1
            if not d: return src[i:k + 1]
        k += 1


body = method("private void parseAndApply(") + "\n" + method("int[] parseAnglesCsv(") + "\n" + method("String extractRoadDesignation(") + "\n" + method("boolean looksLikeRoadDesignation(")
body = re.sub(r"\bstatic (?=String extract|int\[\] parse|boolean looks)", "", body)
java = """
public class T {
  static class CarPlayManeuverMapper { %s }
  int lastRouteState=-1,lastManeuverType=-1,lastManeuverDistance=-1,lastDistanceRemaining=-1,lastTimeRemaining=-1,lastDrivingSide=-1,
      lastJunctionType=-1,lastExitAngle=0,lastSourceSupportsRg=-1,parseCallCount=9,lastCurrentSlotIapIdx=-1,maneuverInitialDistance,
      cachedRoundaboutDirection,lastRoundaboutManeuverType;
  String lastDestination,lastManeuverDescription,lastManeuverRoad,lastExitInfo,lastJunctionAnglesCsv,lastLaneSignature="off";
  boolean rgActive,inRoundabout; Object clusterService=null;
  void logCluster(String s){}
  void out(String s){System.out.println(s);}
  void startRouteGuidance(){rgActive=true;out("start");}
  void stopRouteGuidance(){rgActive=false;out("stop");}
  void updateManeuver(int t,int a,int j,int d,String r,int[] x,String e){out("maneuver "+t+" angle "+a+" junction "+j+" side "+d+" road '"+r+"'");}
  void updateDistance(int m){out("distance "+m);}
  void updateDestination(int a,int b,String c){}
  void updateLanes(boolean s,int[] a,int[] b,int[] c,int[][] d){out("lanes "+s);}
  %s
  public static void main(String[] a) throws Exception { T t=new T();
    for(int i=0;i<a.length;i++){ System.out.println("# "+new java.io.File(a[i]).getName());
      t.parseAndApply(new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(a[i])),"UTF-8")); } }
}""" % ("\n".join(re.findall(r"public static final int MT_\w+\s*=\s*-?\d+;", open(os.path.join(here, "../../../lsd/de/audi/app/terminalmode/smartphone/carplay/CarPlayManeuverMapper.java"), encoding="utf-8").read())), body)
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
    ("roundabout", rec(12, -90, 200, 1003), ["maneuver 28 angle -90 junction 1 side 0 road ''", "distance 200"]),
    ("exit 3", rec(14, 3, 150, 1006), ["maneuver 3 angle 0 junction 1 side 0 road 'Exit 3'", "distance 150"]),
    ("uturn right", rec(11, 0, 120, 1004), ["maneuver 4 angle 180 junction 0 side 1 road ''", "distance 120"]),
    ("arrive far", rec(13, 0, 200, 1005), ["maneuver 3 angle 0 junction 0 side 0 road ''", "distance 200"]),
    ("arrive near", rec(13, 0, 60, 1005), ["maneuver 12 angle 0 junction 0 side 0 road ''", "distance 60"]),
    ("taken back", waze + "\n" * 90, ["stop"]),
    ("google", google, ["start", "maneuver 1 angle -90 junction 0 side 0 road ''", "distance 500"]),
    ("google, our lines behind", google + "\n\n" + rec(R, 0, 9, 1).split("lane_active:b:false\n")[1], []),
]
with tempfile.TemporaryDirectory(dir=os.path.expanduser("~")) as d:
    open(d + "/T.java", "w", encoding="utf-8").write(java)
    names = []
    for i, (n, t, _) in enumerate(steps):
        names.append("%02d" % i); open(d + "/" + names[-1], "w").write(t)
    p = subprocess.run(["docker", "run", "--rm", "--network", "none", "-v", d + ":/t", "-w", "/t", os.environ.get("JDK", "eclipse-temurin:8-jdk-alpine"), "sh", "-c",
                        "javac -nowarn -encoding UTF-8 T.java 2>&1 && java T " + " ".join(names)], capture_output=True, text=True)
got = [b.split("\n")[1:-1] for b in ("\n" + p.stdout).split("\n# ")[1:]] if p.returncode == 0 else []
if len(got) != len(steps): sys.exit("FAIL: " + p.stdout[-3000:] + p.stderr[-2000:])
got[-1] = p.stdout.split("# %02d\n" % (len(steps) - 1))[1].splitlines(); got[:-1] = [p.stdout.split("# %02d\n" % i)[1].split("# %02d\n" % (i + 1))[0].splitlines() for i in range(len(steps) - 1)]
bad = 0
for (n, _, want), g in zip(steps, got):
    if g != want: bad += 1; print("FAIL %s: wanted %s, got %s" % (n, want, g))
print("jar parser: %d records, %d wrong" % (len(steps), bad))
sys.exit(bad != 0)
