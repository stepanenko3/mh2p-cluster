/* player - plays a recorded drive in real time beside the real waze_nav: the marker files, the phone's records, and
 * for fake_screen.c the name of the picture on the display in WORK/play_frame. Writes @S and @E as sim.c does.
 *   player FOLDER WORK
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "play.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static long long clock_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
int main(int argc, char **argv) {
    char path[400], last[64] = "-";
    long long t0;
    if (argc < 3 || play_load(argv[1], argv[2]) != 0) return 2;
    snprintf(path, sizeof(path), "%s/play_frame", argv[2]);
    t0 = clock_ms();
    for (;;) {
        int r = play_until(clock_ms() - t0);
        if (strcmp(last, play_frame_name())) {
            FILE *f = fopen(path, "r+b");
            if (!f) f = fopen(path, "wb");
            snprintf(last, sizeof(last), "%s", play_frame_name());
            if (f) { fprintf(f, "%-63s\n", last); fclose(f); }     /* one short write of a fixed length: never half a name */
        }
        if (r == 2) break;
        usleep(5000);
    }
    printf("@E %lld\n", clock_ms() - t0);
    return 0;
}
