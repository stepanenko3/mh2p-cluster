/*
 * waze_nav - the turn and distance of Waze's card, read off the cockpit's picture, for Audi's box and the head-up
 * display. Waze sends the car no turns; its card is in the CarPlay map.
 *
 *   waze_nav --mode=probe|log|show [options]
 *     probe  shows nothing: displays, pictures (--shots=FOLDER), how long a read takes, what happens to the state file
 *     log    shows nothing, logs what it would show
 *     show   writes the turn to the state file while Waze guides
 *   waze_nav --mode=health --dir=FOLDER [--while=FILE] [--from=/tmp]     load, memory and programs of the unit (wn_health.c)
 *   waze_nav --cleanup [--state=FILE]     takes back a record left behind by a crash
 *
 * It only ever writes the state file of the phone's guidance, its log and (probe, log) pictures, within the limits of wn_shot.h.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#include "wn_filter.h"
#include "wn_health.h"
#include "wn_shot.h"
#include "wn_source.h"
#include "wn_state.h"
#include "wn_video.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef WN_VERSION
#define WN_VERSION "dev"
#endif

static volatile int g_stop;
static void on_stop(int s) { (void)s; g_stop = 1; }
/* A read that hangs: leave; waze_nav.sh takes our record back and starts anew. */
static void on_alarm(int s) { (void)s; _exit(75); }

/* The app's name as the phone gives it. */
static int is_waze(const char *app) {
    for (; *app; app++) if (!strncasecmp(app, "waze", 4)) return 1;
    return 0;
}

#ifdef WN_SIM
#include "test/sim/sim.h"           /* the simulator's clock, for tests on a computer */
#else
static long long now_ms(void) {
#ifdef CLOCK_MONOTONIC
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) == 0) return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
#endif
    { struct timeval v; gettimeofday(&v, NULL); return (long long)v.tv_sec * 1000 + v.tv_usec / 1000; }
}
#endif

static FILE *g_log;
/* Bytes the log may still grow; waze_nav.sh keeps one older log. What comes with every picture (CHAT) leaves the last
 * part to the minutes, the map's comings and goings and the errors: else a long drive's log would just stop. */
#define LOG_MAX  450000
#define LOG_KEPT 90000
static long g_left = LOG_MAX;
#define CHAT(...) do { if (g_left > LOG_KEPT) { LOG(__VA_ARGS__); if (g_left <= LOG_KEPT) LOG("no more of the single readings"); } } while (0)
#define LOG(...) do { if (g_left > 0) { struct timeval v_; time_t t_; struct tm *m_; gettimeofday(&v_, NULL); t_ = v_.tv_sec; m_ = localtime(&t_); \
    g_left -= fprintf(g_log, "%02d:%02d:%02d.%03d ", m_->tm_hour, m_->tm_min, m_->tm_sec, (int)(v_.tv_usec / 1000)); \
    g_left -= fprintf(g_log, __VA_ARGS__); fputc('\n', g_log); fflush(g_log); } } while (0)

static int same(const wn_shown *a, const wn_shown *b) {
    return a->active == b->active && a->turn == b->turn && a->angle == b->angle && a->meters == b->meters && a->id == b->id;
}

static const char *opt(const char *a, const char *name) {
    size_t n = strlen(name);
    return !strncmp(a, name, n) && a[n] == '=' ? a + n + 1 : NULL;
}

int main(int argc, char **argv) {
    const char *state_path = "/tmp/cluster_cp.state", *session = "/tmp/altscreen_session", *video = "/tmp/altscreen_video", *ring = WN_VIDEO_RING;
    const char *mode = "", *src = "2", *log_path = NULL, *shots_dir = NULL, *dir = NULL, *from = "/tmp", *mark = NULL, *v;
    wn_rect area = { 0, 0, 0, 0 };
    int may = 0, might = 0, cleanup = 0, every = 400, pace, cost = -1, seconds = 0, i, show, trial, probe;
    wn_source *source = NULL;
    wn_reader *reader = NULL;
    wn_filter filter;
    wn_video phone;
    static wn_state state;
    static wn_shots shots;
    wn_st st = WN_ST_NONE, prev_st = WN_ST_NONE;
    wn_reading rd, last_rd;
    long long start, t, next_frame = 0, next_alive = 0, next_others = 0, free_since = -1, busy_at = 0, next_report, read_ms = 0, find_ms = 0, tries = 0, slowest = 0;
#define IDLE_MS 10000           /* no turn on the display for so long: half as many looks, each a search of the whole picture */
    int failed = 0, opened = 0;         /* failed: in a row */
    long grey_ms = 0, grey_was = 0, grey, frames = 0, fails = 0, oks = 0, writes = 0, lost = 0, last_changes = 0, frames0 = 0;
    long long read0 = 0, find0 = 0, slowest0 = 0;
    long blanks = 0, still = 0, stood = 0, stands = 0;      /* stood: the video stands still, for so long; stands: how often it did */
    long long looked = 0, before = 0;   /* the last look; how long before the first one with the turn that was */
    long long empty_since = -1;
    int told = 0, watched = 1, quiet = 0, unsaid = 0;   /* quiet: the phone has said nothing about a route; unsaid: nor which app it is */
    long long last_ok = 0, blank_since = -1;
    int alive = 0, mine = 0, odd_logged = 0, reported = 0;
    wn_shown put;
    clock_t cpu0;

    for (i = 1; i < argc; i++) {
        if ((v = opt(argv[i], "--mode"))) mode = v;
        else if ((v = opt(argv[i], "--state"))) state_path = v;
        else if ((v = opt(argv[i], "--session"))) session = v;
        else if ((v = opt(argv[i], "--video"))) video = v;
        else if ((v = opt(argv[i], "--ring"))) ring = v;
        else if ((v = opt(argv[i], "--source"))) src = v;
        else if ((v = opt(argv[i], "--log"))) log_path = v;
        else if ((v = opt(argv[i], "--shots"))) shots_dir = v;
        else if ((v = opt(argv[i], "--dir"))) dir = v;
        else if ((v = opt(argv[i], "--from"))) from = v;
        else if ((v = opt(argv[i], "--while"))) mark = v;
        else if ((v = opt(argv[i], "--every"))) every = atoi(v);
        else if ((v = opt(argv[i], "--seconds"))) seconds = atoi(v);
        else if ((v = opt(argv[i], "--area")) && sscanf(v, "%d,%d,%d,%d", &area.x, &area.y, &area.w, &area.h) == 4) ;
        else if (!strcmp(argv[i], "--cleanup")) cleanup = 1;
        else { fprintf(stderr, "waze_nav " WN_VERSION ": unknown option %s\n", argv[i]); return 2; }
    }
    wn_state_init(&state, state_path);
    state.first = 3;
    if (cleanup) {
        st = wn_state_poll(&state);
        return (st == WN_ST_OURS || st == WN_ST_MIXED) && wn_state_clear(&state) != 0 ? 1 : 0;
    }
    if (!strcmp(mode, "health") && dir) {
        (void)!nice(5);
        signal(SIGTERM, on_stop); signal(SIGINT, on_stop); signal(SIGHUP, on_stop);
        signal(SIGALRM, on_alarm);
        return wn_health_run(dir, from, mark, session, video, every >= 1000 ? every / 1000 : 10, seconds, &g_stop);
    }
    trial = !strcmp(mode, "trial");             /* shows like show, keeps pictures like log */
    show = trial || !strcmp(mode, "show");
    probe = !strcmp(mode, "probe");
    if ((!show && !probe && strcmp(mode, "log")) || every < 100) { fprintf(stderr, "waze_nav " WN_VERSION ": --mode=probe|log|trial|show\n"); return 2; }
    g_log = log_path ? fopen(log_path, "a") : stderr;
    if (!g_log) g_log = stderr;
    else if (log_path && fseek(g_log, 0, SEEK_END) == 0 && ftell(g_log) > 0) g_left -= ftell(g_log);
    (void)!nice(1);
    signal(SIGTERM, on_stop); signal(SIGINT, on_stop); signal(SIGHUP, on_stop);
    signal(SIGALRM, on_alarm);
    LOG("waze_nav " WN_VERSION ", mode %s", mode);
    wn_video_init(&phone, ring);
    wn_filter_init(&filter, 1000 + (int)(time(NULL) % 20000));
    memset(&last_rd, 0, sizeof(last_rd));
    memset(&put, 0, sizeof(put));
    if (shots_dir && (trial || !show)) wn_shots_open(&shots, shots_dir);
    pace = every;
    start = now_ms();
    next_report = start + 60000;
    cpu0 = clock();

    while (!g_stop && (!seconds || now_ms() - start < seconds * 1000LL)) {
        int changed = 0, blank;
        alarm(20);
        t = now_ms();
        if (t >= next_alive) {
            int a = access(session, F_OK) == 0 && access(video, F_OK) == 0;
            next_alive = t + 250;
            if (a != alive) LOG("CarPlay map %s", a ? "on" : "off");
            alive = a;
        }
        /* The phone's video stands still: what is on the display is old, however well it reads, and nothing is shown. */
        still = alive ? wn_video_still(&phone, t) : 0;
        if (alive && (still >= 0) != watched) { watched = still >= 0; LOG("the phone's video %s", watched ? "can be watched" : "cannot be watched: no ring"); }
        if (still >= WN_VIDEO_STILL_MS) {
            if (!stood) { stands++; CHAT("the phone's video stands still: its last picture is an old one"); }
            stood = still;
            if (filter.now.active) changed = 1;
            wn_filter_reset(&filter);
        } else if (stood) { CHAT("%s after %ld ms", alive ? "the phone's video goes on" : "the map is off", stood); stood = 0; }
        st = wn_state_poll(&state);
        if ((st == WN_ST_NONE || st == WN_ST_EMPTY) && prev_st != st && access(state_path, F_OK) == 0) { usleep(1000); st = wn_state_poll(&state); }
        if (st != prev_st && !(prev_st == WN_ST_FREE && st == WN_ST_OURS) && !(prev_st == WN_ST_OURS && st == WN_ST_FREE)) {
            static const char *names[] = { "none", "busy", "free", "ours", "mixed", "empty", "no session" };
            CHAT("state file: %s (session %d, app \"%s\", supports_rg %d, route_state %d, %d bytes)",
                names[st], state.session, state.app, state.supports_rg, state.route_state, state.size);
        }
        if (probe && state.changes != last_changes) {
            CHAT("state file changed: session %d, app \"%s\", supports_rg %d, route_state %d, %d bytes",
                state.session, state.app, state.supports_rg, state.route_state, state.size);
            last_changes = state.changes;
        }
        prev_st = st;
        /* Empty for a moment: the phone is writing. */
        if (st != WN_ST_EMPTY) empty_since = -1;
        else {
            if (empty_since < 0) empty_since = t;
            if (t - empty_since < 1000) st = WN_ST_NONE;
        }

        /* May we show at all? Not within a second of another app's guidance. A phone that does not say its app is Waze
         * must have been without turns for 3 s: another one may be about to guide. The picture is looked at right away. */
        if (st == WN_ST_BUSY) busy_at = t;
        /* No record at all, or only "no session", while the map runs: after a start of the car Waze goes on with its route and
         * the phone says nothing about it until the next one (seen in a car: six minutes and more without a turn). An app that
         * guides says so with its first turn. So these count as free, from 3 s after the map or the "no session" came. */
        if (!alive) quiet = 0;
        else if (st == WN_ST_EMPTY || st == WN_ST_QUIET) {
            if (!quiet) { free_since = t; unsaid = 1; if (filter.now.active) { wn_filter_reset(&filter); changed = 1; } }
            quiet = 1;
        } else if (st != WN_ST_NONE) quiet = 0;
        if (st == WN_ST_FREE) unsaid = 0;
        if (st == WN_ST_FREE || st == WN_ST_OURS || quiet) { if (free_since < 0) free_since = t; }
        else if (st != WN_ST_NONE || !alive) free_since = -1;
        if (!alive || free_since < 0) {
            if (filter.now.active) { wn_filter_reset(&filter); changed = 1; }
            if (st == WN_ST_OURS || st == WN_ST_MIXED) { wn_state_clear(&state); CHAT("our turn taken back"); }
            mine = 0;
        }

        may = alive && free_since >= 0 && t - free_since >= (is_waze(state.app) && !unsaid ? 0 : 3000) && (!busy_at || t - busy_at >= 1000);
        if (may && !might && filter.now.active) changed = 1;
        might = may;

        if (t >= next_frame && alive && !stood && (probe || free_since >= 0)) {
            wn_image im;
            next_frame = t + pace;
            if (!source && t >= tries) {
                tries = t + (opened++ < 5 ? 30000 : 300000);
                source = wn_source_open(src, &area, g_log);
                if (!source) LOG("no picture source");
                else if (opened > 1) LOG("the display opened again");
            }
            if (source && wn_source_grab(source, &im) == 0) {
                long long a = now_ms(), b;
                failed = 0;
                if (!reader) reader = wn_reader_new(im.w, im.h);
                if (!reader) { LOG("no memory"); break; }
                wn_reader_fill(reader, wn_source_fill, source);
                wn_reader_ways(reader, filter.now.active ? 4 : 3);      /* all of them within the looks it takes to call a card gone */
                wn_read(reader, &im, &rd);
                b = now_ms();
                grey = wn_source_grey_ms(source) - grey_was;            /* done while the reader looks; the log counts it to the reading */
                grey_was += grey; grey_ms += grey;
                read_ms += a - t + grey; find_ms += b - a - grey; frames++;
                if (b - t > slowest) slowest = b - t;
                if (b - t > slowest0) slowest0 = b - t;
                /* a tenth of one core at most (probe: a quarter), so 5 looks a second only where one takes 20 ms or less */
                cost = cost < 0 ? (int)(b - t) : (cost * 7 + (int)(b - t) + 4) / 8;
                pace = probe ? (cost * 4 > every ? cost * 4 : every) : cost * 10 > every ? every : cost * 10 < 200 ? (every < 200 ? every : 200) : cost * 10;
                if (rd.status == WN_OK) { oks++; last_ok = t; }
                if (t - last_ok >= IDLE_MS && pace < 2 * every) { pace = 2 * every; next_frame = t + pace; }
                /* the map's window itself can be away for a moment, the card with it: that is no picture without a card */
                blank = 0;
                if (rd.status == WN_NO_CARD && filter.place.w) {
                    wn_source_fill(source, filter.place.x, filter.place.y, filter.place.w, filter.place.h, 1);
                    blank = wn_blank(&im, &filter.place);
                }
                if (blank && blank_since < 0) { blank_since = t; blanks++; }
                else if (!blank && blank_since >= 0) { CHAT("nothing where the card was for %d ms (%ld times so far)", (int)(t - blank_since), blanks); blank_since = -1; }
                if (rd.status != last_rd.status || rd.turn != last_rd.turn || rd.meters != last_rd.meters)
                    CHAT("read: %s%s%s, %s, card %d,%d %dx%d%s%s", wn_status_name(rd.status), rd.turn ? " " : "",
                        rd.turn ? wn_turn_name(rd.turn) : "", rd.text, rd.card.x, rd.card.y, rd.card.w, rd.card.h,
                        rd.why[0] ? ", " : "", rd.why);
                if (rd.status == WN_ODD_ICON && last_rd.status != WN_ODD_ICON && odd_logged < 40) {
                    char art[2048];
                    wn_icon_text(&im, &rd, art, sizeof(art));
                    odd_logged++;
                    CHAT("icon not known:\n%s", art);
                }
                shots.lost = filter.now.active && rd.status != WN_OK && !blank;
                if (shots_dir && (trial || !show) && (!blank || shots.count < 20) && wn_shots_due(&shots, &rd, t)) {
                    wn_source_fill(source, 0, 0, im.w, im.h, 1);
                    wn_shots_look(&shots, &im, &rd, t, g_log);
                }
                last_rd = rd;
                if (rd.status == WN_OK) {
                    wn_rect round = wn_round(&im, &rd.card);
                    wn_source_fill(source, round.x, round.y, round.w, round.h, 1);
                    rd.print = wn_print(&im, &round);
                }
                if (free_since >= 0 && wn_filter_push(&filter, blank ? NULL : &rd, t)) changed = 1;
                if (filter.cand.count == 1 && filter.cand.first == t) before = looked ? t - looked : 0;
                looked = t;
                /* A turn seen for the first time, or its card gone: the look that confirms it comes sooner. But not so soon
                 * that it finds the same picture: one caught while the card changes, half old and half new, would confirm itself. */
                if (filter.gone || (blank && filter.now.active)) next_frame = t + (pace < 200 ? pace / 2 : 100);
                else if (filter.cand.count) next_frame = t + (pace / 2 < 220 ? 220 : pace / 2);
                /* after the first pictures: whatever happens in here, those are logged */
                if (probe && frames >= 20 && !reported++) { alarm(20); wn_source_report(source, g_log); }
                /* what the other displays show: right after that, then every two minutes */
                if (probe && shots_dir && reported && t >= next_others && shots.others < WN_SHOTS_OTHERS && !shots.stopped) {
                    wn_image other;
                    int k, rc, id = 0;
                    next_others = t + 120000;
                    for (k = 0; k < 16; k++) {
                        alarm(20);
                        if ((rc = wn_source_other(source, k, &other, &id, g_log)) < 0) break;
                        if (rc == 0) { wn_shots_other(&shots, &other, id, g_log); free((void *)other.px); }
                    }
                }
            } else {
                if (source && !fails++) LOG("the display could not be read");
                if (source && ++failed >= 10 && t >= tries) {     /* the display may have gone and come back: take it anew */
                    wn_source_close(source);
                    source = NULL; failed = 0; grey_was = 0;
                }
                if (wn_filter_push(&filter, NULL, t)) changed = 1;
            }
        }
        if (changed && (may || !filter.now.active)) {
            if (filter.now.active) CHAT("%s #%d: %s %d, %ld m", show ? "show" : "would show", filter.now.id,
                                       wn_turn_name(filter.now.turn), filter.now.angle, filter.now.meters);
            else CHAT("%s nothing", show ? "show" : "would show");
        }

        if (show && may) {
            wn_shown say = filter.now;
            if (say.active) say.meters = wn_state_say(&state, &filter.now, t);
            st = wn_state_poll(&state);                 /* again, right before writing */
            if (say.active && (st == WN_ST_FREE || (quiet && (st == WN_ST_EMPTY || st == WN_ST_QUIET)) || (st == WN_ST_OURS && (!mine || !same(&put, &say))))) {
                if (st != WN_ST_OURS && mine) lost++;
                if (wn_state_show(&state, &say) == 0) {
                    mine = 1; put = say; writes++;
                    if (put.id != told) CHAT("#%d written %lld ms after the first picture with it (the look before that one: %lld ms earlier)",
                                             put.id, now_ms() - filter.first_ms, before);
                    told = put.id;
                }
            } else if (!filter.now.active && st == WN_ST_OURS) {
                wn_state_clear(&state);
                mine = 0;
            }
        }
        if (t >= next_report) {
            next_report = t + 60000;
            if (alive) LOG("minute: %ld pictures (%ld with a turn, %ld failed), read %lld ms (%ld of it grey), find %lld ms, slowest %lld ms, "
                "%ld records of the phone's, %ld written, %ld written over by the phone, video still %ld times, processor %.1f %%; this minute: %ld pictures, read %lld ms, find %lld ms, slowest %lld ms, every %d ms",
                frames, oks, fails, frames ? read_ms / frames : 0, frames ? grey_ms / frames : 0, frames ? find_ms / frames : 0, slowest, state.changes, writes, lost, stands,
                100.0 * (double)(clock() - cpu0) / CLOCKS_PER_SEC / ((double)(t - start) / 1000.0),
                frames - frames0, frames > frames0 ? (read_ms - read0) / (frames - frames0) : 0,
                frames > frames0 ? (find_ms - find0) / (frames - frames0) : 0, slowest0, pace);
            frames0 = frames; read0 = read_ms; find0 = find_ms; slowest0 = 0;
        }
        usleep((alive ? 10 : 100) * 1000);      /* without a map there is nothing to be quick about */
    }
    alarm(0);
    st = wn_state_poll(&state);
    if (st == WN_ST_OURS || st == WN_ST_MIXED) wn_state_clear(&state);
    LOG("waze_nav ends: %ld pictures, %ld with a turn, %ld records of the phone's, %ld written, %ld written over", frames, oks, state.changes, writes, lost);
    wn_source_close(source);
    wn_reader_free(reader);
    wn_video_close(&phone);
    wn_state_close(&state);
    return 0;
}
