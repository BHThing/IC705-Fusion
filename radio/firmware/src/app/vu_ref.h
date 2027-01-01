/* VHF/UHF guidance and supplementary 160/60 m observations. A WSPR path is evidence of reception on its own
 * band. A local weather profile can at most suggest tropospheric bending. */
#ifndef VU_REF_H
#define VU_REF_H
#include "hf_ref.h"

#define VU_MAGIC 0x33555653u           /* SVU3: independent counts and times per source */
#define VU_HOURS 6
#define VU_WSPR_TTL 1800u              /* do not call a cached query live */
#define VU_INTERVAL 900u
#define VU_PSK_LIMIT 512               /* a request for 500 can yield 501 */
#define VU_INVALID 32767
enum { VU_6M, VU_2M, VU_70CM, VU_160M, VU_60M, VU_COUNT };
enum { VU_NONE, VU_WSPR, VU_TROPO, VU_PSK };
enum { VU_SPOTS, VU_PROFILE, VU_DIGITAL, VU_QUERIES };

struct vu_site { int16_t lat, lon; };   /* tenths of a degree, no identifiers */
struct vu_reports {
    /* Most recent DX report if any, otherwise most recent local report. */
    uint32_t last, spots, pairs, far;
    uint16_t km, receivers;           /* distinct receiving callsigns on DX paths */
};
struct vu_ref {
    uint32_t magic;
    struct vu_site site;
    uint32_t asked[2];                 /* WSPR, weather profile */
    uint32_t observed;                 /* WSPR query time, even if empty */
    struct vu_reports band[VU_COUNT];
    uint32_t start;                    /* first forecast hour, UTC */
    int16_t gradient[VU_HOURS];         /* N/km, lowest resolved near-surface layer */
    uint32_t psk_asked, psk_observed;   /* query clock independent from WSPR */
    struct vu_reports psk[2];          /* 2 m and 70 cm, never added to WSPR */
    uint32_t crc;
};
void vu_seal(struct vu_ref *p);
int vu_upgrade(struct vu_ref *p, const uint32_t legacy[35]);
int vu_valid(const struct vu_ref *p);
int vu_band(uint32_t hz);
int vu_site_of(int fix, int32_t lat, int32_t lon, const char *grid, struct vu_site *out);
int vu_near(struct vu_site a, struct vu_site b);
int vu_age_ok(const struct vu_ref *p, uint32_t now);
int vu_psk_age_ok(const struct vu_ref *p, uint32_t now);
int vu_max_km(int band);
int vu_dx_km(int band);
/* Select one actual sample per row. Do not mix the strength, displayed
 * counts or timestamps of two independent feeds. */
const struct vu_reports *vu_best(const struct vu_ref *p, uint32_t now, int band, int *source);
int vu_hour(const struct vu_ref *p, uint32_t now);
int vu_grade(const struct vu_ref *p, uint32_t now, int band, int *source);
int vu_get(struct vu_ref *out);
void vu_publish(const struct vu_ref *p);
int vu_card_state(void);
#endif
