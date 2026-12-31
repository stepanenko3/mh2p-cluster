/*
 * guide_end.h - the phone has stopped guiding: what Audi's head-up display
 * window still shows then is not to be copied into ours.
 *
 * While the phone guides, the JAR (HudTurnFeed) keeps /tmp/komo_follow for the
 * navigation hook: '1' or '5' in it, the phone guides; '0', Audi's navigation
 * does or the display is not asked for; a second byte is the display's own. No
 * file: nobody. At the phone's end the JAR takes the file away, hands the
 * navigation's last pair back (off the road: "follow the street", a straight
 * arrow) and clears our turn; only then the hook goes to the empty scene. On a
 * Q8 (P2873, 2026-12-31) Audi went on drawing for 0.7 to 1.4 s, and the driver
 * saw its arrow there, straight on or the turn before, where our turn had been.
 *
 * So from that moment the display stays black until Audi's window has been
 * empty for GUIDE_END_CLEAR_S, for GUIDE_END_MAX_S at most. The file back with
 * anything in it ends that at once: the phone guides again, or Audi does.
 * Without the file ever there (no hook), nothing is held.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#ifndef GUIDE_END_H
#define GUIDE_END_H

#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

#define GUIDE_FILE        "/tmp/komo_follow"
#define GUIDE_END_MAX_S   3.0
#define GUIDE_END_CLEAR_S 0.3   /* the pair handed back and the empty scene come one after the other */

typedef struct { int phone, holding; double since, empty_since; } guide_end_t;

/* 1: the phone guides and the display shows it; 0: not so, but the file is there; -1: no file. */
static inline int guide_state(void) {
    const char *path = getenv("CR_GUIDE_FILE");     /* for the test */
    char c[2] = { 0, 0 };
    int n, fd = open(path ? path : GUIDE_FILE, O_RDONLY);
    if (fd < 0) return -1;
    n = (int)read(fd, c, 2);
    close(fd);
    if (n == 2 && (c[1] == '0' || c[1] == '1' || c[1] == '5')) c[0] = c[1];
    return n >= 1 && (c[0] == '1' || c[0] == '5');
}

/* Look at the file; 1 while Audi's picture is to be kept off the display. */
static inline int guide_end_look(guide_end_t *g, double now) {
    int s = guide_state();
    if (s >= 0) { g->phone = s; g->holding = 0; return 0; }
    if (g->phone) { g->phone = 0; g->holding = 1; g->since = now; g->empty_since = -1; }
    if (g->holding && now - g->since >= GUIDE_END_MAX_S) g->holding = 0;
    return g->holding;
}

/* While holding: Audi's window as just read is empty, or not. */
static inline void guide_end_saw(guide_end_t *g, int empty, double now) {
    if (!empty) g->empty_since = -1;
    else if (g->empty_since < 0) g->empty_since = now;
    else if (now - g->empty_since >= GUIDE_END_CLEAR_S) g->holding = 0;
}

/* No colour in any of the rows y0, y0 + step ... (the fourth byte is not a colour). */
static inline int guide_window_empty(const unsigned char *buf, int stride, int px, int rows, int step) {
    int x, y;
    for (y = 0; y < rows; y += step) {
        const unsigned char *p = buf + (size_t)y * (size_t)stride;
        for (x = 0; x < px; x++) if (p[x * 4] | p[x * 4 + 1] | p[x * 4 + 2]) return 0;
    }
    return 1;
}

#endif
