/* wn_health - what the unit was doing while waze_nav looked: load, memory, processes that come and go. See wn_health.c. */
#ifndef WN_HEALTH_H
#define WN_HEALTH_H
/* Runs until *stop, until the file `mark` is gone (NULL: never) or for `seconds` (0: no limit).
 * dir: where the logs go. from: the folder of the mod's own logs. step: seconds between two lines. */
int wn_health_run(const char *dir, const char *from, const char *mark, const char *session, const char *video,
                  int step, int seconds, const volatile int *stop);
/* The last `most` bytes of a file, from the start of a line on, put in place of another. 0, or -1. */
int wn_health_tail(const char *from, const char *to, long most);
#endif
