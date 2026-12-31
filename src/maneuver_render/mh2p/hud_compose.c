/*
 * hud_compose.c - see hud_compose.h.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "hud_compose.h"
#include "font_atlas.h"

/* The layout with the number, in the junction picture's 210x136: tried with every kind of turn the
 * renderer draws and distances from "10 m" to "1000 ft", nothing touches the number (hud_compose_test.c). */
#define NUM_SCALE      0.58f /* the picture; 0.62 with the bar */
#define NUM_PIC_X      (-6)  /* only faded road ends lie left of it */
#define NUM_SRC_TOP    66    /* nothing of the scene is higher in the box's picture */
#define NUM_BAR_STRIP  40    /* the bar's strip at the right edge (main.c: BAR_X - 6 to 294) */
#define NUM_FADE       24    /* the roads end at that strip: they run out before it */
#define NUM_CAP        24    /* height of the digits */
#define NUM_UNIT       0.67f /* the unit's size, of the digits' */
#define NUM_GAP        4.0f
#define NUM_MARGIN     2
#define NUM_MAX_W      84.0f

void hud_compose_blank(unsigned char *dst, int stride) {
    int x, y;
    for (y = 0; y < HUD_H; y++) {
        unsigned char *row = dst + (size_t)y * stride;
        memset(row, 0, (size_t)HUD_W * 4);
        for (x = 0; x < HUD_W; x++) row[x * 4 + 3] = 255;
    }
}

/* The source rows from src_top on and columns up to src_w, area-averaged by s
 * (at most 1) to dst x0, y0; what falls outside the junction picture's place
 * is left out. From column fade_from on the picture runs out to black at
 * src_w (fade_from = src_w: no fade). */
static void scale_into(unsigned char *dst, int stride, const unsigned char *rgba, int w, int h,
                       int src_top, int src_w, int fade_from, float s, int x0, int y0, int dw, int dh) {
    int dx, dy;
    for (dy = 0; dy < dh; dy++) {
        /* the source rows this row covers, counted from the picture's top */
        float fy0 = src_top + dy / s, fy1 = src_top + (dy + 1) / s;
        int iy0 = (int)fy0, iy1 = (int)fy1;
        unsigned char *q;
        if (y0 + dy < HUD_PIC_Y || y0 + dy >= HUD_PIC_Y + HUD_PIC_H) continue;
        q = dst + (size_t)(y0 + dy) * stride + (size_t)HUD_PIC_X * 4;
        if (iy1 >= h) iy1 = h - 1;
        for (dx = 0; dx < dw; dx++) {
            float fx0 = dx / s, fx1 = (dx + 1) / s, r = 0.0f, g = 0.0f, b = 0.0f, wsum = 0.0f;
            int ix0 = (int)fx0, ix1 = (int)fx1, ix, iy, x = x0 + dx;
            if (x < HUD_PIC_X || x >= HUD_PIC_X + HUD_PIC_W) continue;
            if (ix1 >= src_w) ix1 = src_w - 1;
            for (iy = iy0; iy <= iy1; iy++) {
                /* how much of source row iy lies inside [fy0, fy1) */
                float wy = (iy + 1 < fy1 ? iy + 1 : fy1) - (iy > fy0 ? iy : fy0);
                const unsigned char *srow = rgba + (size_t)(h - 1 - iy) * w * 4;
                if (wy <= 0.0f) continue;
                for (ix = ix0; ix <= ix1; ix++) {
                    float wx = (ix + 1 < fx1 ? ix + 1 : fx1) - (ix > fx0 ? ix : fx0), wt;
                    const unsigned char *p = srow + (size_t)ix * 4;
                    if (wx <= 0.0f) continue;
                    wt = wx * wy;
                    wsum += wt;
                    if (ix >= fade_from) wt *= (float)(src_w - ix) / (float)(src_w - fade_from + 1);
                    r += p[0] * wt; g += p[1] * wt; b += p[2] * wt;
                }
            }
            if (wsum > 0.0f) {
                /* premultiplied colour over black; memory order B, G, R, A */
                unsigned char *d = q + (size_t)(x - HUD_PIC_X) * 4;
                d[0] = (unsigned char)(b / wsum + 0.5f);
                d[1] = (unsigned char)(g / wsum + 0.5f);
                d[2] = (unsigned char)(r / wsum + 0.5f);
                d[3] = 255;
            }
        }
    }
}

void hud_compose_picture(unsigned char *dst, int stride,
                         const unsigned char *rgba, int w, int h) {
    int sh = h - HUD_SRC_TOP, dw, dh;
    float s, sx, sy;
    if (!rgba || w <= 0 || sh <= 0) return;
    sx = (float)HUD_PIC_W / (float)w;
    sy = (float)HUD_PIC_H / (float)sh;
    s = sx < sy ? sx : sy;
    if (s > 1.0f) s = 1.0f;
    dw = (int)(w * s + 0.5f);
    dh = (int)(sh * s + 0.5f);
    if (dw < 1 || dh < 1) return;
    if (dw > HUD_PIC_W) dw = HUD_PIC_W;
    if (dh > HUD_PIC_H) dh = HUD_PIC_H;
    scale_into(dst, stride, rgba, w, h, HUD_SRC_TOP, w, w, s,
               HUD_PIC_X + (HUD_PIC_W - dw) / 2, HUD_PIC_Y + (HUD_PIC_H - dh) / 2, dw, dh);
}

/* ---- the distance as a number (hud_distance=1) ---- */

static float text_width(const char *s, int n, float k) {
    float w = 0.0f;
    int i;
    for (i = 0; i < n; i++) {
        int c = (unsigned char)s[i];
        if (c >= FONT_FIRST && c <= FONT_LAST) w += FONT_GLYPHS[c - FONT_FIRST].adv * k;
    }
    return w;
}

/* White text on what is there, from the glyph atlas, area-averaged; k is
 * window pixels per atlas pixel (below 1). Only inside the picture's place. */
static void draw_text(unsigned char *dst, int stride, const char *s, int n,
                      float x, float base, float k, float alpha) {
    int i;
    for (i = 0; i < n; i++) {
        int c = (unsigned char)s[i], px, py, px1, py1;
        float gx, gy;
        if (c < FONT_FIRST || c > FONT_LAST) continue;
        c -= FONT_FIRST;
        gx = x + FONT_GLYPHS[c].left * k;
        gy = base - FONT_GLYPHS[c].top * k;
        px1 = (int)(gx + FONT_GLYPHS[c].w * k) + 1;
        py1 = (int)(gy + FONT_GLYPHS[c].h * k) + 1;
        for (py = (int)gy; FONT_GLYPHS[c].w > 0 && py < py1; py++) {
            if (py < HUD_PIC_Y || py >= HUD_PIC_Y + HUD_PIC_H) continue;
            for (px = (int)gx; px < px1; px++) {
                float ax0 = (px - gx) / k, ax1 = (px + 1 - gx) / k, ay0 = (py - gy) / k, ay1 = (py + 1 - gy) / k;
                float sum = 0.0f, a;
                int ix, iy, j;
                unsigned char *q;
                if (px < HUD_PIC_X || px >= HUD_PIC_X + HUD_PIC_W) continue;
                for (iy = ay0 > 0.0f ? (int)ay0 : 0; iy < FONT_GLYPHS[c].h && iy < ay1; iy++) {
                    float wy = (iy + 1 < ay1 ? iy + 1 : ay1) - (iy > ay0 ? iy : ay0);
                    for (ix = ax0 > 0.0f ? (int)ax0 : 0; ix < FONT_GLYPHS[c].w && ix < ax1; ix++) {
                        float wx = (ix + 1 < ax1 ? ix + 1 : ax1) - (ix > ax0 ? ix : ax0);
                        sum += wx * wy * FONT_ATLAS[(FONT_GLYPHS[c].y + iy) * FONT_ATLAS_W + FONT_GLYPHS[c].x + ix];
                    }
                }
                a = sum * k * k / 255.0f * alpha;
                if (a <= 0.0f) continue;
                if (a > 1.0f) a = 1.0f;
                q = dst + (size_t)py * stride + (size_t)px * 4;
                for (j = 0; j < 3; j++) q[j] = (unsigned char)(q[j] + (255 - q[j]) * a + 0.5f);
            }
        }
        x += FONT_GLYPHS[c].adv * k;
    }
}

void hud_compose_number(unsigned char *dst, int stride, const unsigned char *rgba, int w, int h,
                        const char *text, int at_top, float alpha) {
    int len, num, i, sh = h - NUM_SRC_TOP, src_w = w - NUM_BAR_STRIP;
    float cap = (float)NUM_CAP, k, uk, gap, width, x, base;
    if (!rgba || sh <= 0 || src_w <= NUM_FADE) return;
    scale_into(dst, stride, rgba, w, h, NUM_SRC_TOP, src_w, src_w - NUM_FADE, NUM_SCALE,
               HUD_PIC_X + NUM_PIC_X, HUD_PIC_Y + HUD_PIC_H - (int)(sh * NUM_SCALE + 0.5f),
               (int)(src_w * NUM_SCALE + 0.5f), (int)(sh * NUM_SCALE + 0.5f));
    if (!text || !text[0] || alpha <= 0.0f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    len = (int)strlen(text);
    num = len;                               /* "1.2 km": the number up to the last space, then the unit */
    for (i = 0; i < len; i++) if (text[i] == ' ') num = i;
    k = cap / FONT_GLYPHS['H' - FONT_FIRST].top;
    width = text_width(text, num, k) + (num < len ? NUM_GAP + text_width(text + num + 1, len - num - 1, k * NUM_UNIT) : 0.0f);
    if (width > NUM_MAX_W) {                 /* "1000 ft" and longer: smaller, so that it stays clear of the roads */
        k *= NUM_MAX_W / width;
        cap *= NUM_MAX_W / width;
        gap = NUM_GAP * NUM_MAX_W / width;
        width = NUM_MAX_W;
    } else gap = NUM_GAP;
    uk = k * NUM_UNIT;
    x = HUD_PIC_X + HUD_PIC_W - 1 - width;
    base = at_top ? HUD_PIC_Y + NUM_MARGIN + cap : HUD_PIC_Y + HUD_PIC_H - NUM_MARGIN;
    draw_text(dst, stride, text, num, x, base, k, alpha);
    if (num < len)
        draw_text(dst, stride, text + num + 1, len - num - 1, x + text_width(text, num, k) + gap, base, uk, alpha);
}

/* ---- a roundabout with the exit's number only (exit_ring.h) ---- */

#define RING_D      46      /* outer diameter, about Audi's small arrow (51 rows) */
#define RING_T      4.5f    /* its line */
#define RING_GAP    8       /* to the distance */
#define RING_X      24      /* its left edge while there is no distance */
#define RING_BOTTOM (HUD_PIC_Y + HUD_PIC_H)
#define RING_LINE_H 40      /* a line of text is lower than this, Audi's arrow higher */
#define RING_DARK   24      /* darker than this is no part of Audi's picture */

int hud_compose_ring(unsigned char *dst, int stride, int n) {
    int x, y, x0 = HUD_W, y0 = HUD_H, x1 = -1, y1 = -1, left, top;
    float cx, cy, r = RING_D / 2.0f, k, cap;
    char s[8];
    if (n < 1 || n > 99) return 0;
    for (y = 0; y < HUD_H; y++) {
        const unsigned char *p = dst + (size_t)y * stride;
        for (x = 0; x < HUD_W; x++, p += 4)
            if (p[0] > RING_DARK || p[1] > RING_DARK || p[2] > RING_DARK) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    }
    if (x1 < 0) {
        left = RING_X;
        top = RING_BOTTOM - RING_D;
    } else {
        if (y1 - y0 + 1 >= RING_LINE_H) return 0;
        left = x0 - RING_GAP - RING_D;
        top = (y0 + y1 + 1 - RING_D) / 2;
        if (top + RING_D > RING_BOTTOM) top = RING_BOTTOM - RING_D;
        if (left < 0) {
            left = x0;
            top = y0 - RING_GAP - RING_D;
        }
        if (top < 0 || left + RING_D > HUD_W) return 0;
    }
    cx = left + r;
    cy = top + r;
    for (y = top; y < top + RING_D; y++)
        for (x = left; x < left + RING_D; x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = sqrtf(dx * dx + dy * dy), a = r - d, in = d - (r - RING_T);
            unsigned char *q = dst + (size_t)y * stride + (size_t)x * 4, v;
            if (in < a) a = in;
            a += 0.5f;
            if (a <= 0.0f) continue;
            v = (unsigned char)(255.0f * (a > 1.0f ? 1.0f : a) + 0.5f);
            if (q[0] < v) q[0] = v;
            if (q[1] < v) q[1] = v;
            if (q[2] < v) q[2] = v;
            q[3] = 255;
        }
    snprintf(s, sizeof(s), "%d", n);
    cap = n < 10 ? 21.0f : 17.0f;
    k = cap / FONT_GLYPHS['H' - FONT_FIRST].top;
    draw_text(dst, stride, s, (int)strlen(s), cx - text_width(s, (int)strlen(s), k) / 2.0f, cy + cap / 2.0f, k, 1.0f);
    return 1;
}
