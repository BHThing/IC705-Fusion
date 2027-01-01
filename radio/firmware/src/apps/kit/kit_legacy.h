/* Chinese and English on a standalone (non-page) app's own controls.
 * The remote task owns the SD card. The GUI latches its result once.
 * Neither received traffic nor the console protocol passes through KT. */
#ifndef KIT_LEGACY_H
#define KIT_LEGACY_H

#include <stdint.h>
#include "lvgl.h"

#if defined(SIM) && !defined(KIT_LEGACY_TEST)
/* The existing English-only layout fixtures (JS8-fit and the map demo)
 * are independent of the standalone card loader. */
static inline int kit_zh(void) { return 0; }
static inline const lv_font_t *kit_font_14(void) { return &lv_font_montserrat_14; }
static inline const lv_font_t *kit_font_20(void) { return &lv_font_montserrat_20; }
#define KIT_SCREEN(name)
#else
#include "kit_legacy_text.inc"
/* One static allocation per binary. Bounds are checked again on SD input.
 * The profile is generated from the actual prompts, including station
 * cards, so smaller apps need neither the full table nor the full font. */
#define KIT_SCREEN(name) \
    const uint8_t kit_glyph_mask[(KIT_GLYPHS + 7u) / 8u] = KIT_MASK_##name; \
    const uint32_t kit_glyph_count = KIT_N_##name; \
    uint8_t kit_face[224u + KIT_N_##name * 64u] __attribute__((aligned(8))); \
    const uint32_t kit_face_bytes = sizeof kit_face
extern const uint8_t kit_glyph_mask[(KIT_GLYPHS + 7u) / 8u];
extern const uint32_t kit_glyph_count, kit_face_bytes;
extern uint8_t kit_face[];
void kit_legacy_read(uint8_t saved);
int kit_legacy_ready(void);
void kit_legacy_apply(void);
int kit_zh(void);
const lv_font_t *kit_font_14(void);
const lv_font_t *kit_font_20(void);
#endif

#define KT_WHEN(screen, english, chinese) ((screen) && kit_zh() ? (chinese) : (english))
#define KT(english, chinese) KT_WHEN(1, english, chinese)

#endif
