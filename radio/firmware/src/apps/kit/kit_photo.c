#include "FreeRTOS.h"
#include "task.h"
#include "kit_photo.h"
#include "../../app/st4001.h"

/* There is at most one owner. IDLE -> START (GUI), ... -> COMPLETE
 * (network, socket already closed), -> STORE -> SAVED or failure (card).
 * Session expiry is unsigned elapsed time, including across tick wrap. */
#define TOTAL_MS 120000u
#define CONSENT_MS 30000u
#define SILENT_MS 10000u

static struct photo_status published;
static int permit;
static uint8_t image[ST4001_MAX] __attribute__((aligned(4)));

/* Wi-Fi task only */
static struct st4001 wire;
static struct photo_status work;
static uint32_t began, activity;

void kit_photo_get(struct photo_status *out)
{
    taskENTER_CRITICAL();
    *out = published;
    taskEXIT_CRITICAL();
}

int kit_photo_start(void)
{
    int ok = 0, on = photo_socket_on();

    taskENTER_CRITICAL();
    if (published.state == PHOTO_IDLE || published.state >= PHOTO_SAVED) {
        permit = 0;
        published = (struct photo_status){ .state = on > 0 ? PHOTO_START : on ? PHOTO_LINK : PHOTO_OFF };
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}

void kit_photo_allow(void)
{
    taskENTER_CRITICAL();
    if (published.state == PHOTO_ASK)
        permit = 1;
    taskEXIT_CRITICAL();
}

void kit_photo_cancel(void)
{
    taskENTER_CRITICAL();
    permit = 0;
    if (published.state >= PHOTO_START && published.state <= PHOTO_RX)
        published.state = PHOTO_CANCEL;
    else if (published.state != PHOTO_STORE && published.state != PHOTO_CANCEL)
        published.state = PHOTO_IDLE;
    taskEXIT_CRITICAL();
}

const uint8_t *kit_photo_take(uint32_t *size)
{
    const uint8_t *p = 0;

    taskENTER_CRITICAL();
    if (published.state == PHOTO_COMPLETE) {
        published.state = PHOTO_STORE;
        *size = published.total;
        p = image;
    }
    taskEXIT_CRITICAL();
    return p;
}

void kit_photo_finish(enum photo_stage result, const char *name)
{
    taskENTER_CRITICAL();
    if (published.state == PHOTO_STORE) {
        int i = 0;

        if (name)
            for (; i < 12 && name[i]; ++i)
                published.name[i] = name[i];
        published.name[i] = 0;
        published.state = result;
    }
    taskEXIT_CRITICAL();
}

static int finish(enum photo_stage result, int stopped)
{
    photo_socket_close(stopped);
    taskENTER_CRITICAL();
    if (published.state == PHOTO_CANCEL)
        published.state = PHOTO_IDLE;
    else if (published.state >= PHOTO_START && published.state <= PHOTO_RX)
        published.state = result;
    permit = 0;
    taskEXIT_CRITICAL();
    work = (struct photo_status){0};
    return 0;
}

void kit_photo_lost(int stopped)
{
    finish(PHOTO_LINK, stopped);
}

int kit_photo_poll(uint32_t now, uint32_t ip)
{
    struct photo_status s;
    uint8_t *dst;
    const uint8_t *src;
    int approved, n = 0;

    taskENTER_CRITICAL();
    s = published;
    approved = permit;
    taskEXIT_CRITICAL();
    if (s.state == PHOTO_CANCEL)
        return finish(PHOTO_IDLE, 0);
    if (s.state < PHOTO_START || s.state > PHOTO_RX)
        return 0;
    if (work.state == PHOTO_IDLE) {
        work = (struct photo_status){ .state = PHOTO_START };
        began = activity = now;
        st4001_init(&wire, image);
    }
    if (now - began >= TOTAL_MS ||
        (work.state >= PHOTO_CONNECT && now - activity >=
            (work.state == PHOTO_ASK ? CONSENT_MS : SILENT_MS)))
        return finish(PHOTO_TIMEOUT, 0);
    if (work.state == PHOTO_START) {
        if (!ip)
            return 0;
        if (photo_socket_open() < 0)
            return finish(PHOTO_LINK, 0);
        work.ip = ip;
        work.state = PHOTO_WAIT;
    } else if (work.ip != ip) {
        return finish(PHOTO_LINK, 0);
    } else if (work.state == PHOTO_WAIT) {
        n = photo_socket_accept(&work.peer);
        if (n < 0)
            return finish(PHOTO_LINK, 0);
        if (n > 0) {
            activity = now;
            work.state = PHOTO_CONNECT;
        }
    } else {
        if (wire.phase == ST_ASK && approved) {
            st4001_accept(&wire);
            activity = now;
        }
        int count = st4001_input(&wire, &dst);

        if (count)
            n = photo_socket_read(dst, count);
        else if ((count = st4001_output(&wire, &src)))
            n = photo_socket_write(src, count);
        if (n < 0)
            return finish(PHOTO_LINK, 0);
        if (n > 0) {
            st4001_advance(&wire, n);
            activity = now;
        }
        work.bytes = wire.received;
        work.total = wire.size;
        switch (wire.phase) {
        case ST_DONE:    work.state = PHOTO_COMPLETE; photo_socket_close(0); break;
        case ST_SIZE:    return finish(PHOTO_LARGE, 0);
        case ST_INVALID: return finish(PHOTO_FORMAT, 0);
        case ST_ASK:     work.state = PHOTO_ASK; break;
        case ST_HELLO:
        case ST_ACK:     work.state = PHOTO_CONNECT; break;
        default:         work.state = PHOTO_RX; break;
        }
    }

    /* A cancellation during a driver call wins, even on the last chunk. */
    taskENTER_CRITICAL();
    if (published.state != PHOTO_CANCEL)
        published = work;
    taskEXIT_CRITICAL();
    if (work.state == PHOTO_COMPLETE)
        work = (struct photo_status){0};
    return n > 0;
}
