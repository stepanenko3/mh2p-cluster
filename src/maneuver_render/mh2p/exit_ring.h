/*
 * exit_ring.h - a roundabout whose exit is known by its number only.
 *
 * Waze's card shows a ring with the exit's number and no way out. waze_nav
 * (src/waze_nav) hands it on as a roundabout without a type the JAR would draw
 * an arrow for, "Exit 2" as its street; the navigation then shows the distance
 * alone. This reads the number from waze_nav's own record, and only from that,
 * for the ring hud_compose_ring() draws beside the distance.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#ifndef EXIT_RING_H
#define EXIT_RING_H

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define EXIT_RING_FILE "/tmp/cluster_cp.state"
#define EXIT_RING_MARK "@waze_nav\nwaze_nav:n:1\n"
#define EXIT_RING_MAX  19

/* The exit's number, 1 to EXIT_RING_MAX; 0: another manoeuvre, another writer, half a record, nothing. */
static inline int exit_ring_parse(const char *s) {
    const char *p;
    int n;
    if (strncmp(s, EXIT_RING_MARK, sizeof(EXIT_RING_MARK) - 1) != 0) return 0;
    if (!strstr(s, "\nsource_supports_rg:n:1\n") || !strstr(s, "\nslot_0_type:n:3\n")
        || !strstr(s, "\nslot_0_junction_type:n:1\n")) return 0;
    p = strstr(s, "\nslot_0_road:s:Exit ");
    if (!p) return 0;
    p += 20;
    for (n = 0; *p >= '0' && *p <= '9' && n < 100; p++) n = n * 10 + (*p - '0');
    if (*p != '\n' || !strstr(p, "\ntime_remaining:n:0\n")) return 0;
    return n >= 1 && n <= EXIT_RING_MAX ? n : 0;
}

static inline int exit_ring_read(void) {
    const char *path = getenv("CR_STATE_FILE");     /* for the test */
    char b[2048];
    int n, fd = open(path ? path : EXIT_RING_FILE, O_RDONLY);
    if (fd < 0) return 0;
    n = (int)read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0) return 0;
    b[n] = '\0';
    return exit_ring_parse(b);
}

#endif
