/*
 * box_output_start_test.c - does box_output.c (with hud_output.c) find Audi's
 * box window and head-up display window when the navigation makes them at an
 * unlucky moment? On the build machine: make boxstarttest.
 *
 * The stand-in for Screen here tells a window manager context only of what
 * changes while it is open, and its list of windows is not readable: both as
 * on the unit (an S6, P2873, 2026-12-27: neither window found in one start, the
 * box empty between the turns until the MMI restarted). Making a window takes
 * 150 ms, the time in which the navigation finishes in the case "gap".
 *
 * "mirror" and "mirrorplain" (Audi's windows found and standing still): are
 * they copied only when they changed? "mirrorplain" has no annotation row that
 * counts Audi's frames. "selfcheck" and "selfcheckown": is display 2 read
 * while our turn is up only where Audi's window could take the box back?
 * The cases "ours", "audi" and "audicmd" ask which picture the head-up display
 * gets during a turn: the renderer's, or with CR_HUD_AUDI=1 Audi's, also after
 * the Java side's CMD_HUD_TURNS "on".
 *
 * "guideend": the phone stops guiding (/tmp/komo_follow goes). Does the
 * head-up display stay black until Audi's window is empty, for a limited time,
 * and show the next turn, the phone's and Audi's guidance at once?
 *
 * "exitring": Audi shows a distance alone while waze_nav says a roundabout's
 * exit by its number. Is there a ring beside it then, and never otherwise?
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "screen_min.h"
#include "box_output.h"
#include "hud_output.h"

#define NAV 4242
#define DM 77

struct _screen_buffer { unsigned char *p; int stride, w, h; };
struct _screen_window { int pid, alive, sz[2]; char id[16]; struct _screen_buffer buf[2]; };
struct _screen_pixmap { int sz[2]; struct _screen_buffer buf; };
struct _screen_event { int type; screen_window_t win; };
struct queued { int type; screen_window_t win; };
struct _screen_context { int type; struct queued q[256]; int head, tail; };

/* what the navigation (and the display manager) does, and when */
struct step { double at; int win; int type; const char *id; int pid; int silent; };

static const struct step gap[] = {
    { 0.30, 0, SCREEN_EVENT_CREATE, "", NAV, 0 }, { 0.30, 0, SCREEN_EVENT_PROPERTY, "A20", NAV, 0 },
    { 0.35, 1, SCREEN_EVENT_CREATE, "", NAV, 0 }, { 0.36, 1, SCREEN_EVENT_PROPERTY, "A60", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step hudgap[] = {   /* the box window changes once more later: only the display's was lost */
    { 0.30, 0, SCREEN_EVENT_CREATE, "A20", NAV, 0 }, { 0.35, 1, SCREEN_EVENT_CREATE, "A60", NAV, 0 },
    { 0.80, 0, SCREEN_EVENT_PROPERTY, "A20", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step hudfirst[] = {
    { 0.20, 1, SCREEN_EVENT_CREATE, "A60", NAV, 0 }, { 0.30, 0, SCREEN_EVENT_CREATE, "A20", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step silent[] = {   /* the display's window gets its name without an event */
    { 0.20, 1, SCREEN_EVENT_CREATE, "", NAV, 0 }, { 0.30, 0, SCREEN_EVENT_CREATE, "A20", NAV, 0 },
    { 0.70, 1, SCREEN_EVENT_PROPERTY, "A60", NAV, 1 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step late[] = {     /* after the wait is over */
    { 1.60, 0, SCREEN_EVENT_CREATE, "A20", NAV, 0 }, { 1.60, 1, SCREEN_EVENT_CREATE, "A60", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step again[] = {    /* closed and made anew; before that, the display manager's own "60" */
    { 0.30, 0, SCREEN_EVENT_CREATE, "20", NAV, 0 }, { 0.31, 1, SCREEN_EVENT_CREATE, "60", NAV, 0 },
    { 0.70, 4, SCREEN_EVENT_CREATE, "60", DM, 0 }, { 0.71, 4, SCREEN_EVENT_CLOSE, "60", DM, 0 },
    { 0.90, 0, SCREEN_EVENT_CLOSE, "20", NAV, 0 }, { 0.90, 1, SCREEN_EVENT_CLOSE, "60", NAV, 0 },
    { 1.10, 2, SCREEN_EVENT_CREATE, "A20", NAV, 0 }, { 1.10, 3, SCREEN_EVENT_CREATE, "A60", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step mirror[] = {   /* not earlier: a window from before the context is not told here (see screen_create_context) */
    { 0.30, 0, SCREEN_EVENT_CREATE, "A20", NAV, 0 }, { 0.30, 1, SCREEN_EVENT_CREATE, "A60", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step own[] = {
    { 0.30, 0, SCREEN_EVENT_CREATE, "20", NAV, 0 }, { 0.30, 1, SCREEN_EVENT_CREATE, "60", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };
static const struct step nohud[] = {
    { 0.30, 0, SCREEN_EVENT_CREATE, "A20", NAV, 0 }, { -1, 0, 0, 0, 0, 0 } };

static const struct { const char *name; const struct step *s; int hud; } cases[] = {
    { "gap", gap, 1 }, { "hudgap", hudgap, 1 }, { "hudfirst", hudfirst, 1 }, { "silent", silent, 1 },
    { "late", late, 1 }, { "again", again, 1 }, { "nohud", nohud, 0 }, { "mirror", mirror, 1 },
    { "mirrorplain", mirror, 1 }, { "selfcheck", mirror, 1 }, { "selfcheckown", own, 1 },
    { "ours", mirror, 1 }, { "audi", mirror, 1 }, { "audicmd", mirror, 1 },
    { "guideend", mirror, 1 }, { "exitring", mirror, 1 } };

static const struct step *g_steps;
static int g_next = 0;
static struct _screen_window g_w[8];
static struct _screen_context *g_ctxs[16];
static double g_t0;
static int g_posts[2], g_display_reads = 0;     /* our windows "20" and "60" posted; display 2 read */
static screen_window_t g_posted[2];
static int g_coloured = 0;                      /* pictures with a colour in them posted to our window "60" */
static struct _screen_display { int id; } g_disp2 = { 2 };

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
static void nap(int ms) { struct timespec t = { 0, ms * 1000000L }; nanosleep(&t, NULL); }
static void alloc_buf(struct _screen_buffer *b, int w, int h) {
    b->w = w; b->h = h; b->stride = w * 4 + 64;
    b->p = (unsigned char *)calloc((size_t)b->stride * (size_t)(h ? h : 1), 1);
}
static void tell(int type, screen_window_t w) {
    int i;
    for (i = 0; i < 16; i++)
        if (g_ctxs[i] && g_ctxs[i]->tail < 256) {
            g_ctxs[i]->q[g_ctxs[i]->tail].type = type;
            g_ctxs[i]->q[g_ctxs[i]->tail++].win = w;
        }
}
static void play(void) {
    while (g_steps[g_next].at >= 0 && now() - g_t0 >= g_steps[g_next].at) {
        const struct step *s = &g_steps[g_next++];
        struct _screen_window *w = &g_w[s->win];
        if (s->type == SCREEN_EVENT_CREATE) {
            int hud = s->win == 1 || s->win >= 3;
            w->sz[0] = hud ? 480 : 858; w->sz[1] = hud ? 240 : 322;
            alloc_buf(&w->buf[0], w->sz[0], w->sz[1]);
        }
        w->alive = s->type != SCREEN_EVENT_CLOSE;
        w->pid = s->pid;
        strcpy(w->id, s->id);
        if (!s->silent) tell(s->type, w);
    }
}

void cr_watchdog_alive(void) { }

int screen_create_context(screen_context_t *p, int f) {
    int i;
    play();         /* what was before is not told */
    *p = (screen_context_t)calloc(1, sizeof(struct _screen_context));
    (*p)->type = f;
    if (f == SCREEN_WINDOW_MANAGER_CONTEXT)
        for (i = 0; i < 16; i++) if (!g_ctxs[i]) { g_ctxs[i] = *p; break; }
    return 0;
}
int screen_destroy_context(screen_context_t c) {
    int i;
    play();
    for (i = 0; i < 16; i++) if (g_ctxs[i] == c) g_ctxs[i] = NULL;
    free(c);
    return 0;
}
int screen_flush_context(screen_context_t c, int f) { (void)c; (void)f; return 0; }
int screen_create_window(screen_window_t *p, screen_context_t c) {
    (void)c;
    nap(150);
    play();
    *p = (screen_window_t)calloc(1, sizeof(struct _screen_window));
    (*p)->pid = (int)getpid(); (*p)->alive = 1;
    tell(SCREEN_EVENT_CREATE, *p);
    return 0;
}
int screen_create_window_buffers(screen_window_t w, int n) {
    int i;
    for (i = 0; i < n && i < 2; i++) alloc_buf(&w->buf[i], w->sz[0], w->sz[1]);
    return 0;
}
int screen_destroy_window(screen_window_t w) { w->alive = 0; tell(SCREEN_EVENT_CLOSE, w); return 0; }
int screen_get_window_property_iv(screen_window_t w, int p, int *v) {
    if (!w->alive) return -1;
    if (p == SCREEN_PROPERTY_OWNER_PID) { *v = w->pid; return 0; }
    if (p == SCREEN_PROPERTY_BUFFER_SIZE || p == SCREEN_PROPERTY_SIZE) { v[0] = w->sz[0]; v[1] = w->sz[1]; return 0; }
    return -1;
}
int screen_set_window_property_cv(screen_window_t w, int p, int l, const char *v) {
    if (p == SCREEN_PROPERTY_ID_STRING && l < (int)sizeof(w->id)) { memcpy(w->id, v, (size_t)l); w->id[l] = 0; }
    return 0;
}
int screen_set_window_property_iv(screen_window_t w, int p, const int *v) {
    if (p == SCREEN_PROPERTY_SIZE || p == SCREEN_PROPERTY_BUFFER_SIZE) { w->sz[0] = v[0]; w->sz[1] = v[1]; }
    return 0;
}
int screen_get_window_property_cv(screen_window_t w, int p, int l, char *v) {
    if (p != SCREEN_PROPERTY_ID_STRING || !w->alive) return -1;
    strncpy(v, w->id, (size_t)l);
    return 0;
}
int screen_get_window_property_pv(screen_window_t w, int p, void **v) {
    if (p != SCREEN_PROPERTY_RENDER_BUFFERS) return -1;
    v[0] = &w->buf[0]; v[1] = &w->buf[1];
    return 0;
}
int screen_get_context_property_iv(screen_context_t c, int p, int *v) {
    (void)c;
    if (p != SCREEN_PROPERTY_DISPLAY_COUNT) return -1;
    *v = 1;
    return 0;
}
int screen_get_context_property_pv(screen_context_t c, int p, void **v) {
    (void)c;
    if (p != SCREEN_PROPERTY_DISPLAYS) return -1;
    *v = &g_disp2;
    return 0;
}
int screen_get_display_property_iv(screen_display_t d, int p, int *v) {
    if (p == SCREEN_PROPERTY_ID) *v = d->id;
    else if (p == SCREEN_PROPERTY_SIZE) { v[0] = 1920; v[1] = 722; }
    else return -1;
    return 0;
}
int screen_create_pixmap(screen_pixmap_t *p, screen_context_t c) {
    (void)c;
    *p = (screen_pixmap_t)calloc(1, sizeof(struct _screen_pixmap));
    return 0;
}
int screen_create_pixmap_buffer(screen_pixmap_t p) { alloc_buf(&p->buf, p->sz[0], p->sz[1]); return 0; }
int screen_destroy_pixmap(screen_pixmap_t p) { free(p->buf.p); free(p); return 0; }
int screen_set_pixmap_property_iv(screen_pixmap_t p, int n, const int *v) {
    if (n == SCREEN_PROPERTY_BUFFER_SIZE) { p->sz[0] = v[0]; p->sz[1] = v[1]; }
    return 0;
}
int screen_get_pixmap_property_pv(screen_pixmap_t p, int n, void **v) {
    if (n != SCREEN_PROPERTY_RENDER_BUFFERS) return -1;
    *v = &p->buf;
    return 0;
}
int screen_get_buffer_property_pv(screen_buffer_t b, int p, void **v) {
    if (p != SCREEN_PROPERTY_POINTER) return -1;
    *v = b->p;
    return 0;
}
int screen_get_buffer_property_iv(screen_buffer_t b, int p, int *v) {
    if (p != SCREEN_PROPERTY_STRIDE) return -1;
    *v = b->stride;
    return 0;
}
int screen_read_window(screen_window_t w, screen_buffer_t b, int n, const int *r, int f) {
    (void)n; (void)r; (void)f;
    if (!w->alive || b->w != w->sz[0] || b->h != w->sz[1]) return -1;
    memcpy(b->p, w->buf[0].p, (size_t)b->stride * (size_t)b->h);
    return 0;
}
int screen_create_event(screen_event_t *p) { *p = (screen_event_t)calloc(1, sizeof(struct _screen_event)); return 0; }
int screen_destroy_event(screen_event_t e) { free(e); return 0; }
int screen_get_event(screen_context_t c, screen_event_t e, unsigned long long t) {
    double end = now() + t / 1e9;
    e->type = SCREEN_EVENT_NONE; e->win = NULL;
    for (;;) {
        play();
        if (c->head < c->tail) { e->type = c->q[c->head].type; e->win = c->q[c->head++].win; return 0; }
        if (now() >= end) return 0;
        nap(1);
    }
}
int screen_get_event_property_iv(screen_event_t e, int p, int *v) {
    if (p != SCREEN_PROPERTY_TYPE) return -1;
    *v = e->type;
    return 0;
}
int screen_get_event_property_pv(screen_event_t e, int p, void **v) {
    if (p != SCREEN_PROPERTY_WINDOW || !e->win) return -1;
    *v = e->win;
    return 0;
}
int screen_post_window(screen_window_t w, screen_buffer_t b, int n, const int *r, int f) {
    int hud = !strcmp(w->id, "60");
    (void)b; (void)n; (void)r; (void)f;
    g_posts[hud]++; g_posted[hud] = w;
    if (hud) {
        int x, y, c = 0;
        for (y = 0; y < w->sz[1]; y++)
            for (x = 0; x < w->sz[0] * 4; x++) if (x % 4 != 3) c |= w->buf[0].p[(size_t)y * w->buf[0].stride + (size_t)x];
        g_coloured += c != 0;
    }
    return 0;
}
int screen_read_display(screen_display_t d, screen_buffer_t b, int n, const int *r, int f) {
    g_display_reads++;
    (void)d; (void)b; (void)n; (void)r; (void)f;
    return -1;
}

/* Audi draws: a small block in box and display, and its frame counted in the box's annotation row (bytes 3 and 4). */
static void audi_draws(int plain, int value, int x, int y) {
    int i, k;
    for (i = 0; i < 2; i++) {
        struct _screen_buffer *b = &g_w[i].buf[0];
        for (k = 0; k < 8; k++) memset(b->p + (size_t)(y + k) * b->stride + (size_t)x * 4, value, 5 * 4);
    }
    if (!plain) {
        unsigned char *row = g_w[0].buf[0].p + (size_t)320 * g_w[0].buf[0].stride;
        row[2] = 0x41; row[1] = 0x0b; row[0] = 0x08; row[4 + 2]++; row[7 * 4 + 0] = 0x26;
    }
}
static void turn_for(double s, void (*what)(void)) {
    double t = now();
    while (now() - t < s) { what(); nap(30); }
}
static void mirrors(void) { box_output_mirror(); hud_output_mirror(); }
static unsigned char g_turn[288 * 160 * 4];
static void turns(void) { box_output_post_picture(g_turn, 288, 160); hud_output_post_picture(g_turn, 288, 160); }
static int shown(int x, int y, int value) {     /* is the block in both of our windows? */
    int i;
    for (i = 0; i < 2; i++)
        if (!g_posted[i] || g_posted[i]->buf[0].p[(size_t)y * g_posted[i]->buf[0].stride + (size_t)x * 4] != value) return 0;
    return 1;
}
static int mirror_case(int plain) {
    int bad = 0, i;
    turn_for(0.5, mirrors);
    audi_draws(plain, 90, 100, 101);
    turn_for(0.2, mirrors);
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL %s: ", plain ? "mirrorplain" : "mirror"); printf(__VA_ARGS__); printf("\n"); } } while (0)
    CHECK(shown(100, 101, 90), "Audi's picture is not in ours");
    g_posts[0] = g_posts[1] = 0;
    turn_for(3.0, mirrors);
    CHECK(g_posts[0] <= 4 && g_posts[1] <= 4, "standing still for 3 s, copied %d (box) and %d (display) times", g_posts[0], g_posts[1]);
    CHECK(g_posts[0] >= 1 && g_posts[1] >= 1, "not copied anew now and then: %d and %d", g_posts[0], g_posts[1]);
    for (i = 0; i < 6; i++) {       /* each change is there at the next look */
        audi_draws(plain, 100 + i, 40 + 60 * i, 60 + 21 * i);
        turn_for(0.13, mirrors);
        CHECK(shown(40 + 60 * i, 60 + 21 * i, 100 + i), "change %d does not show", i);
    }
    turn_for(0.2, turns);
    CHECK(!shown(100, 101, 90), "our turn is not there");
    turn_for(0.13, mirrors);        /* Audi's picture did not change, ours did */
    CHECK(shown(100, 101, 90), "Audi's picture is not back after our turn");
    return bad;
}

static void audi_empties(void) {
    int y;
    for (y = 0; y < 240; y++) memset(g_w[1].buf[0].p + (size_t)y * g_w[1].buf[0].stride, 0, 480 * 4);
}
static const char *g_guide;
static void guide(const char *text) {           /* what the JAR writes; NULL: takes the file away */
    FILE *f;
    if (!text) { remove(g_guide); return; }
    f = fopen(g_guide, "w");
    if (f) { fputs(text, f); fclose(f); }
}
static int hud_shows(int x, int y, int value) {
    return g_posted[1] && g_posted[1]->buf[0].p[(size_t)y * g_posted[1]->buf[0].stride + (size_t)x * 4] == value;
}
static int guide_end_case(void) {
    int bad = 0;
#undef CHECK
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL guideend: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
    guide(NULL);
    turn_for(0.5, mirrors);
    audi_draws(0, 60, 100, 101);
    turn_for(0.13, mirrors);
    CHECK(hud_shows(100, 101, 60), "without the phone's guidance Audi's picture is not there");
    guide("1");
    turn_for(0.2, turns);
    turn_for(0.13, mirrors);        /* the next turn is far away: Audi's picture, as ever */
    CHECK(hud_shows(100, 101, 60), "between two turns Audi's picture is not there");

    turn_for(0.2, turns);           /* the end, our turn showing */
    guide(NULL);
    g_coloured = 0;
    turn_for(0.4, mirrors);
    audi_draws(0, 70, 100, 101);    /* the pair handed back */
    turn_for(0.4, mirrors);
    audi_empties();
    turn_for(0.13, mirrors);
    CHECK(g_coloured == 0, "%d pictures of Audi's after the phone's end", g_coloured);
    CHECK(hud_shows(100, 101, 0), "not black after the phone's end");
    turn_for(0.4, mirrors);
    audi_draws(0, 80, 100, 101);    /* empty for a while, then something new */
    turn_for(0.13, mirrors);
    CHECK(hud_shows(100, 101, 80), "Audi's new picture does not show once its window was empty");

    guide("1");                     /* the end, Audi's picture showing (a turn without a distance) */
    turn_for(0.2, mirrors);
    guide(NULL);
    turn_for(0.1, mirrors);
    g_coloured = 0;
    turn_for(2.4, mirrors);
    CHECK(g_coloured == 0 && hud_shows(100, 101, 0), "not black after the phone's end without a turn (%d pictures)", g_coloured);
    turn_for(0.8, mirrors);         /* Audi's window never empty */
    CHECK(hud_shows(100, 101, 80), "black for longer than the limit");

    guide("1"); turn_for(0.2, turns); guide(NULL); turn_for(0.2, mirrors);
    guide("1"); turn_for(0.13, mirrors);
    CHECK(hud_shows(100, 101, 80), "the phone guides again, still black");
    guide(NULL); turn_for(0.2, mirrors);
    guide("0"); turn_for(0.13, mirrors);
    CHECK(hud_shows(100, 101, 80), "Audi guides, still black");
    guide(NULL); turn_for(0.13, mirrors);
    CHECK(hud_shows(100, 101, 80), "black after Audi's own guidance");
    guide("1"); turn_for(0.2, turns); guide(NULL); turn_for(0.2, mirrors);
    memset(g_turn, 255, sizeof(g_turn));
    g_coloured = 0;
    turns();
    CHECK(g_coloured == 1, "a new turn does not show at once");
    guide("10"); turn_for(0.2, turns); guide(NULL); turn_for(0.13, mirrors);
    CHECK(hud_shows(100, 101, 80), "black though the display was not the phone's");
    guide(NULL);
    return bad;
}

#define REC(type, junction, road) "@waze_nav\nwaze_nav:n:1\nsession_active:b:true\nsource_supports_rg:n:1\nroute_state:n:1\n" \
    "dist_to_maneuver:n:850\nslot_count:n:1\ncurrent_slot:n:0\nslot_0_type:n:" type "\nslot_0_iap_idx:n:1001\n" \
    "slot_0_driving_side:n:0\nslot_0_junction_type:n:" junction "\nslot_0_exit_angle:n:0\n" road \
    "lane_active:b:false\ndistance_remaining:n:0\ntime_remaining:n:0\n\n\n"
static const char *g_state = "out/box_output_start_test_state";
static void state(const char *text) {
    FILE *f = fopen(g_state, "w");
    if (f) { fputs(text, f); fclose(f); }
}
static int ring_shows(void) {                   /* anything left of Audi's distance */
    int x, y;
    if (!g_posted[1]) return -1;
    for (y = 90; y < 170; y++) for (x = 0; x < 100; x++) if (hud_shows(x, y, 255)) return 1;
    return 0;
}
static int exit_ring_case(void) {
    static const struct { const char *what, *text; } NO[] = {
        { "a turn", REC("1", "0", "") }, { "straight on", REC("3", "0", "") }, { "a ring with its angle", REC("28", "1", "") },
        { "no number", REC("3", "1", "slot_0_road:s:Exit \n") }, { "a street", REC("3", "1", "slot_0_road:s:Exit 2a\n") },
        { "a number too high", REC("3", "1", "slot_0_road:s:Exit 20\n") }, { "nothing", "" },
        { "half a record", "@waze_nav\nwaze_nav:n:1\nsource_supports_rg:n:1\nslot_0_type:n:3\nslot_0_junction_type:n:1\nslot_0_road:s:Exit 2\n" },
        { "the phone's record", "session_active:b:true\nsource_supports_rg:n:1\nslot_0_type:n:3\nslot_0_junction_type:n:1\nslot_0_road:s:Exit 2\ntime_remaining:n:0\n" } };
    int bad = 0;
    unsigned i;
#undef CHECK
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL exitring: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
    guide("1");
    state("");
    turn_for(0.5, mirrors);
    audi_draws(0, 60, 100, 150);
    turn_for(0.3, mirrors);
    CHECK(hud_shows(100, 150, 60) && ring_shows() == 0, "a ring without waze_nav's record");
    state(REC("3", "1", "slot_0_road:s:Exit 2\n"));
    turn_for(0.4, mirrors);
    CHECK(hud_shows(100, 150, 60) && ring_shows() == 1, "no ring beside Audi's distance");
    for (i = 0; i < sizeof(NO) / sizeof(NO[0]); i++) {
        state(NO[i].text);
        turn_for(0.4, mirrors);
        CHECK(hud_shows(100, 150, 60) && ring_shows() == 0, "a ring for %s", NO[i].what);
        state(REC("3", "1", "slot_0_road:s:Exit 12\n"));
        turn_for(0.4, mirrors);
        CHECK(ring_shows() == 1, "no ring again after %s", NO[i].what);
    }
    guide("0");                                 /* Audi's own route: its picture as it is */
    turn_for(0.4, mirrors);
    CHECK(hud_shows(100, 150, 60) && ring_shows() == 0, "a ring while Audi guides");
    guide("1"); turn_for(0.4, mirrors);
    CHECK(ring_shows() == 1, "no ring once the phone guides again");
    hud_output_set_turns(0); turn_for(0.4, mirrors);
    CHECK(ring_shows() == 0, "a ring though the menu asks for Audi's picture only");
    hud_output_set_turns(1); turn_for(0.4, mirrors);
    CHECK(ring_shows() == 1, "no ring after the menu's change back");
    guide(NULL); turn_for(0.2, mirrors);
    CHECK(ring_shows() == 0 && !hud_shows(100, 150, 60), "not black at the phone's end");
    remove(g_state);
    return bad;
}

int main(int argc, char **argv) {
    screen_context_t ctx;
    unsigned i;
    int box, hud, turn;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        if (argc > 1 && !strcmp(argv[1], cases[i].name)) break;
    if (i == sizeof(cases) / sizeof(cases[0])) return 2;
    setenv("CR_BOX_DUMP_DIR", "/nonexistent", 1);
    turn = !strcmp(cases[i].name, "ours") ? 1 : !strncmp(cases[i].name, "audi", 4) ? 2 : 0;
    setenv("CR_HUD_AUDI", turn == 2 ? "1" : "0", 1);
    g_guide = "out/box_output_start_test_guide";
    setenv("CR_GUIDE_FILE", !strcmp(argv[1], "guideend") || !strcmp(argv[1], "exitring") ? g_guide : "/nonexistent", 1);
    setenv("CR_STATE_FILE", g_state, 1);
    if (!strcmp(argv[1], "exitring")) g_guide = "out/box_output_start_test_guide2", setenv("CR_GUIDE_FILE", g_guide, 1);
    g_steps = cases[i].s;
    g_t0 = now();
    screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT);
    hud_output_init(ctx);
    if (box_output_init(ctx, "20", argc > 2 ? argv[2] : "/nonexistent/libarcore.so", 1) != 0) return 1;
    if (!strncmp(argv[1], "mirror", 6) || !strncmp(argv[1], "selfcheck", 9)) {
        int plain = !strcmp(argv[1], "mirrorplain"), bad;
        if (argv[1][0] == 'm') bad = mirror_case(plain);
        else {
            turn_for(0.5, mirrors);
            turn_for(3.6, turns);
            bad = argv[1][9] ? g_display_reads == 0 : g_display_reads != 0;
            if (bad) printf("FAIL %s: display 2 read %d times\n", argv[1], g_display_reads);
        }
        if (!bad) printf("PASS %s\n", argv[1]);
        return bad != 0;
    }
    if (!strcmp(argv[1], "guideend")) {
        int bad = guide_end_case();
        if (!bad) printf("PASS guideend\n");
        return bad != 0;
    }
    if (!strcmp(argv[1], "exitring")) {
        int bad = exit_ring_case();
        if (!bad) printf("PASS exitring\n");
        return bad != 0;
    }
    while (now() - g_t0 < 3.5) { mirrors(); nap(30); }
    box = box_output_audi_pid() == NAV;
    hud = !hud_output_searching();
    printf("%s %s: box window %s, head-up display's %s\n", box && hud == cases[i].hud ? "PASS" : "FAIL", cases[i].name,
           box ? "found" : "not found", hud ? "found" : "not found");
    if (turn && box && hud) {
        /* Audi's picture is one grey, another one half way through the turn; ours is white. What does the display hold? */
        static unsigned char pic[294 * 265 * 4];
        struct _screen_buffer *audi = &g_w[1].buf[0];
        const unsigned char *shown;
        int k, white = 0, first = 0, second = 0, x;
        memset(pic, 255, sizeof(pic));
        if (!strcmp(cases[i].name, "audicmd")) { hud_output_set_turns(0); hud_output_set_turns(1); }
        for (k = 0; k < 12; k++) {
            if (k == 0 || k == 6) memset(audi->p, k ? 90 : 40, (size_t)audi->stride * (size_t)audi->h);
            hud_output_post_picture(pic, 294, 265);
            nap(60);
            shown = g_posted[1]->buf[0].p + (size_t)g_posted[1]->buf[0].stride * 100;
            for (x = 0; x < 210; x++) if (shown[x * 4] == 255) { white++; break; }
            first += k < 6 && shown[400] == 40;
            second += k >= 6 && shown[400] == 90;
        }
        k = turn == 2 ? white == 0 && first >= 5 && second >= 5 : white == 12 && first + second == 0;
        printf("%s %s: during a turn of 12 looks ours %d, Audi's %d, Audi's next picture %d\n", k ? "PASS" : "FAIL",
               cases[i].name, white, first, second);
        if (!k) return 1;
    }
    return !(box && hud == cases[i].hud);
}
