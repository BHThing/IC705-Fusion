/* Synthetic charger bus, never connects to a battery. Checks all write
 * targets/values and preconditions as well as the driver's return codes. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../drivers/dc_watch.c"

struct i2c_bus i2c_riic1;
static uint16_t regs[64];
static unsigned writes, starts, elapsed_ms, refreshed, calls, break_at;
static int unavailable, stale, pressed, injected;
static struct dc_watch w;

static int unavailable_now(void)
{
    calls++;
    if (break_at && calls==break_at) {
        injected=1;
        return 1;
    }
    return unavailable;
}

int i2c_read(struct i2c_bus *bus,uint8_t dev,const uint8_t *wr,int nw,uint8_t *buf,int n)
{
    CHECK(bus==&i2c_riic1 && dev==ADDR && nw==1 && n==2 && wr[0]<64);
    if (unavailable_now()) return -1;
    uint16_t val=regs[wr[0]];
    buf[0]=(uint8_t)val;
    buf[1]=(uint8_t)(val>>8);
    return 0;
}

int i2c_write(struct i2c_bus *bus,uint8_t dev,const uint8_t *wr,int nw)
{
    CHECK(bus==&i2c_riic1 && dev==ADDR && nw==3 && wr[0]<64);
    if (unavailable_now()) return -1;
    int r=wr[0];
    uint16_t value=wr[1]|wr[2]<<8;
    writes++;
    switch (r) {
    case OPTION:
        CHECK(value==ENABLED || value==DISABLED);
        if (value==ENABLED) {
            CHECK_EQ(regs[CURRENT],64);
            CHECK_EQ(regs[INPUT],0x0A00);
            CHECK_EQ(regs[VOLTAGE],8128);
            CHECK_EQ(regs[OPTION],DISABLED);
            CHECK_EQ(regs[STATUS]&~0x4000,SOURCE);
            CHECK(w.good>=3);
            starts++;
        }
        break;
    case CURRENT:
        CHECK(value==0 || value==64);
        if (value!=0) {
            CHECK((regs[OPTION]&0x6000)==0x2000);
            CHECK_EQ(regs[VOLTAGE],8128);
            CHECK_EQ(regs[INPUT],0x0A00);
        }
        refreshed=elapsed_ms;
        break;
    case VOLTAGE:
        CHECK_EQ(value,8128);
        CHECK(value<=regs[VOLTAGE]);
        CHECK(regs[OPTION]&1);
        refreshed=elapsed_ms;
        break;
    case INPUT:
        CHECK_EQ(value,0x0A00);
        CHECK(regs[OPTION]&1);
        break;
    case ADC:
        CHECK_EQ(value,CONVERT);
        if (!stale) value=COMPLETE;
        break;
    default: CHECK(0);
    }
    regs[r]=value;
    return 0;
}

static int lit(void)
{
    return (PSR(10)&(1u<<5))!=0;
}
int power_key(void)
{
    return pressed;
}

static void reset(void)
{
    memset(regs,0,sizeof regs);
    memset(&w,0,sizeof w);
    writes=starts=elapsed_ms=refreshed=calls=break_at=0;
    unavailable=stale=pressed=injected=0;
    regs[CHIP]=0x8840;
    regs[OPTION]=0x060F;
    regs[CURRENT]=192;
    regs[VOLTAGE]=8384;
    regs[VBAT]=(7552-2880)/64;
    regs[VBUS]=0;
    regs[STATUS]=0;
    PSR(10)=0;
    PPR(3)=PIBC(3)=1u<<9;
}

static void apply_dc(int mv)
{
    regs[STATUS]=(mv>0?SOURCE:0);
    regs[VBUS]=mv>3200?(uint16_t)(((mv-3200)/64)<<8):0;
}

static void wait_chip(unsigned n)
{
    elapsed_ms+=n;
    if ((regs[OPTION]&0x6000)==0x2000 && elapsed_ms-refreshed>=5000) {
        regs[CURRENT]=0;
        regs[STATUS]&=~FAST;
    }
}

static int step(int n)
{
    wait_chip(n);
    return dc_watch_step(&w,elapsed_ms,0);
}

static void stopped(void)
{
    CHECK(w.ended!=DC_RUNNING && !w.charging);
    CHECK_EQ(regs[CURRENT],0);
    CHECK(regs[OPTION]&1);
    CHECK(!lit());
    int last=w.ended;
    unsigned before=writes;
    CHECK_EQ(step(500),last);
    CHECK_EQ(writes,before);
}

/* Exact reported order. Radio off on battery, DC inserted 15 s later. */
static void enter(void)
{
    reset();
    CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
    for (int i=0;i<30;i++) {
        CHECK_EQ(step(500),DC_RUNNING);
        CHECK_EQ(regs[CURRENT],0);
        CHECK_EQ(starts,0);
        CHECK(!lit());
    }
    regs[STATUS]=SOURCE;              /* status changes before the ADC */
    regs[IBAT]=1;                      /* previous conversion on battery */
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(w.good,0);
    CHECK(!lit() && !starts);
    regs[IBAT]=0;
    apply_dc(13800);
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(starts,0);
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(starts,1);
    CHECK(!lit());                    /* no status yet */
}

static void running(void)
{
    enter();
    regs[STATUS]|=FAST;
    regs[IBAT]=1<<8;
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK(lit());
}

static void typical(void)
{
    enter();
    regs[STATUS]|=FAST;               /* charge flag alone never lights */
    for (int i=0;i<3;i++) {
        CHECK_EQ(step(500),DC_RUNNING);
        CHECK(!lit());
    }
    CHECK_EQ(step(500),DC_NOT_CHARGING);
    stopped();

    running();
    regs[IBAT]=0;
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK(lit());
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK(!lit());
    regs[IBAT]=1<<8;
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK(lit());
    CHECK_EQ(dc_watch_step(&w,elapsed_ms+10,1),DC_CANCEL);
    stopped();

    reset();
    CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
    apply_dc(13800);
    for (int i=0;i<3;i++) CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(w.good,2);
    apply_dc(0);
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(w.good,0);
    apply_dc(13800);
    for (int i=0;i<3;i++) CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(starts,0);
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(starts,1);
    CHECK_EQ(dc_watch_step(&w,elapsed_ms+10,1),DC_CANCEL);
    stopped();

    running();
    apply_dc(0);
    CHECK_EQ(step(500),DC_LOST);
    stopped();

    running();
    regs[VBAT]=(8064-2880)/64;
    CHECK_EQ(step(500),DC_HIGH_PACK);
    stopped();

    running();
    CHECK_EQ(dc_watch_step(&w,elapsed_ms+10,1),DC_CANCEL);
    stopped();

    running();
    regs[STATUS]=SOURCE;
    regs[IBAT]=0;
    for (int i=0;i<3;i++) {
        CHECK_EQ(step(500),DC_RUNNING);
        CHECK(!lit());
    }
    CHECK_EQ(step(500),DC_NOT_CHARGING);
    stopped();

    running();
    for (unsigned i=1000;i<DC_SESSION_MS;i+=500) {
        CHECK_EQ(step(500),DC_RUNNING);
        CHECK(lit());
    }
    CHECK_EQ(step(500),DC_TIMEOUT);
    stopped();

    reset();
    CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
    for (int i=0;i<239;i++) CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(step(500),DC_NO_INPUT);
    CHECK_EQ(starts,0);
    stopped();

    reset();
    elapsed_ms=UINT32_MAX-900u;
    apply_dc(13800);
    CHECK_EQ(dc_watch_begin(&w,elapsed_ms),DC_RUNNING);
    for (int i=0;i<4;i++) CHECK_EQ(step(500),DC_RUNNING);
    CHECK_EQ(starts,1);
    regs[STATUS]|=FAST;
    regs[IBAT]=1<<8;
    CHECK_EQ(step(500),DC_RUNNING);
    CHECK(lit());
    CHECK_EQ(step(2100),DC_TIMING);
    stopped();

    reset();
    CHECK(!dc_requested());
    dc_request_once();
    CHECK(dc_requested());
    host_ticks=UINT32_MAX-900u;
    dc_watch_run();                   /* actual clock loop and two-minute timeout */
    CHECK(!lit() && !regs[CURRENT] && !starts);
    reset();
    pressed=1;
    dc_watch_run();
    CHECK(!lit() && !regs[CURRENT] && !starts);
}

static void failures(void)
{
    running();
    PPR(3)=0;                          /* USB inserted with good 13.8 V DC */
    CHECK_EQ(step(10),DC_NOT_DC);
    stopped();
    reset();
    PIBC(3)=0;                         /* socket cannot be read */
    CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
    CHECK_EQ(step(10),DC_NOT_DC);
    stopped();
    const int wrong[]={5000,9700,11600,16000,19100};
    for (unsigned i=0;i<sizeof wrong/sizeof *wrong;i++) {
        reset();
        apply_dc(wrong[i]);
        CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
        CHECK_EQ(step(500),DC_RUNNING);
        CHECK(!starts && !lit());
        CHECK_EQ(step(500),DC_NOT_DC);
        stopped();
    }
    const int packs[]={0,5500,6720,6848,8064,8320,14528};
    for (unsigned i=0;i<sizeof packs/sizeof *packs;i++) {
        reset();
        apply_dc(13800);
        regs[VBAT]=packs[i]<2880?0:(packs[i]-2880)/64;
        CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
        CHECK_EQ(step(500),packs[i]<6912?DC_NO_PACK:DC_HIGH_PACK);
        CHECK_EQ(starts,0);
        stopped();
    }
    const int faults[]={1,2,4,8,16,32,64,128,256,512,2048,4096,8192};
    for (unsigned i=0;i<sizeof faults/sizeof *faults;i++) {
        running();
        regs[STATUS]|=faults[i];
        CHECK_EQ(step(500),DC_FAULT);
        stopped();
    }
    for (int k=0;k<4;k++) {
        running();
        int reg=k==0?OPTION:k==1?VOLTAGE:k==2?CURRENT:INPUT;
        regs[reg]^=0x2000;
        CHECK_EQ(step(500),DC_BAD_LIMIT);
        stopped();
    }
    running();
    regs[IBAT]=3<<8;
    CHECK_EQ(step(500),DC_FAULT);
    stopped();
    running();
    regs[IBAT]=1;
    CHECK_EQ(step(500),DC_FAULT);
    stopped();
    running();
    apply_dc(5000);
    CHECK_EQ(step(500),DC_NOT_DC);
    stopped();
    running();
    unavailable=1;
    CHECK_EQ(step(500),DC_IO);
    CHECK(!lit());
    wait_chip(5000);                  /* failure of both stop writes */
    CHECK_EQ(regs[CURRENT],0);
    reset();
    regs[CHIP]=0xFFFF;
    CHECK_EQ(dc_watch_begin(&w,0),DC_BAD_CHIP);
    CHECK(!writes && !lit());
    reset();
    regs[OPTION]=0x860F;
    CHECK_EQ(dc_watch_begin(&w,0),DC_BAD_LIMIT);
    CHECK(!writes && !lit());
    reset();
    stale=1;
    CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
    CHECK_EQ(step(500),DC_IO);
    stopped();
    reset();
    regs[VOLTAGE]=6144;
    apply_dc(13800);
    CHECK_EQ(dc_watch_begin(&w,0),DC_RUNNING);
    step(500); step(500); step(500);
    CHECK_EQ(step(500),DC_BAD_LIMIT);
    CHECK_EQ(regs[VOLTAGE],6144);
    stopped();

    /* One failed transaction at every point through init, arming,
     * first confirmed charge, and shutdown. No further current on a
     * session that ever reached the enable write. */
    for (unsigned at=1;at<90;at++) {
        reset();
        apply_dc(13800);
        break_at=at;
        dc_watch_begin(&w,0);
        for (int j=0;j<5 && !w.ended;j++) {
            if (w.charging) {
                regs[STATUS]|=FAST;
                regs[IBAT]=1<<8;
            }
            step(500);
        }
        dc_watch_step(&w,elapsed_ms,1);
        CHECK(!lit());
        if (w.identified) stopped();
        if (!injected) {
            CHECK(at>35);
            break;
        }
    }
}

int main(void)
{
    typical();
    failures();
    return check_done("dc_watch");
}
