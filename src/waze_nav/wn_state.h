/*
 * wn_state - the state file of the phone's route guidance (/tmp/cluster_cp.state),
 * shared with dio_cluster.so, which writes it, and the JAR, which reads it four
 * times a second.
 *
 * dio_cluster.so keeps the file open and writes it anew in place (truncate, then
 * one write), so the file is never replaced or cut here: a record of ours is one
 * pwrite() at 0, filled up with empty lines to the old length. What makes the JAR
 * show something stands at the record's front and is shorter than any record of
 * a guiding phone, so if both write at once, no more than empty lines or plain
 * numbers of ours stay behind the phone's record.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#ifndef WN_STATE_H
#define WN_STATE_H
#include "wn_filter.h"

typedef enum {
    WN_ST_NONE = 0,     /* no file, or just being written: look again */
    WN_ST_BUSY,         /* the phone guides by itself: keep out */
    WN_ST_FREE,         /* an app that sends no turns (Waze) */
    WN_ST_OURS,         /* our record */
    WN_ST_MIXED,        /* ours over a longer record of the phone's: clear it */
    WN_ST_EMPTY,        /* no file, or nothing in it: the phone is writing, or (when it stays so) has said nothing yet */
    WN_ST_QUIET         /* "no session": what dio_manager starts a connection with, until the phone says something */
} wn_st;

#define WN_ST_MAX 4096

typedef struct {
    const char *path;
    int fd;
    long ino;
    int look;                           /* polls until the path is looked at again */
    char last[WN_ST_MAX + 1];           /* the phone's last record with no turns */
    int last_len;
    int size;                           /* the file's, at the last poll */
    int free_seen, shown, nudge, first; /* see wn_state_show() */
    int say_id, say_angle;              /* see wn_state_say(): the manoeuvre, */
    wn_turn say_turn;
    long said, step;                    /* its last distance; the one said before it, -1 none */
    long long step_from;
    int our_len;                        /* the length our last record was filled up to */
    char app[64];                       /* source_name of the last record */
    int route_state, supports_rg, session;
    long changes;                       /* records of the phone's seen */
    unsigned sum;
} wn_state;

void wn_state_init(wn_state *s, const char *path);
wn_st wn_state_poll(wn_state *s);
/* The metres to write for the turn now. The JAR hands on a distance only when it is another than the last one, and its
 * HudTurnFeed takes a new manoeuvre's distance that reads like the last of the one before for a repeat of that: 10 m,
 * then 10 m to the next turn, left the arrow without a number until it changed. So such a manoeuvre begins with the
 * next step up (20 m) for WN_STATE_STEP_MS, long enough for two looks of the JAR. */
#define WN_STATE_STEP_MS 600
long wn_state_say(wn_state *s, const wn_shown *now, long long now_ms);
/* Writes the turn; 0 when done. Only after a poll said FREE or OURS, or EMPTY or QUIET for a while: a file that is not
 * there is made then, for everyone to write, as dio_cluster.so may run as another user.
 * The JAR may have seen the phone's record in between: then it cleared the box, but still takes a distance it was
 * given before as sent, and the box would stay without one until the next step. So a turn put back over the phone's
 * record says none, one or two metres more in turn; the JAR shows full tens (hundreds from a kilometre on). Three
 * values, as the JAR, which looks every 250 ms, may have missed the last one. first: the metres more of the first
 * record. After a crash the JAR still has a distance of the program before, so main.c says 3. */
int wn_state_show(wn_state *s, const wn_shown *t);
/* Takes our record back: the phone's last one, or one without a turn. */
int wn_state_clear(wn_state *s);
void wn_state_close(wn_state *s);
/* The record's text (tests). */
int wn_state_record(const wn_state *s, const wn_shown *t, char *buf, int n);
#endif
