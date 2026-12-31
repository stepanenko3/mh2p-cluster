/*
 * hud_output.c - see hud_output.h. The Screen calls are the ones box_output.c
 * uses for the cockpit box (window with usage read/write/native, filled by the
 * CPU and posted whole; Audi's window read with screen_read_window into a
 * pixmap).
 *
 * What is known of the way to the head-up display (the display manager and
 * videoencoderservice of a P2711 unit, read 2026-12-03, and three cars):
 *   - The head-up display's picture leaves the unit over MOST, not with the
 *     cockpit's picture. videoencoderservice encodes it and takes each frame
 *     through libipte's capture, for which the display manager reads the window
 *     registered for displayable 60 (screen_read_window).
 *   - The display manager registers a window when it appears (evtNewWindow); a
 *     second one with the same ID puts the first out ("displayable %i is
 *     already registered. unregistering the old one first."), and a window
 *     that makes its buffers again is registered again ("New window already
 *     registered -> buffers recreated"). So the newest registration wins, as
 *     for the box, and Audi's window comes back without a new window when its
 *     navigation makes its buffers again.
 *   - anim9 (Q8): ours, made once right after Audi's, was filled for a whole
 *     drive; the display kept Audi's picture. anim10 (S6): ours made 36 s
 *     before Audi's; the same. In both ours was never made again.
 * So ours is made again whenever it may have lost its place: when Audi's
 * window changes, at the start of every turn, and every few seconds while a
 * turn shows. Whether that brings our picture to the display is what this
 * build is to show; nothing here can see the display itself.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#ifdef PLATFORM_MH2P

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "box_output.h"
#include "guide_end.h"
#include "exit_ring.h"
#include "hud_compose.h"
#include "hud_output.h"
#include "log_stamp.h"
#include "mirror_gate.h"

#define HUD_ID "60"
#define HUD_ALIAS "A60"     /* the name the navigation hook gives Audi's window (src/navhook/id_rename.h) */
#define RETAKE_MIN_S   0.5    /* while a turn shows: not more often than this */
#define RETAKE_IDLE_S  5.0    /* while Audi's picture is mirrored: not more often than this */
#define RETAKE_TURN_S  6.0    /* while a turn shows: again after this long */

static int g_on = 1;                    /* CR_HUD=0: off */
static int g_force = 0;                 /* CR_HUD=2: our window also without Audi's (test on a car without the display) */
static screen_context_t g_ctx = NULL;   /* ours */
static screen_context_t g_wm = NULL;    /* box_output's window manager context */
static screen_window_t g_win = NULL;    /* our window "60" */
static screen_window_t g_audi = NULL;   /* Audi's */
static int g_audi_pid = -1;             /* its process: the navigation */
static unsigned g_others = 0;           /* windows "60" of other processes left alone */
static screen_pixmap_t g_pix = NULL;
static screen_buffer_t g_pbuf = NULL;
static unsigned char *g_pp = NULL;
static int g_pstride = 0, g_psize[2] = { 0, 0 };
static int g_size_ok = 0;               /* Audi's window is 480x240: our picture fits */
static const char *g_retake = NULL;     /* why ours is to be made again, or NULL */
static int g_alone = 0;                 /* Audi's window has the other name: ours is the only "60", nothing to take back */
static double g_made_at = 0.0;
static int g_makes = 0, g_audi_changes = 0;
static int g_showing = 0;               /* our picture is posted (not the mirror) */
static int g_blank_posted = 0;
static double g_last_mirror = 0.0;
static mirror_gate_t g_gate;            /* what of Audi's our window holds a copy of */
static guide_end_t g_end;               /* the phone stopped guiding: Audi's picture is held back */
static int g_held = 0;                  /* the log says so */
static int g_ring = 0;                  /* the exit's number for the ring beside Audi's distance; 0: none */
static double g_ring_at = 0.0;
static unsigned g_read_failures = 0, g_mirrors = 0, g_pictures = 0;
static const unsigned char *g_last_rgba = NULL;
static int g_last_w = 0, g_last_h = 0;
static int g_audi_arrow = 0;            /* CR_HUD_AUDI=1: Audi's own picture during a turn too, never ours */
static int g_number = 0;                /* CR_HUD_NUMBER=1: the distance as a number instead of the bar */
static char g_num_text[41] = "";
static int g_num_top = 0;
static float g_num_alpha = 0.0f;
/* windows already looked at that are not Audi's "60" (a car without the display never has one) */
static screen_window_t g_seen[64];
static int g_seen_n = 0;
/* test (CR_HUD=2): what we post, written to the log folder for the first turns */
static int g_dumps = 0, g_turn_pictures = 0;

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* ---- our window ---- */
static void fill_mirror(unsigned char *bp, int stride);
static int create_window(screen_window_t *pw) {
    int size[2] = { HUD_W, HUD_H }, fmt = SCREEN_FORMAT_RGBA8888, vis = 1;
    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_READ | SCREEN_USAGE_NATIVE;
    screen_window_t w = NULL;
    if (screen_create_window(&w, g_ctx) != 0) {
        fprintf(stderr, "hud: create_window failed errno=%d\n", errno);
        return -1;
    }
    screen_set_window_property_cv(w, SCREEN_PROPERTY_ID_STRING, (int)strlen(HUD_ID), HUD_ID);
    screen_set_window_property_iv(w, SCREEN_PROPERTY_FORMAT, &fmt);
    screen_set_window_property_iv(w, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(w, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(w, SCREEN_PROPERTY_BUFFER_SIZE, size);
    screen_set_window_property_iv(w, SCREEN_PROPERTY_VISIBLE, &vis);
    if (screen_create_window_buffers(w, 2) != 0) {
        fprintf(stderr, "hud: window buffers failed errno=%d\n", errno);
        screen_destroy_window(w);
        return -1;
    }
    *pw = w;
    return 0;
}

static int post(void (*fill)(unsigned char *, int)) {
    screen_buffer_t bufs[2] = { NULL, NULL };
    unsigned char *bp = NULL;
    int stride = 0, rect[4] = { 0, 0, HUD_W, HUD_H };
    if (!g_win) return -1;
    if (screen_get_window_property_pv(g_win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)bufs) != 0
        || !bufs[0]
        || screen_get_buffer_property_pv(bufs[0], SCREEN_PROPERTY_POINTER, (void **)&bp) != 0
        || !bp
        || screen_get_buffer_property_iv(bufs[0], SCREEN_PROPERTY_STRIDE, &stride) != 0) {
        static unsigned failures = 0;
        if (failures++ % 100u == 0)
            fprintf(stderr, "hud: no window buffer errno=%d (%u)\n", errno, failures);
        return -1;
    }
    if (fill != fill_mirror) g_gate.have = 0;
    fill(bp, stride);
    return screen_post_window(g_win, bufs[0], 1, rect, 0);
}

static void fill_blank(unsigned char *bp, int stride) {
    hud_compose_blank(bp, stride);
}

static void dump(const unsigned char *bp, int stride) {
    char path[96];
    FILE *f;
    int x, y;
    snprintf(path, sizeof(path), "/mnt/ota/modkit/Logs/HudTest-%d.ppm", g_dumps + 1);
    f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "hud: test picture %s not written errno=%d\n", path, errno);
        g_dumps = 99;
        return;
    }
    fprintf(f, "P6 %d %d 255\n", HUD_W, HUD_H);
    for (y = 0; y < HUD_H; y++)
        for (x = 0; x < HUD_W; x++) {
            const unsigned char *q = bp + (size_t)y * stride + (size_t)x * 4;
            fputc(q[2], f); fputc(q[1], f); fputc(q[0], f);
        }
    fclose(f);
    g_dumps++;
    fprintf(stderr, "%s hud: test picture %s written (what our window \"" HUD_ID "\" carries)\n", log_stamp(), path);
}

static void fill_picture(unsigned char *bp, int stride) {
    hud_compose_blank(bp, stride);
    if (g_number)
        hud_compose_number(bp, stride, g_last_rgba, g_last_w, g_last_h, g_num_text, g_num_top, g_num_alpha);
    else
        hud_compose_picture(bp, stride, g_last_rgba, g_last_w, g_last_h);
    if (g_force && g_dumps < 3 && g_turn_pictures == 45) dump(bp, stride);
}

static void fill_mirror(unsigned char *bp, int stride) {
    int y, n = (g_psize[0] < HUD_W ? g_psize[0] : HUD_W) * 4;
    if (g_psize[0] < HUD_W || g_psize[1] < HUD_H) hud_compose_blank(bp, stride);
    if (g_ring) {               /* put together in our own memory: a window's is slow to read */
        static unsigned char pic[HUD_W * HUD_H * 4];
        static int said = 0;
        hud_compose_blank(pic, HUD_W * 4);
        for (y = 0; y < HUD_H && y < g_psize[1]; y++)
            memcpy(pic + (size_t)y * HUD_W * 4, g_pp + (size_t)y * g_pstride, (size_t)n);
        y = hud_compose_ring(pic, HUD_W * 4, g_ring) ? g_ring : -g_ring;
        if (y != said)
            fprintf(stderr, "%s hud: a roundabout, exit %d: %s\n", log_stamp(), g_ring,
                    y > 0 ? "ring beside Audi's distance" : "no ring, Audi's picture is more than a line of text");
        said = y;
        for (y = 0; y < HUD_H; y++)
            memcpy(bp + (size_t)y * stride, pic + (size_t)y * HUD_W * 4, (size_t)HUD_W * 4);
        return;
    }
    for (y = 0; y < HUD_H && y < g_psize[1]; y++)
        memcpy(bp + (size_t)y * stride, g_pp + (size_t)y * g_pstride, (size_t)n);
}

/* A new window of ours is the newest registration of the ID. */
static void make_ours(const char *why) {
    screen_window_t w = NULL;
    if (create_window(&w) != 0) return;
    if (g_win) screen_destroy_window(g_win);
    g_win = w;
    g_made_at = now_s();
    g_last_mirror = 0.0;
    g_blank_posted = 0;
    g_makes++;
    /* every one of the first 40, then every 20th: a drive has a few hundred */
    if (g_makes <= 40 || g_makes % 20 == 0)
        fprintf(stderr, "%s hud: our window \"%s\" %dx%d made (%d, %s) pid %d\n", log_stamp(), HUD_ID, HUD_W, HUD_H,
                g_makes, why, (int)getpid());
    if (g_showing && g_last_rgba && g_size_ok) post(fill_picture);
    else { post(fill_blank); g_blank_posted = 1; }
}

static void retake_if_due(void) {
    const char *why = g_retake;
    if (!why) return;
    if (g_win && now_s() - g_made_at < (g_showing ? RETAKE_MIN_S : RETAKE_IDLE_S)) return;   /* stays due */
    g_retake = NULL;
    make_ours(why);
}

/* ---- Audi's window ---- */
static void drop_pixmap(void) {
    if (g_pix) screen_destroy_pixmap(g_pix);
    g_pix = NULL; g_pbuf = NULL; g_pp = NULL;
    g_psize[0] = g_psize[1] = 0;
}

static void take_audi(screen_window_t w, int pid) {
    int sz[2] = { 0, 0 }, fmt = SCREEN_FORMAT_RGBA8888, pu = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE;
    int again = g_audi != NULL;
    screen_get_window_property_iv(w, SCREEN_PROPERTY_BUFFER_SIZE, sz);
    g_audi = w;
    g_audi_pid = pid;
    g_size_ok = sz[0] == HUD_W && sz[1] == HUD_H;
    fprintf(stderr, "%s hud: Audi's window \"%s\" pid %d buffer %dx%d%s%s\n", log_stamp(), HUD_ID, pid, sz[0], sz[1],
            g_size_ok ? "" : " (not 480x240: mirrored only, no picture of ours)",
            again ? ", a new one" : "");
    if (!(g_pix && sz[0] == g_psize[0] && sz[1] == g_psize[1])) {
        drop_pixmap();
        if (sz[0] > 0 && sz[1] > 0 && screen_create_pixmap(&g_pix, g_wm) == 0) {
            screen_set_pixmap_property_iv(g_pix, SCREEN_PROPERTY_FORMAT, &fmt);
            screen_set_pixmap_property_iv(g_pix, SCREEN_PROPERTY_USAGE, &pu);
            screen_set_pixmap_property_iv(g_pix, SCREEN_PROPERTY_BUFFER_SIZE, sz);
            if (screen_create_pixmap_buffer(g_pix) != 0
                || screen_get_pixmap_property_pv(g_pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&g_pbuf) != 0
                || screen_get_buffer_property_pv(g_pbuf, SCREEN_PROPERTY_POINTER, (void **)&g_pp) != 0
                || !g_pp
                || screen_get_buffer_property_iv(g_pbuf, SCREEN_PROPERTY_STRIDE, &g_pstride) != 0) {
                fprintf(stderr, "hud: pixmap buffer failed errno=%d, no mirroring\n", errno);
                drop_pixmap();
            } else {
                g_psize[0] = sz[0];
                g_psize[1] = sz[1];
            }
        } else {
            fprintf(stderr, "hud: create_pixmap failed errno=%d, no mirroring\n", errno);
            g_pix = NULL;
        }
    }
    /* without a way to read Audi's picture ours would only blank the display: leave it Audi's */
    if (!g_pp) {
        if (g_win && !g_force) {
            screen_destroy_window(g_win);
            g_win = NULL;
            fprintf(stderr, "hud: our window given up (Audi's picture cannot be read)\n");
        }
        g_retake = NULL;
        return;
    }
    g_retake = again ? "Audi's window is new" : "after Audi's window";
}

void hud_output_init(screen_context_t ctx) {
    const char *e = getenv("CR_HUD"), *n = getenv("CR_HUD_NUMBER"), *a = getenv("CR_HUD_AUDI");
    g_ctx = ctx;
    g_on = !(e && e[0] == '0');
    g_force = e && e[0] == '2';
    g_number = n && n[0] == '1';
    g_audi_arrow = a && a[0] == '1';
    fprintf(stderr, "hud: %s\n", !g_on ? "off (CR_HUD=0)"
            : g_force ? "test: our window \"" HUD_ID "\" is made without Audi's as well (CR_HUD=2)"
            : "on where Audi's navigation has a window \"" HUD_ID "\" (head-up display)");
    if (g_on && g_audi_arrow) fprintf(stderr, "hud: Audi's own arrow during a turn too (CR_HUD_AUDI=1)\n");
    else if (g_on) fprintf(stderr, "hud: the distance to the turn as a %s\n", g_number ? "number (CR_HUD_NUMBER=1)" : "bar");
    if (g_on && g_force) {
        g_size_ok = 1;
        make_ours("test, no window of Audi's");
    }
}

void hud_output_event(screen_context_t wm, int type, screen_window_t w) {
    char wid[64] = "";
    int pid = -1;
    if (!g_on || !w) return;
    g_wm = wm;
    if (type == SCREEN_EVENT_CLOSE) {
        int i;
        for (i = 0; i < g_seen_n; i++)
            if (g_seen[i] == w) g_seen[i] = NULL;
        if (w == g_audi) {
            fprintf(stderr, "%s hud: Audi's window closed\n", log_stamp());
            g_audi = NULL;
            if (g_win) { post(fill_blank); g_blank_posted = 1; }
        }
        return;
    }
    if (w == g_audi) {
        /* Audi's window changed something: it may be registered anew and ours out of its place */
        if (type == SCREEN_EVENT_PROPERTY) {
            g_audi_changes++;
            if (g_audi_changes <= 40 || g_audi_changes % 50 == 0)
                fprintf(stderr, "%s hud: Audi's window changed (%d)\n", log_stamp(), g_audi_changes);
            if (g_win && g_pp && !g_alone) g_retake = "Audi's window changed";
        }
        return;
    }
    /* a window not known yet: every CREATE, and PROPERTY events while Audi's is not found */
    if (type != SCREEN_EVENT_CREATE) {
        int i;
        if (g_audi) return;
        for (i = 0; i < g_seen_n; i++) if (g_seen[i] == w) return;
    }
    if (screen_get_window_property_cv(w, SCREEN_PROPERTY_ID_STRING, (int)sizeof(wid) - 1, wid) != 0) return;
    if (strcmp(wid, HUD_ID) != 0 && strcmp(wid, HUD_ALIAS) != 0) {
        /* A window without a name yet is looked at again: Audi's gets "A60" only after it exists, and
         * one remembered here before that was never looked at again (FranzMaier's A6, P2873,
         * 2026-12-12: Audi's head-up display window not found in a 17-minute drive). */
        if (wid[0] && g_seen_n < (int)(sizeof(g_seen) / sizeof(g_seen[0]))) g_seen[g_seen_n++] = w;
        return;
    }
    screen_get_window_property_iv(w, SCREEN_PROPERTY_OWNER_PID, &pid);
    if (pid == (int)getpid()) return;
    /*
     * Not every other window "60" is Audi's. Whenever a window registers for the display while the display
     * shows a route, the display manager makes a window "60" of its own and closes it within milliseconds
     * (S6, anim10 and anim11). anim11 took that one for Audi's new window and forgot Audi's when it closed:
     * from the first turn on nothing was mirrored and the display lost arrow and distance between the turns.
     * Audi's window belongs to the navigation, the process the box window belongs to; while that one is
     * not known, a window of another process does not put a window of Audi's out that is still there.
     */
    {
        int nav = box_output_audi_pid();
        if (nav > 0 ? pid != nav : (g_audi != NULL && pid != g_audi_pid)) {
            if (g_others++ < 10 || g_others % 50 == 0)
                fprintf(stderr, "%s hud: a window \"%s\" of process %d, not the navigation's (%d): left alone (%u)\n",
                        log_stamp(), wid, pid, nav > 0 ? nav : g_audi_pid, g_others);
            return;
        }
    }
    g_alone = strcmp(wid, HUD_ALIAS) == 0;
    if (g_alone)
        fprintf(stderr, "hud: Audi's window has the name \"" HUD_ALIAS "\" (the navigation hook renamed it): ours is the only \"" HUD_ID "\"\n");
    take_audi(w, pid);
}

int hud_output_searching(void) {
    return g_on && g_audi == NULL;
}

void hud_output_set_distance(const char *text, int at_top, float alpha) {
    strncpy(g_num_text, text ? text : "", sizeof(g_num_text) - 1);
    g_num_text[sizeof(g_num_text) - 1] = '\0';
    g_num_top = at_top;
    g_num_alpha = alpha;
}

static int g_turns_on = 1;              /* CMD_HUD_TURNS: our turn pictures on the display, or Audi's only */

void hud_output_set_turns(int on) {
    on = on ? 1 : 0;
    if (on == g_turns_on) return;
    g_turns_on = on;
    fprintf(stderr, "%s hud: %s (cockpit menu)\n", log_stamp(),
            on ? "our turn pictures on the head-up display again" : "Audi's picture only on the head-up display");
    if (!on && g_showing) hud_output_mirror();   /* Audi's picture from now on, also during this turn */
}

void hud_output_post_picture(const unsigned char *rgba, int w, int h) {
    if (!g_on) return;
    guide_end_look(&g_end, now_s());
    if (!g_win && !g_retake) return;
    if (!g_size_ok || !g_turns_on || g_audi_arrow) { hud_output_mirror(); return; }
    g_last_rgba = rgba; g_last_w = w; g_last_h = h;
    if (!g_showing) {
        g_showing = 1;
        g_turn_pictures = 0;
        fprintf(stderr, "%s hud: shows the turn (%u pictures, %u mirrored frames and %d windows of ours so far)\n",
                log_stamp(), g_pictures, g_mirrors, g_makes);
        if (g_audi && g_pp && !g_alone) g_retake = "a turn begins";
    } else if (g_audi && g_pp && !g_alone && !g_retake && now_s() - g_made_at >= RETAKE_TURN_S) {
        g_retake = "a turn shows";
    }
    retake_if_due();
    if (!g_win) return;
    g_turn_pictures++;
    if (post(fill_picture) == 0) g_pictures++;
    g_blank_posted = 0;
}

void hud_output_mirror(void) {
    double t;
    int hold;
    if (!g_on) return;
    retake_if_due();
    if (!g_win) return;
    hold = guide_end_look(&g_end, now_s());
    if (g_showing) {
        g_showing = 0;
        g_last_mirror = 0.0;
        fprintf(stderr, "%s hud: shows Audi's picture (mirror)\n", log_stamp());
    }
    t = now_s();
    if (t - g_last_mirror < 0.05) return;
    g_last_mirror = t;
    if (g_audi && g_pp) {
        if (screen_read_window(g_audi, g_pbuf, 0, NULL, 0) == 0) {
            int px = g_psize[0] < HUD_W ? g_psize[0] : HUD_W, rows = g_psize[1] < HUD_H ? g_psize[1] : HUD_H;
            if (hold) {
                guide_end_saw(&g_end, guide_window_empty(g_pp, g_pstride, px, rows, 2), t);
                hold = g_end.holding;
            }
            if (hold) {
                if (!g_held) fprintf(stderr, "%s hud: the phone stopped guiding, black until Audi's window is empty\n", log_stamp());
                g_held = 1;
                if (!g_blank_posted) { post(fill_blank); g_blank_posted = 1; }
                return;
            }
            if (g_held) fprintf(stderr, "%s hud: Audi's picture again\n", log_stamp());
            g_held = 0;
            g_blank_posted = 0;
            if (t - g_ring_at >= 0.2) {
                int ring = g_end.phone && g_turns_on && !g_audi_arrow ? exit_ring_read() : 0;
                g_ring_at = t;
                if (ring != g_ring) g_gate.have = 0;
                g_ring = ring;
            }
            if (!mirror_due(&g_gate, mirror_key(g_pp, g_pstride, px, 0, rows, MIRROR_ROW_STEP), t)) return;
            if (post(fill_mirror) != 0) g_gate.have = 0;
            else if (g_mirrors++ == 0)
                fprintf(stderr, "%s hud: first mirrored frame posted\n", log_stamp());
            return;
        }
        if (g_read_failures++ % 100u == 0)
            fprintf(stderr, "hud: read_window failed errno=%d (%u)\n", errno, g_read_failures);
    }
    if (!g_blank_posted) {
        post(fill_blank);
        g_blank_posted = 1;
    }
}

void hud_output_shutdown(void) {
    drop_pixmap();
    g_audi = NULL;
    if (g_win) screen_destroy_window(g_win);
    g_win = NULL;
}

#endif /* PLATFORM_MH2P */
