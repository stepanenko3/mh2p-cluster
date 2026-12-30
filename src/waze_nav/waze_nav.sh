#!/bin/ksh
#
# waze_nav.sh - keeps waze_nav running (waze_turns in settings.txt), which
# reads the turn off Waze's card on the cockpit map. Persist/install.sh starts
# it in the background at every boot. The marker cluster/waze_turns holds the
# mode: probe, log, trial or show. When waze_nav ends it is started again after 5 s,
# doubling up to 5 min, at most 10 times per start of the MMI. Before every
# start and after every end a turn left in the state file is taken back.
#
# Log: /tmp/waze_nav.log, at most 450 kB per start of the MMI. Once a minute,
# when it changed, it is copied to the ModKit log folder (the next stick run
# takes it along) as waze_nav.log, with the one before as waze_nav.log.old. A
# start in which no CarPlay map ran only writes the short waze_nav-idle.log,
# so it does not push out the log of a drive.
#
# probe, log and trial keep pictures of the cockpit in the folder waze_shots there (at
# most 192, 50 MB); the installer moves them to the card.
#
# Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.

DIR=${WAZE_NAV_DIR:-/eso/bin/apps/cluster}
TMPD=${WAZE_NAV_TMP:-/tmp}
KEEP=${WAZE_NAV_KEEP:-/mnt/ota/modkit/Logs}
STEP=${WAZE_NAV_STEP:-5}
MINUTE=${WAZE_NAV_MINUTE:-60}
MARK=$DIR/waze_turns
LOG=$TMPD/waze_nav.log
PIDF=$TMPD/waze_nav.pid
STATE=$TMPD/cluster_cp.state
MAX_STARTS=10

[[ -f "$MARK" && -x "$DIR/waze_nav" ]] || exit 0
if { read p < "$PIDF" && [[ -n "$p" && -d "/proc/$p" ]]; } 2>/dev/null; then
        exit 0
fi
print $$ > "$PIDF" 2>/dev/null
rm -f "$LOG"

if [[ -d "$KEEP" ]]; then
        (
                last=""
                turned=0
                while [[ -f "$MARK" ]]; do
                        sleep $MINUTE
                        now=$(ls -l "$LOG" 2>/dev/null)
                        [[ -z "$now" || "$now" == "$last" ]] && continue
                        if [[ $turned -eq 0 ]]; then
                                on=0
                                while IFS= read -r line; do
                                        case "$line" in *"CarPlay map on"*) on=1; break ;; esac
                                done < "$LOG"
                                if [[ $on -eq 0 ]]; then
                                        cp -f "$LOG" "$KEEP/waze_nav-idle.log" 2>/dev/null
                                        last="$now"
                                        continue
                                fi
                                [[ -f "$KEEP/waze_nav.log" ]] && mv -f "$KEEP/waze_nav.log" "$KEEP/waze_nav.log.old"
                                turned=1
                        fi
                        cp -f "$LOG" "$KEEP/waze_nav.log.new" 2>/dev/null && mv -f "$KEEP/waze_nav.log.new" "$KEEP/waze_nav.log" && last="$now"
                done
        ) >/dev/null 2>&1 &
fi

# probe, log and trial also keep a record of the unit: load, memory, programs that come
# and go, and the ends of the mod's own logs (wn_health.c). It ends with the marker.
mode=""
read mode < "$MARK"
case "$mode" in
        probe|log|trial) [[ -d "$KEEP" ]] && "$DIR/waze_nav" --mode=health --dir="$KEEP" --from="$TMPD" --while="$MARK" >/dev/null 2>&1 & ;;
esac

n=0
pause=$STEP
while [[ -f "$MARK" ]]; do
        mode=""
        read mode < "$MARK"
        case "$mode" in probe|log|trial|show) ;; *) print "waze_nav.sh: unknown mode '$mode'" >> "$LOG"; break ;; esac
        n=$((n + 1))
        "$DIR/waze_nav" --cleanup --state="$STATE" 2>/dev/null
        print "waze_nav.sh: start $n, mode $mode" >> "$LOG"
        t0=$SECONDS
        shots=""
        [[ $mode != show && -d "$KEEP" ]] && shots="--shots=$KEEP/waze_shots"
        "$DIR/waze_nav" --mode=$mode --state="$STATE" --log="$LOG" $shots >/dev/null 2>> "$LOG"
        rc=$?
        up=$((SECONDS - t0))
        "$DIR/waze_nav" --cleanup --state="$STATE" 2>/dev/null
        print "waze_nav.sh: ended with $rc after $up s" >> "$LOG"
        if [[ $n -ge $MAX_STARTS ]]; then
                print "waze_nav.sh: $n starts, no more until the MMI starts again" >> "$LOG"
                break
        fi
        if [[ $up -ge 60 ]]; then
                pause=$STEP
        else
                pause=$((pause * 2))
                [[ $pause -gt 300 ]] && pause=300
        fi
        [[ -f "$MARK" ]] && sleep $pause
done
rm -f "$PIDF"
