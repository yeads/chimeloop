#ifndef CHIMELOOP_SCHEDULE_H
#define CHIMELOOP_SCHEDULE_H

/* Civil time in milliseconds since midnight.  The result is strictly later
 * than now and is reset to the start time at each civil-day boundary. */
#define CHIMELOOP_DAY_MS 86400000LL

typedef struct chimeloop_due {
    int day_offset; /* 0 = today, 1 = tomorrow */
    long long milliseconds;
} chimeloop_due;

/* Returns zero for inputs outside a civil day; otherwise fills out. */
int chimeloop_next_due(long long now, long long start, long long interval,
                    chimeloop_due *out);

#endif
