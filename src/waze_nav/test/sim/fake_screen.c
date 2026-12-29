/* fake_screen - a libscreen.so.1 for the simulator: two displays, the second shows the picture WORK/play_frame names
 * (player.c). So the very waze_nav that goes into the car runs without one. PLAY_FOLDER and PLAY_WORK say where.
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "play.h"
#include "../../../maneuver_render/mh2p/screen_min.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_disp[2] = { 1, 2 }, g_size[2][2] = { { 1540, 720 }, { 1920, 720 } };
static struct { int w, h; uint8_t *px; } g_pix;
static char g_name[64];

int screen_create_context(screen_context_t *p, int f) { (void)f; *p = (screen_context_t)&g_disp; return 0; }
int screen_destroy_context(screen_context_t c) { (void)c; return 0; }
int screen_get_context_property_iv(screen_context_t c, int p, int *v) { (void)c; if (p != SCREEN_PROPERTY_DISPLAY_COUNT) return -1; *v = 2; return 0; }
int screen_get_context_property_pv(screen_context_t c, int p, void **v) { (void)c; (void)p; v[0] = &g_disp[0]; v[1] = &g_disp[1]; return 0; }
int screen_get_display_property_iv(screen_display_t d, int p, int *v) {
    int i = (int)((int *)(void *)d - g_disp);
    if (p == SCREEN_PROPERTY_ID) *v = g_disp[i]; else if (p == SCREEN_PROPERTY_SIZE) { v[0] = g_size[i][0]; v[1] = g_size[i][1]; } else return -1;
    return 0;
}
int screen_create_pixmap(screen_pixmap_t *p, screen_context_t c) { (void)c; *p = (screen_pixmap_t)&g_pix; return 0; }
int screen_destroy_pixmap(screen_pixmap_t p) { (void)p; free(g_pix.px); memset(&g_pix, 0, sizeof(g_pix)); return 0; }
int screen_set_pixmap_property_iv(screen_pixmap_t x, int p, const int *v) { (void)x; if (p == SCREEN_PROPERTY_BUFFER_SIZE) { g_pix.w = v[0]; g_pix.h = v[1]; } return 0; }
int screen_create_pixmap_buffer(screen_pixmap_t p) { (void)p; g_pix.px = (uint8_t *)calloc((size_t)g_pix.w * g_pix.h, 4); return g_pix.px ? 0 : -1; }
int screen_get_pixmap_property_pv(screen_pixmap_t x, int p, void **v) { (void)x; (void)p; *v = &g_pix; return 0; }
int screen_get_buffer_property_pv(screen_buffer_t b, int p, void **v) { (void)b; (void)p; *v = g_pix.px; return 0; }
int screen_get_buffer_property_iv(screen_buffer_t b, int p, int *v) { (void)b; (void)p; *v = g_pix.w * 4; return 0; }
int screen_create_event(screen_event_t *p) { (void)p; return -1; }
int screen_destroy_event(screen_event_t e) { (void)e; return -1; }
int screen_get_event(screen_context_t c, screen_event_t e, unsigned long long t) { (void)c; (void)e; (void)t; return -1; }
int screen_get_event_property_iv(screen_event_t e, int p, int *v) { (void)e; (void)p; (void)v; return -1; }
int screen_get_event_property_pv(screen_event_t e, int p, void **v) { (void)e; (void)p; (void)v; return -1; }
int screen_get_window_property_iv(screen_window_t w, int p, int *v) { (void)w; (void)p; (void)v; return -1; }
int screen_get_window_property_cv(screen_window_t w, int p, int l, char *v) { (void)w; (void)p; (void)l; (void)v; return -1; }
int screen_get_window_property_pv(screen_window_t w, int p, void **v) { (void)w; (void)p; (void)v; return -1; }

int screen_read_display(screen_display_t d, screen_buffer_t b, int n, const int *r, int f) {
    char path[400], name[64] = "";
    const char *folder = getenv("PLAY_FOLDER"), *work = getenv("PLAY_WORK");
    wn_image im;
    int x, y;
    FILE *q;
    (void)b; (void)n; (void)r; (void)f;
    if ((int *)(void *)d != &g_disp[1] || !folder || !work || g_pix.w != 1920) return -1;
    snprintf(path, sizeof(path), "%s/play_frame", work);
    if (!(q = fopen(path, "rb"))) return -1;
    if (fscanf(q, "%63s", name) != 1) name[0] = 0;
    fclose(q);
    if (!name[0] || !strcmp(name, "blind")) return -1;
    if (!strcmp(name, g_name)) return 0;
    snprintf(path, sizeof(path), "%s/%s", folder, name);
    if (play_picture(path, &im) != 0) return -1;
    for (y = 0; y < g_pix.h; y++) for (x = 0; x < g_pix.w; x++) {
        uint8_t *o = g_pix.px + ((size_t)y * g_pix.w + x) * 4;
        o[0] = o[1] = o[2] = x < im.w && y < im.h ? im.px[(size_t)y * im.stride + x] : 0;
        o[3] = 255;
    }
    free((void *)im.px);
    snprintf(g_name, sizeof(g_name), "%s", name);
    return 0;
}
