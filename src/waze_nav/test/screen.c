/* The display's source on a computer: a stand-in for libscreen, and whether every pixel asked for is there, in the
 * greys of the whole picture. Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "../source_screen.c"

enum { W = 640, H = 240, STRIDE = W * 4 + 64 };
static uint8_t shown[STRIDE * H], display[STRIDE * H];
static int all, bad, fails;
#define OK(c, ...) do { all++; if (!(c)) { bad++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)

int screen_create_context(screen_context_t *p, int f) { *p = (screen_context_t)display; return f == SCREEN_DISPLAY_MANAGER_CONTEXT ? 0 : -1; }
int screen_destroy_context(screen_context_t c) { (void)c; return 0; }
int screen_get_window_property_iv(screen_window_t w, int p, int *v) { (void)w; (void)p; (void)v; return -1; }
int screen_get_window_property_cv(screen_window_t w, int p, int l, char *v) { (void)w; (void)p; (void)l; (void)v; return -1; }
int screen_get_window_property_pv(screen_window_t w, int p, void **v) { (void)w; (void)p; (void)v; return -1; }
int screen_get_context_property_iv(screen_context_t c, int p, int *v) { (void)c; (void)p; *v = 1; return 0; }
int screen_get_context_property_pv(screen_context_t c, int p, void **v) { (void)c; (void)p; *v = display; return 0; }
int screen_get_display_property_iv(screen_display_t d, int p, int *v) { (void)d; if (p == SCREEN_PROPERTY_ID) *v = 2; else { v[0] = W; v[1] = H; } return 0; }
int screen_create_pixmap(screen_pixmap_t *p, screen_context_t c) { (void)c; *p = (screen_pixmap_t)shown; return 0; }
int screen_create_pixmap_buffer(screen_pixmap_t p) { (void)p; return 0; }
int screen_destroy_pixmap(screen_pixmap_t p) { (void)p; return 0; }
int screen_set_pixmap_property_iv(screen_pixmap_t x, int p, const int *v) { (void)x; (void)p; (void)v; return 0; }
int screen_get_pixmap_property_pv(screen_pixmap_t x, int p, void **v) { (void)x; (void)p; *v = shown; return 0; }
int screen_get_buffer_property_pv(screen_buffer_t b, int p, void **v) { (void)b; (void)p; *v = shown; return 0; }
int screen_get_buffer_property_iv(screen_buffer_t b, int p, int *v) { (void)b; (void)p; *v = STRIDE; return 0; }
int screen_create_event(screen_event_t *p) { (void)p; return -1; }
int screen_destroy_event(screen_event_t e) { (void)e; return 0; }
int screen_get_event(screen_context_t c, screen_event_t e, unsigned long long t) { (void)c; (void)e; (void)t; return -1; }
int screen_get_event_property_iv(screen_event_t e, int p, int *v) { (void)e; (void)p; (void)v; return -1; }
int screen_get_event_property_pv(screen_event_t e, int p, void **v) { (void)e; (void)p; (void)v; return -1; }
int screen_read_display(screen_display_t d, screen_buffer_t b, int n, const int *r, int f) {
    (void)d; (void)b; (void)n; (void)r; (void)f;
    if (fails) return -1;
    memcpy(shown, display, sizeof(shown));
    return 0;
}

static int grey(const wn_rect *a, int x, int y) {
    const uint8_t *p = display + (size_t)(a->y + y) * STRIDE + (a->x + x) * 4;
    return (29 * p[0] + 150 * p[1] + 77 * p[2]) >> 8;
}

static void rounds(const wn_rect *area) {
    static uint8_t asked[H][W];
    wn_source *s = wn_source_open("2", area, stdout);
    wn_rect a = { 0, 0, W, H };
    wn_image im;
    int i, k, x, y, wrong = 0, n;
    OK(s != NULL, "opens");
    if (!s) return;
    if (area) a = *area;
    for (i = 0; i < 400; i++) {
        for (k = 0; k < (int)sizeof(display); k++) display[k] = (uint8_t)rand();
        OK(wn_source_grab(s, &im) == 0 && im.w == a.w && im.h == a.h, "a picture");
        memset(asked, 0, sizeof(asked));
        for (n = rand() % 8; n >= 0; n--) {
            int step = rand() % 3 ? 1 : 2, x0 = rand() % a.w, y0 = rand() % a.h, w = 1 + rand() % (a.w - x0), h = 1 + rand() % (a.h - y0);
            if (rand() % 8 == 0) { x0 = y0 = 0; w = a.w; h = a.h; }
            wn_source_fill(s, x0, y0, w, h, step);
            for (y = y0; y < y0 + h; y++) for (x = x0; x < x0 + w; x++) if (step == 1 || !((x | y) & 1)) asked[y][x] = 1;
        }
        for (y = 0; y < a.h; y++) for (x = 0; x < a.w; x++) if (asked[y][x] && im.px[y * im.stride + x] != grey(&a, x, y)) wrong++;
    }
    OK(!wrong, "%d pixels asked for are not there", wrong);
    wn_source_fill(s, -1, 0, 4, 4, 1); wn_source_fill(s, a.w - 2, 0, 4, 4, 2); wn_source_fill(s, 0, a.h - 2, 4, 4, 1); wn_source_fill(s, 3, 3, 0, 0, 1);
    fails = 1; OK(wn_source_grab(s, &im) != 0, "a failed read"); fails = 0;
    wn_source_close(s);
}

int main(void) {
    static const wn_rect part = { 101, 33, 333, 150 };
    rounds(NULL); rounds(&part);
    OK(wn_source_open("7", NULL, stdout) == NULL, "no such display");
    printf("the display's source: %d checks, %d failed\n", all, bad);
    return bad != 0;
}
