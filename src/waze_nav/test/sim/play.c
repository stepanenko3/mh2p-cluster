/* play - see play.h. Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "play.h"
#include "../../wn_shot.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { long long t; char verb[8], arg[64]; } event;
char play_folder[256];
static char g_work[256], g_frame[64], g_last[8192];
static event *g_ev;
static int g_n, g_i, g_blind, g_fd = -1, g_last_n = -1, g_ring = -1, g_still;
static uint32_t g_total = 0xffff0000u;           /* wraps on the way, as it does in a car every 4 GB */
static long long g_look, g_config;

static const char *in_work(const char *n) { static char p[400]; snprintf(p, sizeof(p), "%s/%s", g_work, n); return p; }

/* Some more of the phone's video: magic, write_pos, total_bytes, flags. */
static void video(void) {
    uint32_t h[4] = { 0x48323634u, 0, 0, 1 };
    h[2] = g_total += 9000; h[1] = g_total % (2 * 1024 * 1024);
    if (pwrite(g_ring, h, sizeof(h), 0) != (ssize_t)sizeof(h)) perror("play: ring");
}

int play_load(const char *folder, const char *work) {
    char line[256], path[400];
    int cap = 0;
    FILE *f;
    snprintf(play_folder, sizeof(play_folder), "%s", folder);
    snprintf(g_work, sizeof(g_work), "%s", work);
    snprintf(path, sizeof(path), "%s/timeline.txt", folder);
    if (!(f = fopen(path, "r"))) { fprintf(stderr, "play: no %s\n", path); return -1; }
    while (fgets(line, sizeof(line), f)) {
        event e;
        memset(&e, 0, sizeof(e));
        if (sscanf(line, "%lld %7s %63s", &e.t, e.verb, e.arg) < 2) continue;
        if (g_n == cap && !(g_ev = (event *)realloc(g_ev, sizeof(*g_ev) * (size_t)(cap = cap * 2 + 64)))) return -1;
        g_ev[g_n++] = e;
    }
    fclose(f);
    unlink(in_work("session")); unlink(in_work("video"));
    g_fd = open(in_work("cluster_cp.state"), O_RDWR | O_CREAT | O_TRUNC, 0644);
    g_ring = open(in_work("ring"), O_RDWR | O_CREAT | O_TRUNC, 0644);
    video();
    return g_fd < 0 || g_ring < 0 || !g_n ? -1 : 0;
}

static void touch(const char *n, int on) {
    if (on) { int fd = open(in_work(n), O_WRONLY | O_CREAT, 0644); if (fd >= 0) close(fd); }
    else unlink(in_work(n));
}

static void phone_writes(const char *file) {
    char path[400], b[8192];
    size_t n;
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", play_folder, file);
    if (!(f = fopen(path, "rb"))) { fprintf(stderr, "play: no %s\n", path); return; }
    n = fread(b, 1, sizeof(b), f);
    fclose(f);
    if (g_fd < 0) {                             /* as pps_open() does, into a file waze_nav may have made */
        int fd = open(in_work("cluster_cp.state"), O_WRONLY | O_CREAT, 0644);
        if (fd < 0) perror("play: the phone cannot open the state file"); else close(fd);
        g_fd = open(in_work("cluster_cp.state"), O_RDWR);
    }
    if (ftruncate(g_fd, 0) != 0 || lseek(g_fd, 0, SEEK_SET) != 0 || write(g_fd, b, n) != (ssize_t)n) perror("play: state");
}

static void look(long long t) {
    char b[8192];
    int n, i;
    if (g_fd < 0) g_fd = open(in_work("cluster_cp.state"), O_RDWR);
    n = g_fd < 0 ? 0 : (int)pread(g_fd, b, sizeof(b), 0);
    if (n < 0 || (n == g_last_n && !memcmp(b, g_last, (size_t)n))) return;
    memcpy(g_last, b, (size_t)n); g_last_n = n;
    while (n > 0 && b[n - 1] == '\n') n--;      /* the empty lines behind a record say nothing to the JAR */
    printf("@S %lld ", t);
    for (i = 0; i < n; i++) if (b[i] == '\n') fputs("\\n", stdout); else putchar(b[i]);
    putchar('\n');
    fflush(stdout);
}

long long play_next(void) { return g_i < g_n && g_ev[g_i].t < g_look ? g_ev[g_i].t : g_look; }

int play_until(long long t) {
    while (play_next() <= t) {
        event *e;
        if (!(g_i < g_n && g_ev[g_i].t <= g_look)) { look(g_look); if (!g_still || (g_still == 2 && g_look >= g_config + 3000)) { video(); g_config = g_look; } g_look += 250; continue; }
        e = &g_ev[g_i++];
        if (!strcmp(e->verb, "frame")) snprintf(g_frame, sizeof(g_frame), "%s", e->arg);
        else if (!strcmp(e->verb, "blind")) g_blind = atoi(e->arg);
        else if (!strcmp(e->verb, "map")) { touch("session", atoi(e->arg)); touch("video", atoi(e->arg)); }
        else if (!strcmp(e->verb, "video")) g_still = atoi(e->arg) == 2 ? 2 : !atoi(e->arg);     /* 2: no pictures, but the stream's configuration every 3 s */
        else if (!strcmp(e->verb, "nofile")) { close(g_fd); g_fd = -1; unlink(in_work("cluster_cp.state")); }
        else if (!strcmp(e->verb, "state")) phone_writes(e->arg);
        else if (!strcmp(e->verb, "crash")) return 1;
        else if (!strcmp(e->verb, "end")) return 2;
        else fprintf(stderr, "play: unknown event %s\n", e->verb);
    }
    return 0;
}

const char *play_frame_name(void) { return g_blind ? "blind" : g_frame; }

int play_picture(const char *path, wn_image *im) {
    FILE *f = fopen(path, "rb");
    uint8_t *b = NULL;
    long n;
    int w, h, max, rc = -1;
    if (!f) return -1;
    if (fscanf(f, "P5 %d %d %d", &w, &h, &max) == 3 && fgetc(f) != EOF && w > 0 && h > 0 && w <= 4096 && h <= 4096) {
        if ((b = (uint8_t *)malloc((size_t)w * h)) && fread(b, 1, (size_t)w * h, f) == (size_t)w * h) {
            im->px = b; im->w = im->stride = w; im->h = h; b = NULL; rc = 0;
        }
    } else if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0
               && (b = (uint8_t *)malloc((size_t)n)) && fread(b, 1, (size_t)n, f) == (size_t)n) rc = wn_shot_unpack(b, n, im);
    free(b);
    fclose(f);
    return rc;
}
