/* Host-only test. Real planner, request encoder, HTTP and feed readers,
 * production FAT code and cache records. No external network required. */
#include <stdio.h>
extern char *strstr(const char *, const char *); /* lib.h uses 32-bit sizes */
#include <stdlib.h>
#include <unistd.h>
#include "rtos.h"
#include "host.h"
#include "tcp_stream.h"
#include "hf_fetch.h"
#include "vu_data.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"

#define NOW 1798427400u /* 2026-12-28 03:10 UTC */
static const struct vu_site here = {400,1160};
static uint8_t card[16 << 20];
static struct hf_fetch f;
static struct {
    int checked, opens, closes, fail, n, len, pos, step;
    char sent[1500], host[80], in[17000];
    enum tcp_stream_state state;
} net;

int card_open(void) { return !ic705_dir; }
static void make_card(void)
{
    char dir[] = "prop-XXXXXX";
    char cmd[150], path[80];
    if (!mkdtemp(dir))
        exit(1);
    snprintf(path, sizeof path, "%s/sd.img", dir);
    snprintf(cmd, sizeof cmd, "mkfs.vfat -C -F 16 %s 16384 >/dev/null", path);
    if (system(cmd))
        exit(1);
    FILE *fp = fopen(path, "rb");
    if (!fp)
        exit(1);
    CHECK_EQ(fread(card, 1, sizeof card, fp), sizeof card);
    fclose(fp);
    unlink(path);
    rmdir(dir);
    host_card(card, sizeof card);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, 0x5B87, 0, &ic705_dir), 0);
    CHECK_EQ(sdp_start(), 0);
    hf_card_load();
}

int tcp_stream_open(const char *h, uint16_t port, int sec, uint32_t utc)
{
    CHECK_EQ(sec, TCP_STREAM_TLS);
    CHECK_EQ(port, 443);
    CHECK(utc);
    CHECK_EQ(net.state, TCPS_IDLE);
    ++net.opens;
    net.pos = net.n = 0;
    net.sent[0] = 0;
    snprintf(net.host, sizeof net.host, "%s", h);
    net.state = TCPS_OPENING;
    return 0;
}
int tcp_stream_checked(void) { return net.checked; }
enum tcp_stream_state tcp_stream_state(int *err) { return net.state; }
int tcp_stream_write(const uint8_t *p, int n)
{
    if (net.fail)
        return -1;
    if (n > net.step)
        n = net.step;
    if (net.n + n >= (int)sizeof net.sent)
        return -1;
    memcpy(net.sent + net.n, p, n);
    net.n += n;
    net.sent[net.n] = 0;
    return n;
}
int tcp_stream_read(uint8_t *p, int n)
{
    if (net.pos == net.len) {
        net.state = TCPS_CLOSED;
        return 0;
    }
    if (n > net.step)
        n = net.step;
    if (n > net.len - net.pos)
        n = net.len - net.pos;
    memcpy(p, net.in + net.pos, n);
    net.pos += n;
    return n;
}
void tcp_stream_close(void)
{
    ++net.closes;
    net.state = TCPS_IDLE;
}

/* Synthetic values in the feed's public XML format. */
static const char xml[] =
 "<solar>\r\n<solardata>\n<source url=\"http://www.hamqsl.com/solar.html\">N0NBH</source>\n"
 "<updated> 28 Dec 2026 0304 GMT</updated><solarflux>103</solarflux><aindex> 5</aindex>"
 "<kindex> 1</kindex><sunspots>61</sunspots><calculatedconditions>\r\n"
 "<band name=\"80m-40m\" time=\"day\">Fair</band>\n<band name=\"30m-20m\" time=\"day\">Good</band>"
 "<band name=\"17m-15m\" time=\"day\">Fair</band><band name=\"12m-10m\" time=\"day\">Poor</band>\n"
 "<band name=\"80m-40m\" time=\"night\">Good</band><band name=\"30m-20m\" time=\"night\">Good</band>"
 "<band name=\"17m-15m\" time=\"night\">Fair</band><band name=\"12m-10m\" time=\"night\">Poor</band>"
 "</calculatedconditions></solardata></solar>\n";
static const char tsv[] = "144\t31\t7\t1\t371\t1798427200\t1\n50\t15\t5\t2\t1290\t1798426800\t2\n";
static char csv[6000];
static int profile(void)
{
    static const int hpa[] = {1000,975,950,925,900,850,800,750,700,600,550,500,450};
    int n = snprintf(csv, sizeof csv,
                  "latitude,longitude,elevation,utc_offset_seconds,timezone,timezone_abbreviation\n"
                  "39.964848000002,116.019554001,310.0,0,GMT,GMT\n\n"
                  "time,temperature_2m (°C),relative_humidity_2m (%%),surface_pressure (hPa)");
    for (int i = 0; i < 13; i++)
        n += snprintf(csv + n, sizeof csv - n, ",temperature_%dhPa (°C),relative_humidity_%dhPa (%%),"
                      "geopotential_height_%dhPa (m)", hpa[i], hpa[i], hpa[i]);
    for (int i = 0; i < 6; i++) {
        n += snprintf(csv+n, sizeof csv-n, "\n%u,-0.7,30,988.3,0.1,30,211.00,-1.4,30,412.98,-2.9,30,619.00",
                      NOW - 600 + 3600*i);
        for (int j = 0; j < 10; j++)
            n += snprintf(csv+n, sizeof csv-n, ",-6.0,40,%d.00", 840 + j * 500);
    }
    CHECK(n < (int)sizeof csv);
    return n;
}

static void solar_rules(void)
{
    struct hf_ref a = {0}, b;
    char s[sizeof xml + 300];
    int n = sizeof xml - 1;
    CHECK(!hf_due(&a, 0));
    CHECK(hf_due(&a, NOW));
    CHECK(hf_xml(xml,n,NOW,&a));
    CHECK_EQ(a.sfi, 103);
    CHECK_EQ(a.spots, 61);
    CHECK_EQ(a.k, 1);
    CHECK_EQ(a.a, 5);
    CHECK_EQ(a.updated, NOW - 360);
    CHECK_EQ(a.level[HF_DAY][0], HF_FAIR);
    CHECK_EQ(a.level[HF_NIGHT][0], HF_GOOD);
    CHECK_EQ(a.level[HF_DAY][3], HF_POOR);
    CHECK(hf_valid(&a));
    CHECK(!hf_due(&a, NOW + 3599));
    CHECK(hf_due(&a, NOW + 3600));
    CHECK(!hf_fresh(&a, a.updated - 301));
    CHECK(hf_fresh(&a, a.updated + 10799));
    CHECK(!hf_fresh(&a, a.updated + 10800));
    CHECK(!hf_fresh(&a, 0));
    CHECK(!hf_xml(xml, n, NOW - 661, &a));
    CHECK(!hf_xml(xml, n, NOW + 10800, &a));
    b = a;
    for (int i = 0; i < n-1; i++) {
        memcpy(s,xml,i);
        s[i] = 0;
        CHECK(!hf_xml(s,i,NOW,&a));
    }
    CHECK_EQ(memcmp(&a, &b, sizeof a), 0);
    const char *fields[] = {"Dec", "N0NBH", "0304", "103", "GMT", "Good", "night", "80m", "solarflux", "kindex"};
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        memcpy(s,xml,sizeof xml);
        *strstr(s,fields[i]) = '?';
        CHECK(!hf_xml(s,n,NOW,&a));
    }
    int z = snprintf(s,sizeof s,"%s<sunspots>1</sunspots>",xml);
    CHECK(!hf_xml(s,z,NOW,&a));
    s[81] = 0;
    CHECK(!hf_xml(s,z,NOW,&a));
    for (unsigned i = 0; i < sizeof b; i++) {
        b = a;
        ((uint8_t *)&b)[i] ^= 0x10;
        CHECK(!hf_valid(&b));
    }
    CHECK_EQ(hf_period(NOW, 1, 40000000, 116000000, ""), HF_DAY);
    CHECK_EQ(hf_period(NOW + 43200, 1, 40000000, 116000000, ""), HF_NIGHT);
    CHECK_EQ(hf_period(NOW, 0, 0, 0, "ON80aa"), HF_DAY);
    CHECK_EQ(hf_period(NOW, 0, 0, 0, ""), -1);
    CHECK_EQ(hf_period(0, 1, 0, 0, ""), -1);
    uint32_t hz[] = {3500000,7100000,10100000,14230000,18100000,21200000,24910000,29700000};
    for (int i = 0; i < 8; i++)
        CHECK_EQ(hf_group(hz[i]), i / 2);
    uint32_t no[] = {0, 1800000, 5300000, 7500000, 10000000, 50000000, 144000000, 432000000};
    for (int i = 0; i < 8; i++)
        CHECK_EQ(hf_group(no[i]), -1);
    CHECK_EQ(hf_colour(-1), hf_colour(HF_UNKNOWN));
    CHECK(hf_colour(HF_UNKNOWN) != hf_colour(HF_POOR));
}

static void vu_rules(void)
{
    char request[1350];
    struct vu_site site;
    struct vu_ref r = { .site = here, .asked = {NOW, NOW} }, b;
    int source;
    int len = profile();
    CHECK_EQ(vu_band(1799999), -1);
    CHECK_EQ(vu_band(1840000), VU_160M);
    CHECK_EQ(vu_band(2000000), VU_160M);
    CHECK_EQ(vu_band(5357000), VU_60M);
    CHECK_EQ(vu_band(5450001), -1);
    CHECK_EQ(vu_band(54000000), VU_6M);
    CHECK_EQ(vu_band(145500000), VU_2M);
    CHECK_EQ(vu_band(433000000), VU_70CM);
    CHECK_EQ(vu_band(409000000), -1);
    CHECK_EQ(vu_band(136000000), -1);
    CHECK_EQ(vu_band(30000000), -1);
    CHECK(vu_site_of(1, 40035555, 116049995, "", &site));
    CHECK_EQ(site.lat, 400);
    CHECK_EQ(site.lon, 1160);
    CHECK(vu_site_of(1, -50000, -5750000, "", &site));
    CHECK_EQ(site.lat,-1);
    CHECK_EQ(site.lon,-58);
    CHECK(!vu_site_of(0, 0, 0, "", &site));
    CHECK(!vu_site_of(1, 100000000, 0, "", &site));
    CHECK(vu_site_of(0, 0, 0, "ON80aa", &site));
    CHECK(vu_near(here,site));
    CHECK(!vu_near(here,(struct vu_site){403,1160}));
    CHECK(vu_near((struct vu_site){15,1799},(struct vu_site){15,-1799}));
    CHECK_EQ(vu_refractivity(10132,200,600), 329416);
    CHECK_EQ(vu_refractivity(10132,-801,600), -1);
    CHECK_EQ(vu_refractivity(10132,200,1001), -1);
    CHECK_EQ(vu_refractivity(10132,601,1000), -1);
    CHECK(vu_refractivity(11000,600,1000) > 0);
    CHECK(vu_refractivity(2500,-800,0) > 0);
    for (int feed = 0; feed < 2; feed++) {
        int n = vu_request(request,sizeof request,feed,(struct vu_site){-885,-1798});
        CHECK(n > 350 && n < 1350);
        CHECK_EQ(n,(int)strlen(request));
        CHECK(strstr(request,feed ? "latitude=-88.5&longitude=-179.8" : "%2C-180%2C-89%29"));
        CHECK(strstr(request,"\r\nConnection: close\r\n\r\n"));
        CHECK(!strstr(request,"ON80"));
        n = vu_request(request,sizeof request,feed,here);
        for (int i = 0; i <= n; i++)
            CHECK_EQ(vu_request(request,i,feed,here), -1);
        CHECK_EQ(vu_request(request,n+1,feed,here), n);
    }
    CHECK_EQ(vu_request(request,sizeof request,VU_PROFILE,(struct vu_site){911,0}),-1);
    CHECK_EQ(vu_request(request,sizeof request,3,here),-1);
    CHECK(vu_decode(tsv,strlen(tsv),VU_SPOTS,NOW,&r));
    CHECK(vu_valid(&r));
    CHECK_EQ(vu_grade(&r,NOW,VU_6M,&source),HF_GOOD);
    CHECK_EQ(source,VU_WSPR);
    CHECK_EQ(vu_grade(&r,NOW,VU_2M,&source),HF_FAIR);
    CHECK_EQ(source,VU_WSPR);
    CHECK_EQ(vu_grade(&r,NOW,VU_70CM,&source),HF_UNKNOWN);
    CHECK_EQ(source,VU_NONE);
    CHECK_EQ(vu_grade(&r,NOW + VU_WSPR_TTL,VU_6M,&source),HF_UNKNOWN);
    CHECK_EQ(vu_grade(&r,NOW-1,VU_6M,&source),HF_UNKNOWN);
    CHECK_EQ(vu_grade(&r,NOW,-1,&source),HF_UNKNOWN);
    b = r;
    const char extra[] = "1\t8\t3\t2\t2250\t1798427200\t2\n5\t6\t2\t1\t1500\t1798426800\t1\n";
    CHECK(vu_decode(extra, strlen(extra), VU_SPOTS, NOW, &b));
    CHECK_EQ(vu_grade(&b,NOW,VU_160M,&source),HF_GOOD);
    CHECK_EQ(source,VU_WSPR);
    CHECK_EQ(vu_grade(&b,NOW,VU_60M,&source),HF_FAIR);
    CHECK_EQ(source,VU_WSPR);
    CHECK_EQ(vu_grade(&b,NOW+VU_WSPR_TTL,VU_60M,&source),HF_UNKNOWN);
    b = r;
    const char *bad[] = {
        "50\t3\t1\t1\t500\t1798426800\t1\n50\t3\t1\t1\t500\t1798426800\t1",
        "432\t1\t3\t0\t10\t1798426800\t0", "432\t1\t1\t1\t250\t1798300800\t1",
        "144\t5\t3\t0\t301\t1798427200\t0", "432\t5\t1\t1\t199\t1798427200\t1",
        "50\t3\t2\t1\t499\t1798427200\t1", "50\t3\t2\t0\t500\t1798427200\t0",
        "144\t5\t3\t3\t2000\t4294967296\t2", "14\t4\t3\t0\t200\t1798426800\t0",
        "144\t5\t1\t2\t140\t1798426800\t2", "144\t5\t1\t0\t100000\t1798426800\t0",
        "144\t2\t1\t1\t380\t1798496800\t1","432\t5\t5\t2\t19353\t1798427200\t2",
        "144\t5\t5\t2\t3001\t1798427200\t2","50\t5\t5\t2\t12001\t1798427200\t1",
        "144\t3\t2\t2\t350\t1798427200\t0","144\t3\t2\t1\t350\t1798427200\t2",
        "144\t3\t2\t1\t350\t1798427200\t65536","not a local report","4294967295\t1", "50\t1"
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(!vu_decode(bad[i], strlen(bad[i]),VU_SPOTS,NOW,&r));
        CHECK_EQ(memcmp(&b,&r,sizeof r),0);
    }
    CHECK(vu_decode(csv,len,VU_PROFILE,NOW,&r));
    CHECK(vu_valid(&r));
    CHECK_EQ(r.start,NOW - 600);
    CHECK_EQ(vu_hour(&r,r.start-1),-1);
    CHECK_EQ(vu_hour(&r,r.start+21599),5);
    CHECK_EQ(vu_hour(&r,r.start+21600),-1);
    CHECK_EQ(vu_grade(&r,NOW,VU_70CM,&source),HF_FAIR);
    CHECK_EQ(source,VU_TROPO);
    CHECK_EQ(r.gradient[0], -32);
    b = r;
    char *missing = strstr(csv, "840.00");
    CHECK(missing != NULL);
    memcpy(missing, "NaN", 3);
    for (int i = 3; i <= len-(int)(missing-csv)-3; i++)
        missing[i] = missing[i+3];
    /* Use the restored table below for the other tests. */
    CHECK(vu_decode(csv,len-3,VU_PROFILE,NOW,&b) && b.gradient[0] == -32);
    len = profile();
    uint32_t legacy[35];
    memcpy(legacy, &r, 136);
    legacy[0] = 0x32555653u;
    legacy[34] = crc32(legacy,136);
    CHECK(vu_upgrade(&b,legacy) && vu_valid(&b));
    CHECK(!b.observed && !b.band[0].spots && !b.psk_observed && b.gradient[0] == -32);
    legacy[34] ^= 1;
    CHECK(!vu_upgrade(&b,legacy));
    CHECK_EQ(vu_grade(&r,NOW+3600,VU_160M,&source),HF_UNKNOWN);
    CHECK_EQ(vu_grade(&r,NOW+3600,VU_60M,&source),HF_UNKNOWN);
    CHECK_EQ(vu_grade(&r,NOW+3600,VU_6M,&source),HF_UNKNOWN);
    CHECK_EQ(vu_grade(&r,NOW+3600,VU_2M,&source),HF_FAIR);
    CHECK_EQ(source,VU_TROPO);
    b = r;
    for (unsigned i = 0; i < sizeof r; i++) {
        b = r;
        ((uint8_t *)&b)[i] ^= 0x04;
        CHECK(!vu_valid(&b));
    }
    b = r;
    b.site.lat += 4;
    CHECK(!vu_decode(csv,len,VU_PROFILE,NOW,&b));
    CHECK(!vu_decode(csv,len,VU_PROFILE,NOW+4000,&r));
    csv[22] = '?';
    CHECK(!vu_decode(csv,len,VU_PROFILE,NOW,&r));
    profile();
    CHECK(vu_decode("",0,VU_SPOTS,NOW,&r));
    CHECK_EQ(r.band[VU_6M].spots,0);
    r.gradient[0] = -157;
    CHECK_EQ(vu_grade(&r,NOW,VU_2M,&source),HF_GOOD);
    r.gradient[0] = 1;
    CHECK_EQ(vu_grade(&r,NOW,VU_70CM,&source),HF_POOR);
    r.gradient[0] = VU_INVALID;
    CHECK_EQ(vu_grade(&r,NOW,VU_70CM,&source),HF_UNKNOWN);
}

/* Synthetic grid positions, no real calls. */
#define PSK_START "<?xml version=\"1.0\"?>\n<receptionReports >\n<lastSequenceNumber value='920'/>"
#define PSK_ROW(tx,rx,origin,hz,at) \
    "<receptionReport receiverLocator='ON80AA' frequency='" hz "' senderLocator=\"" origin "\" " \
    "receiverCallsign='" rx "' senderCallsign='" tx "' flowStartSeconds='" at "' sNR='-8'/>"
#define PSK_CLOSE "\n</receptionReports>\n"
#define ONE_ROW PSK_ROW("N0A","N1B","ON60aa00XX","432174000","1798427200")
#define NEXT_TX PSK_ROW("n3a","n1b","ON60aa00","432174000","1798427250")
static const char digital[] = PSK_START ONE_ROW ONE_ROW NEXT_TX
    PSK_ROW("N0A","N2B","ON40aa","432174000","1798427130")
    PSK_ROW("N0A","N1B","ON70aa","144174000","1798427270")
    PSK_ROW("N0A","N1B","ON60aa","144174000","1798427000")
    PSK_ROW("N3A","N1B","ON60aa","144174000","1798426999")
    PSK_ROW("N0A","N2B","ON62aa","144174000","1798427720")
    PSK_ROW("N0A","N1B","ON60aa","144174000","1798400000")
    PSK_ROW("N0A","N2B","JO02aa","432174000","1798427250")
    PSK_ROW("N0A","N2B","ON62aa","14074000","1798427250")
    PSK_ROW("N0A","N2B","ON62aa","440000000","1798427250")
    PSK_ROW("N0A","N2B","AB00ZZ","432174000","1798427250")
    PSK_ROW("N0A","N2B","ON60AA1B","432174000","1798427250")
    PSK_ROW("N0A","n0A","ON60aa","432174000","1798427250")
    PSK_ROW("N0A","N2B","ON60aa","9999999999999","1798427250")
    "<receptionReport senderCallsign='N2Y'/>" PSK_CLOSE;

static void psk_rules(void)
{
    char request[1350], again[1350];
    static struct vu_psk s;
    struct vu_ref r = {.site = here, .psk_asked = NOW}, next;
    int source;
    int n = vu_request(request, sizeof request, VU_DIGITAL, here);
    CHECK(n > 110 && n < 1350);
    CHECK(strstr(request, "GET " VU_PSK_PATH " HTTP/1.1\r\nHost: " VU_PSK_HOST "\r\n"));
    CHECK(!strstr(request, "callsign") && !strstr(request, "latitude"));
    CHECK_EQ(vu_request(again, sizeof again, VU_DIGITAL, (struct vu_site){-321,-1701}), n);
    CHECK_STR(request, again);
    for (int i = 0; i <= n; ++i)
        CHECK_EQ(vu_request(again, i, VU_DIGITAL, here), -1);

    for (int step = 1; step <= 384; step += 7) {
        vu_psk_begin(&s, here, NOW);
        for (int i = 0; i < (int)sizeof digital-1; i += step) {
            int k = sizeof digital-1-i;
            CHECK(vu_psk_feed(&s, (const uint8_t *)digital+i, k > step ? step : k));
        }
        next = r;
        CHECK(vu_psk_finish(&s, NOW, &next) && vu_valid(&next));
        CHECK_EQ(next.psk[1].spots, 4);
        CHECK_EQ(next.psk[1].pairs, 3);
        CHECK_EQ(next.psk[1].far, 3);
        CHECK_EQ(next.psk[1].receivers, 2);
        CHECK_EQ(next.psk[1].last, 1798427250u);
        CHECK_EQ(next.psk[0].spots, 3);
        CHECK_EQ(next.psk[0].pairs, 2);
        CHECK_EQ(next.psk[0].far, 2);
        CHECK_EQ(next.psk[0].receivers, 1);
        CHECK_EQ(next.psk[0].last, 1798427000u);  /* newer, short link excluded */
        CHECK_EQ(vu_grade(&next, NOW, VU_2M, &source), HF_FAIR);
        CHECK_EQ(source, VU_PSK);
        CHECK_EQ(vu_grade(&next, NOW, VU_70CM, &source), HF_GOOD);
        CHECK_EQ(source, VU_PSK);
        CHECK_EQ(vu_grade(&next, NOW+1800, VU_70CM, &source), HF_UNKNOWN);
        CHECK_EQ(source, VU_NONE);
    }
    struct vu_ref impossible = next;
    impossible.psk[1].spots = VU_PSK_LIMIT;
    vu_seal(&impossible);
    CHECK(!vu_valid(&impossible));  /* 512 plus the other band's rows */
    next.asked[VU_SPOTS] = NOW;
    const char stronger[] = "144\t4\t3\t2\t450\t1798427150\t2\n432\t5\t5\t5\t730\t1798427280\t1\n";
    CHECK(vu_decode(stronger, sizeof stronger-1, VU_SPOTS, NOW, &next));
    CHECK_EQ(vu_grade(&next, NOW, VU_2M, &source), HF_GOOD);
    CHECK_EQ(source, VU_WSPR);
    CHECK_EQ(vu_grade(&next, NOW, VU_70CM, &source), HF_GOOD);
    CHECK_EQ(source, VU_PSK);           /* not the larger but one-RX WSPR group */
    CHECK(vu_best(&next, NOW, VU_70CM, &source) == &next.psk[1]);
    next.psk_observed = NOW-1800;
    CHECK_EQ(vu_grade(&next, NOW, VU_70CM, &source), HF_FAIR);
    CHECK_EQ(source, VU_WSPR);

    const char *bad[] = {
        "", "<", "<?xml ", "<!DOCTYPE x>", "<error/>", "<receptionReports><error/></receptionReports>",
        PSK_START ONE_ROW, PSK_START "<receptionReport senderCallsign='A' senderCallsign='B'/>" PSK_CLOSE,
        PSK_START "<receptionReport x='1'k='2'/>" PSK_CLOSE,
        PSK_START "<receptionReport senderCallsign=>", PSK_START "<!ENTITY bad>" PSK_CLOSE,
        PSK_START "<receptionReport x=\"y\">" PSK_CLOSE, PSK_START PSK_CLOSE "<",
        "<receptionReports/>bad", PSK_START "<receptionReport /" PSK_CLOSE
    };
    next = r;
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        vu_psk_begin(&s, here, NOW);
        CHECK(!vu_psk_feed(&s, (const uint8_t *)bad[i], strlen(bad[i])) || !vu_psk_finish(&s, NOW, &next));
        CHECK_EQ(memcmp(&r,&next,sizeof r),0);
    }
    vu_psk_begin(&s, here, NOW);
    CHECK(vu_psk_feed(&s, (const uint8_t *)"<receptionReports/>", 19));
    CHECK(!vu_psk_finish(&s, NOW+91, &r));
    next.site.lat++;
    CHECK(!vu_psk_finish(&s, NOW, &next));
    CHECK(vu_psk_finish(&s, NOW, &r) && !r.psk[0].spots && !r.psk[1].spots);
    vu_psk_begin(&s, here, NOW);
    CHECK(vu_psk_feed(&s,(const uint8_t *)PSK_START, sizeof PSK_START-1));
    for (int i = 0; i < VU_PSK_LIMIT; i++)
        CHECK(vu_psk_feed(&s,(const uint8_t *)ONE_ROW, sizeof ONE_ROW-1));
    CHECK(!vu_psk_feed(&s,(const uint8_t *)ONE_ROW, sizeof ONE_ROW-1));
    CHECK(!vu_psk_finish(&s, NOW, &r));
    vu_psk_begin(&s, here, NOW);
    CHECK(!vu_psk_feed(&s,(const uint8_t *)"x", VU_PSK_BYTES+1));
    vu_psk_begin(&s, here, NOW);
    CHECK(!vu_psk_feed(&s, (const uint8_t *)"<\0/>", 4));
    char long_tag[1030];
    memset(long_tag, 'a', sizeof long_tag);
    long_tag[0] = '<';
    vu_psk_begin(&s, here, NOW);
    CHECK(!vu_psk_feed(&s,(const uint8_t *)long_tag, sizeof long_tag));
}

static void respond(const char *data, int chunked)
{
    int n = strlen(data);
    net.len = chunked ? snprintf(net.in, sizeof net.in,
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n%x\r\n%s\r\n0\r\n\r\n",n,data)
        : snprintf(net.in, sizeof net.in, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n%s",n,data);
    net.state = TCPS_OPEN;
    net.checked = 1;
    for (int i = 0; i < 5000 && hf_fetch_busy(&f); i++)
        hf_fetch_step(&f,NOW,300+i,1);
    CHECK(!hf_fetch_busy(&f));
    CHECK_EQ(net.state,TCPS_IDLE);
}

static void network(void)
{
    struct hf_ref h;
    struct vu_ref v;
    net.step = 1;
    hf_fetch_step(&f,0,0,1);
    hf_fetch_step(&f,NOW,100,0);
    CHECK_EQ(net.opens,0);
    CHECK(!hf_request_vu(&f,here,0));
    CHECK(!hf_request_vu(&f,(struct vu_site){900,-1801},NOW));
    hf_fetch_step(&f,NOW,250,1);
    CHECK_EQ(net.opens,1);
    CHECK_EQ(f.kind,HF_FEED);
    CHECK_STR(net.host, HF_HOST);
    CHECK_EQ(hf_card_state(),2);
    CHECK(hf_request_vu(&f,here,NOW)); /* may queue behind the solar request */
    CHECK(!hf_request_vu(&f,here,NOW));
    respond(xml,1);
    CHECK_EQ(f.status, HF_RECEIVED);
    CHECK(strstr(net.sent,"GET /solarxml.php HTTP/1.1\r\n"));
    hf_card_poll();
    CHECK_EQ(hf_card_state(),1);
    CHECK(hf_ref_get(&h) && h.sfi == 103);
    hf_fetch_step(&f,NOW,251,1);
    CHECK_STR(net.host,VU_WSPR_HOST);
    CHECK_EQ(f.kind,WSPR_FEED);
    respond(tsv,0);
    CHECK_EQ(f.status,HF_RECEIVED);
    CHECK(strstr(net.sent,"GET /?query="));
    CHECK(strstr(net.sent,"Accept-Encoding: identity\r\n"));
    CHECK(vu_get(&v) && v.band[VU_6M].spots == 15);
    hf_fetch_step(&f,NOW,252,1);
    CHECK_STR(net.host,VU_METEO_HOST);
    CHECK_EQ(f.kind,METEO_FEED);
    net.step = 13;
    respond(csv,1);
    CHECK_EQ(f.status,HF_RECEIVED);
    CHECK(strstr(net.sent,"GET /v1/forecast?latitude=40.0&longitude=116.0"));
    hf_card_poll();
    CHECK_EQ(vu_card_state(),1);
    hf_card_load();
    CHECK(hf_ref_get(&h) && h.sfi == 103);
    CHECK(vu_get(&v) && v.band[VU_6M].spots == 15 && v.gradient[0] == -32);
    hf_fetch_step(&f,NOW,253,1);
    CHECK_EQ(f.kind, PSK_FEED);
    CHECK_STR(net.host, VU_PSK_HOST);
    respond(digital,1);
    CHECK_EQ(f.status, HF_RECEIVED);
    CHECK_EQ(f.psk.pairs, 0);
    CHECK(vu_get(&v) && v.psk[1].receivers == 2 && v.psk_observed == NOW);
    hf_card_poll();
    hf_card_load();
    CHECK(vu_get(&v) && v.psk[1].receivers == 2 && v.psk_observed == NOW);
    CHECK(!hf_request_vu(&f,here,NOW+899));
    hf_fetch_step(&f,NOW+899,12000,1);
    CHECK_EQ(net.opens,4);
    CHECK(hf_request_vu(&f,here,NOW+900));
    CHECK_EQ(f.pending,(1 << WSPR_FEED) | (1 << PSK_FEED));
    hf_fetch_step(&f,NOW+900,13000,1);
    net.state = TCPS_OPEN;
    net.checked = 0;
    hf_fetch_step(&f,NOW+900,13200,1);
    CHECK_EQ(net.n,0);
    CHECK_EQ(f.status, HF_CERT);
    CHECK(vu_get(&v) && v.band[VU_6M].spots == 15);
    hf_fetch_step(&f,NOW+900,13500,1);
    CHECK_EQ(f.kind,PSK_FEED);
    net.state = TCPS_OPEN;
    net.checked = 0;
    hf_fetch_step(&f,NOW+900,13800,1);
    CHECK_EQ(net.n,0);
    CHECK_EQ(f.status,HF_CERT);
    CHECK(vu_get(&v) && v.psk_asked == NOW+900 && v.psk_observed == NOW && v.psk[1].receivers == 2);
    hf_fetch_step(&f,NOW+3600,15000,1);
    CHECK_EQ(f.kind, HF_FEED);
    net.state = TCPS_NOT_VERIFIED;
    hf_fetch_step(&f,NOW+3600,15010,1);
    CHECK_EQ(f.status,HF_CERT);
    CHECK_EQ(net.n,0);
    CHECK(hf_ref_get(&h) && h.sfi == 103);
    hf_fetch_step(&f,NOW+7200,0xffffff80u,1);
    hf_fetch_step(&f,NOW+7245,44872,1);
    CHECK_EQ(f.status, HF_NETWORK);
    CHECK_EQ(net.n,0);
    CHECK(hf_request_vu(&f,(struct vu_site){420,1170},NOW));
    hf_fetch_step(&f,NOW,51,1);
    respond("bad response",0);
    CHECK_EQ(f.status,HF_BAD_DATA);
    CHECK(vu_get(&v) && !v.observed && v.site.lat == 420 && !v.start);
    hf_fetch_step(&f,NOW,55,1);
    hf_fetch_stop(&f);
    CHECK_EQ(net.opens,net.closes);
    CHECK_EQ(f.pending,0);
    CHECK_EQ(net.state,TCPS_IDLE);
    host_card_all_read_fail(1);
    hf_card_poll();
    CHECK_EQ(vu_card_state(),-1);
    CHECK_EQ(hf_card_state(),-1);
    host_card_all_read_fail(0);
    hf_card_load();
    CHECK(hf_ref_get(&h) && h.sfi == 103);
    CHECK(vu_get(&v) && v.site.lat == 400 && v.observed == NOW);
    CHECK(hf_request_vu(&f,here,NOW+900));
    hf_fetch_step(&f,NOW+900,100,1);
    char over[HF_BODY_MAX+2];
    memset(over,'9',sizeof over-1);
    over[sizeof over-1] = 0;
    respond(over,1);
    CHECK_EQ(f.status,HF_BAD_DATA);
    CHECK(vu_get(&v) && v.observed == NOW);
    CHECK_EQ(net.opens,net.closes);
}

int main(void)
{
    make_card();
    solar_rules();
    vu_rules();
    psk_rules();
    network();
    return check_done("test_propagation_net");
}
