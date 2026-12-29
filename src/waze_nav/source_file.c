/* source_file - pictures from FOLDER/00000.pgm, 00001.pgm, ... one a call, then from the start again; a missing number
 * is a failed read. Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "wn_source.h"
#include <stdlib.h>
#include <string.h>

struct wn_source { const char *dir; int i; uint8_t *px; };

wn_source *wn_source_open(const char *what, const wn_rect *area, FILE *log) {
    wn_source *s = (wn_source *)calloc(1, sizeof(*s));
    (void)area; (void)log;
    if (s) s->dir = what;
    return s;
}

int wn_source_grab(wn_source *s, wn_image *out) {
    char path[1024];
    FILE *f;
    int w, h, max, ok;
    snprintf(path, sizeof(path), "%s/%05d.pgm", s->dir, s->i++);
    f = fopen(path, "rb");
    if (!f) { if (s->i > 1) s->i = 0; return -1; }
    free(s->px); s->px = NULL;
    ok = fscanf(f, "P5 %d %d %d", &w, &h, &max) == 3 && fgetc(f) != EOF && w > 0 && h > 0 && w <= 4096 && h <= 4096
         && (s->px = (uint8_t *)malloc((size_t)w * h)) != NULL && fread(s->px, 1, (size_t)w * h, f) == (size_t)w * h;
    fclose(f);
    if (!ok) return -1;
    out->px = s->px; out->w = w; out->h = h; out->stride = w;
    return 0;
}

void wn_source_close(wn_source *s) { if (s) { free(s->px); free(s); } }
void wn_source_fill(void *s, int x, int y, int w, int h, int step) { (void)s; (void)x; (void)y; (void)w; (void)h; (void)step; }
long wn_source_grey_ms(const wn_source *s) { (void)s; return 0; }
void wn_source_report(wn_source *s, FILE *log) { fprintf(log, "source: files in %s\n", s->dir); }

/* on a computer: one other display, with the first picture on it */
int wn_source_other(wn_source *s, int i, wn_image *out, int *id, FILE *log) {
    size_t n;
    (void)log;
    if (i > 0) return -1;
    s->i = 0; *id = 0;
    if (wn_source_grab(s, out) != 0) return 1;
    n = (size_t)out->w * out->h;
    out->px = (const uint8_t *)memcpy(malloc(n), out->px, n);
    return 0;
}
