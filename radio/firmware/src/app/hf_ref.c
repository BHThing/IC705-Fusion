#include "hf_ref.h"
#include "lib.h"
#include "maiden.h"
#include "sun.h"
#include "timeset.h"

_Static_assert(sizeof(struct hf_ref) == 36, "HFPROP.BIN layout");

void hf_seal(struct hf_ref *p)
{
    p->magic = HF_MAGIC;
    p->reserved = 0;
    p->crc = crc32(p, sizeof *p - sizeof p->crc);
}

int hf_valid(const struct hf_ref *p)
{
    if (!p || p->magic != HF_MAGIC || p->reserved ||
        p->crc != crc32(p, sizeof *p - sizeof p->crc) ||
        p->asked < 1577836800u || p->asked >= 4102444800u)
        return 0;
    if (!p->updated)
        return 1;                       /* a request, no usable report yet */
    if (p->updated < 1577836800u || p->updated > p->asked + 300u ||
        p->sfi < 40 || p->sfi > 999 || p->spots > 999 || p->a > 999 || p->k > 9)
        return 0;
    for (int d = 0; d < 2; d++)
        for (int i = 0; i < HF_GROUPS; i++)
            if (!p->level[d][i] || p->level[d][i] > HF_GOOD)
                return 0;
    return 1;
}

int hf_fresh(const struct hf_ref *p, uint32_t now)
{
    return now && p->updated && p->updated <= now + 300u &&
           (now <= p->updated || now - p->updated < HF_EXPIRES);
}

int hf_due(const struct hf_ref *p, uint32_t now)
{
    return now >= 1577836800u && now < 4102444800u &&
           (!p->asked || p->asked > now + 300u || (now >= p->asked && now - p->asked >= HF_INTERVAL));
}

/* Deliberately omit 160 m, 60 m, general coverage, VHF and UHF.
 * A range in the feed denotes a pair of amateur bands, not all the
 * frequencies in between. This lookup never influences TX permissions. */
int hf_group(uint32_t hz)
{
    static const struct { uint32_t lo, hi; } range[] = {
        { 3500000, 4000000 }, { 7000000, 7300000 },
        { 10100000, 10150000 }, { 14000000, 14350000 },
        { 18068000, 18168000 }, { 21000000, 21450000 },
        { 24890000, 24990000 }, { 28000000, 29700000 },
    };
    for (int i = 0; i < 8; i++)
        if (range[i].lo <= hz && hz <= range[i].hi)
            return i / 2;
    return -1;
}

uint32_t hf_colour(int level)
{
    static const uint32_t rgb[] = { 0x778698, 0xFF6866, 0xFFC541, 0x40DC98 };
    return rgb[level < 0 || level > HF_GOOD ? 0 : level];
}

int hf_period(uint32_t utc, int fix, int32_t lat, int32_t lon, const char *grid)
{
    struct timeset_tm t;
    struct sun_pos sun;
    if (!utc)
        return -1;
    if (!fix || lat < -90000000 || lat > 90000000 || lon < -180000000 || lon > 180000000) {
        if (!grid || maiden_pos(grid, &lat, &lon))
            return -1;
    }
    timeset_civil(utc, &t);
    if (sun_subsolar(t.year, t.month, t.day, (int32_t)(utc % 86400u), &sun))
        return -1;
    return sun_sin_elev(&sun, lat, lon) < 0 ? HF_NIGHT : HF_DAY;
}
