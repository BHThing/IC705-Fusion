/* The POWER key (P8_7), the POWER LED (PWRDS, P10_3) and switching off as
 * the stock firmware does it (main image 0x20078278). */
#include "board.h"
#include "lcd.h"
#include "pins.h"
#include "power.h"
#include "radio.h"
#include "wdt.h"

#define STBCR1   REG8(0xFCFE0020)       /* bits 7:6 = STBY, DEEP */
#define DSCTR    REG8(0xFCFF1802)       /* deep-standby control: EBUSKEEPE, RAMBOOT */
#define DSSSR    REG16(0xFCFF1804)      /* deep-standby cancel sources */
#define DSESR    REG16(0xFCFF1806)      /* their edges: 0 falling */
#define DSFR     REG16(0xFCFF1808)      /* deep-standby cancel factor */
#define DSFR_PWRK (1u << 10)
#define ICCICR   REG32(0xE8202000)      /* GIC CPU interface control */
#define L2_POWER_CTRL REG32(0x3FFFFF80) /* PL310 power control */

#define PPR8     REG16(0xFCFE3220)      /* port 8 pin levels */
#define PIBC8    REG16(0xFCFE7020)      /* port 8 input buffers */
#define PWRK     (1u << 7)              /* P8_7: POWER, low = pressed */
#define P7       REG16(0xFCFE301C)
#define PM7      REG16(0xFCFE331C)      /* port 7 modes: 1 input */
#define P10      REG16(0xFCFE3028)
#define PM10     REG16(0xFCFE3328)
#define P11      REG16(0xFCFE302C)
#define PWRS     (1u << 15)             /* P7_15: the radio's supply rails */
#define PWRDS    (1u << 3)              /* P10_3: POWER LED, high = on */
#define SDPWS    (1u << 3)              /* P11_3: SD slot power */

/* power_rails_on(): ticks() when raised here; whether that still counts */
static uint32_t rails_at;
static int rails_counting, rails_raised;

int power_rails_are_on(void)
{
    return (P7 & PWRS) && !(PM7 & PWRS);
}

int power_rails_on(void)
{
    /* on: an output (PM 0) driven high (the latch) */
    if ((P7 & PWRS) && !(PM7 & PWRS))
        return 0;
    pins_output(7, PWRS, 1);
    rails_at = ticks();
    rails_counting = 1;
    rails_raised = 1;
    return 1;
}

int power_rails_were_off(void)
{
    return rails_raised;
}

uint32_t power_rails_on_ms(void)
{
    uint32_t ms;

    if (!rails_counting)
        return POWER_RAILS_LONG;
    ms = (ticks() - rails_at) / TICKS_PER_MS;
    if (ms >= 10000) {                  /* long enough: no more counting (ticks() wraps) */
        rails_counting = 0;
        return POWER_RAILS_LONG;
    }
    return ms;
}

#ifdef FUSION_DC_WAKE
/* IC-705 DCIN (P7_8) goes LOW when a live DC supply is inserted.
 * This is a sense input. Never drive this pin. P3_9 is USB, not DC.
 * See docs/FUSION-P22-POWER.md and R01UH0403EJ0700 section 55.2.27-29. */
#define DCIN (1u << 8)
int power_dc_present(void)
{
    return !(PPR(7) & DCIN);
}
#endif

void power_init(void)
{
    PIBC8 |= PWRK;
#ifdef FUSION_DC_WAKE
    pins_input(7, DCIN);
    pins_gpio(7, DCIN);
#endif
}

uint16_t power_wake_factor(void)
{
    return DSFR;
}

uint16_t power_wake_sources(void)
{
    return DSSSR;
}

int power_key(void)
{
    return !(PPR8 & PWRK);
}

void power_led(int on)
{
    if (on)
        P10 |= PWRDS;
    else
        P10 &= ~PWRDS;
    PM10 &= ~PWRDS;                     /* output */
}

void power_off(void)
{
    radio_tx_force_off(0);              /* never switch off transmitting */
    power_led(0);
    while (power_key())                 /* let go first, or that press wakes us */
        ;
    lcd_off();
    P11 &= ~SDPWS;
    P7 &= ~PWRS;
#ifdef FUSION_DC_WAKE
    /* The CPU does not poll the charger while off. No grant, timer,
     * RAM resume, forced reset, or jump into another image. Configure
     * only the two falling edges used for a normal cold wake. DC alone
     * has no PWRK flag and is left to the installed stock start path. */
    __asm__ volatile("cpsid if" ::: "memory");
    power_init();
    wdt_stop();
    L2_POWER_CTRL = 1;
    (void)L2_POWER_CTRL;
    DSCTR = 0;
    (void)DSCTR;
    DSSSR = POWER_WAKE_NORMAL;
    (void)DSSSR;
    DSESR &= (uint16_t)~POWER_WAKE_NORMAL;
    (void)DSESR;
    /* Deep standby, section 55.3.4 (a), dummy reads per section 55.4.1.
     * From the DSFR clear onward, do not lose an arriving edge. */
    STBCR1 = 0xC0;
    (void)STBCR1;
    (void)DSFR;
    DSFR = 0;
    (void)DSFR;
    ICCICR = 0;
    (void)ICCICR;
#else
    L2_POWER_CTRL = 1;                  /* L2 cache controller: standby mode */
    (void)L2_POWER_CTRL;
    DSCTR = 0;                          /* wake up through the normal boot */
    DSSSR = DSFR_PWRK;                  /* POWER may wake us, nothing else */
    DSESR &= ~DSFR_PWRK;                /* on the press (falling edge) */
    (void)DSFR;
    DSFR = 0;                           /* flags clear: read, then write 0 */
    wdt_stop();                         /* no reset out of the standby */
    ICCICR = 0;                         /* GIC CPU interface off */
    STBCR1 = 0xC0;                      /* STBY | DEEP */
    (void)STBCR1;                       /* written before the WFI */
    __asm__ volatile("cpsid if");
#endif
    for (;;)
        __asm__ volatile("dsb\n\twfi");
}
