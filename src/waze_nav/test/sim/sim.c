/*
 * sim - runs waze_nav's own main() on a recorded drive with a clock of its own: as fast as the computer can, or
 * (--real) in real time. A crash in the recording ends main() where it is; it starts again the way waze_nav.sh does.
 *   sim FOLDER WORK [--real] [--cost=MS] [--stuck=MS] [waze_nav's options]
 * --cost: what a look at the display takes; --stuck: from then on it fails until the display is opened anew.
 * Writes to stdout, times in ms:  @S the state file as the JAR finds it, @R a reading, @X a crash, @E the end.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#include "play.h"
#include "../../wn_source.h"
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

int wn_main(int argc, char **argv);
struct wn_source { wn_image im; char name[64]; uint8_t *greys; int looks; };
static struct wn_source g_src;
static jmp_buf g_crash;
static int g_real, g_over, g_cost, g_stuck;
static long long g_now, g_t0;

static long long clock_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
/* the program must not see a clock at 0: it takes differences only */
long long sim_now(void) { return 1000000 + (g_real ? clock_ms() - g_t0 : g_now); }
static void step(void) {
    int r = play_until(sim_now() - 1000000);
    if (r == 1) { printf("@X %lld\n", sim_now() - 1000000); longjmp(g_crash, 1); }
    if (r == 2) { g_over = 1; raise(SIGTERM); }
}
void sim_sleep(long us) {
    long long until = g_now + (us + 999) / 1000;
    if (g_real) { struct timespec t; t.tv_sec = us / 1000000; t.tv_nsec = us % 1000000 * 1000; nanosleep(&t, NULL); step(); return; }
    while (!g_over && play_next() <= until) { if (play_next() > g_now) g_now = play_next(); step(); }
    g_now = until;
}
int sim_wall(struct timeval *v) { long long n = sim_now() - 1000000; v->tv_sec = (time_t)(n / 1000); v->tv_usec = (int)(n % 1000 * 1000); return 0; }
time_t sim_time(time_t *t) { time_t v = (time_t)((sim_now() - 1000000) / 1000); if (t) *t = v; return v; }

int sim_read(wn_reader *r, const wn_image *im, wn_reading *o) {
    long long t = sim_now() - 1000000;
    int rc = wn_read(r, im, o);
    printf("@R %lld %s %s %s %d %ld %d,%d,%d,%d %s|%s\n", t, g_src.name, wn_status_name(o->status), o->turn ? wn_turn_name(o->turn) : "-",
           o->angle, o->meters, o->card.x, o->card.y, o->card.w, o->card.h, o->text, o->why);
    return rc;
}

wn_source *wn_source_open(const char *what, const wn_rect *area, FILE *log) { (void)what; (void)area; (void)log; if (g_stuck && sim_now() - 1000000 > g_stuck) g_stuck = 0; return &g_src; }
void wn_source_close(wn_source *s) { (void)s; }
/* As on the unit: a pixel is there only once it was asked for. Until then it is black, grey or white, in turn. */
void wn_source_fill(void *source, int x, int y, int w, int h, int step) {
    const wn_source *s = (const wn_source *)source;
    int i, k;
    for (i = y; i < y + h; i++)
        if (step == 1) memcpy(s->greys + (size_t)i * s->im.w + x, s->im.px + (size_t)i * s->im.stride + x, (size_t)w);
        else if (!(i & 1)) for (k = x + (x & 1); k < x + w; k += 2) s->greys[(size_t)i * s->im.w + k] = s->im.px[(size_t)i * s->im.stride + k];
}
long wn_source_grey_ms(const wn_source *s) { (void)s; return 0; }
void wn_source_report(wn_source *s, FILE *log) { (void)s; (void)log; }
int wn_source_other(wn_source *s, int i, wn_image *out, int *id, FILE *log) { (void)s; (void)i; (void)out; (void)id; (void)log; return -1; }
int wn_source_grab(wn_source *s, wn_image *out) {
    const char *n = play_frame_name();
    char path[400];
    if (g_cost) sim_sleep(g_cost * 1000L);
    if (g_stuck && sim_now() - 1000000 > g_stuck) return -1;
    if (!n[0] || !strcmp(n, "blind")) return -1;
    if (strcmp(n, s->name)) {
        free((void *)s->im.px); memset(&s->im, 0, sizeof(s->im)); s->name[0] = 0;
        snprintf(path, sizeof(path), "%s/%s", play_folder, n);
        if (play_picture(path, &s->im) != 0) { fprintf(stderr, "sim: %s is no picture\n", path); return -1; }
        snprintf(s->name, sizeof(s->name), "%s", n);
    }
    if (!(s->greys = (uint8_t *)realloc(s->greys, (size_t)s->im.w * s->im.h))) return -1;
    memset(s->greys, s->looks++ % 3 * 127, (size_t)s->im.w * s->im.h);
    *out = s->im;
    out->px = s->greys; out->stride = s->im.w;
    return 0;
}

int main(int argc, char **argv) {
    static char st[400], se[400], vi[400], ri[400];
    static char *av[32];
    char *clean[4];
    volatile int pause = 5;
    volatile long long up;
    int i, n = 0;
    if (argc < 3 || play_load(argv[1], argv[2]) != 0) { fprintf(stderr, "sim FOLDER WORK [--real] [--cost=MS] [--stuck=MS] [options]\n"); return 2; }
    snprintf(st, sizeof(st), "--state=%s/cluster_cp.state", argv[2]);
    snprintf(se, sizeof(se), "--session=%s/session", argv[2]);
    snprintf(vi, sizeof(vi), "--video=%s/video", argv[2]);
    snprintf(ri, sizeof(ri), "--ring=%s/ring", argv[2]);
    av[n++] = argv[0]; av[n++] = st; av[n++] = se; av[n++] = vi; av[n++] = ri;
    for (i = 3; i < argc && n < 30; i++)
        if (!strcmp(argv[i], "--real")) g_real = 1;
        else if (!strncmp(argv[i], "--cost=", 7)) g_cost = atoi(argv[i] + 7);
        else if (!strncmp(argv[i], "--stuck=", 8)) g_stuck = atoi(argv[i] + 8);
        else av[n++] = argv[i];
    clean[0] = argv[0]; clean[1] = "--cleanup"; clean[2] = st; clean[3] = NULL;
    g_t0 = clock_ms();
    step();
    if (setjmp(g_crash)) {              /* waze_nav.sh: take the turn back, wait, start anew */
        alarm(0);
        wn_main(3, clean);
        pause *= 2;
        for (up = sim_now() + pause * 1000; sim_now() < up;) sim_sleep(10000);
    }
    i = g_over ? 0 : wn_main(n, av);         /* the recording may end while the program waits to start again */
    play_until(play_next());
    printf("@E %lld\n", sim_now() - 1000000);
    return i;
}
