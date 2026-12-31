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
    f->gone = f->odd = 0;
}

/* Waze draws "keep right" and a slight right as the same slanted arrow: read as one, then as the other, it stays one. */
static wn_turn kind(wn_turn t) { return t == WN_KEEP_LEFT ? WN_SLIGHT_LEFT : t == WN_KEEP_RIGHT ? WN_SLIGHT_RIGHT : t; }

static int same_turn(wn_turn a, int aa, wn_turn b, int ba) {
    int d = aa - ba;
    a = kind(a); b = kind(b);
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

/* No card where the last one was: Waze took it away. A card that cannot be read is still there. */
static int no_card(const wn_rect *was, const wn_reading *r) {
    const wn_rect *c = &r->card;
    if (!c->w) return r->status != WN_ODD_ICON;         /* two cards with a turn: there is one */
    return c->x >= was->x + was->w || was->x >= c->x + c->w || c->y >= was->y + was->h || was->y >= c->y + c->h;
}

int wn_filter_push(wn_filter *f, const wn_reading *r, long long now) {
    int need = 2;
    if (!r || r->status != WN_OK) {
        /* an unknown turn in more metres than were left: the one shown is behind us, whatever comes next */
        if (r && f->now.active) f->gone = no_card(&f->place, r) || (r->status == WN_ODD_ICON && r->meters > 0
            && r->meters > f->now.meters && !drives(f->now.meters, r->meters, 0)) ? f->gone + 1 : 0;
        f->odd = !r ? f->odd : r->status == WN_ODD_ICON && r->meters > 0 ? f->odd + 1 : 0;
        if (f->now.active && f->odd >= WN_FILTER_ODD && now - f->last_ms >= WN_FILTER_ODD_MS) { wn_filter_reset(f); return 1; }
        if (f->now.active && f->gone >= WN_FILTER_GONE && now - f->last_ms >= WN_FILTER_GONE_MS) { wn_filter_reset(f); return 1; }
        if (f->now.active && now - f->last_ms > WN_FILTER_HOLD_MS) { wn_filter_reset(f); return 1; }
        if (f->cand.count && now - f->cand.ms > WN_FILTER_HOLD_MS) f->cand.count = 0;
        return 0;
    }
    f->gone = f->odd = 0;
    if (f->now.active && same_turn(f->now.turn, f->now.angle, r->turn, r->angle)
        && drives(f->now.meters, r->meters, now - f->last_ms)) {
        int changed = r->meters != f->now.meters;
        f->now.meters = r->meters;
        f->last_ms = now; f->place = r->card;
        f->cand.count = 0;
        return changed;
    }
    /* something else: another turn, a longer way, or too short a one */
    if (f->cand.count && now - f->cand.ms <= WN_FILTER_HOLD_MS && same_turn(f->cand.turn, f->cand.angle, r->turn, r->angle)
        && drives(f->cand.meters, r->meters, now - f->cand.ms))
        f->cand.count += !r->print || r->print != f->cand.print || now - f->cand.since >= WN_FILTER_SAME_MS;
    else {
        f->cand.count = 1;
        f->cand.print = 0;
        f->cand.first = now;
    }
    if (!f->cand.print || r->print != f->cand.print) f->cand.since = now;
    f->cand.print = r->print;
    f->cand.turn = r->turn; f->cand.angle = r->angle; f->cand.meters = r->meters; f->cand.ms = now;
    /* the same turn farther away before the old one was reached: a new route, or a number misread */
    if (f->now.active && same_turn(f->now.turn, f->now.angle, r->turn, r->angle) && r->meters > f->now.meters && f->now.meters > 150)
        need = 4;
    if (f->cand.count >= need) {
        int same = f->now.active && same_turn(f->now.turn, f->now.angle, r->turn, r->angle) && r->meters <= f->now.meters;
        if (!same) f->now.id++;
        f->now.active = 1;
        f->now.turn = r->turn; f->now.angle = r->angle; f->now.meters = r->meters;
        f->last_ms = now; f->first_ms = f->cand.first; f->place = r->card;
        f->cand.count = 0;
        return 1;
    }
    if (f->now.active && now - f->last_ms > WN_FILTER_HOLD_MS) {        /* the shown one was not seen again */
        f->now.active = 0;
        return 1;
    }
    return 0;
}
