# waze_nav

Waze gives the car no turns over CarPlay, only its map. This program reads the turn off Waze's card on the cockpit map
(arrow and distance) and hands it to the same place the iPhone's own route guidance goes, so Audi's box and the head-up
display show it. `waze_turns` in `settings.txt`, off by default. Audi MH2p only.

**State: version 21 has shown turns in one car (Q8, P2873), on three short drives on 2026-12-31. What was wrong there is in
`docs/audi-notes.md`; version 22 has been on a computer only.**

```
display 2 (cockpit picture) -> card -> arrow + distance -> filter -> /tmp/cluster_cp.state -> JAR -> box, head-up display
```

| File | |
|---|---|
| `wn_reader.c` | finds the card in the picture, reads arrow and distance (m, km, ft, mi), says why when it cannot |
| `wn_filter.c` | two equal readings before a turn shows; the distance does not jump up; gone after three looks (0.5 s at least) without a card, 1.5 s with an unknown turn on it, or 3 s with one that cannot be read |
| `wn_video.c` | does the phone's video still come? Reads the byte counter of `altscreen.so`'s ring; nothing new for 2.5 s: what is on the display is old, the turn goes |
| `wn_state.c` | reads and writes the state file next to `dio_cluster.so`, which keeps it open: in place, in one write, marked as ours |
| `source_screen.c` | the picture on the unit (`screen_read_display`, read only), turned into greys only where the reader looks; `source_file.c` the same from files |
| `waze_nav.sh` | starts it at boot, starts it again (10 times at most), keeps the log |

Rules it keeps:

- It writes the state file, its log and, with `probe`, `log` and `trial`, pictures of the cockpit (at most 192, 50 MB). Nothing goes to the car's assistants or its buses.
- Nothing is better than something wrong: an icon or a number it is not sure of shows nothing.
- An app with guidance of its own (Google Maps, Apple Maps) comes first; ours is taken back at once. A phone that has said
  nothing about a route yet (no state file, or only "no session") does not guide: 3 s after the CarPlay map is there, Waze's
  turn is shown.

Limits: only while the map with the card is in the cockpit. No street, lanes or arrival time. Waze draws some
roundabouts as a ring of arcs with the exit's number and no direction: those give the distance and "Exit N" in the
street's line, without an arrow (not seen in a car yet). Where Waze draws the lanes in place of the arrow, the bright ones
give the turn if they all say the same and a dim one beside them can be read; lanes that are too faint, or straight on,
show nothing. Other cards of Waze's with a distance (a warning, a camera, police) are no turns. The card may be
anywhere in the picture and move at any time: its place is remembered only to look there first.
Waze can change its card at any time; then nothing is shown until the reader knows the new one.

## Modes

`waze_turns=probe` and `log` show nothing, `trial` shows the turn. All three write `waze_nav.log` and keep pictures of the cockpit's display, as the
reader saw them: with every new turn or card, and now and then. At most 160 of them and 50 MB, and never when the volume
gets full; a new start takes its share from the one that has the most (`wn_shot.h`). The unit keeps the logs of the last
five starts with a CarPlay map, `waze_nav.log` and `waze_nav.log.old` to `.old4`. `probe` adds the displays and windows of the unit, the time a read takes and a picture of each
other display every two minutes. The pictures show where the car is.

Both also run `waze_nav --mode=health`, a process of its own (`wn_health.c`). It only reads: `waze_nav-health.log` has the
load of each core and the free memory every 10 s, the busiest programs and those that came and went every minute, the
memory of the mod's own programs and the free space every 5 minutes. `waze_nav-of-NAME.log` is the end of the mod's own
`/tmp/NAME.log`, which a restart of the MMI would lose, with `.old` to `.old4` for the starts before. With `waze_turns=1` none of this runs.

The next ModKit run moves the pictures to `Logs/waze_shots/` on the card (`collect.sh`). After a `probe` that saw a CarPlay
map it brings the logs as well and takes the program off the unit; one more run would install it again.
`tools/unshot.c` turns a `.wns` into a `.pgm`.

## Build and test

```sh
sh build.sh                    # Docker and the toolchain image, see the file; copies to the ModKit overlay
sh test.sh                     # filter and state file
sh test.sh Inter.ttf           # and the reader, on pictures it draws itself (python3 with Pillow, numpy, av); the set
                               # `more` holds shapes that real captures showed the reader had wrong, `lanes` the lanes in
                               # place of the arrow, `signs` cards with a distance and no turn, `roads` dark roads that
                               # run into the card, `bare` cards without a whole outline
python3 test/drive.py WAZE_NAV Inter.ttf [--soak 3600]    # the whole program against a phone that writes as well
python3 test/jar_parser.py UNIT                            # records read back by the parser of CarPlayClusterIntegration
```

### Whole drives

`test/sim/` plays recorded drives (pictures with times, and a separate file with what the card says) through the program
and hands the state file to the JAR's own parser, so the score is of what the box would get:

```sh
cc -std=gnu99 -O2 test/sim/pack.c wn_shot.c wn_reader.c -o pack -lm
cc -std=gnu99 -O2 -DWN_SIM main.c wn_reader.c wn_filter.c wn_state.c wn_shot.c wn_health.c test/sim/sim.c test/sim/play.c -o sim -lm
python3 test/sim/make_drive.py DRIVES Inter.ttf pack       # draws the drives
python3 test/sim/run.py DRIVES OUT sim                     # every drive with 22 faults, clock as fast as it goes
python3 test/sim/run.py DRIVES OUT2 sim --real --same=OUT  # the same on the real clock
sh test/sim/qnx.sh OUT SERIAL PARTS twins.clean            # the car's own binary in QNX 6.5 under QEMU
```

`-DWN_SIM` changes the clock and writes the readings down; without it `main.c` compiles to the same program as before.
Faults: card gone, pictures dropped, late or standing still, slow or failing reads, a display that fails until it is opened anew, black screen, a call, Google Maps and
back, a restart, a disconnect, a phone that never writes a record or only "no session". `make_drive.py ... s17` draws three minutes with everything (town, motorway, jams, tunnels, other cards of Waze's over this one, a card that moves, jumps of the distance), `r17` the random drive number 17 (any turn, size, place and form of
the card, metres or miles), `run.py --faults=clean,mix1,mix2` puts several faults one after another at random times.
`OUT/report.html` shows a drive with its time line; its head-up display is an imitation.

GPL-3.0-or-later, a program of its own like `maneuver_render`. `wn_glyphs.h` is drawn from the Inter font (SIL OFL 1.1).
No picture of a car or a phone is part of the repository; the tests draw their own.
