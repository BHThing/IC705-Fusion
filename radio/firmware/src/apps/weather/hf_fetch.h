#ifndef HF_FETCH_H
#define HF_FETCH_H
#include "vu_psk.h"
#include "wl_http.h"

#define HF_BODY_MAX 6144
#define HF_HOST "www.hamqsl.com"
enum hf_status {
    HF_IDLE, HF_OPENING, HF_SENDING, HF_READING, HF_RECEIVED, HF_BAD_DATA, HF_NETWORK, HF_CERT
};
enum { HF_FEED, WSPR_FEED, METEO_FEED, PSK_FEED, FEEDS };
struct hf_fetch {
    enum hf_status result[FEEDS];
    int kind, pending;
    struct vu_site site;
    char request[1350];
    int length;
    enum hf_status status;
    uint32_t started;
    int sent, fill, bytes;
    struct wl_http http;
    uint8_t block[384];
    char xml[HF_BODY_MAX + 1];
    struct vu_psk psk;
};
/* text is NUL terminated, len excludes the terminator. */
int hf_xml(const char *text, int len, uint32_t now, struct hf_ref *out);
/* Owns tcp_stream only between HF_OPENING and HF_READING. */
int hf_fetch_busy(const struct hf_fetch *f);
/* A local gesture is required before either approximate-location request.
 * This only schedules the current site; there is no background tracking. */
int hf_request_vu(struct hf_fetch *f, struct vu_site site, uint32_t now);
void hf_fetch_step(struct hf_fetch *f, uint32_t now, uint32_t ms, int may_open);
void hf_fetch_stop(struct hf_fetch *f);
#endif
