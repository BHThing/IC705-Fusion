/* Stock panel controls for the same scope backend. No extra spectrum
 * source. A scope touch is a two-stage selection, based on a snapshot
 * of the visible window, never a request to transmit. */
enum { Z_REF=1, Z_ZOOM, Z_SET, Z_VIEW, Z_WIDTH, Z_GRID, Z_SPEED, Z_MARK, Z_RESET, Z_LESS, Z_MORE, Z_EDGE };
static struct {
    int id,kind,count[2],x;
    uint32_t centre,span,hz;
    int mode,rit;
    lv_obj_t *value,*options[4];
    uint8_t level[480];
} sw;
static const char *scope_rate(void) { return detail.speed==1?"MID":detail.speed==2?"SLOW":"FAST"; }
static const char *scope_marker(void) { return detail.marker==1?"TX":detail.marker==2?"OFF":"RX"; }

static int scope_ref2(void)
{
    int ref,db; scope_scale_saved(&ref,&db);
    return ref;
}
static void scope_ref_label(void)
{
    int n=scope_ref2();
    char t[24];
    lv_snprintf(t,sizeof t,"%s%d.%d dB",n<0?"-":n>0?"+":"", (n<0?-n:n)/2,(n&1)*5);
    sync_label(sw.value,t);
}
static void scope_ref_to(int n)
{
    save_scope_level(n);
    scope_apply();
    scope_ref_label();
}
static void scope_card_closed(void) { sw.id=0; sw.kind=0; }
static lv_obj_t *scope_card(int kind,int x,int y,int w,int h)
{
    lv_obj_t *p=ui_popup_open(x,y,w,h,"",scope_card_closed);
    if (!p) return 0;
    sw.id=ui_popup_id(); sw.kind=kind;
    sw.count[0]=sw.count[1]=0;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,8);p2_edge(p,F_EDGE);
    return p;
}
static void scope_reset_ref(lv_event_t *e)
{
    if (ui_press(e)==UI_PRESS_HOLD) scope_ref_to(0);
}
static void scope_ref_button(lv_event_t *e)
{
    scope_ref_to(scope_ref2()+(P2_ID(e)==Z_LESS?-1:1));
}
static void scope_ref_open(void)
{
    lv_obj_t *p=scope_card(Z_REF,64,76,352,128);
    if (!p) return;
    p2_label(p,"REF Level",16,F_TXT,-111,-40);
    sw.value=p2_label(p,"",22,F_ACC,57,-40);
    scope_ref_label();
    p2_button(p,8,49,61,44,F_BTN,"-",22,F_TXT,scope_ref_button,Z_LESS);
    p2_button(p,75,49,61,44,F_BTN,"+",22,F_TXT,scope_ref_button,Z_MORE);
    lv_obj_t *k=p2_button(p,142,49,92,44,F_BTN,"DEF",16,F_TXT,0,0);
    ui_press_bind(k,scope_reset_ref,Z_RESET);
    ui_popup_place_return(240,49,104,44);
    p2_label(p,P2("转动 MAIN · 长按 DEF 复位","Turn MAIN · Hold DEF to reset"),14,F_SUB,0,45);
}
/* EDGE edits are a transaction. The dial never tunes while this card is
 * open. Changes take effect only on ENT, after rechecking the band. */
enum { E_LOW=11,E_HIGH,E_CLEAR,E_OK,E_STEP,E_FIRST };
static struct {
    int k,index,which,step,digits;
    uint32_t v[2],low,high;
    lv_obj_t *field[2],*value[2],*tab[4],*step_text,*status;
} ed;
static int edge_step(void) { return ed.step==2?100:ed.step==1?10:1; }
static void edge_refresh(void)
{
    char s[44];
    for (int i=0;i<2;i++) {
        p2_fill(ed.field[i],ed.which==i?F_DEEP:F_BTN,5);
        lv_snprintf(s,sizeof s,"%u.%03u",ed.v[i]/1000,ed.v[i]%1000);
        sync_label(ed.value[i],s);
        lv_obj_set_style_text_color(ed.value[i],ui_c(ed.which==i?F_ACC:F_TXT),0);
    }
    for (int i=0;i<4;i++) p2_fill(ed.tab[i],i==ed.index?F_DEEP:F_BTN,5);
    lv_snprintf(s,sizeof s,"%d kHz",edge_step());
    sync_label(ed.step_text,s);
    int ok=!!p2_edge_encode(ed.k,ed.v[0],ed.v[1]);
    if (ok) lv_snprintf(s,sizeof s,"BW %u kHz",ed.v[1]-ed.v[0]);
    else lv_strlcpy(s,P2("边界或跨度无效","Check limits and width"),sizeof s);
    sync_label(ed.status,s);
    lv_obj_set_style_text_color(ed.status,ui_c(ok?F_MINT:F_WARM),0);
}
static void edge_next(void)
{
    ed.step=(ed.step+1)%3;
    ed.digits=0;
    edge_refresh();
}
static void edge_dial(int d)
{
    ed.digits=0;
    int64_t value=ed.v[ed.which]+(int64_t)d*edge_step();
    ed.v[ed.which]=value<ed.low?ed.low:value>ed.high?ed.high:(uint32_t)value;
    edge_refresh();
}
static void edge_reset(lv_event_t *e)
{
    if (ui_press(e)!=UI_PRESS_HOLD) return;
    ed.digits=0;
    p2_edge_decode(ed.k,ed.index,0,&ed.v[0],&ed.v[1]);
    edge_refresh();
}
static void edge_press(lv_event_t *e)
{
    int i=P2_ID(e);
    if (i==E_OK) {
        if (ed.k!=p2_edge_band(tuned())) {
            sync_label(ed.status,P2("频段已切换，请退出","Band changed · EXIT"));
            return;
        }
        if (p2_edge_write(ed.k,ed.index,ed.v[0],ed.v[1])) {
            scope_edge_apply(0);
            ui_popup_close();
        }
        return;
    }
    if (i>=0 && i<=9) {
        if (ed.digits>=6) return;
        unsigned n=ed.digits?ed.v[ed.which]:0;
        ed.v[ed.which]=n*10+(unsigned)i;
        ++ed.digits;
    } else {
        ed.digits=0;
        if (i==E_LOW || i==E_HIGH) ed.which=i==E_HIGH;
        if (i==E_CLEAR) ed.v[ed.which]=0;
        if (i==E_STEP) { edge_next(); return; }
        if (i>=E_FIRST && i<E_FIRST+4 && i-E_FIRST!=ed.index) {
            ed.index=i-E_FIRST;
            p2_edge_read(ed.k,ed.index,&ed.v[0],&ed.v[1]);
        }
    }
    edge_refresh();
}
static void scope_edge_open(void)
{
    int k=p2_edge_band(tuned());
    if (k<0) return;
    ed.k=k;
    ed.index=p2_edge_read(k,-1,&ed.v[0],&ed.v[1]);
    if (ed.index<0 || !p2_edge_limits(k,&ed.low,&ed.high)) return;
    lv_obj_t *p=scope_card(Z_EDGE,3,3,474,266);
    if (!p) return;
    ed.which=ed.step=ed.digits=0;
    char s[44];
    lv_snprintf(s,sizeof s,"FIX EDGE    %u - %u kHz",ed.low,ed.high);
    p2_label(p,s,16,F_TXT,-103,-112);
    p2_label(p,P2("输入单位  kHz","Enter kHz"),16,F_SUB,136,-112);
    for (int i=0;i<4;i++) {
        lv_snprintf(s,sizeof s,"%d",i+1);
        ed.tab[i]=p2_button(p,8+i*63,38,58,35,F_BTN,s,16,F_TXT,edge_press,E_FIRST+i);
    }
    for (int i=0;i<2;i++) {
        ed.field[i]=p2_button(p,8,79+i*47,247,42,F_BTN,0,0,0,edge_press,E_LOW+i);
        p2_label(ed.field[i],i?P2("上限","High"):P2("下限","Low"),16,F_SUB,-91,0);
        ed.value[i]=p2_label(ed.field[i],"",22,F_TXT,8,0);
        p2_label(ed.field[i],"MHz",14,F_SUB,97,0);
    }
    ed.status=p2_label(p,"",16,F_MINT,-106,50);
    p2_label(p,P2("按 MULTI 换步长 · 长按 DEF 复位","MULTI step · Hold DEF to reset"),14,F_SUB,-106,72);
    for (int i=0;i<12;i++) {
        int n=i==9?E_CLEAR:i==10?0:i==11?E_OK:i+1;
        if (n<10) lv_snprintf(s,sizeof s,"%d",n);
        p2_button(p,265+68*(i%3),38+56*(i/3),64,50,n==E_OK?F_ACC:F_BTN,
                  n==E_CLEAR?"CE":n==E_OK?"ENT":s,18,n==E_OK?F_INK:F_TXT,edge_press,n);
    }
    lv_obj_t *b=p2_button(p,8,220,82,39,F_BTN,0,0,0,edge_press,E_STEP);
    ed.step_text=p2_label(b,"",16,F_TXT,0,0);
    b=p2_button(p,95,220,67,39,F_BTN,"DEF",16,F_TXT,0,0);
    ui_press_bind(b,edge_reset,0);
    ui_popup_place_return(167,220,88,39);
    edge_refresh();
}
static void scope_set_refresh(void)
{
    int ref,row;
    char t[28]; scope_scale_saved(&ref,&row);
    sync_label(sw.options[0],scope_view_name(scope_view()));
    lv_snprintf(t,sizeof t,"%d dB",row);
    sync_label(sw.options[1],t);
    sync_label(sw.options[2],scope_rate());
    sync_label(sw.options[3],scope_marker());
}
static void scope_pick(lv_event_t *e)
{
    int i=P2_ID(e);
    if (i==Z_WIDTH) { ui_popup_close(); if (scope_fix_now()) scope_edge_open(); else open_span_popup(); return; }
    if (i==Z_REF) { ui_popup_close(); scope_ref_open(); return; }
    if (i==Z_VIEW) scope_next_view();
    if (i==Z_GRID) {
        struct settings s;
        settings_get(&s);
        s.scope_db_row=s.scope_db_row==2?10:scope_db_row_step(s.scope_db_row,1);
        settings_set(&s); scope_apply();
    }
    if (i==Z_SPEED) detail.speed=(detail.speed+1)%3;
    if (i==Z_MARK) detail.marker=(detail.marker+1)%3;
    scope_set_refresh();
}
static void scope_settings(void)
{
    lv_obj_t *p=scope_card(Z_SET,4,48,472,221);
    if (!p) return;
    p2_label(p,P2("频谱设置","Scope Set"),18,F_TXT,0,-87);
    int keys[]={Z_VIEW,Z_GRID,Z_SPEED,Z_MARK};
    const char *names[]={P2("显示方式","View"),P2("网格","Grid"),"SPEED","MARKER"};
    for (int i=0;i<4;i++) {
        lv_obj_t *k=p2_button(p,8+(i%2)*230,43+(i/2)*58,225,53,F_BTN,0,0,0,scope_pick,keys[i]);
        p2_label(k,names[i],16,F_TXT,-61,0);
        sw.options[i]=p2_label(k,"",16,F_ACC,46,0);
    }
    p2_button(p,8,163,197,47,F_BTN,"SPAN / EDGE",16,F_TXT,scope_pick,Z_WIDTH);
    p2_button(p,211,163,139,47,F_BTN,"REF",16,F_TXT,scope_pick,Z_REF);
    ui_popup_place_return(356,163,107,47);
    scope_set_refresh();
}
static int scope_input(const struct input_event *e)
{
    if (!sw.id || sw.id!=ui_popup_id() || e->type==INPUT_TOUCH) return 0;
    if (e->type==INPUT_DIAL) {
        if (e->id==DIAL_AF) return 0;
        if ((sw.kind==Z_REF || sw.kind==Z_EDGE) && (e->id==DIAL_MAIN || e->id==DIAL_MULTI)) {
            int *c=&sw.count[e->id==DIAL_MULTI];
            *c+=e->value;
            if (*c/4 && sw.kind==Z_EDGE) edge_dial(*c/4);
            else if (*c/4) scope_ref_to(scope_ref2()+*c/4);
            *c%=4;
        }
    } else if (e->type==INPUT_KEY && e->id==KEY_EXIT && e->value) ui_popup_close();
    else if (e->type==INPUT_KEY && e->id==KEY_MULTI_PUSH && e->value && sw.kind==Z_EDGE) edge_next();
    return 1;
}
static void zoom_paint(lv_event_t *e)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_layer_t *l=lv_event_get_layer(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=ui_c(F_EDGE);
    for (int i=1;i<12;i++) {
        lv_area_t grid={a.x1+32*i,a.y1,a.x1+32*i,a.y2};
        lv_draw_rect(l,&d,&grid);
    }
    for (int i=0;i<96;i++) {
        int y=sw.level[sw.x+i]*(a.y2-a.y1)/255;
        d.bg_color=ui_c(i==48?F_WARM:F_ACC);
        lv_area_t col={a.x1+4*i,i==48?a.y1:a.y2-y,a.x1+4*i+2,a.y2};
        lv_draw_rect(l,&d,&col);
    }
}
static int64_t scope_at(int x4)
{
    return (int64_t)sw.centre + ((int64_t)sw.span*(sw.x*4+x4-960))/1920;
}
static void zoom_tune(lv_event_t *e)
{
    lv_area_t a; lv_point_t p;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_indev_get_point(lv_indev_active(),&p);
    int64_t f=scope_at(clamp(p.x-a.x1,0,383))-sw.rit;
    ui_popup_close();
    if (!free_receiver() || calling.index || sw.hz!=tuned() || sw.mode!=tuned_mode() ||
        sw.rit!=(rit_on_now()?rit_now():0) || f<=0 || f>0xffffffffLL) return;
    int64_t step=fine_hz && fine_ok(sw.mode)?1:10;
    f=(f+step/2)/step*step;
    if (f>0xffffffffLL || !radio_can_tune((uint32_t)f) || !radio_mode_ok(sw.mode,(uint32_t)f)) return;
    radio_request((uint32_t)f,-1);
}
static void scope_touch(lv_event_t *e)
{
    if (!scope_on || !scope || detail.outside || !free_receiver() || calling.index || ui_popup_is_open() ||
        p2_meters_active() || menu_ui_is_open()) return;
    lv_area_t a; lv_point_t pt;
    lv_indev_get_point(lv_indev_active(),&pt);
    lv_obj_get_coords(scope,&a);
    if (pt.y<a.y1+UI_SCOPE_HEAD_H || pt.y>a.y2-UI_SCOPE_AXIS_H) return;
    if (!ui_scope_copy(scope,sw.level,&sw.centre,&sw.span)) return;
    sw.hz=tuned(); sw.mode=tuned_mode();
    sw.rit=rit_on_now()?rit_now():0;
    sw.x=clamp(pt.x-a.x1-48,0,384);
    lv_obj_t *p=scope_card(Z_ZOOM,38,72,404,149);
    if (!p) return;
    p2_label(p,P2("点选信号调谐","Touch to tune"),16,F_TXT,-120,-53);
    int64_t centre=scope_at(192);
    uint32_t f=centre<0?0:centre>0xffffffffLL?0xffffffffu:(uint32_t)centre;
    char t[40];
    lv_snprintf(t,sizeof t,"%u.%03u.%03u MHz",(unsigned)(f/1000000),(unsigned)(f/1000%1000),(unsigned)(f%1000));
    p2_label(p,centre<0 || centre>0xffffffffLL?"---":t,16,F_WARM,86,-53);
    lv_obj_t *trace=p2_box(p,10,37,384,63,F_BG,0);
    lv_obj_add_flag(trace,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(trace,zoom_paint,LV_EVENT_DRAW_MAIN,0);
    lv_obj_add_event_cb(trace,zoom_tune,LV_EVENT_SHORT_CLICKED,0);
    ui_popup_place_return(309,105,85,37);
    lv_snprintf(t,sizeof t,"x4   %u Hz / div",(unsigned)((sw.span+30u)/60u));
    p2_label(p,t,14,F_SUB,-67,48);
}
