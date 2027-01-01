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
#include "tx_guard.h"
#include "hotspot.h"

#define BANK_V1 0x31423250u
struct bank {
    uint32_t version,seq;
    uint8_t selected[UI_BAND_KEYS], pad;
    struct p2_slot slot[UI_BAND_KEYS][P2_SLOTS];
    uint8_t reserved[124];  /* fat_load always transfers complete 512-byte sectors */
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
                if(!valid(k,&state.slot[k][j]))state.slot[k][j]=(struct p2_slot){0};
        }
    }
    ready=1;
}
void p2_bank_flush(void)
{
    uint32_t dir,cl,n;
    if(!ready)return;
    if(radio.rx && !radio_tx.on && !p2_is_mem() && tx_guard_cp_vfo() && !hotspot_tuned())
        p2_bank_track(radio.hz,radio.mode);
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
