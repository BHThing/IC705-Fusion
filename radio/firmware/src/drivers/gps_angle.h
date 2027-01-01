/* Strict RMC position fields. No floating point, no locale and no
 * accidental conversion of malformed minutes into a valid location. */
#ifndef GPS_ANGLE_H
#define GPS_ANGLE_H
#include <stdint.h>

static inline int gps_angle_e6(const char *s, const char *side, int lon, int32_t *out)
{
    if (!s || !side || !side[0] || side[1] || !out)
        return 0;
    int neg = side[0] == (lon ? 'W' : 'S');
    if (!neg && side[0] != (lon ? 'E' : 'N'))
        return 0;
    unsigned deg = 0, m = 0, frac = 0, step = 100000;
    int nonzero = 0;
    for (int i = 0; i < (lon ? 3 : 2); ++i) {
        if (*s < '0' || *s > '9')
            return 0;
        deg = 10 * deg + (*s++ - '0');
    }
    for (int i = 0; i < 2; ++i) {
        if (*s < '0' || *s > '9')
            return 0;
        m = 10 * m + (*s++ - '0');
    }
    if (*s == '.') {
        if (!*++s)
            return 0;
        while (*s >= '0' && *s <= '9') {
            nonzero |= *s != '0';
            frac += step * (*s++ - '0');
            step /= 10;
        }
    }
    unsigned max = lon ? 180 : 90;
    if (*s || m >= 60 || deg > max || (deg == max && (m || nonzero)))
        return 0;
    /* Truncate as in the original receiver's integer conversion. */
    int32_t result = (int32_t)(deg * 1000000u + (m * 1000000u + frac) / 60u);
    *out = neg ? -result : result;
    return 1;
}
#endif
