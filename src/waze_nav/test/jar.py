"""Runs state file records through the JAR's own parseAndApply(), cut out of CarPlayClusterIntegration.java with everything
it calls on Audi's side replaced by a line of output. Needs Docker (a JDK 8 image).
Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later."""
import os, re, subprocess, tempfile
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
  void stopRouteGuidance(){rgActive=false;lastManeuverType=-1;lastCurrentSlotIapIdx=-1;maneuverInitialDistance=0;lastLaneSignature="";out("stop");}
  void updateManeuver(int t,int a,int j,int d,String r,int[] x,String e){out("maneuver "+t+" angle "+a+" junction "+j+" side "+d+" road '"+r+"'");}
  void updateDistance(int m){out("distance "+m);}
  void updateDestination(int a,int b,String c){}
  void updateLanes(boolean s,int[] a,int[] b,int[] c,int[][] d){out("lanes "+s);}
  %s
  public static void main(String[] a) throws Exception { T t=new T(); int i=0;
    for(String r : new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(a[0])),"UTF-8").split("\\u0001",-1)){
      System.out.println("# "+(i++));
      if(r.equals("new")) t=new T(); else t.parseAndApply(r); } }
}""" % ("\n".join(re.findall(r"public static final int MT_\w+\s*=\s*-?\d+;", open(os.path.join(here, "../../../lsd/de/audi/app/terminalmode/smartphone/carplay/CarPlayManeuverMapper.java"), encoding="utf-8").read())), body)


def run(drives):
    """drives: lists of records, each list for a JAR just started. Returns lists of lists of output lines."""
    recs = [r for d in drives for r in ["new"] + list(d)]
    with tempfile.TemporaryDirectory(dir=os.path.expanduser("~")) as d:
        open(d + "/T.java", "w", encoding="utf-8").write(java)
        open(d + "/records", "w", encoding="utf-8", newline="").write("\x01".join(recs))
        p = subprocess.run(["docker", "run", "--rm", "--network", "none", "-v", d + ":/t", "-w", "/t", os.environ.get("JDK", "eclipse-temurin:8-jdk-alpine"), "sh", "-c",
                            "javac -nowarn -encoding UTF-8 T.java 2>&1 && java T records"], capture_output=True, text=True)
    out = {}; k = None
    for l in p.stdout.splitlines():
        if l.startswith("# ") and l[2:].isdigit(): k = int(l[2:]); out[k] = []
        elif k is not None: out[k].append(l)
    if p.returncode or len(out) != len(recs): raise SystemExit("jar: " + p.stdout[-3000:] + p.stderr[-2000:])
    res = []; k = 0
    for d in drives:
        res.append([out[k + 1 + i] for i in range(len(d))]); k += 1 + len(d)
    return res
