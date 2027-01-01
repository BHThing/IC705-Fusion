/* Short, pre-rendered radio prompts. Output is always local RX playback.
 * Do not use the generated-TX path, change the input or interrupt a DV
 * decoder that owns the SHARC sound line. No speech engine on the radio. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "radio.h"
#include "dsp.h"
#include "play_tx.h"
#include "replay_buf.h"
#include "replay.h"
#include "vmem.h"
#include "gen_tx.h"
#include "morse_play.h"
#include "p2_voice.h"
#include "p2_voice.inc"

enum { CHUNK=80, SPACE=255, LETTER=22, IDLE=0, QUEUE, PLAY, STOP };
static struct {
    uint8_t list[38];
    int n,pos,code,limit,gap,drain,polls;
    struct replay_adpcm ima;
    struct replay_up up;
    int16_t s48[CHUNK*REPLAY_UP];
    volatile int state;
    int own;
} v;
static int available(void)
{
    if (!dsp_from_sd || !radio.rx || radio_tx.on || radio_ptt_held() ||
        RADIO_MODE_DV(radio.mode) || RADIO_MODE_FDV(radio.mode) ||
        replay_playing() || gen_tx_state()!=GEN_TX_IDLE || morse_play_busy()) return 0;
    struct vmem_status mem;
    vmem_status(&mem);
    return mem.state==VM_NONE;
}
int p2_voice_busy(void) { return v.state!=IDLE; }
void p2_voice_stop(void) { if (p2_voice_busy()) v.state=STOP; }
static void add(int i)
{
    if (v.n<(int)sizeof v.list) v.list[v.n++]=(uint8_t)i;
}
int p2_voice_say(uint32_t hz,int mode,int zh,int fine)
{
    static const char *const names[RADIO_MODES]={
        [RADIO_LSB]="LSB",[RADIO_USB]="USB",[RADIO_CW]="CW",[RADIO_CWR]="CWR",
        [RADIO_RTTY]="RTTY",[RADIO_RTTYR]="RTTYR",[RADIO_AM]="AM",
        [RADIO_FM]="FM",[RADIO_WFM]="WFM",[RADIO_DV]="D*",
        [RADIO_DMR]="DMR",[RADIO_YSF]="C4FM",[RADIO_P25]="P25",
        [RADIO_M17]="M17",[RADIO_NXDN48]="NXDN-",[RADIO_NXDN96]="NXDN",
        [RADIO_FDV]="+DV"
    };
    if ((unsigned)mode>=RADIO_MODES || !names[mode] || !hz || hz>=1000000000 ||
        p2_voice_busy() || !available()) return 0;
    int offset=zh?11:0;
    v.n=0;
    for (uint32_t factor=100000000;factor>=(fine?1u:10u);factor/=10) {
        if (factor>1000000 && hz<factor) continue;
        add(offset+hz/factor%10);
        if (factor==1000000) add(offset+10);
    }
    add(SPACE);
    for (const char *p=names[mode];*p;p++) {
        if (*p>='0' && *p<='9') add(offset+*p-'0');
        else if (*p=='*'||*p=='+'||*p=='-')
            add(LETTER+sizeof(voice_letters)-1+(*p=='*'?0:*p=='+'?1:2));
        else for (int i=0;voice_letters[i];i++)
            if (voice_letters[i]==*p) { add(LETTER+i); break; }
    }
    taskENTER_CRITICAL();
    v.state=QUEUE;
    taskEXIT_CRITICAL();
    return 1;
}
static int decode(int16_t *pcm)
{
    for (int i=0;i<CHUNK;i++) {
        if (v.gap) { --v.gap; pcm[i]=0; continue; }
        if (v.code>=v.limit) {
            if (v.pos>=v.n) {
                memset(pcm+i,0,(CHUNK-i)*sizeof *pcm);
                return 1;
            }
            int id=v.list[v.pos++];
            if (id==SPACE || id>=(int)(sizeof voice_start/sizeof voice_start[0])-1) {
                v.gap=1300; pcm[i]=0; continue;
            }
            v.code=2*voice_start[id]; v.limit=2*voice_start[id+1];
            v.ima=(struct replay_adpcm){0};
        }
        int a=voice_data[v.code>>1]>>(4*(v.code&1));
        pcm[i]=(int16_t)replay_adpcm_decode(&v.ima,a&15);
        if (++v.code==v.limit) v.gap=260;
    }
    return 0;
}
static void finish(void)
{
    if (v.own) radio_replay_audio(0);
    v.own=0;
    v.state=IDLE;
}
void p2_voice_poll(void)
{
    int state=v.state;
    if (state==IDLE) return;
    if (state==STOP || !available()) { finish(); return; }
    if (state==QUEUE) {
        v.pos=v.code=v.limit=v.gap=v.drain=v.polls=0;
        memset(&v.up,0,sizeof v.up);
        play_audio_start();
        radio_replay_audio(1);
        v.own=1;
        if (v.state==QUEUE) v.state=PLAY;
    }
    if (++v.polls>=1300) { finish(); return; }
    if (v.drain) {
        if (play_ahead_ms()<=0 || ++v.drain>=20) finish();
        return;
    }
    int16_t pcm[CHUNK];
    for (int k=0;k<6 && play_ahead_ms()<40;k++) {
        if (v.state==STOP || radio_tx.on) { finish(); return; }
        int done=decode(pcm);
        replay_up6(&v.up,pcm,CHUNK,v.s48);
        if (play_audio_put(v.s48,CHUNK*REPLAY_UP)<=0) { finish(); return; }
        if (done) { v.drain=1; return; }
    }
}
