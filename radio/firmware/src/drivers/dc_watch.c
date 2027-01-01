/* IC-705, BQ25713 only. A bounded monitor after normal shutdown and
 * before deep standby. No SD, display, radio, scheduler, USB or telemetry.
 *
 * TI SLUSD83C sections 9.3.10.1 and 9.4.1.2: termination is the host's
 * responsibility. A controller watchdog clears ChargeCurrent if the host
 * fails. Keep it enabled before writing a nonzero current. Never request
 * an accelerated "off" profile. Board assumptions are the same as
 * charger.c (10 milliohm sensing, original two-cell protected pack).
 *
 * A bench test, NOT unattended charging. There is no validated pack
 * thermistor reading with the radio rails down. Only admit a healthy
 * mid-range pack, use the lowest current setting and end early. */
#include "board.h"
#include "dc_watch.h"
#include "i2c.h"
#include "pins.h"
#include "power.h"

enum {
    ADDR=0x6B, OPTION=0x00, CURRENT=0x02, VOLTAGE=0x04, INPUT=0x0E,
    STATUS=0x20, VBUS=0x26, IBAT=0x28, VBAT=0x2C, CHIP=0x2E, ADC=0x3A,
    SOURCE=0x8000, FAST=0x0400, PRE=0x0200, BAD=0x39FF,
    WATCH=0x2000, INHIBIT=1, STANDARD=0x060E,
    DISABLED=STANDARD|WATCH|INHIBIT, ENABLED=STANDARD|WATCH,
    CONVERT=0x60FF, COMPLETE=0x20FF,
    IN_CODE=(DC_INPUT_MA/50u)<<8, I_CODE=(DC_CURRENT_MA/64u)<<6
};
_Static_assert(DC_LIMIT_MV % 8 == 0 && DC_LIMIT_MV < 8384, "conservative 2S ceiling");
_Static_assert(DC_PACK_STOP < DC_LIMIT_MV && DC_CURRENT_MA == 64, "no fast charging");
_Static_assert(DC_INPUT_MA == 500 && I_CODE == 64 && IN_CODE == 0x0A00, "limits");
_Static_assert((ENABLED & 0x6000) == 0x2000 && (DISABLED & 1), "5 s charger watchdog");

static unsigned requested;
void dc_request_once(void) { requested=1; }
int dc_requested(void) { return requested!=0; }

/* Both DC and USB can be plugged in. The BQ sees only the higher
 * voltage. Also sample the socket itself, as drivers/usb.c does.
 * usb_stop turns off the hub but leaves the P3_9 input buffer enabled.
 * If the input buffer is not available, stop the test. */
static int socket_clear(void)
{
    return (PIBC(3)&PPR(3)&(1u<<9))!=0;
}

static void lamp(int on)
{
    pins_output(10,1u<<5,!!on);        /* P10_5 BATTDS, charger.c */
}
static int read16(uint8_t reg,uint16_t *value)
{
    uint8_t b[2];
    if (i2c_read(&i2c_riic1,ADDR,&reg,1,b,2))
        return 0;
    *value=(uint16_t)(b[0]|((unsigned)b[1]<<8));
    return 1;
}
static int matches(uint8_t reg,uint16_t want)
{
    uint16_t got;
    return read16(reg,&got) && got==want;
}
static int write16(uint8_t reg,uint16_t value)
{
    uint8_t b[3]={reg,(uint8_t)value,(uint8_t)(value>>8)};
    return !i2c_write(&i2c_riic1,ADDR,b,3);
}
static int checked(uint8_t reg,uint16_t value)
{
    return write16(reg,value) && matches(reg,value);
}

static int finish(struct dc_watch *s,int why)
{
    lamp(0);
    if (s->identified) {
        /* Independent ways to stop, neither conditional on the other.
         * Even if the bus has disappeared, no more watchdog refreshes. */
        for (int i=0;i<3;i++) {
            int inhibited=checked(OPTION,DISABLED);
            int zero=checked(CURRENT,0);
            if (inhibited && zero)
                break;
        }
    }
    s->charging=0;
    s->ended=why;
    return why;
}

int dc_watch_begin(struct dc_watch *s,uint32_t ms)
{
    *s=(struct dc_watch){.started=ms,.last=ms};
    uint16_t chip,opt;
    lamp(0);
    if (!read16(CHIP,&chip) || (chip!=0x8840 && chip!=0x8A40))
        return finish(s,DC_BAD_CHIP);
    /* Only take over the normal on-mode setup. Leave a different
     * controller configuration alone. No assumption after a pack swap. */
    if (!read16(OPTION,&opt) || (opt & ~INHIBIT)!=STANDARD)
        return finish(s,DC_BAD_LIMIT);
    s->identified=1;
    if (!checked(OPTION,DISABLED) || !checked(CURRENT,0) || !write16(ADC,CONVERT))
        return finish(s,DC_IO);
    return DC_RUNNING;
}

int dc_watch_step(struct dc_watch *s,uint32_t ms,int power_pressed)
{
    uint16_t status,bus,pack,current;
    if (s->ended)
        return s->ended;
    if (!s->identified)
        return finish(s,DC_BAD_CHIP);
    if (power_pressed)
        return finish(s,DC_CANCEL);
    if (!socket_clear())
        return finish(s,DC_NOT_DC);
    if (ms-s->last>2000)
        return finish(s,DC_TIMING);
    if (!s->charging && ms-s->started>=DC_WAIT_MS)
        return finish(s,DC_NO_INPUT);
    if (s->charging && ms-s->powered>=DC_SESSION_MS)
        return finish(s,DC_TIMEOUT);
    if (ms-s->last<500)
        return DC_RUNNING;
    s->last=ms;
    /* Require the one-shot from the preceding pass to have completed.
     * Always read ChargerStatus: any latched fault ends this session. */
    if (!read16(STATUS,&status) || !matches(ADC,COMPLETE) ||
        !read16(VBAT,&pack) || !read16(VBUS,&bus) || !read16(IBAT,&current))
        return finish(s,DC_IO);
    int mv=(pack&255)*64+2880;
    int input=(bus>>8)*64+3200;
    if ((status & BAD) || (status & PRE))
        return finish(s,DC_FAULT);     /* VAP, input limiting, OTG, precharge or fault */
    if (mv<DC_PACK_MIN)
        return finish(s,DC_NO_PACK);
    if (mv>=DC_PACK_STOP)
        return finish(s,DC_HIGH_PACK);
    if (!(status & SOURCE)) {
        if (s->charging || (status & FAST))
            return finish(s,DC_LOST);
        s->present=s->good=0;
        return write16(ADC,CONVERT) ? DC_RUNNING : finish(s,DC_IO);
    }
    /* AC_STAT is live. A one-shot completed before the plug went in
     * can still say VBUS=0 and show battery discharge. Discard that
     * conversion at every rising edge. Never carry earlier good votes
     * across a bounce. Keep charge inhibited until three NEW samples. */
    if (!s->present) {
        if (s->charging || (status & FAST) ||
            !matches(OPTION,DISABLED) || !matches(CURRENT,0))
            return finish(s,DC_BAD_LIMIT);
        s->present=1;
        s->good=0;
        return write16(ADC,CONVERT) ? DC_RUNNING : finish(s,DC_IO);
    }
    if (input<DC_MIN_MV || input>DC_MAX_MV)
        return finish(s,DC_NOT_DC);    /* never treat a USB reading as DC */
    if ((current & 0x7F) || ((current>>8)&0x7F)>2)
        return finish(s,DC_FAULT);     /* discharge or unexpected charge ADC */
    if (!s->charging) {
        if ((status & FAST) || !matches(OPTION,DISABLED) || !matches(CURRENT,0))
            return finish(s,DC_BAD_LIMIT);
        if (++s->good<3)
            return write16(ADC,CONVERT) ? DC_RUNNING : finish(s,DC_IO);
        /* Program the ceilings only while inhibited. Never raise an
         * existing lower voltage limit or overwrite a mismatched pack. */
        uint16_t limit,st;
        if (!read16(VOLTAGE,&limit) || limit<DC_LIMIT_MV || limit>8400 ||
            !checked(INPUT,IN_CODE) || !checked(VOLTAGE,DC_LIMIT_MV) ||
            !matches(OPTION,DISABLED) || !checked(CURRENT,I_CODE) ||
            !read16(STATUS,&st) || (st & ~0x4000u)!=SOURCE ||
            !socket_clear() || !checked(OPTION,ENABLED))
            return finish(s,DC_BAD_LIMIT);
        s->charging=1;
        s->powered=ms;
        /* Do not light the LED until a later, fresh status confirms it. */
    } else {
        if (!matches(OPTION,ENABLED) || !matches(INPUT,IN_CODE) ||
            !matches(VOLTAGE,DC_LIMIT_MV) || !matches(CURRENT,I_CODE))
            return finish(s,DC_BAD_LIMIT);
        int actual=(status & FAST)!=0;
        /* Require evidence of current in addition to the FCHRG flag.
         * ICHG is quantised at 64 mA. Smooth one zero sample, never a
         * missing status bit. Four misses end the session. */
        if (actual && ((current>>8)&0x7F)) {
            s->measured=1;
            s->idle=0;
        } else {
            if (!actual)
                s->measured=0;
            if (++s->idle>=4)
                return finish(s,DC_NOT_CHARGING);
        }
        if (!checked(CURRENT,I_CODE))  /* service the chip's 5 s watchdog */
            return finish(s,DC_IO);
        lamp(actual && s->measured && s->idle<2);
    }
    return write16(ADC,CONVERT) ? DC_RUNNING : finish(s,DC_IO);
}

/* No tasks or interrupts at this point. PMU time continues through an
 * ordinary spin but stops in WFI. Each subtraction is modulo 2^32 over
 * a short interval. A missed poll or a failing timebase means stop. */
void dc_watch_run(void)
{
    struct dc_watch w;
    uint32_t at=ticks(),ms=0,rest=0;
    /* A higher priority POWER handler could have stopped a task between
     * I2C bits. Reacquire the bus with i2c.c's bounded clock and STOP. */
    i2c_riic1.ready=0;
    if (dc_watch_begin(&w,0)!=DC_RUNNING)
        return;
    for (;;) {
        delay_ms(10);
        uint32_t now=ticks(),elapsed=now-at;
        at=now;
        if (elapsed<TICKS_PER_MS || elapsed>2000u*TICKS_PER_MS) {
            (void)finish(&w,DC_TIMING);
            return;
        }
        rest+=elapsed;
        ms+=rest/TICKS_PER_MS;
        rest%=TICKS_PER_MS;
        if (dc_watch_step(&w,ms,power_key())!=DC_RUNNING)
            return;
    }
}
