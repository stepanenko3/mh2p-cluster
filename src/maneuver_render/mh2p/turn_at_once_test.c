/*
 * turn_at_once_test.c - the renderer itself (main.c, render.c, the scenes) on a
 * Mac without a window, with a clock and a sender of its own: one turn after
 * the other without CMD_CLEAR, as the JAR sends them with turn_gap=0
 * (turn_batch.h). Every picture that would reach the box and the head-up
 * display is looked at.
 *
 *   turn_at_once_test          the checks, exit 1 when one fails
 *   turn_at_once_test dump     without the file of turn_gap=0: one number per
 *                              picture, to compare two versions of the renderer
 *   turn_at_once_test ppm DIR  the checks, and the pictures around each change
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "protocol.h"
#include "text.h"

int renderer_main(int argc, char **argv);

#define W 294
#define H 265
#define HEADER 46               /* rows of the header with the distance */
#define BAR_X0 254              /* the bar's strip */
#define SECONDS(s) ((int)((s) * 30))
#define SETTLE SECONDS(3)
#define CASE_LEN (4 * SETTLE + 20)

/* ---- clock: 1/30 s a round of the main loop, no waiting; the watchdog's thread sleeps for real ---- */
static int g_pass;
static pthread_t g_main;
int turn_test_clock(clockid_t id, struct timespec *ts) {
    long long ns = 1000000000000LL + (long long)g_pass * 33333333LL;
    (void)id;
    ts->tv_sec = (time_t)(ns / 1000000000LL);
    ts->tv_nsec = (long)(ns % 1000000000LL);
    return 0;
}
int turn_test_sleep(const struct timespec *t, struct timespec *left) {
    return pthread_equal(pthread_self(), g_main) ? 0 : nanosleep(t, left);
}

/* ---- sender ---- */
typedef struct { int pass; cr_cmd_t cmd; } event_t;
static event_t g_ev[4000];
static int g_evs, g_next;
int cr_server_init(int port) { (void)port; return 0; }
void cr_server_poll(void) { g_pass++; }
int cr_server_read_cmd(cr_cmd_t *out) {
    if (g_next >= g_evs || g_ev[g_next].pass > g_pass) return 0;
    *out = g_ev[g_next++].cmd;
    return 1;
}
void cr_server_shutdown(void) {}
int cr_server_peer_closed(void) { return 0; }
void cr_server_clear_peer_closed(void) {}
void cr_server_send_heartbeat(void) {}
void cr_server_mark_ready(void) {}
void cr_server_mark_frame_ready(void) {}
void cr_server_clear_frame_ready(void) {}
void cr_server_mark_frame_cleared(void) {}

static cr_cmd_t *add(int pass, int cmd) {
    event_t *e = &g_ev[g_evs++];
    memset(e, 0, sizeof(*e));
    e->pass = pass;
    e->cmd.cmd = (uint8_t)cmd;
    return &e->cmd;
}
static void be16(uint8_t *p, int v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

typedef struct { int icon, side, angle, roads[4], n; } turn_t;
static void send_turn(int pass, const turn_t *t, int level) {
    cr_cmd_t *c = add(pass, CMD_MANEUVER);
    int i;
    c->flags = (uint8_t)(0x26 | (t->icon == 6 ? MAN_FLAG_SNAP_TO_ROAD : 0));
    c->payload[0] = (uint8_t)t->icon;
    c->payload[1] = (uint8_t)t->side;
    be16(c->payload + 2, t->angle * 2);
    c->payload[5] = (uint8_t)t->n;
    for (i = 0; i < t->n; i++) be16(c->payload + 6 + 2 * i, t->roads[i] * 2);
    c->payload[42] = 1;
    c->payload[44] = (uint8_t)level;
    c->payload[45] = 1;
}
static void send_text(int pass, const char *s) {
    cr_cmd_t *c = add(pass, CMD_TEXT);
    c->payload[0] = 1;
    c->payload[1] = 23;
    be16(c->payload + 2, 147);
    be16(c->payload + 4, 14);
    memcpy(c->payload + 6, s, strlen(s));
}
static void send_lanes(int pass, int count) {       /* count 0: none any more */
    static int token = 100;
    int i;
    cr_cmd_t *c = add(pass, CMD_LANES_BEGIN);
    token++;
    c->payload[3] = (uint8_t)token;
    c->payload[4] = (uint8_t)count;
    c->payload[5] = count ? 1 : 0;
    c->payload[6] = 1;
    c->payload[11] = (uint8_t)token;
    for (i = 0; i < count; i++) {
        c = add(pass, CMD_LANES_LANE);
        c->payload[3] = (uint8_t)token;
        c->payload[4] = (uint8_t)i;
        be16(c->payload + 5, i);
        c->payload[7] = i == count - 1 ? 2 : 0;
        c->payload[8] = 1;
        be16(c->payload + 9, i == count - 1 ? 90 : 0);
        be16(c->payload + 11, i == count - 1 ? 90 : 0);
    }
    c = add(pass, CMD_LANES_COMMIT);
    c->payload[3] = (uint8_t)token;
}

/* ---- cases: turn a, then b. Everything but the turn itself comes later by so many rounds ---- */
static const turn_t RIGHT = {2, 1, 90, {0}, 0}, LEFT = {2, -1, -90, {0}, 0}, FORK = {2, 1, 25, {25, -25}, 2},
    RIGHT_X = {2, 1, 90, {90, -90, 0}, 3}, UTURN = {3, -1, 0, {0}, 0}, EXIT_R = {5, 1, 0, {0}, 0},
    RING_L = {6, -1, -90, {-90, 0, 90}, 3}, RING_S = {6, 0, 0, {-90, 0, 90}, 3}, RING_OUT = {9, 1, 0, {0}, 0}, ARRIVED = {7, 0, 0, {0}, 0};
typedef struct {
    const char *name;
    const turn_t *a, *b;
    const char *ta, *tb;        /* tb NULL: the sender has no new text (it is the same) */
    int la, lb;                 /* bar */
    int text_late, lanes_late;  /* rounds */
    int lanes_a, lanes_b;       /* -1: no word about lanes */
} case_t;
static const case_t C[] = {
    {"right, left",                    &RIGHT,  &LEFT,    "30 m", "300 m", 2, 16, 0, 0, -1, -1},
    {"right, left, text 1 round late", &RIGHT,  &LEFT,    "30 m", "300 m", 2, 16, 1, 0, -1, -1},
    {"right, left, text 4 late",       &RIGHT,  &LEFT,    "30 m", "300 m", 2, 16, 4, 0, -1, -1},
    {"left, left",                     &LEFT,   &LEFT,    "20 m", "250 m", 1, 16, 1, 0, -1, -1},
    {"ring, right",                    &RING_L, &RIGHT,   "10 m", "300 m", 1, 16, 1, 0, -1, -1},
    {"left, ring",                     &LEFT,   &RING_L,  "20 m", "280 m", 1, 16, 1, 0, -1, -1},
    {"ring, ring",                     &RING_L, &RING_S,  "10 m", "200 m", 1, 16, 1, 0, -1, -1},
    {"ring, its exit",                 &RING_S, &RING_OUT,"10 m", "50 m",  1, 16, 1, 0, -1, -1},
    {"right, left in 45 m",            &RIGHT,  &LEFT,    "10 m", "45 m",  1, 16, 1, 0, -1, -1},
    {"right, u-turn",                  &RIGHT,  &UTURN,   "10 m", "90 m",  1, 16, 1, 0, -1, -1},
    {"fork, exit",                     &FORK,   &EXIT_R,  "40 m", "1.2 km",2, 16, 1, 0, -1, -1},
    {"right, arrived",                 &RIGHT,  &ARRIVED, "10 m", "180 m", 1, 16, 1, 0, -1, -1},
    {"arrived, left",                  &ARRIVED,&LEFT,    "10 m", "300 m", 1, 16, 1, 0, -1, -1},
    {"right, left, lanes go",          &RIGHT,  &LEFT,    "30 m", "300 m", 2, 16, 1, 1,  3,  0},
    {"right, left, lanes come",        &RIGHT,  &LEFT,    "30 m", "300 m", 2, 16, 1, 1, -1,  2},
    {"right, left, other lanes",       &RIGHT,  &LEFT,    "30 m", "300 m", 2, 16, 1, 1,  3,  2},
    {"right, left, text 1 s late",     &RIGHT,  &LEFT,    "30 m", "300 m", 2, 16, 30, 0, -1, -1},
    {"right, its roads later",         &RIGHT,  &RIGHT_X, "200 m", NULL,  11, 11, 0, 0, -1, -1},
};
#define CASES ((int)(sizeof(C) / sizeof(C[0])))
#define BASE(i) (10 + (i) * CASE_LEN)
#define SENT(i) (BASE(i) + 10 + SETTLE)             /* b is sent */
#define REF(i) (SENT(i) + SETTLE)                   /* b once more after CMD_CLEAR, to compare with */

static void script(void) {
    int i;
    for (i = 0; i < CASES; i++) {
        const case_t *c = &C[i];
        int s = SENT(i), r = REF(i) + 10;
        add(BASE(i), CMD_CLEAR);
        send_turn(BASE(i) + 10, c->a, c->la);
        send_text(BASE(i) + 10, c->ta);
        if (c->lanes_a >= 0) send_lanes(BASE(i) + 10, c->lanes_a);
        send_turn(s, c->b, c->lb);
        if (c->tb) send_text(s + c->text_late, c->tb);
        if (c->lanes_b >= 0) send_lanes(s + c->text_late + c->lanes_late, c->lanes_b);
        add(REF(i), CMD_CLEAR);
        send_turn(r, c->b, c->lb);
        send_text(r, c->tb ? c->tb : c->ta);
        if (c->lanes_b >= 0) send_lanes(r, c->lanes_b);
    }
    add(BASE(CASES), CMD_SHUTDOWN);
}

/* ---- what is shown ---- */
typedef struct { int pass, active; char hud[48]; unsigned char *px; } picture_t;
static picture_t g_pic[BASE(CASES) + 10];
static int g_pics, g_active, g_dump, g_hud_calls;
static char g_hud[48];

static CGLContextObj g_ctx;
int platform_init(int w, int h) {
    CGLPixelFormatAttribute a[] = {kCGLPFAColorSize, 24, kCGLPFAAlphaSize, 8, kCGLPFAAllowOfflineRenderers, 0};
    CGLPixelFormatObj f = NULL;
    GLint n = 0;
    GLuint fbo, tex;
    if (w != W || h != H || CGLChoosePixelFormat(a, &f, &n) || !f || CGLCreateContext(f, NULL, &g_ctx)) return -1;
    CGLSetCurrentContext(g_ctx);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffersEXT(1, &fbo);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, fbo);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, tex, 0);
    return glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT ? 0 : -1;
}
int platform_swap(void) {
    picture_t *p = &g_pic[g_pics++];
    p->pass = g_pass;
    p->active = g_active;
    memcpy(p->hud, g_hud, sizeof(p->hud));
    p->px = malloc(W * H * 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, p->px);
    return 1;
}
void platform_box_set_active(int on) { g_active = on; }
int platform_box_mirroring(void) { return !g_active; }
/* the number on the head-up display (hud_distance=1), where the renderer has it: goes out with the next picture */
void hud_output_set_distance(const char *text, int lanes, float alpha) {
    (void)lanes; (void)alpha;
    g_hud_calls++;
    snprintf(g_hud, sizeof(g_hud), "%s", text);
}
void hud_output_set_turns(int on) { (void)on; }
void box_output_set_view(int v) { (void)v; }
void platform_poll(void) {}
int platform_should_close(void) { return 0; }
void platform_shutdown(void) {}
void platform_get_framebuffer_size(int *w, int *h) { *w = W; *h = H; }
void platform_get_routing_ids(int *a, int *b, int *c) { if (a) *a = 1; if (b) *b = 80; if (c) *c = 98; }
void platform_ensure_focus(void) {}
void platform_check_and_recover_window(void) {}
void platform_release_displayable(void) {}
int platform_key_tap(int key) { (void)key; return 0; }

/* ---- the checks. Pictures are bottom up; y counts from the top here ---- */
static const unsigned char *at(const picture_t *p, int x, int y) { return p->px + ((H - 1 - y) * W + x) * 4; }
static int same_part(const picture_t *a, const picture_t *b, int x0, int x1, int y0, int y1) {
    int y;
    for (y = y0; y < y1; y++) if (memcmp(at(a, x0, y), at(b, x0, y), (size_t)(x1 - x0) * 4)) return 0;
    return 1;
}
/* the arrow, white or blue, and whether two pictures have the same one (its colour may still run) */
static int arrow(const picture_t *p, int x, int y) { return at(p, x, y)[2] > 170; }
static int arrow_off(const picture_t *a, const picture_t *b, int y1, int *size) {
    int x, y, off = 0;
    *size = 0;
    for (y = HEADER; y < y1; y++) for (x = 0; x < BAR_X0; x++) {
        int in = arrow(b, x, y);
        *size += in;
        off += in != arrow(a, x, y);
    }
    return off;
}
static int header_empty(const picture_t *p) {
    int x, y;
    for (y = 0; y < HEADER - 1; y++) for (x = 1; x < W; x++) if (memcmp(at(p, x, y), at(p, 0, y), 4)) return 0;
    return at(p, 0, 0)[3] == 255;
}
static const picture_t *shown_at(int pass) {
    const picture_t *p = NULL;
    int i;
    for (i = 0; i < g_pics && g_pic[i].pass <= pass; i++) p = &g_pic[i];
    return p;
}
static int g_fails;
static void result(int ok, const char *name, const char *fmt, ...) {
    va_list ap;
    printf("%-34s %s  ", name, ok ? "PASS" : "FAIL");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    if (!ok) g_fails++;
}
static void check(int i) {
    const case_t *c = &C[i];
    const picture_t *old = shown_at(SENT(i) - 1), *ref = shown_at(REF(i) - 1 + SETTLE);
    const picture_t *end = shown_at(REF(i) - 1);
    const char *tb = c->tb ? c->tb : c->ta;
    int k, first = -1, without = 0, size, bad = 0;
    int y1 = c->lanes_a > 0 || c->lanes_b >= 0 ? H - 60 : H;   /* the lane row fades by itself */
    char why[160] = "";
    for (k = 0; k < g_pics && !bad; k++) {
        const picture_t *p = &g_pic[k];
        int text_old, text_new, off;
        if (p->pass < SENT(i) || p->pass >= REF(i)) continue;
        text_old = same_part(p, old, 0, W, 0, HEADER);
        /* still the old turn, whole (Audi's flag moves by itself) */
        if (first < 0 && p->active && text_old && same_part(p, old, BAR_X0, W, HEADER, H - 60)
            && arrow_off(p, old, y1, &size) <= size / 25) continue;
        if (first < 0) first = p->pass - SENT(i);
        off = arrow_off(p, ref, y1, &size);
        text_new = same_part(p, ref, 0, W, 0, HEADER);
        if (!p->active) snprintf(why, sizeof(why), "Audi's picture"), bad = 1;
        else if (off > size / 40) snprintf(why, sizeof(why), "not the new arrow (%d of %d pixels), %s distance", off, size, text_new ? "new" : text_old ? "old" : "no"), bad = 1;
        else if (!text_new && !(c->text_late > 15 && header_empty(p))) snprintf(why, sizeof(why), "the new arrow with the %s distance", text_old ? "old" : "wrong"), bad = 1;
        else if (!same_part(p, ref, BAR_X0, W, HEADER, H - 60)) snprintf(why, sizeof(why), "not the new bar"), bad = 1;
        else if (g_hud_calls && strcmp(p->hud, text_new ? tb : "")) snprintf(why, sizeof(why), "\"%s\" on the head-up display", p->hud), bad = 1;
        if (!text_new) without++;
        if (bad) printf("    picture %d ms after the turn\n", (p->pass - SENT(i)) * 1000 / 30);
    }
    if (!bad && first < 0) snprintf(why, sizeof(why), "the new turn never came"), bad = 1;
    if (!bad && first > (c->text_late > 15 || !c->tb ? 17 : c->text_late + c->lanes_late + 2)) snprintf(why, sizeof(why), "late"), bad = 1;
    if (!bad && arrow_off(end, ref, H, &size) > size / 200) snprintf(why, sizeof(why), "it ends with another picture"), bad = 1;
    if (bad) result(0, c->name, "%s", why);
    else result(1, c->name, "new turn whole after %d ms%s", first * 1000 / 30, without ? ", its distance when it came" : "");
}
static void ppm(const char *dir, int i) {
    int k, n = 0, x, y;
    for (k = 0; k < g_pics; k++) {
        const picture_t *p = &g_pic[k];
        char f[512];
        FILE *o;
        if (p->pass < SENT(i) - 1 && p != shown_at(SENT(i) - 1)) continue;
        if (p->pass >= SENT(i) + SECONDS(2.5)) break;
        snprintf(f, sizeof(f), "%s/case%02d_%03d_%05d.ppm", dir, i, n++, p->pass < SENT(i) ? 0 : (p->pass - SENT(i)) * 1000 / 30);
        if (!(o = fopen(f, "wb"))) return;
        fprintf(o, "P6\n%d %d\n255\n", W, H);
        for (y = 0; y < H; y++) for (x = 0; x < W; x++) fwrite(at(p, x, y), 1, 3, o);
        fclose(o);
    }
}

int main(int argc, char **argv) {
    char *args[] = {"maneuver_render", "--size=294x265", "--bar", "--sweep", "--header", "--view=0.74,-0.15,-0.03", "--flag=out/flag_atlas.rgba", NULL};
    char marker[] = "/tmp/turn_at_once_XXXXXX";
    int i, fd = mkstemp(marker);
    g_dump = argc > 1 && !strcmp(argv[1], "dump");
    if (fd < 0) return 2;
    close(fd);
    if (g_dump) unlink(marker);                     /* turn_gap=1: the file is not there */
    setenv("CR_TURN_NOGAP", marker, 1);
    g_main = pthread_self();
    script();
    if (renderer_main(7, args)) return 2;
    unlink(marker);
    if (g_dump) {
        for (i = 0; i < g_pics; i++) {
            unsigned long long h = 1469598103934665603ULL;
            int k;
            for (k = 0; k < W * H * 4; k++) h = (h ^ g_pic[i].px[k]) * 1099511628211ULL;
            printf("%d %d %016llx %s\n", g_pic[i].pass, g_pic[i].active, h, g_pic[i].hud);
        }
        return 0;
    }
    for (i = 0; i < CASES; i++) check(i);
    if (argc > 2 && !strcmp(argv[1], "ppm")) for (i = 0; i < CASES; i++) ppm(argv[2], i);
    printf("turn_at_once_test: %d pictures, %s%s\n", g_pics, g_fails ? "FAILED" : "all passed", g_hud_calls ? ", with the head-up display's number" : "");
    return g_fails ? 1 : 0;
}
