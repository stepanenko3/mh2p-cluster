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
    WN_ST_BUSY,         /* the phone guides by itself, or no session: keep out */
    WN_ST_FREE,         /* an app that sends no turns (Waze) */
    WN_ST_OURS,         /* our record */
    WN_ST_MIXED         /* ours over a longer record of the phone's: clear it */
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
    int free_seen, shown, nudge;               /* see wn_state_show() */
    int our_len;                        /* the length our last record was filled up to */
    char app[64];                       /* source_name of the last record */
    int route_state, supports_rg, session;
    long changes;                       /* records of the phone's seen */
    unsigned sum;
} wn_state;

void wn_state_init(wn_state *s, const char *path);
wn_st wn_state_poll(wn_state *s);
/* Writes the turn; 0 when done. Only after a poll said FREE or OURS.
 * The JAR may have seen the phone's record in between: then it cleared the box, but still takes a distance it was
 * given before as sent, and the box would stay without one until the next step. So a turn put back over the phone's
 * record says one metre more every other time; the JAR shows full tens (hundreds from a kilometre on). */
int wn_state_show(wn_state *s, const wn_shown *t);
/* Takes our record back: the phone's last one, or one without a turn. */
int wn_state_clear(wn_state *s);
void wn_state_close(wn_state *s);
/* The record's text (tests). */
int wn_state_record(const wn_state *s, const wn_shown *t, char *buf, int n);
#endif
