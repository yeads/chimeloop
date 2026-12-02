#include "schedule.h"

int chimeloop_next_due(long long now, long long start, long long interval,
                    chimeloop_due *out)
{
    long long next;
    if (!out || now < 0 || now >= CHIMELOOP_DAY_MS || start < 0 ||
        start >= CHIMELOOP_DAY_MS)
        return 0;
    if (now < start) {
        out->day_offset = 0;
        out->milliseconds = start;
        return 1;
    }
    if (interval <= 0 || interval >= CHIMELOOP_DAY_MS) {
        out->day_offset = 1;
        out->milliseconds = start;
        return 1;
    }
    next = start + ((now - start) / interval + 1) * interval;
    out->day_offset = next >= CHIMELOOP_DAY_MS;
    out->milliseconds = out->day_offset ? start : next;
    return 1;
}
