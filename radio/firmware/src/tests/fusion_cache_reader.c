/* Host-only acceptance check of data written by fusion_cache.py. Link
 * the radio's C validators and Rust library rather than a mirror parser. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hf_ref.h"
#include "vu_ref.h"
#include "shackbox_weather.h"

static void load(const char *file, void *b, size_t n)
{
    FILE *f = fopen(file, "rb");
    assert(f && fread(b, 1, n, f) == n && fgetc(f) == EOF);
    fclose(f);
}

int main(void)
{
    struct hf_ref hf;
    struct vu_ref vu;
    struct sbx_wx_status st;
    struct sbx_wx_current c;
    struct sbx_wx_hour h;
    struct sbx_wx_day d;
    uint8_t rec[3164];
    uint32_t n = sbx_wx_work_size();
    void *w = calloc(1, n);
    load("HFPROP.BIN", &hf, sizeof hf);
    load("VUPROP.BIN", &vu, sizeof vu);
    load("WEATHER.BIN", rec, sizeof rec);
    assert(hf_valid(&hf) && hf_fresh(&hf, hf.asked));
    assert(vu_valid(&vu) && vu_age_ok(&vu, vu.asked[0]) && vu_hour(&vu, vu.asked[1]) >= 0);
    assert(w && sbx_wx_work_init(w, n) == 0 && sbx_wx_cache_size() == sizeof rec);
    assert(!sbx_wx_cache_load_in(w, rec, sizeof rec));
    sbx_wx_set_units_in(w, 15);
    assert(!sbx_wx_status_in(w, hf.asked, &st) && st.source == 1 && st.have_current);
    assert(st.periods == 4 && st.hours == 12);
    assert(!sbx_wx_current_in(w, &c) && c.has_temp);
    for (int i = 0; i < 12; ++i)
        assert(!sbx_wx_hour_in(w, i, &h));
    for (int i = 0; i < 4; ++i)
        assert(!sbx_wx_day_in(w, i, &d));
    printf("HF SFI=%u, V/U last gradient=%d N/km, Open-Meteo T=%d/10 C, days=%d, hours=%d\n",
           (unsigned)hf.sfi, (int)vu.gradient[5], c.temp_x10, st.periods, st.hours);
    rec[31] ^= 0x80;
    assert(sbx_wx_cache_load_in(w, rec, sizeof rec) == -1);
    assert(!sbx_wx_hour_in(w, 11, &h));    /* still the last good record */
    sbx_wx_work_done(w);
    free(w);
    return 0;
}
