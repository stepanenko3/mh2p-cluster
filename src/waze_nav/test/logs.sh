#!/bin/sh
# logs.sh KSH: which starts' logs waze_nav.sh keeps, with a stand-in for waze_nav: seven starts with a CarPlay map and
# some without, the power going off at every step of the renaming, and collect.sh taking them to a card.
# Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
K=${1:-ksh}
H=$(cd "$(dirname "$0")/.." && pwd)
D=$(mktemp -d) || exit 1
trap 'rm -rf "$D"' EXIT
bad=0; n=0
ok() { n=$((n + 1)); [ "$1" = "$2" ] || { bad=$((bad + 1)); echo "FAIL $3: is '$1', not '$2'"; }; }
mkdir "$D/unit" "$D/tmp" "$D/keep" "$D/bin"
export WAZE_NAV_DIR="$D/unit" WAZE_NAV_TMP="$D/tmp" WAZE_NAV_KEEP="$D/keep" WAZE_NAV_STEP=1 WAZE_NAV_MINUTE=0.1 D
# the stand-in: its log says which start it is, the other logs' ends come once waze_nav.sh has made room
cat > "$D/unit/waze_nav" <<'X'
#!/bin/sh
case "$*" in
*--cleanup*) exit 0 ;;
*mode=health*)
        [ -f "$D/map" ] || exit 0
        while [ ! -f "$D/tmp/waze_nav.turned" ]; do [ -f "$D/unit/waze_turns" ] || exit 0; sleep 0.02; done
        for i in cluster altscreen; do cat "$D/no" > "$D/keep/waze_nav-of-$i.log"; done; : > "$D/done" ;;
*)      cat "$D/no" >> "$D/tmp/waze_nav.log"; [ -f "$D/map" ] && echo "CarPlay map on" >> "$D/tmp/waze_nav.log"
        while [ -f "$D/unit/waze_turns" ]; do sleep 0.05; done ;;
esac
X
# mv, rm, cp and sync that stop the power (their shell) at step $D/cut
for c in mv rm cp sync; do
        [ $c = sync ] && real=true || real=$(command -v $c)
        cat > "$D/bin/$c" <<X
#!/bin/sh
if [ -f "$D/cut" ] && [ ! -f "$D/tmp/waze_nav.pid.new" ] && case "\$*" in *"$D/keep/"*|"") true ;; *) false ;; esac; then
        k=\$(cat "$D/cut"); echo \$((k - 1)) > "$D/cut"
        [ \$k -le 0 ] && { : > "$D/off"; kill -9 \$PPID; exit 1; }
fi
exec $real "\$@"
X
done
chmod 755 "$D/unit/waze_nav" "$D/bin/"*
# start NUMBER map|idle [CUT]
start() {
        echo "start $1" > "$D/no"; rm -f "$D/map" "$D/done" "$D/off" "$D/cut"
        [ "$2" = map ] && : > "$D/map"
        [ -n "$3" ] && echo "$3" > "$D/cut"
        echo log > "$D/unit/waze_turns"
        PATH="$D/bin:$PATH" "$K" "$H/waze_nav.sh" > /dev/null 2>&1 &
        p=$!; i=0
        while [ $i -lt 200 ]; do
                [ -f "$D/off" ] && break
                if [ "$2" = map ]; then [ -f "$D/done" ] && grep -q "^start $1\$" "$D/keep/waze_nav.log" 2>/dev/null && break
                else grep -q "^start $1\$" "$D/keep/waze_nav-idle.log" 2>/dev/null && break; fi
                sleep 0.05; i=$((i + 1))
        done
        rm -f "$D/unit/waze_turns"; wait $p 2>/dev/null; sleep 0.15; rm -f "$D/tmp/"waze_nav*
}
of() { sed -n 's/^start //p' "$D/keep/$1" 2>/dev/null | head -1; }
# the starts of the five places; -: nothing there, a/b: two starts' logs in one place
kept() {
        for t in "" .old .old2 .old3 .old4; do
                s=$(for f in "waze_nav.log$t" "waze_nav-of-cluster$t.log" "waze_nav-of-altscreen$t.log"; do of "$f"; done | sort -u | tr '\n' '/')
                printf '%s ' "${s:--}"
        done | sed 's,/ , ,g; s/ $//'
}
clean() { rm -rf "$D/keep"; mkdir "$D/keep"; }

start 1 map; start 2 idle; start 3 map; ok "$(kept)" "3 1 - - -" "a start without a map takes no place"
start 4 map; start 5 idle; start 6 idle; start 7 map; start 8 map
ok "$(kept)" "8 7 4 3 1" "five drives"
start 9 map; start 10 idle; start 11 map; ok "$(kept)" "11 9 8 7 4" "seven: the two oldest are gone"
ok "$(ls "$D/keep" | grep -c turn)" 0 "nothing on its way"
# logs of the version before: two places
clean; for t in "" .old; do echo "start 1$t" | sed 's/1.old/0/' > "$D/keep/waze_nav.log$t"; cp "$D/keep/waze_nav.log$t" "$D/keep/waze_nav-of-cluster$t.log"; done
start 2 map; ok "$(kept)" "2 1 0 - -" "logs of the version before move on"
# the power goes off at every step: afterwards at most one drive is lost, never two in one place, and the order stays
mkdir "$D/full"; clean; for i in 1 2 3 4 5; do start $i map; done; cp "$D/keep/"* "$D/full/"
k=0
while [ $k -lt 60 ]; do
        clean; cp "$D/full/"* "$D/keep/"
        start 6 map $k; cut=$(ls "$D/off" 2>/dev/null)
        all=" $(cat "$D/keep/"waze_nav.log* 2>/dev/null | sed -n 's/^start //p' | sort -u | tr '\n' ' ')"
        for i in 2 3 4 5; do case "$all" in *" $i "*) ;; *) ok "$all" "with $i" "cut at step $k" ;; esac; done
        start 7 map; got=$(kept)
        case "$got" in "7 6 5 4 3"|"7 5 4 3 2") ok 1 1 ;; *) ok "$got" "7 6 5 4 3 or 7 5 4 3 2" "the start after a cut at step $k" ;; esac
        [ -z "$cut" ] && break
        k=$((k + 1))
done
[ $k -gt 15 ] && [ $k -lt 60 ]; ok $? 0 "cuts tried: $k"
# to the card
clean; cp "$D/full/"* "$D/keep/"; : > "$D/keep/waze_nav.turn2"; echo idle > "$D/keep/waze_nav-idle.log"; echo other > "$D/keep/hud-feed.log"
mkdir -p "$D/keep/waze_shots" "$D/card/Mods/X"; echo a > "$D/keep/waze_shots/p0001_19700101_000001_s1.wns"
MOD_PATH="$D/card/Mods/X" WAZE_KEEP="$D/keep" MEDIA_PATH="$D/card" "$K" -c 'print() { printf "%s\n" "$*"; }; . "$1"; waze_collect all' x "$H/collect.sh" > "$D/said"
ok "$(ls "$D/keep")" "hud-feed.log" "nothing of it left on the unit"
ok "$(ls "$D/card/Logs" | grep -c waze_nav)" 16 "all five on the card: $(cat "$D/said")"
ok "$(cat "$D/card/Logs/waze_nav.log.old4" | sed -n 2p)" "start 1" "the oldest too"
echo "logs of the last starts: $n checks, $bad failed, $k cuts"
[ $bad = 0 ]
