/* play - a recorded drive as a list of events, for the simulator (sim.c) and for the player beside the real program
 * (player.c). Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 *
 * FOLDER/timeline.txt, one event a line, in order:  MILLISECONDS VERB [ARGUMENT]
 *   frame FILE   the display shows FOLDER/FILE (a .wns of wn_shot.h, or a .pgm) from now on
 *   blind 1|0    reading the display fails
 *   map 1|0      the CarPlay map is on the cockpit (its two marker files)
 *   video 0|1    the phone's video stops: no new bytes in WORK/ring, the header of altscreen.c's ring; the picture stays
 *   state FILE   the phone's library writes this record, the way dio_cluster.so does
 *   crash        the program dies (sim only)
 *   end
 * Like the JAR, it looks at the state file every 250 ms; a record that differs from the last goes to stdout. */
#ifndef PLAY_H
#define PLAY_H
#include "../../wn_reader.h"

int play_load(const char *folder, const char *work);    /* work: where state, session and video lie */
/* Everything due up to t. Returns 1 for a crash (call again to go on), 2 at the end, else 0. */
int play_until(long long t);
long long play_next(void);                              /* when the next event or look is due */
const char *play_frame_name(void);                      /* "" before the first, "blind" */
int play_picture(const char *path, wn_image *im);       /* reads a file; im->px is from malloc() */
extern char play_folder[256];
#endif
