/* IM 2-7, 4-3, 4-4, 4-8..9. Short presses select. The press on
 * WIDTH changes its setting but leaves MULTI on the notch centre. */
enum { X_NB=M_PLACES, X_DEPTH, X_BLANK, X_NR, X_POS, X_WIDTH, X_GAIN, X_ANTI, X_DELAY,
       X_BK, X_COUNT };
static int multi_aux;
static const char *adjust_name(int id)
{
    static const char *const short_name[X_COUNT]={
        [X_NB]="NB LEV",[X_DEPTH]="NB DEP",[X_BLANK]="NB WID",[X_NR]="NR LEV",
        [X_POS]="NOTCH",[X_WIDTH]="WIDTH",[X_GAIN]="VOX G",[X_ANTI]="A-VOX",
        [X_DELAY]="VOX D",[X_BK]="BKIN D"
    };
    return id>=M_PLACES && id<X_COUNT?short_name[id]:"";
}
static void adjust_item(struct ui_multi_item *it,int id,const struct settings *s)
{
    int n=0,limit=100,percent=0;
    *it=(struct ui_multi_item){.level=-1};
    switch(id) {
    case X_NB:  it->name="NB LEVEL"; n=voice_set_nb_level(s); percent=1; break;
    case X_DEPTH: it->name="DEPTH"; n=voice_set_nb_depth(s); limit=10; break;
    case X_BLANK: it->name="WIDTH"; n=voice_set_nb_width(s); break;
    case X_NR: it->name="NR LEVEL"; n=voice_set_nr_level(s); limit=15; break;
    case X_POS:
        it->name="POSITION";
        lv_snprintf(it->value,sizeof it->value,"%d Hz",panel_notch_hz);
        it->level=(panel_notch_hz-100)/49; return;
    case X_WIDTH:
        it->name="WIDTH";
        lv_snprintf(it->value,sizeof it->value,"%s",panel_notch_width==2?"NAR":panel_notch_width==1?"MID":"WIDE");
        return;
    case X_GAIN: it->name="VOX GAIN"; n=vox_gain(); percent=1; break;
    case X_ANTI: it->name="ANTI VOX"; n=vox_anti(); percent=1; break;
    case X_DELAY:
        it->name="VOX DELAY"; n=vox_delay(); it->level=n*100/VOX_DELAY_MAX;
        lv_snprintf(it->value,sizeof it->value,"%d.%d s",n/10,n%10);
        return;
    case X_BK:
        it->name="BK-IN DELAY"; n=radio_key.delay10; it->level=(n-20)*100/110;
        lv_snprintf(it->value,sizeof it->value,"%d.%d",n/10,n%10);
        return;
    default:return;
    }
    it->level=n*100/limit;
    lv_snprintf(it->value,sizeof it->value,percent?"%d%%":"%d",n);
}
static void adjust_values(void)
{
    struct settings s;
    settings_get(&s);
    unsigned n=multi_aux==X_NB || multi_aux==X_GAIN?3:multi_aux==X_POS?2:1;
    for (unsigned k=0;k<UI_MULTI_PLACES;k++)
        adjust_item(&multi[k],k<n?multi_aux+(int)k:0,&s);
}
struct adjust_step { int id, step; };
static int adjust_setting(struct settings *s,void *arg)
{
    struct adjust_step *change=arg;
    int steps=change->step, n, req, mode;
    switch(change->id) {
    case X_NB: n=clamp(voice_set_nb_level(s)+steps,0,100); req=VOICE_REQ_NB_LEVEL; break;
    case X_DEPTH: n=clamp(voice_set_nb_depth(s)+steps,1,10); req=VOICE_REQ_NB_DEPTH; break;
    case X_BLANK: n=clamp(voice_set_nb_width(s)+steps,1,100); req=VOICE_REQ_NB_WIDTH; break;
    case X_NR: n=clamp(voice_set_nr_level(s)+steps,0,15); req=VOICE_REQ_NR_LEVEL; break;
    case X_GAIN:
        vox_set_gain(vox_gain()+steps);
        s->vox_gain=(uint8_t)vox_saved(vox_gain()); return 1;
    case X_ANTI:
        vox_set_anti(vox_anti()+steps);
        s->vox_anti=(uint8_t)vox_saved(vox_anti()); return 1;
    case X_DELAY:
        vox_set_delay(vox_delay()+steps);
        s->vox_delay=(uint8_t)vox_saved(vox_delay()); return 1;
    case M_COMP:
        s->comp_on=s->comp_on!=1; radio_comp_on=s->comp_on; return 1;
    case M_MONITOR:
        n=!voice_set_monitor(s);req=VOICE_REQ_MONITOR;break;
    default:return 0;
    }
    return voice_set_take(s,VOICE_REQ(req,0,n),&mode);
}
static void adjust_by(int id,int steps)
{
    if (!radio.rx || radio_tx.on || !steps || multi_mode!=tuned_mode()) return;
    if (id==X_POS)
        panel_notch_hz=clamp(panel_notch_hz+10*steps,100,5000);
    else if (id==X_WIDTH)
        panel_notch_width=(panel_notch_width+1)%3;
    else if (id==X_BK) {
        radio_key.delay10=clamp(radio_key.delay10+steps,20,130);
        radio_ui_keyer_save();
    } else {
        struct adjust_step change={id,steps};
        settings_update(adjust_setting,&change);
    }
}
static void adjust_open(int id)
{
    if (!radio.rx || radio_tx.on || multi_mode!=tuned_mode()) return;
    multi_aux=id;
    multi_counts=0;
    adjust_values();
    ui_multi_popup_open(multi,multi_adjust,multi_assign,multi_tap);
}
static int multi_tap(int k)
{
    multi_counts=0;
    if (multi_mode!=tuned_mode() || radio_tx.on) return 1;
    if (multi_aux) {
        if (multi_aux+k!=X_WIDTH) return 0;
        adjust_by(X_WIDTH,1); adjust_values();
        ui_multi_popup_refresh();
        return 1;
    }
    int id=multi_place(multi_mode,k);
    if (id==M_COMP || id==M_MONITOR) {
        adjust_by(id,1);
        multi_values();
    } else if (id==M_TPF) {
        struct settings s;
        multi_settings(&s);
        multi_adjust(k,s.tpf? -1:1);
    }
    return 0;
}
static void adjust_note(int id,int steps)
{
    struct settings s;
    struct ui_multi_item it;
    char note[48];
    adjust_by(id,steps);
    settings_get(&s);
    adjust_item(&it,id,&s);
    lv_snprintf(note,sizeof note,"%s  %s",adjust_name(id),it.value);
    menu_ui_note(note);
}

static struct {
    int id,mode,which,turns;
    lv_obj_t *tile[3],*value[3];
} agc_panel;
static void agc_paint(void)
{
    static const int tenths[]={1,2,3,5,8,12,16,20,25,30,40,50,60,70,80};
    for (int i=0;i<3;i++) {
        char t[20];
        int code=panel_agc_code(agc_panel.mode,i);
        if(code<15) lv_snprintf(t,sizeof t,"%d.%d s",tenths[code]/10,tenths[code]%10);
        else lv_snprintf(t,sizeof t,"OFF");
        lv_label_set_text(agc_panel.value[i],t);
        p2_fill(agc_panel.tile[i],i==agc_panel.which?F_DEEP:F_BTN,7);
        lv_obj_set_style_text_color(agc_panel.value[i],ui_c(i==agc_panel.which?F_ACC:F_TXT),0);
    }
}
static void agc_closed(void) { agc_panel.id=0; }
static int agc_valid(void)
{
    return radio.rx && !radio_tx.on && dsp_from_sd && agc_panel.mode==tuned_mode() &&
           agc_panel.mode==radio.mode && radio_func_ok(RADIO_FUNC_AGC,agc_panel.mode);
}
static void agc_change(int steps,int reset)
{
    if (!agc_valid()) { ui_popup_close(); return; }
    panel_agc_step(agc_panel.mode,agc_panel.which,steps,reset);
    radio_want_agc=agc_panel.which;    /* the radio task re-sends the 23 word */
    agc_paint();
}
static void agc_pick(lv_event_t *e)
{
    agc_panel.turns=0;
    agc_panel.which=P2_ID(e);
    agc_change(0,0);
}
static void agc_default(lv_event_t *e)
{
    if(ui_press(e)==UI_PRESS_HOLD) agc_change(0,1);
}
static void agc_show(void)
{
    if(!dsp_from_sd || panel_agc_bank(tuned_mode())<0) return;
    lv_obj_t *p=ui_popup_open(9,124,462,144,"",agc_closed);
    if(!p) return;
    agc_panel.id=ui_popup_id();
    agc_panel.mode=tuned_mode();
    agc_panel.which=clamp(agc_now(),0,2);
    agc_panel.turns=0;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,9); p2_edge(p,F_EDGE);
    p2_label(p,P2("AGC 时间常数","AGC time constant"),18,F_TXT,-124,-51);
    static const char *names[]={"FAST","MID","SLOW"};
    for (int i=0;i<3;i++) {
        lv_obj_t *t=agc_panel.tile[i]=p2_button(p,8+112*i,40,107,64,F_BTN,0,0,0,agc_pick,i);
        p2_label(t,names[i],16,F_TXT,0,-13);
        agc_panel.value[i]=p2_label(t,"",18,F_ACC,0,14);
    }
    lv_obj_t *k=p2_button(p,346,40,107,64,F_BTN,"DEF",18,F_TXT,0,0);
    ui_press_bind(k,agc_default,0);
    p2_label(p,P2("转动 MAIN · 长按 DEF 复位","Turn MAIN · Hold DEF to reset"),14,F_SUB,-28,51);
    ui_popup_place_return(365,4,89,33);
    agc_paint();
}
static int agc_input(const struct input_event *e)
{
    if (!agc_panel.id || agc_panel.id!=ui_popup_id() || e->type==INPUT_TOUCH) return 0;
    if (e->type==INPUT_DIAL) {
        if (e->id==DIAL_AF) return 0;
        if (e->id==DIAL_MAIN) {
            agc_panel.turns+=e->value;
            if(agc_panel.turns/4) agc_change(agc_panel.turns/4,0);
            agc_panel.turns%=4;
        }
    } else if (e->type==INPUT_KEY && e->id==KEY_EXIT && e->value) ui_popup_close();
    return 1;
}
