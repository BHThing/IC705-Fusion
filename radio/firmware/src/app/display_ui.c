/* The DISPLAY page and the backlight it sets: see display_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "display.h"
#include "display_ui.h"
#include "lcd.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "p2.h"
#include "radio.h"
#include "radio_ui.h"
#include "dials.h"
#include "settings.h"
#include "sleep.h"
#include "sleep_run.h"
#include "theme.h"
#include "lang.h"
#include "sd_paths.h"
#include "theme_card.h"
#include "ui_cmd.h"
#include "startup_cw.h"
#include "web_kbd_lv.h"
#include "lang_card.h"

#define LBL_X   14
#define VAL_X   150
#define ROW_H   32
#define KEY_H   28
#define STEP    10                      /* %, a touch of - or + */

static const int savers[4] = { 0, 15, 30, 60 };
static const uint16_t saver_names[4] = { STR_DISP_OFF, STR_DISP_15MIN, STR_DISP_30MIN, STR_DISP_60MIN };
static const uint16_t not_yet[] = { STR_DISP_METER_PEAK_HOLD, STR_DISP_OPENING_MSG };

enum { K_AUTO, K_DOWN, K_UP };

static struct {
    lv_obj_t *root;
    lv_obj_t *k_auto, *k_saver[4], *k_splash[2], *value, *now, *theme;
    lv_obj_t *k_scw[2], *scw_text;      /* Start-up Morse: ON, OFF, its text (a key: EDIT) */
    lv_obj_t *k_lang[2];                /* Language: English, the card's (lang_card.h) */
    lv_obj_t *kbd_panel, *kbd_ta;       /* its keyboard, while open */
    int top;
    char scw_shown[STARTUP_CW_PLAY_MAX + 1];
    void (*exit)(void);
    int light_shown, saver_shown, splash_shown, scw_on_shown, lang_shown;
    unsigned pwm_shown, sensor_shown;
} d;

/* ------------------------------------------------------- the backlight */

static struct display_saver saver;
/* Manual blanking is distinct from the timer. Neither short POWER
 * press changes the charging state. No synthetic touch or button release. */
static int manual_dark, touched, drop_touch;
static unsigned pressed, ignored;
static int auto_lit = 1;                /* lcd_on() started the automatic backlight */

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

int display_ui_dark(void) { return manual_dark; }
void display_ui_power(void)
{
    /* Never strand a held key (especially XFC) or a touch in LVGL.
     * Do not blank on an active transmitter or a competing key. */
    int wake=manual_dark || saver.dark;
    if (!wake && (radio_tx.on || touched || pressed || radio_want_xfc)) return;
    manual_dark=!wake;
    saver.dark=0;
    saver.last=now_ms();
    if (manual_dark) {
        lcd_backlight(0);
        auto_lit=0;
    } else {
        /* Wake the power saver too, without dispatching a key to a menu. */
        const struct input_event knob={.type=INPUT_DIAL,.id=DIAL_AF};
        sleep_run_input(&knob);
    }
}
void display_ui_tick(void)
{
    static int sleep_was;
    int light = display_backlight;
    int sleep = sleep_run_tick();       /* SET > Function's power save rows (sleep.h): dim, asleep */

    if (sleep_was == SLEEP_ASLEEP && sleep != SLEEP_ASLEEP) {
        saver.dark = 0;                 /* woken (a signal heard, a key-up): the screen saver too */
        saver.last = now_ms();
    }
    sleep_was = sleep;
    if (manual_dark && radio_tx.on) display_ui_power();
    if (manual_dark || display_saver_dark(&saver, display_saver_min, radio_tx.on, now_ms()) || sleep == SLEEP_ASLEEP) {
        if (lcd_backlight_level())
            lcd_backlight(0);
        auto_lit = 0;
        return;
    }
    if (sleep == SLEEP_DIM) {           /* the darkest the automatic backlight goes: still readable */
        if (lcd_backlight_level() != DISPLAY_PWM_MIN)
            lcd_backlight(DISPLAY_PWM_MIN);
        auto_lit = 0;
        return;
    }
    if (light == DISPLAY_AUTO) {
        lcd_auto_backlight(!auto_lit);  /* back to it: from the light as it is now */
        auto_lit = 1;
    } else {
        unsigned pwm = display_pwm(light);

        if (lcd_backlight_level() != pwm)
            lcd_backlight(pwm);
        auto_lit = 0;
    }
}

int display_ui_input(const struct input_event *e)
{
    if (e->type==INPUT_KEY && e->id<32) {
        unsigned mask=1u<<e->id;
        int skip=manual_dark || (ignored & mask);
        if (!e->value) { pressed&=~mask; ignored&=~mask; }
        else if (!e->from_start) {
            pressed|=mask;
            if (skip) ignored|=mask;
        }
        if (skip) return 1;
    } else if (e->type==INPUT_TOUCH) {
        int skip=manual_dark || drop_touch;
        touched=e->id!=TOUCH_UP;
        drop_touch=skip && touched;
        if (skip) return 1;
    }
    if (manual_dark) {
        if (e->type==INPUT_DIAL && e->id==DIAL_AF) {
            sleep_run_input(e);
            radio_ui_volume_only(e->value);
        }
        return 1;
    }
    int saver_ate = display_saver_input(&saver, e, now_ms());
    int sleep_ate = sleep_run_input(e); /* both see every input: each counts from it */

    return saver_ate || sleep_ate;
}

/* ------------------------------------------------------------ the page */

static void save(void)
{
    struct settings s;

    settings_get(&s);
    s.lcd_light = display_light_code(display_backlight);
    s.saver_min = (uint8_t)display_saver_min;
    settings_set(&s);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static void on_light(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e), pct = display_backlight;

    if (k == K_AUTO) {
        display_backlight = DISPLAY_AUTO;
    } else {
        /* A tap on + must never dim the LCD when leaving auto mode. */
        if (pct < 0)
            pct = display_pct(lcd_backlight_level());
        pct = k == K_UP ? (pct / STEP + 1) * STEP : pct > 0 ? (pct - 1) / STEP * STEP : -STEP;
        if (display_backlight >= 0 && (pct < 0 || pct > 100)) {
            menu_ui_note(pct > 100 ? tr(STR_DISP_BACKLIGHT_AT_100) : tr(STR_DISP_BACKLIGHT_AT_0));
            return;
        }
        display_backlight = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    }
    save();
}

/* the start screen (app/splash.h): ON 0, OFF 1, kept in the settings
 * only (it is read at the next start) */
static void on_splash(lv_event_t *e)
{
    struct settings s;

    settings_get(&s);
    s.splash_off = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    settings_set(&s);
}

/* ------------------------------------------------------- Start-up Morse
 *
 * ON / OFF (app/startup_cw.h: settings startup_cw 2 / 1; 0, the default,
 * shows ON) and its text, a key showing what would play (the call put in);
 * touching it opens a keyboard on the text as kept ({MYCALL} a token),
 * saved with startup_cw_store. Kept in the settings only: used at the next
 * power-up on Dec 24 to Jan 1. */

static const char *const scw_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "?", ".", "\n",
    "Z", "X", "C", "V", "B", "N", "M", ",", "=", "{MYCALL}", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "",
};

static const lv_buttonmatrix_ctrl_t scw_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, LV_BUTTONMATRIX_CTRL_CHECKED | 6,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 10,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 2, 8,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3,
};

static void on_scw(lv_event_t *e)
{
    struct settings s;
    int on = (int)(intptr_t)lv_event_get_user_data(e);

    settings_get(&s);
    s.startup_cw = on ? STARTUP_CW_ON : STARTUP_CW_OFF;
    settings_set(&s);
    if (on)
        menu_ui_note(tr(STR_DISP_STARTUP_CW_NOTE));    /* when it plays: Dec 24 to Jan 1 */
}

/* Language: English or the card's LANG.TXT, saved, used from the next start */
static void on_lang(lv_event_t *e)
{
    struct settings s;
    int was;

    settings_get(&s);
    was = s.lang_card;
    s.lang_card = (uint8_t)lang_card_pick(lang_card_state(), (int)(intptr_t)lv_event_get_user_data(e), s.lang_card);
    settings_set(&s);
    if (s.lang_card != was)
        menu_ui_note(tr(STR_DISP_LANG_NEXT));
}

static void close_keyboard(void)
{
    if (d.kbd_panel)
        lv_obj_delete_async(d.kbd_panel);
    d.kbd_panel = d.kbd_ta = 0;
}

static void on_kbd(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    struct settings s;

    if (c == LV_EVENT_READY && d.kbd_ta) {
        settings_get(&s);
        startup_cw_store(&s, lv_textarea_get_text(d.kbd_ta));  /* the token kept, never the call */
        settings_set(&s);
    }
    if (c == LV_EVENT_READY || c == LV_EVENT_CANCEL)
        close_keyboard();
}

static void on_scw_edit(lv_event_t *e)
{
    struct settings s;
    char t[STARTUP_CW_MAX + 1];
    lv_obj_t *l, *kb;
    int ph;

    (void)e;
    close_keyboard();
    lv_obj_update_layout(d.root);
    ph = lv_obj_get_height(d.root) - d.top - 4;   /* as My Station's */
    settings_get(&s);
    startup_cw_stored(&s, t, sizeof t);
    d.kbd_panel = ui_box(d.root, 0, d.top, LV_HOR_RES, ph);
    ui_panel_style(d.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(d.kbd_panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    l = ui_text(d.kbd_panel, &ui_font_semi_12, UI_DIM, tr(STR_DISP_STARTUP_CW_KBD));
    lv_obj_set_pos(l, 10, 4);
    d.kbd_ta = lv_textarea_create(d.kbd_panel);
    lv_textarea_set_one_line(d.kbd_ta, true);
    lv_textarea_set_accepted_chars(d.kbd_ta, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,?/=+-'\":@()!&{}");
    lv_textarea_set_max_length(d.kbd_ta, STARTUP_CW_MAX);
    lv_textarea_set_text(d.kbd_ta, t);
    lv_obj_set_style_text_font(d.kbd_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(d.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(d.kbd_ta, 10, 22);
    kb = lv_keyboard_create(d.kbd_panel);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, scw_map, scw_ctrl);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 62);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, d.kbd_ta);
    web_kbd_enter_ok(kb);              /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

int display_ui_back(void)
{
    if (!d.kbd_panel)
        return 0;
    close_keyboard();
    return 1;
}

static void on_saver(lv_event_t *e)
{
    display_saver_min = savers[(int)(intptr_t)lv_event_get_user_data(e)];
    save();
}

/* ------------------------------------------------------------ the theme
 *
 * Theme: < and > step through the built-in themes, then the card's
 * (\SHACKBOX\THEMES, listed as the page opens); a built-in one is put in
 * use at once, a card one once the remote task has read it. Either way
 * the main screen and this page are built again in the new colours (no
 * restart); the choice goes into the settings (byte 387, the card's name
 * in 388..395). EDIT opens the editor in this page (docs/THEMES.md). */

static const uint16_t theme_names[UI_THEMES_BUILT_IN] = {
    STR_THEME_CLASSIC, STR_THEME_NIGHT, STR_THEME_CONTRAST, STR_THEME_PHOSPHOR,
};

/* the editor's, from the heap while it is open */
struct editor {
    struct ui_theme t, orig;            /* being edited; in use when it opened, or as last saved */
    int role, ch;                       /* the role, and its channel the MAIN dial changes (0 R, 1 G, 2 B) */
    int multi;                          /* MULTI's counts toward a detent */
    int saving;                         /* asked to write */
    char name[THEME_NAME_MAX + 1];      /* it saves as NAME.THM */
};
static struct editor *ed;
static int rebuilding;                  /* the page closed to be built again, not left */
static int reading;                     /* a card theme asked for */
static char reading_name[THEME_NAME_MAX + 1];
static char after_note[64];             /* a note for once the page is built again (over it) */

/* this page built again (at the menu's next turn), in the colours in use */
static void rebuild(void)
{
    rebuilding = 1;
    menu_ui_show(P_DISP);
}

/* ... and the main screen too (main.c, at the gui task's next turn) */
static void restyle(void)
{
    ui_layout_state = UI_LAYOUT_WANTED;
    rebuild();
}

static void card_name(const struct settings *s, char *out)
{
    memcpy(out, s->theme_card, THEME_NAME_MAX);
    out[THEME_NAME_MAX] = 0;
}

static void set_theme(int n, const char *card)
{
    struct settings s;

    settings_get(&s);
    s.theme = (uint8_t)n;
    memset(s.theme_card, 0, sizeof s.theme_card);
    if (card)
        memcpy(s.theme_card, card, strlen(card) < sizeof s.theme_card ? strlen(card) : sizeof s.theme_card);
    settings_set(&s);
}

/* the settings' theme as a choice: 0.. the built-in ones, then the card's
 * list; -1 a card theme not listed */
static int theme_choice(void)
{
    struct settings s;
    char n[THEME_NAME_MAX + 1];

    settings_get(&s);
    if (s.theme < UI_THEMES_BUILT_IN)
        return s.theme;
    if (s.theme != UI_THEME_CARD)
        return UI_THEME_CLASSIC;
    card_name(&s, n);
    for (int i = 0; i < theme_card_count(); i++)
        if (!strcmp(theme_card_name(i), n))
            return UI_THEMES_BUILT_IN + i;
    return -1;
}

static void theme_text(char *t, int size)
{
    struct settings s;
    char n[THEME_NAME_MAX + 1];

    settings_get(&s);
    if (reading) {
        format(t, size, tr(STR_DISP_THEME_READING), reading_name);
    } else if (s.theme == UI_THEME_CARD) {
        card_name(&s, n);
        format(t, size, tr(STR_DISP_THEME_CARD), n);
    } else {
        format(t, size, "%s", tr_id(theme_names[s.theme < UI_THEMES_BUILT_IN ? s.theme : 0]));
    }
}

static void on_theme(lv_event_t *e)
{
    int dir = (int)(intptr_t)lv_event_get_user_data(e), n = UI_THEMES_BUILT_IN + theme_card_count();
    int at = theme_choice();

    if (reading || theme_card_state() == THEME_C_BUSY)
        return;
    at = ((at < 0 ? 0 : at) + dir + n) % n;
    if (at < UI_THEMES_BUILT_IN) {
        ui_theme_use(&ui_themes[at]);
        set_theme(at, 0);
        restyle();
    } else {
        format(reading_name, sizeof reading_name, "%s", theme_card_name(at - UI_THEMES_BUILT_IN));
        theme_card_read(reading_name);
        reading = 1;
    }
}

/* a card theme asked for: its outcome */
static void theme_read_done(void)
{
    const struct ui_thm_result *r = theme_card_result();
    int st = theme_card_state();
    char t[64];

    if (!reading || st == THEME_C_BUSY)
        return;
    reading = 0;
    if (st != THEME_C_READ) {
        format(t, sizeof t, tr(STR_THEME_NOT_USED), reading_name);
        menu_ui_note(t);
        return;
    }
    theme_card_take();
    set_theme(UI_THEME_CARD, reading_name);
    if (r->bad)
        format(after_note, sizeof after_note, tr(STR_THEME_BAD_LINES), r->bad, r->first_bad);
    else if (r->fixed)
        format(after_note, sizeof after_note, "%s", tr(STR_THEME_MENDED));
    restyle();
}

static void on_edit(lv_event_t *e)
{
    struct settings s;

    (void)e;
    if (ed || reading || !(ed = lv_malloc_zeroed(sizeof *ed)))
        return;
    ui_theme_get(&ed->t);               /* colours, waterfall and tile style */
    ed->orig = ed->t;
    ed->role = UIR_FG;
    settings_get(&s);
    if (s.theme == UI_THEME_CARD)
        card_name(&s, ed->name);
    if (!theme_name_ok(ed->name))
        format(ed->name, sizeof ed->name, "USER");
    rebuild();
}

/* the editor closed: the theme as last saved, else the one before */
static void editor_leave(void)
{
    if (!ed)
        return;
    ui_theme_use(&ed->orig);
    lv_free(ed);
    ed = 0;
    ui_layout_state = UI_LAYOUT_WANTED;
}

static void on_editor_return(lv_event_t *e)
{
    (void)e;
    if (ed && ed->saving)
        return;                         /* (a moment: the card's turn) */
    editor_leave();
    rebuild();
}

/* channel @ch of the role changed by @delta, in use at once */
static void change(int ch, int delta)
{
    uint32_t c = ed->t.c[ed->role];
    int sh = 16 - 8 * ch, v = (int)(c >> sh & 0xFF) + delta;

    v = v < 0 ? 0 : v > 255 ? 255 : v;
    ed->t.c[ed->role] = (c & ~(0xFFu << sh)) | (uint32_t)v << sh;
    ui_theme_use(&ed->t);
    rebuild();
}

static void on_role(lv_event_t *e)
{
    ed->role = (ed->role + (int)(intptr_t)lv_event_get_user_data(e) + UI_ROLES) % UI_ROLES;
    rebuild();
}

static void on_channel(lv_event_t *e)
{
    ed->ch = (int)(intptr_t)lv_event_get_user_data(e);
    rebuild();
}

static void on_step(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);    /* channel x 2, + 1 for up */

    ed->ch = k / 2;
    change(k / 2, k % 2 ? 4 : -4);
}

static void on_save(lv_event_t *e)
{
    struct ui_theme check = ed->t;

    (void)e;
    if (ed->saving || theme_card_state() == THEME_C_BUSY)
        return;
    if (ui_theme_check(&check)) {       /* the card would mend it: not saved */
        menu_ui_note(tr(STR_THEME_LOW_CONTRAST));
        return;
    }
    theme_card_save(ed->name, &ed->t);
    ed->saving = theme_card_state() == THEME_C_BUSY;
    if (!ed->saving)
        menu_ui_note(tr(STR_THEME_NOT_SAVED));
}

void display_ui_dial(int steps)
{
    if (ed && !ed->saving)
        change(ed->ch, steps * 4);
}

int display_ui_multi(int counts)
{
    if (!ed)
        return 0;
    if (ed->saving)
        return 1;
    ed->multi += counts;
    if (ed->multi / 4) {
        ed->role = ((ed->role + ed->multi / 4) % UI_ROLES + UI_ROLES) % UI_ROLES;
        ed->multi %= 4;
        rebuild();
    }
    return 1;
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name);

static void build_editor(lv_obj_t *root, int top)
{
    static const char *const ch_names[3] = { "R", "G", "B" };
    int y = top + 6, txt = 2100, tx = 2100;
    uint32_t c = ed->t.c[ed->role];
    lv_obj_t *box, *l;
    char t[64];

    lv_obj_set_pos(ui_text(root, &ui_font_semi_14, UI_DIM, tr(STR_THEME_ROLE)), LBL_X, y + 6);
    key(70, y, 40, KEY_H, on_role, -1, "<");
    box = ui_box(root, 114, y, 196, KEY_H);
    lv_obj_center(ui_text(box, &ui_font_bold_16, UI_FG, ui_role_name(ed->role)));
    key(314, y, 40, KEY_H, on_role, 1, ">");
    format(t, sizeof t, tr(STR_THEME_EDITING), ed->name);
    lv_obj_set_pos(ui_text(root, &ui_font_semi_12, UI_DIM, t), 362, y + 8);
    y += ROW_H;
    for (int ch = 0; ch < 3; ch++, y += ROW_H) {
        lv_obj_t *k = key(LBL_X, y, 40, KEY_H, on_channel, ch, ch_names[ch]);

        if (ch == ed->ch)
            ui_tile_style(k, UI_TILE_CYAN);
        key(60, y, 40, KEY_H, on_step, ch * 2, "-");
        box = ui_box(root, 104, y, 60, KEY_H);
        format(t, sizeof t, "%u", (unsigned)(c >> (16 - 8 * ch) & 0xFF));
        lv_obj_center(ui_text(box, &ui_font_bold_16, UI_FG, t));
        key(168, y, 40, KEY_H, on_step, ch * 2 + 1, "+");
        /* the channel's level, a bar in its own colour */
        box = ui_box(root, 216, y + 10, 128, 8);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(box, ui_c(UI_METER_DARK), 0);
        l = ui_box(box, 0, 0, (int)(c >> (16 - 8 * ch) & 0xFF) / 2, 8);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(l, ui_c(0xFFu << (16 - 8 * ch)), 0);
    }
    /* the preview: the role's colour, text and labels on a panel, a key on,
     * the TX tag, all in the colours being edited */
    box = ui_box(root, 352, top + 6 + ROW_H, 118, 3 * ROW_H - 6);
    ui_panel_style(box, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    l = ui_box(box, 6, 6, 104, 20);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(c), 0);
    lv_obj_set_style_border_width(l, 1, 0);
    lv_obj_set_style_border_color(l, ui_c(UI_EDGE), 0);
    format(t, sizeof t, "#%06X", (unsigned)c);
    lv_obj_set_pos(ui_text(box, &ui_font_semi_12, UI_DIM, t), 8, 28);
    lv_obj_set_pos(ui_text(box, &ui_font_semi_14, UI_FG, tr(STR_THEME_SAMPLE)), 8, 44);
    lv_obj_set_pos(ui_text(box, &ui_font_semi_12, UI_DIM, tr(STR_THEME_DIM_SAMPLE)), 8, 62);
    l = ui_box(box, 70, 62, 38, 22);
    ui_tile_style(l, UI_TILE_CYAN);
    lv_obj_center(ui_text(l, &ui_font_semi_12, UI_FG, "ON"));
    l = ui_box(box, 8, 78, 30, 18);     /* as the status bar's */
    lv_obj_set_style_radius(l, 2, 0);
    lv_obj_set_style_border_width(l, 2, 0);
    lv_obj_set_style_border_color(l, ui_c(UI_RED), 0);
    lv_obj_center(ui_text(l, &ui_font_bold_16, UI_RED, tr(STR_STATUS_TX)));
    /* the contrast the card asks of a theme (theme_set.h): the worst */
    {
        static const uint8_t bgs[] = { UIR_BG0, UIR_BG1, UIR_PANEL, UIR_PANEL_HI };
        struct ui_theme check = ed->t;
        int bad = ui_theme_check(&check);

        for (unsigned i = 0; i < sizeof bgs; i++) {
            int a = ui_contrast(ed->t.c[UIR_FG], ed->t.c[bgs[i]]), b = ui_contrast(ed->t.c[UIR_RED], ed->t.c[bgs[i]]);

            txt = a < txt ? a : txt;
            tx = b < tx ? b : tx;
        }
        format(t, sizeof t, tr(STR_THEME_RATIOS), txt / 100, txt % 100 / 10, tx / 100, tx % 100 / 10);
        l = ui_text(root, &ui_font_semi_14, bad ? UI_AMBER : UI_DIM, t);
        lv_obj_set_pos(l, LBL_X, y + 4);
        if (bad)
            lv_obj_set_pos(ui_text(root, &ui_font_semi_12, UI_AMBER, tr(STR_THEME_LOW_CONTRAST)), 230, y + 6);
    }
    key(LBL_X, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6, 90, UI_POPUP_RETURN_H, on_save, 0, tr(STR_THEME_SAVE));
    lv_obj_set_pos(ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_THEME_DIAL_HELP)), 112,
                   LV_VER_RES - 23 - UI_POPUP_RETURN_H + 2);
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_editor_return, 0, 0));
}

/* the editor's save: its outcome */
static void editor_update(void)
{
    int st = theme_card_state();
    char t[48];

    if (!ed->saving || st == THEME_C_BUSY)
        return;
    ed->saving = 0;
    if (st == THEME_C_SAVED) {
        ed->orig = ed->t;               /* leaving keeps this */
        set_theme(UI_THEME_CARD, ed->name);
        format(t, sizeof t, "%s.%s", ed->name, SDP_THEME_EXT);
        {
            char n[64];

            format(n, sizeof n, tr(STR_THEME_SAVED), t);
            menu_ui_note(n);
        }
    } else {
        menu_ui_note(tr(STR_THEME_NOT_SAVED));
    }
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name)
{
    lv_obj_t *k = ui_box(d.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static void label(int y, const char *name, uint32_t colour)
{
    lv_obj_set_pos(ui_text(d.root, &ui_font_semi_14, colour, name), LBL_X, y + 6);
}

/* The extension menu has a finger-sized front page. The full SET
 * page, screen saver, theme editor and Morse controls remain available. */
static struct {
    int quick;
    lv_obj_t *level,*bar,*auto_box,*thumb,*lng[2],*palette[2],*mode,*when;
    int light,pct,lang,theme;
} q;
void display_ui_quick(int on){q.quick=!!on;}
int display_ui_is_quick(void){return q.quick;}

static void quick_action(lv_event_t *e)
{
    int which=P2_ID(e);
    switch(which){
    case 0:
        q.quick=0;
        rebuild();
        break;
    case 1:
    case 2:{
        int at=which==1?UI_THEME_CLASSIC:UI_THEME_CONTRAST;
        ui_theme_use(&ui_themes[at]);
        set_theme(at,0);
        restyle();
        break;
    }
    case 3:
        display_backlight=display_backlight<0?display_pct(lcd_backlight_level()):DISPLAY_AUTO;
        save();
        break;
    case 4:
        menu_ui_close();
        break;
    }
}

static void quick_choice(lv_obj_t *o,int selected)
{
    p2_fill(o,selected?F_DEEP:F_TILE,8);
    p2_edge(o,selected?F_ACC:F_TILE);
    lv_obj_set_style_text_color(lv_obj_get_child(o,0),ui_c(selected?F_ACC:F_TXT),0);
}

static void quick_refresh(void)
{
    int pct=display_backlight<0?display_pct(lcd_backlight_level()):display_backlight;
    struct settings s;
    settings_get(&s);
    int lng=lang_card_chosen(s.lang_card);
    if(lng!=q.lang){
        quick_choice(q.lng[0],!lng);
        quick_choice(q.lng[1],lng);
        q.lang=lng;
        lv_label_set_text(q.when,lng!=p2_zh()?P2("重启后切换语言","Restart to change language"):"");
    }
    if(q.theme!=s.theme){
        quick_choice(q.palette[0],s.theme==UI_THEME_CLASSIC);
        quick_choice(q.palette[1],s.theme==UI_THEME_CONTRAST);
        q.theme=s.theme;
    }
    if(q.light!=display_backlight||pct!=q.pct){
        char t[12];
        int automatic=display_backlight<0;
        q.light=display_backlight;q.pct=pct;
        lv_snprintf(t,sizeof t,"%d%%",pct);
        lv_label_set_text(q.level,t);
        lv_obj_set_width(q.bar,(pct*119+50)/100);
        p2_fill(q.auto_box,automatic?F_ACC:F_EDGE,16);
        lv_obj_set_x(q.thumb,automatic?33:4);
        lv_label_set_text(q.mode,automatic?P2("开","On"):P2("关","Off"));
    }
}

static void quick_build(lv_obj_t *root)
{
    lv_obj_t *head=p2_box(root,0,0,480,44,F_TOP,0);
    p2_box(head,0,43,480,1,F_EDGE,0);
    p2_icon(p2_button(head,0,0,47,43,F_TOP,0,0,0,on_return,0),&p2_ic_back,0,0,F_TXT);
    lv_obj_align(p2_label(head,P2("显示与语言","Display & language"),18,F_TXT,0,0),LV_ALIGN_LEFT_MID,52,0);
    p2_button(head,307,3,77,37,F_BTN,P2("更多","More"),16,F_TXT,quick_action,0);
    p2_button(head,390,3,83,37,F_DEEP,P2("主屏","Home"),16,F_ACC,quick_action,4);
    const lv_image_dsc_t *const icon[]={&p2_ic_lang,&p2_ic_contrast,&p2_ic_sun};
    const char *names[]={P2("界面语言","Language"),P2("显示模式","Theme"),P2("屏幕亮度","Brightness")};
    for(int i=0;i<3;i++){
        p2_icon(root,icon[i],-216,73+i*52-136,F_ACC);
        lv_obj_align(p2_label(root,names[i],16,F_TXT,0,0),LV_ALIGN_TOP_LEFT,45,62+i*52);
    }
    q.lng[1]=p2_button(root,148,51,160,44,F_TILE,"简体中文",16,F_TXT,on_lang,1);
    q.lng[0]=p2_button(root,313,51,160,44,F_TILE,"English",16,F_TXT,on_lang,0);
    q.palette[0]=p2_button(root,148,103,160,44,F_TILE,P2("深色","Dark"),16,F_TXT,quick_action,1);
    q.palette[1]=p2_button(root,313,103,160,44,F_TILE,P2("户外高对比","High contrast"),16,F_TXT,quick_action,2);
    p2_button(root,148,155,48,44,F_BTN,"-",22,F_TXT,on_light,K_DOWN);
    lv_obj_t *scale=p2_box(root,208,173,119,8,F_EDGE,4);
    q.bar=p2_box(scale,0,0,1,8,F_ACC,4);
    q.level=p2_label(root,"",16,F_TXT,133,41);
    p2_button(root,425,155,48,44,F_BTN,"+",22,F_TXT,on_light,K_UP);
    lv_obj_t *row=p2_button(root,8,207,465,55,F_TILE,0,0,0,quick_action,3);
    p2_icon(row,&p2_ic_sense,-216,0,F_ACC);
    lv_obj_align(p2_label(row,P2("自动亮度","Auto light"),16,F_TXT,0,0),LV_ALIGN_LEFT_MID,37,0);
    q.auto_box=p2_box(row,394,11,62,33,F_EDGE,16);
    q.thumb=p2_box(q.auto_box,4,4,25,25,F_TXT,13);
    q.mode=p2_label(row,"",14,F_SUB,136,0);
    q.when=p2_label(row,"",14,F_WARM,-2,0);
    q.lang=q.theme=q.light=q.pct=-2;
    quick_refresh();
}

void display_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 6;
    lv_obj_t *box;

    d.root = root;
    d.exit = exit;
    d.light_shown = d.saver_shown = d.splash_shown = d.scw_on_shown = -2;
    d.scw_shown[0] = 0;
    d.top = top;
    d.kbd_panel = d.kbd_ta = 0;
    d.pwm_shown = d.sensor_shown = ~0u;
    d.theme = 0;
    rebuilding = 0;
    if(q.quick && !ed){ quick_build(root); return; }
    if (ed) {
        build_editor(root, top);
        return;
    }
    if (!reading && theme_card_state() != THEME_C_BUSY)
        theme_card_list();              /* the card's themes, for < and > */

    label(y, tr(STR_DISP_LCD_BACKLIGHT), UI_DIM);
    d.k_auto = key(VAL_X, y, 72, KEY_H, on_light, K_AUTO, tr(STR_DISP_AUTO));
    key(VAL_X + 80, y, 48, KEY_H, on_light, K_DOWN, "-");
    box = ui_box(root, VAL_X + 132, y, 70, KEY_H);
    d.value = ui_text(box, &ui_font_bold_16, UI_FG, "");
    lv_obj_center(d.value);
    key(VAL_X + 206, y, 48, KEY_H, on_light, K_UP, "+");
    y += ROW_H;

    label(y, tr(STR_DISP_SCREEN_SAVER), UI_DIM);
    for (int i = 0; i < 4; i++)
        d.k_saver[i] = key(VAL_X + i * 80, y, 74, KEY_H, on_saver, i, tr_id(saver_names[i]));
    y += ROW_H;

    label(y, tr(STR_DISP_START_SCREEN), UI_DIM);   /* SPLASH.BMP at start-up */
    d.k_splash[0] = key(VAL_X, y, 74, KEY_H, on_splash, 0, tr(STR_DISP_ON));
    d.k_splash[1] = key(VAL_X + 80, y, 74, KEY_H, on_splash, 1, tr(STR_DISP_OFF));
    y += ROW_H;

    label(y, tr(STR_DISP_STARTUP_CW), UI_DIM);     /* the Morse greeting, Dec 24 to Jan 1 (startup_cw.h) */
    d.k_scw[0] = key(VAL_X, y, 56, KEY_H, on_scw, 1, tr(STR_DISP_ON));
    d.k_scw[1] = key(VAL_X + 62, y, 56, KEY_H, on_scw, 0, tr(STR_DISP_OFF));
    box = key(VAL_X + 124, y, LV_HOR_RES - 10 - VAL_X - 124, KEY_H, on_scw_edit, 0, 0);
    d.scw_text = ui_text(box, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(d.scw_text, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(d.scw_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(d.scw_text, LV_HOR_RES - 10 - VAL_X - 124 - 10, lv_font_get_line_height(&ui_font_semi_12));
    lv_obj_center(d.scw_text);
    y += ROW_H;

    label(y, tr(STR_DISP_THEME), UI_DIM);  /* stock's Display Type is its two backgrounds */
    key(VAL_X, y, 40, KEY_H, on_theme, -1, "<");
    box = ui_box(root, VAL_X + 44, y, 166, KEY_H);
    d.theme = ui_text(box, &ui_font_bold_16, UI_FG, "");
    lv_obj_center(d.theme);
    key(VAL_X + 214, y, 40, KEY_H, on_theme, 1, ">");
    key(VAL_X + 262, y, 62, KEY_H, on_edit, 0, tr(STR_DISP_EDIT));
    y += ROW_H;

    label(y, tr(STR_DISP_LANGUAGE), UI_DIM);   /* LANG.TXT's name only once it is in use: its font */
    d.k_lang[0] = key(VAL_X, y, 98, KEY_H, on_lang, 0, tr(STR_DISP_ENGLISH));
    d.k_lang[1] = key(VAL_X + 104, y, 122, KEY_H, on_lang, 1,
                      lang_card_state() == LANG_C_ON ? tr(STR_LANG_NAME)
                      : lang_card_state() == LANG_C_NONE ? tr(STR_DISP_LANG_NONE)
                      : lang_card_state() == LANG_C_BAD ? "Check SD" : "Chinese (SC)");
    if (lang_card_state() == LANG_C_NONE)
        ui_tile_style(d.k_lang[1], UI_TILE_OFF);        /* no file: English stays */
    d.lang_shown = -2;
    /* Two 16px lines fit below the last key. The return key occupies
     * the lower right, so keep its area free on the language row too. */
    y += KEY_H;

    {                                   /* stock's rows with nothing behind yet: one line, for Language's room */
        char t[96];

        lv_snprintf(t, sizeof t, "%s, %s: %s", tr_id(not_yet[0]), tr_id(not_yet[1]), tr(STR_DISP_NOT_YET));
        lv_obj_set_pos(ui_text(root, &ui_font_semi_12, UI_FAINT, t), LBL_X, y);
        y += 16;
    }
    d.now = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(d.now, LBL_X, y);

    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));
    if (after_note[0]) {
        menu_ui_note(after_note);       /* (made after the page: over it) */
        after_note[0] = 0;
    }
    display_ui_update();
}

static void pick_style(lv_obj_t *k, int on)
{
    lv_obj_set_style_bg_color(k, ui_c(on ? UI_SELECT : UI_UNSEL), 0);
}

void display_ui_update(void)
{
    int light = display_backlight, min = display_saver_min;
    unsigned pwm = lcd_backlight_level(), sensor = lcd_light();
    char t[48];

    if (!d.root)
        return;
    if(q.quick && !ed){ quick_refresh(); return; }
    if (ed) {
        editor_update();
        return;
    }
    theme_read_done();
    if (d.theme) {
        theme_text(t, sizeof t);
        if (strcmp(lv_label_get_text(d.theme), t)) {
            lv_label_set_text(d.theme, t);
            lv_obj_center(d.theme);
        }
    }
    if (light != d.light_shown || (light < 0 && pwm != d.pwm_shown)) {
        d.light_shown = light;
        pick_style(d.k_auto, light < 0);
        format(t, sizeof t, "%d%%", light < 0 ? display_pct(pwm) : light);
        lv_label_set_text(d.value, t);
        lv_obj_set_style_text_color(d.value, ui_c(light < 0 ? UI_DIM : UI_FG), 0);
    }
    if (min != d.saver_shown) {
        d.saver_shown = min;
        for (int i = 0; i < 4; i++)
            pick_style(d.k_saver[i], savers[i] == min);
    }
    {
        struct settings s;
        char t2[STARTUP_CW_PLAY_MAX + 1];

        settings_get(&s);
        if (!!s.splash_off != d.splash_shown) {
            d.splash_shown = !!s.splash_off;
            pick_style(d.k_splash[0], !s.splash_off);
            pick_style(d.k_splash[1], s.splash_off);
        }
        if (lang_card_chosen(s.lang_card) != d.lang_shown) {
            d.lang_shown = lang_card_chosen(s.lang_card);
            pick_style(d.k_lang[0], !d.lang_shown);
            pick_style(d.k_lang[1], d.lang_shown);
        }
        if (startup_cw_on(&s) != d.scw_on_shown) {
            d.scw_on_shown = startup_cw_on(&s);
            pick_style(d.k_scw[0], d.scw_on_shown);
            pick_style(d.k_scw[1], !d.scw_on_shown);
        }
        startup_cw_text(&s, t2, sizeof t2);     /* what would play: the call put in */
        if (strcmp(t2, d.scw_shown)) {
            memcpy(d.scw_shown, t2, sizeof d.scw_shown);
            lv_label_set_text(d.scw_text, t2);
        }
    }
    /* the sensor's reading wanders by a count or two: shown in steps of 8 */
    if (pwm != d.pwm_shown || sensor / 8 != d.sensor_shown / 8) {
        d.pwm_shown = pwm;
        d.sensor_shown = sensor;
        format(t, sizeof t, tr(STR_DISP_NOW_PWM_LIGHT_SENSOR), display_pct(pwm), pwm, sensor);
        lv_label_set_text(d.now, t);
    }
}

void display_ui_closed(void)
{
    if(!rebuilding)q.quick=0;
    d.root = 0;
    d.kbd_panel = d.kbd_ta = 0;         /* (deleted with the page) */
    d.theme = 0;
    if (!rebuilding)
        editor_leave();                 /* left with EXIT or MENU: not saved, the theme before */
}
