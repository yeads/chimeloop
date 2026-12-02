#include "schedule.h"
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Check failed at line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#include <stdio.h>

static void check(long long now, long long start, long long interval,
                  int day, long long expected)
{
    chimeloop_due due;
    CHECK(chimeloop_next_due(now, start, interval, &due));
    CHECK(due.day_offset == day);
    CHECK(due.milliseconds == expected);
}

int main(void)
{
    chimeloop_due due;
    const long long hour = 3600000, minute = 60000;
    check(8 * hour, 9 * hour, minute, 0, 9 * hour);
    check(9 * hour, 9 * hour, minute, 0, 9 * hour + minute);
    check(9 * hour + minute + 1, 9 * hour, minute, 0, 9 * hour + 2 * minute);
    check(23 * hour + 59 * minute, 9 * hour, minute, 1, 9 * hour);
    check(9 * hour, 9 * hour, 0, 1, 9 * hour);
    check(23 * hour, 22 * hour, 3 * hour, 1, 22 * hour);
    CHECK(!chimeloop_next_due(-1, 0, 1, &due));
    CHECK(!chimeloop_next_due(0, CHIMELOOP_DAY_MS, 1, &due));
    check(0, 0, -1, 1, 0);
    check(0, 0, 9223372036854775807LL, 1, 0);
    check(86399998, 0, 1, 0, 86399999);
    check(86399999, 0, 1, 1, 0);
    CHECK(!chimeloop_next_due(0, 0, 1, NULL));
    puts("schedule tests passed");
    return 0;
}
