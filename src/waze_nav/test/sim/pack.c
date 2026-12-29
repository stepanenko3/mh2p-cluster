/* pack - reads "P5" pictures one after another from stdin, writes FOLDER/00000.wns, 00001.wns ...
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "../../wn_shot.h"
#include <stdlib.h>
int main(int argc, char **argv) {
    int w, h, max, i = 0;
    if (argc < 2) return 2;
    while (scanf("P5 %d %d %d", &w, &h, &max) == 3 && getchar() != EOF) {
        uint8_t *px = (uint8_t *)malloc((size_t)w * h), *b = NULL;
        wn_image im;
        char path[400];
        long n = 0;
        FILE *f;
        if (!px || fread(px, 1, (size_t)w * h, stdin) != (size_t)w * h) return 1;
        im.px = px; im.w = im.stride = w; im.h = h;
        snprintf(path, sizeof(path), "%s/%05d.wns", argv[1], i++);
        if (!(b = wn_shot_pack(&im, &n)) || !(f = fopen(path, "wb")) || fwrite(b, 1, (size_t)n, f) != (size_t)n || fclose(f) != 0) return 1;
        free(px); free(b);
    }
    printf("%d\n", i);
    return 0;
}
