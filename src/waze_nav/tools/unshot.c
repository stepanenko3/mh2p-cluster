/* unshot FILE.wns .. : writes FILE.wns.pgm beside each picture that waze_turns=probe or log kept.
 *   cc -I.. unshot.c ../wn_shot.c ../wn_reader.c -lm -o unshot
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "wn_shot.h"
#include <stdlib.h>

int main(int argc, char **argv) {
    int i, bad = 0;
    for (i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        char path[1024];
        uint8_t *b = NULL;
        long n = 0;
        wn_image im = { NULL, 0, 0, 0 };
        if (f && fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0
            && (b = (uint8_t *)malloc((size_t)n)) && fread(b, 1, (size_t)n, f) == (size_t)n && wn_shot_unpack(b, n, &im) == 0
            && snprintf(path, sizeof(path), "%s.pgm", argv[i]) < (int)sizeof(path)) {
            FILE *o = fopen(path, "wb");
            if (o) { fprintf(o, "P5\n%d %d\n255\n", im.w, im.h); fwrite(im.px, 1, (size_t)im.w * im.h, o); bad += fclose(o) != 0; }
            else bad++;
        } else { fprintf(stderr, "%s: not a whole picture\n", argv[i]); bad++; }
        free((void *)im.px); free(b);
        if (f) fclose(f);
    }
    return bad != 0;
}
