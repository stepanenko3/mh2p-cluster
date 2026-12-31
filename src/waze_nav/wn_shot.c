/* wn_shot - see wn_shot.h. Prediction from the neighbours, runs in flat areas, Golomb-Rice codes for the rest: the
 * idea of LOCO-I, in a format of its own.
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "wn_shot.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define HEAD 8
#define LONG_CODE 20                            /* so many ones: the value follows in 16 bits */

typedef struct { uint8_t *b; const uint8_t *r; long n, cap; uint32_t acc; int bits, bad; } bitio;

static void put(bitio *o, uint32_t v, int n) {
    while (n > 0) {
        int k = n > 8 ? 8 : n;
        n -= k;
        o->acc = (o->acc << k) | ((v >> n) & ((1u << k) - 1));
        o->bits += k;
        if (o->bits >= 8) {
            o->bits -= 8;
            if (o->n == o->cap) { o->bad = 1; return; }
            o->b[o->n++] = (uint8_t)(o->acc >> o->bits);
        }
    }
}

static uint32_t get(bitio *o, int n) {
    uint32_t v = 0;
    while (n-- > 0) {
        if (!o->bits) {
            if (o->n == o->cap) { o->bad = 1; return 0; }
            o->acc = o->r[o->n++]; o->bits = 8;
        }
        v = (v << 1) | ((o->acc >> --o->bits) & 1);
    }
    return v;
}

static void put_rice(bitio *o, uint32_t v, int k) {
    uint32_t q = v >> k;
    if (q >= LONG_CODE) { put(o, 0xFFFFF, LONG_CODE); put(o, v, 16); return; }
    put(o, (1u << (q + 1)) - 2, (int)q + 1);
    put(o, v, k);
}

static uint32_t get_rice(bitio *o, int k) {
    uint32_t q = 0;
    while (q < LONG_CODE && get(o, 1)) q++;
    if (q == LONG_CODE) return get(o, 16);
    return (q << k) | get(o, k);
}

typedef struct { uint32_t sum, n; } mean;       /* what the last values were like: picks k */
static int k_of(const mean *m) { int k = 0; while (k < 12 && (m->n << k) < m->sum) k++; return k; }
static void learn(mean *m, uint32_t v) { m->sum += v; if (++m->n == 64) { m->n >>= 1; m->sum >>= 1; } }

/* Both ways in one: out != NULL packs, else px is filled. */
static void code(bitio *io, uint8_t *px, const uint8_t *src, int w, int h, int stride) {
    mean m[6], run;
    int x, y, i, packs = src != NULL;
    const uint8_t *p = packs ? src : px;
    for (i = 0; i < 6; i++) { m[i].sum = 4; m[i].n = 1; }
    run.sum = 16; run.n = 1;
    for (y = 0; y < h && !io->bad; y++)
        for (x = 0; x < w && !io->bad; x++) {
            long at = (long)y * stride + x;
            int a = x ? p[at - 1] : y ? p[at - stride] : 0, b = y ? p[at - stride] : a, c = x && y ? p[at - stride - 1] : b;
            int d = y && x + 1 < w ? p[at - stride + 1] : b, e, g, ctx;
            uint32_t v;
            if (a == b && b == c && c == d) {
                int n = 0, k = k_of(&run);
                if (packs) { while (x + n < w && p[at + n] == a) n++; put_rice(io, (uint32_t)n, k); }
                else {
                    n = (int)get_rice(io, k);
                    if (n > w - x) { io->bad = 1; return; }
                    memset(px + at, a, (size_t)n);
                }
                learn(&run, (uint32_t)n);
                x += n; at += n;
                if (x >= w) break;
                b = y ? p[at - stride] : a;
                e = a; ctx = 5;                 /* the one that ended the run */
            } else {
                e = c >= (a > b ? a : b) ? (a < b ? a : b) : c <= (a < b ? a : b) ? (a > b ? a : b) : a + b - c;
                g = abs(a - c) + abs(b - c) + abs(d - b);
                ctx = g < 3 ? 0 : g < 8 ? 1 : g < 20 ? 2 : g < 60 ? 3 : 4;
            }
            if (packs) {
                int r = (int8_t)(uint8_t)(p[at] - e);
                v = (uint32_t)(r < 0 ? -2 * r - 1 : 2 * r);
                put_rice(io, v, k_of(&m[ctx]));
            } else {
                v = get_rice(io, k_of(&m[ctx]));
                px[at] = (uint8_t)(e + (v & 1 ? -(int)((v + 1) >> 1) : (int)(v >> 1)));
            }
            learn(&m[ctx], v);
        }
}

uint8_t *wn_shot_pack(const wn_image *im, long *n) {
    bitio o;
    memset(&o, 0, sizeof(o));
    if (im->w < 1 || im->h < 1 || im->w > 4096 || im->h > 4096) return NULL;
    o.cap = (long)im->w * im->h * 2 + 64;       /* noise takes more than the picture */
    if (!(o.b = (uint8_t *)malloc((size_t)o.cap))) return NULL;
    memcpy(o.b, "WNS1", 4);
    o.b[4] = (uint8_t)im->w; o.b[5] = (uint8_t)(im->w >> 8); o.b[6] = (uint8_t)im->h; o.b[7] = (uint8_t)(im->h >> 8);
    o.n = HEAD;
    code(&o, NULL, im->px, im->w, im->h, im->stride);
    put(&o, 0, 7);
    if (o.bad) { free(o.b); return NULL; }
    *n = o.n;
    return o.b;
}

int wn_shot_unpack(const uint8_t *b, long n, wn_image *im) {
    bitio o;
    uint8_t *px;
    int w, h;
    memset(&o, 0, sizeof(o));
    if (n < HEAD || memcmp(b, "WNS1", 4)) return -1;
    w = b[4] | b[5] << 8; h = b[6] | b[7] << 8;
    if (w < 1 || h < 1 || w > 4096 || h > 4096 || !(px = (uint8_t *)calloc((size_t)w, (size_t)h))) return -1;
    o.r = b; o.n = HEAD; o.cap = n;
    code(&o, px, NULL, w, h, w);
    if (o.bad) { free(px); return -1; }
    im->px = px; im->w = w; im->h = h; im->stride = w;
    return 0;
}

/* pNNNN_DATE_TIME_sSTART.wns; without a start one of an earlier version: 0. The clock may stand at 1970 at every start,
 * so the numbers alone tell what is older. */
static int name_of(const char *name, int *no, int *start) {
    const char *s = strrchr(name, '_');
    if (name[0] != 'p' || (*no = atoi(name + 1)) < 1) return 0;
    *start = s && s[1] == 's' ? atoi(s + 2) : 0;
    return 1;
}

/* Takes away the oldest picture of the start that has the most, if that has more than this one. */
static int make_room(wn_shots *s) {
    enum { STARTS = 200 };
    int start[STARTS], many[STARTS], n = 0, i, most = -1, no, of, least = 0;
    char path[512], gone[512] = "";
    struct dirent *e;
    struct stat st;
    DIR *d = opendir(s->dir);
    if (!d) return 0;
    while ((e = readdir(d))) {
        if (!name_of(e->d_name, &no, &of)) continue;
        for (i = 0; i < n && start[i] != of; i++) ;
        if (i == STARTS) continue;
        if (i == n) { start[n] = of; many[n++] = 0; }
        many[i]++;
    }
    for (i = 0; i < n; i++) if (start[i] != s->start && (most < 0 || many[i] > many[most] || (many[i] == many[most] && start[i] < start[most]))) most = i;
    if (most >= 0 && many[most] > s->count) {
        rewinddir(d);
        while ((e = readdir(d)))
            if (name_of(e->d_name, &no, &of) && of == start[most] && (!least || no < least)
                && snprintf(path, sizeof(path), "%s/%s", s->dir, e->d_name) < (int)sizeof(path)) { least = no; strcpy(gone, path); }
    }
    closedir(d);
    if (!gone[0] || stat(gone, &st) != 0 || unlink(gone) != 0) return 0;
    s->kept--; s->bytes -= (long)st.st_size;
    return 1;
}

void wn_shots_open(wn_shots *s, const char *dir) {
    DIR *d;
    struct dirent *e;
    memset(s, 0, sizeof(*s));
    s->dir = dir;
    s->last_ms = -1000000;
    mkdir(dir, 0755);
    if (!(d = opendir(dir))) { s->stopped = 1; return; }
    while ((e = readdir(d))) {
        char path[512];
        struct stat st;
        int no, of;
        if ((e->d_name[0] != 'p' && e->d_name[0] != 'd') || snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path)) continue;
        if (stat(path, &st) == 0) { if (e->d_name[0] == 'p') s->kept++; else s->others++; s->bytes += (long)st.st_size; }
        if (name_of(e->d_name, &no, &of)) { if (no > s->no) s->no = no; if (of > s->start) s->start = of; }
    }
    s->start++;
    closedir(d);
}

/* Room for one more? With little room on the volume a few pictures all the same. */
static int room(wn_shots *s, int cockpit, FILE *log) {
    struct statvfs v;
    double left = 0;
    if (s->stopped) return 0;
    if (statvfs(s->dir, &v) == 0) left = (double)v.f_bavail * (double)(v.f_frsize ? v.f_frsize : v.f_bsize);
    if (!s->said++) { fprintf(log, "pictures: %d kept so far, %.0f MB free\n", s->kept + s->others, left / 1048576); fflush(log); }
    while ((s->bytes > WN_SHOTS_BYTES - WN_SHOTS_LARGEST || (cockpit && s->kept >= WN_SHOTS_MAX)) && make_room(s)) ;
    if (s->bytes <= WN_SHOTS_BYTES - WN_SHOTS_LARGEST && (!cockpit || s->kept < WN_SHOTS_MAX) && (left >= WN_SHOTS_FREE || (left >= WN_SHOTS_FREE / 3 && s->kept + s->others < 8))) return 1;
    s->stopped = 1;
    fprintf(log, "pictures: no more, %d kept, %ld kB, %.0f MB free\n", s->kept + s->others, s->bytes / 1024, left / 1048576);
    fflush(log);
    return 0;
}

static int keep(wn_shots *s, const wn_image *im, const char *front, const char *what, FILE *log) {
    char name[80], path[512], day[32];
    time_t t = time(NULL);
    long n = 0;
    int bad;
    FILE *f;
    uint8_t *b = wn_shot_pack(im, &n);
    if (!b) return -1;
    strftime(day, sizeof(day), "%Y%m%d_%H%M%S", localtime(&t));
    snprintf(name, sizeof(name), "%s_%s_s%d.wns", front, day, s->start);
    if (snprintf(path, sizeof(path), "%s/%s", s->dir, name) >= (int)sizeof(path) || !(f = fopen(path, "wb"))) { free(b); s->stopped = 1; return -1; }
    bad = fwrite(b, 1, (size_t)n, f) != (size_t)n;
    bad |= fclose(f) != 0;
    free(b);
    if (bad) { unlink(path); s->stopped = 1; } else s->bytes += n;
    fprintf(log, "picture %s: %ld kB, %s%s\n", name, n / 1024, what, bad ? ", NOT WRITTEN" : "");
    fflush(log);
    return bad ? -1 : 0;
}

int wn_shots_due(const wn_shots *s, const wn_reading *rd, long long now) {
    const wn_reading *o = &s->was;
    int event, plain;
    event = rd->status != o->status || rd->turn != o->turn || rd->angle != o->angle || strcmp(rd->why, o->why)
        || abs(rd->card.x - o->card.x) > 16 || abs(rd->card.y - o->card.y) > 16 || abs(rd->card.h - o->card.h) > 16;
    plain = now - s->last_ms >= (s->count < 40 ? 20000 : 60000) && s->count < WN_SHOTS_MAX / 2;
    if (s->lost && s->losses < WN_SHOTS_LOST && now - s->last_ms >= 500 && event) return s->count < WN_SHOTS_MAX && !s->stopped;
    return now - s->last_ms >= (s->count < WN_SHOTS_MAX / 2 ? 3000 : 15000) && (event || plain) && s->count < WN_SHOTS_MAX && !s->stopped;
}

void wn_shots_look(wn_shots *s, const wn_image *im, const wn_reading *rd, long long now, FILE *log) {
    char front[16], what[128];
    if (!wn_shots_due(s, rd, now) || !room(s, 1, log)) return;
    s->last_ms = now;
    s->was = *rd;
    snprintf(front, sizeof(front), "p%04d", s->no + 1);
    snprintf(what, sizeof(what), "%s %s, %s %s", wn_status_name(rd->status), rd->turn ? wn_turn_name(rd->turn) : "-", rd->text, rd->why);
    if (keep(s, im, front, what, log) == 0) { s->count++; s->kept++; s->no++; s->losses += s->lost != 0; }
}

void wn_shots_other(wn_shots *s, const wn_image *im, int display, FILE *log) {
    char front[16];
    if (s->others >= WN_SHOTS_OTHERS || !room(s, 0, log)) return;
    snprintf(front, sizeof(front), "d%d_%02d", display, s->others + 1);
    if (keep(s, im, front, "another display", log) == 0) s->others++;
}
