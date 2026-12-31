/*
 * wn_reader - see wn_reader.h.
 *
 *   card      an area of one flat colour (black, or white) with straight sides
 *             and rounded corners, of a card's size
 *   distance  one line of digits, an optional decimal point and a unit, and
 *             nothing behind it ("39 min" and "7:08 arrival" are no distances)
 *   turn      the one bright shape left of the distance. The way through it is
 *             followed from its lowest end to the farthest point, the arrow's
 *             tip; the head's direction is the turn. A round hole (counting the
 *             dim roads as well) makes it a roundabout, and the tip as seen from
 *             the hole's centre is the exit.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#include "wn_reader.h"
#include "wn_glyphs.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BLOBS 160
#define MAX_CARDS 6
#define ICON_MAX  200           /* an icon's largest side */
#define PI 3.14159265358979323846
#define RAY_MAX   (ICON_MAX * 2)
#define TRACE(a, b)

typedef struct { int x0, y0, x1, y1, area; } blob;      /* x1, y1 are inside */
typedef struct { short x0, x1, y; int id; } run;

struct wn_reader {
    int cap;                    /* pixels the buffers hold */
    int32_t *label, *parent;
    run *run;                   /* the mask's shapes, row by row; painted: r->label shows them */
    int runs, painted;
    uint8_t *mask;
    int *left, *right;          /* the card's first and last pixel per row */
    int max_h;
    /* where the last picture's card was, and what found it */
    wn_rect near;
    int near_try, near_n, blurred;     /* blurred: looks in a row at which it was there and not readable */
    int last_try;               /* the way that found the last card, plus one: tried first when the card is back */
    wn_fill fill; void *who;    /* see wn_reader_fill() */
    int ox, oy, half;           /* where the part looked at lies in the picture; half: every second pixel of it is there */
    int white;                  /* of those the ones as light as a white card, plus one; 0: not counted yet */
    int pale;                   /* the picture's white is this much below 255: a video of the smaller range, a dimmed one */
    int ways, next;             /* of the ways to find a card: how many per picture, the next one's turn */
    int lane;                   /* the arrow being read is one of the lanes */
    /* icon work space */
    uint8_t im[ICON_MAX * ICON_MAX], low[ICON_MAX * ICON_MAX];
    int32_t dist[ICON_MAX * ICON_MAX];
    int stack[ICON_MAX * ICON_MAX];
    /* the pixels of im in order, and every pixel's place: a division each on the unit */
    int ink[ICON_MAX * ICON_MAX], inks;
    int fat;                    /* read_turn() found the line too thick somewhere */
    uint8_t walled[(ICON_MAX + 2) * (ICON_MAX + 2)];    /* open_ring's */
    int step[16][RAY_MAX];
    short px[ICON_MAX * ICON_MAX], py[ICON_MAX * ICON_MAX];
    /* the last icons read, one without and one with the faint roads, one of the full ink alone, and what they read as: a
     * turn lasts many pictures */
    struct { uint8_t im[ICON_MAX * ICON_MAX], low[ICON_MAX * ICON_MAX]; int w, h, H; wn_status status; wn_turn turn; int angle, fat; char why[48]; } known[3];
};

const char *wn_turn_name(wn_turn t) {
    static const char *n[WN_TURNS] = { "none", "straight", "keep_left", "keep_right", "slight_left", "left",
        "sharp_left", "slight_right", "right", "sharp_right", "uturn_left", "uturn_right", "roundabout", "arrive",
        "exit_number" };
    return t >= 0 && t < WN_TURNS ? n[t] : "?";
}

const char *wn_status_name(wn_status s) {
    static const char *n[] = { "no card", "no distance", "no icon", "unknown icon", "ok" };
    return s >= 0 && s <= WN_OK ? n[s] : "?";
}

wn_reader *wn_reader_new(int max_w, int max_h) {
    wn_reader *r = (wn_reader *)calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->cap = max_w * max_h;
    r->max_h = max_h;
    r->ways = 100;
    r->label = (int32_t *)malloc((size_t)r->cap * sizeof(int32_t));
    /* a row of w pixels has (w + 1) / 2 runs at most */
    r->parent = (int32_t *)malloc(((size_t)r->cap / 2 + max_h + max_w + 2) * sizeof(int32_t));
    r->run = (run *)malloc(((size_t)r->cap / 2 + max_h + 2) * sizeof(run));
    r->mask = (uint8_t *)malloc((size_t)r->cap);
    r->left = (int *)malloc((size_t)max_h * sizeof(int));
    r->right = (int *)malloc((size_t)max_h * sizeof(int));
    if (!r->label || !r->parent || !r->run || !r->mask || !r->left || !r->right) { wn_reader_free(r); return NULL; }
    return r;
}

void wn_reader_fill(wn_reader *r, wn_fill fill, void *who) { r->fill = fill; r->who = who; }

/* These pixels of im are about to be looked at. */
static void need(const wn_reader *r, const wn_image *im, int x, int y, int w, int h, int step) {
    if (!r->fill) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w > im->w - x) w = im->w - x;
    if (h > im->h - y) h = im->h - y;
    if (w > 0 && h > 0) r->fill(r->who, r->ox + x, r->oy + y, w, h, step);
}

void wn_reader_ways(wn_reader *r, int n) { r->ways = n < 1 ? 1 : n; }

void wn_reader_free(wn_reader *r) {
    if (!r) return;
    free(r->label); free(r->parent); free(r->run); free(r->mask); free(r->left); free(r->right);
    free(r);
}

static int root(int32_t *p, int i) {
    while (p[i] != i) { p[i] = p[p[i]]; i = p[i]; }
    return i;
}

static void join(int32_t *p, int a, int b) {
    a = root(p, a); b = root(p, b);
    if (a < b) p[b] = a; else p[a] = b;
}

/* The next run of ones in the row m from x on: its start, w without one; *end is the pixel behind it. m holds 0 and 1. */
static int next_run(const uint8_t *m, int w, int x, int *end) {
    uint32_t v;
    int from;
#define WORD(p) (memcpy(&v, __builtin_assume_aligned((p), 4), 4), v)     /* four at a time where nothing changes */
    while (x < w && !m[x]) {
        x++;
        if (!((uintptr_t)(m + x) & 3)) while (x + 4 <= w && !WORD(m + x)) x += 4;
    }
    for (from = x; x < w && m[x]; ) {
        x++;
        if (!((uintptr_t)(m + x) & 3)) while (x + 4 <= w && WORD(m + x) == 0x01010101u) x += 4;
    }
#undef WORD
    *end = x;
    return from;
}

/* The connected shapes of r->mask (w x h), numbered 1..n in the order of their first pixels, as runs in r->run; diag:
 * corners connect as well. paint() puts the numbers into r->label where they are looked up by place. */
static int label_mask(wn_reader *r, int w, int h, int diag) {
    int y, i, n = 0, k = 0, up = 0, up_end = 0;
    int32_t *p = r->parent;
    run *q = r->run;
    for (y = 0; y < h; y++) {
        const uint8_t *m = r->mask + (size_t)y * w;
        int first = n, x, end;
        for (x = next_run(m, w, 0, &end); x < w; x = next_run(m, w, end, &end)) {
            q[n].x0 = (short)x; q[n].x1 = (short)(end - 1); q[n].y = (short)y;
            p[n] = n;
            while (up < up_end && q[up].x1 + diag < x) up++;
            for (i = up; i < up_end && q[i].x0 - diag < end; i++) join(p, i, n);
            n++;
        }
        up = first; up_end = n;
    }
    /* a shape's root is its first run */
    for (i = 0; i < n; i++) q[i].id = p[i] == i ? ++k : q[root(p, i)].id;
    r->runs = n;
    r->painted = 0;
    return k;
}

static void paint(wn_reader *r, int w, int h) {
    int i, x;
    if (r->painted) return;
    memset(r->label, 0, (size_t)w * h * sizeof(int32_t));
    for (i = 0; i < r->runs; i++) {
        const run *q = &r->run[i];
        int32_t *l = r->label + (size_t)q->y * w;
        for (x = q->x0; x <= q->x1; x++) l[x] = q->id;
    }
    r->painted = 1;
}

/* The bounding boxes of the n shapes, all[1] to all[n]. */
static void boxes(const wn_reader *r, int w, int h, int n, blob *all) {
    int i;
    for (i = 0; i <= n; i++) { all[i].x0 = w; all[i].y0 = h; all[i].x1 = all[i].y1 = -1; all[i].area = 0; }
    for (i = 0; i < r->runs; i++) {
        const run *q = &r->run[i];
        blob *b = &all[q->id];
        if (q->x0 < b->x0) b->x0 = q->x0;
        if (q->x1 > b->x1) b->x1 = q->x1;
        if (q->y < b->y0) b->y0 = q->y;
        b->y1 = q->y;
        b->area += q->x1 - q->x0 + 1;
    }
}

/* ------------------------------------------------------------------ card */

/* Is the labelled area (every second pixel) a card? 1 with round corners, 2 with small ones, as Waze draws it on a whole
 * CarPlay screen, 3 the same with a square foot (only the strip "and then" below makes it so). A box with sharp corners
 * is somebody else's. ragged: its edge is no clean line. radius: of the corners, in pixels of the picture. */
static int card_shape(const wn_reader *r, const blob *b, int w, int id, int ragged, int *radius) {
    int y, x, bh = b->y1 - b->y0 + 1, straight = 0, rows = 0, cut = 0, k, deep = 0, soft = 0;
    int sag = 2 + bh / 12;      /* the ends may be half circles */
    for (y = b->y0 + bh * 3 / 10; y <= b->y1 - bh * 3 / 10; y++) {
        const int32_t *l = r->label + (size_t)y * w;
        for (x = b->x0; x <= b->x1 && l[x] != id; x++) ;
        k = x - b->x0;
        for (x = b->x1; x >= b->x0 && l[x] != id; x--) ;
        rows++;
        if (k <= sag && b->x1 - x <= sag) straight++;
    }
    if (rows < 5 || straight * 10 < rows * 9) return 0;
    /* the four corners are cut off, and the sides between them are there */
    for (k = 0; k < 4; k++) {
        int cx = k & 1 ? b->x1 : b->x0, cy = k & 2 ? b->y1 : b->y0, dx = k & 1 ? -1 : 1, dy = k & 2 ? -1 : 1;
        int m = bh / 16 < 4 ? 4 : bh / 16, on = 0;     /* a tall card's corners are small */
        for (y = 0; y < m; y++)
            for (x = 0; x + y < m; x++)
                if (r->label[(size_t)(cy + dy * y) * w + cx + dx * x] == id) on++;
        if (!on) cut++;
        if (r->label[(size_t)cy * w + cx] != id && r->label[(size_t)cy * w + cx + dx] != id
            && r->label[(size_t)(cy + dy) * w + cx] != id
            && (!ragged || r->label[(size_t)(cy + dy) * w + cx + dx] != id)) soft |= 1 << k;
        for (x = 0; x < bh && r->label[(size_t)(cy + dy) * w + cx + dx * x] != id; x++) ;
        if (x > deep) deep = x;
    }
    /* a circle's second row begins at r - sqrt(2 r) or so */
    *radius = 2 * (deep ? deep + 1 + (int)sqrt(2.0 * deep + 1) : 0);
    if (*radius > bh) *radius = bh;
    if (cut != 4 && (deep > bh / 5 || (soft & 3) != 3)) return 0;
    for (k = 0; k < 2; k++) {
        int cy = k ? b->y1 : b->y0, dy = k ? -1 : 1, on = 0, all = 0;
        int m = cut == 4 || ragged ? 3 + bh / 20 : 1;    /* small corners: the edge is one line, no fringe of the video's noise */
        for (x = b->x0 + bh * 6 / 10; x <= b->x1 - bh * 6 / 10; x++) {
            all++;
            for (y = 0; y < m && r->label[(size_t)(cy + dy * y) * w + x] != id; y++) ;
            if (y < m) on++;
        }
        if (on * 10 < all * 7) return 0;
    }
    return cut == 4 ? 1 : soft == 15 ? 2 : 3;
}

/* The longest run in n[] of values not below least; an arrow's upright line or a digit may break it for GAP of them. */
#define GAP 8
static void core(const int32_t *n, int len, int least, int *from, int *to) {
    int i, a = -1, last = 0, best = 0;
    *from = 0; *to = -1;
    for (i = 0; i <= len + GAP; i++) {
        if (i < len && n[i] >= least) { if (a < 0) a = i; last = i; }
        else if (a >= 0 && i - last > GAP) { if (last - a + 1 > best) { best = last - a + 1; *from = a; *to = last; } a = -1; }
    }
}

/* Takes off what sticks out of a shape: a road as dark as the card that runs into it, however far it goes. A row belongs
 * to the card if the shape fills half as much of it as of the fullest one, a column if a third of the card's rows.
 * Gives 0 if nothing was taken off or what is left is no full shape. */
static int trim(wn_reader *r, blob *b, int w, int id) {
    const blob o = *b;
    int turn, x, y, from, to, most, area = 0;
    int32_t *n = r->stack;
    for (turn = 0; turn < 2; turn++) {
        for (y = b->y0, most = 0; y <= b->y1; y++) {
            const int32_t *l = r->label + (size_t)y * w;
            int k = 0;
            for (x = b->x0; x <= b->x1; x++) k += l[x] == id;
            n[y - b->y0] = k;
            if (k > most) most = k;
        }
        if (most < 80) return 0;
        core(n, b->y1 - b->y0 + 1, most / 2, &from, &to);
        b->y1 = b->y0 + to; b->y0 += from;
        if (b->y1 - b->y0 + 1 < 22) return 0;
        memset(n, 0, (size_t)(b->x1 - b->x0 + 1) * sizeof(*n));
        for (y = b->y0; y <= b->y1; y++) {
            const int32_t *l = r->label + (size_t)y * w;
            for (x = b->x0; x <= b->x1; x++) n[x - b->x0] += l[x] == id;
        }
        core(n, b->x1 - b->x0 + 1, (b->y1 - b->y0 + 3) / 3, &from, &to);
        for (x = from, area = 0; x <= to; x++) area += n[x];
        b->x1 = b->x0 + to; b->x0 += from;
        if (b->x1 - b->x0 + 1 < 80) return 0;
    }
    if (area * 10 < (b->x1 - b->x0 + 1) * (b->y1 - b->y0 + 1) * 4) return 0;
    return b->x0 != o.x0 || b->x1 != o.x1 || b->y0 != o.y0 || b->y1 != o.y1;
}

/* May a shape of this size be a card? One at the picture's edge is cut off. */
static int card_size(const blob *b, int w, int h, int thin) {
    int bw = (b->x1 - b->x0 + 1 + 2 * thin) * 2, bh = (b->y1 - b->y0 + 1 + 2 * thin) * 2;
    return bw >= 160 && bw <= 960 && bh >= 44 && bh <= 620 && bw * 10 >= bh * 7
        && b->x0 > thin && b->y0 > thin && b->x1 < w - 1 - thin && b->y1 < h - 1 - thin;
}

/* Below a card with a square foot: the strip "and then", one even grey right across. */
static int strip_below(const wn_image *im, int x, int y, int w) {
    int hist[256], i, n = 0, most = 0;
    const uint8_t *p;
    if (y >= im->h) return 0;
    p = im->px + (size_t)y * im->stride + x;
    memset(hist, 0, sizeof(hist));
    for (i = w / 20; i < w - w / 20; i++, n++) hist[p[i]]++;
    for (i = 0; i < 256 - 12; i++) {
        int k, sum = 0;
        for (k = 0; k < 12; k++) sum += hist[i + k];
        if (sum > most) most = sum;
    }
    return most * 100 >= n * 95;
}

/* Leaves of r->mask what a (2 thin + 1) square fits into: takes off roads of the card's own colour that touch
 * it.*/
static void erode(wn_reader *r, int w, int h, int thin) {
    int x, y, end;
    uint8_t *row = (uint8_t *)r->label, *down = (uint8_t *)r->parent;   /* room; down: the run down each column, up to 8 */
    memset(down, 0, (size_t)w);
    for (y = 0; y < h; y++) {
        const uint8_t *m = r->mask + (size_t)y * w;
        uint8_t *o = y >= thin ? r->mask + (size_t)(y - thin) * w : NULL;
        memset(row, 0, (size_t)w);
        for (x = next_run(m, w, 0, &end); x < w; x = next_run(m, w, end, &end))
            if (end - x > 2 * thin) memset(row + x + thin, 1, (size_t)(end - x - 2 * thin));
        for (x = 0; x < w; x++) down[x] = row[x] ? (uint8_t)(down[x] + 1 - (down[x] >> 3)) : 0;
        if (o) for (x = 0; x < w; x++) o[x] = down[x] > 2 * thin;
    }
    memset(r->mask + (size_t)(h > thin ? h - thin : 0) * w, 0, (size_t)(h > thin ? thin : h) * w);
}

#define EVEN 2
static int find_cards(wn_reader *r, const wn_image *im, int light, int limit, int thin, wn_rect *out, int *radius, int max) {
    int w = im->w / 2, h = im->h / 2, x, y, n, i, found = 0, shape, fine = 0;
    blob *all;
    if (!r->half) { need(r, im, 0, 0, im->w, im->h, 2); r->half = 1; r->white = 0; }
    if (light) {
        /* a white card on a white map ends in a grey line of one pixel, so none of the four may be missed; but all of them
         * are fetched only if there is white enough for a card */
        if (!r->white) {
            int hist[256], top = 0, some = 0;
            for (y = n = 0; y < h; y++) {
                const uint8_t *s = im->px + (size_t)(y * 2) * im->stride;
                for (x = 0; x < w; x++) { n += s[x * 2] >= 238; some += s[x * 2] >= 110; }
            }
            r->white = n + 1; r->pale = 0;
            /* no such white: then the picture's own, if it has a card's worth of anything light */
            if (r->white <= 700 && some >= 699) {
                memset(hist, 0, sizeof(hist));
                for (y = 0; y < h; y++) { const uint8_t *s = im->px + (size_t)(y * 2) * im->stride; for (x = 0; x < w; x++) hist[s[x * 2]]++; }
                for (i = 237; n < 700 && i > 0; i--) { n += hist[i]; top = i; }
                if (top >= 110) { r->pale = 251 - top; r->white = n + 1; }
            }
        }
        if (light == 1) limit -= r->pale;
        fine = r->white > 700;
        if (light == 1 && !fine) return 0;
        if (fine) need(r, im, 0, 0, im->w, im->h, 1);
    }
    for (y = 0; y < h; y++) {
        const uint8_t *s = im->px + (size_t)(y * 2) * im->stride;
        uint8_t *m = r->mask + (size_t)y * w;
        if (light == EVEN) {
            /* no step to the next pixel right and below: a card of any grey, also one that lets the map through */
            const uint8_t *u = y + 1 < h ? s + 2 * im->stride : s, *v = s + im->stride;
            const unsigned two = 2 * (unsigned)limit;
#define NEAR(a) ((unsigned)(g - (a)) <= two)            /* no further apart than limit, without a branch */
            if (fine) for (x = 0; x + 1 < w; x++) { int g = s[x * 2] + limit; m[x] = NEAR(s[x * 2 + 2]) & NEAR(u[x * 2]) & NEAR(s[x * 2 + 1]) & NEAR(v[x * 2]); }
            else for (x = 0; x + 1 < w; x++) { int g = s[x * 2] + limit; m[x] = NEAR(s[x * 2 + 2]) & NEAR(u[x * 2]); }
#undef NEAR
            m[w - 1] = 0;
        }
        else if (light) {
            const uint8_t *u = s + im->stride;
            for (x = 0; x < w; x++) m[x] = (s[x * 2] >= limit) & (s[x * 2 + 1] >= limit) & (u[x * 2] >= limit) & (u[x * 2 + 1] >= limit);
        }
        else       for (x = 0; x < w; x++) m[x] = s[x * 2] <= limit;
    }
    if (thin) erode(r, w, h, thin);
    n = label_mask(r, w, h, 0);
    if (n <= 0 || !(all = (blob *)malloc((size_t)(n + 1) * sizeof(blob)))) return 0;
    boxes(r, w, h, n, all);
    for (i = 1; i <= n && found < max; i++) {
        blob *b = &all[i];
        int bw, bh;
        if (b->x1 - b->x0 + 1 + 2 * thin < 80 || b->y1 - b->y0 + 1 + 2 * thin < 22 || b->area < 700) continue;
        paint(r, w, h);
        shape = 0;
        if (card_size(b, w, h, thin) && b->area * 10 >= (b->x1 - b->x0 + 1 + 2 * thin) * (b->y1 - b->y0 + 1 + 2 * thin) * 4)
            shape = card_shape(r, b, w, i, light == EVEN, &radius[found]);
        if (!shape && trim(r, b, w, i) && card_size(b, w, h, thin)) shape = card_shape(r, b, w, i, light == EVEN, &radius[found]);
        bw = (b->x1 - b->x0 + 1 + 2 * thin) * 2; bh = (b->y1 - b->y0 + 1 + 2 * thin) * 2;
        /* three lines of a street's name make the card nearly as high as wide; its corners stay small */
        if (!shape || (shape == 1 && (bh > 330 || bw < (light == EVEN && radius[found] * 5 <= bh ? bh * 5 / 4 : bh * 3 / 2))) || (shape > 1 && (light == 1 || (thin && !light)))) continue;
        if (shape == 3) {
            int y0 = (all[i].y1 + thin) * 2 + 8;
            need(r, im, (all[i].x0 - thin) * 2, y0, bw, 1, 1);
            if (!strip_below(im, (all[i].x0 - thin) * 2, y0, bw)) continue;
        }
        out[found].x = (all[i].x0 - thin) * 2; out[found].y = (all[i].y0 - thin) * 2;
        out[found].w = bw; out[found].h = bh;
        found++;
    }
    free(all);
    return found;
}

/* -------------------------------------------------------------- distance */

typedef struct {
    const wn_image *im;
    wn_rect card;
    int bg, peak;               /* the card's grey, the ink's contrast to it */
    int dark;                   /* the ink is darker than the card */
    uint8_t ink[256];           /* a grey's contrast, 255 for the peak's and above */
} sheet;

static int contrast(const sheet *s, int x, int y) {     /* x, y in the card */
    int v = s->im->px[(size_t)(s->card.y + y) * s->im->stride + s->card.x + x] - s->bg;
    return v < 0 ? -v : v;
}

/* The blob as a WN_GW x WN_GH picture, 0..255 of the ink's contrast. */
/* the same against the ground g beside it, and only to the ink's side: 0 for what is paler than the ground */
static int inked(const sheet *s, int x, int y, int g) {
    int v = s->im->px[(size_t)(s->card.y + y) * s->im->stride + s->card.x + x] - g;
    if (s->dark) v = -v;
    return v > 0 ? v : 0;
}

static void shrink(const sheet *s, const blob *b, int *out) {
    int gx, gy, w = b->x1 - b->x0 + 1, h = b->y1 - b->y0 + 1;
    for (gy = 0; gy < WN_GH; gy++)
        for (gx = 0; gx < WN_GW; gx++) {
            /* box filter in 1/64 pixels */
            int xa = gx * w * 64 / WN_GW, xb = (gx + 1) * w * 64 / WN_GW, x, y;
            int ya = gy * h * 64 / WN_GH, yb = (gy + 1) * h * 64 / WN_GH;
            long sum = 0, area = 0;
            for (y = ya / 64; y * 64 < yb; y++) {
                int fy = (yb < (y + 1) * 64 ? yb : (y + 1) * 64) - (ya > y * 64 ? ya : y * 64);
                const uint8_t *p = s->im->px + (size_t)(s->card.y + b->y0 + y) * s->im->stride + s->card.x + b->x0;
                for (x = xa / 64; x * 64 < xb; x++) {
                    int fx = (xb < (x + 1) * 64 ? xb : (x + 1) * 64) - (xa > x * 64 ? xa : x * 64);
                    sum += (long)s->ink[p[x]] * (fx * fy / 16);
                    area += fx * fy / 16;
                }
            }
            out[gy * WN_GW + gx] = area ? (int)(sum / area) : 0;
        }
}

/* Correlation of two pictures, in thousandths. */
static int likeness(const int *a, const unsigned char *t) {
    int sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0, i;       /* 192 products of 16 bits: no overflow */
    double n = WN_GW * WN_GH, d;
    for (i = 0; i < WN_GW * WN_GH; i++) {
        int u = a[i], v = t[i];
        sa += u; sb += v; saa += u * u; sbb += v * v; sab += u * v;
    }
    d = (saa - (double)sa * sa / n) * (sbb - (double)sb * sb / n);
    return d <= 0 ? 0 : (int)(1000.0 * (sab - (double)sa * sb / n) / sqrt(d));
}

/* What the blob reads as, or NULL. height, drop: of a digit's height, percent. digit: 0 a unit's letters, 1 a digit,
 * IN_RING one a dozen pixels high in a ring: less alike, so it has to be far ahead of any other instead. */
#define IN_RING 2
static const char *glyph(const sheet *s, const blob *b, int height, int drop, int digit) {
    int px[WN_GW * WN_GH], less[3][WN_GW * WN_GH], i, k, best = -1, sb = 0, second = 0;
    int w = b->x1 - b->x0 + 1, h = b->y1 - b->y0 + 1, aspect = 100 * w / h, ring = digit == IN_RING;
    digit = digit != 0;
    shrink(s, b, px);
    /* so few pixels that a faint row or column more or less counts: also without the top one, the lowest, either side */
    for (k = 0; k < 3 && ring; k++) {
        blob c = *b;
        if (k == 0) c.y0++; else if (k == 1) c.y1--; else { c.x0++; c.x1--; }
        shrink(s, &c, less[k]);
    }
    for (i = 0; i < WN_GLYPHS; i++) {
        const wn_glyph *g = &wn_glyphs[i];
        int isd = g->text[0] >= '0' && g->text[0] <= '9', v;
        if (isd != digit) continue;
        if (abs(aspect - g->aspect) * 100 > g->aspect * 28) continue;
        if (!digit && (abs(height - g->height) > 14 || abs(drop - g->drop) > 14)) continue;
        v = likeness(px, g->px);
        for (k = 0; k < 3 && ring; k++) { int q = likeness(less[k], g->px); if (q > v) v = q; }
        if (best >= 0 && !strcmp(wn_glyphs[best].text, g->text)) { if (v > sb) { sb = v; best = i; } }
        else if (v > sb) { second = sb; sb = v; best = i; }
        else if (v > second) second = v;
    }
    if (ring && sb >= 700 && sb - second >= 120) return wn_glyphs[best].text;
    if (best < 0 || sb < (digit ? 800 : 760) || sb - second < 30) return NULL;
    return wn_glyphs[best].text;
}

static int by_x(const void *a, const void *b) { return ((const blob *)a)->x0 - ((const blob *)b)->x0; }

static int value_of(const char *num, const char *unit, long *meters) {
    double v = 0, f = 0;
    int digits = 0, frac = 0;
    const char *p = strchr(num, '.');
    char whole[8];
    if (p && p == num + 1 && strlen(p) == 4 && num[0] != '0' && strcmp(unit, "km") && strcmp(unit, "mi")) {   /* 1,025 ft */
        snprintf(whole, sizeof(whole), "%c%s", num[0], p + 1);
        num = whole;
    }
    for (p = num; *p; p++) {
        if (*p == '.') { if (f || !digits) return 0; f = 1; continue; }
        digits++;
        if (f) { f /= 10; v += (*p - '0') * f; frac++; } else v = v * 10 + (*p - '0');
    }
    if (!digits || digits > 4 || (f && !frac) || frac > 1) return 0;
    if (num[0] == '0' && num[1] && num[1] != '.') return 0;
    if (!strcmp(unit, "m"))       { if (frac || v > 2000) return 0; }
    else if (!strcmp(unit, "km")) { if (v > 999) return 0; v *= 1000; }
    else if (!strcmp(unit, "ft")) { if (frac || v > 5280) return 0; v *= 0.3048; }
    else if (!strcmp(unit, "yd")) { if (frac || v > 1760) return 0; v *= 0.9144; }
    else if (!strcmp(unit, "mi")) { if (v > 999) return 0; v *= 1609.344; }
    else return 0;
    *meters = (long)(v + 0.5);
    return 1;
}

/* An i by its make: a narrow stem and a dot of the same width right above it. A few pixels wide it is all edge, and says
 * little as a picture. H: a digit's height. */
static int letter_i(const blob *p, const blob *q, int H) {
    const blob *dot = p->y0 < q->y0 ? p : q, *stem = dot == p ? q : p;
    int w = stem->x1 - stem->x0 + 1, h = stem->y1 - stem->y0 + 1, dw = dot->x1 - dot->x0 + 1, dh = dot->y1 - dot->y0 + 1;
    return w * 100 <= H * 28 && h * 100 >= H * 60 && h * 100 <= H * 85 && dh * 100 <= H * 32 && dh * 2 >= dw
        && abs(dw - w) * 100 <= H * 10 + 100 && abs(dot->x0 + dot->x1 - stem->x0 - stem->x1) * 100 <= H * 12 + 100;
}

/* Reads a line that starts at b[i]; b is sorted by x. */
static int read_line(const sheet *s, const blob *b, int n, int i, wn_reading *out, blob *line) {
    char num[8] = "", unit[8] = "";
    int top = b[i].y0, base = b[i].y1, H = base - top + 1, end = b[i].x0 - 1, k, digits = 0, letters = 0;
    *line = b[i];
    for (k = i; k < n; k++) {
        blob c = b[k];
        int h, dot = 0, j, is_i = 0;
        const char *t;
        if (c.y1 < top - H / 3 || c.y0 > base + H / 3) continue;        /* another line */
        if (c.x0 - end > H * 13 / 10) {
            if (c.x0 - end < H * 3) return 0;       /* something else follows */
            break;
        }
        /* an i's dot belongs to what is below it */
        for (j = k + 1; j < n && b[j].x0 <= c.x1 + 1; j++)
            if (b[j].x1 <= c.x1 + 2 && (b[j].y1 < c.y0 || c.y1 < b[j].y0) && b[j].y0 >= top - H / 3 && b[j].y1 <= base + H / 6) {
                is_i = !dot && letter_i(&c, &b[j], H);
                if (b[j].y0 < c.y0) c.y0 = b[j].y0;
                if (b[j].y1 > c.y1) c.y1 = b[j].y1;
                if (b[j].x1 > c.x1) c.x1 = b[j].x1;
                dot = j;
            }
        h = c.y1 - c.y0 + 1;
        /* a point, or a comma: that one is up to half a digit high and hangs below the line */
        if (!dot && h * 100 < H * 52 && (c.x1 - c.x0 + 1) * 100 < H * 38) {
            if (letters || !digits || c.y0 < base - H * 35 / 100 || strchr(num, '.')) return 0;
            strcat(num, ".");
        } else if (!letters && h * 100 >= H * 91 && h * 100 <= H * 110 && abs(c.y1 - base) * 100 <= H * 9
                   && (t = glyph(s, &c, 100, 0, 1)) != NULL) {
            if (++digits > 4) return 0;
            strcat(num, t);
        } else {
            t = is_i && h * 100 >= H * 83 && h * 100 <= H * 115 && abs(c.y1 - base) * 100 <= H * 12 ? "i"
                : glyph(s, &c, 100 * h / H, 100 * (c.y1 - base) / H, 0);
            if (!t || !digits || strlen(unit) + strlen(t) > 2) return 0;
            strcat(unit, t);
            letters++;
        }
        if (c.x1 > end) end = c.x1;
        if (c.y0 < line->y0) line->y0 = c.y0;
        if (c.y1 > line->y1) line->y1 = c.y1;
        line->x1 = end;
        if (dot == k + 1) k++;
    }
    if (!value_of(num, unit, &out->meters)) return 0;
    snprintf(out->text, sizeof(out->text), "%s %s", num, unit);
    return 1;
}

/* ------------------------------------------------------------------ turn */

typedef struct { double x, y; int n; } spot;

#define EACH_INK(r, k, i) for (k = 0; k < (r)->inks && ((i) = (r)->ink[k], 1); k++)

/* The middle of the pixels whose way from the start is a..b. */
static spot band(const wn_reader *r, int a, int b) {
    spot s = { 0, 0, 0 };
    int i, k;
    if (a < 0) a = 0;
    EACH_INK(r, k, i)
        if (r->dist[i] >= a && r->dist[i] <= b) { s.x += r->px[i]; s.y += r->py[i]; s.n++; }
    if (s.n) { s.x /= s.n; s.y /= s.n; }
    return s;
}

/* Ways inside the shape from the pixel at, three units a pixel. */
static int walk(wn_reader *r, int w, int h, int at) {
    int32_t *d = r->dist;
    int i, k, x, y, again = 1, far = 0, rounds = 0;
    for (i = 0; i < w * h; i++) d[i] = r->im[i] ? 1 << 28 : -1;
    d[at] = 0;
#define STEP(ox, oy, c) do { int X = x + (ox), Y = y + (oy); if (X >= 0 && Y >= 0 && X < w && Y < h) { \
        int q = d[Y * w + X]; if (q >= 0 && q + (c) < d[i]) { d[i] = q + (c); again = 1; } } } while (0)
    while (again && rounds++ < 400) {
        again = 0;
        EACH_INK(r, k, i) if (d[i] > 0) { x = r->px[i]; y = r->py[i];
            STEP(-1, 0, 3); STEP(0, -1, 3); STEP(-1, -1, 4); STEP(1, -1, 4); }
        for (k = r->inks - 1; k >= 0; k--) if (d[i = r->ink[k]] > 0) { x = r->px[i]; y = r->py[i];
            STEP(1, 0, 3); STEP(0, 1, 3); STEP(1, 1, 4); STEP(-1, 1, 4); }
    }
#undef STEP
    EACH_INK(r, k, i) {
        if (d[i] >= 1 << 28) { d[i] = -1; continue; }
        if (d[i] > far) far = d[i];
    }
    return far;
}

/* The most pixels on two pixels of way, in the last part of the way, and where that is. */
static int widest_part(const wn_reader *r, int far, int stroke, int *where) {
    int n[ICON_MAX * 4 + 8], last = far - stroke * 12, i, a, k, most = 0;
    if (last < stroke * 3) last = stroke * 3;
    if (last < far - ICON_MAX * 4) last = far - ICON_MAX * 4;
    memset(n, 0, sizeof(n));                            /* n[k]: pixels k before the end */
    EACH_INK(r, k, i) if (r->dist[i] >= last - 2) n[far - r->dist[i]]++;
    for (a = far - 3; a > last; a--) {
        int sum = 0;
        for (k = a - 3; k <= a + 2; k++) sum += n[far - k];
        if (sum > most) { most = sum; *where = a; }
    }
    return most;
}

typedef struct { double x, y, r; int count, round, area; } hole;

/* The holes of r->low: how many of some size, and the largest. */
static hole holes(wn_reader *r, int w, int h, int H) {
    hole out = { 0, 0, 0, 0, 0, 0 };
    int i, n = 0, most = 0;
    uint8_t *m = r->low;                /* 0 empty, 1 ink, 2 seen */
#define PUSH(j) do { if (!m[j]) { m[j] = 2; r->stack[n++] = (j); } } while (0)
    for (i = 0; i < w * h; i += i < w || i >= w * (h - 1) || w < 2 || r->px[i] ? 1 : w - 1) {     /* the frame's edge */
        if (!m[i]) {
            n = 0; PUSH(i);
            while (n) { int j = r->stack[--n];
                if (r->px[j]) PUSH(j - 1);
                if (r->px[j] < w - 1) PUSH(j + 1);
                if (j >= w) PUSH(j - w);
                if (j < w * (h - 1)) PUSH(j + w); }
        }
    }
    for (i = 0; i < w * h; i++)
        if (!m[i]) {
            double sx = 0, sy = 0;
            int area = 0, x0 = w, x1 = 0, y0 = h, y1 = 0;
            n = 0; PUSH(i);
            while (n) { int j = r->stack[--n], x = r->px[j], y = r->py[j];
                area++; sx += x; sy += y;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
                if (x) PUSH(j - 1);
                if (x < w - 1) PUSH(j + 1);
                if (y) PUSH(j - w);
                if (y < h - 1) PUSH(j + w); }
            if (area * 50 >= H * H) out.count++;
            if (area > most) {
                int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
                most = area;
                out.x = sx / area; out.y = sy / area; out.r = sqrt(area / PI);
                out.area = area;
                out.round = area * 5 >= H * H && bw * 10 >= bh * 7 && bh * 10 >= bw * 7 && area * 10 >= bw * bh * 6;
            }
        }
#undef PUSH
    return out;
}

#define ROAD 80                         /* 95 and more in all pictures, 55 the noise that was read as a ring */
/* How much of the road around a hole is there, in percent: a ring's is as wide as the line, on all sides. Noise that
 * closes a bow is a string of specks. */
static int road_round(const wn_reader *r, int w, int h, const hole *o, int stroke) {
    int k, i, all = 0, on = 0;
    for (k = 0; k < 32; k++)
        for (i = 1; i <= 3; i++) {
            double l = o->r + stroke * i / 4.0;
            int x = (int)(o->x + l * sin(k * PI / 16) + .5), y = (int)(o->y - l * cos(k * PI / 16) + .5);
            all++;
            if (x >= 0 && y >= 0 && x < w && y < h && r->low[y * w + x] == 1) on++;
        }
    return on * 100 / all;
}

static double heading(double dx, double dy) { return atan2(dx, -dy) * 180.0 / PI; }

static wn_status odd(wn_reading *out, const char *why) {
    snprintf(out->why, sizeof(out->why), "%s", why);
    return WN_ODD_ICON;
}

/* The chequered flag: a square; along most rows and most columns the ink comes and goes three times or more. No arrow
 * does that in both directions, a round sign with a number on it does so in fewer. And moved by one of its 4 to 7 squares,
 * sideways or down, it is its own opposite: more than half of the pixels change, of a "P" or a "120" in a disc fewer. */
static int chequered(const uint8_t *im, int w, int x0, int y0, int x1, int y1) {
    int pass, few[2], w1 = x1 - x0 + 1, h1 = y1 - y0 + 1, n;
    if (w1 * 10 < h1 * 9 || w1 * 100 > h1 * 112) return 0;          /* .97 to 1.05 in all pictures */
    for (pass = 0; pass < 2; pass++) {
        int a, b, lines = 0, many = 0;
        int a0 = pass ? x0 : y0, a1 = pass ? x1 : y1, b0 = pass ? y0 : x0, b1 = pass ? y1 : x1;
        for (a = a0 + (a1 - a0) / 5; a <= a1 - (a1 - a0) / 5; a++) {
            int runs = 0, on = 0;
            for (b = b0; b <= b1; b++) {
                int v = pass ? im[b * w + a] : im[a * w + b];
                if (v && !on) runs++;
                on = v;
            }
            lines++; if (runs >= 3) many++;
        }
        few[pass] = lines < 8 || many * 100 < lines * 58;
    }
    if (few[0] || few[1]) return 0;
    for (n = 4; n <= 7; n++) {
        int dx = (2 * w1 + n) / (2 * n), dy = (2 * h1 + n) / (2 * n), x, y, h = 0, v = 0;
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++) {
                int on = im[y * w + x] != 0;
                if (x + dx <= x1) h += on != (im[y * w + x + dx] != 0);
                if (y + dy <= y1) v += on != (im[(y + dy) * w + x] != 0);
            }
        if (h * 2 > (w1 - dx) * h1 && v * 2 > (h1 - dy) * w1) return 1;
    }
    return 0;
}

/* A ring that is not closed (the way round it alone, the rest too faint to see): the point from which ink lies equally
 * far in most directions. Returns the share of the directions, in percent. */
#define RAYS 16
/* r->walled is the shape with a wall of 2 around it, w pixels a row; step: the way of each ray from its start, in places. */
static int ring_at(const wn_reader *r, int w, int H, int x, int y, hole *o, int best) {
    const uint8_t *from = r->walled + (size_t)(y + 1) * w + x + 1;
    int d[RAYS], k, n, m, at, far = H * 9 / 10, met = 0;
    if (*from) return best;
    for (k = 0; k < RAYS; k++) {
        const int *step = r->step[k];
        for (n = 1, d[k] = 0; n < far; n++) {
            int v = from[step[n]];
            if (v) { if (v == 1) { d[k] = n; met++; } break; }
        }
        if ((met + RAYS - 1 - k) * 100 / RAYS <= best) return best;     /* no better any more */
    }
    for (at = H / 5; at < H * 7 / 10; at++) {
        for (k = 0, m = 0; k < RAYS; k++) if (d[k] && abs(d[k] - at) * 100 <= at * 14 + 50) m++;
        if (m * 100 / RAYS > best) { best = m * 100 / RAYS; o->x = x; o->y = y; o->r = at; }
    }
    return best;
}

static int open_ring(wn_reader *r, int w, int fh, int H, hole *o) {
    int x, y, k, n, best = 30, gap = H / 9 < 2 ? 2 : H / 9, cx, cy, W = w + 2, far = H * 9 / 10;
    if (far > RAY_MAX) return 0;                        /* an icon this small beside such digits is no icon */
    memset(r->walled, 2, (size_t)W * (fh + 2));
    for (y = 0; y < fh; y++) memcpy(r->walled + (size_t)(y + 1) * W + 1, r->im + (size_t)y * w, (size_t)w);
    for (k = 0; k < RAYS; k++) {
        int dx = (int)floor(256 * sin(k * 2 * PI / RAYS) + .5), dy = (int)floor(-256 * cos(k * 2 * PI / RAYS) + .5);
        for (n = 0; n < far; n++) r->step[k][n] = ((128 + n * dy) >> 8) * W + ((128 + n * dx) >> 8);
    }
    for (y = H / 4; y < fh - H / 4; y += gap)
        for (x = H / 4; x < w - H / 4; x += gap) best = ring_at(r, W, H, x, y, o, best);
    if (best <= 30) return 0;
    cx = (int)o->x; cy = (int)o->y;             /* and once more close to the best point */
    for (y = cy - gap + 1; y < cy + gap; y++)
        for (x = cx - gap + 1; x < cx + gap; x++)
            if (x >= 0 && y >= 0 && x < w && y < fh) best = ring_at(r, W, H, x, y, o, best);
    return best;
}
#undef RAYS

/* The two barbs of an open arrow head (the shape's two farthest ends, nothing between them and the line): the tip lies
 * before their middle. cut: the way from which on a pixel belongs to the ends. */
static int barbs_at(wn_reader *r, int w, int fh, int cut, int stroke, spot *head, spot *tip) {
    int i, n, q, k = 0;
    spot s[2];
    double dx, dy, l, sg;
    if (cut < stroke * 6) return 0;
    EACH_INK(r, q, i) r->low[i] = r->dist[i] >= cut;
    EACH_INK(r, q, i) {
        double sx = 0, sy = 0; int c = 0;
        if (r->low[i] != 1) continue;
        r->low[i] = 2; r->stack[0] = i; n = 1;
        while (n) {
            int j = r->stack[--n], X = r->px[j], Y = r->py[j], ax, ay;
            sx += X; sy += Y; c++;
            for (ay = Y - 1; ay <= Y + 1; ay++) for (ax = X - 1; ax <= X + 1; ax++)
                if (ax >= 0 && ay >= 0 && ax < w && ay < fh && r->low[ay * w + ax] == 1) { r->low[ay * w + ax] = 2; r->stack[n++] = ay * w + ax; }
        }
        if (c * 3 < stroke * stroke) continue;
        if (k == 2) return 0;
        s[k].x = sx / c; s[k].y = sy / c; s[k++].n = c;
    }
    if (k != 2) return 0;
    dx = s[1].x - s[0].x; dy = s[1].y - s[0].y; l = sqrt(dx * dx + dy * dy);
    if (l < 2.2 * stroke) return 0;
    head->x = (s[0].x + s[1].x) / 2; head->y = (s[0].y + s[1].y) / 2;
    /* open: a gap between either barb and the line */
#define INK(px, py) (r->im[(int)((py) + .5) * w + (int)((px) + .5)])
    for (n = 20, i = 0; n <= 38; n += 2) {
        if (!INK(s[0].x + dx * n / 100, s[0].y + dy * n / 100)) i |= 1;
        if (!INK(s[1].x - dx * n / 100, s[1].y - dy * n / 100)) i |= 2;
    }
#undef INK
    if (i != 3) return 0;
    for (sg = -1; sg <= 1; sg += 2) {
        double px = head->x - sg * dy / l * l * .5, py = head->y + sg * dx / l * l * .5;
        int X = (int)(px + .5), Y = (int)(py + .5), ax, ay, on = 0, d = 0;
        for (ay = Y - stroke / 2; ay <= Y + stroke / 2; ay++) for (ax = X - stroke / 2; ax <= X + stroke / 2; ax++)
            if (ax >= 0 && ay >= 0 && ax < w && ay < fh && r->im[ay * w + ax]) { on++; if (r->dist[ay * w + ax] > d) d = r->dist[ay * w + ax]; }
        k = sg < 0 ? 0 : 1;
        s[k].x = px; s[k].y = py; s[k].n = on ? d : -1;
    }
    k = s[1].n > s[0].n;
    if (s[k].n < 0) return 0;
    *tip = s[k];
    return 1;
}

static int barbs(wn_reader *r, int w, int fh, int far, int stroke, spot *head, spot *tip) {
    int m;
    memset(r->low, 0, (size_t)w * fh);
    for (m = 5; m <= 16; m++) if (barbs_at(r, w, fh, far - stroke * 3 * m / 10, stroke, head, tip)) return 1;
    return 0;
}

/* Is the shape b beside the line, in about its height, or right above it (a narrow card)? */
static int beside(const blob *b, const blob *line, int H, int above) {
    if (above) return b->y1 < line->y0 && line->y0 - b->y0 < H * 4 && b->x0 >= line->x0 - 2 * H && b->x1 <= line->x1 + H;
    return b->x1 < line->x0 && abs((b->y0 + b->y1) / 2 - (line->y0 + line->y1) / 2) <= H * 3 / 2;
}

/* The grey of the ground around a shape, the middle one of the three pixels around it: glass lets the route through, and
 * the card's own grey is another there. */
static int ground_at(const sheet *s, const blob *b) {
    int n[256], x, y, g, best = s->bg;
    memset(n, 0, sizeof(n));
    for (y = b->y0 - 3; y <= b->y1 + 3; y++)
        for (x = b->x0 - 3; x <= b->x1 + 3; x++)
            if (x >= 0 && y >= 0 && x < s->card.w && y < s->card.h && (x < b->x0 || x > b->x1 || y < b->y0 || y > b->y1))
                n[s->im->px[(size_t)(s->card.y + y) * s->im->stride + s->card.x + x]]++;
    for (g = 0, x = 0; g < 256; g++) x += n[g];
    for (g = 0, y = 0; g < 256 && x; g++) if ((y += n[g]) * 2 >= x) { best = g; break; }
    return best;
}

/* Waze's other roundabout: a ring of arcs with the exit's number in it. The number says nothing about the direction.
 * b: the k shapes to look at. Returns the number, -1 for a ring whose number cannot be read, or 0. */
static int ring_number(const sheet *s, const blob *b, int k, const blob *line, int H, int above) {
    int i, j, x, y;
    for (i = 0; i < k; i++) {
        int h = b[i].y1 - b[i].y0 + 1, w = b[i].x1 - b[i].x0 + 1, cx = (b[i].x0 + b[i].x1) / 2, cy = (b[i].y0 + b[i].y1) / 2;
        int hit = 0, near = 1 << 20, away = 0, clear = 1, seen = 0, arcs = 0, gap = 0, none = 0, letters = 0, g, peak;
        const char *t;
        if (!beside(&b[i], line, H, above) || h * 100 < H * 38 || h > H || w > h) continue;
        g = ground_at(s, &b[i]);
        peak = s->peak - abs(s->bg - g);            /* ink on a darker glass stands out less */
        for (j = 0; j < 16; j++) {
            double sx = sin(j * PI / 8), sy = cos(j * PI / 8);
            int n, on = 0;
            for (n = h * 7 / 10; n <= h * 2 && !on; n++) {
                x = (int)(cx + sx * n + .5); y = (int)(cy + sy * n + .5);
                if (x >= b[i].x0 - 1 && x <= b[i].x1 + 1 && y >= b[i].y0 - 1 && y <= b[i].y1 + 1) continue;     /* the number itself */
                on = x >= 0 && y >= 0 && x < s->card.w && y < s->card.h && !(x >= line->x0 && y >= line->y0)
                     && inked(s, x, y, g) * 5 > peak ? n : 0;
            }
            if (!on) continue;
            hit++; seen |= 1 << j;
            if (on < near) near = on;
            if (on > away) away = on;
            /* card again beyond the ring: a disc or a letter's neighbours are no ring */
            x = (int)(cx + sx * (on + h * 3 / 4) + .5); y = (int)(cy + sy * (on + h * 3 / 4) + .5);
            if (x >= 0 && y >= 0 && x < s->card.w && y < s->card.h && inked(s, x, y, g) * 8 > peak) clear = 0;
        }
        /* on a white card less of the arcs shows, as their ends fade out: then there are the three of them all round,
         * and where still less shows, all of it at the very same distance */
        for (j = 0; j < 32; j++) {
            if (seen >> (j & 15) & 1) { if (none && j >= 16) arcs++; none = 0; }
            else if (++none > gap) gap = none;
        }
        if (hit < (arcs == 3 && (gap <= 3 || (gap == 4 && (away - near) * 8 <= h)) ? 7 : 9) || !clear || (away - near) * 100 > h * 45) continue;
        /* the ring has room in the card: a figure cut off by its edge has ink all round as well, its own */
        if (cx < near || cy < near || cx + near >= s->card.w || cy + near >= s->card.h) continue;
        /* nor is a letter between two others, the i of "min": they stand on its line, a ring's arcs all round at one distance */
        for (j = 0; j < k; j++)
            letters += j != i && abs(b[j].y1 - b[i].y1) <= 1 + h / 12 && b[j].x0 < b[i].x1 + h && b[j].x1 > b[i].x0 - h;
        if (letters > 1 || (letters && (away - near) * 100 > h * 25)) continue;
        t = glyph(s, &b[i], 100, 0, IN_RING);
        return t && t[0] > '0' ? t[0] - '0' : -1;
    }
    return 0;
}

/* A U-turn is one bow at its top; the X of a button has two ends there, and reads as a hook otherwise. The bow's top is
 * between the way in and the tip: a small slight turn's head is at the top itself, and its lower barb no tip. */
static int one_top(const wn_reader *r, int w, int fh, int stroke, double foot, double tip) {
    int x, y = 0, i, runs = 0, on = 0, n = 0;
    double at = 0;
    if (!r->inks) return 0;
    i = r->ink[0];
    for (x = r->px[i], y = r->py[i]; x < w && y < fh; x++) if (r->im[y * w + x]) { at += x; n++; }
    if (!n || fabs(tip - foot) < 1) return 0;
    at = (at / n - foot) / (tip - foot);
    if (at < .25 || at > .75) return 0;
    y = r->py[i] + stroke / 2;
    if (y >= fh) return 0;
    for (x = 0; x < w; x++) { int v = r->im[y * w + x]; if (v && !on) runs++; on = v; }
    return runs == 1;
}

/* Waze's U-turn as a hook: its way in ends higher up than the head, which points straight down. Looked at from the
 * other end. */
static int hook(wn_reader *r, int w, int fh, wn_reading *out) {
    int i, k, at = 0, far, area = 0, stroke, widest, wide_at = 0;
    spot tip, head, foot;
    double ang;
    EACH_INK(r, k, i) if (r->dist[i] > r->dist[at]) at = i;
    far = walk(r, w, fh, at);
    EACH_INK(r, k, i) area += r->dist[i] >= 0;
    if (far < 9) return 0;
    stroke = 3 * area / far;
    foot = band(r, 0, stroke * 3);
    widest = widest_part(r, far, stroke, &wide_at);
    if (widest < 2 * stroke * 145 / 100 || far - wide_at < stroke * 3 * 6 / 10 || far < stroke * 3 * 6) return 0;
    tip = band(r, far - 4, far);
    head = band(r, wide_at - 2, wide_at + 3);
    ang = heading(tip.x - head.x, tip.y - head.y);
    if (fabs(ang) < 160 || tip.y < foot.y || fabs(tip.x - foot.x) < 2 * stroke) return 0;
    if (!one_top(r, w, fh, stroke, foot.x, tip.x)) return 0;
    out->turn = tip.x < foot.x ? WN_UTURN_LEFT : WN_UTURN_RIGHT;
    out->angle = 180;
    return 1;
}

/* The end of the shape in the direction dx, dy, among what is no nearer than `from`. */
static spot foremost(const wn_reader *r, int from, double dx, double dy) {
    double l = sqrt(dx * dx + dy * dy), most = -1e9, sx = 0, sy = 0;
    spot t = { 0, 0, 0 };
    int i, k;
    if (l < .01) l = .01;
    EACH_INK(r, k, i) if (r->dist[i] >= from) {
        double d = (r->px[i] * dx + r->py[i] * dy) / l;
        if (d > most) most = d;
    }
    EACH_INK(r, k, i)
        if (r->dist[i] >= from && (r->px[i] * dx + r->py[i] * dy) / l > most - 1.2) { sx += r->px[i]; sy += r->py[i]; t.n++; }
    if (t.n) { t.x = sx / t.n; t.y = sy / t.n; }
    return t;
}

/* By how many degrees the way from b to c leaves that from a to b. */
static double turned(spot a, spot b, spot c) {
    double d = fabs(heading(c.x - b.x, c.y - b.y) - heading(b.x - a.x, b.y - a.y));
    return d > 180 ? 360 - d : d;
}

/* How uneven the head is on both sides of the line from its middle to a tip: the mean offset of its slices, in pixels.
 * Small for the real tip, large for a barb's. */
static double lopsided(const wn_reader *r, spot tip, spot head) {
    double dx = head.x - tip.x, dy = head.y - tip.y, l = sqrt(dx * dx + dy * dy), sum[64] = { 0 }, all = 0;
    int i, k, n[64] = { 0 }, area = 0;
    if (l < 1) return 1e9;
    dx /= l; dy /= l;
    EACH_INK(r, k, i) {
        double x = r->px[i] - tip.x, y = r->py[i] - tip.y, along = x * dx + y * dy;
        if (along < 0 || along > 1.3 * l || along >= 63 || fabs(y * dx - x * dy) > 2.5 * l + 3) continue;
        sum[(int)along] += y * dx - x * dy; n[(int)along]++; area++;
    }
    for (i = 0; i < 64; i++) all += fabs(sum[i]);
    return area ? all / area : 1e9;
}

/* How far the shape reaches beyond the tip, on the side the tip is on. */
static double beyond(const wn_reader *r, int w, spot tip, spot foot) {
    int i, k, l = w, q = 0;
    EACH_INK(r, k, i) { if (r->px[i] < l) l = r->px[i]; if (r->px[i] > q) q = r->px[i]; }
    return tip.x > foot.x ? q - tip.x : tip.x - l;
}

/* The head by its symmetry, whatever its form: of the shape's outermost points in the last part of the way the one
 * around which the ink lies evenly on both sides of an axis, with the line behind it. head: a point on that axis. */
static int head_axis(wn_reader *r, int w, int fh, int far, int stroke, spot *head, spot *tip) {
    double best = 1e9, rho = 3.2 * stroke;
    int k, i, n = 0, from = far - stroke * 3 * 7;
    int32_t *at = r->stack;                             /* the pixels of that part */
    if (from < 0) from = 0;
    EACH_INK(r, k, i) if (r->dist[i] >= from) at[n++] = i;
    for (k = 0; k < 24; k++) {
        double ux = sin(k * PI / 12), uy = -cos(k * PI / 12), l, dx, dy, wide = 0, most = -1e9;
        int back = 0, a;
        spot t = { 0, 0, 0 }, c = { 0, 0, 0 }, h;
        for (i = 0; i < n; i++) { l = r->px[at[i]] * ux + r->py[at[i]] * uy; if (l > most) most = l; }
        for (i = 0; i < n; i++) if (r->px[at[i]] * ux + r->py[at[i]] * uy > most - 1.2) { t.x += r->px[at[i]]; t.y += r->py[at[i]]; t.n++; }
        if (!t.n) continue;
        t.x /= t.n; t.y /= t.n;
        for (i = 0; i < n; i++) {
            double x = r->px[at[i]] - t.x, y = r->py[at[i]] - t.y;
            if (x * x + y * y <= rho * rho) { c.x += x; c.y += y; c.n++; }
        }
        if (!c.n) continue;
        dx = -c.x / c.n; dy = -c.y / c.n; l = sqrt(dx * dx + dy * dy);
        if (l < stroke) continue;
        dx /= l; dy /= l;
        if (dx * ux + dy * uy < .8) continue;           /* the outermost along its own axis */
        most = -1e9;
        for (i = 0; i < n; i++) {
            double x = r->px[at[i]] - t.x, y = r->py[at[i]] - t.y, al = -x * dx - y * dy, ac = fabs(x * dy - y * dx);
            if (-al > most) most = -al;
            if (al > .35 * rho && al <= rho && ac > wide) wide = ac;
        }
        if (most > 1.5 || wide < 1.1 * stroke) continue;
        for (a = 0; a <= 8; a++) {                      /* the line behind the head */
            int X = (int)(t.x - dx * rho * (.8 + a * .06) + .5), Y = (int)(t.y - dy * rho * (.8 + a * .06) + .5);
            if (X >= 0 && Y >= 0 && X < w && Y < fh && r->im[Y * w + X]) back++;
        }
        if (back < 7) continue;
        h.x = t.x - dx * rho * .8; h.y = t.y - dy * rho * .8; h.n = 1;
        l = lopsided(r, t, h) / stroke;
        if (l < best) { best = l; *tip = t; *head = h; }
    }
    return best < .2;
}

/* A roundabout's exit points away from its middle: its tip is what lies farthest out in the last part of the way, with
 * the head even on both sides of the ray through it. */
static int exit_head(const wn_reader *r, int far, int stroke, const hole *o, spot *head, spot *tip) {
    double most = 0, dx, dy, l, rho = 2.6 * stroke, wide = 0, sum[64] = { 0 }, all = 0;
    int i, k, n = 0, from = far - stroke * 3 * 6;
    spot t = { 0, 0, 0 };
    EACH_INK(r, k, i) if (r->dist[i] >= from) {
        l = (r->px[i] - o->x) * (r->px[i] - o->x) + (r->py[i] - o->y) * (r->py[i] - o->y);
        if (l > most) most = l;
    }
    most = sqrt(most) - 1.2;
    EACH_INK(r, k, i) if (r->dist[i] >= from) {
        l = (r->px[i] - o->x) * (r->px[i] - o->x) + (r->py[i] - o->y) * (r->py[i] - o->y);
        if (l > most * most) { t.x += r->px[i]; t.y += r->py[i]; t.n++; }
    }
    if (!t.n) return 0;
    t.x /= t.n; t.y /= t.n;
    dx = t.x - o->x; dy = t.y - o->y; l = sqrt(dx * dx + dy * dy);
    if (l < o->r + 2 * stroke) return 0;
    dx /= l; dy /= l;
    EACH_INK(r, k, i) {
        double x = r->px[i] - o->x, y = r->py[i] - o->y, al = (t.x - r->px[i]) * dx + (t.y - r->py[i]) * dy, ac = (r->px[i] - t.x) * dy - (r->py[i] - t.y) * dx;
        if (x * x + y * y < (o->r + 1.3 * stroke) * (o->r + 1.3 * stroke)) continue;    /* the ring, brighter on one side */
        if (al < 0 || al >= rho || al >= 63 || fabs(ac) > 3 * stroke) continue;
        sum[(int)al] += ac; n++;
        if (al > .35 * rho && fabs(ac) > wide) wide = fabs(ac);
    }
    if (wide < 1.1 * stroke) return 0;
    *tip = t; head->x = t.x - dx * 1.5 * stroke; head->y = t.y - dy * 1.5 * stroke; head->n = 1;
    for (i = 0; i < 64; i++) all += fabs(sum[i]);
    return all < .15 * stroke * n;              /* a tip .06, a barb taken for it .22 and more */
}

/* An exit whose head touches the ring or the way in: of all rays from the middle the one on which the ink outside the
 * ring is its own mirror image. What lies on the way in, or would have to, does not count. */
static int exit_mirror(const wn_reader *r, int w, int fh, int stroke, const hole *o, double foot, spot *head, spot *tip) {
    double best = 1, ring = o->r + 1.3 * stroke, cut = o->r + 1.1 * stroke, wx = .75 * stroke + 1, l;
    int32_t *at = (int32_t *)r->stack;
    int i, k, n = 0, a, bad, all;
    EACH_INK(r, k, i) {
        double x = r->px[i] - o->x, y = r->py[i] - o->y;
        if (x * x + y * y > ring * ring && !(y > 0 && fabs(r->px[i] - foot) < wx)) at[n++] = i;
    }
    if (n < 2 * stroke * stroke) return 0;
    for (a = -148; a <= 148; a += 2) {
        double ux = sin(a * PI / 180), uy = -cos(a * PI / 180), most = -1e9, side = 0, wide = 0;
        int m = 0;
        for (i = 0; i < n; i++) if ((l = (r->px[at[i]] - o->x) * ux + (r->py[at[i]] - o->y) * uy) > most) most = l;
        if (most < o->r + 2 * stroke) continue;
        for (i = bad = all = 0; i < n; i++) {
            double x = r->px[at[i]] - o->x, y = r->py[at[i]] - o->y, al = x * ux + y * uy, ac = x * uy - y * ux, mx, my;
            int X, Y, ax, ay, on = 0;
            if (al > most - 1.2) { side += ac; m++; }
            if (al < most - .8 * stroke && fabs(ac) > wide) wide = fabs(ac);
            mx = al * ux - ac * uy; my = al * uy + ac * ux;             /* on the other side of the ray */
            if (mx * mx + my * my < cut * cut || (my > 0 && fabs(mx + o->x - foot) < wx + 1)) continue;
            X = (int)floor(mx + o->x + .5); Y = (int)floor(my + o->y + .5);
            for (ay = Y - 1; ay <= Y + 1; ay++) for (ax = X - 1; ax <= X + 1; ax++)
                if (ax >= 0 && ay >= 0 && ax < w && ay < fh && r->im[ay * w + ax]) on = 1;
            all++; if (!on) bad++;
        }
        if (!all || all * 2 < n || fabs(side / m) > .5 * stroke || wide < 1.1 * stroke) continue;
        l = (double)bad / all + fabs(side / m) / stroke * .02;
        if (l < best) {
            best = l;
            tip->x = o->x + most * ux; tip->y = o->y + most * uy;
            head->x = tip->x - 1.5 * stroke * ux; head->y = tip->y - 1.5 * stroke * uy; head->n = 1;
        }
    }
    TRACE(12, best);
    return best < .06;
}

/* How thick the ring is, but for the thinnest quarter of it. A roundabout's is as wide as its way in, dim in places; a map pin
 * is a drop with a hole, thick all around. */
static int ring_line(const wn_reader *r, int w, int fh, const hole *o, int stroke) {
    int k, j, n, gap, thick[32];
    double l;
    for (k = 0; k < 32; k++) {
        double ux = sin(k * PI / 16), uy = -cos(k * PI / 16);
        for (l = 0, n = gap = 0; l < w + fh; l += .5) {
            int x = (int)(o->x + l * ux + .5), y = (int)(o->y + l * uy + .5), ink;
            if (x < 0 || y < 0 || x >= w || y >= fh) break;
            ink = r->im[y * w + x] || r->low[y * w + x] == 1;
            if (ink) { n++; gap = 0; }
            else if ((n && ++gap > stroke) || l > 2 * o->r + 4) break;      /* a speck in the hole is not the ring */
        }
        for (j = k; j > 0 && thick[j - 1] > n; j--) thick[j] = thick[j - 1];
        thick[j] = n;
    }
    return thick[8] / 2;
}

/* The line up to the head is of one width all the way: the most pixels, and the fewest, on a piece of it as long as it is
 * wide, in percent of that square. Whatever covers a part of the icon makes it thicker or thinner there. */
static void evenness(const wn_reader *r, int stroke, spot tip, int *most, int *least) {
    int n[ICON_MAX * 4 + 8], i, k, a, last = 0, piece = 3 * stroke, sum;
    double away = 3.6 * stroke;
    memset(n, 0, sizeof(n));
    *most = 0; *least = 1000;
    EACH_INK(r, k, i) {
        double x = r->px[i] - tip.x, y = r->py[i] - tip.y;
        int d = r->dist[i];
        if (d < 0 || d >= ICON_MAX * 4) continue;
        if (x * x + y * y < away * away) { if (!last || d < last) last = d; continue; }
        n[d]++;
    }
    for (a = piece, sum = 0, k = a; k < a + piece; k++) sum += n[k];
    for (; a + piece < ICON_MAX * 4; a++) {
        int v = sum * 100 / (stroke * stroke);
        if (v > *most) *most = v;
        if (a + piece < last && v < *least) *least = v;
        sum += n[a + piece] - n[a];
    }
}

/* Does the way leave the straight line from s0 to the tip for one half of a ring, its middle on that line, and come back
 * to it? Every piece of the way is either on the line, below or above the ring, or as far from the middle as the others. */
static int half_ring(const wn_reader *r, int far, int stroke, spot s0, spot tip) {
    double m = 0, cy = 0, side = 0, R;
    int i, n = 0, k = 0, low = 0, high = 0, step = stroke * 3 / 2;
#define ASIDE(p) ((p).x - s0.x - (tip.x - s0.x) * (s0.y - (p).y) / (s0.y - tip.y))
    if (s0.y - tip.y < 1) return 0;
    for (i = 0; i + step <= far; i += step) {
        spot p = band(r, i, i + step);
        if (p.n && fabs(ASIDE(p)) > m) { m = fabs(ASIDE(p)); side = ASIDE(p) > 0 ? 1 : -1; }
    }
    /* its middle's height: that of what lies furthest aside, all of it */
    for (i = 0; i + step <= far; i += step) {
        spot p = band(r, i, i + step);
        if (p.n && side * ASIDE(p) > .9 * m) { cy += p.y; k++; }
    }
    if (!k) return 0;
    cy /= k; R = m;
    if (R < 1.1 * stroke || R > 2.6 * stroke) return 0;
    if (s0.y - cy < R + .4 * stroke || cy - tip.y < R + stroke) return 0;       /* a straight end below, and one above with the head */
    for (i = 0; i + step <= far; i += step) {
        spot p = band(r, i, i + step);
        double a = p.n ? side * ASIDE(p) : 0, d;
        if (!p.n) continue;
        if (a < -.45 * stroke) return 0;                                        /* the other side */
        if (fabs(p.y - cy) > R + .5 * stroke) { if (a > .6 * stroke) return 0; continue; }
        if (fabs(p.y - cy) > R - .5 * stroke) continue;                         /* where line and ring meet */
        d = sqrt(a * a + (p.y - cy) * (p.y - cy));
        if (fabs(d - R) > .4 * stroke) return 0;
        if (p.y > cy) low++; else high++;
        n++;
    }
#undef ASIDE
    /* nothing lies farther from the middle than the ring's outer edge: a step's corners do (.80 of
     * the line's width beyond R and more, the ring .71 and less) */
    s0.x += (tip.x - s0.x) * (s0.y - cy) / (s0.y - tip.y);
    EACH_INK(r, k, i) {
        double x = r->px[i] - s0.x, y = r->py[i] - cy;
        if (fabs(y) <= R && sqrt(x * x + y * y) > R + .76 * stroke) return 0;
    }
    return n >= 3 && low && high;
}

/* That small roundabout, its arrow's end where the way ends: a small one's bend can pass for an open head's middle. */
static int small_ring(wn_reader *r, int far, int stroke, int h, spot s0) {
    int at = 0, widest = widest_part(r, far, stroke, &at);
    spot tip = band(r, far - 4, far), head = band(r, at - 2, at + 3);
    if (widest < 2 * stroke * 145 / 100 || far - at < stroke * 3 * 6 / 10) return 0;
    return fabs(tip.x - s0.x) <= .12 * h && fabs(heading(tip.x - head.x, tip.y - head.y)) <= 20 && half_ring(r, far, stroke, s0, tip);
}

/* A roundabout of which only the bright way through shows, the ring white on white: the way in and the way out both point
 * at the ring's middle, and in between the way keeps one distance from there and bulges away from it. A turn's bow bulges
 * towards that point, its corner is that point. ang: the head's. Returns 1 and the way out's direction. */
#define BANDS 64
static int round_way(const wn_reader *r, int far, int stroke, spot s0, spot tip, double ang, int *out) {
    spot p[BANDS];
    double best = .4 * stroke, bx = 0, by = 0, br = 0;
    int i, k, n = 0, step = stroke * 3 / 2, cy;
    for (i = 0; i + step <= far && n < BANDS; i += step) { p[n] = band(r, i, i + step); if (p[n].n) n++; }
    if (n < 4 || n == BANDS || s0.y - tip.y < 2 * stroke) return 0;
    for (cy = (int)(tip.y - stroke / 2); cy < s0.y - 1.4 * stroke; cy++) {
        double dx = tip.x - s0.x, dy = tip.y - cy, len = sqrt(dx * dx + dy * dy), R = 0, d[BANDS], worst = 0, from = 360, to = 0, off, mx, my;
        int m = 0, a = 0, b = 0;
        if (len < 1) continue;
        dx /= len; dy /= len;
        off = fabs(heading(dx, dy) - ang);
        if (fabs(dx) < .4 || (off > 180 ? 360 - off : off) > 25) continue;
        for (i = 0; i < n; i++) {
            double x = p[i].x - s0.x, y = p[i].y - cy, turn;
            if (y > 0 && fabs(x) < .5 * stroke) continue;                       /* the way in, the way out */
            if (x * dx + y * dy > 0 && fabs(x * dy - y * dx) < .5 * stroke) continue;
            if (!m) a = i;
            b = i;
            R += d[m++] = sqrt(x * x + y * y);
            turn = fabs(heading(x, y));
            if (turn < from) from = turn;
            if (turn > to) to = turn;
        }
        if (m < 3 || to - from < 30) continue;
        R /= m;
        if (R < 1.4 * stroke || R > 2.6 * stroke || len < R + 1.5 * stroke) continue;
        for (i = 0; i < m; i++) if (fabs(d[i] - R) > worst) worst = fabs(d[i] - R);
        mx = (p[a].x + p[b].x) / 2 - s0.x; my = (p[a].y + p[b].y) / 2 - cy;
        if (d[m / 2] < sqrt(mx * mx + my * my) + .1 * stroke) continue;
        if (worst < best) { best = worst; bx = dx; by = dy; br = R; *out = cy; }
    }
    if (br == 0) return 0;
    EACH_INK(r, k, i) {                 /* none of it inside the ring */
        double x = r->px[i] - s0.x, y = r->py[i] - *out;
        if (sqrt(x * x + y * y) < br - .9 * stroke) return 0;
    }
    *out = (int)floor(heading(bx, by) + .5);
    return 1;
}

/* The way back through a roundabout: the bright way begins on the ring itself, goes round most of it and leaves it along its
 * side straight down, the head lower than all else; the rest of the ring is dim. So the lowest end is the tip, and the way
 * is followed from the other one. Returns the exit's direction, 0 when it is not that. */
static int ring_back(wn_reader *r, int w, int fh, int H, const hole *o) {
    int i, k, at, from = 0, far, area = 0, stroke, widest, wide_at = 0, x;
    double mid, dx, dy, l;
    spot tip, head, foot, line;
    if (!r->inks) return 0;
    walk(r, w, fh, r->ink[r->inks - 1]);
    at = r->ink[r->inks - 1];
    EACH_INK(r, k, i) if (r->dist[i] > r->dist[from] || r->dist[from] < 0) from = i;
    if (from == at) return 0;
    far = walk(r, w, fh, from);
    EACH_INK(r, k, i) { if (r->dist[i] < 0) return 0; area++; }
    if (far < 9) return 0;
    stroke = 3 * area / far;
    if (stroke < 3 || far < stroke * 3 * 8 || road_round(r, w, fh, o, stroke) < ROAD) return 0;
    widest = widest_part(r, far, stroke, &wide_at);
    if (widest < 2 * stroke * 145 / 100 || far - wide_at < stroke * 3 * 6 / 10) return 0;
    tip = band(r, far - 4, far);
    head = band(r, wide_at - 2, wide_at + 3);
    foot = band(r, 0, stroke * 3 / 2);
    line = band(r, wide_at - stroke * 6, wide_at - stroke * 3);
    if (!line.n || fabs(heading(tip.x - head.x, tip.y - head.y)) < 165 || fabs(tip.x - line.x) > .5 * stroke) return 0;
    mid = o->r + stroke * .5;                   /* the ring's own line lies there */
    if (tip.y < o->y + mid + 1.5 * stroke || fabs(fabs(line.x - o->x) - mid) > .5 * stroke) return 0;
    dx = foot.x - o->x; dy = foot.y - o->y; l = sqrt(dx * dx + dy * dy);
    /* it begins in the ring's lower half, away from the exit */
    if (fabs(l - mid) > .6 * stroke || dy < .2 * mid || dx * (line.x - o->x) > .1 * mid * mid) return 0;
    /* and is on the ring for as long as it lies above the ring's middle */
    EACH_INK(r, k, i) {
        l = sqrt((r->px[i] - o->x) * (r->px[i] - o->x) + (r->py[i] - o->y) * (r->py[i] - o->y));
        if (r->py[i] < o->y && (l < o->r - 1.5 || l > o->r + 1.5 * stroke + 1)) return 0;
        if (r->py[i] > o->y + mid + stroke && fabs(r->px[i] - tip.x) > 2.6 * stroke) return 0;
    }
    /* all of the upper half: a street that bends back has no ring there */
    for (k = -5; k <= 5; k++) {
        x = (int)(o->x + mid * sin(k * PI / 12) + .5);
        i = (int)(o->y - mid * cos(k * PI / 12) + .5);
        if (x < 0 || i < 0 || x >= w || i >= fh || !r->im[i * w + x]) return 0;
    }
    if (2 * mid < .5 * H || 2 * mid > 2.2 * H) return 0;        /* about as high as the digits; a letter's bow or an app's sign is not */
    return tip.x < o->x ? -180 : 180;
}

/* The turn from r->im (the bright shape) and r->low (with the dim roads). */
static wn_status read_turn(wn_reader *r, int w, int fh, int top, int bottom, int H, wn_reading *out) {
    int h = bottom - top + 1;           /* the bright shape's height; fh is the frame's */
    int x, y, i, k, at = -1, far, open, stroke = 0, widest = 0, wide_at = 0, best = 1 << 20, a;
    spot tip = { 0, 0, 0 }, head = { 0, 0, 0 }, s0, s1;
    double ang, off, out_by;
    hole o = holes(r, w, fh, H);
    int ring = o.round || o.count;      /* then it is no U-turn, whatever its arrow looks like */

    if (o.round && (a = ring_back(r, w, fh, H, &o)) != 0) { out->turn = WN_ROUNDABOUT; out->angle = a; return WN_OK; }

    /* the way in: the lowest end; its width a little above it is the line's */
    for (y = bottom; y >= bottom - h / 10 && y >= 0; y--)
        for (x = 0; x < w; x++) {
            int x2 = x, yy = y - h / 12, xm, l, rr;
            if (!r->im[y * w + x]) continue;
            while (x2 + 1 < w && r->im[y * w + x2 + 1]) x2++;
            xm = (x + x2) / 2;
            if (yy >= 0 && r->im[yy * w + xm]) {
                for (l = xm; l > 0 && r->im[yy * w + l - 1]; l--) ;
                for (rr = xm; rr + 1 < w && r->im[yy * w + rr + 1]; rr++) ;
                if (rr - l + 1 < best) { best = rr - l + 1; at = y * w + xm; stroke = best; }
            }
            x = x2;
        }
    if (at < 0) return odd(out, "no way in");
    if (stroke < 3 || stroke * 100 > h * 30) return odd(out, "way in too wide");
    far = walk(r, w, fh, at);
    if (far < h * 3 * 6 / 10) return odd(out, "way too short");
    /* it goes up from there */
    s0 = band(r, 0, stroke * 3);
    s1 = band(r, stroke * 3, stroke * 6);
    if (!s1.n || s0.y - s1.y < 0.6 * stroke || fabs(s1.x - s0.x) > 0.8 * (s0.y - s1.y)) return odd(out, "way in not upwards");
    if (o.round && road_round(r, w, fh, &o, stroke) < ROAD) return odd(out, "a hole without a road round it");
    if (o.round && (exit_head(r, far, stroke, &o, &head, &tip) || exit_mirror(r, w, fh, stroke, &o, s0.x, &head, &tip))) open = 2;
    else if (barbs(r, w, fh, far, stroke, &head, &tip)) open = 1;
    else open = !o.round && head_axis(r, w, fh, far, stroke, &head, &tip) ? 2 : 0;
    if (open && !ring && small_ring(r, far, stroke, h, s0)) { out->turn = WN_ROUNDABOUT; out->angle = 0; return WN_OK; }
    /* the head: where the shape is widest in the last part of the way */
    if (!open) widest = widest_part(r, far, stroke, &wide_at);     /* a slanted front counts more than its width */
    if (!open) {
        if (widest < 2 * stroke * 145 / 100) return !ring && hook(r, w, fh, out) ? WN_OK : odd(out, "no arrow head");
        if (far - wide_at < stroke * 3 * 6 / 10) return odd(out, "blunt end");
        tip = band(r, far - 4, far);
        head = band(r, wide_at - 2, wide_at + 3);
        /* the head goes on where its line went: half of an open head does not */
        s1 = band(r, wide_at - stroke * 9, wide_at - stroke * 6);
        if (s1.n) {
            /* a barb can be as far a walk as the tip: the tip is what reaches furthest the way the line goes */
            spot t = foremost(r, wide_at, head.x - s1.x, head.y - s1.y);
            t = foremost(r, wide_at, t.x - head.x, t.y - head.y);
            off = lopsided(r, t, head);
            /* a small one's slices are less even: then it is the tip if it lies on the line and the other one does not */
            if (off < lopsided(r, tip, head) && (off < .22 * stroke || (off < .35 * stroke && turned(s1, head, t) < 25 && turned(s1, head, tip) > 50))) tip = t;
            if (turned(s1, head, tip) > 50) return !ring && hook(r, w, fh, out) ? WN_OK : odd(out, "head beside its line");
        }
    }
    ang = heading(tip.x - head.x, tip.y - head.y);
    a = 0;
    EACH_INK(r, k, i) if (r->dist[i] < 0) a++;
    if (a * 12 > w * h) return odd(out, "more than one shape");

    if (!o.round && !o.count) {
        /* the way in and the way out both point at the middle of a ring */
        hole q = { 0, 0, 0, 0, 0, 0 };
        int share = open_ring(r, w, fh, H, &q);
        double ex = heading(tip.x - q.x, tip.y - q.y) - ang;
        while (ex > 180) ex -= 360;
        while (ex < -180) ex += 360;
        /* open rings are seen in 81 percent of the directions, the bend of a slanted or square arrow in 56 to 68 */
        if (share >= 75 && fabs(ex) < 35 && s0.y > q.y + q.r && fabs(s0.x - q.x) < .6 * q.r) { o = q; o.round = 1; }
    }
    if (!o.round && !o.count && round_way(r, far, stroke, s0, tip, ang, &a)) {
        out->turn = WN_ROUNDABOUT;
        out->angle = a;
        return WN_OK;
    }
    if (o.round) {
        double tx = tip.x - o.x, ty = tip.y - o.y;
        if (sqrt(tx * tx + ty * ty) < o.r + 1.8 * stroke) return odd(out, "exit inside the roundabout");
        /* its arrow points away from the middle; a barb taken for the tip does not */
        off = fabs(heading(tx, ty) - ang);
        if ((off > 180 ? 360 - off : off) > 40) return odd(out, "exit not away from the roundabout");
        /* a real one lies straight above its way in; noise can close the gap between an exit's arrow and the dim road */
        if (s0.y < o.y + o.r || fabs(s0.x - o.x) > 0.3 * o.r) return odd(out, "way in beside the roundabout");
        if (ring_line(r, w, fh, &o, stroke) * 10 > 14 * stroke + 3) return odd(out, "a pin, no roundabout");
        /* 1 to 1.6 in all pictures, the chequered flag 3 */
        if (r->inks > 2.2 * stroke * 2 * PI * (o.r + stroke / 2.)) return odd(out, "too solid for a roundabout");
        out->turn = WN_ROUNDABOUT;
        out->angle = (int)floor(heading(tx, ty) + 0.5);
        return WN_OK;
    }
    /* a line and its head have up to 1.9 times the ink of the line alone; a car, a badge and the like are solid */
    if (r->inks * 30 > far * stroke * 21) return odd(out, "too solid for an arrow");
    /* a fork's arrow can shut in a corner with the dim road beside it: .03 to .08, a ring's hole has .3 and more */
    {
        int most, least;
        evenness(r, stroke, tip, &most, &least);
        TRACE(14, most); TRACE(15, least);
        r->fat = most > 260;
        if (r->fat || least < 50) return odd(out, "a line of uneven width");
    }
    if (o.count && !(o.area * 8 < H * H && o.area * 20 < h * h && open && fabs(ang) > 25 && fabs(ang) < 70))
        return odd(out, "a hole, but no roundabout");
    off = (tip.x - s0.x) / h;
    out->angle = (int)floor(ang + 0.5);
    a = out->angle < 0 ? -out->angle : out->angle;
    if (a <= 20) {
        /* roads that meet: a second foot as low as the one the way was followed from */
        for (x = 0; x < w; x++)
            if (r->im[(bottom - h / 20) * w + x] && fabs(x - s0.x) > 2.5 * stroke) return odd(out, "two ways in");
        /* a fork's head points up; one that slants is a slight turn, as beyond 20 degrees */
        if (off > 0.22) out->turn = ang > 10 ? WN_SLIGHT_RIGHT : WN_KEEP_RIGHT;
        else if (off < -0.22) out->turn = ang < -10 ? WN_SLIGHT_LEFT : WN_KEEP_LEFT;
        else if (off > 0.12 || off < -0.12) return odd(out, "between straight on and keep");
        else {
            double bow = 0;             /* the line's width is 1: .33 and less, a roundabout's half ring 1.9 and more */
            for (i = stroke * 3; i < far; i += stroke * 3) {
                spot p = band(r, i, i + stroke * 3);
                double t = p.n && s0.y - tip.y > 1 ? fabs(p.x - s0.x - (tip.x - s0.x) * (s0.y - p.y) / (s0.y - tip.y)) : 0;
                if (t > bow) bow = t;
            }
            if (bow > .8 * stroke) {
                /* a small roundabout whose dim half does not show on a see-through card: half a ring between two straight ends */
                if (!half_ring(r, far, stroke, s0, tip)) return odd(out, "straight on, but not a straight line");
                out->turn = WN_ROUNDABOUT;
                out->angle = 0;
                return WN_OK;
            }
            /* its head is at its tip, .5 of the height and less; of lights one above the other any can be the widest */
            if (head.y - tip.y > .6 * h) return odd(out, "a head far from its tip");
            out->turn = WN_STRAIGHT;
        }
        return WN_OK;
    }
    /* the head points where the shape went: no left arrow with its tip on the right */
    if (a < 150 && (ang > 0) != (off > 0)) return odd(out, "head against its way");
    /* the tip of a slight turn or a fork is no further aside than .55 of the height, a square one's at least that; a
     * square one measures 78..96 degrees, a slight one seldom over 45 */
    for (y = top; y < bottom && !r->im[y * w + (int)(s0.x + .5)]; y++) ;
    if (a >= 70 && a < 113 && y - top < .15 * h) return odd(out, "a flag on its pole");     /* a bend lies .26 and more below the head */
    if (fabs(off) > .9) return odd(out, "wider than an arrow");                       /* .82 and less */
    if (a < 45 && fabs(off) < .3) return odd(out, "a head above its foot");       /* .43 and more; a flag on a pole .05 */
    if (a >= 45 && a < 72 && fabs(off) >= .6) return odd(out, "between slight and square");
    /* the lanes' own arrows: a slight one's head measures 44..64 degrees, a square one's 76 and more */
    if (a >= (r->lane ? 68 : 62) && a < 78 && fabs(off) < .55) return odd(out, "between square and slight");
    /* the tip is the outermost point (.05 of the height in all pictures); beyond a barb taken for it there is the real one */
    /* a barb for the tip is no head's axis; a wide head of a sharp turn reaches a little farther */
    out_by = (a > 113 && lopsided(r, tip, head) < .15 * stroke ? .1 : .07) * h + (a > 113 ? .5 : 0);      /* half a pixel: a small icon is 45 high */
    if (open == 1 && a > 113) {         /* an open head's ends are known; one of a sharp turn's lies farther out */
        double end = fabs(tip.y - head.y) - fabs(tip.x - head.x) + .8 * stroke;
        if (end > out_by) out_by = end;
    }
    if (a < 158 && beyond(r, w, tip, s0) > out_by) return odd(out, "a barb for a tip");
    if (a < 70) out->turn = ang > 0 ? WN_SLIGHT_RIGHT : WN_SLIGHT_LEFT;
    else if (a < 113) out->turn = ang > 0 ? WN_RIGHT : WN_LEFT;
    else if (a < 158) out->turn = ang > 0 ? WN_SHARP_RIGHT : WN_SHARP_LEFT;
    else {
        if (off > -0.12 && off < 0.12) return odd(out, "turned back on itself");
        if (!one_top(r, w, fh, stroke, s0.x, tip.x)) return odd(out, "a U-turn without its bow");
        /* the line comes down into the head (161 degrees and more, however small); a sharp turn, its lower barb taken for
         * the tip, comes aslant (137) */
        s1 = band(r, wide_at - stroke * 6, wide_at - stroke * 3);
        if (!open && s1.n && fabs(heading(head.x - s1.x, head.y - s1.y)) < 150) return odd(out, "a U-turn's line aslant");
        out->turn = off > 0 ? WN_UTURN_RIGHT : WN_UTURN_LEFT;
    }
    return WN_OK;
}

/* --------------------------------------------------------------- lanes */

#define LANES 8
/* Near a junction Waze can put the lanes in place of the arrow: a row of arrows at the card's foot, mostly in a strip
 * of its own, the ones to take bright, the rest dim. The bright ones say the turn, if they all say the same and it is
 * not straight on (that one can be any of the ways ahead). Letters are all of one grey, so without a dim arrow beside
 * it there is no such row. c: where to look; H: a digit's height; ink: the grey of the card's writing. */
static int read_lanes(wn_reader *r, const wn_image *im, const wn_rect *c, int H, int ink, wn_reading *out) {
    int w = c->w, h = c->h, x, y, i, k, n, pass, bg, peak, dim = 0, lit = 0, arrows = 0, top = 0, bottom = -1, tall = 0, hist[256];
    int seen[LANES], light[LANES], id[LANES];
    blob *all, a[LANES];
    wn_reading rd, one;
    memset(&one, 0, sizeof(one));
    if (w < H * 4 || h < H) return 0;
    need(r, im, c->x, c->y, w, h, 1);
#define GREY(X, Y) abs(im->px[(size_t)(c->y + (Y)) * im->stride + c->x + (X)] - bg)
    memset(hist, 0, sizeof(hist));
    for (y = 0; y < h && y < H * 3 / 2; y++) for (x = 0; x < w; x++) hist[im->px[(size_t)(c->y + y) * im->stride + c->x + x]]++;
    for (i = bg = 0; i < 256; i++) if (hist[i] > hist[bg]) bg = i;
    peak = abs(ink - bg);               /* the strip may be of another grey than the card */
    if (peak < 48) return 0;
    /* the bright shapes, for the row's place; then all in that row. What runs into the edge is the map */
    for (pass = 0; pass < 2; pass++) {
        k = pass ? (peak / 20 < 7 ? 7 : peak / 20) : peak / 2;
        for (y = 0; y < h; y++) for (x = 0; x < w; x++)
            r->mask[(size_t)y * w + x] = (!pass || (y >= top && y <= bottom + 1)) && GREY(x, y) > k;
        n = label_mask(r, w, h, 1);
        if (n <= 0 || !(all = (blob *)malloc((size_t)(n + 1) * sizeof(blob)))) return 0;
        boxes(r, w, h, n, all);
        for (i = 1; i <= n; i++) {
            const blob *b = &all[i];
            int bh = b->y1 - b->y0 + 1, bw = b->x1 - b->x0 + 1;
            if (!b->x0 || b->x1 == w - 1 || !b->y0 || b->y1 == h - 1) continue;
            if (!pass) {
                if (bh * 100 < H * 65 || bh > H * 2 || bw > H * 2 || bw * 4 < bh || b->y1 <= bottom) continue;
                bottom = b->y1; tall = bh;
            } else if (bh * 100 < tall * 70) {
                if (bw > tall / 2) break;       /* less is a mark between two lanes */
            } else {
                if (bw > tall * 3 / 2 || bw * 4 < bh || arrows == LANES) break;
                id[arrows] = i; a[arrows++] = *b;
            }
        }
        free(all);
        if (i <= n || tall < 18) return 0;
        top = bottom - tall - tall / 8;
        if (top < 0) top = 0;
    }
    if (arrows < 2) return 0;
    paint(r, w, h);
    for (i = 0; i < arrows; i++) {              /* how bright: what a fifth of its pixels reach */
        memset(hist, 0, sizeof(hist));
        for (y = a[i].y0; y <= a[i].y1; y++) for (x = a[i].x0; x <= a[i].x1; x++)
            if (r->label[(size_t)y * w + x] == id[i]) hist[GREY(x, y)]++;
        for (k = 255, n = 0; k > 0 && (n += hist[k]) * 5 < a[i].area; k--) ;
        seen[i] = k;
        light[i] = k * 100 >= peak * 80;
        if (light[i]) lit++;
        else if (k * 100 > peak * 72) return 0;                                 /* neither */
    }
    if (!lit || lit == arrows) return 0;
    for (i = 0; i < arrows; i++) {
        /* a lane's arrow is some 30 pixels high: black and white only, its angle would be off by 20 degrees. The greys of
         * its edge know better, so it is drawn larger with them */
        int sw = a[i].x1 - a[i].x0 + 3, sh = a[i].y1 - a[i].y0 + 3, by = sh > sw ? sh : sw, fw, fh, first, last = 0;
        by = by * 2 <= ICON_MAX ? 2 : 1;
        fw = sw * by; fh = first = sh * by;
        if (fw > ICON_MAX || fh > ICON_MAX) return 0;
#define SEEN(X, Y) ((X) < 0 || (Y) < 0 || (X) >= sw || (Y) >= sh || r->label[(size_t)(a[i].y0 - 1 + (Y)) * w + a[i].x0 - 1 + (X)] != id[i] ? 0 \
                    : GREY(a[i].x0 - 1 + (X), a[i].y0 - 1 + (Y)))
        r->inks = 0;
        for (y = 0; y < fh; y++) for (x = 0; x < fw; x++) {
            int u = 2 * x + 1 + by, v = 2 * y + 1 + by, full = 2 * by, at = y * fw + x;      /* one pixel on, so never below 0 */
            int X = u / full - 1, Y = v / full - 1, p = u % full, q = v % full;
            r->px[at] = (short)x; r->py[at] = (short)y;
            r->im[at] = r->low[at] = ((SEEN(X, Y) * (full - p) + SEEN(X + 1, Y) * p) * (full - q)
                                    + (SEEN(X, Y + 1) * (full - p) + SEEN(X + 1, Y + 1) * p) * q) * 2 > seen[i] * full * full;
            if (r->im[at]) { r->ink[r->inks++] = at; if (y < first) first = y; if (y > last) last = y; }
        }
#undef SEEN
        memset(&rd, 0, sizeof(rd));
        r->lane = 1;
        k = read_turn(r, fw, fh, first, last, (last - first + 1) / 2, &rd) == WN_OK;
        r->lane = 0;
        if (!light[i]) { dim += k; continue; }
        if (!k || rd.turn == WN_STRAIGHT || rd.turn == WN_ROUNDABOUT || (one.turn && rd.turn != one.turn)) return 0;
        one.turn = rd.turn; one.angle = rd.angle;
        one.icon.x = c->x + a[i].x0; one.icon.y = c->y + a[i].y0;
        one.icon.w = a[i].x1 - a[i].x0 + 1; one.icon.h = a[i].y1 - a[i].y0 + 1;
    }
#undef GREY
    if (!dim) return 0;
    out->turn = one.turn; out->angle = one.angle; out->icon = one.icon; out->why[0] = 0;
    if (c->y + bottom >= out->card.y + out->card.h) out->card.h = c->y + bottom + 1 - out->card.y;
    return 1;
}

/* Is the shape in the box shut in by something dimmer, as the "!" of a warning sign is? Of the pixels three beside the
 * box, more than half are ink then; the dim roads cross it here and there only. */
static int in_a_sign(const wn_reader *r, int w, int fh, int x0, int y0, int x1, int y1) {
    int x, y, on = 0, all = 0;
    x0 -= 3; y0 -= 3; x1 += 3; y1 += 3;
    for (y = y0 < 0 ? 0 : y0; y <= y1 && y < fh; y++)
        for (x = x0; x <= x1; x += y == y0 || y == y1 ? 1 : x1 - x0)
            if (x >= 0 && x < w) { all++; on += r->low[y * w + x] != 0; }
    return on * 2 > all;
}

#define BARE (-1)               /* read_card()'s round: a box around the writing, no card with an outline */
#define FLAG (-2)          /* and this: a box for the flag alone */

/* read_turn(), or what it said when the very same icon was there last. */
static wn_status turn_of(wn_reader *r, int w, int fh, int top, int bottom, int H, int slot, wn_reading *out) {
    size_t n = (size_t)w * fh;
    wn_status st;
    if (r->known[slot].w == w && r->known[slot].h == fh && r->known[slot].H == H
        && !memcmp(r->known[slot].im, r->im, n) && !memcmp(r->known[slot].low, r->low, n)) {
        out->turn = r->known[slot].turn; out->angle = r->known[slot].angle; r->fat = r->known[slot].fat;
        memcpy(out->why, r->known[slot].why, sizeof(out->why));
        return r->known[slot].status;
    }
    r->known[slot].w = w; r->known[slot].h = fh; r->known[slot].H = H;
    memcpy(r->known[slot].im, r->im, n); memcpy(r->known[slot].low, r->low, n);     /* read_turn() writes to r->low */
    r->fat = 0;
    st = read_turn(r, w, fh, top, bottom, H, out);
    r->known[slot].fat = r->fat;
    r->known[slot].status = st; r->known[slot].turn = out->turn; r->known[slot].angle = out->angle;
    memcpy(r->known[slot].why, out->why, sizeof(out->why));
    return st;
}

/* ---------------------------------------------------------------- a card */

/* square: c is a piece of the picture around the writing, no card with round corners */
/* What sticks into the box from outside is no icon: at its left side where the box has no outline of its own (the app's
 * sign, the map beside a white card), and the map in a card's rounder corner. */
static int from_outside(const blob *b, const blob *line, int h, int H, int open_box) {
    if (line->x0 - b->x1 > H * 4) return 1;             /* a message's sign, left of the arrow */
    if (b->x0 > 4) return 0;
    return open_box || ((b->y0 == 0 || b->y1 == h - 1) && b->y1 - b->y0 + 1 < H);
}

/* The app's sign in a message, a full square: a narrow arrow stands close beside it, between the sign and the line. */
static int past_sign(const blob *b, int k, int sign, const blob *line, int H) {
    const blob *q = &b[sign];
    int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1, j, best = -1;
    if (w * 10 < h * 9 || h * 10 < w * 9 || q->area * 10 < w * h * 7) return -1;
    for (j = 0; j < k; j++)
        if (b[j].x0 > q->x1 + 2 && beside(&b[j], line, H, 0) && (b[j].y1 - b[j].y0 + 1) * 10 >= H * 14 && (best < 0 || b[j].area > b[best].area)) best = j;
    return best;
}

/* By day the flag has no dark rim: its fields are shapes of their own, three across, in slanted rows. One field down is
 * nearly always the other colour, one field aside mostly. The pin over its lower right quarter is left out. */
static int fields(const uint8_t *im, int w) {
    int x, y, d, ink = 0, all = 0;
    double mid = (w - 1) / 2., R = .92 * w / 2;
#define ON_FLAG(x, y) (((x) - mid) * ((x) - mid) + ((y) - mid) * ((y) - mid) < R * R && !((x) > .6 * w && (y) > .5 * w))
    for (y = 0; y < w; y++) for (x = 0; x < w; x++) if (ON_FLAG(x, y)) { all++; ink += im[y * w + x] != 0; }
    if (ink * 100 < all * 30 || ink * 100 > all * 60) return 0;
    for (d = w * 29 / 100; d <= w * 38 / 100; d++) {
        int h = 0, nh = 0, v = 0, nv = 0;
        for (y = 0; y < w; y++) for (x = 0; x < w; x++) {
            if (!ON_FLAG(x, y)) continue;
            if (x + d < w && ON_FLAG(x + d, y)) { nh++; h += im[y * w + x] != im[y * w + x + d]; }
            if (y + d < w && ON_FLAG(x, y + d)) { nv++; v += im[y * w + x] != im[(y + d) * w + x]; }
        }
        if (nh && nv && v * 100 >= nv * 88 && h * 100 >= nh * 56) return 1;
    }
#undef ON_FLAG
    return 0;
}

/* The chequered flag in several shapes: beside the line, or (middle) higher than it in the middle of the card, as on the last
 * metres. All that stands there is taken together. b: the k shapes to look at. */
static int flag(wn_reader *r, const wn_rect *c, const blob *b, int k, const blob *line, int H, int middle, wn_reading *out) {
    int j, x, y, x0 = c->w, y0 = c->h, x1 = -1, y1 = -1, w, h, n = 0;
    for (j = 0; j < k; j++) {
        if (middle ? b[j].y1 >= line->y0 || b[j].x0 <= line->x1 || (middle == 1 && abs(b[j].x0 + b[j].x1 - c->w) > 3 * H)
                   : !beside(&b[j], line, H, 0) || line->x0 - b[j].x1 > H * 4) continue;
        n++;
        if (b[j].x0 < x0) x0 = b[j].x0;
        if (b[j].x1 > x1) x1 = b[j].x1;
        if (b[j].y0 < y0) y0 = b[j].y0;
        if (b[j].y1 > y1) y1 = b[j].y1;
    }
    w = x1 - x0 + 1; h = y1 - y0 + 1;
    if (n < 2 || h < w * 9 / 10 || h > w * 4 / 3 || w * 10 < H * 14 || w * 10 > H * 35 || w > ICON_MAX) return 0;
    /* a square: the pin's foot and its shadow reach below the disc */
    for (y = 0; y < w; y++) for (x = 0; x < w; x++) r->im[y * w + x] = y0 + y < c->h && r->mask[(size_t)(y0 + y) * c->w + x0 + x] != 0;
    if (!fields(r->im, w)) return 0;
    out->icon.x = c->x + x0; out->icon.y = c->y + y0; out->icon.w = w; out->icon.h = w;
    out->turn = WN_ARRIVE; out->angle = 0; out->why[0] = 0;
    return 1;
}

static wn_status read_card(wn_reader *r, const wn_image *im, const wn_rect *c, int light, int round, wn_reading *out) {
    sheet s;
    int hist[256], x, y, i, n, level, seen, total = 0, main_i = -1;
    blob *all, b[MAX_BLOBS], line, read, ic;
    wn_status st = WN_NO_TEXT;
    int above, sign_x = -1, bare = round == BARE, only = round == FLAG;

    if (bare || only) round = 0;
    memset(&read, 0, sizeof(read));
    s.im = im; s.card = *c;
    need(r, im, c->x, c->y, c->w, c->h, 1);
    out->card = *c;
    /* inside of the card per row; the corners show the map */
    memset(hist, 0, sizeof(hist));
    for (y = 0; y < c->h; y++) {
        const uint8_t *p = im->px + (size_t)(c->y + y) * im->stride + c->x;
        int e = y < c->h - 1 - y ? y : c->h - 1 - y, l = 0;
        if (e < round) l = round - (int)sqrt((double)round * round - (double)(round - e) * (round - e));
        r->left[y] = l + 3; r->right[y] = c->w - 4 - l;
        for (x = r->left[y]; x <= r->right[y]; x++) { hist[p[x]]++; total++; }
    }
    if (total < 100) return WN_NO_CARD;
    for (i = 0, level = 0; i < 256; i++) if (hist[i] > hist[level]) level = i;
    /* glass over a bright road is of many greys, each of fewer pixels than the writing's one white: then nine neighbours count
     * together. A white card stays white */
    if (light == EVEN && level > 250) {
        int sum = 0, most = 0, at = level;
        for (i = 0; i < 256; i++) {
            sum += hist[i] - (i >= 9 ? hist[i - 9] : 0);
            if (sum > most) { most = sum; at = i; }
        }
        for (i = at >= 8 ? at - 8 : 0, level = i; i <= at; i++) if (hist[i] > hist[level]) level = i;
    }
    s.bg = level;
    out->light = light == EVEN ? level > 127 : light;
    /* the ink's level: the strongest contrast that at least 0.4 % of the card has */
    for (i = 255, seen = 0; i > 0; i--) {
        if (level + i < 256) seen += hist[level + i];
        if (level - i >= 0) seen += hist[level - i];
        if (seen * 250 >= total) break;
    }
    s.peak = i;
    for (i = s.peak / 2, s.dark = 0; i < 256; i++) s.dark += (level - i >= 0 ? hist[level - i] : 0) - (level + i < 256 ? hist[level + i] : 0);
    s.dark = s.dark > 0;
    if (s.peak < 48) return WN_NO_TEXT;                 /* a dimmed picture; what follows goes by the peak */
    for (i = 0; i < 256; i++) { int v = abs(i - s.bg) * 255 / s.peak; s.ink[i] = (uint8_t)(v > 255 ? 255 : v); }

    all = NULL;
    for (i = 0; i < 4 && st != WN_OK && st != WN_ODD_ICON; i++) {
        int thr = s.peak * (i == 0 ? 50 : i == 1 ? 64 : i == 2 ? 80 : 40) / 100, k, m = 0;
        uint8_t over[256];
        for (k = 0; k < 256; k++) over[k] = abs(k - s.bg) > thr;
        for (y = 0; y < c->h; y++) {
            uint8_t *q = r->mask + (size_t)y * c->w;
            const uint8_t *p = im->px + (size_t)(c->y + y) * im->stride + c->x;
            int a = r->left[y] < c->w ? r->left[y] : c->w, z = r->right[y] + 1 > a ? r->right[y] + 1 : a;
            memset(q, 0, (size_t)a);
            for (x = a; x < z; x++) q[x] = over[p[x]];
            memset(q + z, 0, (size_t)(c->w - z));
        }
        n = label_mask(r, c->w, c->h, 1);
        free(all);
        if (n <= 0 || !(all = (blob *)malloc((size_t)(n + 1) * sizeof(blob)))) return WN_NO_TEXT;
        boxes(r, c->w, c->h, n, all);
        for (k = 1; k <= n; k++) if (all[k].area >= 6) { if (m < MAX_BLOBS) b[m] = all[k]; m++; }
        if (m > MAX_BLOBS) continue;                    /* a picture, no card */
        qsort(b, (size_t)m, sizeof(blob), by_x);
        for (k = 0; k < m; k++) {
            int H = b[k].y1 - b[k].y0 + 1, W = b[k].x1 - b[k].x0 + 1, j, mid;
            if (H < 13 || H * 100 > c->h * 60 || W > H) continue;
            /* the first of its line: only the icon, larger, may stand before it */
            for (j = 0, mid = 0; j < k; j++) {
                int hj = b[j].y1 - b[j].y0 + 1;
                if (abs(b[j].y1 - b[k].y1) * 100 <= H * 12 && hj * 10 < H * 12 && b[k].x0 - b[j].x1 < H * 13 / 10) mid = 1;
            }
            if (mid) continue;
            if (!read_line(&s, b, m, k, out, &line)) continue;
            read = line;
            if (flag(r, c, b, k, &line, H, 0, out) || flag(r, c, b, m, &line, H, only ? 2 : 1, out)) { st = WN_OK; break; }
            if (only) { st = WN_NO_ICON; continue; }
            /* the icon: the largest shape left of it, about in the line's height; without one, above it */
            st = WN_NO_ICON;
            main_i = -1;
            for (above = 0; above < 2 && main_i < 0; above++) {
                j = ring_number(&s, b, above ? m : k, &line, H, above);
                if (j) break;
                for (j = 0; j < (above ? m : k); j++)
                    if (beside(&b[j], &line, H, above) && !from_outside(&b[j], &line, c->h, H, bare || (light == 1 && !round)) && (main_i < 0 || b[j].area > b[main_i].area)) main_i = j;
                j = 0;
            }
            if (j) {
                st = WN_ODD_ICON;
                if (j > 0) { out->turn = WN_EXIT_NUMBER; out->angle = j; st = WN_OK; }
                else snprintf(out->why, sizeof(out->why), "roundabout, its number not readable");
                break;
            }
            above--;
            if (main_i < 0) continue;
            sign_x = -1;
            if (!above && (j = past_sign(b, k, main_i, &line, H)) >= 0) { sign_x = b[main_i].x1; main_i = j; }
            ic = b[main_i];
            if (ic.y1 - ic.y0 + 1 < H * 7 / 10 || ic.y1 - ic.y0 + 1 > H * 7 / 2 || ic.x1 - ic.x0 + 1 > H * 7 / 2
                || line.x0 - ic.x1 > H * 4) continue;
            /* above the line an icon is larger than writing, and alone */
            if (above && ic.y1 - ic.y0 + 1 < H * 5 / 4) continue;
            for (j = 0, seen = 0; j < (above ? m : k); j++)
                if (j != main_i && b[j].x0 > sign_x && beside(&b[j], &line, H, above) && !from_outside(&b[j], &line, c->h, H, bare || (light == 1 && !round))
                    /* but a sliver of the map along the card's edge */
                    && !((b[j].y0 == 0 || b[j].y1 == c->h - 1) && (b[j].y1 - b[j].y0 + 1) * 5 <= H)) seen += b[j].area;
            /* the shape alone, one pixel of room around it, and with the dim roads */
            {
                int bw, bh, faint, low, near = s.bg, dark = 0, id = 0, x0 = ic.x0 - H, y0 = ic.y0 - H * 3 / 2, x1 = ic.x1 + H, y1 = ic.y1 + H / 2;
                wn_status t;
                if (x0 < sign_x + 3) x0 = sign_x + 3;
                if (x0 < 0) x0 = 0;
                if (y0 < 0) y0 = 0;
                if (above) { if (y1 >= line.y0) y1 = line.y0 - 1; if (x1 >= c->w) x1 = c->w - 1; }
                else if (x1 >= line.x0) x1 = line.x0 - 1;
                if (y1 >= c->h) y1 = c->h - 1;
                paint(r, c->w, c->h);
                for (x = ic.x0; x <= ic.x1 && !id; x++) id = r->label[ic.y1 * c->w + x];
                /* its label: the lowest row may hold another shape's pixel, so compare boxes */
                for (j = 1; j <= n; j++) if (!memcmp(&all[j], &ic, sizeof(ic))) id = j;
                /* a shape that runs into the card's edge is cut off */
                for (y = ic.y0, j = ic.y0 == 0 || ic.y1 == c->h - 1; y <= ic.y1 && !j; y++)
                    j = r->label[(size_t)y * c->w + (r->left[y] < 0 ? 0 : r->left[y])] == id;
                if (j) continue;
                bw = x1 - x0 + 1; bh = y1 - y0 + 1;
                if (bw > ICON_MAX || bh > ICON_MAX) continue;
                bw = ic.x1 - ic.x0 + 1; bh = ic.y1 - ic.y0 + 1;
                out->icon.x = c->x + ic.x0; out->icon.y = c->y + ic.y0; out->icon.w = bw; out->icon.h = bh;
                /* the dim roads may reach beyond the bright shape: holes are looked for in the wider picture,
                 * so bring the bright shape into the same frame */
                /* the dim roads are very faint on some cards: a second look, if the first saw no roundabout */
                for (faint = 0, t = WN_ODD_ICON; faint < 2; faint++) {
                    wn_reading was = *out;
                    wn_status before = t;
                    int fw = x1 - x0 + 1, fh = y1 - y0 + 1, sign, k_ink;
                    low = s.peak * (faint ? 3 : 14) / 100;
                    /* the ground of a message, or of glass with the route under it, is uneven: what counts for the dim
                     * roads is the one beside the arrow, and a road lies between that and the ink, never on the far side */
                    if (!faint) {
                        int tone[256], half = 0, n_ink = 0;
                        long ink = 0;
                        memset(tone, 0, sizeof(tone));
                        for (y = y0; y <= y1; y++) for (x = x0; x <= x1; x++) {
                            int l = r->label[(size_t)y * c->w + x], v = im->px[(size_t)(c->y + y) * im->stride + c->x + x];
                            if (!l) { tone[v]++; half++; } else if (l == id) { ink += v; n_ink++; }
                        }
                        if (bare || light) for (half /= 2, near = 0; near < 255 && (half -= tone[near]) > 0; near++) ;
                        dark = ink < (long)near * n_ink;
                    }
                    r->inks = 0;
                    for (y = 0; y < fh; y++)
                        for (x = 0; x < fw; x++) {
                            int X = x0 + x, Y = y0 + y, at = y * fw + x;
                            if ((r->im[at] = r->label[(size_t)Y * c->w + X] == id)) r->ink[r->inks++] = at;
                            r->low[at] = X >= r->left[Y] && X <= r->right[Y]
                                && (dark ? near - im->px[(size_t)(c->y + Y) * im->stride + c->x + X] : im->px[(size_t)(c->y + Y) * im->stride + c->x + X] - near) > low;
                            r->px[at] = (short)x; r->py[at] = (short)y;
                        }
                    out->why[0] = 0;
                    sign = !faint && in_a_sign(r, fw, fh, ic.x0 - x0, ic.y0 - y0, ic.x1 - x0, ic.y1 - y0);
                    if (chequered(r->im, fw, ic.x0 - x0, ic.y0 - y0, ic.x1 - x0, ic.y1 - y0)) { out->turn = WN_ARRIVE; out->angle = 0; t = WN_OK; }
                    else {
                        t = seen * 8 > ic.area ? odd(out, "more than one shape") : turn_of(r, fw, fh, ic.y0 - y0, ic.y1 - y0, H, faint, out);
                        /* the road not to take may fade into the arrow, its foot as dark as that: once more with the full ink alone */
                        if (t != WN_OK && !faint && seen * 8 <= ic.area && r->fat) {
                            for (j = 0, k_ink = 0; j < r->inks; j++) {
                                int q = r->ink[j];
                                if (contrast(&s, x0 + q % fw, y0 + q / fw) * 4 >= s.peak * 3) r->ink[k_ink++] = q; else r->im[q] = 0;
                            }
                            r->inks = k_ink;
                            memcpy(r->low, r->known[0].low, (size_t)fw * fh);
                            out->why[0] = 0;
                            t = turn_of(r, fw, fh, ic.y0 - y0, ic.y1 - y0, H, 2, out);
                        }
                    }
                    /* an arrow is drawn in the writing's ink all over (.60 of it and more, its edges aside); of a grey car
                     * with black wheels .26 is */
                    if (t == WN_OK) {
                        int full = 0, whole = 0;
                        for (y = ic.y0; y <= ic.y1; y++) for (x = ic.x0; x <= ic.x1; x++)
                            if (r->label[(size_t)y * c->w + x] == id) { whole++; full += contrast(&s, x, y) * 4 >= s.peak * 3; }
                        if (full * 100 < whole * 45) { t = odd(out, "too pale for an arrow"); break; }
                    }
                    /* an arrow is 1.7 times as high as the digits or more, only of a roundabout less may be bright */
                    if (t == WN_OK && out->turn != WN_ROUNDABOUT && (sign || bh * 10 < H * 14)) {
                        t = odd(out, sign ? "a sign, no arrow" : "too small for an arrow");
                        break;
                    }
                    if (faint && (t != WN_OK || out->turn != WN_ROUNDABOUT)) { *out = was; t = before; }
                    if (t == WN_OK && (out->turn == WN_ROUNDABOUT || out->turn == WN_ARRIVE)) break;
                }
                if (t == WN_OK || st != WN_ODD_ICON) st = t;
                if (st == WN_OK) break;
            }
        }
    }
    free(all);
    if (st == WN_NO_ICON && !bare && !only) {
        wn_rect in = *c, under = *c;
        int H = read.y1 - read.y0 + 1, ink = s.dark ? s.bg - s.peak : s.bg + s.peak;
        in.x += round / 4 + 3; in.w -= round / 2 + 6; in.y += read.y1 + H / 4; in.h -= read.y1 + H / 4 + 2;
        under.y += c->h + 3; under.h = H * 5 / 2;
        if (light == 1 && !round) { under.y = c->y + read.y1 + H / 4; under.h = H * 9 / 2; }    /* find_white()'s box */
        if (under.y + under.h > im->h) under.h = im->h - under.y;
        if (read_lanes(r, im, &under, H, ink, out) || read_lanes(r, im, &in, H, ink, out)) st = WN_OK;
    }
    return st;
}

/* A white card on a white road or beside white land has no outline to find. Then its writing leads: a digit with
 * white around it. Gives the light box around the first such digit of each line; of one size, that is. flag: the box for a
 * flag above and right of the line. */
static int find_white(wn_reader *r, const wn_image *im, wn_rect *out, wn_rect *flag, int max) {
    int w = im->w, h = im->h, x, y, n, i, k, found = 0, size[MAX_CARDS];
    blob *all;
    if (!r->half) { need(r, im, 0, 0, w, h, 2); r->half = 1; r->white = 0; }
    for (i = 0, y = 0; y < h; y += 2) for (x = 0; x < w; x += 2) i += im->px[(size_t)y * im->stride + x] >= 250;
    if (i < 1000) return 0;             /* no white of a card's size; a small map lies in a dark cockpit by day as well */
    need(r, im, 0, 0, w, h, 1);
    for (y = 0; y < h; y++) {
        const uint8_t *s = im->px + (size_t)y * im->stride;
        uint8_t *m = r->mask + (size_t)y * w;
        for (x = 0; x < w; x++) m[x] = s[x] < 128;
    }
    n = label_mask(r, w, h, 1);
    if (n <= 0 || !(all = (blob *)malloc((size_t)(n + 1) * sizeof(blob)))) return 0;
    boxes(r, w, h, n, all);
    for (i = 1; i <= n && found < max; i++) {
        const blob *b = &all[i];
        int H = b->y1 - b->y0 + 1, W = b->x1 - b->x0 + 1, top, bottom, left, right, known = 0;
        long white;
        if (H < 16 || H > 80 || W > H || W * 5 < H || b->x0 < 2 * H || b->x1 + 3 * H >= w || b->y0 < H || b->y1 + H >= h) continue;
        for (k = 0; k < found; k++)     /* the box of a larger shape, the icon say, is too large for the writing */
            if (H * 5 > size[k] * 4 && b->x0 >= out[k].x && b->x1 < out[k].x + out[k].w && b->y0 >= out[k].y && b->y1 < out[k].y + out[k].h) known = 1;
        if (known) continue;
        /* on white, not on light land: the lines right above and below it */
        for (x = b->x0 - H / 2, k = 0, white = 0; x < b->x0 + 2 * H; x++, k += 2)
            white += im->px[(size_t)(b->y0 - H / 4) * im->stride + x] + im->px[(size_t)(b->y1 + H / 4) * im->stride + x];
        if (white < 215L * k) continue;     /* glass lets the route and the streets shine through */
        /* room for the icon and the whole line; the map's own greys are no ink beside black writing */
        left = b->x0 - 9 * H; right = b->x1 + 8 * H; top = b->y0 - 3 * H / 2; bottom = b->y1 + 3 * H / 2;
        if (left < 0) left = 0;
        if (right > w - 1) right = w - 1;
        if (top < 0) top = 0;
        if (bottom > h - 1) bottom = h - 1;
        out[found].x = left; out[found].y = top; out[found].w = right - left + 1; out[found].h = bottom - top + 1;
        /* the shape may be the number's last digit: all of the others belong into the box */
        left = b->x0 - 4 * H; right = b->x1 + 9 * H; top = b->y0 - H * 32 / 10; bottom = b->y1 + H / 4;
        if (left < 0) left = 0;
        if (right > w - 1) right = w - 1;
        flag[found].x = left; flag[found].y = top; flag[found].w = top < 0 ? 0 : right - left + 1; flag[found].h = bottom - top + 1;
        size[found++] = H;
    }
    free(all);
    return found;
}

/* The even ground around the writing at b (a shape of the half-size picture, g the grey beside it): how far it goes
 * from there. Things on it, an arrow or letters, may break it for a little. Whatever ends it - the card's edge however it
 * looks, the picture's, an app's sign beside the arrow - ends the box. Pixels of the half-size picture. */
static int ground(const wn_image *im, const blob *b, int g, int tol, int ink, blob *box) {
    int w = im->w / 2, h = im->h / 2, H = b->y1 - b->y0 + 1, d, i, from, to, end[4];
    int above = b->y0 - H < 0 ? 0 : b->y0 - H, below = b->y1 + H >= h ? h - 1 : b->y1 + H;
#define NEAR(X, Y, T) (abs(im->px[(size_t)((Y) * 2) * im->stride + (X) * 2] - g) <= (T))
#define ON(X, Y) NEAR(X, Y, tol)
    int loose = tol < 24 ? 24 : tol;            /* for what is stepped over: its edges are blurred */
    from = b->y0 - H / 2 < 0 ? 0 : b->y0 - H / 2; to = b->y1 + H / 2 >= h ? h - 1 : b->y1 + H / 2;
    for (d = 0; d < 2; d++) {                   /* to the left, to the right */
        int x = d ? b->x1 : b->x0, far = (d ? 9 : 8) * H, step = d ? 1 : -1, last = x, n, none = 0, solid = 0, half = last, sign = -1;
        for (i = 0; i < far && x >= 0 && x < w && abs(x - last) <= 2 + H * 8 / 10 && none < 2; i++, x += step) {
            int y;
            for (y = from, n = 0; y <= to; y++) n += ON(x, y);
            if (n * 2 >= to - from + 1) last = half = x;
            for (y = from, n = 0; y <= to; y++) n += NEAR(x, y, loose);
            /* the chequered flag, wider than an arrow: every column of it is about half ground */
            if (!d && n * 4 >= to - from + 1 && abs(x - half) <= 3 * H) last = x;
            /* an arrow's upright line has ground above or below it, the gap between two cards next to none */
            for (y = above; y < from; y++) n += NEAR(x, y, loose);
            for (y = to + 1; y <= below; y++) n += NEAR(x, y, loose);
            if (!d && n * 4 >= below - above + 1 && abs(x - half) <= 3 * H) last = x;      /* and the pin on it */
            for (y = above - H * 6 / 10; y < above; y++) n += y >= 0 && NEAR(x, y, loose);           /* it may be three digits high */
            for (y = below + 1; y <= below + H * 6 / 10; y++) n += y < h && NEAR(x, y, loose);
            none = n * 10 > below - above + 1 ? 0 : none + 1;
            /* the app's sign: solid from top to bottom and higher than the digits, as an arrow's line is, but paler;
             * and no ground follows soon: the dim road beside an arrow is as pale */
            for (y = above, n = 0; y <= below && !d && n * 5 < H * 6; y++) {
                int v = abs(im->px[(size_t)(y * 2) * im->stride + x * 2] - g);
                n = v > tol && v * 4 < ink * 3 ? n + 1 : 0;
            }
            solid = !d && n * 5 >= H * 6 ? solid + 1 : 0;
            if (sign < 0 && solid == 2) sign = x + 2;
            if (sign >= 0 && last == x && half == x) sign = -1;
            if (sign >= 0 && sign - x > H * 3 / 2) break;
        }
        if (sign > half) half = sign;
        end[d] = half;                  /* a flag is stepped over, no end of the ground */
    }
    from = b->x0 - 4 * H < end[0] ? end[0] : b->x0 - 4 * H; to = b->x0 + 4 * H > end[1] ? end[1] : b->x0 + 4 * H;
    for (d = 0; d < 2; d++) {                   /* up, down */
        int y = d ? b->y1 : b->y0, step = d ? 1 : -1, last = y, n, gap = 1;
        /* farther down than up: a message's arrow stands beside both its lines, the distance is in the upper one */
        for (i = 0; i < H * (d ? 10 : 7) / 4 && y >= 0 && y < h && abs(y - last) <= 1; i++, y += step) {
            int x;
            for (x = from, n = 0; x <= to; x++) n += ON(x, y);
            if (n * 2 >= to - from + 1) last = y;
            /* a message's ground may be uneven under its writing: the arrow's side of it does as well */
            else if (d && b->x0 - from > 2 * H) {
                for (x = from, n = 0; x < b->x0; x++) n += ON(x, y);
                if (n * 2 >= b->x0 - from) last = y;
                /* a flag fills that side but for the gap before the writing, which the card's edge ends */
                for (x = b->x0 - 3, n = 0; x > b->x0 - 3 - H * 7 / 10; x--) n += ON(x, y);
                if (n < H * 7 / 10) gap = 0;
                if (gap) last = y;
            }
            if (last != y && y >= b->y0 - 1 && y <= b->y1 + 1) last = y;
        }
        end[2 + d] = last;
    }
#undef ON
#undef NEAR
    box->x0 = end[0]; box->x1 = end[1]; box->y0 = end[2]; box->y1 = end[3];
    return box->x1 - box->x0 + 1 >= 5 * H && box->y1 - box->y0 + 1 >= H * 3 / 2;
}

/* A message is far longer than its writing, so ground() stops before its ends. Along the free rows below its upper and above
 * its lower edge the way to its corners is clear: in a round one each row nearer the edge ends earlier. d: 0 left, 1 right;
 * 1 both corners round, 2 both sharp, 0 not to be seen. */
static int far_corners(const wn_image *im, const blob *b, int g, int tol, int top, int bottom, int d) {
    int w = im->w / 2, H = b->y1 - b->y0 + 1, deep = H * 6 / 10, k, n, round = 0, sharp = 0;
    for (n = 0; n < 2; n++) {
        int first = 0, last = 0, even = 1;
        for (k = 1; k <= deep; k++) {
            int y = n ? bottom - k : top + k, x = d ? b->x1 : b->x0, step = d ? 1 : -1, far = (d ? 60 : 16) * H, i, end;
            const uint8_t *p = im->px + (size_t)(y * 2) * im->stride;
            for (i = 0; i < far && x > 2 && x < w - 3 && abs(p[x * 2] - g) <= tol; i++, x += step) ;
            if (k > 3 && i < last - 1) break;           /* the arrow's top, the second line's foot */
            if (i == far || x <= 2 || x >= w - 3 || abs(p[(x + step) * 2] - p[(x - 2 * step) * 2]) * 2 <= tol) return 0;    /* no edge */
            end = i;
            if (k == 1) first = end; else if (end < last - 1) even = 0;
            last = end;
        }
        if (!even) return 0;
        if ((last - first) * 4 >= H && last - first >= 2) round++;
        else if (last - first <= 1) sharp++;
    }
    return round == 2 ? 1 : sharp == 2 ? 2 : 0;
}

/* Whose is it? Waze's card has round corners, somebody else's box sharp ones; and writing with nothing around it that ends
 * its ground is on no card. The box is ground()'s; here its ends are looked for farther away. 0 Waze's, 1 no end to see,
 * 2 somebody else's. */
static int foreign(const wn_image *im, const blob *b, int g, int tol, const blob *box) {
    int w = im->w / 2, h = im->h / 2, H = b->y1 - b->y0 + 1, x[2], y[2], d, k, i, sides, sharp = 0, round = 0, side[4];
    /* an edge is a step; a message's ground that slowly gets lighter leaves the tolerance somewhere as well */
#define STEP(X, Y) (!ON(X, Y) && abs(im->px[(size_t)((Y) * 2) * im->stride + (X) * 2] - at) * 2 > tol)
    int from = b->x0 - 3 * H < box->x0 ? box->x0 : b->x0 - 3 * H, to = b->x0 + 3 * H > box->x1 ? box->x1 : b->x0 + 3 * H;
#define ON(X, Y) (abs(im->px[(size_t)((Y) * 2) * im->stride + (X) * 2] - g) <= tol)
    x[0] = box->x0; x[1] = box->x1;
    side[0] = x[0] > 0 && x[0] > b->x0 - 8 * H + 2; side[1] = x[1] < w - 1 && x[1] < b->x1 + 9 * H - 2;
    for (d = 0; d < 2; d++) {
        int at = d ? b->y1 + 1 : b->y0 - 1, last = at, n;
        for (i = 0; i < 6 * H && at >= 0 && at < h; i++, at += d ? 1 : -1) {
            for (k = from, n = 0; k <= to; k++) n += ON(k, at);
            if (n * 2 < to - from + 1) break;
            last = at;
        }
        y[d] = last;
        side[2 + d] = i < 6 * H && at >= 0 && at < h;
    }
    sides = side[0] + side[1] + side[2] + side[3];
    for (k = 0; k < 4; k++) {           /* a sharp corner: the ground fills it */
        int dx = k & 1 ? -1 : 1, dy = k & 2 ? -1 : 1, X = x[k & 1], Y = y[k >> 1], in, out = 0, at;
        if (!side[k & 1] || !side[2 + (k >> 1)] || X < 2 || X > w - 3 || Y < 2 || Y > h - 3) continue;
        in = ON(X, Y) + ON(X + dx, Y) + ON(X, Y + dy);
        at = im->px[(size_t)((Y + 2 * dy) * 2) * im->stride + (X + 2 * dx) * 2];       /* the edge itself may be blurred */
        for (i = 0; i < 4; i++) out += STEP(X - 2 * dx, Y + i * dy) + STEP(X + i * dx, Y - 2 * dy);
        if (!in) round++;
        else if (in == 3 && out >= 7) sharp++;
    }
#undef ON
#undef STEP
    if (round && sides > 1) return 0;
    if (sharp) return 2;
    if (sides == 2 && side[2] && side[3])
        for (d = 0; d < 2; d++) if ((k = far_corners(im, b, g, tol, y[0], y[1] > box->y1 ? y[1] : box->y1, d))) return k == 1 ? 0 : 2;
    return sides < 3;
}

/* Glass with a bright road under it: the ground gets lighter towards the arrow without any edge, and a fine eye ends it
 * before or in the arrow. Then the rows above and below the arrow lead past it: how many of them have no step on the way
 * from x down to left. */
static int slope(const wn_image *im, int g, int x, int left, int top, int bottom) {
    int y, i, rows = 0;
    for (y = top; y <= bottom; y++) {
        const uint8_t *p = im->px + (size_t)(y * 2) * im->stride;
        for (i = x; i > left && abs(p[i * 2] - g) <= 32 && abs(p[i * 2] - p[(i - 1) * 2]) <= 8; i--) ;
        rows += i == left;
    }
    return rows;
}

/* Without a card's outline - a part of it covered or off the picture, its edge blurred, or of the same grey as what lies
 * behind it - the writing leads: a digit first in its line, on even ground, with something as bright and at least about
 * as high to its left. ink: 0 black writing, 1 white. */
static int find_writing(wn_reader *r, const wn_image *im, int ink, wn_rect *out, int max) {
    int w = im->w / 2, h = im->h / 2, x, y, n, m, i, j, found = 0;
    blob *all;
    if (!r->half) { need(r, im, 0, 0, im->w, im->h, 2); r->half = 1; r->white = 0; }
    for (y = 0; y < h; y++) {
        const uint8_t *s = im->px + (size_t)(y * 2) * im->stride;
        uint8_t *q = r->mask + (size_t)y * w;
        if (ink) for (x = 0; x < w; x++) q[x] = s[x * 2] > 170; else for (x = 0; x < w; x++) q[x] = s[x * 2] < 100;
    }
    n = label_mask(r, w, h, 1);
    if (n <= 0 || !(all = (blob *)malloc((size_t)(n + 1) * sizeof(blob)))) return 0;
    boxes(r, w, h, n, all);
    for (i = 1, m = 0; i <= n; i++) {           /* what may be a digit or an icon */
        int H = all[i].y1 - all[i].y0 + 1, W = all[i].x1 - all[i].x0 + 1;
        if (H >= 6 && H <= 100 && W <= 100 && all[i].area >= 8) all[m++] = all[i];
    }
    for (i = 0; i < m && found < max; i++) {
        const blob *b = &all[i];
        int H = b->y1 - b->y0 + 1, W = b->x1 - b->x0 + 1, lo = 255, hi = 0, off = 0, g, icon = 0, k, big = -1, fine;
        int hist[256];
        blob box;
        if (H < 7 || H > 40 || W > H || W * 6 < H || b->x0 < 2 * H || b->x1 + 2 * H >= w || b->y0 < H / 2 || b->y1 + H / 2 >= h) continue;
        for (j = 0; j < m; j++) {
            const blob *a = &all[j];
            int ha = a->y1 - a->y0 + 1;
            if (j == i || a->x1 >= b->x0 || b->x0 - a->x1 > 4 * H) continue;
            if (abs(a->y1 - b->y1) * 100 <= H * 12 && ha * 10 < H * 12 && ha * 10 > H * 8 && b->x0 - a->x1 < H * 13 / 10) break;
            if (ha * 20 >= H * 11 && ha * 2 <= H * 7 &&
                abs((a->y0 + a->y1) - (b->y0 + b->y1)) <= 3 * H) { icon = 1; if (big < 0 || a->area > all[big].area) big = j; }
        }
        if (j < m || !icon) continue;
        for (k = 0; k < found; k++) if (b->x0 * 2 >= out[k].x && b->x1 * 2 < out[k].x + out[k].w && b->y0 * 2 >= out[k].y && b->y1 * 2 < out[k].y + out[k].h) break;
        if (k < found) continue;
        /* the ground: right above and below the digits; a comma's foot is there as well */
        memset(hist, 0, sizeof(hist));
        for (x = b->x0 - H / 2, k = 0; x < b->x0 + 3 * H / 2; x++, k += 2) {
            hist[im->px[(size_t)((b->y0 - 1 - H / 6) * 2) * im->stride + x * 2]]++;
            hist[im->px[(size_t)((b->y1 + 1 + H / 6) * 2) * im->stride + x * 2]]++;
        }
        for (j = 0, off = 0; j < 256; j++) { off += hist[j]; if (off * 8 >= k) { lo = j; break; } }
        for (j = 255, off = 0; j >= 0; j--) { off += hist[j]; if (off * 8 >= k) { hi = j; break; } }
        g = (lo + hi) / 2;
        if (hi - lo > 16 || (ink ? 170 - g : g - 100) < 40) continue;
        /* a light message on a light map, a dark widget on a dark ground: next to the same grey, so again with a finer eye */
        for (k = 24, j = 1; k; k = k > 8 ? 8 : k > 3 ? 3 : 0) {
            if (!ground(im, b, g, k, ink ? 255 - g : g, &box)) break;
            if ((j = foreign(im, b, g, k, &box)) != 1) break;
        }
        if (!k || j) continue;
        fine = k < 24;
        /* room to the left: the ground may seem to end at a roundabout's dim ring, and half of it is no ring. But not
         * past the card's edge: there no row has any ground left, a ring is lower than the box */
        for (j = box.x0, k = j > H * 3 / 2 ? j - H * 3 / 2 : 0; j > k; j--) {
            for (y = box.y0, n = 0; y <= box.y1; y++) n += abs(im->px[(size_t)(y * 2) * im->stride + (j - 1) * 2] - g) <= 24;
            if (!n) break;
        }
        box.x0 = j;
        if (ink && fine && all[big].x0 - 2 < box.x0) {
            j = all[big].x0 - 2 * H < 0 ? 0 : all[big].x0 - 2 * H;
            if (slope(im, g, b->x0 - H / 2, all[big].x0 - H / 2 < 0 ? 0 : all[big].x0 - H / 2, box.y0, box.y1) * 3 >= H) box.x0 = j;
        }
        out[found].x = box.x0 * 2; out[found].y = box.y0 * 2;
        out[found].w = (box.x1 - box.x0) * 2 + 1; out[found].h = (box.y1 - box.y0) * 2 + 1;
        found++;
    }
    free(all);
    return found;
}

/* the card's grey (3: a dark map, itself below 8, runs into a black card), and whether to cut off what touches it */
static const struct { int light, limit, thin; } tries[] = {
    { 0, 3, 0 }, { 0, 8, 0 }, { 0, 20, 0 }, { 0, 34, 0 }, { 1, 250, 0 }, { 1, 238, 0 }, { 1, 243, 0 },
    { 0, 8, 3 }, { 0, 20, 3 }, { EVEN, 3, 0 }, { EVEN, 2, 1 } };
#define TRIES (int)(sizeof(tries) / sizeof(tries[0]))

/* The same turn, read twice off one picture? An angle may differ by the rounding, an exit's number may not. */
static int same_turn(const wn_reading *a, const wn_reading *b) {
    int d = abs(a->angle - b->angle);
    return a->turn == b->turn && a->meters == b->meters && (a->turn == WN_EXIT_NUMBER ? !d : (d > 180 ? 360 - d : d) <= 5);
}

/* The white cards. One card may give a box for each of its lines, so only another turn makes it two. */
static void try_white(wn_reader *r, const wn_image *im, wn_reading *best) {
    wn_rect cards[MAX_CARDS], flag[MAX_CARDS];
    wn_reading rd;
    int i, n = find_white(r, im, cards, flag, MAX_CARDS);
    for (i = 0; i < n; i++) {
        memset(&rd, 0, sizeof(rd));
        rd.status = read_card(r, im, &cards[i], 1, 0, &rd);
        if (rd.status == WN_NO_ICON && flag[i].w) {
            wn_reading f;
            memset(&f, 0, sizeof(f));
            if ((f.status = read_card(r, im, &flag[i], 1, FLAG, &f)) == WN_OK) rd = f;
        }
        if (rd.status == WN_OK && best->status == WN_OK && !same_turn(&rd, best)) {
            memset(best, 0, sizeof(*best));
            snprintf(best->why, sizeof(best->why), "two cards");
            best->status = WN_ODD_ICON;
            return;
        }
        if (rd.status > best->status) *best = rd;
    }
}

/* The writing first, then what is around it. As sure as a card with an outline it is only with an arrow in full view. */
static void try_writing(wn_reader *r, const wn_image *im, int ink, wn_reading *best) {
    wn_rect cards[MAX_CARDS];
    wn_reading rd;
    int i, n = find_writing(r, im, ink, cards, MAX_CARDS);
    for (i = 0; i < n; i++) {
        memset(&rd, 0, sizeof(rd));
        rd.status = read_card(r, im, &cards[i], ink ? 0 : 1, BARE, &rd);
        if (rd.status == WN_OK && best->status == WN_OK && !same_turn(&rd, best)) {
            memset(best, 0, sizeof(*best));
            snprintf(best->why, sizeof(best->why), "two cards");
            best->status = WN_ODD_ICON;
            return;
        }
        if (rd.status > best->status) *best = rd;
    }
}

/* One way to find cards, and the best reading of them. Two cards with a turn: which one? Then none. */
static void try_cards(wn_reader *r, const wn_image *im, int t, wn_reading *best) {
    wn_rect cards[MAX_CARDS];
    int radius[MAX_CARDS + 1], i, n;
    wn_reading rd;
    if (t == TRIES) { try_white(r, im, best); return; }
    if (t > TRIES) { try_writing(r, im, t - TRIES - 1, best); return; }
    n = find_cards(r, im, tries[t].light, tries[t].limit, tries[t].thin, cards, radius, MAX_CARDS);
    for (i = 0; i < n; i++) {
        memset(&rd, 0, sizeof(rd));
        rd.status = read_card(r, im, &cards[i], tries[t].light, radius[i], &rd);
        if (rd.status == WN_OK && best->status == WN_OK) {
            memset(best, 0, sizeof(*best));
            snprintf(best->why, sizeof(best->why), "two cards");
            best->status = WN_ODD_ICON;
            return;
        }
        if (rd.status > best->status) *best = rd;
    }
}

static void look(wn_reader *r, const wn_image *im, int t, wn_reading *best) {
    wn_status was = best->status;
    try_cards(r, im, t, best);
    if (best->status > was && best->status >= WN_ODD_ICON && best->card.w) { r->near = best->card; r->near_try = t; r->near_n = 0; }
}

static void whole_picture(wn_reader *r, const wn_image *im, wn_reading *best) {
    int t, k;
    if (r->ways > TRIES) r->next = 0;
    /* the way that worked last comes first; the others share what is left, one after another over the pictures */
    k = 0;
    if (r->ways <= TRIES && r->last_try && r->last_try <= TRIES && r->next != r->last_try - 1) {
        t = r->last_try - 1;
        try_cards(r, im, t, best);
        if (!strcmp(best->why, "two cards")) { r->next = 0; return; }
        if (best->status >= WN_ODD_ICON) { r->near = best->card; r->near_try = t; r->near_n = 0; }
        if (best->status == WN_OK) { r->next = t; return; }
        k = 1;
    }
    for (; k < r->ways && r->next < TRIES; k++) {
        wn_status was = best->status;
        t = r->next++;
        try_cards(r, im, t, best);
        if (!strcmp(best->why, "two cards")) { r->next = 0; return; }
        if (best->status > was && best->status >= WN_ODD_ICON) { r->near = best->card; r->near_try = t; r->near_n = 0; }
        if (best->status == WN_OK) { r->next = t; return; }
    }
    if (k == r->ways) {                 /* the other ways in the next pictures; but a white card is looked for where one was */
        if (r->near_try < TRIES || best->status >= WN_ODD_ICON) return;
        k = r->near_try; r->near_try = 0;
        look(r, im, k, best);
        return;
    }
    r->next = 0;
    /* also after a line with a distance and no turn, the one with the arrival: the card itself may be white on white */
    for (t = TRIES; t < TRIES + 3 && best->status != WN_OK; t++) {
        if (!strcmp(best->why, "two cards")) return;
        look(r, im, t, best);
    }
}

int wn_read(wn_reader *r, const wn_image *im, wn_reading *out) {
    wn_reading best;
    memset(&best, 0, sizeof(best));
    if (im->w * im->h <= r->cap && im->h <= r->max_h && im->w >= 64 && im->h >= 64) {
        /* first where the card just was: a tenth of the work. Every eighth picture is searched whole all the same, for
         * a second card */
        if (r->near.w && r->near_n++ < 7) {
            wn_image part = *im;
            int x0 = r->near.x - 48, y0 = r->near.y - 48, x1 = r->near.x + r->near.w + 48, y1 = r->near.y + r->near.h + 48;
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 > im->w) x1 = im->w;
            if (y1 > im->h) y1 = im->h;
            if (x1 - x0 >= 64 && y1 - y0 >= 64) {
                x0 &= ~1; y0 &= ~1;
                part.px += (size_t)y0 * im->stride + x0; part.w = x1 - x0; part.h = y1 - y0;
                r->ox = x0; r->oy = y0; r->half = 1; r->white = 0;
                need(r, &part, 0, 0, part.w, part.h, 1);
                try_cards(r, &part, r->near_try, &best);
                best.card.x += x0; best.card.y += y0; best.icon.x += x0; best.icon.y += y0;
                r->last_try = r->near_try + 1;
                /* the card is there, its writing half way from one distance to the next: no need to search for it */
                if (best.status == WN_NO_TEXT && best.card.w && abs(best.card.x - r->near.x) + abs(best.card.y - r->near.y) < 16
                    && abs(best.card.w - r->near.w) < 32 && r->blurred++ < 2) { *out = best; out->turn = WN_NONE; out->angle = 0; return 0; }
            }
        }
        if (best.status > WN_NO_TEXT) r->blurred = 0;
        if (best.status < WN_ODD_ICON || !strcmp(best.why, "two cards")) {
            memset(&best, 0, sizeof(best));
            if (r->near.w) r->next = r->near_try < TRIES ? r->near_try : 0;
            r->near.w = 0;
            r->ox = r->oy = r->half = 0;
            whole_picture(r, im, &best);
        } else if (best.status == WN_ODD_ICON) {
            /* something with a distance, but no turn - the line with the arrival, say: the card may be elsewhere */
            wn_reading odd = best;
            wn_rect near = r->near;
            int near_try = r->near_try, near_n = r->near_n;
            memset(&best, 0, sizeof(best));
            r->last_try = 0;
            r->ox = r->oy = r->half = 0;
            whole_picture(r, im, &best);
            if (best.status != WN_OK) { best = odd; r->near = near; r->near_try = near_try; r->near_n = near_n; }
        }
    }
    if (best.status != WN_OK) { best.turn = WN_NONE; best.angle = 0; }
    *out = best;
    return best.status == WN_OK;
}

int wn_blank(const wn_image *im, const wn_rect *at) {
    int x, y, lo = 255, hi = 0;
    if (at->w < 32 || at->h < 32 || at->x < 0 || at->y < 0 || at->x + at->w > im->w || at->y + at->h > im->h) return 0;
    for (y = at->y; y < at->y + at->h; y++) {
        const uint8_t *p = im->px + (size_t)y * im->stride;
        for (x = at->x; x < at->x + at->w; x++) { if (p[x] < lo) lo = p[x]; if (p[x] > hi) hi = p[x]; }
        if (hi - lo > 8) return 0;
    }
    return 1;
}

wn_rect wn_round(const wn_image *im, const wn_rect *c) {
    int x0 = c->x - 48, y0 = c->y - 48, x1 = c->x + c->w + 48, y1 = c->y + c->h + 48;
    wn_rect o;
    o.x = x0 < 0 ? 0 : x0 & ~1; o.y = y0 < 0 ? 0 : y0 & ~1;
    o.w = (x1 > im->w ? im->w : x1) - o.x; o.h = (y1 > im->h ? im->h : y1) - o.y;
    return o;
}

uint32_t wn_print(const wn_image *im, const wn_rect *o) {
    uint32_t h = 2166136261u;
    int x, y;
    for (y = o->y; y < o->y + o->h; y += 2) {
        const uint8_t *p = im->px + (size_t)y * im->stride;
        for (x = o->x; x < o->x + o->w; x += 2) h = (h ^ p[x]) * 16777619u;
    }
    return h ? h : 1;
}

void wn_icon_text(const wn_image *im, const wn_reading *rd, char *buf, int n) {
    int gx, gy, k = 0, x, y, rows = 20, cols;
    int bg, top = 1;
    if (n > 0) buf[0] = 0;
    if (rd->icon.w <= 0 || rd->icon.h <= 0) return;
    bg = rd->light ? 255 : 0;
    cols = rows * 2 * rd->icon.w / rd->icon.h;
    if (cols > 60) cols = 60;
    if (cols < 1) cols = 1;
    for (y = 0; y < rd->icon.h; y++)
        for (x = 0; x < rd->icon.w; x++) {
            int v = abs(im->px[(size_t)(rd->icon.y + y) * im->stride + rd->icon.x + x] - bg);
            if (v > top) top = v;
        }
    for (gy = 0; gy < rows; gy++) {
        for (gx = 0; gx < cols && k < n - 2; gx++) {
            int v = abs(im->px[(size_t)(rd->icon.y + (gy * 2 + 1) * rd->icon.h / (rows * 2)) * im->stride
                               + rd->icon.x + (gx * 2 + 1) * rd->icon.w / (cols * 2)] - bg) * 100 / top;
            buf[k++] = v > 55 ? '#' : v > 18 ? '.' : ' ';
        }
        if (k < n - 1) buf[k++] = '\n';
    }
    buf[k] = 0;
}
