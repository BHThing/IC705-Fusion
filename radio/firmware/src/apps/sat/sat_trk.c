/* MENU > DIGITAL > SAT's task: see sat_trk.h */
#define LOG_TAG "sat"
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "fat.h"
#include "gps.h"
#include "p2_coord.h"
#include "heap_room.h"
#include "kit_radio.h"
#include "log.h"
#include "maiden.h"
#include "remote.h"
#include "sat_list.h"
#include "sat_look.h"
#include "sat_trk.h"
#include "sat_tune.h"
#include "settings.h"
#include "timeset.h"
#include "sd_paths.h"

#define STACK      1024                 /* words: 4 kB. Measured (gcc -fstack-usage): the task
                                         * 248 bytes, sat_list_build 992 (+ sat_tle_parse 72),
                                         * sat_orbit_init 784; the search: sat_next_pass 224,
                                         * probe 72, view 208, sat_orbit_prop 360; log_write
                                         * 632: under 2 kB with the saved VFP context. Each
                                         * stop logs what was never used */
#define TICK_MS    250                  /* the look, and TRACK, four times a second */
#define BUDGET_MS  60                   /* pass searching at most this long a tick */
#define DAY_MS     86400000LL
#define HOLD_MS    (10 * 60000LL)       /* TRACK holds the AOS frequency this long before */
#define RETRY_MS   3600000LL            /* no pass in the 24 h: searched again an hour on */
#define MOVED_E6   20000                /* our place moved this far (0.02 deg): passes again */

/* the page's requests */
static struct {
    int open, track, sel;
} want = { 0, 0, -1 };
static struct sat_status st;            /* the results, under the critical section */
static TaskHandle_t task;
/* EXIT and open can both occur before the next 250 ms worker tick.
 * A previous session may finish computing but must not publish, tune,
 * or take the new session's file buffers. */
static unsigned session;

/* the files: read by the remote task, handed over */
static volatile int file_want;          /* 1: read them */
static volatile int file_res;           /* 0 not yet, else SAT_ST_OK or why not */
static char *tle_buf, *sats_buf;        /* the reader's to make, the task's to free */
static uint32_t tle_n, sats_n;

struct ctx {
    unsigned session;
    struct sat_set set;
    struct sat_pass pass[SAT_MAX];
    int64_t retry[SAT_MAX];             /* 0: pass[] good while it lasts; > 0 none till then; < 0 bad */
    struct sat_orbit orb;               /* scratch for the search */
    struct sat_orbit sel_orb;           /* the chosen one */
    int sel_ok, sel_for;                /* sel_orb is set up for satellite sel_for */
    int64_t path_aos;                   /* the path drawn is the pass from this AOS */
    struct sat_obs obs;
    struct p2_tick stamp;
    int have_obs;
    int32_t obs_lat, obs_lon, obs_h;
    struct settings set_copy;
    struct sat_tune tune;
    int tracking, mode_sent, track_for;
    int loaded;
    struct sat_status out;              /* made here, then copied to st */
};

/* ------------------------------------------------- the card (remote task) */

static int read_file(uint32_t dir, const char *name, uint32_t max, char **buf, uint32_t *n)
{
    uint32_t cluster, size, room;
    char *b;

    *buf = 0;
    *n = 0;
    if (fat_find_in(dir, name, 0, &cluster, &size))
        return SAT_ST_NOFILE;
    if (size > max) {
        LOGW("%s: %lu bytes, past %lu", name, (unsigned long)size, (unsigned long)max);
        return SAT_ST_TOOBIG;
    }
    room = (size + 511) / 512 * 512;    /* whole sectors are read */
    if (!room)
        room = 512;
    if (!heap_room(room) || !(b = pvPortMalloc(room)))
        return SAT_ST_NOMEM;
    if (size && fat_load(cluster, size, (uint8_t *)b, room)) {
        vPortFree(b);
        LOGW("%s: not read", name);
        return SAT_ST_TOOBIG;
    }
    *buf = b;
    *n = size;
    return SAT_ST_OK;
}

static int load(void)
{
    uint32_t dir, size;
    int r;

    if (!ic705_dir && card_open())
        return SAT_ST_NOCARD;
    if (!ic705_dir)
        return SAT_ST_NOCARD;
    if (fat_find_in(ic705_dir, SDP_SAT_DIR, 1, &dir, &size))
        return SAT_ST_NOFILE;
    r = read_file(dir, SDP_SAT_TLE, SAT_TLE_MAX, &tle_buf, &tle_n);
    if (r != SAT_ST_OK)
        return r;
    r = read_file(dir, SDP_SAT_SATS, SAT_SATS_MAX, &sats_buf, &sats_n);
    if (r == SAT_ST_NOFILE)             /* optional */
        r = SAT_ST_OK;
    if (r != SAT_ST_OK) {
        vPortFree(tle_buf);
        tle_buf = 0;
    }
    LOGI("TLE.TXT %lu bytes, SATS.TXT %s", (unsigned long)tle_n, sats_buf ? "read" : "none");
    return r;
}

static void drop_files(void)
{
    char *a, *b;

    taskENTER_CRITICAL();
    a = tle_buf;
    b = sats_buf;
    tle_buf = sats_buf = 0;
    taskEXIT_CRITICAL();
    if (a)
        vPortFree(a);
    if (b)
        vPortFree(b);
}

void sat_file_poll(void)
{
    unsigned request;
    int r, claimed, discard;

    taskENTER_CRITICAL();
    request = session;
    claimed = want.open && file_want;
    discard = !want.open && (tle_buf || sats_buf);
    if (claimed)
        file_want = 0;
    taskEXIT_CRITICAL();
    if (!claimed && !discard)
        return;

    drop_files();                        /* only this task reads the SD card */
    if (!claimed)
        return;
    r = load();
    taskENTER_CRITICAL();
    discard = !want.open || request != session;
    if (!discard)
        file_res = r;
    taskEXIT_CRITICAL();
    if (discard)
        drop_files();
}

/* ------------------------------------------------- satellite task */

extern void sat_host_clock(struct p2_tick *) __attribute__((weak));

static int64_t utc_now(uint32_t now)
{
    uint32_t at;
    int y, mo, d, hh, mm, ss;

    if (!timeset_ok(&gps, now))
        return -1;
    do {                                /* the GPS task writes them: a steady copy */
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    return (sat_days_from_civil(y, mo, d) * 86400LL + hh * 3600 + mm * 60 + ss) * 1000LL + (int32_t)(now - at);
}

static void read_clock(struct p2_tick *t)
{
    if (sat_host_clock) {
        sat_host_clock(t);
        return;
    }
    uint32_t now=(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;
    int64_t gps_ms=utc_now(now);
    *t=(struct p2_tick){.at=now,.utc_ms=gps_ms,.kind=gps_ms<0?SYNC_NONE:SYNC_GPS};
}

/* A time discontinuity invalidates the track request too. Correcting
 * the clock later cannot issue a delayed tune on behalf of an old tap. */
static void untrack(struct ctx *c)
{
    taskENTER_CRITICAL();
    if (c->session==session) want.track=0;
    taskEXIT_CRITICAL();
    c->out.track=c->out.tuning=c->tracking=c->mode_sent=0;
    c->out.tuned_hz=0;
}

static int kit_mode_of(int m)
{
    switch (m) {
    case SAT_MODE_FM:  return KIT_FM;
    case SAT_MODE_USB: return KIT_USB;
    case SAT_MODE_LSB: return KIT_LSB;
    case SAT_MODE_CW:  return KIT_CW;
    case SAT_MODE_AM:  return KIT_AM;
    default:           return -1;
    }
}

static int16_t deg(double x)
{
    return (int16_t)(x < 0 ? x - 0.5 : x + 0.5);
}

/* Our operating site, otherwise the station grid centre for an estimate. */
static int place(struct ctx *c, int32_t *lat, int32_t *lon, int32_t *h, int *from_grid)
{
    struct saved_place site;
    int source = p2_place_operating(&site);
    if (source != SITE_NONE) {
        *lat = site.lat_e6;
        *lon = site.lon_e6;
        *h = site.alt_dm / 10;
        *from_grid=source==SITE_GPS ? SAT_POS_LIVE :
            source==SITE_SAVED ? (site.origin==PLACE_MANUAL?SAT_POS_INPUT:SAT_POS_SAVED) :
            site.origin==PLACE_MANUAL ? SAT_POS_MANUAL : SAT_POS_FIXED;
        return 1;
    }
    settings_get(&c->set_copy);
    {
        char g[5] = { c->set_copy.ft8_grid[0], c->set_copy.ft8_grid[1], c->set_copy.ft8_grid[2],
                      c->set_copy.ft8_grid[3], 0 };

        *h = 0;
        *from_grid = SAT_POS_GRID;
        return !maiden_pos(g, lat, lon);
    }
}

static void search(struct ctx *c, int i, int64_t now)
{
    int r;

    if (sat_orbit_init(&c->orb, &c->set.e[i].tle, 0)) {
        c->retry[i] = -1;
        return;
    }
    r = sat_next_pass(&c->orb, &c->obs, now, now + DAY_MS, 0.0, &c->pass[i]);
    c->retry[i] = r > 0 ? 0 : r == 0 ? now + RETRY_MS : -1;
}

static int stale_pass(const struct ctx *c, int i, int64_t now)
{
    if (c->retry[i] < 0)
        return 0;
    if (c->retry[i] > 0)
        return now >= c->retry[i];
    return c->pass[i].los_ms < now;     /* over: the next one */
}

static void make_rows(struct ctx *c, int64_t now)
{
    struct sat_status *o = &c->out;
    uint8_t used[SAT_MAX] = { 0 };

    o->n_rows = 0;
    o->searched = 0;
    for (int i = 0; i < c->set.n; i++)
        o->searched += !(c->retry[i] > 0 && c->retry[i] <= now);   /* not still due */
    while (o->n_rows < SAT_ROWS) {
        int best = -1;

        for (int i = 0; i < c->set.n; i++)
            if (!used[i] && !c->retry[i] && c->pass[i].los_ms >= now &&
                (best < 0 || c->pass[i].aos_ms < c->pass[best].aos_ms))
                best = i;
        if (best < 0)
            break;
        used[best] = 1;
        {
            struct sat_row *r = &o->rows[o->n_rows++];
            const struct sat_pass *p = &c->pass[best];
            const struct sat_entry *e = &c->set.e[best];

            memcpy(r->name, e->name, sizeof r->name);
            r->name[sizeof r->name - 1] = 0;
            r->sat = (uint8_t)best;
            r->up = p->aos_ms <= now;
            r->mode = e->mode;
            r->age = (uint8_t)sat_tle_age(&e->tle, now);
            r->max_el = deg(p->max_el_deg);
            r->aos_az = deg(p->aos_az_deg);
            r->los_az = deg(p->los_az_deg);
            r->aos_ms = p->aos_ms;
            r->los_ms = p->los_ms;
            r->down_hz = e->down_hz;
        }
    }
}

static int age_note(int age)
{
    switch (age) {
    case SAT_AGE_OLD:    return SAT_NOTE_AGE_OLD;
    case SAT_AGE_STALE:  return SAT_NOTE_AGE_STALE;
    case SAT_AGE_FUTURE: return SAT_NOTE_AGE_FUTURE;
    default:             return SAT_NOTE_NONE;
    }
}

/* the chosen satellite: its look now, its pass's path, TRACK */
static void chosen(struct ctx *c, int64_t now)
{
    struct sat_status *o = &c->out;
    struct sat_view v;
    int s = want.sel;
    const struct sat_entry *e;
    const struct sat_pass *p;

    /* Leave the automatic choice automatic. Early rows can describe
     * another position or an incomplete, time-sliced pass search. Only
     * an explicit row tap or TRACK pins an index in the loaded set. */
    if (s < 0 && o->n_rows)
        s = o->rows[0].sat;
    o->sel = s;
    o->sel_row = -1;
    for (int i = 0; i < o->n_rows; i++)
        if (o->rows[i].sat == s)
            o->sel_row = i;
    if (s < 0 || s >= c->set.n) {
        o->path_n = 0;
        c->path_aos = -1;
        return;
    }
    e = &c->set.e[s];
    memcpy(o->sel_name, e->name, sizeof o->sel_name);
    o->sel_name[sizeof o->sel_name - 1] = 0;
    o->sel_down_hz = e->down_hz;
    o->sel_mode = e->mode;
    if (c->sel_for != s) {
        c->sel_for = s;
        c->sel_ok = !sat_orbit_init(&c->sel_orb, &e->tle, 0);
        c->path_aos = -1;
        o->path_n = 0;
    }
    if (o->note == SAT_NOTE_NONE)
        o->note = age_note(sat_tle_age(&e->tle, now));
    if (!c->sel_ok || sat_view_at(&c->sel_orb, &c->obs, now, &v)) {
        o->note = SAT_NOTE_NO_POSITION;
        return;
    }
    o->have_now = 1;
    o->az_cdeg = (uint16_t)((unsigned)(v.az_deg * 100.0) % 36000u);
    o->el_cdeg = (int16_t)(v.el_deg * 100.0);
    o->range_km = (int32_t)v.range_km;
    o->rate_m_s = (int32_t)(v.rate_km_s * 1000.0);
    o->heard_hz = e->down_hz ? (uint32_t)sat_doppler_hz(e->down_hz, v.rate_km_s) : 0;
    /* the pass's path */
    p = c->retry[s] == 0 ? &c->pass[s] : 0;
    if (p && p->aos_ms != c->path_aos) {
        int64_t span = p->los_ms - p->aos_ms;

        c->path_aos = p->aos_ms;
        o->path_n = 0;
        for (int i = 0; i < SAT_PATH; i++) {
            struct sat_view w;

            if (sat_view_at(&c->sel_orb, &c->obs, p->aos_ms + span * i / (SAT_PATH - 1), &w))
                break;
            o->path_az[i] = deg(w.az_deg);
            o->path_el[i] = deg(w.el_deg < 0 ? 0 : w.el_deg);
            o->path_n = i + 1;
        }
    } else if (!p) {
        o->path_n = 0;
        c->path_aos = -1;
    }
    /* TRACK: the receive frequency only */
    taskENTER_CRITICAL();
    o->track = !o->preview && want.open && want.track && want.sel == s;
    taskEXIT_CRITICAL();
    if (!o->track || c->track_for != s) {
        c->tracking = 0;
        c->track_for = s;
    }
    if (!o->track || o->preview)
        return;
    if (!e->down_hz) {
        o->note = SAT_NOTE_NO_DOWNLINK;
        return;
    }
    if (!c->tracking) {
        sat_tune_start(&c->tune);
        c->tracking = 1;
        c->mode_sent = 0;
    }
    {
        int64_t heard = -1;
        struct kit_rx rx;
        uint32_t hz;

        if (v.el_deg >= 0.0) {
            heard = o->heard_hz;
        } else if (p && p->aos_ms > now && p->aos_ms - now <= HOLD_MS) {
            struct sat_view a;

            if (!sat_view_at(&c->sel_orb, &c->obs, p->aos_ms, &a))
                heard = sat_doppler_hz(e->down_hz, a.rate_km_s);
        }
        if (heard < 0) {
            o->note = SAT_NOTE_WAITING;
            return;
        }
        kit_rx_get(KIT_RX_MAIN, &rx);
        if (!kit_rx_can(KIT_RX_MAIN, (uint32_t)heard, kit_mode_of(e->mode))) {
            o->note = SAT_NOTE_OUT_OF_BAND;
            return;
        }
        o->tuning = 1;
        hz = sat_tune_step(&c->tune, heard, rx.hz, e->mode == SAT_MODE_FM);
        if (hz) {
            /* A page can close while the orbital calculation is running.
             * Check again with the GUI excluded before posting any tune. */
            taskENTER_CRITICAL();
            struct p2_tick final;
            read_clock(&final);
            if (!p2_continuous(&c->stamp,&final)) {
                untrack(c);
                taskEXIT_CRITICAL();
                return;
            }
            if (c->session == session && want.open && want.track && want.sel == s &&
                !kit_rx_tune(KIT_RX_MAIN,hz,c->mode_sent ? KIT_MODE_KEEP : kit_mode_of(e->mode)))
                c->mode_sent = 1;
            taskEXIT_CRITICAL();
        }
        o->tuned_hz = c->tune.asked[0];
    }
}

static void step(struct ctx *c)
{
    struct sat_status *o = &c->out;
    int32_t lat, lon, h;
    int64_t now;
    int from_grid;

    o->note = SAT_NOTE_NONE;
    o->have_now = 0;
    o->tuning = 0;
    o->track = want.track;
    o->tuned_hz=0;
    if (!c->loaded) {
        int r;
        char *t, *s;
        uint32_t tn, sn;

        taskENTER_CRITICAL();
        r = want.open && c->session == session ? file_res : 0;
        if (r != SAT_ST_OK) {
            taskEXIT_CRITICAL();
            o->state = r ? r : SAT_ST_READING;
            return;
        }
        file_res = 0;
        t = tle_buf;
        s = sats_buf;
        tn = tle_n;
        sn = sats_n;
        tle_buf = sats_buf = 0;
        taskEXIT_CRITICAL();
        sat_list_build(&c->set, t ? t : "", t ? (int)tn : 0, s, s ? (int)sn : 0);
        if (t)
            vPortFree(t);
        if (s)
            vPortFree(s);
        c->loaded = 1;
        o->loaded = c->set.n;
        o->tle_bad = c->set.tle_bad;
        o->sats_bad = c->set.sats_bad;
        o->missing = c->set.missing;
        LOGI("%d satellites (%d element sets, %d refused)", c->set.n, c->set.tle_sets, c->set.tle_bad);
    }
    if (!c->set.n) {
        o->state = SAT_ST_NOSATS;
        return;
    }
    struct p2_tick tick;
    read_clock(&tick);
    now=tick.utc_ms;
    int jumped=c->have_obs && p2_precise(&c->stamp) && !p2_continuous(&c->stamp,&tick);
    int preview=tick.kind==SYNC_SLOW?SAT_TIME_SLOW:tick.kind==SYNC_AGED?SAT_TIME_AGED:
                tick.kind==SYNC_MANUAL?SAT_TIME_MANUAL:SAT_TIME_LIVE;
    if (jumped || !p2_precise(&tick)) untrack(c);
    if (jumped || now<0) c->have_obs=0;
    c->stamp=tick;
    o->time_kind=tick.kind;
    o->now_ms=now;
    if (now<0) {
        o->preview=0;
        o->state=SAT_ST_NOTIME;
        return;
    }
    if (!place(c,&lat,&lon,&h,&from_grid)) {
        untrack(c);
        c->have_obs=0;
        o->preview=preview;
        o->state=SAT_ST_NOPLACE;
        return;
    }
    /* A four-letter station grid may be over 100 km from the site.
     * With only NTP, require an actual point before a tune is posted. */
    if (from_grid==SAT_POS_GRID && tick.kind==SYNC_NTP) {
        preview=SAT_TIME_GRID;
        untrack(c);
    }
    if (o->preview!=preview || o->from_grid!=from_grid) c->have_obs=0;
    o->preview=preview;
    o->from_grid=from_grid;
    int precise_site=from_grid!=SAT_POS_LIVE;
    int tol=precise_site?0:MOVED_E6;
    if (!c->have_obs || lat-c->obs_lat>tol || c->obs_lat-lat>tol ||
        lon-c->obs_lon>tol || c->obs_lon-lon>tol || (precise_site && c->obs_h!=h)) {
        c->obs_h=h;
        sat_obs_set(&c->obs, lat, lon, h);
        c->obs_lat = lat;
        c->obs_lon = lon;
        c->have_obs = 1;
        memset(c->pass, 0, sizeof c->pass);
        for (int i = 0; i < SAT_MAX; i++)
            c->retry[i] = now;          /* all searched again */
        c->path_aos = -1;
    }
    o->state = SAT_ST_OK;
    {   /* the passes: as many satellites as the budget allows */
        TickType_t t0 = xTaskGetTickCount();

        for (int i = 0; i < c->set.n; i++) {
            if (!stale_pass(c, i, now))
                continue;
            search(c, i, now);
            if ((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS >= BUDGET_MS)
                break;
        }
    }
    make_rows(c, now);
    chosen(c, now);
}

/* closed, and still not wanted: the task ends (its handle let go in the
 * critical section that reads the request, so a new open makes a new one) */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want.open;
    if (bye) {
        task = 0;
        if (st.state != SAT_ST_NOMEM)
            st.state = SAT_ST_OFF;
        st.track = st.tuning = 0;
    }
    taskEXIT_CRITICAL();
    return bye;
}

static void sat_task(void *arg)
{
    struct ctx *c;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* sat_*.c are built for the VFP */
    c = heap_room(sizeof *c) ? pvPortMalloc(sizeof *c) : 0;
    unsigned seen = 0;
    int fresh = 1;
    for (;;) {
        if (leave())
            break;
        taskENTER_CRITICAL();
        unsigned active = session;
        taskEXIT_CRITICAL();
        if (c && (fresh || active != seen)) {
            memset(c, 0, sizeof *c);
            c->session = active;
            c->sel_for = -1;
            c->track_for = -1;
            c->path_aos = -1;
            seen = active;
            fresh = 0;
        }
        if (c)
            step(c);
        taskENTER_CRITICAL();
        if (want.open && active == session) {
            if (c)
                st = c->out;
            else {
                st.state = SAT_ST_NOMEM;
                want.open = file_want = file_res = 0;
            }
        }
        taskEXIT_CRITICAL();
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
    }
    LOGI("stopped, %lu bytes of stack never used",
         (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
    if (c)
        vPortFree(c);
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

void sat_trk_open(void)
{
    int make;

    taskENTER_CRITICAL();
    ++session;
    want.open = 1;
    want.track = 0;
    want.sel = -1;
    file_res = 0;
    file_want = 1;
    memset(&st, 0, sizeof st);
    st.sel = -1;
    st.state = SAT_ST_READING;
    make = !task;
    taskEXIT_CRITICAL();
    if (make) {
        int ok = heap_room(HEAP_TASK(STACK) + sizeof(struct ctx)) &&
                 xTaskCreate(sat_task, "sat", STACK, 0, tskIDLE_PRIORITY + 1, &task) == pdPASS;

        if (!ok) {
            taskENTER_CRITICAL();
            task = 0;
            want.open = file_want = file_res = 0;
            st.state = SAT_ST_NOMEM;
            taskEXIT_CRITICAL();
            LOGE("no room for the satellite task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        }
    }
}

void sat_trk_close(void)
{
    taskENTER_CRITICAL();
    want.open = want.track = 0;
    want.sel = -1;
    file_want = file_res = 0;
    st.state = SAT_ST_OFF;
    st.track = st.tuning = 0;
    taskEXIT_CRITICAL();
}

void sat_trk_select(int sat)
{
    taskENTER_CRITICAL();
    if (sat != want.sel)
        want.track = 0;                 /* a new choice: TRACK asked for again */
    want.sel = sat;
    taskEXIT_CRITICAL();
}

void sat_trk_track(int on, int displayed)
{
    taskENTER_CRITICAL();
    if (!on)
        want.track = 0;
    else if (want.open && !st.preview && st.state == SAT_ST_OK && st.have_now && st.sel_down_hz && st.sel == displayed &&
             displayed >= 0 && displayed < st.loaded && (want.sel < 0 || want.sel == displayed)) {
        want.sel = displayed;
        want.track = 1;
    }
    taskEXIT_CRITICAL();
}

int sat_trk_activity(void)
{
    taskENTER_CRITICAL();
    int status=want.open && want.track && st.track && !st.preview && st.state==SAT_ST_OK ?
               (st.tuning?2:1):0;
    taskEXIT_CRITICAL();
    return status;
}

void sat_trk_get(struct sat_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}
