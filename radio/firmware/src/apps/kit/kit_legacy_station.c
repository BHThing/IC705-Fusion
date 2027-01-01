/* The five standalone apps that open station / QSO cards only need
 * the messages for these cards, text entry and JS8 dictionary status.
 * Keep the full catalog out of their links. */
#include "kit_legacy.h"
#include "lang.h"
#include "theme.h"

const char *lang_str(unsigned id)
{
    switch (id) {
#define KIT_MESSAGE(key, zh) case key: return KT(key##_EN, zh);
#include "kit_legacy_text.inc"
#undef KIT_MESSAGE
    default: return "";
    }
}

/* See stn_ui, stn_touch and kit_qso. Do not retain fonts that the
 * application's controls do not draw. */
void kit_legacy_station(const lv_font_t *fallback)
{
    ui_font_semi_12.fallback = fallback;
    ui_font_semi_14.fallback = fallback;
#ifndef KIT_VIEW_ONLY
    ui_font_bold_16.fallback = fallback;
#endif
    ui_font_bold_18.fallback = fallback;
}
