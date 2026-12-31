/* Host test of altscreen.c: the parts that need neither libairplay nor a
 * phone. The hook's source is included, so its static functions can be called.
 * Runs in a throwaway container (it writes /tmp and /mnt/ota). See test.sh.
 * GPL-3.0-or-later, see ../altscreen.c. */
#include "../altscreen.c"

#include <signal.h>
#include <sys/wait.h>

static int failed;
static void check(int ok, const char *what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    fflush(stdout);
    if (!ok) failed = 1;
}

/* fn in a child of its own that may take limit seconds: its exit status, -1 when it hung or crashed */
static int child(int (*fn)(void), int limit) {
    int st, i;
    pid_t p = fork();
    if (!p) exit(fn());
    for (i = 0; i < limit * 100; i++) {
        if (waitpid(p, &st, WNOHANG) == p) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        usleep(10000);
    }
    kill(p, SIGKILL);
    waitpid(p, &st, 0);
    return -1;
}

/* ---- the length of a NAL unit that runs past 32 bits */
static int nal_overflow(void) {
    /* 4 + 0xfffffffc is 0 in 32 bits: the scan went back to the start for ever */
    static const uint8_t b[16] = { 0xff, 0xff, 0xff, 0xfc, 0x65, 1, 2, 3 };
    return scan_access_unit(b, sizeof(b), 4) == -1 ? 0 : 1;
}

static void nal_tests(void) {
    static const uint8_t good[] = { 0, 0, 0, 2, 0x65, 1, 0, 0, 0, 1, 0x41 };
    static const uint8_t late[] = { 0, 0, 0, 9, 0x65, 1 };
    check(scan_access_unit(good, sizeof(good), 4) == ((1 << 5) | (1 << 1)), "nal: a clean unit gives its types");
    check(scan_access_unit(late, sizeof(late), 4) == -1, "nal: a length past the end is refused");
    check(child(nal_overflow, 3) == 0, "nal: a length that overflows 32 bits is refused, no endless loop");
}

/* ---- two streams that overlap */
static int there(const char *p) { return access(p, F_OK) == 0; }

static void overlap_tests(void) {
    static receiver_t a, b;
    ring_open();
    g_rx = &a;
    ring_active(1);
    video_flag(1);
    stream_over(&a);
    check(!there(VIDEO_FLAG) && !g_ring->flags, "overlap: a stream that ends alone takes its flag away");
    /* the next SETUP came before the old receiver had noticed its stop */
    a.stop = 1;
    g_rx = &b;
    ring_active(1);
    video_flag(1);
    stream_over(&a);
    check(there(VIDEO_FLAG) && g_ring->flags, "overlap: the old receiver leaves the new stream's flag alone");
    g_rx = NULL;
    stream_over(&b);
    check(!there(VIDEO_FLAG) && !g_ring->flags, "overlap: a stopped stream without a successor takes its flag away");
}

/* ---- the session log */
static int lines_with(const char *path, const char *word) {
    char l[1024];
    int n = 0;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(l, sizeof(l), f)) if (strstr(l, word)) n++;
    fclose(f);
    return n;
}

static int log_at_exit(void) { slog("last words"); return 0; }      /* ends right after the line */

static int log_blocked(void) {
    struct timespec a, b;
    int i;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (i = 0; i < 5; i++) slog("into a file that does not take it");
    clock_gettime(CLOCK_MONOTONIC, &b);
    _exit((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000 < 200 ? 0 : 1);
}

static int log_blocked_exit(void) { slog("never written"); return 0; }

static void *log_many(void *arg) {
    int i;
    for (i = 0; i < 12; i++) { slog("thread %ld line %d end", (long)arg, i); usleep(2000); }
    return NULL;
}

static int log_threads(void) {
    pthread_t t[4];
    long i;
    for (i = 0; i < 4; i++) pthread_create(&t[i], NULL, log_many, (void *)i);
    for (i = 0; i < 4; i++) pthread_join(t[i], NULL);
    return 0;
}

static void log_tests(void) {
    char l[1024];
    int next[4] = { 0, 0, 0, 0 }, ordered = 1;
    long th;
    int no;
    FILE *f;

    remove(SESSION_LOG);
    check(child(log_at_exit, 3) == 0 && lines_with(SESSION_LOG, "last words") == 1, "log: a line written right before the end is in the file");
    remove(SESSION_LOG);
    child(log_threads, 5);
    f = fopen(SESSION_LOG, "r");
    while (f && fgets(l, sizeof(l), f)) {
        char *p = strstr(l, "thread ");
        if (!p || sscanf(p, "thread %ld line %d end", &th, &no) != 2 || no != next[th]++) ordered = 0;
    }
    if (f) fclose(f);
    check(ordered && next[0] == 12 && next[1] == 12 && next[2] == 12 && next[3] == 12, "log: four threads, every line whole and in order");
    /* a flash that hangs: a pipe nobody reads blocks whoever opens it */
    remove(SESSION_LOG);
    mkfifo(SESSION_LOG, 0600);
    check(child(log_blocked, 3) == 0, "log: a file that hangs does not hold up the picture");
    check(child(log_blocked_exit, 3) == 0, "log: nor the end of dio_manager");
    remove(SESSION_LOG);
}

int main(void) {
    nal_tests();
    overlap_tests();
    log_tests();
    printf(failed ? "altscreen: FAILED\n" : "altscreen: all passed\n");
    return failed;
}
