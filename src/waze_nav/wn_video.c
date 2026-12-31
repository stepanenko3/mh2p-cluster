/* wn_video - see wn_video.h.
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#include "wn_video.h"
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAGIC 0x48323634u           /* cluster_h264_shm.h */
#define HEAD (4 * sizeof(uint32_t))

void wn_video_init(wn_video *v, const char *name) {
    memset(v, 0, sizeof(*v));
    v->name = name;
    v->tried = -1000000;
}

static void look_for(wn_video *v, long long now) {
    struct stat st;
    void *p;
    int fd;
    if (now - v->tried < 1000) return;
    v->tried = now;
    fd = strchr(v->name + 1, '/') ? open(v->name, O_RDONLY) : shm_open(v->name, O_RDONLY, 0);
    if (fd < 0) return;
    if (fstat(fd, &st) == 0 && st.st_size >= (off_t)HEAD
        && (p = mmap(NULL, HEAD, PROT_READ, MAP_SHARED, fd, 0)) != MAP_FAILED) {
        v->head = (const volatile uint32_t *)p;
        v->total = v->head[2];
        v->since = v->changed = v->looked = now;
        v->run = 0;
    }
    close(fd);
}

long wn_video_still(wn_video *v, long long now) {
    uint32_t total;
    if (!v->head) look_for(v, now);
    if (!v->head || v->head[0] != MAGIC) return -1;
    total = v->head[2];
    if (total != v->total) {
        /* looks that are far apart see bytes late */
        v->run = now - v->changed < WN_VIDEO_GAP_MS + (now - v->looked) ? v->run + 1 : 1;
        v->total = total; v->changed = now;
        if (v->run >= WN_VIDEO_RUN) v->since = now;
    }
    v->looked = now;
    return (long)(now - v->since);
}

void wn_video_close(wn_video *v) {
    if (v->head) munmap((void *)(uintptr_t)v->head, HEAD);
    v->head = NULL;
}
