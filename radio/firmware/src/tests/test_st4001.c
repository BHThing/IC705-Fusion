/* One-shot local picture receiver. Independently generate the sender's
 * byte stream and fragment both directions (including temporary stalls).
 * No real sockets or JPEG decoding in this unit test. */
#include <stdio.h>
#include "rtos.h"
#include "host.h"
#include "lib.h"
#include "kit_photo.h"
#include "st4001.h"

#define IP 0xc0000201u
#define PHONE 0xc0000202u
static struct {
    uint8_t in[ST4001_MAX + 2400], file[ST4001_MAX], out[2400];
    int on, listen, accepted, open_error, drop, stall, limit, n, read, wrote, cancel_at_eof;
} net;
static uint32_t ms;

int photo_socket_on(void) { return net.on; }
int photo_socket_open(void)
{
    CHECK(!net.listen && !net.accepted);
    net.listen = 1;
    return net.open_error ? -1 : 0;
}
int photo_socket_accept(uint32_t *peer)
{
    CHECK(net.listen);
    if (net.stall)
        return 0;
    net.listen = 0;
    net.accepted = 1;
    *peer = PHONE;
    return 1;
}
int photo_socket_read(uint8_t *p, int n)
{
    if (net.stall)
        return 0;
    if (net.drop || !net.accepted || net.n <= net.read)
        return -1;
    if (n > net.limit)
        n = net.limit;
    if (n > net.n - net.read)
        n = net.n - net.read;
    memcpy(p,net.in + net.read,n);
    net.read += n;
    if (net.cancel_at_eof && net.read == net.n)
        kit_photo_cancel();
    return n;
}
int photo_socket_write(const uint8_t *p, int n)
{
    if (net.stall)
        return 0;
    if (net.drop || !net.accepted || net.wrote + n > (int)sizeof net.out)
        return -1;
    if (n > net.limit)
        n = net.limit;
    memcpy(net.out+net.wrote,p,n);
    net.wrote += n;
    return n;
}
void photo_socket_close(int stopped)
{
    net.listen = net.accepted = 0;
}

static struct photo_status get(void)
{
    struct photo_status v;
    kit_photo_get(&v);
    return v;
}

static void packet(unsigned size, int limit, int legacy)
{
    CHECK(!net.listen && !net.accepted);
    memset(&net,0,sizeof net);
    net.limit = limit;
    net.on = 1;
    net.in[0] = 1;
    net.in[5] = 4;
    for (int i = 0; i < 4; i++)
        net.in[11-i] = (uint8_t)(size >> (8*i));
    net.n = 12;
    if (size > ST4001_MAX)
        return;
    for (unsigned i = 0; i < size; i++)
        net.file[i] = (uint8_t)(i * 193u + i / 177u);
    for (unsigned i = 0; i < size; i += 1024) {
        unsigned n = size - i > 1024 ? 1024 : size - i;
        unsigned len = legacy && n < 1024 ? 116 : n + 3;
        uint8_t *p = net.in + net.n;
        p[0] = p[8] = 1;
        p[1] = 3;
        p[4] = (uint8_t)(len >> 8);
        p[5] = (uint8_t)len;
        p[9] = (uint8_t)(n >> 8);
        p[10] = (uint8_t)n;
        memcpy(p+11,net.file+i,n);
        net.n += 11 + n;
    }
}

static void run(int consent)
{
    for (int j = 0; j < 300000; j++) {
        struct photo_status s = get();
        if (s.state == PHOTO_ASK && !consent)
            break;
        if (s.state == PHOTO_ASK)
            kit_photo_allow();
        if (s.state == PHOTO_COMPLETE || s.state == PHOTO_IDLE || s.state >= PHOTO_SAVED)
            break;
        net.stall = j % 19 == 0;
        kit_photo_poll(ms, IP);
        if (!(j%8))
            ms++;
    }
    net.stall = 0;
}

static void success(void)
{
    const unsigned lens[] = {4,111,113,1023,1024,1025,2048,80231,ST4001_MAX-1,ST4001_MAX};
    const uint8_t ack[12] = {1,1,0,0,0,4};
    const uint8_t credit[10] = {1,2,0,0,0,2,0,0,4,0};
    for (int legacy = 0; legacy < 2; legacy++) {
        for (unsigned i = 0; i < sizeof lens / sizeof lens[0]; i++) {
            uint32_t len = lens[i], size = 0;
            packet(len, legacy ? 1 : 91, legacy);
            CHECK(kit_photo_start());
            CHECK(!kit_photo_start());
            kit_photo_allow(); /* early consent is ignored */
            run(0);
            CHECK_EQ(get().state,PHOTO_ASK);
            CHECK_EQ(get().ip,IP);
            CHECK_EQ(get().peer,PHONE);
            CHECK_EQ(get().total,len);
            kit_photo_poll(ms+1000, IP);
            CHECK_EQ(net.read,12);
            CHECK_EQ(net.wrote,12);
            CHECK(!kit_photo_take(&size));
            CHECK_EQ(memcmp(net.out,ack,12),0);
            ms += 1000;
            run(1);
            CHECK_EQ(get().state,PHOTO_COMPLETE);
            CHECK(!net.listen && !net.accepted);
            CHECK_EQ(net.read,net.n);
            CHECK_EQ(net.wrote,12 + 10*(1+len/1024));
            for (int j = 12; j < net.wrote; j += 10)
                CHECK_EQ(memcmp(net.out+j,credit,10),0);
            CHECK_EQ(get().bytes,len);
            CHECK(!kit_photo_start());
            const uint8_t *p = kit_photo_take(&size);
            CHECK(p && size == len);
            CHECK(p && !memcmp(p,net.file,len));
            CHECK(!kit_photo_take(&size));
            kit_photo_cancel();
            CHECK_EQ(get().state,PHOTO_STORE);
            CHECK(!kit_photo_start());
            kit_photo_finish(PHOTO_SAVED,"PH000001.JPG");
            CHECK_EQ(get().state,PHOTO_SAVED);
            struct photo_status saved = get();
            CHECK_STR(saved.name,"PH000001.JPG");
            kit_photo_cancel();
            CHECK_EQ(get().state,PHOTO_IDLE);
        }
    }
}

static void rejected(void)
{
    uint32_t n;
    const unsigned bad[] = {0,3,ST4001_MAX+1,0xffffffffu};
    for (int i = 0; i < 4; i++) {
        packet(bad[i],2,0);
        CHECK(kit_photo_start());
        run(1);
        CHECK_EQ(get().state,PHOTO_LARGE);
        CHECK_EQ(net.wrote,0);
        CHECK(!kit_photo_take(&n));
    }
    for (int i = 0; i < 23; i++) {
        if (i >= 8 && i < 12)
            continue;
        packet(1234,17,0);
        net.in[i] ^= 0x80;
        CHECK(kit_photo_start());
        run(1);
        CHECK_EQ(get().state,PHOTO_FORMAT);
        CHECK(!kit_photo_take(&n));
        CHECK(!net.listen && !net.accepted);
    }
    packet(1025,187,0);
    net.n--;
    CHECK(kit_photo_start());
    run(1);
    CHECK_EQ(get().state,PHOTO_LINK);
    packet(1025,200,0);
    net.cancel_at_eof = 1;
    CHECK(kit_photo_start());
    run(1);
    CHECK_EQ(get().state,PHOTO_IDLE);
    CHECK(!kit_photo_take(&n));
    struct st4001 st;
    st4001_init(&st,0);
    CHECK_EQ(st.phase,ST_INVALID);
    for (int k = -1; k < 15; k++)
        if (k <= 0 || k > 12) {
            st4001_init(&st,net.file);
            st4001_advance(&st,k);
            CHECK_EQ(st.phase,ST_INVALID);
        }
}

static void aborts(void)
{
    packet(33,12,0);
    net.on = 0;
    CHECK(kit_photo_start());
    CHECK_EQ(get().state,PHOTO_OFF);
    net.on = -1;
    CHECK(kit_photo_start());
    CHECK_EQ(get().state,PHOTO_LINK);
    net.on = 1;
    net.open_error = 1;
    CHECK(kit_photo_start());
    kit_photo_poll(ms,IP);
    CHECK_EQ(get().state,PHOTO_LINK);
    CHECK(!net.listen);
    net.open_error = 0;
    ms = 0xfffff000u;
    CHECK(kit_photo_start());
    kit_photo_poll(ms,IP);
    CHECK_EQ(get().state,PHOTO_WAIT);
    kit_photo_poll(ms+120000,IP);
    CHECK_EQ(get().state,PHOTO_TIMEOUT);
    CHECK(!net.listen);
    CHECK(kit_photo_start());
    kit_photo_poll(ms,IP);
    kit_photo_poll(ms+10,IP);
    kit_photo_poll(ms+10010,IP);
    CHECK_EQ(get().state,PHOTO_TIMEOUT);
    CHECK(kit_photo_start());
    run(0);
    kit_photo_poll(ms+30001,IP);
    CHECK_EQ(get().state,PHOTO_TIMEOUT);
    CHECK_EQ(net.wrote,12);
    packet(76,11,0);
    CHECK(kit_photo_start());
    run(0);
    kit_photo_cancel();
    kit_photo_poll(ms,IP);
    CHECK_EQ(get().state,PHOTO_IDLE);
    CHECK_EQ(net.read,12);
    CHECK(kit_photo_start());
    kit_photo_poll(ms,IP);
    kit_photo_poll(ms+1,IP+1);
    CHECK_EQ(get().state,PHOTO_LINK);
    CHECK(kit_photo_start());
    kit_photo_poll(ms,IP);
    kit_photo_lost(1);
    CHECK_EQ(get().state,PHOTO_LINK);
    CHECK(!net.accepted && !net.listen);
}

int main(void)
{
    success();
    rejected();
    aborts();
    return check_done("test_st4001");
}
