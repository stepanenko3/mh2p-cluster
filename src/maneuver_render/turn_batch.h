/*
 * turn_batch.h - one turn after the other, in one picture (mh2p-cluster,
 * turn_gap=0 in settings.txt; the installer then puts in TURN_NOGAP_FILE, for
 * which the JAR's nav/TurnAnimation looks as well).
 *
 * The JAR sends a new turn as packets of their own: the manoeuvre with the
 * bar, the text with the distance, the lanes. Between the first two it writes
 * a line to a log on the unit's flash. Taken as they come, the new turn stands
 * in a picture with the old distance, and luka-dev's push shows the old arrow
 * for another 0.7 s. With the file a new turn's packets are kept until its
 * text is there and a round of the main loop has brought nothing more. Until
 * then the old turn stays with its own distance; then main.c puts the new one
 * in its place at once.
 *
 * Without the file, and while no turn is shown, every packet is handed on as
 * it comes, as before.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#ifndef CR_TURN_BATCH_H
#define CR_TURN_BATCH_H

#include <stdlib.h>
#include <unistd.h>
#include "server.h"
#include "text.h"

#define TURN_NOGAP_FILE  "/mnt/app/eso/bin/apps/cluster/turn_anim_nogap"
#define TURN_BATCH_WAIT  0.5    /* s: a text that is the same as before is not sent again */
#define TURN_BATCH_SIZE  32     /* a turn with the most lanes takes 12 */

typedef struct {
    cr_cmd_t q[TURN_BATCH_SIZE];
    int n, out;                 /* kept, handed on of them */
    int text;                   /* the last kept turn's text is there */
    int release;
    double since;
    /* this round of the main loop */
    int shown, news, replaces;
} turn_batch_t;

static inline int turn_batch_waiting(const turn_batch_t *b) { return b->n > 0; }
static inline void turn_batch_drop(turn_batch_t *b) { b->n = b->out = b->text = b->release = 0; }

/* Once a round, before the first turn_batch_read(). shown: a turn is on the display. */
static inline void turn_batch_begin(turn_batch_t *b, int shown) {
    b->shown = shown;
    b->news = b->replaces = 0;
}

static inline int turn_batch_is_turn(const cr_cmd_t *c) {
    return c->cmd == CMD_MANEUVER || c->cmd == CMD_TEXT || c->cmd == CMD_PROGRESS
        || c->cmd == CMD_LANES_BEGIN || c->cmd == CMD_LANES_LANE || c->cmd == CMD_LANES_COMMIT;
}

static inline int turn_batch_at_once(void) {
    const char *f = getenv("CR_TURN_NOGAP");        /* for the test */
    return access(f ? f : TURN_NOGAP_FILE, F_OK) == 0;
}

/* In place of cr_server_read_cmd(). After it has said 0, b->replaces = 1 means: the
 * turn it has handed on takes the place of the one that is shown. */
static inline int turn_batch_read(turn_batch_t *b, cr_cmd_t *cmd, double now) {
    for (;;) {
        if (b->release) {
            if (b->out < b->n) { *cmd = b->q[b->out++]; return 1; }
            turn_batch_drop(b);
        }
        if (!cr_server_read_cmd(cmd)) {
            if (!b->n || !((b->text && !b->news) || now - b->since >= TURN_BATCH_WAIT)) return 0;
            b->release = b->replaces = 1;
            continue;
        }
        if (cmd->cmd == CMD_CLEAR || cmd->cmd == CMD_SHUTDOWN) {
            turn_batch_drop(b);
            b->shown = 0;
            return 1;
        }
        if (!turn_batch_is_turn(cmd)) return 1;
        if (!b->n) {
            if (cmd->cmd != CMD_MANEUVER || !b->shown || !turn_batch_at_once()) return 1;
            b->since = now;
        }
        if (cmd->cmd == CMD_MANEUVER) b->text = 0;
        if (cmd->cmd == CMD_TEXT) b->text = 1;
        b->news = 1;
        b->q[b->n++] = *cmd;
        if (b->n == TURN_BATCH_SIZE) b->release = b->replaces = 1;
    }
}

#endif
