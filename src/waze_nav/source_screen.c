/*
 * source_screen - the cockpit's picture on the MH2p, read with screen_read_display() from a display manager context:
 * the way maneuver_render's box output already looks at display 2 on the car. Read only: no window, no buffer posted.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#include "wn_source.h"
#include "../maneuver_render/mh2p/screen_min.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

struct wn_source {
    screen_context_t ctx;
    screen_display_t disp, *all;
    int n;
    screen_pixmap_t pix;
    screen_buffer_t buf;
    const uint8_t *ptr;
    int stride, w, h;
    wn_rect area;
    uint8_t *luma;
    short *from, *to;           /* the greys there are, per row of the area */
    long long grey_us;
};

static long long now_us(void) { struct timeval v; gettimeofday(&v, NULL); return (long long)v.tv_sec * 1000000 + v.tv_usec; }

/* A row of B G R x pixels as greys. A display's buffer may be memory the processor does not cache, where every single
 * read is slow: so it is fetched in one go, a piece at a time. */
static void grey_row(const uint8_t *from, uint8_t *o, int w) {
    uint8_t piece[1024];
    while (w > 0) {
        int n = w < (int)sizeof(piece) / 4 ? w : (int)sizeof(piece) / 4, x;
        const uint8_t *p = piece;
        memcpy(piece, from, (size_t)n * 4);
        for (x = 0; x < n; x++, p += 4) o[x] = (uint8_t)((29 * p[0] + 150 * p[1] + 77 * p[2]) >> 8);
        from += n * 4; o += n; w -= n;
    }
}

/* Of a row only the pixels with even x. */
static void grey_half(const uint8_t *from, uint8_t *o, int w) {
    uint8_t piece[1024];
    while (w > 0) {
        int n = w < (int)sizeof(piece) / 4 ? w : (int)sizeof(piece) / 4, x;
        const uint8_t *p = piece;
        memcpy(piece, from, (size_t)n * 4);
        for (x = 0; x < n; x += 2, p += 8) o[x] = (uint8_t)((29 * p[0] + 150 * p[1] + 77 * p[2]) >> 8);
        from += n * 4; o += n; w -= n;
    }
}

void wn_source_fill(void *source, int x, int y, int w, int h, int step) {
    wn_source *s = (wn_source *)source;
    long long a = now_us();
    int i, end = x + w;
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || end > s->area.w || y + h > s->area.h) return;
    for (i = y; i < y + h; i++) {
        const uint8_t *p = s->ptr + (size_t)(s->area.y + i) * s->stride + s->area.x * 4;
        uint8_t *o = s->luma + (size_t)i * s->area.w;
        if (step == 2) {        /* what is there already is not lost: the same greys once more */
            if (!(i & 1)) grey_half(p + (x & ~1) * 4, o + (x & ~1), end - (x & ~1));
        } else if (s->from[i] == s->to[i]) {
            grey_row(p + x * 4, o + x, w);
            s->from[i] = (short)x; s->to[i] = (short)end;
        } else {                /* what is missing on either side of what is there */
            if (x < s->from[i]) { grey_row(p + x * 4, o + x, s->from[i] - x); s->from[i] = (short)x; }
            if (end > s->to[i]) { grey_row(p + s->to[i] * 4, o + s->to[i], end - s->to[i]); s->to[i] = (short)end; }
        }
    }
    a = now_us() - a;
    if (a > 0 && a < 10000000) s->grey_us += a;         /* the unit's clock may be set meanwhile */
}

long wn_source_grey_ms(const wn_source *s) { return (long)(s->grey_us / 1000); }

void wn_source_close(wn_source *s) {
    if (!s) return;
    if (s->pix) screen_destroy_pixmap(s->pix);
    if (s->ctx) screen_destroy_context(s->ctx);
    free(s->all); free(s->luma); free(s->from); free(s->to); free(s);
}

wn_source *wn_source_open(const char *what, const wn_rect *area, FILE *log) {
    int want = atoi(what), i, size[2] = { 0, 0 }, fmt = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE;
    void *p = NULL;
    wn_source *s = (wn_source *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    if (screen_create_context(&s->ctx, SCREEN_DISPLAY_MANAGER_CONTEXT) != 0) {
        fprintf(log, "screen: no display manager context, errno %d\n", errno);
        s->ctx = NULL;
        goto bad;
    }
    if (screen_get_context_property_iv(s->ctx, SCREEN_PROPERTY_DISPLAY_COUNT, &s->n) != 0 || s->n <= 0
        || !(s->all = (screen_display_t *)calloc((size_t)s->n, sizeof(*s->all)))
        || screen_get_context_property_pv(s->ctx, SCREEN_PROPERTY_DISPLAYS, (void **)s->all) != 0) {
        fprintf(log, "screen: no displays, errno %d\n", errno);
        goto bad;
    }
    for (i = 0; i < s->n; i++) {
        int id = -1, sz[2] = { 0, 0 };
        screen_get_display_property_iv(s->all[i], SCREEN_PROPERTY_ID, &id);
        screen_get_display_property_iv(s->all[i], SCREEN_PROPERTY_SIZE, sz);
        fprintf(log, "screen: display %d: %dx%d\n", id, sz[0], sz[1]);
        if (id == want) { s->disp = s->all[i]; size[0] = sz[0]; size[1] = sz[1]; }
    }
    if (!s->disp || size[0] < 64 || size[1] < 64 || size[0] > 4096 || size[1] > 4096) {
        fprintf(log, "screen: no display %d\n", want);
        goto bad;
    }
    s->w = size[0]; s->h = size[1];
    s->area.w = s->w; s->area.h = s->h;
    if (area && area->w > 0 && area->x >= 0 && area->y >= 0 && area->x + area->w <= s->w && area->y + area->h <= s->h) s->area = *area;
    if (screen_create_pixmap(&s->pix, s->ctx) != 0) { s->pix = NULL; goto bad; }
    screen_set_pixmap_property_iv(s->pix, SCREEN_PROPERTY_FORMAT, &fmt);
    screen_set_pixmap_property_iv(s->pix, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(s->pix, SCREEN_PROPERTY_BUFFER_SIZE, size);
    if (screen_create_pixmap_buffer(s->pix) != 0
        || screen_get_pixmap_property_pv(s->pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&s->buf) != 0
        || screen_get_buffer_property_pv(s->buf, SCREEN_PROPERTY_POINTER, &p) != 0 || !p
        || screen_get_buffer_property_iv(s->buf, SCREEN_PROPERTY_STRIDE, &s->stride) != 0 || s->stride < s->w * 4
        || !(s->luma = (uint8_t *)malloc((size_t)s->area.w * s->area.h))
        || !(s->from = (short *)malloc((size_t)s->area.h * sizeof(short))) || !(s->to = (short *)malloc((size_t)s->area.h * sizeof(short)))) {
        fprintf(log, "screen: no buffer of %dx%d, errno %d\n", size[0], size[1], errno);
        goto bad;
    }
    s->ptr = (const uint8_t *)p;
    return s;
bad:
    wn_source_close(s);
    return NULL;
}

int wn_source_grab(wn_source *s, wn_image *out) {
    if (screen_read_display(s->disp, s->buf, 0, NULL, 0) != 0) return -1;
    memset(s->from, 0, (size_t)s->area.h * sizeof(short));
    memset(s->to, 0, (size_t)s->area.h * sizeof(short));
    out->px = s->luma; out->w = s->area.w; out->h = s->area.h; out->stride = s->area.w;
    return 0;
}

/* Can the other displays be read as well, and is there a picture on them? The i-th of them; see wn_source.h. */
int wn_source_other(wn_source *s, int i, wn_image *out, int *id, FILE *log) {
    int sz[2] = { 0, 0 }, fmt = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE, stride = 0, rc = -1, x, y;
    screen_pixmap_t pix = NULL;
    screen_buffer_t buf = NULL;
    void *p = NULL;
    uint8_t *luma = NULL;
    struct timeval a, b;
    if (i < 0 || i >= s->n) return -1;
    *id = -1;
    screen_get_display_property_iv(s->all[i], SCREEN_PROPERTY_ID, id);
    screen_get_display_property_iv(s->all[i], SCREEN_PROPERTY_SIZE, sz);
    if (s->all[i] == s->disp || sz[0] < 64 || sz[1] < 64 || sz[0] > 4096 || sz[1] > 4096 || screen_create_pixmap(&pix, s->ctx) != 0) return 1;
    screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_FORMAT, &fmt);
    screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_BUFFER_SIZE, sz);
    if (screen_create_pixmap_buffer(pix) == 0
        && screen_get_pixmap_property_pv(pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&buf) == 0
        && screen_get_buffer_property_pv(buf, SCREEN_PROPERTY_POINTER, &p) == 0 && p
        && screen_get_buffer_property_iv(buf, SCREEN_PROPERTY_STRIDE, &stride) == 0 && stride >= sz[0] * 4
        && (luma = (uint8_t *)malloc((size_t)sz[0] * sz[1])) != NULL) {
        int lo = 255, hi = 0;
        gettimeofday(&a, NULL);
        rc = screen_read_display(s->all[i], buf, 0, NULL, 0);
        gettimeofday(&b, NULL);
        for (y = 0; rc == 0 && y < sz[1]; y++) {
            uint8_t *o = luma + (size_t)y * sz[0];
            grey_row((const uint8_t *)p + (size_t)y * stride, o, sz[0]);
            for (x = 0; x < sz[0]; x++) {
                if (o[x] < lo) lo = o[x];
                if (o[x] > hi) hi = o[x];
            }
        }
        fprintf(log, "screen: display %d, %dx%d, read: %d, %ld ms, grey %d to %d\n", *id, sz[0], sz[1], rc,
                (long)(b.tv_sec - a.tv_sec) * 1000 + (long)(b.tv_usec - a.tv_usec) / 1000, lo, hi);
        if (hi - lo < 16) rc = 1;               /* nothing on it */
    } else fprintf(log, "screen: display %d: no buffer, errno %d\n", *id, errno);
    screen_destroy_pixmap(pix);
    fflush(log);
    if (rc != 0) { free(luma); return 1; }
    out->px = luma; out->w = out->stride = sz[0]; out->h = sz[1];
    return 0;
}

/* The windows the display manager hears of in five seconds. */
void wn_source_report(wn_source *s, FILE *log) {
    screen_window_t seen[48];
    screen_event_t ev = NULL;
    int n = 0, i, rounds;
    if (screen_create_event(&ev) != 0) return;
    for (rounds = 0; rounds < 500; rounds++) {
        int type = SCREEN_EVENT_NONE;
        screen_window_t w = NULL;
        if (screen_get_event(s->ctx, ev, 10000000ULL) != 0) break;
        screen_get_event_property_iv(ev, SCREEN_PROPERTY_TYPE, &type);
        if (type == SCREEN_EVENT_NONE || type == SCREEN_EVENT_CLOSE) continue;
        if (screen_get_event_property_pv(ev, SCREEN_PROPERTY_WINDOW, (void **)&w) != 0 || !w) continue;
        for (i = 0; i < n && seen[i] != w; i++) ;
        if (i == n && n < 48) {
            char id[64] = "";
            int sz[2] = { 0, 0 }, pos[2] = { 0, 0 }, z = 0, vis = -1, pid = -1, did = -1;
            screen_display_t d = NULL;
            seen[n++] = w;
            screen_get_window_property_cv(w, SCREEN_PROPERTY_ID_STRING, sizeof(id) - 1, id);
            screen_get_window_property_iv(w, SCREEN_PROPERTY_SIZE, sz);
            screen_get_window_property_iv(w, SCREEN_PROPERTY_POSITION, pos);
            screen_get_window_property_iv(w, SCREEN_PROPERTY_ZORDER, &z);
            screen_get_window_property_iv(w, SCREEN_PROPERTY_VISIBLE, &vis);
            screen_get_window_property_iv(w, SCREEN_PROPERTY_OWNER_PID, &pid);
            if (screen_get_window_property_pv(w, SCREEN_PROPERTY_DISPLAY, (void **)&d) == 0 && d)
                screen_get_display_property_iv(d, SCREEN_PROPERTY_ID, &did);
            fprintf(log, "screen: window \"%s\" display %d, %dx%d at %d,%d, order %d, visible %d, pid %d\n",
                    id, did, sz[0], sz[1], pos[0], pos[1], z, vis, pid);
        }
    }
    fprintf(log, "screen: %d windows heard of\n", n);
    screen_destroy_event(ev);
    fflush(log);
}
