/* Time source selection and SNTP scheduling. No socket, RTC write, SD I/O
 * or GUI call under a critical section. Kept apart for deterministic tests. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "p2_clock.h"
#include "p2_sync.h"

static struct {
    struct p2_clock_prefs cfg;
    uint32_t rev, last, last_ms, rtt, after, wait_ms, started;
    uint32_t utc, base_ms, age, sample_ms, epoch;
    int online, ready, once, pending, state, failures, source, save, denied, limited;
} c;

static int valid_date(uint32_t t) { return t>=P2_MIN_DATE && t<P2_AFTER_DATE; }

/* An editable unicast IPv4 address or host name. No URL, port, path or
 * credentials. Reject truncated, ambiguous numeric and multicast inputs. */
int p2_clock_host(const char *s,uint32_t *ip)
{
    int letters=0,label=0,n=0;
    if (ip) *ip=0;
    if (!s || !*s) return 0;
    for (; n<=P2_HOST_LEN && s[n]; ++n) {
        char ch=s[n];
        if (ch=='.') {
            if (!label || s[n-1]=='-') return 0;
            label=0;
        } else {
            if ((ch>='A'&&ch<='Z') || (ch>='a'&&ch<='z')) letters=1;
            else if (ch=='-') { if (!label) return 0; }
            else if (ch<'0'||ch>'9') return 0;
            if (++label>63) return 0;
        }
    }
    if (!label || n>P2_HOST_LEN || s[n-1]=='-') return 0;
    if (letters) return 1;
    uint32_t a=0;
    for (int k=0;k<4;k++) {
        unsigned v=0;
        if (*s<'0' || *s>'9' || (*s=='0' && s[1]>='0' && s[1]<='9')) return 0;
        while (*s>='0' && *s<='9') {
            v=v*10+(unsigned)(*s++-'0');
            if (v>255) return 0;
        }
        if (*s!=(k==3?0:'.')) return 0;
        ++s;
        a=(a<<8)|v;
    }
    if (!(a>>24) || a>=0xe0000000u || (a>>24)==127u) return 0;
    if (ip) *ip=a;
    return 1;
}

static void reschedule(void)
{
    ++c.rev;
    c.pending=c.once=c.failures=0;
    if (c.denied) c.state=CT_DENY;
    else if (c.limited) c.state=CT_LIMIT;
    else if (!c.cfg.automatic) c.state=CT_OFF;
    else c.state=c.online?CT_QUEUED:CT_WAIT;
}

void p2_clock_init(const struct p2_clock_prefs *in)
{
    int valid=in && in->tag==P2_CLOCK_TAG && in->automatic<=1 && in->gps<=1 &&
              !in->host[P2_HOST_LEN] && p2_clock_host(in->host,0);
    taskENTER_CRITICAL();
    uint32_t rev=c.rev, epoch=c.epoch+1u;
    memset(&c,0,sizeof c);
    c.rev=rev;
    c.epoch=epoch;
    if (valid) c.cfg=*in;
    else {
        c.cfg.tag=P2_CLOCK_TAG;
        memcpy(c.cfg.host,P2_HOST_DEFAULT,sizeof P2_HOST_DEFAULT);
        /* Japanese 1.40 defaults. No radio, Wi-Fi join or GPS is started
         * here: requests need an already connected Wi-Fi interface. */
        c.cfg.automatic=c.cfg.gps=1;
    }
    if ((c.cfg.source!=UTC_NETWORK && c.cfg.source!=UTC_MANUAL) ||
        !valid_date(c.cfg.utc) || !c.cfg.raw)
        c.cfg.raw=c.cfg.utc=c.cfg.source=0;
    c.ready=1;
    reschedule();
    taskEXIT_CRITICAL();
}

int p2_clock_set_host(const char *host)
{
    if (!p2_clock_host(host,0)) return 0;
    taskENTER_CRITICAL();
    if (strcmp(c.cfg.host,host)) {
        memset(c.cfg.host,0,sizeof c.cfg.host);
        memcpy(c.cfg.host,host,strlen(host));
        /* Changing server invalidates the old radio lease immediately. */
        ++c.epoch;
        if (c.source==UTC_NETWORK) c.source=c.save=0;
        c.last=c.rtt=0;
        c.denied=c.limited=0;
        c.wait_ms=0;
        reschedule();
    }
    taskEXIT_CRITICAL();
    return 1;
}

void p2_clock_auto(int on)
{
    taskENTER_CRITICAL();
    if (c.cfg.automatic!=!!on) {
        c.cfg.automatic=!!on;
        if (on && !c.limited) c.wait_ms=0; /* still observe DENY and 15 s floor */
        reschedule();
    }
    taskEXIT_CRITICAL();
}

void p2_clock_set_gps(int on)
{
    taskENTER_CRITICAL();
    c.cfg.gps=!!on;
    taskEXIT_CRITICAL();
}
int p2_clock_gps(void) { return !c.ready || c.cfg.gps; }

/* Unsigned elapsed time survives the 32-bit millisecond wrap. Polling
 * drops an elapsed cooldown permanently rather than comparing absolute
 * signed deadlines after an extended disconnection. */
/* The caller can be preempted after sampling the tick. A slightly
 * younger published base must not look like 49 days of elapsed time. */
static uint32_t elapsed(uint32_t now,uint32_t base)
{
    uint32_t d=now-base;
    return d>0xfffe0000u?0:d;
}
static uint32_t wait_left(uint32_t now)
{
    uint32_t dt=elapsed(now,c.after);
    if (c.wait_ms && dt>=c.wait_ms) {
        c.wait_ms=c.limited=0;
        if (c.state==CT_LIMIT)
            c.state=!c.cfg.automatic?CT_OFF:c.online?CT_QUEUED:CT_WAIT;
    }
    return c.wait_ms?c.wait_ms-dt:0;
}

static void advance(uint32_t now)
{
    if (!c.source) return;
    uint32_t delta=elapsed(now,c.base_ms)/1000;
    if (!delta) return;
    c.utc+=delta;
    c.age+=delta;
    c.base_ms+=delta*1000u;
    if (!valid_date(c.utc)) c.source=0;
}

void p2_clock_info(struct p2_time_info *o,uint32_t now)
{
    taskENTER_CRITICAL();
    advance(now);
    uint32_t wait=wait_left(now);
    *o=(struct p2_time_info){.cfg=c.cfg,.revision=c.rev,.last_sync=c.last,
        .rtt=c.rtt,.age=c.age,.online=c.online,.state=c.state,
        .next_s=(wait+999u)/1000u};
    taskEXIT_CRITICAL();
}

int p2_clock_request(uint32_t now)
{
    int answer=CT_QUEUED;
    taskENTER_CRITICAL();
    uint32_t left=wait_left(now);
    if (!c.ready || !c.online) answer=CT_WAIT;
    else if (c.denied) answer=CT_DENY;
    else if (c.pending || c.once) answer=CT_ASK;
    else if ((left && c.limited) || (c.started && elapsed(now,c.last_ms)<15000u)) answer=CT_LIMIT;
    else {
        c.once=1;
        c.state=CT_QUEUED;
    }
    taskEXIT_CRITICAL();
    return answer;
}

int p2_clock_begin(int online,uint32_t now,struct p2_query *job)
{
    int start=0;
    taskENTER_CRITICAL();
    c.online=!!online;
    uint32_t left=wait_left(now);
    if (c.started && elapsed(now,c.last_ms)>=15000u) c.started=0;
    if (!online) {
        if (c.pending || c.once) {
            ++c.rev;
            c.pending=c.once=0;
            c.after=now;
            c.wait_ms=15000;
        }
        if (!c.denied && c.state!=CT_LIMIT) c.state=c.cfg.automatic?CT_WAIT:CT_OFF;
    } else if (c.ready && !c.denied && !c.pending &&
               (c.once || (c.cfg.automatic && !left && !c.started))) {
        c.state=CT_ASK;
        c.pending=1;
        c.once=0;
        c.started=1;
        c.last_ms=now;
        job->revision=++c.rev;
        memcpy(job->host,c.cfg.host,sizeof job->host);
        start=1;
    } else if (online && c.state==CT_WAIT && c.cfg.automatic)
        c.state=(left && c.last && c.source==UTC_NETWORK && !c.failures)?CT_OK:CT_QUEUED;
    taskEXIT_CRITICAL();
    return start;
}
int p2_clock_current(const struct p2_query *q)
{
    taskENTER_CRITICAL();
    int ok=c.online && c.pending && q->revision==c.rev;
    taskEXIT_CRITICAL();
    return ok;
}
void p2_clock_finish(const struct p2_query *q,uint32_t now,int result,
                     uint32_t seconds,uint32_t millis,uint32_t rtt)
{
    taskENTER_CRITICAL();
    if (c.pending && c.online && q->revision==c.rev) {
        c.pending=0;
        if (result==CT_OK && (!valid_date(seconds) || rtt>P2_CLOCK_DEADLINE || millis>999))
            result=CT_BAD;
        c.state=result;
        c.after=now;
        if (result==CT_OK) {
            c.failures=0;
            c.wait_ms=P2_CLOCK_HOUR;
            /* Catch a discontinuity even when a decoder was busy through
             * two replies, an expired lease or a jump there and back. */
            advance(now);
            int64_t error=((int64_t)seconds-c.utc)*1000+millis-elapsed(now,c.base_ms);
            if (c.source!=UTC_NETWORK || c.rtt>SYNC_RTT_MAX || rtt>SYNC_RTT_MAX ||
                c.age>=P2_CLOCK_FRESH/1000u || elapsed(now,c.sample_ms)>=SYNC_LEASE ||
                error>SYNC_STEP || error< -SYNC_STEP)
                ++c.epoch;
            c.sample_ms=now;
            c.last=c.utc=seconds;
            c.base_ms=now-millis;
            c.rtt=rtt;
            c.age=0;
            c.source=UTC_NETWORK;
            c.save=1;
        } else if (result==CT_DENY) {
            c.denied=1;                  /* server requests cessation */
        } else if (result==CT_LIMIT) {
            c.limited=1;
            c.wait_ms=P2_CLOCK_HOUR;
        } else {
            static const uint32_t delay[]={60000,300000,900000,P2_CLOCK_HOUR};
            c.wait_ms=delay[c.failures];
            if (c.failures<3) ++c.failures;
        }
    }
    taskEXIT_CRITICAL();
}

int p2_clock_manual(uint32_t now,uint32_t utc)
{
    if (!valid_date(utc)) return 0;
    taskENTER_CRITICAL();
    c.cfg.gps=c.cfg.automatic=0;
    c.cfg.source=0;
    c.cfg.utc=c.cfg.raw=0;
    ++c.epoch;
    c.source=UTC_MANUAL;
    c.utc=utc;
    c.base_ms=now;
    c.age=0;
    c.save=1;
    reschedule();
    taskEXIT_CRITICAL();
    return 1;
}

/* Fractional UTC comes from this boot's verified reply. Only the
 * monotonic tick advances it. The saved RTC correction is display-only.
 * Hold time is measured since reception, not since the preceding second. */
void p2_clock_phase(uint32_t now,int demand,struct p2_tick *t)
{
    taskENTER_CRITICAL();
    advance(now);
    *t=(struct p2_tick){.at=now,.epoch=c.epoch,.utc_ms=-1};
    if (c.source==UTC_MANUAL) {
        t->kind=SYNC_MANUAL;
    } else if (c.source==UTC_NETWORK && c.age<P2_CLOCK_FRESH/1000u) {
        t->age_ms=elapsed(now,c.sample_ms);
        t->kind=t->age_ms>=SYNC_LEASE?SYNC_AGED:c.rtt>SYNC_RTT_MAX?SYNC_SLOW:SYNC_NTP;
        /* Shorten the normal post-success interval only. A refusal,
         * retry backoff, manual OFF or server rate limit always wins. */
        if (demand && c.cfg.automatic && !c.pending && !c.limited && !c.denied &&
            !c.failures && c.after==c.sample_ms && c.wait_ms) {
            uint32_t goal=c.rtt>SYNC_RTT_MAX?60000u:SYNC_REFRESH;
            if (c.wait_ms>goal) c.wait_ms=goal;
        }
    }
    if (t->kind) t->utc_ms=(int64_t)c.utc*1000+elapsed(now,c.base_ms);
    taskEXIT_CRITICAL();
}

uint32_t p2_clock_net(uint32_t now)
{
    taskENTER_CRITICAL();
    advance(now);
    uint32_t t=c.source==UTC_NETWORK && c.age<P2_CLOCK_FRESH/1000u?c.utc:0;
    taskEXIT_CRITICAL();
    return t;
}

void p2_clock_select(uint32_t now,uint32_t raw,struct utc_now *o)
{
    if (!c.ready) return;
    advance(now);
    if (o->src==UTC_GPS) {
        /* Good live GPS always wins. The normal GPS/RTC calibration
         * takes over. Network time never writes a GPS field or hardware RTC. */
        c.cfg.source=0;
        c.cfg.utc=c.cfg.raw=0;
        /* Keep a recent, corroborated network sample available if the
         * antenna goes indoors. Never jump back to an old manual setting,
         * or to a disagreeing peer, on losing the live GPS fix. */
        uint32_t d=c.utc>=o->unix_s?c.utc-o->unix_s:o->unix_s-c.utc;
        if (c.source!=UTC_NETWORK || c.age>=P2_CLOCK_FRESH/1000u || d>3u)
            c.save=c.source=0;
        return;
    }
    if (o->src==UTC_HELD && c.cfg.gps && c.source==UTC_NETWORK &&
        c.age>=P2_CLOCK_FRESH/1000u && c.age>=o->age_s) {
        c.save=c.source=0;
        return;
    }
    if (c.source) {
        if (c.save && raw) {
            c.cfg.source=(uint8_t)c.source;
            c.cfg.utc=c.utc;
            c.cfg.raw=raw;
            c.save=0;
        }
        o->unix_s=c.utc;
        o->age_s=c.age;
        o->src=c.source==UTC_NETWORK && c.age>=P2_CLOCK_FRESH/1000u?UTC_NET_HELD:
               (enum utc_src)c.source;
    } else if (c.cfg.source && raw>=c.cfg.raw && raw-c.cfg.raw<366u*86400u) {
        /* Rebase against a valid RTC only. Never replay a frozen timestamp
         * after a battery change, and never write the shared clock IC. */
        uint32_t utc=c.cfg.utc+(raw-c.cfg.raw);
        if (valid_date(utc) && utc>=c.cfg.utc) {
            o->unix_s=utc;
            o->age_s=raw-c.cfg.raw;
            o->src=UTC_CHIP;
        }
    }
}
