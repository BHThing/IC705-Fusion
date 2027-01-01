#ifndef VU_DATA_H
#define VU_DATA_H
#include "vu_ref.h"
#define VU_WSPR_HOST "db1.wspr.live"
#define VU_METEO_HOST "api.open-meteo.com"
/* All fields in the request are constants except validated coordinates
 * selected on the radio. Return byte count, -1 if invalid/short. */
int vu_request(char *dst, int cap, int kind, struct vu_site site);
/* NUL-terminated body, length excludes terminator. On any failure leave
 * the caller's VUPROP entry untouched. */
int vu_decode(const char *text, int len, int kind, uint32_t now, struct vu_ref *ref);
/* ITU-R P.453-14, N times 1000. Inputs are tenths of hPa, C and RH %. */
int vu_refractivity(int p10, int t10, int rh10);
#endif
