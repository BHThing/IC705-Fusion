/* V/U advisory data for WEATHER. Local WSPR aggregates (wspr.live,
 * WSPRnet) and a separate Open-Meteo pressure-level profile. Public GETs
 * only. The WSPR service receives coordinates rounded to whole degrees.
 * No callsigns, user text, or precise location leave the radio here. */
#include "vu_data.h"
#include "vu_psk.h"
#include "lib.h"

static const int levels[] = {1000,975,950,925,900,850,800,750,700,600,550,500,450};
#define LEVELS ((int)(sizeof levels / sizeof levels[0]))
static const char *const fields[] = { "temperature", "relative_humidity", "geopotential_height" };
static const char *const units[] = { " (\xC2\xB0" "C)", " (%)", " (m)" };

struct output { char *dst; int cap, n; };

static void piece(struct output *s, const char *v, int escape)
{
    static const char hex[] = "0123456789ABCDEF";
    if (s->n < 0)
        return;
    for (; *v; v++) {
        unsigned char c = (unsigned char)*v;
        int raw = !escape || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (s->n > s->cap - (raw ? 2 : 4)) {
            s->n = -1;
            return;
        }
        if (!raw) {
            s->dst[s->n++] = '%';
            s->dst[s->n++] = hex[c >> 4];
            c = (unsigned char)hex[c & 15];
        }
        s->dst[s->n++] = (char)c;
    }
}

static int degree(int tenths)
{
    return (tenths + (tenths < 0 ? -5 : 5)) / 10;
}

static void coordinate(struct output *s, int v)
{
    char t[16];
    if (v < 0) {
        v = -v;
        piece(s, "-", 0);
    }
    format(t, sizeof t, "%d.%d", v / 10, v % 10);
    piece(s, t, 0);
}

int vu_request(char *dst, int cap, int kind, struct vu_site site)
{
    struct output s = { dst, cap, 0 };
    char t[100];
    if (!dst || cap <= 0 || site.lat < -900 || site.lat > 900 || site.lon < -1800 || site.lon > 1800)
        return -1;
    if (kind == VU_SPOTS) {
        piece(&s, "GET /?query=", 0);
        piece(&s, "WITH distance>=multiIf(band=50,500,band=144,300,band=432,200,1500) AS dx "
             "SELECT band,count(),uniqExact((tx_sign,rx_sign)),"
             "uniqExactIf((tx_sign,rx_sign),dx),"
             "max(distance),toUnixTimestamp(argMax(time,(dx,time))),uniqExactIf(rx_sign,dx) FROM wspr.rx "
             "WHERE band IN (50,144,432,1,5) AND time>=now()-toIntervalHour(2) AND time<=now() "
             "AND distance>0 AND distance<=multiIf(band=50,12000,band=144,3000,band=432,2000,20100) AND tx_sign!=rx_sign AND (", 1);
        for (int i = 0; i < 2; i++) {
            const char *side = i ? "tx" : "rx";
            format(t, sizeof t, "%sgreatCircleDistance(%s_lon,%s_lat,%d,%d)<=300000",
                   i ? " OR " : "", side, side, degree(site.lon), degree(site.lat));
            piece(&s, t, 1);
        }
        piece(&s, ") GROUP BY band FORMAT TabSeparated", 1);
        piece(&s, " HTTP/1.1\r\nHost: " VU_WSPR_HOST, 0);
    } else if (kind == VU_PROFILE) {
        piece(&s, "GET /v1/forecast?latitude=", 0);
        coordinate(&s, site.lat);
        piece(&s, "&longitude=", 0);
        coordinate(&s, site.lon);
        piece(&s, "&hourly=temperature_2m,relative_humidity_2m,surface_pressure", 0);
        for (int i = 0; i < LEVELS; i++)
            for (int j = 0; j < 3; j++) {
                format(t, sizeof t, ",%s_%dhPa", fields[j], levels[i]);
                piece(&s, t, 0);
            }
        piece(&s, "&timeformat=unixtime&forecast_hours=6&format=csv HTTP/1.1\r\nHost: " VU_METEO_HOST, 0);
    } else if (kind == VU_DIGITAL) {
        piece(&s, "GET " VU_PSK_PATH " HTTP/1.1\r\nHost: " VU_PSK_HOST, 0);
    } else
        return -1;
    piece(&s, "\r\nUser-Agent: ShackBox-IC705/1\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n", 0);
    if (s.n >= 0)
        dst[s.n] = 0;
    return s.n;
}

/* E_s / EF in 0.0001 hPa at -80..60 C (water convention for RH).
 * ITU-R P.453-14 (9), a=6.1121 b=18.678 c=257.14 d=234.5.
 * Linear interpolation in a 1-degree table avoids an FPU on the GUI task. */
static const int saturation[] = {
    11, 13, 16, 18, 21, 24, 28, 33, 38, 44,
    51, 58, 67, 77, 88, 100, 115, 131, 149, 169,
    192, 218, 247, 279, 315, 356, 401, 452, 508, 570,
    639, 716, 802, 896, 1001, 1116, 1244, 1385, 1540, 1710,
    1898, 2104, 2330, 2578, 2850, 3147, 3472, 3827, 4215, 4638,
    5099, 5601, 6147, 6740, 7384, 8084, 8842, 9664, 10554, 11517,
    12558, 13683, 14897, 16207, 17620, 19141, 20779, 22541, 24435, 26471,
    28656, 31001, 33515, 36210, 39095, 42184, 45488, 49020, 52793, 56822,
    61121, 65706, 70594, 75801, 81345, 87244, 93519, 100188, 107275, 114800,
    122786, 131258, 140241, 149760, 159843, 170517, 181813, 193760, 206391, 219737,
    233834, 248716, 264420, 280985, 298449, 316853, 336240, 356654, 378139, 400742,
    424513, 449500, 475755, 503333, 532287, 562675, 594555, 627988, 663036, 699764,
    738236, 778522, 820691, 864815, 910970, 959230, 1009674, 1062384, 1117441, 1174931,
    1234940, 1297559, 1362880, 1430996, 1502004, 1576004, 1653097, 1733386, 1816979, 1903985,
    1994515,
};

int vu_refractivity(int p10, int t10, int rh10)
{
    if (p10 < 2500 || p10 > 11000 || t10 < -800 || t10 > 600 || rh10 < 0 || rh10 > 1000)
        return -1;
    int k = (t10 + 800) / 10, frac = (t10 + 800) % 10;
    int es = saturation[k];
    if (frac)
        es += ((saturation[k+1] - es) * frac + 5) / 10;
    int ef = 1000720 + (32 * p10 + 50) / 100 +
             (int)((59LL * p10 * t10 * t10 + 50000000) / 100000000);
    int64_t e4 = ((int64_t)es * ef * rh10 + 500000000) / 1000000000;
    int64_t tk = (int64_t)t10 * 10 + 27315;
    /* (6) with total pressure. Scale terms separately in 64 bits. */
    return (int)((776000LL * p10 - 56 * e4 + tk / 2) / tk +
                 (375000000LL * e4 + tk * tk / 2) / (tk * tk));
}

static int match(const char **s, const char *target)
{
    unsigned n = strlen(target);
    if (strncmp(*s, target, n))
        return 0;
    *s += n;
    return 1;
}

static int eol(const char **s)
{
    return match(s, "\r\n") || match(s, "\n");
}

static int integer(const char **s, uint32_t *out)
{
    uint32_t v = 0;
    const char *p = *s;
    while (*p >= '0' && *p <= '9') {
        unsigned d = (unsigned)(*p++ - '0');
        if (v > (UINT32_MAX - d) / 10u || p - *s > 10)
            return 0;
        v = 10 * v + d;
    }
    if (*s == p)
        return 0;
    *s = p;
    *out = v;
    return 1;
}

/* Signed decimal to tenths, up to 16 fractional digits. The service uses
 * fixed decimal notation, not locale-dependent separators. */
static int decimal(const char **s, int *out)
{
    int sign = match(s, "-") ? -1 : 1;
    uint32_t num;
    if (!integer(s, &num) || num > 100000u)
        return 0;
    int x = (int)num * 10;
    if (match(s, ".")) {
        const char *p = *s;
        /* Open-Meteo's model grid can be 0.011856079 degrees from
         * Greenwich. Only the first two digits affect rounding. */
        while (**s >= '0' && **s <= '9') {
            if (*s - p >= 16)
                return 0;
            ++*s;
        }
        if (*s == p)
            return 0;
        x += p[0] - '0' + (*s - p > 1 && p[1] >= '5');
    }
    *out = sign * x;
    return 1;
}

static int reports(const char *p, uint32_t now, struct vu_ref *r)
{
    memset(r->band, 0, sizeof r->band);
    while (*p) {
        uint32_t f[7];
        for (int i = 0; i < 7; i++)
            if ((i && !match(&p, "\t")) || !integer(&p, &f[i]))
                return 0;
        int b = f[0] == 50 ? VU_6M : f[0] == 144 ? VU_2M : f[0] == 432 ? VU_70CM :
                f[0] == 1 ? VU_160M : f[0] == 5 ? VU_60M : -1;
        if (b < 0 || !f[1] || !f[5] || f[4] > 20100u || f[6] > 65535u ||
            r->band[b].spots || (*p && !eol(&p)))
            return 0;
        r->band[b] = (struct vu_reports){ f[5], f[1], f[2], f[3], (uint16_t)f[4], (uint16_t)f[6] };
    }
    r->observed = now;                  /* empty 200 response = no local spots */
    return 1;
}

/* Open-Meteo's CSV uses NaN for missing pressure levels (including
 * partial levels in some models). Consume the whole triple even when
 * one field is absent. Return -1 for malformed input, 0 for no sample. */
static int triple(const char **p, int *x, int *y, int *z)
{
    int *out[] = { x, y, z }, available = 1;
    for (int i = 0; i < 3; ++i) {
        if (!match(p, ","))
            return -1;
        if (match(p, "NaN")) {
            *out[i] = 0;
            available = 0;
        } else if (!decimal(p, out[i]))
            return -1;
    }
    return available;
}

static int profile(const char *p, uint32_t now, struct vu_ref *r)
{
    int lat, lon, alt;
    if (!match(&p, "latitude,longitude,elevation,utc_offset_seconds,timezone,timezone_abbreviation") ||
        !eol(&p) || !decimal(&p, &lat) || !match(&p, ",") || !decimal(&p, &lon) ||
        !match(&p, ",") || !decimal(&p, &alt) || !match(&p, ",0,GMT,GMT") || !eol(&p) || !eol(&p) ||
        lat < -900 || lat > 900 || lon < -1800 || lon > 1800 || alt < -5000 || alt > 90000 ||
        !vu_near(r->site, (struct vu_site){(int16_t)lat, (int16_t)lon}) ||
        !match(&p, "time,temperature_2m (\xC2\xB0" "C),relative_humidity_2m (%),surface_pressure (hPa)"))
        return 0;
    for (int i = 0; i < LEVELS; i++) {
        for (int j = 0; j < 3; j++) {
            char col[64];
            format(col, sizeof col, ",%s_%dhPa%s", fields[j], levels[i], units[j]);
            if (!match(&p, col))
                return 0;
        }
    }
    if (!eol(&p))
        return 0;
    int usable = 0;
    for (int h = 0; h < VU_HOURS; h++) {
        uint32_t t;
        int temp, humidity, pressure;
        if (!integer(&p, &t))
            return 0;
        int local = triple(&p, &temp, &humidity, &pressure);
        if (local < 0)
            return 0;
        if (!h)
            r->start = t;
        if (t != r->start + h * 3600u || r->start % 3600u ||
            r->start > now + 300u || now > r->start + 3900u)
            return 0;
        int surface = local ? vu_refractivity(pressure, temp, humidity) : 0;
        if (surface < 0)
            return 0;
        r->gradient[h] = VU_INVALID;
        for (int i = 0; i < LEVELS; i++) {
            int z;
            int level = triple(&p, &temp, &humidity, &z);
            if (level < 0)
                return 0;
            if (!local || !level)
                continue;
            int rise = z - alt - 20;    /* tenths of a metre above the 2 m reference */
            /* First usable pressure surface 120..1100 m over the station.
             * Skip all pressure surfaces in the model's underground. */
            if (r->gradient[h] != VU_INVALID || levels[i] * 10 >= pressure ||
                rise < 1200 || rise > 11000)
                continue;
            int upper = vu_refractivity(levels[i] * 10, temp, humidity);
            if (upper < 0)
                return 0;
            int diff = (upper - surface) * 10;
            int g = (diff + (diff < 0 ? -rise / 2 : rise / 2)) / rise;
            if (g < -2000 || g > 2000)
                return 0;
            r->gradient[h] = (int16_t)g;
            usable++;
        }
        if ((*p || h + 1 < VU_HOURS) && !eol(&p))
            return 0;
    }
    return usable && !*p;
}

int vu_decode(const char *text, int len, int kind, uint32_t now, struct vu_ref *ref)
{
    if (!ref || !text || len < 0 || len > 6144 || text[len] || (int)strlen(text) != len ||
        !now || (kind != VU_SPOTS && kind != VU_PROFILE))
        return 0;
    struct vu_ref r = *ref;
    if (!(kind == VU_SPOTS ? reports(text, now, &r) : profile(text, now, &r)))
        return 0;
    vu_seal(&r);
    if (!vu_valid(&r))
        return 0;
    *ref = r;
    return 1;
}
