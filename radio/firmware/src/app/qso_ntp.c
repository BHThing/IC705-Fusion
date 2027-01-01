/* Packet checks shared by the station SNTP client and the old explicit
 * request policy. See wifi/fusion_ntp.c and app/p2_clock.c. A network
 * timestamp is never treated as a satellite fix or as slot timing. */
#include "qso_ntp.h"
#include "shackbox_sntp.h"
#include "lib.h"
#ifdef FUSION_CLOCK
#include "p2_clock.h"
#endif

uint32_t qso_net_time(uint32_t now_ms)
{
#ifdef FUSION_CLOCK
    return p2_clock_net(now_ms);
#else
    (void)now_ms;
    return 0;
#endif
}

int qso_ntp_due(const struct qso_ntp_state *s, uint32_t now_ms)
{
    if (!s || !s->cfg.on || !s->cfg.server[0])
        return 0;                       /* off, or no server: never a built-in pool */
    if (!s->asked)
        return 1;
    return now_ms - s->sent_ms >= QSO_NTP_ASK_MS;
}

int qso_ntp_build(struct qso_ntp_state *s, uint32_t now_unix, uint32_t now_ms, uint8_t *out,
                  uint32_t cap)
{
    uint64_t tx;
    int n;

    if (!s || !s->cfg.on || !s->cfg.server[0])
        return -1;                      /* with SNTP off, or no server, no packet is built */
    tx = sbx_sntp_from_unix((int64_t)now_unix, 0);   /* 0 when the clock is unknown */
    n = sbx_sntp_request(out, cap, tx);
    if (n != SBX_SNTP_PACKET_LEN)
        return -1;
    s->sent_tx = tx;
    s->sent_ms = now_ms;
    s->asked = 1;
    return n;
}

int qso_ntp_reply(struct qso_ntp_state *s, const uint8_t *buf, uint32_t len, uint32_t now_ms,
                  int64_t gps_unix)
{
    struct sbx_sntp_reply reply;
    int64_t server_unix, skew;
    int r;

    if (!s)
        return SBX_SNTP_NULL;
    if (sbx_sntp_parse(buf, len, &reply) != 0)
        return SBX_SNTP_NULL;
    if ((r = sbx_sntp_check(&reply, s->sent_tx)) != SBX_SNTP_OK)
        return r;                       /* bogus, kiss of death, unsynced ...: nothing held */
    if (gps_unix) {                     /* a sanity bound when GPS is up */
        skew = sbx_sntp_gps_skew_s(&reply, gps_unix);
        if (skew < -86400 || skew > 86400)
            return SBX_SNTP_BOGUS;      /* more than a day off GPS: do not trust it */
    }
    server_unix = sbx_sntp_to_unix(reply.transmit);
    if (server_unix <= 0)
        return SBX_SNTP_BOGUS;
    s->have = 1;
    s->unix_s = (uint32_t)server_unix;
    s->at_ms = now_ms;
    return 0;
}

uint32_t qso_ntp_time(const struct qso_ntp_state *s, uint32_t now_ms)
{
    if (!s || !s->have || now_ms - s->at_ms >= QSO_NTP_FRESH_MS)
        return 0;
    return s->unix_s + (now_ms - s->at_ms) / 1000;   /* carried on by the tick */
}
