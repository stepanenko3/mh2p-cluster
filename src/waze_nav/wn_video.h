/* wn_video - does the phone's video still come? altscreen.so puts it into the ring the cockpit's map is decoded from and
 * counts its bytes there. When the phone is gone without a goodbye, or the program that takes the video has died, the
 * last picture stays on the display, its card with it. Only the ring's header is read, nothing is written.
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#ifndef WN_VIDEO_H
#define WN_VIDEO_H
#include <stdint.h>

#define WN_VIDEO_RING "/cluster_h264_shm"
#define WN_VIDEO_STILL_MS 2500      /* with the looks of this program and of the JAR a turn is gone within 3 s */

typedef struct {
    const char *name;               /* a shared memory object, or a file (tests) */
    const volatile uint32_t *head;  /* magic, write_pos, total_bytes, flags */
    uint32_t total;
    long long since, tried;
} wn_video;

void wn_video_init(wn_video *v, const char *name);
/* The ms since the last new bytes were seen, 0 at the first call; -1 without a ring: not known. */
long wn_video_still(wn_video *v, long long now_ms);
void wn_video_close(wn_video *v);
#endif
