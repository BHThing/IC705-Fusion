/* Receive-only V/U sample. See https://pskreporter.info/pskdev.html.
 * Fixed public frequency/time filter. Location and radio call do not appear
 * in that request. Only aggregates can reach the SD card or the display. */
#include "vu_psk.h"
#include "maiden.h"
#include "lib.h"

static int space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c-'a'+'A' : c;
}

static int digit(int c)
{
    return c >= '0' && c <= '9';
}

static int letter(int c)
{
    return c >= 'A' && c <= 'Z';
}

static int number(const char *p, uint32_t *value)
{
    uint32_t v = 0;
    for (int i = 0; p[i]; ++i) {
        if (i >= 10 || !digit(p[i]) || v > (UINT32_MAX - (uint32_t)(p[i]-'0')) / 10u)
            return 0;
        v = 10u*v + (uint32_t)(p[i]-'0');
    }
    *value = v;
    return v != 0;
}

static int call(char out[17], const char *p)
{
    int letters = 0, digits = 0, n = 0;
    for (; p[n]; ++n) {
        int c = upper(p[n]);
        if (n >= 16 || (!letter(c) && !digit(c) && c != '/' && c != '-'))
            return 0;
        letters |= letter(c);
        digits |= digit(c);
        out[n] = (char)c;
    }
    out[n] = 0;
    return n >= 3 && letters && digits;
}

/* Subsquare precision is adequate for a 300 km neighbourhood. Validate
 * the extended locator but use only its first six characters. */
static int centre(const char *g, int32_t *lat, int32_t *lon)
{
    char grid[7] = {0};
    unsigned n = strlen(g);
    if ((n != 4 && n != 6 && n != 8 && n != 10) ||
        (n >= 8 && (!digit(g[6]) || !digit(g[7]))) ||
        (n == 10 && (upper(g[8]) < 'A' || upper(g[8]) > 'X' ||
                     upper(g[9]) < 'A' || upper(g[9]) > 'X')))
        return 0;
    memcpy(grid, g, n == 4 ? 4 : 6);
    return maiden_pos(grid, lat, lon) == 0;
}

enum { SENDER_CALL, RECEIVER_CALL, FROM, TO, FREQ, UTC, FIELDS };
static const char *const names[FIELDS] = {
    "senderCallsign", "receiverCallsign", "senderLocator", "receiverLocator", "frequency", "flowStartSeconds"
};

/* One row with missing, inaccurate or irrelevant fields does not destroy
 * a well-formed response. Counts are reception reports, not transmissions.
 * A repeated pair can move up to DX once. A second sender heard by the
 * same receiver cannot upgrade the band to green. */
static void add(struct vu_psk *s, const char *const a[])
{
    uint32_t hz, t;
    int32_t lat1, lon1, lat2, lon2;
    struct vu_pair row = {0};
    for (int i = 0; i < FIELDS; ++i)
        if (!a[i])
            return;
    if (!number(a[FREQ], &hz) || !number(a[UTC], &t) ||
        t > s->now + 300u || t < s->now - 7200u)
        return;
    int band = hz >= 144000000u && hz < 148000000u ? VU_2M :
               hz >= 430000000u && hz < 440000000u ? VU_70CM : -1;
    if (band < 0 || !call(row.sender, a[SENDER_CALL]) || !call(row.receiver, a[RECEIVER_CALL]) ||
        !strcmp(row.sender, row.receiver) || !centre(a[FROM], &lat1, &lon1) ||
        !centre(a[TO], &lat2, &lon2))
        return;
    int32_t lat = s->site.lat * 100000, lon = s->site.lon * 100000;
    if (maiden_geo_km(lat,lon,lat1,lon1) > 300u && maiden_geo_km(lat,lon,lat2,lon2) > 300u)
        return;
    uint32_t km = maiden_geo_km(lat1,lon1,lat2,lon2);
    if (!km || km > (uint32_t)vu_max_km(band))
        return;
    struct vu_reports *b = &s->reports[band - VU_2M];
    row.band = (uint8_t)band;
    row.dx = km >= (uint32_t)vu_dx_km(band);
    ++b->spots;
    if (km > b->km)
        b->km = (uint16_t)km;
    if ((row.dx && !b->far) || ((row.dx || !b->far) && t > b->last))
        b->last = t;
    struct vu_pair *pair = 0;
    int seen = 0;
    for (int i = 0; i < s->pairs; ++i) {
        struct vu_pair *p = &s->seen[i];
        if (p->band != row.band || strcmp(p->receiver, row.receiver))
            continue;
        seen |= p->dx;
        if (!strcmp(p->sender, row.sender))
            pair = p;
    }
    if (row.dx && (!pair || !pair->dx)) {
        ++b->far;
        if (!seen)
            ++b->receivers;
    }
    if (pair)
        pair->dx |= row.dx;
    else {
        /* count was bounded before the call, at most one pair per row. */
        s->seen[s->pairs++] = row;
        ++b->pairs;
    }
}

static char *skip(char *p)
{
    while (space(*p))
        ++p;
    return p;
}

static int namechar(int c)
{
    return letter(upper(c)) || digit(c) || c == '_' || c == '-' || c == ':' || c == '.';
}

/* Only the flat PSK response grammar. No DTD, external entities, nested
 * XML, script callbacks or XML text nodes. Preserve the previous record
 * on truncation or an unexpected envelope (including error responses). */
static int tag(struct vu_psk *s)
{
    char *p = s->tag;
    char *end = p + s->used;
    while (end > p && space(end[-1]))
        --end;
    *end = 0;
    if (s->state == 0) {
        if (!s->declaration && !strncmp(p, "?xml ", 5) && end[-1] == '?') {
            s->declaration = 1;
            return 1;
        }
        if (!strcmp(p, "receptionReports") || !strcmp(p, "receptionReports/") ||
            !strcmp(p, "receptionReports /")) {
            s->state = end[-1] == '/' ? 2 : 1;
            return 1;
        }
        return 0;
    }
    if (s->state != 1)
        return 0;
    if (!strcmp(p, "/receptionReports")) {
        s->state = 2;
        return 1;
    }
    if (end == p || end[-1] != '/')
        return 0;
    *--end = 0;
    char *kind = p;
    while (namechar(*p))
        ++p;
    if (!space(*p))
        return 0;
    *p++ = 0;
    int report = !strcmp(kind, "receptionReport");
    if (!report && strcmp(kind, "lastSequenceNumber") && strcmp(kind, "maxFlowStartSeconds"))
        return 0;
    const char *attrs[FIELDS] = {0};
    for (p = skip(p); *p; p = skip(p)) {
        char *key = p;
        while (namechar(*p))
            ++p;
        if (p == key || *skip(p) != '=')
            return 0;
        char *q = skip(p) + 1;
        *p = 0;
        p = skip(q);
        if (*p != '"' && *p != '\'')
            return 0;
        char quote = *p++;
        char *value = p;
        while (*p && *p != quote)
            ++p;
        if (!*p || (p[1] && !space(p[1])))
            return 0;
        *p++ = 0;
        for (int i = 0; i < FIELDS; ++i) {
            if (strcmp(key, names[i]))
                continue;
            if (attrs[i])
                return 0;
            attrs[i] = value;
        }
    }
    if (report) {
        if (++s->count > VU_PSK_LIMIT)
            return 0;
        add(s, attrs);
    }
    return 1;
}

void vu_psk_begin(struct vu_psk *s, struct vu_site site, uint32_t now)
{
    memset(s, 0, sizeof *s);
    s->site = site;
    s->now = now;
    if (now < 1577836800u || now >= 4102444800u || site.lat < -900 || site.lat > 900 ||
        site.lon < -1800 || site.lon > 1800)
        s->state = -1;
}

int vu_psk_feed(struct vu_psk *s, const uint8_t *p, int n)
{
    if (s->state < 0 || !p || n < 0 || n > VU_PSK_BYTES - s->bytes)
        goto bad;
    s->bytes += n;
    for (; n; ++p, --n) {
        unsigned char c = *p;
        if (!s->reading) {
            if (space(c))
                continue;
            if (c != '<' || s->state == 2)
                goto bad;
            s->reading = 1;
            s->used = 0;
        } else if (c == '>' && !s->quote) {
            if (!tag(s))
                goto bad;
            s->reading = 0;
        } else {
            if (c == '<' || (c < 32 && !space(c)) || s->used >= (int)sizeof s->tag - 1)
                goto bad;
            if (!s->quote && (c == '\'' || c == '"'))
                s->quote = c;
            else if (c == s->quote)
                s->quote = 0;
            s->tag[s->used++] = (char)c;
        }
    }
    return 1;
bad:
    s->state = -1;
    return 0;
}

int vu_psk_finish(struct vu_psk *s, uint32_t now, struct vu_ref *r)
{
    if (s->state != 2 || s->reading || now < s->now || now-s->now > 90u ||
        s->now != r->psk_asked || s->site.lat != r->site.lat || s->site.lon != r->site.lon)
        return 0;
    struct vu_ref next = *r;
    memcpy(next.psk, s->reports, sizeof next.psk);
    next.psk_observed = now;
    vu_seal(&next);
    if (!vu_valid(&next))
        return 0;
    *r = next;
    return 1;
}
