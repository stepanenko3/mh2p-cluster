/*
 * wn_filter - turns single readings into what may be shown: a turn counts once
 * two readings agree, the distance only goes down, and all is gone 3 s after
 * the last reading. No clock and no I/O of its own.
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
    struct { wn_turn turn; int angle; long meters; int count; long long ms; } cand;
} wn_filter;

#define WN_FILTER_HOLD_MS 3000

void wn_filter_init(wn_filter *f, int first_id);
/* Forgets the turn (another app guides, the session ended); ids go on. */
void wn_filter_reset(wn_filter *f);
/* One look at the picture; returns 1 when f->now changed. */
int wn_filter_push(wn_filter *f, const wn_reading *r, long long now_ms);
#endif
