/* Locations for maps, satellite predictions and propagation/forecast
 * queries. Keep navigation, track logs, beacons and GPS time on their
 * original sources. No apparent GPS fix is created by a manual choice. */
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "p2_coord.h"

int p2_place_live(struct saved_place *out)
{
    struct saved_place p={0};
    uint32_t stamp;
    int valid;
    taskENTER_CRITICAL();
    valid=gps.on && gps.fix && gps_pos_valid;
    stamp=gps_pos_ms;
    p.lat_e6=gps.lat_e6;
    p.lon_e6=gps.lon_e6;
    if (gps.quality && gps.alt_dm>=-10000 && gps.alt_dm<=100000)
        p.alt_dm=gps.alt_dm;
    taskEXIT_CRITICAL();
    uint32_t now=(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;
    if (!valid || !gps_wanted() || (uint32_t)(now-stamp)>3000u ||
        !p2_coord_valid(p.lat_e6,p.lon_e6)) {
        *out=(struct saved_place){0};
        return 0;
    }
    p.signature=PLACE_SIGNATURE;
    p.origin=PLACE_CAPTURE;
    *out=p;
    return 1;
}

int p2_place_saved(struct saved_place *out)
{
    SETTINGS_FIELD(place,out);
    if (p2_place_valid(out))
        return 1;
    *out=(struct saved_place){0};
    return 0;
}

int p2_place_effective(struct saved_place *out)
{
    struct saved_place saved,live={0};
    if (!p2_place_saved(&saved) || !saved.use_fixed)
        p2_place_live(&live);
    return p2_place_choose(&saved,&live,out);
}

int p2_place_operating(struct saved_place *out)
{
    struct saved_place saved,live={0};
    if (!p2_place_saved(&saved) || !saved.use_fixed)
        p2_place_live(&live);
    return p2_operating_choose(&saved,&live,out);
}
