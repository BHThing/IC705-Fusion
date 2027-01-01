/* Four bounded public HTTPS GETs. No account, callsign, URL supplied by
 * the network, cookies, or radio controls. The WX planner and this
 * request take turns on the Wi-Fi module's one outbound TCP stream. */
#include "hf_fetch.h"
#include "tcp_stream.h"
#include "lib.h"
#include "vu_data.h"

static const char request[] =
    "GET /solarxml.php HTTP/1.1\r\nHost: " HF_HOST "\r\n"
    "User-Agent: ShackBox-IC705/1\r\nAccept: application/xml,text/xml,*/*\r\n"
    "Accept-Encoding: identity\r\nConnection: close\r\n\r\n";

static void body(void *arg, const uint8_t *p, int n)
{
    struct hf_fetch *f = arg;
    if (f->kind == PSK_FEED) {
        if (!vu_psk_feed(&f->psk, p, n))
            f->fill = -1;
        return;
    }
    if (f->fill < 0 || n < 0 || n > HF_BODY_MAX - f->fill) {
        f->fill = -1;
        return;
    }
    memcpy(f->xml + f->fill, p, (unsigned)n);
    f->fill += n;
    f->xml[f->fill] = 0;
}

int hf_fetch_busy(const struct hf_fetch *f)
{
    return f->status >= HF_OPENING && f->status <= HF_READING;
}

static void end(struct hf_fetch *f, enum hf_status status)
{
    if (hf_fetch_busy(f))
        tcp_stream_close();
    if (f->kind == PSK_FEED) {
        memset(&f->psk, 0, sizeof f->psk);
        memset(f->block, 0, sizeof f->block);
    }
    f->result[f->kind] = f->status = status;
}

void hf_fetch_stop(struct hf_fetch *f)
{
    f->pending = 0;
    end(f, HF_IDLE);
}

static int due(const struct vu_ref *r, int kind, uint32_t now)
{
    uint32_t t = kind == VU_DIGITAL ? r->psk_asked : r->asked[kind];
    uint32_t gap = kind == VU_PROFILE ? HF_INTERVAL : VU_INTERVAL;
    return !t || t > now + 300u || (now >= t && now - t >= gap);
}

int hf_request_vu(struct hf_fetch *f, struct vu_site site, uint32_t now)
{
    struct vu_ref r;
    if (f->pending || (hf_fetch_busy(f) && f->kind != HF_FEED) || !vu_get(&r) || now < 1577836800u || now >= 4102444800u ||
        site.lat < -900 || site.lat > 900 || site.lon < -1800 || site.lon > 1800)
        return 0;
    f->site = site;
    for (int i = 0; i < VU_QUERIES; i++)
        if ((i != VU_DIGITAL && !vu_near(r.site, site)) || due(&r, i, now))
            f->pending |= 1 << (i + 1);
    return f->pending != 0;
}

static void start(struct hf_fetch *f, uint32_t now, uint32_t ms)
{
    const char *host;
    if (f->pending) {
        struct vu_ref r;
        if (!vu_get(&r))
            return;
        f->kind = f->pending & (1 << WSPR_FEED) ? WSPR_FEED :
                  f->pending & (1 << METEO_FEED) ? METEO_FEED : PSK_FEED;
        f->pending &= ~(1 << f->kind);
        int k = f->kind - 1;
        /* The global PSK query is identical for every location. Moving or
         * changing the Maidenhead grid must not reset its request timer. */
        if (!vu_near(r.site, f->site) || r.asked[0] > now + 300u || r.asked[1] > now + 300u ||
            r.psk_asked > now + 300u)
            r = (struct vu_ref){.psk_asked = r.psk_asked <= now + 300u ? r.psk_asked : 0};
        /* Do not silently relocate valid data. Near the previous cell,
         * refresh around that same location until both records expire. */
        if (!r.magic || (!vu_age_ok(&r, now) && !vu_psk_age_ok(&r, now) && vu_hour(&r, now) < 0))
            r.site = f->site;
        if (k == VU_DIGITAL) {
            if (!due(&r, k, now))
                return;
            r.psk_asked = now;
            vu_psk_begin(&f->psk, r.site, now);
        } else
            r.asked[k] = now;
        vu_seal(&r);
        if (!vu_valid(&r)) {
            end(f, HF_BAD_DATA);
            return;
        }
        vu_publish(&r);
        f->length = vu_request(f->request, sizeof f->request, k, r.site);
        host = k == VU_SPOTS ? VU_WSPR_HOST : k == VU_PROFILE ? VU_METEO_HOST : VU_PSK_HOST;
    } else {
        struct hf_ref p;
        if (!hf_ref_get(&p) || !hf_due(&p, now))
            return;
        f->kind = HF_FEED;
        if (p.updated > now + 300u)
            p = (struct hf_ref){0};
        p.asked = now;
        hf_seal(&p);
        hf_publish(&p);
        memcpy(f->request, request, sizeof request);
        f->length = sizeof request - 1;
        host = HF_HOST;
    }
    if (f->length <= 0) {
        end(f, HF_BAD_DATA);
        return;
    }
    f->started = ms;
    f->bytes = f->fill = f->sent = 0;
    f->xml[0] = 0;
    wl_http_begin(&f->http);
    if (tcp_stream_open(host, 443, TCP_STREAM_TLS, now))
        end(f, tcp_stream_state(0) == TCPS_NOT_VERIFIED ? HF_CERT : HF_NETWORK);
    else
        f->result[f->kind] = f->status = HF_OPENING;
}

static int commit(struct hf_fetch *f, uint32_t now)
{
    if (f->kind == HF_FEED) {
        struct hf_ref old, p;
        if (!hf_xml(f->xml, f->fill, now, &p) || !hf_ref_get(&old) || p.updated < old.updated)
            return 0;
        hf_publish(&p);
    } else {
        struct vu_ref r;
        if (!vu_get(&r) || !(f->kind == PSK_FEED ? vu_psk_finish(&f->psk, now, &r) :
                             vu_decode(f->xml, f->fill, f->kind - 1, now, &r)))
            return 0;
        vu_publish(&r);
    }
    return 1;
}

void hf_fetch_step(struct hf_fetch *f, uint32_t now, uint32_t ms, int may_open)
{
    int n, state;
    if (!hf_fetch_busy(f)) {
        if (may_open && now >= 1577836800u && now < 4102444800u)
            start(f, now, ms);
        return;
    }
    if (!now || ms - f->started >= 45000u) {
        end(f, HF_NETWORK);
        return;
    }
    state = tcp_stream_state(0);
    if (state == TCPS_NOT_VERIFIED) {
        end(f, HF_CERT);
        return;
    }
    if (f->status == HF_OPENING) {
        if (state == TCPS_OPENING)
            return;
        if (state != TCPS_OPEN || !tcp_stream_checked()) {
            end(f, state == TCPS_OPEN ? HF_CERT : HF_NETWORK);
            return;
        }
        f->status = HF_SENDING;
    }
    if (f->status == HF_SENDING) {
        int left = f->length - f->sent;
        if (state != TCPS_OPEN ||
            (n = tcp_stream_write((const uint8_t *)f->request + f->sent, left)) < 0 || n > left) {
            end(f, HF_NETWORK);
            return;
        }
        f->sent += n;
        if (n != left)
            return;
        f->status = HF_READING;
    }
    for (int i = 0; i < 8; ++i) {
        n = tcp_stream_read(f->block, sizeof f->block);
        if (n < 0) {
            end(f, HF_NETWORK);
            return;
        }
        if (n == 0) {
            state = tcp_stream_state(0);
            if (state != TCPS_CLOSED) {
                if (state != TCPS_OPEN)
                    end(f, HF_NETWORK);
                return;
            }
        } else {
            f->bytes += n;
            int progress = wl_http_feed(&f->http, f->block, n, body, f);
            if (f->fill < 0 || f->bytes > (f->kind == PSK_FEED ? 262144 : 16384) || progress == WLH_ERROR) {
                end(f, HF_BAD_DATA);
                return;
            }
            if (progress != WLH_DONE)
                continue;
        }
        end(f, !wl_http_end(&f->http) && commit(f, now) ? HF_RECEIVED : HF_BAD_DATA);
        return;
    }
}
