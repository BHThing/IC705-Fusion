/* A bounded reader for the solarxml.php report, not a general XML reader.
 * Accept one report with all eight cells, never treat missing data as Poor.
 * Times are the source's GMT times. No markup is rendered or dereferenced. */
#include "hf_fetch.h"
#include "lib.h"
#include "timeset.h"

static const char *find(const char *s, const char *word)
{
    unsigned n = strlen(word);
    for (; *s; s++)
        if (*s == *word && !strncmp(s, word, n))
            return s;
    return 0;
}

static int blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int value(const char *s, const char *tag, const char *end, char *out, int room)
{
    const char *a = find(s, tag), *b;
    if (!a)
        return 0;
    a += strlen(tag);
    if (find(a, tag))
        return 0;
    while (blank(*a))
        a++;
    b = strchr(a, '<');
    if (!b || strncmp(b, end, strlen(end)))
        return 0;
    while (b > a && blank(b[-1]))
        b--;
    if (a == b || b - a >= room)
        return 0;
    memcpy(out, a, (unsigned)(b - a));
    out[b - a] = 0;
    return 1;
}

static int number(const char *s, int n)
{
    int v = 0;
    if (n <= 0 || n > 4)
        return -1;
    for (int i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = 10 * v + s[i] - '0';
    }
    return v;
}

static uint32_t stamp(const char *s)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int n = (int)strlen(s) - 18;        /* d[d] Mon yyyy hhmm GMT */
    int m, d;
    if (n < 1 || n > 2 || (d = number(s, n)) < 1)
        return 0;
    s += n;
    if (s[0] != ' ' || s[4] != ' ' || s[9] != ' ' || strcmp(s + 14, " GMT"))
        return 0;
    for (m = 0; m < 12 && strncmp(s + 1, months + m * 3, 3); m++)
        ;
    return timeset_unix_of(number(s + 5, 4), m + 1, d, number(s + 10, 2), number(s + 12, 2), 0);
}

int hf_xml(const char *text, int len, uint32_t now, struct hf_ref *out)
{
    static const char *const groups[] = { "80m-40m", "30m-20m", "17m-15m", "12m-10m" };
    static const char *const fields[] = { "solarflux", "sunspots", "aindex", "kindex" };
    struct hf_ref p = { .asked = now };
    uint16_t *val[] = { &p.sfi, &p.spots, &p.a, &p.k };
    char word[32], tag[52], end[24];
    if (!text || !out || len < 100 || len > HF_BODY_MAX || text[len] || (int)strlen(text) != len ||
        !find(text, "<solardata>") || !find(text, "</solardata>") || !find(text, "</solar>") ||
        find(text, "<!") || !find(text, "N0NBH</source>") ||
        !value(text, "<updated>", "</updated>", word, sizeof word) ||
        !(p.updated = stamp(word)))
        return 0;
    for (int i = 0; i < 4; i++) {
        format(tag, sizeof tag, "<%s>", fields[i]);
        format(end, sizeof end, "</%s>", fields[i]);
        if (!value(text, tag, end, word, sizeof word))
            return 0;
        int n = number(word, (int)strlen(word));
        if (n < 0)
            return 0;
        *val[i] = (uint16_t)n;
    }
    const char *start = find(text, "<calculatedconditions>");
    const char *stop = start ? find(start, "</calculatedconditions>") : 0;
    if (!stop)
        return 0;
    for (int d = 0; d < 2; d++) {
        for (int i = 0; i < HF_GROUPS; i++) {
            format(tag, sizeof tag, "<band name=\"%s\" time=\"%s\">", groups[i], d ? "night" : "day");
            if (!value(start, tag, "</band>", word, sizeof word) || find(start, tag) >= stop)
                return 0;
            p.level[d][i] = !strcmp(word, "Good") ? HF_GOOD : !strcmp(word, "Fair") ? HF_FAIR :
                            !strcmp(word, "Poor") ? HF_POOR : HF_UNKNOWN;
        }
    }
    hf_seal(&p);
    if (!hf_valid(&p) || !hf_fresh(&p, now))
        return 0;
    *out = p;
    return 1;
}
