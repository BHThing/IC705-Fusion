/* The SSTV receive page: see sstv_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_cfg.h"
#include "heap_room.h"
#include "kit_page.h"
#include "kit_launch.h"
#include "kit_photo.h"
#include "popup.h"
#include "kit_radio.h"
#include "gen_tx_text.h"
#include "sstv_rx.h"
#include "sstv_album.h"
#include "sstv_picker.h"
#include "sstv_tx.h"
#include "sstv_ui.h"
#include "theme.h"
#include "p2.h"
#include "lang.h"
#include "kit_qso.h"

#define KEYS_X     (LV_HOR_RES - 70)
#define KEY_W      64
#define PIC_X      6                    /* the picture, 320 x 256 shown 240 x 192 */
#define PIC_Y      26
#define PIC_W      240
#define PIC_H      192
#define INFO_X     256                  /* the column beside it */
#define INFO_W     148
#define STATUS_Y   224
#define LEVEL_DB10 600                  /* the bar: -60 dB empty, 0 full */
#define CONFIRM_MS 3000
#define PICK_MS    30000

static struct {
    lv_obj_t *root, *freq, *mode, *image, *empty, *state, *vis, *line, *level, *bar, *bar_fill;
    lv_obj_t *name, *note, *status, *save_text, *auto_text, *view_text, *send_text;
    lv_obj_t *phone_key, *album_key, *mode_key, *panel, *address, *message, *allow, *cancel, *progress;
    struct sstv_picker picker;
    int transfer, long_ok, drop_source;
    int entry; /* delayed until the first SD scan completes */
    uint32_t tx_seq, tx_hz;
    TickType_t pick_at;
    char requested[13];
    void (*exit)(void);
    lv_image_dsc_t dsc;
    const uint8_t *px;                  /* the picture shown, 0 none yet */
    struct sstv_status s;
    uint32_t seq, hz_shown;
    int mode_shown, fill_shown;
    int viewing, sel;                   /* the saved pictures shown; which (0 the newest) */
    TickType_t drop_at;                 /* VIEW pressed once on an unsaved picture */
    /* SEND opens preparation. The mode list and MULTI never start TX. */
    int picking, choice, send_shown, alternate;
    TickType_t sent_at;
} v;

/* the main receiver as it is now */
static struct kit_rx rx_now(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

static void set_text(lv_obj_t *o, const char *t)
{
    if (strcmp(lv_label_get_text(o), t))
        lv_label_set_text(o, t);
}

static void set_colour(lv_obj_t *o, uint32_t c)
{
    lv_obj_set_style_text_color(o, ui_c(c), 0);
}

static int confirming(void)
{
    return v.drop_at && xTaskGetTickCount() - v.drop_at < pdMS_TO_TICKS(CONFIRM_MS);
}

static int count(void) { return v.viewing == 2 ? v.s.njpg : v.s.n; }

static void close_modes(void)
{
    if (v.picker.active) {
        sstv_picker_hide(&v.picker);
        kit_qso_set_busy(sstv_tx_on_air);
    }
}

static void unpick(void)
{
    close_modes();
    v.picking = v.long_ok = 0;
    sstv_tx_confirm(-1);
}

static void show_file(int i)
{
    struct sstv_file f;
    if (v.transfer || sstv_tx_on_air() || !v.viewing)
        return;
    if (v.viewing == 2 ? sstv_rx_photo(i, &f) : sstv_rx_list(i, &f))
        return;
    unpick();
    v.sel = i;
    lv_snprintf(v.requested, sizeof v.requested, "%s", f.name);
    sstv_rx_ask(v.viewing == 2 ? SSTV_J_PHOTO : SSTV_J_VIEW, f.name);
}

static void leave_view(void)
{
    if (sstv_tx_on_air())
        return;
    unpick();
    v.viewing = 0;
    v.requested[0] = 0;
    sstv_rx_clear();
}

static int busy(void)
{
    return v.transfer || v.picker.active || sstv_album_active() || sstv_tx_on_air();
}

/* Interaction extends the idle deadline, but cannot revive an expired
 * choice before the next page update. Never carry a long-frame approval
 * into or out of a picker, not even if the same row is tapped again. */
static void mode_activity(void)
{
    TickType_t now = xTaskGetTickCount();
    if (now - v.pick_at < pdMS_TO_TICKS(PICK_MS))
        v.pick_at = now;
}

static void mode_finish(int index)
{
    if (!v.picker.active)
        return;
    close_modes();
    if (index >= 0 && index < SSTV_TX_MODES && index != v.choice) {
        v.choice = index;
        v.alternate = 0;
    }
    mode_activity();
}

static void on_modes(lv_event_t *e)
{
    (void)e;
    if (!v.picking || busy())
        return;
    v.long_ok = 0;
    sstv_tx_confirm(-1);
    mode_activity();
    sstv_picker_show(&v.picker, v.choice, v.alternate);
    kit_qso_set_busy(busy);
}

static void on_save(lv_event_t *e)
{
    (void)e;
    /* SAVE is idle during mode selection. Use it as an explicit timing
     * selector. It can never confirm or start a transmission. */
    if (!busy() && v.picking && sstv_has_variant(v.choice)) {
        v.alternate = !v.alternate;
        v.long_ok = 0;
        v.pick_at = xTaskGetTickCount();
        return;
    }
    if (busy() || v.picking || v.viewing)
        return;
    if (!v.s.open)
        kit_note(tr(STR_SSTV_SSTV_NO_CARD));
    else if (!v.s.has)
        kit_note(tr(STR_SSTV_SSTV_NOTHING_TO_SAVE));
    else if (v.s.saved)
        kit_note(tr(STR_SSTV_SSTV_SAVED_ALREADY));
    else
        sstv_rx_ask(SSTV_J_SAVE, 0);
}

/* AUTO SAVE: kept in the settings file (app/dig_cfg.h, byte 668) */
static void on_auto(lv_event_t *e)
{
    struct dig_cfg d;

    (void)e;
    if (busy() || v.picking)
        return;
    sstv_rx_auto(!sstv_rx_auto_on());
    dig_cfg_load(&d);
    d.sstv.autosave = !!sstv_rx_auto_on();
    dig_cfg_store(&d);
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    if (!busy())
        leave_view();
}

/* Only USE returns a chosen file. Never carry a mode choice or a
 * confirmation over from before entering the gallery. */
static void album_finish(int source, int index, const char *name)
{
    struct sstv_file f;
    lv_obj_remove_flag(v.root, LV_OBJ_FLAG_HIDDEN);
    kit_qso_set_busy(sstv_tx_on_air);
    sstv_rx_status(&v.s);
    unpick();
    if (source && v.s.hold && !v.s.busy &&
        !(source == SSTV_ALBUM_PHONE ? sstv_rx_photo(index,&f) : sstv_rx_list(index,&f)) &&
        !strcmp(f.name, name)) {
        v.viewing = source;
        show_file(index);
    } else {
        leave_view();
        if (source)
            kit_note(tr(STR_SSTV_GAL_CHANGED));
    }
}

/* Both albums share the selector. The operating page retains the
 * one-touch and MULTI shortcuts for stepping through files. */
static void browse(int source, int from_title)
{
    if (busy() || v.picking)
        return;
    unpick();
    if (v.viewing == source && !from_title) {
        leave_view();
        return;
    }
    sstv_rx_status(&v.s);
    if (!v.s.open || v.s.state == SSTV_S_RX) {
        kit_note(tr_id(!v.s.open ? STR_SSTV_SSTV_NO_CARD : STR_SSTV_SSTV_A_PICTURE_IS));
        return;
    }
    if (!v.s.looked) {
        kit_note(tr(STR_SSTV_SSTV_READING_THE_CARD));
        sstv_rx_ask(SSTV_J_LOOK, 0);
        return;
    }
    if (v.s.has && !v.s.saved && (!confirming() || v.drop_source != source)) {
        v.drop_source = source;
        v.drop_at = xTaskGetTickCount() | 1;
        return;
    }
    if (!sstv_rx_hold()) {
        kit_note(tr(STR_SSTV_BUSY));
        return;
    }
    v.drop_at = 0;
    if (!sstv_album_show(source, v.viewing == source ? v.sel : 0)) {
        leave_view();
        kit_note(tr(STR_SSTV_BUSY));
        return;
    }
    v.viewing = 0;
    v.requested[0] = 0;
    lv_obj_add_flag(v.root, LV_OBJ_FLAG_HIDDEN);
    kit_qso_set_busy(busy);
}

static void on_gallery(lv_event_t *e)
{
    (void)e;
    int source = v.viewing ? v.viewing :
                 v.s.njpg || !v.s.n ? SSTV_ALBUM_PHONE : SSTV_ALBUM_RX;
    browse(source, 1);
}

static void on_view(lv_event_t *e)
{
    (void)e;
    browse(SSTV_ALBUM_RX, 0);
}

static void on_album(lv_event_t *e)
{
    (void)e;
    browse(SSTV_ALBUM_PHONE, 0);
}

static void cancel_transfer(lv_event_t *e)
{
    struct photo_status s;
    (void)e;
    kit_photo_get(&s);
    if (s.state == PHOTO_STORE)
        return;
    kit_photo_cancel();
    kit_photo_get(&s);
    if (s.state == PHOTO_STORE)
        return;
    v.transfer = 0;
    kit_qso_set_busy(sstv_tx_on_air);
    lv_obj_add_flag(v.panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(v.root, LV_OBJ_FLAG_HIDDEN);
    if (v.s.hold || v.viewing)
        leave_view();
}

static void on_accept(lv_event_t *e)
{
    (void)e;
    kit_photo_allow();
}

static void on_phone(lv_event_t *e)
{
    (void)e;
    if (v.picking || busy())
        return;
    sstv_rx_status(&v.s);
    if (!v.s.open || v.s.no_mem || v.s.state == SSTV_S_RX || v.s.busy) {
        kit_note(tr_id(!v.s.open ? STR_SSTV_SSTV_NO_CARD : STR_SSTV_BUSY));
        return;
    }
    if (v.s.has && !v.s.saved) {
        kit_note(tr(STR_SSTV_SAVE_FIRST));
        return;
    }
    if (!kit_photo_start()) {
        kit_note(tr(STR_SSTV_BUSY));
        return;
    }
    struct photo_status s;
    kit_photo_get(&s);
    if (s.state >= PHOTO_START && s.state <= PHOTO_RX && !sstv_rx_hold()) {
        kit_photo_cancel();
        kit_note(tr(STR_SSTV_BUSY));
        return;
    }
    sstv_rx_status(&v.s);
    v.drop_at = 0;
    v.transfer = 1;
    kit_qso_set_busy(busy);             /* also protect the consent view */
    lv_obj_add_flag(v.root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(v.panel, LV_OBJ_FLAG_HIDDEN);
}

/* a touch on the picture: the next older saved one, when viewing */
static void on_picture(lv_event_t *e)
{
    (void)e;
    if (busy() || v.picking)
        return;
    if (v.viewing)
        show_file(v.sel + 1 < count() ? v.sel + 1 : 0);
    else
        kit_note(tr(STR_SSTV_VIEW_THE_SAVED_PICTURES));
}

/* SEND: pick the mode, then send; while sending, stop */
static void on_send(lv_event_t *e)
{
    int why;

    (void)e;
    if (sstv_tx_on_air()) {
        sstv_tx_stop();
        return;
    }
    if (v.transfer || v.picker.active || sstv_album_active())
        return;
    sstv_rx_status(&v.s);
    if (!v.s.has || v.s.busy || v.s.state == SSTV_S_RX ||
        (v.viewing && (!v.s.hold || strcmp(v.s.name, v.requested)))) {
        unpick();
        kit_note(tr(STR_SSTV_TX_NO_PICTURE));
        return;
    }
    if (sstv_tx_locked()) {
        kit_note(tr(STR_SSTV_TX_LOCKED));
        return;
    }
    if (!v.picking) {
        if (!sstv_tx_mode_ok(rx_now().mode)) {     /* receive in LSB/FM, send USB only: said before picking (#109 A8) */
            kit_note(tr(STR_SSTV_TX_USB_ONLY));
            return;
        }
        v.picking = 1;
        v.alternate = 0;
        v.tx_seq = v.s.seq;
        v.tx_hz = rx_now().hz;
        v.pick_at = xTaskGetTickCount();
        v.choice = sstv_tx_choice();
        return;
    }
    struct kit_rx rx = rx_now();
    if (v.tx_seq != v.s.seq || v.tx_hz != rx.hz || !sstv_tx_mode_ok(rx.mode) ||
        xTaskGetTickCount() - v.pick_at >= pdMS_TO_TICKS(PICK_MS)) {
        unpick();
        kit_note(tr(STR_SSTV_TX_CHANGED));
        return;
    }
    if (sstv_tx_duration(v.choice, v.alternate) + 1 > sstv_tx_tot()) {
        char msg[108];
        lv_snprintf(msg, sizeof msg, tr(STR_SSTV_TX_NEED_TOT), sstv_tx_min_tot(v.choice, v.alternate));
        kit_note(msg);
        return;
    }
    if (sstv_tx_long(v.choice) && !v.long_ok) {
        v.long_ok = 1;
        v.pick_at = xTaskGetTickCount();
        return;
    }
    if (v.long_ok)
        sstv_tx_confirm(v.choice);
    v.picking = v.long_ok = 0;
    why = sstv_tx_send(v.choice, rx.hz, rx.mode, v.alternate);
    if (why == TXG_OK) {
        v.sent_at = xTaskGetTickCount();
        return;
    }
    if (why == SSTV_TX_TOT) {
        char msg[108];
        lv_snprintf(msg, sizeof msg, tr(STR_SSTV_TX_NEED_TOT), sstv_tx_min_tot(v.choice, v.alternate));
        kit_note(msg);
        return;
    }
    kit_note(why == SSTV_TX_NO_PICTURE ? tr(STR_SSTV_TX_NO_PICTURE) : why == TXG_NO_MODE ? tr(STR_SSTV_TX_USB_ONLY)
                 : why == TXG_LOCKED ? tr(STR_SSTV_TX_LOCKED) : gen_tx_why_tr(why));
}

/* what became of a picture sent */
static void sent(void)
{
    int r;

    if (!sstv_tx_poll(&r))
        return;
    kit_note(r == GEN_TX_DONE ? tr(STR_SSTV_TX_SENT) : r == GEN_TX_REFUSED ? tr(STR_SSTV_TX_REFUSED)
                 : r == GEN_TX_CUT ? tr(STR_SSTV_TX_CUT) : tr(STR_SSTV_TX_STOPPED));
}

/* the SEND key's words: locked, SEND, SEND again, STOP */
static void send_key(void)
{
    int k = sstv_tx_on_air() ? 3 : v.long_ok ? 4 : v.picking ? 2 : sstv_tx_locked() ? 0 : 1;

    /* Avoid offering "go" while the operator's time-out blocks a frame. */
    if (v.picking && k != 3 && sstv_tx_duration(v.choice, v.alternate) + 1 > sstv_tx_tot())
        k = 10 + sstv_tx_min_tot(v.choice, v.alternate);
    if (k == v.send_shown)
        return;
    v.send_shown = k;
    p2_fill(lv_obj_get_parent(v.send_text), k==3||k==4?0x462526:k==1||k==2?0x503819:F_BTN,7);
    if (v.picking) {
        lv_obj_add_flag(lv_obj_get_parent(v.phone_key), LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lv_obj_get_parent(v.album_key), LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(v.mode_key, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(v.mode_key, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(lv_obj_get_parent(v.phone_key), LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(lv_obj_get_parent(v.album_key), LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_text_font(v.send_text, k == 1 || k == 3 ? &p2_f16 : &ui_font_semi_12, 0);
    if (k >= 10) {
        char label[22];
        lv_snprintf(label, sizeof label, "TOT\n%d min", k - 10);
        set_colour(v.send_text, UI_AMBER);
        set_text(v.send_text, label);
        return;
    }
    set_colour(v.send_text, k == 0 ? UI_DIM : k == 3 || k == 4 ? UI_RED : k == 2 ? UI_AMBER : UI_FG);
    set_text(v.send_text, k == 0 ? tr(STR_SSTV_TX_LOCKED_BENCH_FIRST) : k == 1 ? tr(STR_SSTV_SEND)
                          : k == 2 ? tr(STR_SSTV_SEND_NOW) : k == 4 ? tr(STR_SSTV_LONG_GO) : tr(STR_SSTV_STOP));
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (!sstv_ui_back() && v.exit)
        v.exit();
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(v.root, KEYS_X, y, KEY_W, h);

    p2_fill(k,cb?F_BTN:F_TILE,7);
    if (cb) {
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    }
    return k;
}

static lv_obj_t *text_at(const lv_font_t *font, uint32_t colour, int x, int y)
{
    lv_obj_t *l = ui_text(v.root, font, colour, "");

    lv_obj_set_pos(l, x, y);
    return l;
}

/* LOG: SSTV is a picture mode with no decoded callsign, so its LOG opens the
 * confirm card's call entry; keys nothing (SEND is the transmit key). */
static void on_log(lv_event_t *e)
{
    (void)e;
    if (!busy() && !v.picking)
        kit_qso_log("", "SSTV", "", "59", "59");
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, const char *text)
{
    lv_obj_t *box = ui_box(parent, x, y, w, h);
    p2_fill(box,F_DEEP,7);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(box, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *label = ui_text(box, &p2_f14, UI_CYAN, text);
    lv_obj_center(label);
    return label;
}

static void build_phone(lv_obj_t *root)
{
    lv_obj_t *p = v.panel = ui_box(root, 0, 0, LV_HOR_RES, LV_VER_RES - KIT_PAGE_TOP);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    p2_fill(p,F_BG,0);
    p2_box(p,0,0,480,38,F_TOP,0);
    p2_box(p,0,37,480,1,F_EDGE,0);
    p2_box(p,15,45,450,103,F_TILE,10);
    p2_icon(p2_box(p,7,0,44,37,F_TOP,0),&p2_ic_phone,0,0,F_ACC);
    lv_obj_t *l = ui_text(p, &p2_f18, UI_CYAN, "ST-4001A / ST-4001I");
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 7);
    v.address = ui_text(p, &p2_f22, F_TXT, "");
    lv_obj_align(v.address, LV_ALIGN_TOP_MID, 0, 49);
    v.message = ui_text(p, &p2_f14, UI_FG, "");
    lv_obj_set_width(v.message, 415);
    lv_label_set_long_mode(v.message, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(v.message, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(v.message, LV_ALIGN_TOP_MID, 0, 78);
    l = ui_box(p, 54, 133, 372, 7);
    ui_panel_style(l, 2, UI_EDGE_DIM, UI_EDGE_DIM, UI_EDGE_DIM);
    v.progress = ui_box(l, 0, 0, 0, 7);
    ui_panel_style(v.progress, 2, UI_CYAN, UI_CYAN, UI_CYAN);
    l = ui_text(p, &ui_font_semi_12, UI_DIM, tr(STR_SSTV_PHONE_TRUST));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 153);
    v.cancel = button(p, 17, 183, 205, 48, cancel_transfer, tr(STR_SSTV_PHONE_CANCEL));
    v.allow = button(p, 232, 183, 230, 48, on_accept, tr(STR_SSTV_PHONE_ACCEPT));
    p2_fill(lv_obj_get_parent(v.cancel),F_BTN,8);
    lv_obj_set_style_text_color(v.cancel,ui_c(F_TXT),0);
    p2_fill(lv_obj_get_parent(v.allow),F_ACC,8);
    lv_obj_set_style_text_color(v.allow,ui_c(F_INK),0);
    lv_obj_add_flag(lv_obj_get_parent(v.allow), LV_OBJ_FLAG_HIDDEN);
}

static void phone_status(void)
{
    struct photo_status s;
    char line[160], ip[24];
    kit_photo_get(&s);
    if (s.state == PHOTO_SAVED) {
        v.transfer = 0;
        kit_qso_set_busy(sstv_tx_on_air);
        lv_obj_add_flag(v.panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(v.root, LV_OBJ_FLAG_HIDDEN);
        sstv_rx_status(&v.s);
        v.viewing = 2;
        struct sstv_file f;
        if (sstv_rx_photo(0, &f) || strcmp(f.name, s.name)) {
            leave_view();
            kit_note(tr(STR_SSTV_PHONE_CARD));
        } else {
            show_file(0);
            lv_snprintf(line, sizeof line, tr(STR_SSTV_PHONE_SAVED), s.name);
            kit_note(line);
        }
        kit_photo_cancel();
        return;
    }
    if (s.state == PHOTO_ASK)
        lv_obj_remove_flag(lv_obj_get_parent(v.allow), LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(lv_obj_get_parent(v.allow), LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(lv_obj_get_parent(v.cancel), s.state == PHOTO_ASK ? 60 : 158);
    if (s.state == PHOTO_STORE || s.state == PHOTO_COMPLETE)
        lv_obj_add_flag(lv_obj_get_parent(v.cancel), LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(lv_obj_get_parent(v.cancel), LV_OBJ_FLAG_HIDDEN);
    set_text(v.cancel, tr_id(s.state > PHOTO_SAVED ? STR_SSTV_PHONE_CLOSE : STR_SSTV_PHONE_CANCEL));
    uint32_t addr = s.peer ? s.peer : s.ip;
    lv_snprintf(ip, sizeof ip, "%u.%u.%u.%u", (unsigned)(addr >> 24), (unsigned)(addr >> 16 & 255),
                (unsigned)(addr >> 8 & 255), (unsigned)(addr & 255));
    lv_snprintf(line, sizeof line, tr_id(s.peer ? STR_SSTV_PHONE_PEER : STR_SSTV_PHONE_LOCAL), ip);
    set_text(v.address, addr ? line : "Wi-Fi");
    const char *text;
    switch (s.state) {
    case PHOTO_START: text = tr(STR_SSTV_WAIT_LINK); break;
    case PHOTO_WAIT:
    case PHOTO_CONNECT: text = tr(STR_SSTV_WAIT_PHONE); break;
    case PHOTO_ASK:
        lv_snprintf(line, sizeof line, tr(STR_SSTV_ASK_PHONE), (unsigned long)((s.total + 1023) / 1024));
        text = line;
        break;
    case PHOTO_RX:
        lv_snprintf(line, sizeof line, tr(STR_SSTV_PHONE_RX), (unsigned long)(s.bytes / 1024),
                    (unsigned long)((s.total + 1023) / 1024));
        text = line;
        break;
    case PHOTO_COMPLETE:
    case PHOTO_STORE: text = tr(STR_SSTV_PHONE_WRITE); break;
    case PHOTO_OFF: text = tr(STR_SSTV_PHONE_OFF); break;
    case PHOTO_TIMEOUT: text = tr(STR_SSTV_PHONE_TIMEOUT); break;
    case PHOTO_FORMAT: text = tr(STR_SSTV_PHONE_FORMAT); break;
    case PHOTO_LARGE: text = tr(STR_SSTV_PHONE_LARGE); break;
    case PHOTO_JPEG: text = tr(STR_SSTV_PHONE_JPEG); break;
    case PHOTO_CARD: text = tr(STR_SSTV_PHONE_CARD); break;
    default: text = tr(STR_SSTV_PHONE_LINK); break;
    }
    set_text(v.message, text);
    set_colour(v.message, s.state > PHOTO_SAVED ? UI_AMBER : UI_FG);
    lv_obj_set_width(v.progress, s.total ? (int)(370u * s.bytes / s.total) : 0);
}

void sstv_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k, *l, *frame;
    struct dig_cfg d;

    (void)top;
    dig_cfg_load(&d);
    if (d.sstv.autosave >= 0)
        sstv_rx_auto(d.sstv.autosave);  /* AUTO SAVE as last saved; else as the receiver has it */
    lv_image_cache_drop(&v.dsc);
    memset(&v, 0, sizeof v);
    lv_obj_t *page = root;
    root = v.root = ui_box(page, 0, 0, LV_HOR_RES, LV_VER_RES - KIT_PAGE_TOP);
    v.exit = exit;
    v.mode_shown = v.fill_shown = -1;
    v.seq = 0xFFFFFFFFu;
    /* the frequency on the title's line, left of the page's name (as CW's) */
    v.freq = text_at(&p2_f16, UI_FG, 8, 2);
    v.mode = text_at(&p2_f16, UI_GREEN, 92, 2);
    frame = ui_box(root, PIC_X - 2, PIC_Y - 2, PIC_W + 4, PIC_H + 4);
    p2_fill(frame,F_TILE,7);p2_edge(frame,F_EDGE);
    v.empty = ui_text(frame, &p2_f14, UI_DIM, "");
    lv_obj_set_width(v.empty, PIC_W - 16);    /* a long note wraps inside the frame */
    lv_label_set_long_mode(v.empty, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(v.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(v.empty);
    v.image = lv_image_create(root);
    lv_obj_set_pos(v.image, PIC_X, PIC_Y);
    lv_obj_add_flag(v.image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(v.image, on_picture, LV_EVENT_CLICKED, 0);
    v.state = text_at(&p2_f18, UI_DIM, INFO_X, 24);
    v.vis = text_at(&p2_f14, UI_FG, INFO_X, 48);
    v.line = text_at(&p2_f14, UI_FG, INFO_X, 66);
    v.level = text_at(&p2_f14, UI_FG, INFO_X, 84);
    v.bar = ui_box(root, INFO_X, 103, INFO_W, 8);
    lv_obj_set_style_bg_opa(v.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v.bar, ui_c(UI_EDGE_DIM), 0);
    lv_obj_set_style_radius(v.bar, 2, 0);
    v.bar_fill = ui_box(v.bar, 0, 0, 0, 8);
    lv_obj_set_style_bg_opa(v.bar_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v.bar_fill, ui_c(UI_GREEN), 0);
    lv_obj_set_style_radius(v.bar_fill, 2, 0);
    v.name = text_at(&p2_f14, UI_CYAN, INFO_X, 116);
    v.note = text_at(&ui_font_semi_12, UI_DIM, INFO_X, 136);
    lv_label_set_long_mode(v.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(v.note, INFO_W);
    lv_obj_set_height(v.note, 20);
    v.phone_key = button(root, INFO_X, 158, INFO_W, 29, on_phone, tr(STR_SSTV_PHONE));
    v.album_key = button(root, INFO_X, 190, INFO_W, 29, on_album, "");
    v.mode_key = ui_box(root, INFO_X, 158, INFO_W, 61);
    p2_fill(v.mode_key,F_ACC,8);
    lv_obj_add_flag(v.mode_key, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(v.mode_key, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(v.mode_key, on_modes, LV_EVENT_CLICKED, 0);
    lv_obj_align(ui_text(v.mode_key, &p2_f16, F_INK, tr(STR_SSTV_MODE_SELECT)), LV_ALIGN_CENTER, -9, 0);
    lv_obj_align(ui_text(v.mode_key, &p2_f14, F_INK, "▼"), LV_ALIGN_RIGHT_MID, -13, 0);
    v.status = text_at(&ui_font_semi_12, UI_DIM, 8, STATUS_Y);
    lv_label_set_long_mode(v.status, LV_LABEL_LONG_DOT);
    lv_obj_set_width(v.status, KEYS_X - 12);

    k = key(24, 32, on_save);
    v.save_text = ui_text(k, &p2_f16, UI_FG, tr(STR_SSTV_SAVE));
    lv_obj_center(v.save_text);
    k = key(60, 36, on_auto);
    l = ui_text(k, &ui_font_semi_12, UI_DIM, tr(STR_SSTV_AUTO_SAVE));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 1);
    v.auto_text = ui_text(k, &p2_f16, UI_FG, "");
    lv_obj_align(v.auto_text, LV_ALIGN_BOTTOM_MID, 0, -1);
    k = key(100, 30, on_clear);
    lv_obj_center(ui_text(k, &p2_f16, UI_FG, tr(STR_SSTV_CLEAR)));
    k = key(134, 32, on_view);
    v.view_text = ui_text(k, &p2_f16, UI_FG, tr(STR_SSTV_VIEW));
    lv_obj_center(v.view_text);
    k = key(172, 32, on_send);          /* SEND: explicit local confirmation only */
    v.send_text = ui_text(k, &ui_font_semi_12, UI_FAINT, "");
    lv_obj_set_style_text_align(v.send_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(v.send_text);
    v.send_shown = -1;
    p2_icon(key(208, UI_POPUP_RETURN_H, on_return),&p2_ic_back,0,0,F_TXT);
    /* LOG on the title bar's right, clear of the SAVE/SEND keys below */
    k = ui_box(root, LV_HOR_RES - 58, 1, 54, KIT_PAGE_BAR - 2);
    p2_fill(k,F_BTN,5);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_log, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(k, &p2_f16, UI_FG, tr(STR_QSO_LOG)));
    k = ui_box(root, LV_HOR_RES-137, 1, 75, KIT_PAGE_BAR-2);
    p2_fill(k,F_BTN,5);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_gallery, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(k, &p2_f14, UI_CYAN, tr(STR_SSTV_GAL_OPEN)));
    build_phone(page);
    sstv_album_build(page, album_finish);
    sstv_picker_build(&v.picker, page, mode_finish, mode_activity);
    kit_qso_set_busy(sstv_tx_on_air);   /* never over the stop key, also before it is on the air */

    const char *arg = kit_launch_arg("view");
    v.entry = !arg ? 0 : !strcmp(arg,"phone") ? 1 :
        (!strcmp(arg,"album") || !strcmp(arg,"send")) ? 2 : 0;
    sstv_rx_on(1);                      /* the task the first time; decoding while open */
    sstv_rx_ask(SSTV_J_LOOK, 0);
}

/* the picture's buffer, once the task has it: shown whole, scaled down to
 * 240 x 192 as it is drawn (no second copy). The scale is set itself:
 * LV_IMAGE_ALIGN_STRETCH works it out from the object's size when the
 * alignment is set, and not again when the size changes (LVGL 9.2), so
 * the picture was drawn 1:1 and cut to the box. */
static void picture(void)
{
    const uint8_t *px = sstv_rx_pixels();

    if (px && !v.px) {
        struct sstv_fit f;

        sstv_fit_box(SSTV_W, SSTV_H, PIC_W, PIC_H, &f);
        v.px = px;
        lv_image_cache_drop(&v.dsc);
        memset(&v.dsc, 0, sizeof v.dsc);
        v.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        v.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        v.dsc.header.w = SSTV_W;
        v.dsc.header.h = SSTV_H;
        v.dsc.header.stride = SSTV_W * 2;
        v.dsc.data_size = SSTV_W * SSTV_H * 2;
        v.dsc.data = px + SSTV_BMP_OFF;
        lv_image_set_src(v.image, &v.dsc);
        lv_image_set_inner_align(v.image, LV_IMAGE_ALIGN_TOP_LEFT);
        lv_image_set_pivot(v.image, 0, 0);
        lv_image_set_scale(v.image, (uint32_t)f.scale);
        lv_image_set_antialias(v.image, false);
        lv_obj_set_size(v.image, f.w, f.h);
        set_text(v.empty, "");
    }
    if (!v.px)
        set_text(v.empty, v.s.no_mem ? HEAP_NO_ROOM : "");
    if (v.px && v.s.seq != v.seq) {
        v.seq = v.s.seq;
        lv_obj_invalidate(v.image);
    }
}

static void title(void)
{
    uint32_t hz = rx_now().hz;
    char t[32];

    if (hz != v.hz_shown) {
        v.hz_shown = hz;
        lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        lv_label_set_text(v.freq, t);
    }
    if (rx_now().mode != v.mode_shown) {
        v.mode_shown = rx_now().mode;
        lv_label_set_text(v.mode, rx_now().mode <= KIT_WFM ? kit_mode_name(rx_now().mode) : "");
    }
}

/* the status line's first say: the radio in a mode the page cannot use,
 * or the squelch closed; 0 neither */
static const char *radio_problem(void)
{
    int m = rx_now().mode;

    if (m != KIT_USB && m != KIT_LSB && m != KIT_FM)
        return tr(STR_SSTV_SSTV_THE_RADIO_IN);
    if (!rx_now().open)
        return tr(STR_SSTV_THE_SQUELCH_IS_CLOSED);
    return 0;
}

void sstv_ui_update(void)
{
    static const uint16_t state_name[] = { STR_SSTV_WAITING, STR_SSTV_RECEIVING, STR_SSTV_DONE, STR_SSTV_LOST, STR_SSTV_SAVED_FILE };
    const uint32_t state_colour[] = { UI_DIM, UI_GREEN, UI_CYAN, UI_AMBER, UI_CYAN };
    const char *problem;
    char t[96];
    int x, st, rows;

    if (!v.root)
        return;
    sstv_rx_status(&v.s);
    /* Deep links share the ordinary controls and guards. In particular
     * "send" opens the picture picker. It never arms the modulator. */
    if (v.entry && v.s.on && v.s.open && v.s.looked && !v.s.busy) {
        int entry = v.entry;
        v.entry = 0;
        if (entry == 1) on_phone(0);
        else on_gallery(0);
    }
    if (v.transfer) {
        phone_status();
        return;
    }
    if (sstv_album_active()) {
        sstv_album_update();
        return;
    }
    if (v.viewing && v.s.state == SSTV_S_RX)
        v.viewing = 0;                  /* a picture began: it has the screen */
    if (v.viewing && v.sel >= count())
        v.sel = count() ? count() - 1 : 0;
    title();
    picture();
    sent();
    if (v.picking && (v.s.state == SSTV_S_RX || !v.s.has || v.s.seq != v.tx_seq ||
        v.tx_hz != rx_now().hz || !sstv_tx_mode_ok(rx_now().mode) || v.s.busy)) {
        unpick();
        kit_note(tr(STR_SSTV_TX_CHANGED));
    } else if (v.picking && xTaskGetTickCount() - v.pick_at >= pdMS_TO_TICKS(PICK_MS)) {
        unpick();
        kit_note(tr(STR_SSTV_TX_EXPIRED));
    }
    send_key();
    st = v.s.state >= 0 && v.s.state <= SSTV_S_FILE ? v.s.state : SSTV_S_WAIT;
    set_text(v.state, v.s.on ? tr_id(state_name[st]) : tr(STR_SSTV_STARTING));
    set_colour(v.state, state_colour[st]);
    if (v.picking) {
        set_text(v.state, sstv_tx_modes[v.choice].name);
        set_colour(v.state, v.long_ok ? UI_AMBER : UI_CYAN);
        lv_snprintf(t, sizeof t, tr(STR_SSTV_MODE_COUNT), v.choice + 1, SSTV_TX_MODES);
    } else if (v.viewing) {
        lv_snprintf(t, sizeof t, tr_id(v.viewing == 2 ? STR_SSTV_ALBUM_JPEG : STR_SSTV_ALBUM_BMP),
                    v.sel + 1, count());
    } else if (*sstv_rx_mode_name(v.s.mode))
        lv_snprintf(t, sizeof t, "%s", sstv_rx_mode_name(v.s.mode));
    else
        lv_snprintf(t, sizeof t, "%s", st == SSTV_S_FILE ? "" : tr(STR_SSTV_RX_AUTO));
    set_text(v.vis, t);
    rows = v.s.rows > 0 ? v.s.rows : SSTV_H;
    if (v.picking)
        lv_snprintf(t, sizeof t, tr(STR_SSTV_MODE_INFO), (int)sstv_tx_modes[v.choice].width,
                    (int)sstv_tx_modes[v.choice].height, sstv_frame_seconds(v.choice, v.alternate));
    else if (v.viewing || st == SSTV_S_FILE || !v.s.rows || st == SSTV_S_WAIT)
        t[0] = 0;
    else if (v.s.missed)
        lv_snprintf(t, sizeof t, tr(STR_SSTV_LINE_OF_LOST), v.s.line, rows, v.s.missed);
    else
        lv_snprintf(t, sizeof t, tr(STR_SSTV_LINE_OF), v.s.line, rows);
    set_text(v.line, t);
    lv_snprintf(t, sizeof t, tr(STR_SSTV_AUDIO_DB), (v.s.level10 - 5) / 10);
    set_text(v.level, t);
    x = (v.s.level10 + LEVEL_DB10) * INFO_W / LEVEL_DB10;
    x = x < 0 ? 0 : x > INFO_W ? INFO_W : x;
    if (x != v.fill_shown) {
        v.fill_shown = x;
        lv_obj_set_width(v.bar_fill, x);
    }
    if (v.viewing && !v.s.has)
        lv_snprintf(t, sizeof t, "%s", v.requested);
    else if (v.s.saved)
        lv_snprintf(t, sizeof t, "%s", v.s.name);
    else
        lv_snprintf(t, sizeof t, "%s", v.s.has ? tr(STR_SSTV_NOT_SAVED) : "");
    set_text(v.name, t);
    set_colour(v.name, v.s.saved ? UI_CYAN : UI_AMBER);
    if (v.s.busy & SSTV_J_SAVE)
        lv_snprintf(t, sizeof t, tr(STR_SSTV_SAVING));
    else if (v.s.busy & (SSTV_J_VIEW | SSTV_J_PHOTO))
        lv_snprintf(t, sizeof t, tr(STR_SSTV_READING));
    else if (v.viewing && !v.s.has)
        lv_snprintf(t, sizeof t, "%s", tr(STR_SSTV_ALBUM_BAD));
    else if (v.s.error)
        lv_snprintf(t, sizeof t, "%s", tr(STR_SSTV_TX_CARD_FAIL));
    else if (v.s.saved)
        lv_snprintf(t, sizeof t, "%s", tr(STR_SSTV_TX_DONE_CARD));
    else
        t[0] = 0;
    if (v.viewing && (!v.s.has || v.s.busy || strcmp(v.s.name, v.requested))) {
        lv_obj_add_flag(v.image, LV_OBJ_FLAG_HIDDEN);
        set_text(v.empty, v.s.busy ? tr(STR_SSTV_READING) : tr(STR_SSTV_ALBUM_BAD));
    } else if (v.px) {
        lv_obj_remove_flag(v.image, LV_OBJ_FLAG_HIDDEN);
        set_text(v.empty, "");
    }
    int variant = v.picking && sstv_has_variant(v.choice);
    const char *key = tr(STR_SSTV_SAVE);
    if (variant && sstv_avt90(v.choice)) {
        key = v.alternate ? "VIS x3" : "VIS x1";
        if (!v.s.error)
            lv_snprintf(t, sizeof t, "%s", v.alternate ? "VIS x3  /  MMSSTV" : "VIS x1  /  B-ICAT");
    } else if (variant) {
        key = v.alternate ? "nSSTV" : "B-ICAT";
        if (!v.s.error)
            lv_snprintf(t, sizeof t, "%s", v.alternate ? "7 / 3 / 60 / 30 ms" : "7 / 60 / 3 / 30 ms");
    }
    set_text(v.note, t);
    set_colour(v.note, v.s.error ? UI_RED : variant ? UI_FG : UI_DIM);

    set_text(v.save_text, key);
    set_colour(v.save_text, variant ? UI_CYAN : !v.picking && v.s.open && v.s.has && !v.s.saved ? UI_FG : UI_DIM);
    set_text(v.auto_text, sstv_rx_auto_on() ? tr(STR_SSTV_ON) : tr(STR_SSTV_OFF));
    set_colour(v.auto_text, sstv_rx_auto_on() ? UI_CYAN : UI_DIM);
    set_text(v.view_text, v.viewing == 1 ? tr(STR_SSTV_LIVE) : tr(STR_SSTV_RX_GALLERY));
    lv_snprintf(t, sizeof t, tr(STR_SSTV_GALLERY), v.s.njpg);
    set_text(v.album_key, v.viewing == 2 ? tr(STR_SSTV_LIVE) : t);
    set_colour(v.view_text, !v.picking && (v.viewing == 1 || (v.s.open && st != SSTV_S_RX)) ? UI_FG : UI_DIM);

    problem = radio_problem();
    if (sstv_tx_on_air()) {
        const struct sstv_tx_mode *m = &sstv_tx_modes[sstv_tx_choice()];
        int left = sstv_tx_sent_seconds() - (int)((xTaskGetTickCount() - v.sent_at) / pdMS_TO_TICKS(1000));

        lv_snprintf(t, sizeof t, tr(STR_SSTV_TX_SENDING), m->name, left > 0 ? left : 0);
        set_colour(v.status, UI_RED);
    } else if (v.picking) {
        if (sstv_tx_duration(v.choice, v.alternate) + 1 > sstv_tx_tot())
            lv_snprintf(t, sizeof t, tr(STR_SSTV_TX_NEED_TOT), sstv_tx_min_tot(v.choice, v.alternate));
        else
            lv_snprintf(t, sizeof t, tr_id(v.long_ok ? STR_SSTV_CONFIRM_LONG : STR_SSTV_TX_PICK),
                        sstv_tx_modes[v.choice].name, sstv_frame_seconds(v.choice, v.alternate));
        set_colour(v.status, UI_AMBER);
    } else if (confirming()) {
        lv_snprintf(t, sizeof t, tr(STR_SSTV_THE_PICTURE_IS_NOT));
        set_colour(v.status, UI_AMBER);
    } else {
        v.drop_at = 0;
        set_colour(v.status, problem && !v.viewing ? UI_AMBER : UI_DIM);
        if (v.viewing)
            lv_snprintf(t, sizeof t, "%s", tr(STR_SSTV_ALBUM_HELP));
        else if (problem)
            lv_snprintf(t, sizeof t, "%s", problem);
        else if (!v.s.on)
            lv_snprintf(t, sizeof t, tr(STR_SSTV_STARTING_THE_DECODER));
        else if (st == SSTV_S_RX && v.s.seconds)
            lv_snprintf(t, sizeof t, tr(STR_SSTV_RECEIVING_ABOUT_S_LEFT), v.s.seconds * (rows - v.s.line) / rows);
        else if (st == SSTV_S_LOST)
            lv_snprintf(t, sizeof t, tr(STR_SSTV_THE_SIGNAL_S_SYNC));
        else if (st == SSTV_S_DONE)
            lv_snprintf(t, sizeof t, tr(STR_SSTV_PICTURE_DONE_LISTENING_FOR));
        else
            lv_snprintf(t, sizeof t, tr(STR_SSTV_LISTENING_FOR_A_VIS));
    }
    set_text(v.status, t);
}

void sstv_ui_dial(int steps)
{
    int i;

    if (sstv_album_active()) {
        sstv_album_turn(steps);
        return;
    }
    if (v.root && v.picker.active) {
        if (steps)
            sstv_picker_turn(&v.picker, steps);
        return;
    }
    if (!v.root || busy() || !steps)
        return;
    if (v.picking) {
        v.long_ok = 0;
        v.pick_at = xTaskGetTickCount();
        v.alternate = 0;
        v.choice = ((v.choice + steps) % SSTV_TX_MODES + SSTV_TX_MODES) % SSTV_TX_MODES;
        return;
    }
    if (!v.viewing || !count())
        return;                         /* receiving: no slant or tuning knob in the decoder */
    i = v.sel + steps;
    i = i < 0 ? 0 : i >= count() ? count() - 1 : i;
    if (i != v.sel)
        show_file(i);
}

int sstv_ui_back(void)
{
    if (sstv_album_active()) {
        sstv_album_back();
        return 1;
    }
    if (v.root && v.transfer) {
        cancel_transfer(0);
        return 1;
    }
    if (sstv_tx_on_air()) {
        sstv_tx_stop();
        return 1;
    }
    if (v.root && v.picker.active) {
        mode_finish(-1);
        return 1;
    }
    if (v.root && v.picking) {
        unpick();                  /* nothing sent */
        return 1;
    }
    if (!v.root || !v.viewing)
        return 0;
    leave_view();
    return 1;
}

void sstv_ui_closed(void)
{
    sstv_album_close();
    sstv_tx_stop();                     /* no sending with the page gone */
    kit_photo_cancel();
    v.picker.active = 0;                /* kit_page_close has already deleted the whole tree */
    unpick();
    v.root = 0;
    v.px = 0;
    lv_image_cache_drop(&v.dsc);
    sstv_rx_on(0);
}
