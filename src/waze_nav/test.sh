#!/bin/sh
# waze_nav's tests on a computer (macOS or Linux): the filter, the state file and, with a font, the reader.
#   sh test.sh [FONT.ttf]
# The reader's part needs python3 with Pillow, numpy and av (PYTHON=... names another python) and draws its own
# pictures; no picture of a car or a phone is part of this repository.
set -e
cd "$(dirname "$0")"
# about 3 GB of pictures: gone afterwards, unless OUT= names a folder to keep them in
[ -n "$OUT" ] || { OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT; trap 'exit 1' INT TERM; }
PYTHON=${PYTHON:-python3}
CC=${CC:-cc}
F="-std=gnu99 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
$CC $F $SAN test/unit.c wn_filter.c wn_state.c wn_shot.c wn_health.c wn_video.c wn_reader.c -o "$OUT/unit" -lpthread -lm
$CC $F $SAN main.c wn_reader.c wn_filter.c wn_state.c wn_shot.c wn_health.c wn_video.c source_file.c -o "$OUT/waze_nav" -lm
$CC $F -O2 test/wn_read_tool.c wn_reader.c -o "$OUT/read" -lm
$CC $F $SAN test/screen.c -o "$OUT/screen"
"$OUT/unit" & u=$!; "$OUT/screen" & s=$!; wait $u; wait $s
# the shell script needs a Korn shell; the unit has one
for k in mksh ksh; do command -v $k > /dev/null && { sh test/logs.sh $k; break; }; done
[ -n "$1" ] || { echo "no font named: the reader is not tested"; exit 0; }
N=${COUNT:-360}
gen() { "$PYTHON" test/make_frames.py "$OUT/$1" "$FONT" --count "$N" --h264 $2 --seed "$3"; }
FONT=$1
gen dark "" 11 & gen light --light 12 & gen none --negative 13 & gen more --more 14 & gen small --small 15 & gen lanes --lanes 16 & gen signs --signs 17 & gen lights "--signs --count 400" 717 & gen roads --roads 18 & gen bare --bare 19 & gen messages --messages 20 & gen half --half 21 & gen glass --glass 22 & gen glow --glow 23 & gen night --night 30 & wait
gen glow_poor "--glow --poor" 24 & gen glass_poor "--glass --poor" 25 & gen signs_poor "--signs --poor" 131 & gen light_poor "--light --poor" 226 & gen day --day 28 & gen back --back 29 & wait
rc=0
for d in dark light none signs lights more small; do "$PYTHON" test/score.py "$OUT/$d" "$OUT/read" || rc=1; done
# lanes in place of the arrow: some are drawn too faint to tell apart, those are left alone
"$PYTHON" test/score.py "$OUT/lanes" "$OUT/read" --need=90 || rc=1
# roads as dark as the card that run into it: one along its edge may hide where it ends
"$PYTHON" test/score.py "$OUT/roads" "$OUT/read" --need=90 || rc=1
# cards without a whole outline, read from the writing outwards; a light one on a light map may show no edge at all
"$PYTHON" test/score.py "$OUT/bare" "$OUT/read" --need=80 || rc=1
# messages on glass over another app, the ground of another grey at every end; what counts is that none is read wrong
"$PYTHON" test/score.py "$OUT/messages" "$OUT/read" --need=75 || rc=1
# a small roundabout of which only the bright way through shows, among lines that only look like it
"$PYTHON" test/score.py "$OUT/half" "$OUT/read" --need=90 || rc=1
# the way back through a roundabout: begins on the ring, the head points down; with the dim rest of the ring not to be
# seen it is the picture of a U-turn, which leads the same way
"$PYTHON" test/score.py "$OUT/back" "$OUT/read" --need=65 --ring-unseen --plain-most=126 || rc=1
# the phone's own cockpit cards, white on a white map as well; the ring of a roundabout is hardly drawn on some
"$PYTHON" test/score.py "$OUT/glass" "$OUT/read" --need=90 --ring-unseen --plain-most=5 || rc=1
# the same with the route shining through beside the arrow
"$PYTHON" test/score.py "$OUT/glow" "$OUT/read" --need=90 --ring-unseen --plain-most=5 "--never=a hole, but no roundabout" || rc=1
# the phone's grey card by night, with the bright route under the arrow, or as high as three lines of a street's name make it
"$PYTHON" test/score.py "$OUT/night" "$OUT/read" --need=90 || rc=1
# the same with the route right under the number of a roundabout's exit, and the flag as the phone draws it by day
"$PYTHON" test/score.py "$OUT/day" "$OUT/read" --need=70 || rc=1
# and on a worse screen: white at 235 of 255, dimmed, blurred
for d in glow glass; do "$PYTHON" test/score.py "$OUT/${d}_poor" "$OUT/read" --need=90 --ring-unseen || rc=1; done
for d in signs light; do "$PYTHON" test/score.py "$OUT/${d}_poor" "$OUT/read" || rc=1; done
exit $rc
