# waze_nav

Waze gives the car no turns over CarPlay, only its map. This program reads the turn off Waze's card on the cockpit map
(arrow and distance) and hands it to the same place the iPhone's own route guidance goes, so Audi's box and the head-up
display show it. `waze_turns` in `settings.txt`, off by default. Audi MH2p only.

**State: tested on a computer only. It has not run in a car yet.**

```
display 2 (cockpit picture) -> card -> arrow + distance -> filter -> /tmp/cluster_cp.state -> JAR -> box, head-up display
```

| File | |
|---|---|
| `wn_reader.c` | finds the card in the picture, reads arrow and distance (m, km, ft, mi), says why when it cannot |
| `wn_filter.c` | two equal readings before a turn shows; the distance does not jump up; gone after 3 s without a card |
| `wn_state.c` | reads and writes the state file next to `dio_cluster.so`, which keeps it open: in place, in one write, marked as ours |
| `source_screen.c` | the picture on the unit (`screen_read_display`, read only); `source_file.c` the same from files |
| `waze_nav.sh` | starts it at boot, starts it again (10 times at most), keeps the log |

Rules it keeps:

- It writes the state file, its log and, with `probe`, one picture. Nothing goes to the car's assistants or its buses.
- Nothing is better than something wrong: an icon or a number it is not sure of shows nothing.
- An app with guidance of its own (Google Maps, Apple Maps) comes first; ours is taken back at once.

Limits: only while the map with the card is in the cockpit. No street, lanes or arrival time. Waze draws some
roundabouts as a ring of arcs with the exit's number and no direction: those give the distance and "Exit N" in the
street's line, without an arrow (not seen in a car yet). The lanes card without a turn shows nothing. The card may be
anywhere in the picture and move at any time: its place is remembered only to look there first.
Waze can change its card at any time; then nothing is shown until the reader knows the new one.

## Modes

`waze_turns=probe` and `log` show nothing. Both write `waze_nav.log`, which the next ModKit run copies to `Logs/` on the
card; `probe` adds the displays and windows of the unit, the time a read takes and one picture of the cockpit
(`waze_nav_picture.pgm`). That picture shows where the car is.

## Build and test

```sh
sh build.sh                    # Docker and the toolchain image, see the file; copies to the ModKit overlay
sh test.sh                     # filter and state file
sh test.sh Inter.ttf           # and the reader, on pictures it draws itself (python3 with Pillow, numpy, av); the set
                               # `more` holds shapes that real captures showed the reader had wrong
python3 test/drive.py WAZE_NAV Inter.ttf [--soak 3600]    # the whole program against a phone that writes as well
python3 test/jar_parser.py UNIT                            # records read back by the parser of CarPlayClusterIntegration
```

GPL-3.0-or-later, a program of its own like `maneuver_render`. `wn_glyphs.h` is drawn from the Inter font (SIL OFL 1.1).
No picture of a car or a phone is part of the repository; the tests draw their own.
