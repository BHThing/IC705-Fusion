#include "vu_ref.h"
#include "lib.h"
#include "maiden.h"

_Static_assert(sizeof(struct vu_ref) == 188, "VUPROP.BIN layout");

void vu_seal(struct vu_ref *p)
{
    p->magic = VU_MAGIC;
    p->crc = crc32(p, sizeof *p - sizeof p->crc);
}

/* The earlier SVU2 profile is still useful. Its receiver diversity is
 * unknown, so discard that aggregate while retaining request timestamps. */
int vu_upgrade(struct vu_ref *p, const uint32_t legacy[35])
{
    if (legacy[0] != 0x32555653u || crc32(legacy, 136) != legacy[34])
        return 0;
    struct vu_ref r = {0};
    memcpy(&r, legacy, 136);
    memset(r.band, 0, sizeof r.band);
    r.observed = 0;
    vu_seal(&r);
    if (!vu_valid(&r))
        return 0;
    *p = r;
    return 1;
}

static int date_ok(uint32_t u)
{
    return !u || (u >= 1577836800u && u < 4102444800u);
}

/* Conservative display bounds. WSPR archives contain e.g. 19,000 km
 * paths at 432 MHz. Do not extrapolate rare or mislabelled paths into a
 * local terrestrial opening. Keep this table in sync with both queries. */
int vu_max_km(int band)
{
    static const uint16_t limit[VU_COUNT] = {12000, 3000, 2000, 20100, 20100};
    return band >= 0 && band < VU_COUNT ? limit[band] : 0;
}

int vu_dx_km(int band)
{
    static const uint16_t dx[VU_COUNT] = {500, 300, 200, 1500, 1500};
    return band >= 0 && band < VU_COUNT ? dx[band] : 0;
}

static int valid_sample(const struct vu_reports *v, int band, uint32_t observed)
{
    return v->km <= vu_max_km(band) && v->spots <= 10000000u && v->pairs <= v->spots &&
           v->far <= v->pairs && v->receivers <= v->far && !!v->receivers == !!v->far &&
           (!!v->far == (v->km >= vu_dx_km(band))) &&
           (v->spots ? v->km && v->pairs && v->last && observed &&
                v->last <= observed + 300u && v->last + 7500u >= observed :
                !v->last && !v->km);
}

int vu_valid(const struct vu_ref *p)
{
    if (!p || p->magic != VU_MAGIC || p->crc != crc32(p, sizeof *p - sizeof p->crc) ||
        p->site.lat < -900 || p->site.lat > 900 || p->site.lon < -1800 || p->site.lon > 1800 ||
        !date_ok(p->asked[0]) || !date_ok(p->asked[1]) || !date_ok(p->start) || !date_ok(p->observed) ||
        !date_ok(p->psk_asked) || !date_ok(p->psk_observed) ||
        (p->psk_observed && (!p->psk_asked || p->psk_observed > p->psk_asked + 90u)) ||
        (p->observed && (!p->asked[0] || p->observed > p->asked[0] + 90u)) ||
        (p->start && (!p->asked[1] || p->start % 3600u || p->start > p->asked[1] + 300u)))
        return 0;
    for (int i = 0; i < VU_COUNT; ++i)
        if (!valid_sample(&p->band[i], i, p->observed))
            return 0;
    for (int i = 0; i < 2; ++i)
        if (!valid_sample(&p->psk[i], VU_2M+i, p->psk_observed))
            return 0;
    if (p->psk[0].spots + p->psk[1].spots > VU_PSK_LIMIT)
        return 0;
    for (int h = 0; h < VU_HOURS; ++h)
        if (p->gradient[h] != VU_INVALID && (p->gradient[h] < -2000 || p->gradient[h] > 2000))
            return 0;
    return 1;
}

int vu_band(uint32_t hz)
{
    if (hz >= 1800000 && hz <= 2000000)
        return VU_160M;
    if (hz >= 5250000 && hz <= 5450000)
        return VU_60M;
    if (hz >= 50000000 && hz <= 54000000)
        return VU_6M;
    if (hz >= 144000000 && hz <= 148000000)
        return VU_2M;
    if (hz >= 430000000 && hz <= 450000000)
        return VU_70CM;
    return -1;
}

int vu_site_of(int fix, int32_t lat, int32_t lon, const char *grid, struct vu_site *out)
{
    if (!fix || lat < -90000000 || lat > 90000000 || lon < -180000000 || lon > 180000000) {
        if (!grid || maiden_pos(grid, &lat, &lon))
            return 0;
    }
    out->lat = (int16_t)((lat + (lat < 0 ? -50000 : 50000)) / 100000);
    out->lon = (int16_t)((lon + (lon < 0 ? -50000 : 50000)) / 100000);
    return 1;
}

int vu_near(struct vu_site a, struct vu_site b)
{
    /* A grid of 0.1 degrees. Stop using a forecast when more than two
     * cells from the request (about 22 km per axis at the equator). */
    int lat = a.lat - b.lat, lon = a.lon - b.lon;
    return lat >= -2 && lat <= 2 && ((lon >= -2 && lon <= 2) || lon >= 3598 || lon <= -3598);
}

int vu_age_ok(const struct vu_ref *p, uint32_t now)
{
    return p->observed && now >= p->observed && now - p->observed < VU_WSPR_TTL;
}

int vu_hour(const struct vu_ref *p, uint32_t now)
{
    if (!p->start || now < p->start || now - p->start >= VU_HOURS * 3600u)
        return -1;
    return (int)((now - p->start) / 3600u);
}

int vu_psk_age_ok(const struct vu_ref *p, uint32_t now)
{
    return p->psk_observed && now >= p->psk_observed && now - p->psk_observed < VU_WSPR_TTL;
}

static int rank(const struct vu_reports *v, uint32_t now)
{
    if (!v->spots)
        return 1;                       /* a fresh empty response */
    if (v->last > now + 300u || now > v->last + 7200u)
        return 0;
    return !v->far ? 2 : v->receivers >= 2 ? 4 : 3;
}

const struct vu_reports *vu_best(const struct vu_ref *p, uint32_t now, int band, int *source)
{
    *source = VU_NONE;
    if (band < 0 || band >= VU_COUNT)
        return 0;
    const struct vu_reports *w = &p->band[band];
    int a = vu_age_ok(p, now) ? rank(w, now) : 0;
    if ((band == VU_2M || band == VU_70CM) && vu_psk_age_ok(p, now)) {
        const struct vu_reports *s = &p->psk[band - VU_2M];
        int b = rank(s, now);
        if (b && (b > a || (b == a && (s->receivers > w->receivers ||
                        (s->receivers == w->receivers && s->last > w->last))))) {
            *source = VU_PSK;
            return s;
        }
    }
    if (a)
        *source = VU_WSPR;
    return a ? w : 0;
}

int vu_grade(const struct vu_ref *p, uint32_t now, int band, int *source)
{
    const struct vu_reports *b = vu_best(p, now, band, source);
    if (b && b->far)
        return b->receivers >= 2 ? HF_GOOD : HF_FAIR;
    *source = VU_NONE;
    /* 6 m can be dominated by Es/F2. Do not infer it from weather.
     * Thresholds here are local display rules, not ITU band grades. */
    int i = vu_hour(p, now);
    if ((band == VU_2M || band == VU_70CM) && i >= 0 && p->gradient[i] != VU_INVALID) {
        int g = p->gradient[i];
        *source = VU_TROPO;
        return g < -79 ? HF_GOOD : g > 0 ? HF_POOR : HF_FAIR;
    }
    return HF_UNKNOWN;
}
