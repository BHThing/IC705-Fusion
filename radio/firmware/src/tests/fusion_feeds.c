/* Host bridge for offline fixtures and opt-in replay of public data.
 * Only the transport is substituted. The GET builders, feed parsers
 * and on-card records belong to WEATHER.BIN. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hf_fetch.h"
#include "vu_data.h"
#include "shackbox_weather.h"

static char data[262145], body[HF_BODY_MAX + 1];
static struct vu_psk sample;
static int psk;
static int kept;
static void block(void *ctx, const uint8_t *p, int n)
{
    (void)ctx;
    if (psk) {
        assert(vu_psk_feed(&sample, p, n));
        return;
    }
    assert(n >= 0 && n <= HF_BODY_MAX - kept);
    memcpy(body + kept, p, n);
    kept += n;
    body[kept] = 0;
}

static int read_http(const char *file)
{
    FILE *f = fopen(file, "rb");
    assert(f);
    int n = (int)fread(data, 1, sizeof data, f);
    assert(n > 0 && n < (int)sizeof data && feof(f) && !ferror(f));
    fclose(f);
    return n;
}

static void read_body(const char *file)
{
    struct wl_http h;
    int n = read_http(file);
    wl_http_begin(&h);
    kept = 0;
    body[0] = 0;
    for (int i = 0; i < n; i += 29) {
        int count = n-i > 29 ? 29 : n-i;
        assert(wl_http_feed(&h, (const uint8_t *)data+i, count, block, NULL) != WLH_ERROR);
    }
    assert(!wl_http_end(&h));
}

static void put(const char *file, const void *p, size_t n)
{
    FILE *f = fopen(file, "wb");
    assert(f && fwrite(p, 1, n, f) == n && !fclose(f));
}

static void url(char *req, const char *host)
{
    assert(!strncmp(req, "GET /", 5));
    char *end = strchr(req + 4, ' ');
    assert(end && strstr(end, "\r\nHost: ") && strstr(end, host));
    *end = 0;
    printf("https://%s%s\n", host, req + 4);
}

int main(int argc, char **argv)
{
    assert(argc == 7);
    int lat = atoi(argv[1]), lon = atoi(argv[2]);
    struct vu_site site = {(int16_t)atoi(argv[3]), (int16_t)atoi(argv[4])};
    uint32_t now = (uint32_t)strtoul(argv[5], NULL, 10);
    char request[1350], host[120], path[560];
    uint32_t n = sbx_wx_work_size();
    void *state = calloc(1, n);
    assert(state && !sbx_wx_work_init(state, n));
    sbx_wx_set_position_in(state, 1, lat, lon, "");
    sbx_wx_set_net_in(state, 1, 1);
    assert(sbx_wx_next_in(state, now, 1, path, sizeof path) == SBX_WX_RES_WORLD);
    if (!strcmp(argv[6], "urls")) {
        int count = sbx_wx_request_in(state, host, sizeof host, (uint8_t *)request, sizeof request - 1);
        assert(count > 0 && count < (int)sizeof request);
        request[count] = 0;
        url(request, host);
        assert(vu_request(request, sizeof request, VU_SPOTS, site) > 0);
        url(request, VU_WSPR_HOST);
        assert(vu_request(request, sizeof request, VU_PROFILE, site) > 0);
        url(request, VU_METEO_HOST);
        assert(vu_request(request, sizeof request, VU_DIGITAL, site) > 0);
        url(request, VU_PSK_HOST);
    } else {
        struct hf_ref h = {0};
        struct vu_ref v = {.site = site, .asked = {now, now}};
        struct sbx_wx_status st = {0};
        uint8_t record[3164];
        read_body("hf.http");
        assert(hf_xml(body, kept, now, &h) && hf_valid(&h));
        read_body("spots.http");
        assert(vu_decode(body, kept, VU_SPOTS, now, &v));
        read_body("profile.http");
        assert(vu_decode(body, kept, VU_PROFILE, now, &v) && vu_valid(&v));
        v.psk_asked = now;
        vu_psk_begin(&sample, site, now);
        psk = 1;
        read_body("psk.http");
        psk = 0;
        assert(vu_psk_finish(&sample, now, &v) && vu_valid(&v));
        int size = read_http("weather.http");
        uint32_t cap = sbx_wx_fetch_buf_size();
        uint8_t *buf = malloc(cap);
        assert(buf);
        for (int i = 0; i < size; i += 43) {
            uint32_t count = (uint32_t)(size-i > 43 ? 43 : size-i);
            int k = sbx_wx_feed_in(state, (uint8_t *)data+i, count, buf, cap);
            assert(k == SBX_WX_FEED_MORE || (k == SBX_WX_FEED_DONE && i+count == (unsigned)size));
        }
        assert(sbx_wx_finish_in(state, now, SBX_WX_END_CLOSED, buf, cap) == SBX_WX_DONE_OK);
        free(buf);
        assert(!sbx_wx_status_in(state, now, &st) && st.have_current && st.source == 1);
        assert(st.hours == 12 && st.periods == 4);
        assert(sbx_wx_cache_save_in(state, record, sizeof record) == (int)sizeof record);
        put("HFPROP.BIN", &h, sizeof h);
        put("VUPROP.BIN", &v, sizeof v);
        put("WEATHER.BIN", record, sizeof record);
        printf("SFI %u, SSN %u, A %u, K %u. Open-Meteo: %d days, %d hours. Gradient %d N/km.\n",
              h.sfi, h.spots, h.a, h.k, st.periods, st.hours, v.gradient[0]);
        for (int i = 0; i < VU_COUNT; ++i)
            printf("%u reports, %u links, %u DX, max %u km\n", v.band[i].spots,
                   v.band[i].pairs, v.band[i].far, v.band[i].km);
    }
    sbx_wx_work_done(state);
    free(state);
    return 0;
}
