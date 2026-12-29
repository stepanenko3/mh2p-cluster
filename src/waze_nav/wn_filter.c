/* wn_filter - see wn_filter.h.
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "wn_filter.h"
#include <string.h>

void wn_filter_init(wn_filter *f, int first_id) {
    memset(f, 0, sizeof(*f));
    f->now.id = first_id;
}

void wn_filter_reset(wn_filter *f) {
    f->now.active = 0;
    f->cand.count = 0;
}

static int same_turn(wn_turn a, int aa, wn_turn b, int ba) {
    int d = aa - ba;
    if (a != b) return 0;
    if (a == WN_EXIT_NUMBER) return d == 0;
    if (a != WN_ROUNDABOUT) return 1;
    if (d < 0) d = -d;
    return d <= 25 || d >= 335;
}

/* May the distance have gone from a down to b in ms? 250 km/h, and the steps the numbers come in. */
static int drives(long a, long b, long long ms) {
    long step = a >= 10000 ? 1000 : a >= 1000 ? 200 : 60;
    if (ms > 60000) ms = 60000;
    return b <= a && a - b <= step + (long)(ms * 70 / 1000);
}

int wn_filter_push(wn_filter *f, const wn_reading *r, long long now) {
    int need = 2;
    if (r->status != WN_OK) {
        if (f->now.active && now - f->last_ms > WN_FILTER_HOLD_MS) { wn_filter_reset(f); return 1; }
        if (f->cand.count && now - f->cand.ms > WN_FILTER_HOLD_MS) f->cand.count = 0;
        return 0;
    }
    if (f->now.active && same_turn(f->now.turn, f->now.angle, r->turn, r->angle)
        && drives(f->now.meters, r->meters, now - f->last_ms)) {
        int changed = r->meters != f->now.meters;
        f->now.meters = r->meters;
        f->last_ms = now;
        f->cand.count = 0;
        return changed;
    }
    /* something else: another turn, a longer way, or too short a one */
    if (f->cand.count && now - f->cand.ms <= WN_FILTER_HOLD_MS && same_turn(f->cand.turn, f->cand.angle, r->turn, r->angle)
        && drives(f->cand.meters, r->meters, now - f->cand.ms))
        f->cand.count++;
    else
        f->cand.count = 1;
    f->cand.turn = r->turn; f->cand.angle = r->angle; f->cand.meters = r->meters; f->cand.ms = now;
    /* the same turn farther away before the old one was reached: a new route, or a number misread */
    if (f->now.active && same_turn(f->now.turn, f->now.angle, r->turn, r->angle) && r->meters > f->now.meters && f->now.meters > 150)
        need = 4;
    if (f->cand.count >= need) {
        int same = f->now.active && same_turn(f->now.turn, f->now.angle, r->turn, r->angle) && r->meters <= f->now.meters;
        if (!same) f->now.id++;
        f->now.active = 1;
        f->now.turn = r->turn; f->now.angle = r->angle; f->now.meters = r->meters;
        f->last_ms = now;
        f->cand.count = 0;
        return 1;
    }
    if (f->now.active && now - f->last_ms > WN_FILTER_HOLD_MS) {        /* the shown one was not seen again */
        f->now.active = 0;
        return 1;
    }
    return 0;
}
