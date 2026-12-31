/*
 * wn_filter - turns single readings into what may be shown: a turn counts once
 * two readings of different pictures agree, the distance only goes down. All is gone when three looks
 * in a row find nothing where the card was, or an unknown turn farther away, 1.5 s after
 * the last reading when the turn on the card stays unknown, and within 3 s when nothing can be read. No clock and no I/O of its own.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#ifndef WN_FILTER_H
#define WN_FILTER_H
#include "wn_reader.h"

typedef struct {
    int active;
    wn_turn turn;
    int angle;                  /* roundabouts: 0 straight on, 90 right, -90 left; WN_EXIT_NUMBER: the number */
    long meters;
    int id;                     /* one more with every new manoeuvre */
} wn_shown;

typedef struct {
    wn_shown now;
    long long last_ms;          /* the last reading that fitted */
    long long first_ms;         /* the first reading of the turn shown; for the log */
    wn_rect place;              /* its card */
    int gone;                   /* looks since then that found no card there */
    int odd;                    /* looks since then that found an unknown turn there */
    struct { wn_turn turn; int angle; long meters; int count; long long ms; uint32_t print; long long since, first; } cand;   /* since: that picture */
} wn_filter;

#define WN_FILTER_HOLD_MS 2600      /* and the look that finds it over: 3 s */
#define WN_FILTER_SAME_MS 500   /* the very same picture is no second reading: a video that stands still may stand on one
                                 * caught half way from one turn to the next. It counts once it has stood this long */
#define WN_FILTER_ODD 3
#define WN_FILTER_ODD_MS 1500
#define WN_FILTER_GONE 3
#define WN_FILTER_GONE_MS 500   /* a card that changes is away for less; how long with Waze is to be seen in a car */

void wn_filter_init(wn_filter *f, int first_id);
/* Forgets the turn (another app guides, the session ended); ids go on. */
void wn_filter_reset(wn_filter *f);
/* One look at the picture, r NULL when there was none to look at; returns 1 when f->now changed. */
int wn_filter_push(wn_filter *f, const wn_reading *r, long long now_ms);
#endif
