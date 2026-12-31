/* wn_read_tool FILE.pgm... : what the reader makes of pictures (tests; GPL-3.0-or-later).
 * One line per picture: name|status|turn|angle|metres|text|why. -v shows the icon. */
#include "../wn_reader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    wn_reader *r = wn_reader_new(1920, 1080);
    int i, v = 0;
    for (i = 1; i < argc; i++) {
        FILE *f;
        int w, h, max;
        uint8_t *p;
        wn_image im;
        wn_reading rd;
        char pic[2048];
        if (!strcmp(argv[i], "-v")) { v = 1; continue; }
        f = fopen(argv[i], "rb");
        if (!f || fscanf(f, "P5 %d %d %d", &w, &h, &max) != 3 || fgetc(f) == EOF) { fprintf(stderr, "%s: no PGM\n", argv[i]); return 2; }
        p = (uint8_t *)malloc((size_t)w * h);
        if (fread(p, 1, (size_t)w * h, f) != (size_t)w * h) { fprintf(stderr, "%s: short\n", argv[i]); return 2; }
        fclose(f);
        im.px = p; im.w = w; im.h = h; im.stride = w;
        wn_read(r, &im, &rd);
        printf("%s|%s|%s|%d|%ld|%s|%s\n", argv[i], wn_status_name(rd.status), wn_turn_name(rd.turn), rd.angle, rd.meters, rd.text, rd.why);
        if (v) { wn_icon_text(&im, &rd, pic, sizeof(pic)); printf("card %d,%d %dx%d\n%s", rd.card.x, rd.card.y, rd.card.w, rd.card.h, pic); }
        free(p);
    }
    wn_reader_free(r);
    return 0;
}
