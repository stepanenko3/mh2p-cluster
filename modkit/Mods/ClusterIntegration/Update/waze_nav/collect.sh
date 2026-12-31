# collect.sh - sourced by install.sh and uninstall.sh: brings what waze_nav
# kept on the unit (waze_turns=probe or log) to the card and takes it off the
# unit. The ModKit copies its log folder to the card as well, but leaves it on
# the unit. A file goes only when its copy on the card has the same size.
#
# waze_collect pictures   the pictures
# waze_collect all        the logs too
#
# Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.

WAZE_KEEP=${WAZE_KEEP:-/mnt/ota/modkit/Logs}

waze_size() {
    set -- $(ls -ln "$1" 2>/dev/null)
    print "${5:-none}"
}

waze_collect() {
    typeset logs f to n left size
    logs="${MEDIA_PATH:-${MOD_PATH%/Mods/*}}/Logs"
    n=0; left=0
    if [[ "$1" == all ]]; then
        rm -f "$WAZE_KEEP"/waze_nav.turn[0123]
        set -- "$WAZE_KEEP"/waze_nav*.log "$WAZE_KEEP"/waze_nav.log.old "$WAZE_KEEP"/waze_nav.log.old[234] "$WAZE_KEEP"/waze_nav.log.new "$WAZE_KEEP"/waze_nav-of-*.log.new "$WAZE_KEEP"/waze_nav_picture.pgm "$WAZE_KEEP"/waze_shots/*.wns
    else
        set -- "$WAZE_KEEP"/waze_shots/*.wns
    fi
    for f in "$@"; do
        [[ -f "$f" ]] || continue
        case "$f" in
            */waze_shots/*) to="$logs/waze_shots" ;;
            *) to="$logs" ;;
        esac
        mkdir -p "$to" 2>/dev/null
        size=$(waze_size "$f")
        if cp -f "$f" "$to/${f##*/}" 2>/dev/null && [[ "$size" != none && "$(waze_size "$to/${f##*/}")" == "$size" ]]; then
            rm -f "$f" && n=$((n + 1))
        else
            left=$((left + 1))
        fi
    done
    [[ -d "$WAZE_KEEP/waze_shots" ]] && rmdir "$WAZE_KEEP/waze_shots" 2>/dev/null
    [[ $n -gt 0 ]] && print "waze turns:        $n logs and pictures moved from the unit to $logs"
    [[ $left -gt 0 ]] && print "waze turns:        WARN $left files could not be copied to the card and stay in $WAZE_KEEP"
    return 0
}
