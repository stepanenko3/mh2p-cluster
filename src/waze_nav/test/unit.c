/* Tests of the filter and the state file. GPL-3.0-or-later.
 *   unit                all checks
 *   unit record TURN ANGLE METRES ID   prints a record (for the JAR parser test)
 * The phone's writer is played as dio_cluster.so writes: file held open, ftruncate(0), lseek(0), one write. */
#include "../wn_health.h"
#include "../wn_filter.h"
#include "../wn_shot.h"
#include "../wn_state.h"
#include "../wn_video.h"
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int bad, all;
#define OK(c, ...) do { all++; if (!(c)) { bad++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static wn_filter f;
static long long now;
static uint32_t print;          /* the picture's, 0: always another */
static int see(wn_turn t, int a, long m, int dt) {
    wn_reading r;
    memset(&r, 0, sizeof(r));
    if (t) { r.status = WN_OK; r.turn = t; r.angle = a; r.meters = m; }
    else if (m) r.status = WN_NO_TEXT;              /* a card, not readable */
    if (t || m) { r.card.x = a == -1 ? 900 : 250; r.card.y = 60; r.card.w = 300; r.card.h = 76; }
    r.print = print;
    now += dt;
    return wn_filter_push(&f, &r, now);
}
#define SHOWS(t, m) (f.now.active && f.now.turn == (t) && f.now.meters == (m))

static void filter_tests(void) {
    int id, i;
    long m;
    wn_filter_init(&f, 0); now = 0;
    see(WN_RIGHT, 0, 300, 400); OK(!f.now.active, "one reading is not enough");
    see(WN_RIGHT, 0, 300, 400); OK(SHOWS(WN_RIGHT, 300), "two are"); id = f.now.id;
    OK(f.first_ms == 400, "first seen at %lld", f.first_ms);
    for (m = 290; m >= 10; m -= 10) { see(WN_RIGHT, 0, m, 700); OK(SHOWS(WN_RIGHT, m) && f.now.id == id, "counts down to %ld", m); }
    /* the same turn again: a new one, after two readings */
    see(WN_RIGHT, 0, 450, 400); OK(SHOWS(WN_RIGHT, 10), "no jump up at once");
    see(WN_RIGHT, 0, 450, 400); OK(SHOWS(WN_RIGHT, 450) && f.now.id == id + 1, "the next right turn");
    /* one misread turn or number changes nothing */
    see(WN_LEFT, 0, 440, 400); see(WN_RIGHT, 0, 440, 400); see(WN_LEFT, 0, 430, 400); see(WN_RIGHT, 0, 430, 400);
    OK(SHOWS(WN_RIGHT, 430) && f.now.id == id + 1, "single misreadings");
    see(WN_RIGHT, 0, 43, 400); OK(SHOWS(WN_RIGHT, 430), "a lost digit"); see(WN_RIGHT, 0, 430, 400);
    see(WN_RIGHT, 0, 4300, 400); see(WN_RIGHT, 0, 4300, 400); see(WN_RIGHT, 0, 420, 400); OK(SHOWS(WN_RIGHT, 420), "a digit too many, twice");
    /* a new route: the same turn, farther */
    for (i = 0; i < 3; i++) { see(WN_RIGHT, 0, 900, 400); OK(SHOWS(WN_RIGHT, 420), "not yet"); }
    see(WN_RIGHT, 0, 900, 400); OK(SHOWS(WN_RIGHT, 900) && f.now.id == id + 2, "new route");
    see(WN_ROUNDABOUT, 90, 800, 400); see(WN_ROUNDABOUT, 88, 800, 400); OK(SHOWS(WN_ROUNDABOUT, 800), "another manoeuvre");
    id = f.now.id;
    see(WN_ROUNDABOUT, 94, 790, 400); OK(f.now.id == id && f.now.angle == 88, "a wobbling angle");
    /* the same picture twice is one reading: a video that stands on a picture half way from one turn to the next */
    print = 7; see(WN_SHARP_LEFT, 0, 780, 220); see(WN_SHARP_LEFT, 0, 780, 220); see(WN_SHARP_LEFT, 0, 780, 220);
    print = 8; OK(SHOWS(WN_ROUNDABOUT, 790), "the same picture"); see(WN_ROUNDABOUT, 88, 790, 220); OK(SHOWS(WN_ROUNDABOUT, 790), "it goes on");
    print = 9; see(WN_LEFT, 0, 500, 220); print = 10; see(WN_LEFT, 0, 500, 220); OK(SHOWS(WN_LEFT, 500), "two pictures");
    print = 11; for (i = 0; i < 3; i++) { see(WN_RIGHT, 0, 400, 220); OK(SHOWS(WN_LEFT, 500), "standing for %d ms", i * 220); }
    see(WN_RIGHT, 0, 400, 220); OK(SHOWS(WN_RIGHT, 400), "standing long enough: a car that waits");
    print = 0; see(WN_ROUNDABOUT, 88, 790, 400); see(WN_ROUNDABOUT, 88, 790, 400); see(WN_ROUNDABOUT, 88, 790, 400); see(WN_ROUNDABOUT, 88, 790, 400);
    OK(SHOWS(WN_ROUNDABOUT, 790), "back to the roundabout");
    /* misses shorter than the hold, then a longer one */
    for (i = 0; i < 6; i++) see(WN_NONE, 0, 1, 400);
    OK(SHOWS(WN_ROUNDABOUT, 790), "held");
    for (i = 0; i < 2; i++) see(WN_NONE, 0, 1, 400);
    OK(!f.now.active, "gone after 3 s");
    see(WN_ROUNDABOUT, 90, 780, 400); OK(!f.now.active, "one reading"); see(WN_ROUNDABOUT, 90, 780, 400); OK(f.now.active, "back");
    /* no card any more: gone with the third look, not before .5 s, whatever else is elsewhere; no look says nothing */
    see(WN_NONE, 0, 0, 400); see(WN_NONE, -1, 1, 200); OK(f.now.active, "two looks"); see(WN_NONE, 0, 0, 200); OK(!f.now.active, "card gone");
    see(WN_LEFT, 0, 500, 400); see(WN_LEFT, 0, 500, 200); see(WN_NONE, 0, 0, 400); see(WN_NONE, 0, 0, 200); see(WN_LEFT, 0, 490, 200);
    see(WN_NONE, 0, 0, 400); see(WN_NONE, 0, 0, 200); OK(SHOWS(WN_LEFT, 490), "a blink"); wn_filter_push(&f, NULL, now += 200); OK(f.now.active, "no picture");
    for (i = 0; i < 3; i++) see(WN_NONE, 0, 0, 100);
    OK(!f.now.active, "gone for good");
    /* the next card, its turn unknown: farther away it ends the old one, nearer it may be the old one misread */
    see(WN_LEFT, 0, 80, 400); see(WN_LEFT, 0, 80, 200);
    for (i = 0; i < 5; i++) { wn_reading r; memset(&r, 0, sizeof(r)); r.status = WN_ODD_ICON; r.meters = 70; r.card.x = 250; r.card.y = 60; r.card.w = 300; r.card.h = 76; wn_filter_push(&f, &r, now += 200); }
    OK(SHOWS(WN_LEFT, 80), "an unknown turn, the way fits");
    for (i = 0; i < 3; i++) { wn_reading r; memset(&r, 0, sizeof(r)); r.status = WN_ODD_ICON; r.meters = 60; r.card.x = 250; r.card.y = 60; r.card.w = 300; r.card.h = 76; wn_filter_push(&f, &r, now += 200); }
    OK(!f.now.active, "an unknown turn that stays");
    see(WN_LEFT, 0, 80, 400); see(WN_LEFT, 0, 80, 200);
    for (i = 0; i < 3; i++) { wn_reading r; memset(&r, 0, sizeof(r)); r.status = WN_ODD_ICON; r.meters = 420; r.card.x = 250; r.card.y = 60; r.card.w = 300; r.card.h = 76; wn_filter_push(&f, &r, now += 200); }
    OK(!f.now.active, "an unknown turn farther away");
    /* the slanted arrow read as a fork, then as a slight turn, is one turn */
    wn_filter_reset(&f); see(WN_KEEP_RIGHT, 0, 300, 400); see(WN_SLIGHT_RIGHT, 0, 290, 400); OK(f.now.active, "fork and slight turn agree"); id = f.now.id;
    for (i = 0; i < 8; i++) see(i % 2 ? WN_SLIGHT_RIGHT : WN_KEEP_RIGHT, 0, 280 - 10 * i, 400);
    OK(SHOWS(WN_SLIGHT_RIGHT, 210) && f.now.id == id, "and stay one"); see(WN_KEEP_LEFT, 0, 200, 400); OK(f.now.turn == WN_SLIGHT_RIGHT, "the other side does not");
    wn_filter_reset(&f); see(WN_ROUNDABOUT, 90, 780, 400); see(WN_ROUNDABOUT, 90, 780, 400);
    /* changing nonsense never shows, and takes the old one away */
    for (i = 0; i < 40; i++) see((wn_turn)(1 + (i * 5) % 11), 0, 100 + (i * 37) % 900, 400);
    OK(!f.now.active, "nonsense shows nothing");
    wn_filter_reset(&f);
    wn_filter_reset(&f); see(WN_EXIT_NUMBER, 2, 300, 400); see(WN_EXIT_NUMBER, 3, 300, 400); OK(!f.now.active, "two numbers");
    see(WN_EXIT_NUMBER, 3, 290, 400); OK(SHOWS(WN_EXIT_NUMBER, 290) && f.now.angle == 3, "the number twice"); wn_filter_reset(&f);
    see(WN_ARRIVE, 0, 60, 400); see(WN_ARRIVE, 0, 50, 400); OK(SHOWS(WN_ARRIVE, 50), "counting down agrees too");
    /* km steps */
    wn_filter_reset(&f); see(WN_LEFT, 0, 12000, 400); see(WN_LEFT, 0, 12000, 400); id = f.now.id;
    see(WN_LEFT, 0, 11000, 30000 - 29600); OK(SHOWS(WN_LEFT, 11000) && f.now.id == id, "12 km to 11 km");
    for (i = 0; i < 9; i++) see(WN_LEFT, 0, 11000, 400);
    OK(SHOWS(WN_LEFT, 11000), "standing still");
}

#define FREE "@cluster_cp\nsession_active:b:true\nroute_state:n:1\ndestination:s:%s\ncurrent_road:s:\nsource_name:s:%s\n" \
    "distance_remaining:n:4200\ntime_remaining:n:600\neta:n:1\ndistance_units:n:0\nsource_supports_rg:n:%d\ndist_to_maneuver:n:%d\n" \
    "dist_to_maneuver_units:n:0\nlane_guidance_showing:n:0\n%sslot_count:n:%d\ncurrent_slot:n:%d\nlane_active:b:false\n"

static char path[256];
static int phone_text(char *b, int n, const char *app, const char *dest, int rg, int m) {
    char slot[300] = "";
    if (rg) snprintf(slot, sizeof(slot), "slot_0_iap_idx:n:7\nslot_0_type:n:1\nslot_0_description:s:Left\nslot_0_road:s:Road\nslot_0_distance:n:%d\n"
                     "slot_0_driving_side:n:0\nslot_0_junction_type:n:0\nslot_0_exit_angle:n:-90\nslot_0_exit_info:s:\nslot_0_junction_angles:s:\n", m);
    return snprintf(b, (size_t)n, FREE, dest, app, rg, m, slot, rg, rg - 1);
}
static useconds_t slow;       /* between the cut and the write, as dio_cluster.so puts its text together */
static void phone_put(int fd, const char *b, int n) {
    if (ftruncate(fd, 0) != 0 || lseek(fd, 0, SEEK_SET) != 0 || (slow && usleep(slow)) || write(fd, b, (size_t)n) != n) OK(0, "phone write");
}
static int slurp(char *b, int n) { int fd = open(path, O_RDONLY), k = (int)read(fd, b, (size_t)n - 1); close(fd); if (k < 0) k = 0; b[k] = 0; return k; }

static void blank_tests(void) {
    static uint8_t px[200 * 100];
    wn_image im = { px, 200, 100, 200 };
    wn_rect at = { 20, 10, 150, 60 }, out = { 100, 10, 150, 60 }, none = { 0, 0, 0, 0 };
    memset(px, 34, sizeof(px));
    OK(wn_blank(&im, &at), "an even grey"); px[5 * 200 + 5] = 255; OK(wn_blank(&im, &at), "something elsewhere");
    OK(!wn_blank(&im, &out) && !wn_blank(&im, &none), "not in the picture");
    px[40 * 200 + 60] = 49; OK(!wn_blank(&im, &at), "a dark street");
}

static void state_tests(void) {
    wn_state s;
    wn_shown t = { 1, WN_RIGHT, 0, 300, 1001 };
    char b[8192], c[8192];
    struct stat a1, a2;
    int fd, n, i;
    wn_state_init(&s, path);
    unlink(path);
    OK(wn_state_poll(&s) == WN_ST_EMPTY, "no file");
    OK(access(path, F_OK) != 0, "none made by looking");
    /* after a start of the car: no record of the phone's yet. Made for every user, and the phone's own open() finds it */
    { mode_t um = umask(077); OK(wn_state_show(&s, &t) == 0 && stat(path, &a1) == 0 && (a1.st_mode & 0777) == 0666, "made for all"); umask(um); }
    OK(wn_state_poll(&s) == WN_ST_OURS, "ours in it"); slurp(c, sizeof(c)); OK(strstr(c, "slot_0_type:n:2\n") != NULL, "the turn: %s", c);
    fd = open(path, O_WRONLY | O_CREAT, 0644); n = phone_text(b, sizeof(b), "Google Maps", "x", 1, 500); phone_put(fd, b, n);
    OK(wn_state_poll(&s) == WN_ST_BUSY, "Google writes into the file we made"); slurp(c, sizeof(c)); OK(!strcmp(b, c), "and nothing else is in it");
    close(fd); unlink(path); fd = open(path, O_RDWR | O_CREAT, 0644); wn_state_close(&s);
    OK(wn_state_poll(&s) == WN_ST_EMPTY, "empty file");
    OK(wn_state_show(&s, &t) == 0 && wn_state_poll(&s) == WN_ST_OURS, "written into an empty file");
    OK(wn_state_clear(&s) == 0 && wn_state_poll(&s) == WN_ST_FREE, "taken back"); s.shown = s.nudge = 0;
    n = phone_text(b, sizeof(b), "Waze", "Home", 0, 0); phone_put(fd, b, n); stat(path, &a1);
    OK(wn_state_poll(&s) == WN_ST_FREE, "Waze guides");
    OK(wn_state_show(&s, &t) == 0, "written"); stat(path, &a2);
    OK(a1.st_ino == a2.st_ino && a2.st_size >= a1.st_size, "in place, never shorter");
    OK(wn_state_poll(&s) == WN_ST_OURS, "ours");
    slurp(c, sizeof(c));
    OK(strstr(c, "source_supports_rg:n:1") && !strstr(c, "source_supports_rg:n:0") && strstr(c, "slot_0_type:n:2\n"), "record: %s", c);
    /* seen in a car: Waze's record keeps the time and distance to the destination of the Google route before it, and Waze never
     * renews them; the JAR adds the time to the clock. Not named, the JAR would go on with the last ones it had. */
    OK(strstr(c, "\ndistance_remaining:n:0\n") && strstr(c, "\ntime_remaining:n:0\n"), "no arrival of another route: %s", c);
    OK(wn_state_clear(&s) == 0, "taken back"); slurp(c, sizeof(c));
    OK(!strncmp(c, b, (size_t)n) && strspn(c + n, "\n") == strlen(c + n), "the phone's record again");
    OK(wn_state_poll(&s) == WN_ST_FREE, "free again");
    /* put back over the phone's record it says another distance, so the JAR sends it again; the next one is as before */
    wn_state_show(&s, &t); slurp(c, sizeof(c)); OK(strstr(c, "maneuver:n:301\n") != NULL, "a metre more: %s", c);
    wn_state_poll(&s); wn_state_show(&s, &t); slurp(c, sizeof(c)); OK(strstr(c, "maneuver:n:301\n") != NULL, "no phone between: the same");
    phone_put(fd, b, n); wn_state_poll(&s); wn_state_show(&s, &t); slurp(c, sizeof(c)); OK(strstr(c, "maneuver:n:302\n") != NULL, "two: the JAR may have missed the last one, and has 300 still");
    phone_put(fd, b, n); wn_state_poll(&s); wn_state_show(&s, &t); slurp(c, sizeof(c)); OK(strstr(c, "maneuver:n:300\n") != NULL, "and back");
    s.nudge = 2; t.meters = 994; wn_state_record(&s, &t, c, sizeof(c)); OK(strstr(c, "maneuver:n:992\n") != NULL, "still 990 m: %s", c);
    s.nudge = 1; t.turn = WN_ARRIVE; t.meters = 70; wn_state_record(&s, &t, c, sizeof(c)); OK(strstr(c, "maneuver:n:69\n") != NULL, "the flag stays");
    s.nudge = 0;
    phone_put(fd, b, n); wn_state_poll(&s);
    /* what makes the JAR show a turn is shorter than the shortest record of a guiding phone */
    n = phone_text(b, sizeof(b), "", "", 0, 0);
    t.turn = WN_ROUNDABOUT; t.angle = -135; t.meters = 19900; t.id = 32000;
    i = wn_state_record(&s, &t, c, sizeof(c));
    OK(i > 0 && (int)(strstr(c, "lane_active") - c) <= n, "front %d, phone's shortest %d", (int)(strstr(c, "lane_active") - c), n);
    t.turn = WN_EXIT_NUMBER; t.angle = 9;
    i = wn_state_record(&s, &t, c, sizeof(c));
    OK(i > 0 && strstr(c, "slot_0_road:s:Exit 9\n") && (int)(strstr(c, "lane_active") - c) <= n, "exit's front %d, phone's shortest %d", (int)(strstr(c, "lane_active") - c), n);
    /* others keep us out */
    n = phone_text(b, sizeof(b), "Google Maps", "x", 1, 500); phone_put(fd, b, n); OK(wn_state_poll(&s) == WN_ST_BUSY, "Google guides");
    n = phone_text(b, sizeof(b), "Google Maps", "x", 0, 0); phone_put(fd, b, n); OK(wn_state_poll(&s) == WN_ST_BUSY, "Google loads");
    n = phone_text(b, sizeof(b), "Maps", "x", 0, 0); phone_put(fd, b, n); OK(wn_state_poll(&s) == WN_ST_BUSY, "Apple Maps");
    n = snprintf(b, sizeof(b), "@cluster_cp\nsession_active:b:false\nslot_count:n:0\ncurrent_slot:n:-1\n"); phone_put(fd, b, n); OK(wn_state_poll(&s) == WN_ST_QUIET, "no session");
    /* beta 8's dio_manager wrapper: every new CarPlay connection starts with these two lines, over ours as well */
    n = phone_text(b, sizeof(b), "Waze", "x", 0, 0); phone_put(fd, b, n); wn_state_poll(&s); wn_state_show(&s, &t); OK(wn_state_poll(&s) == WN_ST_OURS, "ours before a new connection");
    n = snprintf(b, sizeof(b), "@cluster_cp\nsession_active:b:false\n"); phone_put(fd, b, n); OK(wn_state_poll(&s) == WN_ST_QUIET, "a new connection");
    OK(wn_state_show(&s, &t) == 0 && wn_state_poll(&s) == WN_ST_OURS, "a turn over it"); wn_state_clear(&s); OK(wn_state_poll(&s) == WN_ST_FREE, "not put back");
    n = phone_text(b, sizeof(b), "Waze", "x", 0, 0); phone_put(fd, b, n - 5); OK(wn_state_poll(&s) == WN_ST_NONE, "half a record");
    /* ours over a longer one: seen */
    phone_put(fd, b, n); wn_state_poll(&s); wn_state_show(&s, &t);
    memset(c, 0, sizeof(c)); i = slurp(c, sizeof(c)); lseek(fd, 0, SEEK_END); if (write(fd, "slot_0_type:n:1\n", 16) != 16) OK(0, "w");
    OK(wn_state_poll(&s) == WN_ST_MIXED, "mixed"); wn_state_clear(&s); slurp(c, sizeof(c)); OK(!strstr(c, "waze_nav") && !strstr(c, "slot_0_type"), "cleared whole");
    /* the file made anew */
    unlink(path); close(fd); fd = open(path, O_RDWR | O_CREAT, 0644); phone_put(fd, b, n);
    for (i = 0; i < 101; i++) wn_state_poll(&s);
    wn_state_show(&s, &t); slurp(c, sizeof(c)); OK(strstr(c, "waze_nav") != NULL, "follows a new file");
    /* after a crash: a new program with no memory */
    { wn_state k; wn_state_init(&k, path); OK(wn_state_poll(&k) == WN_ST_OURS, "left behind"); wn_state_clear(&k); slurp(c, sizeof(c));
      OK(!strstr(c, "supports_rg:n:1") && !strstr(c, "slot_0"), "crash cleaned: %s", c); wn_state_close(&k); }
    close(fd); wn_state_close(&s);
}

static long says(const char *c, const char *k) { const char *p = strstr(c, k); return p ? atol(p + strlen(k)) : -999; }
/* 0 m, and a new manoeuvre as far away as the last one was. What the JAR makes of them: test/jar_parser.py and test/sim. */
static void say_tests(void) {
    static const struct { wn_turn t; long was, m, first; } far[] = { { WN_LEFT, 10, 10, 20 }, { WN_LEFT, 0, 0, 10 }, { WN_LEFT, 300, 300, 310 },
        { WN_LEFT, 990, 990, 1000 }, { WN_LEFT, 1100, 1100, 1200 }, { WN_LEFT, 19900, 19900, 19800 }, { WN_LEFT, 21000, 21000, 22000 },
        { WN_ARRIVE, 70, 70, 60 }, { WN_ARRIVE, 60, 60, 70 }, { WN_LEFT, 300, 290, 290 }, { WN_LEFT, 10, 0, 0 }, { WN_RIGHT, 10, 10, 10 } };
    wn_state s;
    wn_shown t = { 1, WN_RIGHT, 0, 0, 1001 };
    char c[4096];
    unsigned i;
    wn_state_init(&s, "x");
    wn_state_record(&s, &t, c, sizeof(c)); OK(says(c, "dist_to_maneuver:n:") == -1 && says(c, "slot_0_distance:n:") == -2, "0 m: %s", c);
    s.nudge = 1; wn_state_record(&s, &t, c, sizeof(c)); OK(says(c, "slot_0_distance:n:") == -3, "0 m again: %s", c);
    t.meters = 10; s.nudge = 0; wn_state_record(&s, &t, c, sizeof(c)); OK(says(c, "dist_to_maneuver:n:") == 10 && !strstr(c, "slot_0_distance"), "10 m: %s", c);
    for (i = 0; i < sizeof(far) / sizeof(far[0]); i++) {
        wn_shown a = { 1, WN_RIGHT, 0, 0, 7 }, b = { 1, WN_LEFT, 0, 0, 8 };
        a.meters = far[i].was; b.turn = far[i].t; b.meters = far[i].m;
        wn_state_init(&s, "x");
        OK(wn_state_say(&s, &a, 1000) == a.meters && wn_state_say(&s, &a, 1200) == a.meters, "the first turn as it is");
        OK(wn_state_say(&s, &b, 5000) == far[i].first && wn_state_say(&s, &b, 5599) == far[i].first, "%ld after %ld", b.meters, a.meters);
        OK(wn_state_say(&s, &b, 5600) == b.meters && wn_state_say(&s, &b, 5700) == b.meters, "and then %ld", b.meters);
    }
    { wn_shown a = { 1, WN_RIGHT, 0, 30, 7 }, b = { 1, WN_LEFT, 0, 30, 8 };
      wn_state_init(&s, "x"); wn_state_say(&s, &a, 0); OK(wn_state_say(&s, &b, 100) == 40, "a step"); b.meters = 20;
      OK(wn_state_say(&s, &b, 200) == 20 && wn_state_say(&s, &b, 300) == 20, "the display goes on: at once"); b.meters = 30; OK(wn_state_say(&s, &b, 400) == 30, "once a turn"); }
}

/* Both write at once; a reader like the JAR's looks. It must never see a Google record with a value of ours. */
static volatile int run = 1, google;
static void *phone_thread(void *p) {
    int fd = open(path, O_RDWR), i;
    char b[4096];
    (void)p;
    for (i = 0; run; i++) {
        int g = (i / 200) & 1, n = phone_text(b, sizeof(b), g ? "Google Maps" : "Waze", "Somewhere", g, 777);
        google = g; phone_put(fd, b, n);
        usleep(300);
    }
    close(fd);
    return NULL;
}
static void *ours_thread(void *p) {
    wn_state s;
    wn_shown t = { 1, WN_RIGHT, 0, 300, 1001 };
    (void)p;
    wn_state_init(&s, path);
    while (run) {
        wn_st st = wn_state_poll(&s);
        t.meters = 10 + (t.meters + 1) % 900;
        if (st == WN_ST_FREE || st == WN_ST_OURS) wn_state_show(&s, &t);
        else if (st == WN_ST_MIXED) wn_state_clear(&s);
        usleep(100);
    }
    wn_state_close(&s);
    return NULL;
}
static void race_test(int ms) {
    pthread_t a, b;
    char c[8192];
    long seen = 0, ours = 0, theirs = 0, mixed = 0, i;
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    close(fd);
    slow = 150;
    pthread_create(&a, NULL, phone_thread, NULL); pthread_create(&b, NULL, ours_thread, NULL);
    for (i = 0; i < ms * 10; i++) {
        if (slurp(c, sizeof(c)) > 0) {
            char *m = strstr(c, "waze_nav:n:1"), *g = strstr(c, "Google Maps");
            seen++; ours += m != NULL; theirs += g != NULL;
            /* the phone's record in front, a line of ours that counts behind it */
            if (!m && g && (strstr(c, "slot_0_type:n:2\n") || strstr(c, "dist_to_maneuver:n:777\n") == NULL)) mixed++;
        }
        usleep(100);
    }
    run = 0; pthread_join(a, NULL); pthread_join(b, NULL);
    printf("race: %ld reads, %ld ours, %ld Google's, %ld mixed\n", seen, ours, theirs, mixed);
    OK(ours > 50 && theirs > 50 && mixed == 0, "a mix was read");
}

/* Pictures packed and back, whatever is in them; broken files; the limits. */
static void shot_tests(void) {
    static const int sizes[][3] = { { 1920, 720, 1920 }, { 64, 64, 80 }, { 1, 1, 1 }, { 1, 50, 3 }, { 77, 1, 77 }, { 333, 41, 400 } };
    char dir[300], p[400];
    unsigned k, kind, seed = 7;
    long n;
    int i, x, y;
    wn_shots s;
    wn_reading r;
    wn_image im;
    struct stat st;
    uint8_t *px = NULL;
    FILE *log = fopen("/dev/null", "w");
    for (k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) for (kind = 0; kind < 5; kind++) {
        wn_image back = { NULL, 0, 0, 0 };
        uint8_t *b;
        im.w = sizes[k][0]; im.h = sizes[k][1]; im.stride = sizes[k][2];
        free(px); px = (uint8_t *)malloc((size_t)im.stride * im.h); im.px = px;
        for (y = 0; y < im.h; y++) for (x = 0; x < im.stride; x++) {
            seed = seed * 1103515245 + 12345;
            px[y * im.stride + x] = kind == 0 ? 0 : kind == 1 ? seed >> 16 : kind == 2 ? (x + y) / 9 : kind == 3 ? (x / 7 + y / 5) % 2 * 255
                : (x / 40 % 3 * 80 + (seed >> 28 == 0));
        }
        b = wn_shot_pack(&im, &n);
        i = b && wn_shot_unpack(b, n, &back) == 0 && back.w == im.w && back.h == im.h;
        for (y = 0; i && y < im.h; y++) i = !memcmp(back.px + (size_t)y * back.stride, px + (size_t)y * im.stride, (size_t)im.w);
        OK(i, "picture %u kind %u", k, kind);
        if (b && n > 40) {
            wn_image cut = { NULL, 0, 0, 0 };
            OK(wn_shot_unpack(b, n / 2, &cut) != 0, "half a file");
            for (x = 0; x < 20; x++) { seed = seed * 1103515245 + 12345; b[8 + (seed >> 8) % (n - 8)] ^= (uint8_t)(1 + (seed >> 24) % 255); }
            if (wn_shot_unpack(b, n, &cut) == 0) free((void *)cut.px);      /* no crash */
        }
        free(b); free((void *)back.px);
    }
    snprintf(dir, sizeof(dir), "%s.d", path);
    im.w = im.stride = 64; im.h = 64; free(px); im.px = px = (uint8_t *)calloc(64, 64);
    memset(&r, 0, sizeof(r));
    wn_shots_open(&s, dir);
    wn_shots_look(&s, &im, &r, 1000, log); OK(s.count == 1, "the first");
    wn_shots_look(&s, &im, &r, 9000, log); OK(s.count == 1, "nothing new");
    r.status = WN_OK; r.turn = WN_LEFT; wn_shots_look(&s, &im, &r, 9400, log); OK(s.count == 2, "a turn");
    r.meters = 90; wn_shots_look(&s, &im, &r, 13000, log); OK(s.count == 2, "only the distance");
    r.turn = WN_RIGHT; wn_shots_look(&s, &im, &r, 11000, log); OK(s.count == 2, "too soon");
    { wn_shots z = s; z.lost = 1; z.count = 0; OK(wn_shots_due(&z, &r, 11000), "a turn just lost"); OK(!wn_shots_due(&z, &r, 9800), "not every look");
      z.losses = WN_SHOTS_LOST; OK(!wn_shots_due(&z, &r, 11000), "enough of those"); }
    wn_shots_look(&s, &im, &r, 13400, log); OK(s.count == 3, "but not lost");
    wn_shots_look(&s, &im, &r, 33500, log); OK(s.count == 4, "now and then");
    wn_shots_open(&s, dir); OK(s.kept == 4 && !s.count && s.start == 2 && s.bytes > 0, "counted at the next start: %d", s.kept);
    for (i = 0; i < 50; i++) wn_shots_other(&s, &im, 1, log);
    OK(s.others == WN_SHOTS_OTHERS && s.kept == 4, "other displays %d", s.others);
    wn_shots_open(&s, dir); OK(s.kept == 4 && s.others == WN_SHOTS_OTHERS, "both counted");
    for (i = 0; i < 1000; i++) { r.turn = i % 2 ? WN_LEFT : WN_RIGHT; wn_shots_look(&s, &im, &r, 100000 + i * 20000LL, log); }
    OK(s.kept == WN_SHOTS_MAX && s.count == WN_SHOTS_MAX - 4, "a long drive may have all but the short one's, %d: %d of %d", WN_SHOTS_MAX, s.count, s.kept);
    for (k = 0; k < 4; k++) {               /* and four more: each gets its share, the clock at 1970 every time */
        wn_shots_open(&s, dir);
        for (i = 0; i < 1000; i++) { r.turn = i % 2 ? WN_LEFT : WN_RIGHT; wn_shots_look(&s, &im, &r, 100000 + i * 20000LL, log); }
        OK(s.kept == WN_SHOTS_MAX && s.count >= WN_SHOTS_MAX / (int)(k + 2) - 2, "drive %u: %d of %d", k + 2, s.count, s.kept);
    }
    { DIR *d = opendir(dir); struct dirent *e; int of[16] = { 0 };
      while (d && (e = readdir(d))) if (e->d_name[0] == 'p') of[atoi(strrchr(e->d_name, '_') + 2) & 15]++;
      if (d) closedir(d);
      for (i = 2, x = 0; i <= 6; i++) x += of[i] >= WN_SHOTS_MAX / 5 - 1;
      OK(x == 5, "five drives, a fifth each: %d %d %d %d %d", of[2], of[3], of[4], of[5], of[6]); }
    snprintf(p, sizeof(p), "%s/p9000_19700101_000000.wns", dir); { FILE *f = fopen(p, "w"); for (i = 0; i < 3000000; i++) fputc(1, f); fclose(f); }
    wn_shots_open(&s, dir); OK(s.start == 7 && s.no == 9000, "an old name counts as the oldest start: %d, %d", s.start, s.no); unlink(p);
    wn_shots_open(&s, dir); s.bytes = WN_SHOTS_BYTES; i = s.kept; r.turn = WN_UTURN_LEFT; wn_shots_look(&s, &im, &r, 1000, log);
    OK(s.count == 0 && s.stopped && s.bytes <= WN_SHOTS_BYTES, "no room to be had: no picture");
    { DIR *d = opendir(dir); struct dirent *e; int files = 0;
      while (d && (e = readdir(d))) if (e->d_name[0] == 'p' || e->d_name[0] == 'd') { snprintf(p, sizeof(p), "%s/%s", dir, e->d_name); if (!stat(p, &st) && st.st_size) files++; unlink(p); }
      if (d) closedir(d);
      OK(files <= WN_SHOTS_MAX + WN_SHOTS_OTHERS, "%d files", files); }
    rmdir(dir);
    free(px); fclose(log);
}

/* The phone's video: comes, stands still, comes again; no ring, one not made yet, somebody else's. */
static void video_tests(void) {
    uint32_t h[4] = { 0x48323634u, 100, 0xfffffff0u, 1 };
    char p[300];
    wn_video v;
    int fd;
    snprintf(p, sizeof(p), "%s.ring", path); unlink(p);
    wn_video_init(&v, p);
    OK(wn_video_still(&v, 1000) == -1, "no ring");
    fd = open(p, O_RDWR | O_CREAT, 0644);
    OK(wn_video_still(&v, 3000) == -1, "a ring of no size yet");
    OK(pwrite(fd, h, sizeof(h), 0) == sizeof(h), "written");
    OK(wn_video_still(&v, 5000) == 0, "found when it is there");
    OK(wn_video_still(&v, 5400) == 400, "nothing new for 400 ms");
    h[2] += 0x20; OK(pwrite(fd, h, sizeof(h), 0) == sizeof(h) && h[2] < 100, "the counter starts over at 4 GB");
    OK(wn_video_still(&v, 5500) == 500, "new bytes, once");
#define MORE(t) (h[2] += 0x20, pwrite(fd, h, sizeof(h), 0) == sizeof(h) ? wn_video_still(&v, t) : -9)
    OK(MORE(5530) == 530 && MORE(5560) == 0, "a video that runs");
    OK(wn_video_still(&v, 605560) == 600000, "ten minutes without any");
    h[1] = 200; OK(pwrite(fd, h, sizeof(h), 0) == sizeof(h) && wn_video_still(&v, 605600) == 600040, "only the counter counts");
    h[2] = 0; OK(pwrite(fd, h, sizeof(h), 0) == sizeof(h) && wn_video_still(&v, 605700) > 0 && MORE(605730) > 0 && MORE(605760) == 0, "a ring begun anew");
    { long long t = 700000, from; int k, twice, over = 0;
      for (twice = 0; twice < 2; twice++) {     /* pictures, then only the configuration every 3 s, once or twice */
          for (k = 0; k < 90; k++) MORE(t += 33);
          OK(wn_video_still(&v, t) == 0, "runs"); from = t; over = 0;
          for (k = 1; k <= 1500; k++) { long s = k % 300 == 0 || (twice && k > 4 && k % 300 == 4) ? MORE(from + k * 10) : wn_video_still(&v, from + k * 10); if (k >= 250 && s < WN_VIDEO_STILL_MS) over++; }
          OK(!over, "still for 15 s, %d looks said it runs", over); t = from + 15000;
          for (k = 0; k < 3; k++) MORE(t += 33);
          OK(wn_video_still(&v, t) == 0, "runs again after 3 pictures");
      }
      for (k = 0, over = 0; k < 600; k++) { from = t + (k % 5 ? 33 : 900); while ((t += 10) < from) if (wn_video_still(&v, t) >= WN_VIDEO_STILL_MS) over++; if (MORE(t) >= WN_VIDEO_STILL_MS) over++; }
      OK(!over, "gaps of 900 ms: %d looks said it stands", over);
      for (k = 0, over = 0; k < 50; k++) if (MORE(t += 1500) >= WN_VIDEO_STILL_MS) over++;
      OK(!over, "a slow program, looks 1.5 s apart: %d", over); }
    h[0] = 0; OK(pwrite(fd, h, sizeof(h), 0) == sizeof(h) && wn_video_still(&v, 609000) == -1, "not altscreen's ring");
    wn_video_close(&v); wn_video_close(&v);
    close(fd); unlink(p);
}

/* The record of the unit: the ends of logs, where they go, and that it stops with its marker. */
static void health_tests(void) {
    char d[256], t[300], a[300], b[300], text[400] = "";
    struct stat st;
    volatile int stop = 0;
    FILE *f;
    int i;
    snprintf(d, sizeof(d), "%s.h", path); mkdir(d, 0755);
    snprintf(a, sizeof(a), "%s/cluster.log", d); snprintf(b, sizeof(b), "%s/out", d);
    OK(wn_health_tail(a, b, 100) != 0, "no log, no copy");
    f = fopen(a, "w"); for (i = 0; i < 1000; i++) fprintf(f, "line %d\n", i); fclose(f);
    OK(wn_health_tail(a, b, 100) == 0 && stat(b, &st) == 0 && st.st_size <= 100 && st.st_size > 80, "its end: %ld", (long)st.st_size);
    f = fopen(b, "r"); OK(fgets(text, sizeof(text), f) && !strncmp(text, "line 9", 6), "from a whole line: %s", text); fclose(f);
    OK(wn_health_tail(a, b, 1000000) == 0 && stat(b, &st) == 0 && st.st_size == 8890, "all of a short one: %ld", (long)st.st_size);
    unlink(b);
    snprintf(t, sizeof(t), "%s/waze_nav.turned", d);
    OK(wn_health_run(d, d, NULL, a, a, 1, 1, &stop) == 0, "runs");
    snprintf(b, sizeof(b), "%s/waze_nav-of-cluster.log", d); OK(stat(b, &st) != 0, "nothing over the last drive's before its logs have moved");
    fclose(fopen(t, "w"));
    OK(wn_health_run(d, d, NULL, a, a, 1, 2, &stop) == 0, "runs");
    snprintf(b, sizeof(b), "%s/waze_nav-of-cluster.log", d); OK(stat(b, &st) == 0 && st.st_size == 8890, "the mod's log is kept"); 
    unlink(b); unlink(t);
    OK(wn_health_run(d, d, "/nowhere/marker", "/nowhere/a", a, 1, 0, &stop) == 0, "ends with its marker");
    snprintf(b, sizeof(b), "%s/waze_nav-of-cluster.idle.log", d); OK(stat(b, &st) == 0, "a start without a map apart"); unlink(b);
    snprintf(b, sizeof(b), "%s/waze_nav-health.log", d);
    f = fopen(b, "w"); for (i = 0; i < 260000; i++) fputc('x', f); fclose(f);
    wn_health_run(d, d, "/nowhere/marker", a, a, 1, 0, &stop);
    OK(stat(b, &st) == 0 && st.st_size < 2000, "a full log makes room: %ld", (long)st.st_size); unlink(b);
    snprintf(b, sizeof(b), "%s/waze_nav-health.old.log", d); OK(stat(b, &st) == 0 && st.st_size == 260000, "and is kept"); unlink(b);
    snprintf(b, sizeof(b), "%s/waze_nav-of-cluster.log", d); unlink(b);
    unlink(a); rmdir(d);
}

int main(int argc, char **argv) {
    if (argc == 6 && !strcmp(argv[1], "record")) {
        wn_state s; wn_shown t; char b[4096];
        wn_state_init(&s, "x");
        t.active = 1; t.turn = (wn_turn)atoi(argv[2]); t.angle = atoi(argv[3]); t.meters = atol(argv[4]); t.id = atoi(argv[5]);
        if (wn_state_record(&s, &t, b, sizeof(b)) < 0) return 1;
        fputs(b, stdout);
        return 0;
    }
    snprintf(path, sizeof(path), "%s/waze_nav_unit.%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    filter_tests(); blank_tests(); state_tests(); say_tests(); shot_tests(); health_tests(); video_tests(); race_test(argc > 1 ? atoi(argv[1]) : 3000);
    unlink(path);
    printf("%d checks, %d failed\n", all, bad);
    return bad != 0;
}
