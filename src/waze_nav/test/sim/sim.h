/* sim.h - put in front of main.c with -DWN_SIM: the clock is the simulator's, and every reading is written down.
 * Nothing else of the program changes. Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later. */
#ifndef SIM_H
#define SIM_H
#include <sys/time.h>
#include <time.h>
#include "../../wn_reader.h"
long long sim_now(void);
void sim_sleep(long us);
time_t sim_time(time_t *t);
int sim_wall(struct timeval *v);
int sim_read(wn_reader *r, const wn_image *im, wn_reading *out);
int wn_main(int argc, char **argv);
#define now_ms sim_now
#define usleep(us) sim_sleep((long)(us))
#define time(p) sim_time(p)
#define gettimeofday(v, z) sim_wall(v)
#define wn_read(r, i, o) sim_read(r, i, o)
#define main wn_main
#endif
