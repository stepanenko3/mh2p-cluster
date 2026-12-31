/* wn_source - where the pictures come from: the cockpit's display on the MH2p (source_screen.c), picture files
 * on a computer (source_file.c). Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#ifndef WN_SOURCE_H
#define WN_SOURCE_H
#include <stdio.h>
#include "wn_reader.h"

typedef struct wn_source wn_source;
/* what: source_file: a folder; source_screen: the display's id. area: the part to read (w 0: all of it). */
wn_source *wn_source_open(const char *what, const wn_rect *area, FILE *log);
/* The picture now; 0 when there is one. It stays valid until the next call. Its pixels are there only where
 * wn_source_fill() was called for them, a wn_fill of the source. */
int wn_source_grab(wn_source *s, wn_image *out);
void wn_source_fill(void *source, int x, int y, int w, int h, int step);
/* The ms spent on turning the pictures into greys so far, in wn_source_fill(). */
long wn_source_grey_ms(const wn_source *s);
void wn_source_close(wn_source *s);
/* Writes the windows there are to the log (waze_turns=probe). */
void wn_source_report(wn_source *s, FILE *log);
/* The picture on the i-th of all displays, for the probe: 0 and out->px from malloc(); 1: none on this one (or it is
 * the one that is read anyway); -1: no more displays. */
int wn_source_other(wn_source *s, int i, wn_image *out, int *id, FILE *log);
#endif
