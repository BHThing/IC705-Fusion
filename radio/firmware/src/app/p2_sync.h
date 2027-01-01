/* A short-lived UTC sample for the native FT8/FT4 and satellite pages.
 * Separate from the display clock: no RTC, saved whole seconds or local
 * timezone may become a slot reference. The card SAT app only uses GPS. */
#ifndef APP_P2_SYNC_H
#define APP_P2_SYNC_H
#include <stdint.h>

enum p2_sync_kind { SYNC_NONE, SYNC_GPS, SYNC_NTP, SYNC_SLOW, SYNC_AGED, SYNC_MANUAL };
#define SYNC_RTT_MAX    400u          /* milliseconds, includes server processing */
#define SYNC_LEASE      1800000u      /* keep a good reply for up to 30 minutes */
#define SYNC_REFRESH    (SYNC_LEASE/2)
#define SYNC_STEP       250           /* milliseconds; signed error vs the monotonic tick */

struct p2_tick {
    int64_t utc_ms;
    uint32_t at, epoch, age_ms;
    int kind;
};

static inline int p2_precise(const struct p2_tick *t)
{
    return t->kind==SYNC_GPS || t->kind==SYNC_NTP;
}

static inline int p2_continuous(const struct p2_tick *a,const struct p2_tick *b)
{
    if (!p2_precise(a) || !p2_precise(b) ||
        (a->kind==SYNC_NTP && b->kind==SYNC_NTP && a->epoch!=b->epoch)) return 0;
    int64_t error=b->utc_ms-a->utc_ms-(uint32_t)(b->at-a->at);
    return error>=-SYNC_STEP && error<=SYNC_STEP;
}

/* Called by the radio task or GUI only. demand may shorten the next
 * automatic interval. It never issues a query or overrides a user switch. */
void p2_clock_phase(uint32_t now,int demand,struct p2_tick *t);
void p2_radio_read(int demand,struct p2_tick *t);
int32_t p2_ft_time(int mode,struct p2_tick *stamp);
int p2_ft_grid(int mode,const char *saved,char grid[7]);
#endif
