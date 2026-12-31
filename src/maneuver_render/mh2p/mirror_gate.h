/*
 * mirror_gate.h - is Audi's picture, just read into our pixmap, another one
 * than the one our window holds a copy of? Copying it whether it changed or
 * not was most of the renderer's load: on a Q8 (P2873, 2026-12-30) 20,912
 * copies of the box in 47 minutes for a few hundred pictures of Audi's, and
 * 38 % of one core on average. The pixmap is slow to read, so only a part of
 * it is looked at. What that part does not show is copied a second later.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#ifndef MIRROR_GATE_H
#define MIRROR_GATE_H

#include <stddef.h>
#include <stdint.h>

#define MIRROR_REFRESH_S 1.0
#define MIRROR_ROW_STEP  4      /* of a picture that does not count its frames: every 4th row; a digit is higher */

typedef struct { uint32_t key; double at; int have; } mirror_gate_t;

/* Rows y0, y0 + step ... below y1, px pixels of each, as one number (FNV-1a over the pixels). */
static inline uint32_t mirror_key(const unsigned char *buf, int stride, int px, int y0, int y1, int step) {
    uint32_t h = 2166136261u;
    int x, y;
    for (y = y0; y < y1; y += step) {
        const uint32_t *p = (const uint32_t *)(const void *)(buf + (size_t)y * (size_t)stride);
        for (x = 0; x < px; x++) h = (h ^ p[x]) * 16777619u;
    }
    return h;
}

/* 1: copy it. The gate is opened (have = 0) by whatever else is put into our window. */
static inline int mirror_due(mirror_gate_t *g, uint32_t key, double now) {
    if (g->have && key == g->key && now - g->at < MIRROR_REFRESH_S) return 0;
    g->key = key; g->at = now; g->have = 1;
    return 1;
}

#endif
