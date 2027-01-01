/* Alternating, independently checked band-register snapshots. Card IO only
 * from the card owner at startup and controlled shutdown / app handover.
 * Corrupt records cannot move a receiver: every read is range-checked and
 * the radio driver revalidates the requested mode and frequency at recall. */
#define LOG_TAG "p2-bank"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "radio_ui.h"
#include "sd_paths.h"
#include "fat.h"
#include "p2_band.h"
#include "p2_clock.h"
#include "p2_edges.h"
#include "../modes/dstar.h"
#include "panel_if.h"
#include "tx_guard.h"
#include "hotspot.h"

#define BANK_V1 0x31423250u
struct bank {
    uint32_t version,seq;
    uint8_t selected[UI_BAND_KEYS], pad;
    struct p2_slot slot[UI_BAND_KEYS][P2_SLOTS];
    struct p2_clock_prefs clock;   /* formerly reserved, same size and CRC */
    struct p2_panel panel;  /* fat_load always transfers complete 512-byte sectors */
    uint32_t check;
};
_Static_assert(sizeof(struct bank)==512,"fixed P2 card record");
static struct bank state, tmp;
static unsigned dirty;
static int ready;
static uint32_t sum(const struct bank *b){return crc32(b,sizeof *b-4);}
static const char *path_for(unsigned gen){return gen&1 ? SDP_FUSION_REG_A:SDP_FUSION_REG_B;}
static int valid(int k,const struct p2_slot *s)
{
    return s->hz && s->mode<RADIO_MODES && radio_can_tune(s->hz) && radio_ui_band_key(s->hz)==k;
}
/* Separate records so a failed edge write never invalidates time or VFO
 * preferences. Only the card-owning task uses scratch below. */
#define EDGE_V1 0x31453350u
struct edge_file {
    uint32_t version,seq;
    struct p2_edge_prefs prefs;
    uint8_t reserved[500-sizeof(struct p2_edge_prefs)];
    uint32_t check;
};
_Static_assert(sizeof(struct edge_file)==512,"one sector per scope snapshot");
static struct p2_edge_prefs prefs;
static struct edge_file scratch;
static uint32_t edge_seq;
static int edge_dirty;
static const char *edge_name(uint32_t n) { return n&1?SDP_FUSION_EDGE_A:SDP_FUSION_EDGE_B; }
static int load_edge(uint32_t dir,unsigned n)
{
    uint32_t c,size;
    return !fat_find_in(dir,edge_name(n),0,&c,&size) && size==sizeof scratch &&
           !fat_load(c,size,(uint8_t *)&scratch,sizeof scratch) && scratch.version==EDGE_V1 &&
           (scratch.seq&1)==(n&1) && scratch.check==crc32(&scratch,sizeof scratch-4);
}
static void edge_init(void)
{
    prefs=(struct p2_edge_prefs){0};
    edge_seq=0;
    edge_dirty=0;
    uint32_t dir;
    if (sdp_new_dir(SDP_CONFIG,&dir)) return;
    int found=0;
    for(unsigned n=0;n<2;n++)
        if(load_edge(dir,n) && (!found || (int32_t)(scratch.seq-edge_seq)>0)) {
            found=1;
            edge_seq=scratch.seq;
            prefs=scratch.prefs;
        }
}
static void edge_flush(void)
{
    uint32_t dir;
    if (!edge_dirty || sdp_new_dir(SDP_CONFIG,&dir)) return;
    unsigned next=edge_seq+1;
    scratch=(struct edge_file){.version=EDGE_V1,.seq=next};
    taskENTER_CRITICAL();
    scratch.prefs=prefs;
    edge_dirty=0;
    taskEXIT_CRITICAL();
    uint32_t check=crc32(&scratch,sizeof scratch-4);
    scratch.check=check;
    if (fat_done(fat_write(dir,edge_name(next),(const uint8_t *)&scratch,sizeof scratch,0x5d9d,0)) ||
        !load_edge(dir,next) || scratch.seq!=next || scratch.check!=check) {
        edge_dirty=1;
        LOGW("P3 edges: read back failed");
        return;
    }
    edge_seq=next;
}
int p2_edge_last(int *center_khz)
{
    if (!ready) return -2;
    if (!center_khz || prefs.saved_fix<1 || prefs.saved_fix>2 ||
        !prefs.center_khz || prefs.center_khz>32256) return -1;
    *center_khz=prefs.center_khz;
    return prefs.saved_fix-1;
}
void p2_edge_mode(int fix,int center_khz)
{
    if (!ready || center_khz<1 || center_khz>32256) return;
    taskENTER_CRITICAL();
    if (prefs.saved_fix!=1+!!fix || prefs.center_khz!=center_khz) {
        prefs.center_khz=(uint16_t)center_khz;
        prefs.saved_fix=(uint8_t)(1+!!fix);
        edge_dirty=1;
    }
    taskEXIT_CRITICAL();
}
int p2_edge_read(int band,int index,uint32_t *lo,uint32_t *hi)
{
    if ((unsigned)band>=P2_EDGE_BANDS || index>=P2_EDGE_N || index < -1) return -1;
    if (index==-1) index=prefs.selected[band]<P2_EDGE_N?prefs.selected[band]:0;
    return p2_edge_decode(band,index,prefs.slot[band][index],lo,hi)?index:-1;
}
int p2_edge_write(int band,int index,uint32_t lo,uint32_t hi)
{
    uint32_t code=p2_edge_encode(band,lo,hi);
    if (!ready || !code || (unsigned)index>=P2_EDGE_N) return 0;
    taskENTER_CRITICAL();
    if (index!=prefs.selected[band] || code!=prefs.slot[band][index]) {
        prefs.slot[band][index]=code;
        prefs.selected[band]=(uint8_t)index;
        edge_dirty=1;
    }
    taskEXIT_CRITICAL();
    return 1;
}
void p2_bank_init(void)
{
    uint32_t dir,c,n;
    ready=0;
    dirty=0;
    state=(struct bank){.version=BANK_V1};
    if(!sdp_new_dir(SDP_CONFIG,&dir)) {
        int found=0;
        for(int i=0;i<2;i++) {
            if(fat_find_in(dir,path_for(i),0,&c,&n)||n!=sizeof tmp||
               fat_load(c,n,(uint8_t *)&tmp,sizeof tmp)||tmp.version!=BANK_V1||
               (tmp.seq&1)!=(unsigned)i||sum(&tmp)!=tmp.check)continue;
            if(!found || (int32_t)(tmp.seq-state.seq)>0){state=tmp;found=1;}
        }
        for(int k=0;k<UI_BAND_KEYS;k++) {
            if(state.selected[k]>=P2_SLOTS)state.selected[k]=0;
            for(int j=0;j<P2_SLOTS;j++)
                if(!valid(k,&state.slot[k][j])) {
                    state.slot[k][j].hz=0;   /* retain independent band preferences */
                    state.slot[k][j].mode=0;
                }
        }
    }
    _Static_assert(UI_BAND_KEYS>=PANEL_AGC_BANKS,"room for AGC banks");
    for(int k=0;k<PANEL_AGC_BANKS;k++)
        for(int p=0;p<3;p++) panel_agc_value[k][p]=state.slot[k][1].reserved[p];
    _Static_assert(UI_BAND_KEYS>=PANEL_DATA_N,"room for DATA widths");
    for(int k=0;k<PANEL_DATA_N;k++)
        panel_data_restore(k,state.slot[k][0].reserved[1],state.slot[k][2].reserved);
    _Static_assert(PANEL_DATA_N <= 4 && UI_BAND_KEYS > 4, "CSQL slot");
    uint8_t csql=state.slot[4][0].reserved[1];
    dstar_csql_code=csql<100?csql:0;
    edge_init();
    p2_clock_init(&state.clock);
    p2_panel_load(&state.panel);
    ready=1;
}
void p2_bank_flush(void)
{
    uint32_t dir,cl,n;
    if(!ready)return;
    edge_flush();
    if(radio.rx && !radio_tx.on && !p2_is_mem() && tx_guard_cp_vfo() && !hotspot_tuned())
        p2_bank_track(radio.hz,radio.mode);
    struct p2_time_info time;
    p2_clock_info(&time,(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS);
    if(memcmp(&time.cfg,&state.clock,sizeof state.clock)){
        state.clock=time.cfg;
        dirty=1;
    }
    struct p2_panel pf;
    p2_panel_save(&pf);
    if(memcmp(&pf,&state.panel,sizeof pf)){
        state.panel=pf;
        dirty=1;
    }
    for(int k=0;k<PANEL_AGC_BANKS;k++) for(int p=0;p<3;p++) {
        uint8_t next=panel_agc_value[k][p];
        if(state.slot[k][1].reserved[p]!=next) {
            state.slot[k][1].reserved[p]=next; dirty=1;
        }
    }
    for(int k=0;k<PANEL_DATA_N;k++) {
        uint8_t code[3];
        int on=panel_data_export(k,code);
        if(on!=state.slot[k][0].reserved[1] || memcmp(code,state.slot[k][2].reserved,3)) {
            state.slot[k][0].reserved[1]=(uint8_t)on;
            memcpy(state.slot[k][2].reserved,code,3);
            dirty=1;
        }
    }
    if (state.slot[4][0].reserved[1]!=dstar_csql_code) {
        state.slot[4][0].reserved[1]=dstar_csql_code; dirty=1;
    }
    if(!dirty || sdp_new_dir(SDP_CONFIG,&dir))return;
    taskENTER_CRITICAL();
    tmp=state;
    dirty=0;
    taskEXIT_CRITICAL();
    ++tmp.seq;
    tmp.check=sum(&tmp);
    const char *name=path_for(tmp.seq);
    unsigned gen=tmp.seq;
    uint32_t check=tmp.check;
    if(fat_done(fat_write(dir,name,(const uint8_t *)&tmp,sizeof tmp,0x5d9d,0)) ||
       fat_find_in(dir,name,0,&cl,&n) || n!=sizeof tmp ||
       fat_load(cl,n,(uint8_t *)&tmp,sizeof tmp) || tmp.seq!=gen ||
       tmp.check!=check || sum(&tmp)!=check) {
        dirty=1;
        LOGW("P2 band file: read back failed");
        return;
    }
    state.seq=gen;
}
void p2_bank_track(uint32_t hz,int mode)
{
    if(!ready||!hz||mode<0||mode>=RADIO_MODES||!radio_can_tune(hz))return;
    int k=radio_ui_band_key(hz);
    if(k<0||k>=UI_BAND_KEYS)return;
    taskENTER_CRITICAL();
    struct p2_slot *s=&state.slot[k][state.selected[k]];
    if(s->hz!=hz || s->mode!=mode) {
        s->hz=hz;
        s->mode=mode;
        dirty=1;
    }
    taskEXIT_CRITICAL();
}
int p2_bank_slot(int k)
{
    return ready && k>=0 && k<UI_BAND_KEYS && state.selected[k]<P2_SLOTS?state.selected[k]:0;
}
void p2_bank_select(int k,int slot)
{
    if(!ready||k<0||k>=UI_BAND_KEYS||slot<0||slot>=P2_SLOTS)return;
    taskENTER_CRITICAL();
    if(state.selected[k]!=slot){state.selected[k]=slot;dirty=1;}
    taskEXIT_CRITICAL();
}
int p2_bank_get(int k,int slot,struct p2_slot *out)
{
    if(!ready||k<0||k>=UI_BAND_KEYS||slot<0||slot>=P2_SLOTS||!out)return 0;
    taskENTER_CRITICAL();
    *out=state.slot[k][slot];
    taskEXIT_CRITICAL();
    return valid(k,out);
}

/* Per-mode tuning step for all modes above WFM. Legacy settings
 * reserve eight positions and are kept byte-identical. */
int p2_bank_step(int mode,int assign)
{
    _Static_assert(UI_BAND_KEYS>=RADIO_MODES-8,"room for tuning steps");
    if (!ready || mode<8 || mode>=RADIO_MODES) return 0;
    uint8_t *saved=&state.slot[mode-8][0].reserved[2];
    taskENTER_CRITICAL();
    if (assign>0 && assign<=255 && *saved!=assign) {
        *saved=(uint8_t)assign;
        dirty=1;
    }
    int value=*saved;
    taskEXIT_CRITICAL();
    return value;
}

/* One half-dB reference per band, independent of which register is active.
 * Zero in older snapshots means 'use the global reference from Settings'. */
int p2_band_ref2(int k,int fallback)
{
    if (!ready || k<0 || k>=UI_BAND_KEYS) return fallback;
    unsigned b=state.slot[k][0].reserved[0];
    return b>=1 && b<=81?(int)b-41:fallback;
}
int p2_band_ref2_set(int k,int half_db)
{
    if (!ready || k<0 || k>=UI_BAND_KEYS || half_db < -40 || half_db > 40) return 0;
    taskENTER_CRITICAL();
    uint8_t *b=&state.slot[k][0].reserved[0];
    if (*b!=half_db+41) { *b=(uint8_t)(half_db+41); dirty=1; }
    taskEXIT_CRITICAL();
    return 1;
}
