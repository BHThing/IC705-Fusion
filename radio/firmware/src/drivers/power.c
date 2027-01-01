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
 * See docs/FUSION-P23-POWER.md and R01UH0403EJ0700 section 55.2.27-29. */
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

#ifdef FUSION_DC_WAKE
/* A powered DC plug may predate the entire Fusion session. No new falling
 * edge will occur in that case. Once shutdown is complete we ask for one
 * on-chip reset, with POWER physically released and its old flag cleared.
 * As documented in wdt.h, a non-POWER start normally goes to the installed
 * firmware. This is a request, not evidence that it accepted the handoff.
 * No flash access, jump, fake keypress, charger programming or lamp here.
 *
 * R01UH0403EJ0700 sections 12.3.2-4, 12.4.2, 12.5.2 and 12.5.5.
 * Only APP and the 42 card programs link this path. BOOT stays unchanged. */
#define DC_WTCSR  0xFCFE0000u
#define DC_WTCNT  0xFCFE0002u
#define DC_WRCSR  0xFCFE0004u
#define DC_WT_OFF 0x5Eu    /* watchdog, reserved bits 4:3 set, P0/4096 */
#define DC_TME    0x20u
#define DC_WOVF   0x80u
#define DC_RSTE   0x40u
#define DC_WR_OFF 0x1Fu    /* bit 5 zero, reserved bits 4:0 set */

static void dc_disarm(void)
{
    REG16(DC_WTCSR) = 0xA500u | DC_WT_OFF;
    (void)REG8(DC_WTCSR);
    REG16(DC_WRCSR) = 0x5A00u | DC_WR_OFF;
    (void)REG8(DC_WRCSR);
    __asm__ volatile("dsb" ::: "memory");
}

static int dc_ready(void)
{
    return power_dc_present() && !power_key() && !(DSFR & DSFR_PWRK);
}

static void __attribute__((noinline)) dc_handoff(void)
{
    /* A falling edge is already armed. Nothing plugged in? No timer or
     * polling during standby. Otherwise require a stable level for 16 ms.
     * Abort on an actual new press; never synthesize a wake flag. */
    if (!dc_ready())
        return;
    uint32_t start = ticks();
    for (unsigned i = 0; i < 8; ++i) {
        delay_ms(2);
        if (!dc_ready())
            return;
    }
    if (ticks() - start < 16u * TICKS_PER_MS)
        return;                         /* cycle counter stopped */

    /* wdt_stop() has stopped the run-time watchdog. Only change the
     * prescaler while stopped. An old WOVF prevents any internal reset.
     * Clearing WOVF is a special exact A500 write, not a RSTE write. */
    if (REG8(DC_WTCSR) & DC_TME)
        return;
    dc_disarm();
    if (REG8(DC_WRCSR) & DC_WOVF)
        REG16(DC_WRCSR) = 0xA500u;
    if ((REG8(DC_WRCSR) & (DC_WOVF | DC_RSTE)) ||
        (REG8(DC_WTCSR) & 0x67u) != (DC_WT_OFF & 0x67u))
        return;
    REG16(DC_WTCNT) = 0x5A00u;          /* from zero, never set to FF */
    if (REG8(DC_WTCNT))
        return;
    REG16(DC_WRCSR) = 0x5A00u | DC_WR_OFF | DC_RSTE;
    if ((REG8(DC_WRCSR) & (DC_WOVF | DC_RSTE)) == DC_RSTE && dc_ready()) {
        __asm__ volatile("dsb" ::: "memory");
        REG16(DC_WTCSR) = 0xA500u | DC_WT_OFF | DC_TME;
        if (REG8(DC_WTCSR) & DC_TME) {
            /* 256 ticks at P0=32 MHz / 4096 take ~33 ms. Stay awake.
             * If DC disappears, POWER is pressed, or no reset occurs,
             * disable both counting and reset before falling back to
             * the original edge wake. No second attempt or boot loop. */
            for (unsigned ms = 0; ms < 80 && dc_ready(); ++ms)
                delay_ms(1);
        }
    }
    dc_disarm();
}
#endif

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
    /* Arm both real edges before the last DC level check. Cancel
     * sources latched after DSSSR is set survive up to WFI when no
     * ICCIAR read intervenes (section 55.3.4). */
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
    dc_handoff();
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
