/*
 * wn_shot - keeps the pictures the reader saw, for a look at them on a computer: lossless, about a quarter of a
 * megabyte each instead of 1.4, never more than a fixed number and size, never on a volume that is getting full.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#ifndef WN_SHOT_H
#define WN_SHOT_H
#include <stdio.h>
#include "wn_reader.h"

/* A start of the unit takes what room there is. When it is full, the start with the most pictures loses its oldest one for
 * each new one, until this one has as many: five long drives end with a fifth each, a single one may have it all. */
#define WN_SHOTS_MAX 160                        /* pictures of the cockpit, over all starts, */
#define WN_SHOTS_LOST 40                        /* of a turn just lost, among those, */
#define WN_SHOTS_LARGEST (2L * 1024 * 1024)     /* one picture is smaller than that */
#define WN_SHOTS_OTHERS 32                      /* of other displays, */
#define WN_SHOTS_BYTES (50L * 1024 * 1024)      /* and bytes of them all, over all starts */
#define WN_SHOTS_FREE (60L * 1024 * 1024)      /* what must stay free on the volume */

/* The picture as bytes, in memory from malloc(); *n is their number. NULL without memory. */
uint8_t *wn_shot_pack(const wn_image *im, long *n);
/* And back: 0 when done; im->px is from malloc(). */
int wn_shot_unpack(const uint8_t *b, long n, wn_image *im);

/* count: the pictures of this start; kept: of all; start: its number, the names end in it; no: the last picture's */
typedef struct { const char *dir; int count, kept, start, no, others, stopped, said; long bytes; long long last_ms; wn_reading was;
    int lost;                   /* set by the caller: a turn is shown and this picture has none */
    int losses; } wn_shots;
/* Looks what the folder holds from earlier starts, and makes it. */
void wn_shots_open(wn_shots *s, const char *dir);
/* Would wn_shots_look() keep it, room and number apart? Then the whole picture has to be there. */
int wn_shots_due(const wn_shots *s, const wn_reading *rd, long long now);
/* Keeps the picture if it is worth it: another turn, a card at another place, an icon not known, a card come or gone,
 * at most every 3 s, later 15 s; what a shown turn is lost on sooner, WN_SHOTS_LOST of them; and one now and then whatever it shows. Half of the pictures are for the last kind at most. */
void wn_shots_look(wn_shots *s, const wn_image *im, const wn_reading *rd, long long now, FILE *log);
/* Keeps a picture of another display (the probe's: is the map to be found elsewhere?). */
void wn_shots_other(wn_shots *s, const wn_image *im, int display, FILE *log);
#endif
