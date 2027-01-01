/* Integer conversion. User-entered precision is never silently rounded,
 * and a failed edit leaves the previous coordinate intact. */
#include "p2_coord.h"

int p2_coord_valid(int32_t lat,int32_t lon)
{
    return lat >= -90000000 && lat <= 90000000 &&
           lon >= -180000000 && lon <= 180000000;
}

int p2_coord_parse(const char *s,int longitude,int negative,int32_t *value)
{
    if (!s || !value || *s < '0' || *s > '9')
        return 0;
    int32_t n=0;
    int i=0,limit=longitude ? 180 : 90;
    while (*s >= '0' && *s <= '9') {
        if (++i > 3)
            return 0;
        n=n*10+(*s++-'0');
    }
    if (n > limit)
        return 0;
    n*=1000000;
    if (*s == '.') {
        int32_t scale=100000;
        s++;
        if (!*s)
            return 0;
        while (*s >= '0' && *s <= '9') {
            if (!scale)
                return 0;
            n+=(*s++-'0')*scale;
            scale/=10;
        }
    }
    if (*s || n > limit*1000000)
        return 0;
    *value=negative ? -n : n;
    return 1;
}

void p2_coord_text(int32_t value,char out[COORD_CHARS])
{
    if (value < -180000000 || value > 180000000) {
        out[0]=0;
        return;
    }
    uint32_t v=(uint32_t)(value < 0 ? -value : value);
    int deg=(int)(v/1000000u);
    if (deg >= 100)
        *out++=(char)('0'+deg/100);
    if (deg >= 10)
        *out++=(char)('0'+deg/10%10);
    *out++=(char)('0'+deg%10);
    *out++='.';
    for (uint32_t step=100000;step;step/=10)
        *out++=(char)('0'+v/step%10);
    *out=0;
}

void p2_coord_grid(int32_t lat,int32_t lon,char out[7])
{
    if (!p2_coord_valid(lat,lon)) {
        out[0]=0;
        return;
    }
    /* The north/east limits belong to the last cell, never a field 'S'. */
    uint32_t x=(uint32_t)(lon+180000000),y=(uint32_t)(lat+90000000);
    if (x==360000000u) --x;
    if (y==180000000u) --y;
    out[0]=(char)('A'+x/20000000);
    out[1]=(char)('A'+y/10000000);
    out[2]=(char)('0'+x%20000000/2000000);
    out[3]=(char)('0'+y%10000000/1000000);
    out[4]=(char)('a'+x%2000000*12/1000000);
    out[5]=(char)('a'+y%1000000*24/1000000);
    out[6]=0;
}

int p2_place_valid(const struct saved_place *p)
{
    return p && p->signature==PLACE_SIGNATURE &&
           (p->origin==PLACE_CAPTURE || p->origin==PLACE_MANUAL) &&
           (!p->use_fixed || p->use_fixed==PLACE_FIXED) &&
           p->alt_dm>=-10000 && p->alt_dm<=100000 &&
           p2_coord_valid(p->lat_e6,p->lon_e6);
}

int p2_place_choose(const struct saved_place *p,const struct saved_place *live,
                    struct saved_place *out)
{
    if (p2_place_valid(p) && p->use_fixed==PLACE_FIXED) {
        *out=*p;
        return SITE_FIXED;
    }
    if (p2_place_valid(live) && live->origin==PLACE_CAPTURE && !live->use_fixed) {
        *out=*live;
        return SITE_GPS;
    }
    *out=(struct saved_place){0};
    return SITE_NONE;
}

int p2_operating_choose(const struct saved_place *saved,const struct saved_place *live,
                        struct saved_place *out)
{
    int source=p2_place_choose(saved,live,out);
    if (source!=SITE_NONE || !p2_place_valid(saved)) return source;
    *out=*saved;
    return SITE_SAVED;
}
