/* wn_state - see wn_state.h.
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "wn_state.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MARK "@waze_nav\nwaze_nav:n:1\n"
#define OFF  "@waze_nav\nsession_active:b:true\nroute_state:n:0\nsource_supports_rg:n:0\nslot_count:n:0\ncurrent_slot:n:-1\n"

void wn_state_init(wn_state *s, const char *path) {
    memset(s, 0, sizeof(*s));
    s->path = path;
    s->fd = -1;
}

void wn_state_close(wn_state *s) {
    if (s->fd >= 0) close(s->fd);
    s->fd = -1;
}

/* The value of key (its last line, as the JAR takes it), or NULL. */
static const char *value(const char *text, const char *key, char *out, int n) {
    size_t k = strlen(key);
    const char *p = text, *found = NULL;
    while (p && *p) {
        if (!strncmp(p, key, k) && p[k] == ':') { const char *v = strchr(p + k + 1, ':'), *e = strchr(p, '\n'); if (v && (!e || v < e)) found = v + 1; }
        p = strchr(p, '\n');
        if (p) p++;
    }
    if (!found) return NULL;
    while (n > 1 && *found && *found != '\n' && *found != '\r') { *out++ = *found++; n--; }
    *out = 0;
    return out;
}

static int number(const char *text, const char *key, int none) {
    char v[24];
    return value(text, key, v, sizeof(v)) && (isdigit((unsigned char)v[0]) || v[0] == '-') ? atoi(v) : none;
}

static int has_word(const char *s, const char *w) {
    size_t n = strlen(w);
    for (; *s; s++) {
        size_t i;
        for (i = 0; i < n && tolower((unsigned char)s[i]) == w[i]; i++) ;
        if (i == n) return 1;
    }
    return 0;
}

wn_st wn_state_poll(wn_state *s) {
    char buf[WN_ST_MAX + 1], v[24];
    struct stat st;
    int n, i;
    unsigned sum = 5381;

    if (s->fd < 0 || --s->look <= 0) {
        s->look = 100;
        if (stat(s->path, &st) != 0) {
            i = errno;
            wn_state_close(s);
            if (i != ENOENT) return WN_ST_NONE;
            s->size = s->last_len = 0; s->free_seen = 1;
            return WN_ST_EMPTY;
        }
        if (s->fd < 0 || (long)st.st_ino != s->ino) {
            wn_state_close(s);
            s->fd = open(s->path, O_RDWR);
            if (s->fd < 0) return WN_ST_NONE;
            s->ino = (long)st.st_ino;
        }
    }
    n = (int)pread(s->fd, buf, WN_ST_MAX, 0);
    if (n < 0 || fstat(s->fd, &st) != 0) return WN_ST_NONE;
    if (!n) { s->size = 0; s->free_seen = 1; return WN_ST_EMPTY; }
    buf[n] = 0;
    s->size = (int)st.st_size;
    if (!strncmp(buf, MARK, sizeof(MARK) - 1)) return s->our_len && s->size > s->our_len ? WN_ST_MIXED : WN_ST_OURS;
    for (i = 0; i < n; i++) sum = sum * 33 + (unsigned char)buf[i];
    if (sum != s->sum) { s->changes++; s->sum = sum; }
    if (buf[n - 1] != '\n') return WN_ST_NONE;          /* half a record */
    s->session = value(buf, "session_active", v, sizeof(v)) && !strcmp(v, "true");
    s->supports_rg = number(buf, "source_supports_rg", -1);
    s->route_state = number(buf, "route_state", -1);
    if (!value(buf, "source_name", s->app, sizeof(s->app))) s->app[0] = 0;
    if (!s->session && value(buf, "session_active", v, sizeof(v)) && s->size <= WN_ST_MAX) {
        s->last_len = 0;                /* not to be put back: every turn would have to wait again (main.c) */
        s->free_seen = 1;
        return WN_ST_QUIET;
    }
    if (!s->session || s->supports_rg != 0 || s->size > WN_ST_MAX
        || has_word(s->app, "google") || has_word(s->app, "apple") || (has_word(s->app, "maps") && !has_word(s->app, "waze")))
        return WN_ST_BUSY;
    memcpy(s->last, buf, (size_t)n + 1);
    s->last_len = n;
    s->free_seen = 1;
    return WN_ST_FREE;
}

/* The number the JAR makes of a distance: full tens, from a kilometre on hundreds, from 20 km on kilometres. */
static long reads(long m) {
    return m < 1 ? 0 : m < 995 ? (m + 5) / 10 * 10 : m < 20000 ? (m + 50) / 100 * 100 : (m + 500) / 1000 * 1000;
}

int wn_state_record(const wn_state *s, const wn_shown *t, char *buf, int n) {
    char road[24] = "", dist[64];
    long m = t->meters + s->nudge;
    int type = 3, side = 0, jt = 0, a = 0, k;
    switch (t->turn) {          /* CarPlayManeuverMapper's MT_ numbers */
    case WN_KEEP_LEFT:    type = 13; a = -45; break;
    case WN_KEEP_RIGHT:   type = 14; a = 45; break;
    case WN_SLIGHT_LEFT:  type = 49; a = -45; break;
    case WN_LEFT:         type = 1;  a = -90; break;
    case WN_SHARP_LEFT:   type = 47; a = -135; break;
    case WN_SLIGHT_RIGHT: type = 50; a = 45; break;
    case WN_RIGHT:        type = 2;  a = 90; break;
    case WN_SHARP_RIGHT:  type = 48; a = 135; break;
    case WN_UTURN_LEFT:   type = 4;  a = -180; break;
    case WN_UTURN_RIGHT:  type = 4;  a = 180; side = 1; break;
    case WN_ROUNDABOUT:   type = 28; a = t->angle; jt = 1; break;
    case WN_ARRIVE:       type = 12; break;
    /* no direction known: the JAR draws no arrow for any other type at a roundabout, the street's line says the exit */
    case WN_EXIT_NUMBER:  jt = 1; snprintf(road, sizeof(road), "slot_0_road:s:Exit %d\n", t->angle); break;
    default: break;
    }
    /* The JAR drops a distance of 0 and keeps the last one. One below 0 it takes from the slot only; its division by ten
     * makes a 0 of -2 to -5 (-1 is what it begins with, and would not be news to it). */
    /* the flag stays up to 70 m only */
    if (reads(m) != reads(t->meters) || (t->turn == WN_ARRIVE && t->meters == 70)) m = t->meters - s->nudge;
    if (t->meters < 1) snprintf(dist, sizeof(dist), "dist_to_maneuver:n:-1\nslot_0_distance:n:%d\n", -2 - s->nudge);
    else snprintf(dist, sizeof(dist), "dist_to_maneuver:n:%ld\n", m);
    k = snprintf(buf, (size_t)n, MARK "session_active:b:true\nsource_supports_rg:n:1\nroute_state:n:1\n"
                 "%sslot_count:n:1\ncurrent_slot:n:0\nslot_0_type:n:%d\nslot_0_iap_idx:n:%d\n"
                 "slot_0_driving_side:n:%d\nslot_0_junction_type:n:%d\nslot_0_exit_angle:n:%d\n%s"
                 /* no arrival: Waze never renews the phone's, and after another app's route it is that one's. Left out, the
                  * JAR would go on repeating the last it had; at nothing it stops. */
                 "lane_active:b:false\ndistance_remaining:n:0\ntime_remaining:n:0\n",
                 dist, type, t->id, side, jt, a, road);
    return k > 0 && k < n ? k : -1;
}

static int put(wn_state *s, char *buf, int n) {
    int total = s->size > n ? s->size : n;
    if (s->fd < 0 || n < 0 || total > WN_ST_MAX) return -1;
    memset(buf + n, '\n', (size_t)(total - n));
    if (pwrite(s->fd, buf, (size_t)total, 0) != total) return -1;
    s->size = total;
    return total;
}

long wn_state_say(wn_state *s, const wn_shown *now, long long now_ms) {
    long m = now->meters;
    if (now->id != s->say_id) {
        int other = now->turn != s->say_turn || now->angle != s->say_angle;
        s->step = -1;
        if (s->say_id && other && reads(m) == reads(s->said)) {
            s->step = m < 1 ? 10 : m < 990 ? m + 10 : m < 1000 ? 1000 : m < 20000 ? m + 100 : m + 1000;
            if (m >= 19900 && m < 20000) s->step = m - 100;             /* 20 km go another way in the JAR */
            if (now->turn == WN_ARRIVE && m > 60 && m <= 70) s->step = m - 10;      /* the flag stays, see wn_state_record() */
            s->step_from = now_ms;
        }
        s->say_id = now->id; s->say_turn = now->turn; s->say_angle = now->angle; s->said = m;
    }
    if (s->step >= 0 && (now_ms - s->step_from >= WN_STATE_STEP_MS || reads(m) != reads(s->said))) s->step = -1;
    s->said = m;
    return s->step >= 0 ? s->step : m;
}

int wn_state_show(wn_state *s, const wn_shown *t) {
    char buf[WN_ST_MAX + 1];
    struct stat st;
    int r;
    if (s->fd < 0) {                    /* never over a file somebody else has just made */
        s->fd = open(s->path, O_RDWR | O_CREAT | O_EXCL, 0666);
        if (s->fd < 0) return -1;
        (void)!fchmod(s->fd, 0666);     /* whatever the umask */
        if (fstat(s->fd, &st) == 0) s->ino = (long)st.st_ino;
        s->look = 100; s->size = 0;
    }
    if (s->free_seen) { s->free_seen = 0; s->nudge = s->shown ? (s->nudge + 1) % 3 : s->first; s->shown = 1; }
    r = put(s, buf, wn_state_record(s, t, buf, sizeof(buf)));
    if (r < 0) return -1;
    s->our_len = r;
    return 0;
}

int wn_state_clear(wn_state *s) {
    char buf[WN_ST_MAX + 1];
    int n = s->last_len;
    if (n > 0) memcpy(buf, s->last, (size_t)n);
    else { n = sizeof(OFF) - 1; memcpy(buf, OFF, (size_t)n); }
    s->our_len = 0;
    return put(s, buf, n) < 0 ? -1 : 0;
}
