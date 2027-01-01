/* Main radio clock. p2_sync.h holds the short-lived precision interface.
 * Independent of GPS position and the hardware RTC. The settings use
 * existing SD bank padding. */
#ifndef P2_CLOCK_H
#define P2_CLOCK_H
#include <stdint.h>
#include "utc_clock.h"

#define P2_CLOCK_TAG 0x334b4c43u
#define P2_HOST_LEN 64
#define P2_HOST_DEFAULT "ntp.nict.jp"
#define P2_CLOCK_HOUR 3600000u
#define P2_CLOCK_FRESH (6u*P2_CLOCK_HOUR)
#define P2_CLOCK_DEADLINE 3000u
#define P2_MIN_DATE 1577836800u             /* 2020-01-01 */
#define P2_AFTER_DATE 4102444800u           /* 2100-01-01 */
enum p2_time_state {
    CT_OFF, CT_WAIT, CT_ASK, CT_OK, CT_DNS, CT_SOCKET, CT_TIMEOUT, CT_BAD,
    CT_LIMIT, CT_DENY, CT_QUEUED, CT_UNAVAILABLE
};
struct p2_clock_prefs {
    uint32_t tag, raw, utc;
    char host[P2_HOST_LEN+1];
    uint8_t automatic, gps, source;
};
_Static_assert(sizeof(struct p2_clock_prefs)==80,"fixed clock record");

struct p2_time_info {
    struct p2_clock_prefs cfg;
    uint32_t revision, last_sync, rtt, age, next_s;
    int online, state;
};
struct p2_query {
    char host[P2_HOST_LEN+1];
    uint32_t revision;
};

void p2_clock_init(const struct p2_clock_prefs *in);
void p2_clock_info(struct p2_time_info *out,uint32_t now);
int p2_clock_host(const char *host,uint32_t *ip);
int p2_clock_set_host(const char *host);
void p2_clock_auto(int on);
void p2_clock_set_gps(int on);
int p2_clock_gps(void);
int p2_clock_request(uint32_t now);
int p2_clock_manual(uint32_t now,uint32_t utc);
uint32_t p2_clock_net(uint32_t now);
/* Called under utc_clock_get's short critical section. raw is the current
 * read-only RTC, not a local date inferred from longitude. */
void p2_clock_select(uint32_t now,uint32_t raw,struct utc_now *out);
/* Single socket owner (the Wi-Fi task). A changed generation cancels
 * an old lookup/packet including a pending manual query. */
int p2_clock_begin(int online,uint32_t now,struct p2_query *job);
int p2_clock_current(const struct p2_query *job);
void p2_clock_finish(const struct p2_query *job,uint32_t now,int result,
                     uint32_t seconds,uint32_t millis,uint32_t rtt);
void p2_time_wifi(int connected,uint32_t ms);
#endif
