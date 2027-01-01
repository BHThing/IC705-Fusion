/* Native precision consumers share one time and one site policy. Do not
 * infer a position from a clock or mark a manual location as a GPS fix. */
#include "FreeRTOS.h"
#include "task.h"
#include "ft8_rx.h"
#include "gps.h"
#include "lib.h"
#include "p2_clock.h"
#include "p2_coord.h"
#include "p2_sync.h"
#include "timeset.h"

void p2_radio_read(int demand,struct p2_tick *t)
{
    /* A coherent RMC, tick and NTP snapshot. Both clocks are in UTC.
     * GPS time and position have different validity and age checks. */
    taskENTER_CRITICAL();
    uint32_t now=(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;
    uint32_t age=now-gps.rmc_ms;
    uint32_t sec=p2_clock_gps() && age<=3000u ? timeset_unix(&gps,now) : 0;
    if (sec>=P2_MIN_DATE && sec<P2_AFTER_DATE)
        *t=(struct p2_tick){.kind=SYNC_GPS,.at=now,.age_ms=age,
                            .utc_ms=(int64_t)sec*1000+age%1000};
    else
        p2_clock_phase(now,demand,t);
    taskEXIT_CRITICAL();
}

/* Explicit allow-list. JT65, Scout, WSPR and other legacy callers keep
 * their original GPS-only clock. They cannot inherit a network sample. */
int32_t p2_ft_time(int mode,struct p2_tick *stamp)
{
    struct p2_tick tmp;
    if (!stamp) stamp=&tmp;
    if (mode!=FT8_M_FT8 && mode!=FT8_M_FT4) {
        int32_t utc=ft8_rx_utc_ms();
        *stamp=(struct p2_tick){.utc_ms=utc,.kind=utc>=0?SYNC_GPS:SYNC_NONE,
            .at=(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS};
        return utc;
    }
    p2_radio_read(1,stamp);
    return p2_precise(stamp)?(int32_t)(stamp->utc_ms%86400000):-1;
}

/* Return the six-character local locator where possible. Only the first
 * four characters may enter the contact sequencer. The explicit station
 * grid stays a final fallback, never an inferred GPS position. */
int p2_ft_grid(int mode,const char *saved,char grid[7])
{
    if (mode==FT8_M_FT8 || mode==FT8_M_FT4) {
        struct saved_place site;
        int source=p2_place_operating(&site);
        if (source!=SITE_NONE) {
            p2_coord_grid(site.lat_e6,site.lon_e6,grid);
            return source;
        }
    } else {
        gps_grid(grid);
        if (*grid) return SITE_GPS;
    }
    if (saved && saved[0]>='A' && saved[0]<='R' && saved[1]>='A' && saved[1]<='R' &&
        saved[2]>='0' && saved[2]<='9' && saved[3]>='0' && saved[3]<='9') {
        memcpy(grid,saved,4);
        grid[4]=0;
        return SITE_GRID;
    }
    grid[0]=0;
    return SITE_NONE;
}
