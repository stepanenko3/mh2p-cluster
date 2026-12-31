/*
 * wn_health - a record of the unit for the trial modes (waze_turns=probe or log), in a process of its own so that it
 * neither slows the reader nor ends with it:
 *
 *   waze_nav-health.log          every 10 s the load of each core and the free memory; once a minute the busiest programs,
 *                                those that came and went (a crash shows as one), free space, memory of the mod's programs
 *   waze_nav-of-NAME.log         the end of the mod's own log /tmp/NAME.log, which a restart of the MMI would lose;
 *                                .idle.log from a start in which no CarPlay map ran, .old.log to .old4.log from the
 *                                drives before: waze_nav.sh renames them together with its own log and then makes
 *                                waze_nav.turned, before which nothing is written over the last drive's
 *
 * It only reads: /proc the way pidin does, and files. No process is stopped or changed. The logs stay below 3.8 MB.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#include "wn_health.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <devctl.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/syspage.h>
#endif

#define LOG_MOST 250000L        /* then .old */
#define TAIL_MOST 65536L
#define PROCS 400
#define CORES 8

typedef struct { int pid, threads, seen; uint64_t born, ran, before; char name[40]; } proc;

static FILE *g_f;
static char g_path[256];

static void line(const char *fmt, ...) {
    time_t t = time(NULL);
    struct tm *m = localtime(&t);
    va_list a;
    if (!g_f) return;
    if (m) fprintf(g_f, "%02d-%02d %02d:%02d:%02d ", m->tm_mon + 1, m->tm_mday, m->tm_hour, m->tm_min, m->tm_sec);
    va_start(a, fmt); vfprintf(g_f, fmt, a); va_end(a);
    fputc('\n', g_f);
}

static void open_log(void) {
    struct stat st;
    if (g_f) fclose(g_f);
    if (stat(g_path, &st) == 0 && st.st_size > LOG_MOST) {
        char old[272];
        snprintf(old, sizeof(old), "%.*s.old.log", (int)strlen(g_path) - 4, g_path);
        rename(g_path, old);
    }
    g_f = fopen(g_path, "a");
}

static int64_t mono_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

int wn_health_tail(const char *from, const char *to, long most) {
    char tmp[300], buf[4096];
    FILE *i = fopen(from, "rb"), *o;
    long size;
    size_t n;
    int c, bad;
    if (!i) return -1;
    if (fseek(i, 0, SEEK_END) != 0 || (size = ftell(i)) < 0 || fseek(i, size > most ? size - most : 0, SEEK_SET) != 0) { fclose(i); return -1; }
    if (size > most) while ((c = fgetc(i)) != EOF && c != '\n') ;
    snprintf(tmp, sizeof(tmp), "%s.new", to);
    if (!(o = fopen(tmp, "wb"))) { fclose(i); return -1; }
    while (most > 0 && (n = fread(buf, 1, most < (long)sizeof(buf) ? (size_t)most : sizeof(buf), i)) > 0) { fwrite(buf, 1, n, o); most -= (long)n; }
    bad = ferror(o) | ferror(i);
    bad |= fclose(o);
    fclose(i);
    if (bad || rename(tmp, to) != 0) { remove(tmp); return -1; }
    return 0;
}

/* ---- the unit ---- */
#ifdef __QNXNTO__
static int cores(void) { int n = _syspage_ptr->num_cpu; return n > CORES ? CORES : n; }

/* How long each core has idled, in ns: the time of process 1's first threads, one per core. */
static int idle(uint64_t *ns, int n) {
    union { procfs_status s; char room[1024]; } u;
    int fd = open("/proc/1/as", O_RDONLY), i, rc = 0;
    if (fd < 0) return -1;
    for (i = 0; i < n && !rc; i++) {
        memset(&u, 0, sizeof(u));
        u.s.tid = i + 1;
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &u.s, sizeof(u.s), NULL) != EOK || u.s.tid != i + 1) rc = -1;
        ns[i] = u.s.sutime;
    }
    close(fd);
    return rc;
}

static long ram_free(void) { struct stat st; return stat("/proc", &st) == 0 ? (long)(st.st_size >> 20) : -1; }

static long ram_all(void) {
    const struct asinfo_entry *as = SYSPAGE_ENTRY(asinfo);
    const char *names = SYSPAGE_ENTRY(strings)->data;
    uint64_t sum = 0;
    unsigned i, n = _syspage_ptr->asinfo.entry_size / sizeof(*as);
    for (i = 0; i < n; i++) if (!strcmp(names + as[i].name, "ram")) sum += as[i].end - as[i].start + 1;
    return (long)(sum >> 20);
}

static int proc_open(int pid) { char p[32]; snprintf(p, sizeof(p), "/proc/%d/as", pid); return open(p, O_RDONLY); }

static int look(int pid, proc *p, int named) {
    union { procfs_info i; char room[1024]; } u;
    union { procfs_debuginfo d; char room[1024]; } m;
    int fd = proc_open(pid), rc = -1;
    if (fd < 0) return -1;
    memset(&u, 0, sizeof(u));
    if (devctl(fd, DCMD_PROC_INFO, &u.i, sizeof(u.i), NULL) == EOK) {
        rc = 0;
        p->pid = pid; p->threads = (int)u.i.num_threads; p->born = u.i.start_time; p->ran = u.i.utime + u.i.stime;
        if (pid == 1) {         /* without the time its threads idled */
            uint64_t ns[CORES], off = 0;
            int c, n = cores();
            if (idle(ns, n) == 0) for (c = 0; c < n; c++) off += ns[c];
            p->ran = p->ran > off ? p->ran - off : 0;
        }
        if (!named) {
            const char *s = "?", *e;
            memset(&m, 0, sizeof(m));
            m.d.vaddr = u.i.base_address;
            if (devctl(fd, DCMD_PROC_MAPDEBUG_BASE, &m.d, sizeof(m), NULL) == EOK && m.d.path[0]) s = m.d.path;
            m.room[sizeof(m) - 1] = 0;
            if (pid == 1) s = "procnto";
            if ((e = strrchr(s, '/'))) s = e + 1;
            snprintf(p->name, sizeof(p->name), "%s", s);
        }
    }
    close(fd);
    return rc;
}

/* The memory only this process has, in kB: what grows when it leaks. */
static long own_kb(int pid) {
    int fd = proc_open(pid), n = 0, i, got = 0;
    uint64_t sum = 0;
    procfs_mapinfo *m;
    if (fd < 0) return -1;
    if (devctl(fd, DCMD_PROC_MAPINFO, NULL, 0, &n) != EOK || n <= 0 || n > 4000 || !(m = calloc((size_t)n, sizeof(*m)))) { close(fd); return -1; }
    if (devctl(fd, DCMD_PROC_MAPINFO, m, (size_t)n * sizeof(*m), &got) != EOK) got = 0;
    if (got < n) n = got;
    for (i = 0; i < n; i++) if ((m[i].flags & MAP_TYPE) == MAP_PRIVATE && (m[i].flags & MAP_ANON) && !(m[i].flags & MAP_STACK)) sum += m[i].size;
    free(m);
    close(fd);
    return n > 0 ? (long)(sum >> 10) : -1;
}
#else   /* a computer: the logs can be tried, the figures cannot */
static int cores(void) { return 1; }
static int idle(uint64_t *ns, int n) { (void)ns; (void)n; return -1; }
static long ram_free(void) { return -1; }
static long ram_all(void) { return -1; }
static int look(int pid, proc *p, int named) { (void)pid; (void)p; (void)named; return -1; }
static long own_kb(int pid) { (void)pid; return -1; }
#endif

static proc g_p[PROCS];
static int g_n;

static int ours(const char *name) {
    static const char *const n[] = { "waze_nav", "cluster", "maneuver_render", "dio_manager", "dio_manager.real", "gal", "gal.real" };
    size_t i;
    for (i = 0; i < sizeof(n) / sizeof(n[0]); i++) if (!strcmp(name, n[i])) return 1;
    return 0;
}

static uint64_t spent(const proc *p) { return p->ran > p->before ? p->ran - p->before : 0; }

static int busier(const void *a, const void *b) {
    const proc *p = a, *q = b;
    uint64_t x = spent(p), y = spent(q);
    return x < y ? 1 : x > y ? -1 : 0;
}

static void programs(int64_t ms, int first) {
    char text[1200];
    size_t len = 0;
    int i, k, told = 0, scan_from = (int)(mono_ms() & 0x7fffffff);
    DIR *d = opendir("/proc");
    struct dirent *e;
    if (!d) { if (first) line("programs: /proc cannot be read, errno %d", errno); return; }
    for (i = 0; i < g_n; i++) g_p[i].seen = 0;
    while ((e = readdir(d))) {
        int pid = atoi(e->d_name);
        proc now, *p = NULL;
        if (pid <= 0) continue;
        for (i = 0; i < g_n && !p; i++) if (g_p[i].pid == pid) p = &g_p[i];
        memset(&now, 0, sizeof(now));
        if (look(pid, &now, p != NULL) != 0) continue;
        if (p && p->born != now.born) { p = NULL; look(pid, &now, 0); }        /* the number was given out again */
        if (p) { p->before = p->ran; p->ran = now.ran; p->threads = now.threads; p->seen = 1; }
        else if (g_n < PROCS) {
            now.seen = 1;
            now.before = first ? now.ran : 0;
            g_p[g_n++] = now;
            if (!first && told++ < 20) line("starts: %s, pid %d", now.name, pid);
        }
    }
    closedir(d);
    for (i = k = 0; i < g_n; i++) {
        if (g_p[i].seen) g_p[k++] = g_p[i];
        else if (told++ < 40) line("ended: %s, pid %d", g_p[i].name, g_p[i].pid);
    }
    g_n = k;
    if (!g_n) { if (first) line("programs: no figures"); return; }
    if (first) { line("programs: %d", g_n); return; }
    qsort(g_p, (size_t)g_n, sizeof(g_p[0]), busier);
    text[0] = 0;
    for (i = 0; i < g_n && len < sizeof(text) - 100; i++) {
        double pc = ms > 0 ? (double)spent(&g_p[i]) / 1e4 / (double)ms : 0;
        if ((i >= 8 || pc < .05) && !ours(g_p[i].name)) continue;
        len += (size_t)snprintf(text + len, sizeof(text) - len, "%s%s %.1f%% (%d threads)", len ? ", " : "", g_p[i].name, pc, g_p[i].threads);
    }
    line("programs: %d, of one core: %s; looked in %d ms", g_n, text, (int)(mono_ms() & 0x7fffffff) - scan_from);
}

static void memory(void) {
    char text[400];
    size_t len = 0;
    int i;
    text[0] = 0;
    for (i = 0; i < g_n && len < sizeof(text) - 80; i++) if (ours(g_p[i].name)) {
        long kb = own_kb(g_p[i].pid);
        if (kb >= 0) len += (size_t)snprintf(text + len, sizeof(text) - len, "%s%s (%d) %ld kB", len ? ", " : "", g_p[i].name, g_p[i].pid, kb);
    }
    if (len) line("memory of its own: %s", text);
}

static struct { long size; time_t at; } last[8];

/* The mod's logs live in RAM: their ends go where a restart leaves them. */
static void tails(const char *dir, const char *from) {
    static const char *const names[] = { "altscreen", "cluster", "cluster_daemon", "dio_cluster", "maneuver_render", "carplay_phone", "komo_hook", "turn_anim_start" };
    char a[256], b[256];
    static int was;
    unsigned i;
    int driven;
    snprintf(a, sizeof(a), "%s/waze_nav.turned", from);
    driven = access(a, F_OK) == 0;
    if (driven != was) memset(last, 0, sizeof(last));
    was = driven;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        struct stat st;
        snprintf(b, sizeof(b), "%s/waze_nav-of-%s%s.log", dir, names[i], driven ? "" : ".idle");
        snprintf(a, sizeof(a), "%s/%s.log", from, names[i]);
        if (stat(a, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0 || ((long)st.st_size == last[i].size && st.st_mtime == last[i].at)) continue;
        if (wn_health_tail(a, b, TAIL_MOST) == 0) { last[i].size = (long)st.st_size; last[i].at = st.st_mtime; }
    }
}

int wn_health_run(const char *dir, const char *from, const char *mark, const char *session, const char *video,
                  int step, int seconds, const volatile int *stop) {
    uint64_t was[CORES], now[CORES];
    int n = cores(), i, k = 0, have, per_minute = step > 0 && step < 60 ? 60 / step : 1;
    int64_t start = mono_ms(), then = start, minute = start;
    long all = ram_all(), least = -1;
    time_t wall = time(NULL);
    snprintf(g_path, sizeof(g_path), "%s/waze_nav-health.log", dir);
    memset(last, 0, sizeof(last));
    g_n = 0;
    open_log();
    if (!g_f) return 1;
    line("==== starts %lld s after the unit, %d cores, %ld MB", (long long)(start / 1000), n, all);
    have = idle(was, n) == 0;
    if (!have) line("load: not to be had, errno %d", errno);
    programs(0, 1);
    fflush(g_f);
    while (!*stop && (!mark || access(mark, F_OK) == 0) && (!seconds || mono_ms() - start < seconds * 1000LL)) {
        char load[80];
        size_t len = 0;
        double sum = 0;
        int64_t t;
        int map;
        long ram;
        time_t w;
        for (i = 0; i < step && !*stop; i++) { alarm(60); sleep(1); }
        t = mono_ms(); w = time(NULL);
        if (llabs((long long)(w - wall) - (t - then) / 1000) > 5) line("the clock was set, by %lld s", (long long)(w - wall) - (t - then) / 1000);
        wall = w;
        map = access(session, F_OK) == 0 && access(video, F_OK) == 0;
        load[0] = 0;
        if (have && idle(now, n) == 0 && t > then) {
            for (i = 0; i < n; i++) {
                double b = 100.0 - (double)(now[i] - was[i]) / 1e4 / (double)(t - then);
                b = b < 0 ? 0 : b > 100 ? 100 : b;
                sum += b; was[i] = now[i];
                len += (size_t)snprintf(load + len, sizeof(load) - len, "%s%.0f", i ? " " : "", b);
            }
        }
        ram = ram_free();
        if (least < 0 || ram < least) least = ram;
        line("load %.0f%% (%s), free %ld MB, least %ld, map %s", sum / n, load, ram, least, map ? "on" : "off");
        then = t;
        if (++k % per_minute == 0) {
            struct statvfs v;
            programs(t - minute, 0);
            minute = t;
            if (k % (per_minute * 5) == 0 || k == per_minute) {
                memory();
                if (statvfs(dir, &v) == 0) line("disk: %.0f MB free at %s", (double)v.f_bavail * (double)(v.f_frsize ? v.f_frsize : v.f_bsize) / 1048576.0, dir);
            }
            if (k % (per_minute * 2) == 0 || k == per_minute) tails(dir, from);
            open_log();             /* closed and opened: on the disk, and not over its size */
            if (!g_f) return 1;
        }
    }
    line("==== ends");
    fclose(g_f); g_f = NULL;
    tails(dir, from);
    return 0;
}
