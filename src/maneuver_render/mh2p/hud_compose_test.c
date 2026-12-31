/*
 * hud_compose_test.c - the head-up display's picture with the bar and with the
 * number (hud_distance), on the build machine.
 *
 *   hud_compose_test [--out=DIR] [picture.ppm ...]
 *
 * Without pictures: a made-up one. With the renderer's own pictures (PPM from
 * CMD_SCREENSHOT, drawn with turn_anim.sh's options): the number must not touch
 * the turn in any of them; names that contain "lanes" have the number at the
 * top. --out writes the pictures with the number, 480x240.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hud_compose.h"

#define STRIDE (HUD_W * 4 + 64)             /* a window's stride may be longer than its row */
static unsigned char a[STRIDE * HUD_H], b[STRIDE * HUD_H], c[STRIDE * HUD_H];
static int fails, checks;

static void check(int ok, const char *what, const char *detail) {
    checks++;
    if (!ok) { fails++; printf("FAIL %s %s\n", what, detail); }
}

static int lum(const unsigned char *p, int x, int y) {
    const unsigned char *q = p + (size_t)y * STRIDE + (size_t)x * 4;
    return (q[0] + q[1] + q[2]) / 3;
}

/* the box around everything brighter than lim; 0 = nothing */
static int bounds(const unsigned char *p, int lim, int *x0, int *y0, int *x1, int *y1) {
    int x, y, n = 0;
    *x0 = HUD_W; *y0 = HUD_H; *x1 = *y1 = -1;
    for (y = 0; y < HUD_H; y++)
        for (x = 0; x < HUD_W; x++)
            if (lum(p, x, y) > lim) {
                n++;
                if (x < *x0) *x0 = x;
                if (x > *x1) *x1 = x;
                if (y < *y0) *y0 = y;
                if (y > *y1) *y1 = y;
            }
    return n;
}

static unsigned char *load(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    unsigned char *rgba;
    int max, x, y;
    if (!f) return NULL;
    if (fscanf(f, "P6 %d %d %d", w, h, &max) != 3 || *w < 1 || *h < 1 || *w > 4096 || *h > 4096) { fclose(f); return NULL; }
    fgetc(f);
    rgba = malloc((size_t)*w * *h * 4);
    for (y = *h - 1; rgba && y >= 0; y--)    /* bottom-up, as glReadPixels */
        for (x = 0; x < *w; x++) {
            unsigned char *q = rgba + ((size_t)y * *w + x) * 4;
            if (fread(q, 1, 3, f) != 3) { free(rgba); rgba = NULL; break; }
            q[3] = 255;
        }
    fclose(f);
    return rgba;
}

static void save(const char *dir, const char *name, const char *text) {
    char path[512];
    FILE *f;
    int x, y;
    snprintf(path, sizeof(path), "%s/%s_%s.ppm", dir, name, text);
    f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", HUD_W, HUD_H);
    for (y = 0; y < HUD_H; y++)
        for (x = 0; x < HUD_W; x++) {
            const unsigned char *q = b + (size_t)y * STRIDE + (size_t)x * 4;
            fputc(q[2], f); fputc(q[1], f); fputc(q[0], f);
        }
    fclose(f);
}

static const char *const TEXTS[] = { "10 m", "90 m", "200 m", "888 m", "1.2 km", "2,1 km", "0.5 mi", "1000 ft" };
#define N_TEXTS ((int)(sizeof(TEXTS) / sizeof(TEXTS[0])))

static void picture(const char *name, const unsigned char *rgba, int w, int h, int top, const char *out) {
    int i, x, y, x0, y0, x1, y1;
    unsigned char *none = calloc((size_t)w * h, 4);
    char d[200];
    if (!none) exit(2);
    hud_compose_blank(a, STRIDE);
    hud_compose_number(a, STRIDE, rgba, w, h, "", top, 1.0f);          /* the turn alone */
    for (i = 0; i < N_TEXTS; i++) {
        int touch = 0;
        snprintf(d, sizeof(d), "%s, \"%s\"", name, TEXTS[i]);
        hud_compose_blank(b, STRIDE);
        hud_compose_number(b, STRIDE, rgba, w, h, TEXTS[i], top, 1.0f);
        hud_compose_blank(c, STRIDE);
        hud_compose_number(c, STRIDE, none, w, h, TEXTS[i], top, 1.0f); /* the number alone */
        for (y = 1; y < HUD_H - 1; y++)
            for (x = 1; x < HUD_W - 1; x++)
                if (lum(c, x, y) > 60 && (lum(a, x, y) > 24 || lum(a, x - 1, y) > 24 || lum(a, x + 1, y) > 24
                                          || lum(a, x, y - 1) > 24 || lum(a, x, y + 1) > 24)) touch++;
        check(touch == 0, "the number touches the turn:", d);
        check(bounds(c, 60, &x0, &y0, &x1, &y1) > 40, "no number:", d);
        check(x0 > HUD_PIC_X + 100 && x1 < HUD_PIC_X + HUD_PIC_W, "the number is cut or too long:", d);
        check(top ? y0 >= HUD_PIC_Y && y1 < HUD_PIC_Y + 34 : y0 > HUD_PIC_Y + 100 && y1 < HUD_PIC_Y + HUD_PIC_H,
              "the number is in the wrong corner:", d);
        bounds(b, 0, &x0, &y0, &x1, &y1);
        check(x0 >= HUD_PIC_X && x1 < HUD_PIC_X + HUD_PIC_W && y0 >= HUD_PIC_Y && y1 < HUD_PIC_Y + HUD_PIC_H,
              "outside the junction picture's place:", d);
        if (out) save(out, name, TEXTS[i]);
    }
    free(none);
}

int main(int argc, char **argv) {
    const char *out = NULL;
    int i, x, y, w = 294, h = 265, pictures = 0;
    unsigned char *p = calloc((size_t)w * h, 4);
    if (!p) return 2;
    /* a road straight up with a white bar in the bar's strip */
    for (y = 0; y < h - 80; y++) {
        for (x = 105; x < 145; x++) { unsigned char *q = p + ((size_t)y * w + x) * 4; q[0] = 70; q[1] = 190; q[2] = q[3] = 255; }
        for (x = 260; x < 274; x++) memset(p + ((size_t)y * w + x) * 4, 255, 4);
    }
    picture("made-up", p, w, h, 0, NULL);
    hud_compose_blank(a, STRIDE);
    hud_compose_number(a, STRIDE, p, w, h, "", 0, 1.0f);
    for (i = 0, y = 0; y < HUD_H; y++) for (x = 120; x < HUD_W; x++) i += lum(a, x, y) > 0;
    check(i == 0, "the bar still shows", "");
    hud_compose_blank(a, STRIDE);
    hud_compose_picture(a, STRIDE, p, w, h);
    for (i = 0, y = 0; y < HUD_H; y++) for (x = 120; x < HUD_W; x++) i += lum(a, x, y) > 200;
    check(i > 100, "no bar in the picture with the bar", "");
    hud_compose_blank(b, STRIDE);
    hud_compose_number(b, STRIDE, p, w, h, "200 m", 0, 0.0f);
    hud_compose_blank(c, STRIDE);
    hud_compose_number(c, STRIDE, p, w, h, NULL, 0, 1.0f);
    check(memcmp(b, c, sizeof(b)) == 0, "a number with opacity 0", "");
    hud_compose_number(b, STRIDE, p, w, h, "0123456789012345678901234567890123456789", 0, 1.0f);
    hud_compose_number(b, STRIDE, p, w, h, " ", 1, 2.0f);
    hud_compose_number(b, STRIDE, p, 30, 40, "200 m", 0, 1.0f);       /* too small: nothing drawn, nothing read */
    free(p);

    for (i = 1; i < argc; i++) {
        const char *n;
        char name[100];
        if (!strncmp(argv[i], "--out=", 6)) { out = argv[i] + 6; continue; }
        p = load(argv[i], &w, &h);
        n = strrchr(argv[i], '/');
        snprintf(name, sizeof(name), "%s", n ? n + 1 : argv[i]);
        if (strrchr(name, '.')) *strrchr(name, '.') = '\0';
        check(p != NULL, "not read:", argv[i]);
        if (!p) continue;
        picture(name, p, w, h, strstr(name, "lanes") != NULL, out);
        pictures++;
        free(p);
    }
    printf("hud_compose: %d checks, %d pictures, %d failed\n", checks, pictures, fails);
    return fails != 0;
}
