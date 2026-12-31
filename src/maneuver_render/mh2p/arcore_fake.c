/*
 * arcore_fake.c - a stand-in for Audi's libarcore.so on the build machine
 * (make boxstarttest): an annotation with the header and the frame width
 * box_output.c looks at, nothing else.
 *
 * Copyright (c) 2026 CrEaK (https://github.com/CrEaK). GPL-3.0-or-later.
 */
static unsigned char g_blob[72] = { 0x41, 0x0b, 0x08, 0x01, 0x40 };
int arcCreate(void **h) { *h = g_blob; return 0; }
int arcInit(void *h, int a, int b) { (void)h; (void)a; (void)b; return 0; }
int arcPackageClearExt(void *h, int a) { (void)h; (void)a; return 0; }
int arcAddSubFrame(void *h, int id, int kind, int x, int y, int w, int hgt, int a, int b) {
    (void)h; (void)id; (void)x; (void)y; (void)hgt; (void)a; (void)b;
    if (kind == 1) g_blob[23] = (unsigned char)w;
    return 0;
}
unsigned char *arcBlobGet(void *h) { (void)h; return g_blob; }
int arcBlobGetSize(void *h) { (void)h; return (int)sizeof(g_blob); }
