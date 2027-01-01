#include "panel_if.h"
#include "filpreset.h"
#include "passband.h"

volatile int panel_pbt2[RADIO_MODES];

/* IM 13-6. Preserve legacy 0 (high) and 1 (disabled).
 * Multiply the count so 8.33 kHz remains the exact 25/3 kHz grid. */
int panel_step_factor(int setting,unsigned step,int fast)
{
    if (!fast || setting==1 || !step) return 1;
    return setting==2 || step>=5000u?2:5;
}

int panel_monitor(int mode,int held,int rx,int tx,int rit,int dtx,int split,int duplex)
{
    if (!held || !rx || tx || mode<0 || mode>=RADIO_MODES ||
        RADIO_MODE_DV(mode) || RADIO_MODE_FDV(mode)) return 0;
    return rit || (!dtx && !split && !duplex);
}

/* DATA is a receive profile for each analogue voice mode. It is not a
 * source of PTT: generated audio and PC audio retain their own explicit
 * arming, source ownership, input-level limits and stop conditions. */
static const int data_modes[PANEL_DATA_N]={RADIO_LSB,RADIO_USB,RADIO_AM,RADIO_FM};
static volatile uint8_t data_on[PANEL_DATA_N],data_code[PANEL_DATA_N][3];
int panel_data_bank(int mode)
{
    for (int i=0;i<PANEL_DATA_N;i++) if (data_modes[i]==mode) return i;
    return -1;
}
int panel_data_on(int mode)
{
    int i=panel_data_bank(mode);
    return i>=0 && data_on[i];
}
int panel_data_toggle(int mode)
{
    int i=panel_data_bank(mode);
    if (i<0) return -1;
    return data_on[i]=!data_on[i];
}
int panel_data_nominal(int mode,int slot)
{
    static const int hz[3]={3000,1200,500};
    return (mode==RADIO_USB || mode==RADIO_LSB) && slot>=0 && slot<3 &&
           panel_data_on(mode)?hz[slot]:0;
}
int panel_data_code(int mode,int slot,int ordinary)
{
    int i=panel_data_bank(mode);
    if (i<0 || !data_on[i] || slot<0 || slot>=3) return ordinary;
    int chosen=data_code[i][slot], hz=panel_data_nominal(mode,slot);
    return chosen?chosen:hz?panel_if_code(mode,hz):0;
}
int panel_data_change(int mode,int slot,int code)
{
    int i=panel_data_bank(mode);
    if (i<0 || !data_on[i] || slot<0 || slot>=3 || code<0 || code>255 ||
        (code && !panel_if_decode(mode,code))) return 0;
    data_code[i][slot]=(uint8_t)code;
    return 1;
}
void panel_data_restore(int i,int on,const uint8_t code[3])
{
    if (i<0 || i>=PANEL_DATA_N) return;
    data_on[i]=on==1;
    for (int k=0;k<3;k++)
        data_code[i][k]=panel_if_decode(data_modes[i],code[k])?code[k]:0;
}
int panel_data_export(int i,uint8_t code[3])
{
    if (i<0 || i>=PANEL_DATA_N) return 0;
    for (int k=0;k<3;k++) code[k]=data_code[i][k];
    return data_on[i];
}

volatile int panel_notch_preferred=1, panel_notch_hz=1000, panel_notch_width=1;
int panel_notch_modes(int mode)
{
    switch (mode) {
    case RADIO_LSB: case RADIO_USB: case RADIO_AM: return 3;
    case RADIO_CW: case RADIO_CWR: case RADIO_RTTY: case RADIO_RTTYR: return 2;
    case RADIO_FM: return 1;
    default: return 0;
    }
}
int panel_notch_kind(int mode,int on)
{
    if (!on) return 0;
    int mask=panel_notch_modes(mode);
    return mask==3 ? (panel_notch_preferred==2?2:1):mask;
}

/* IM 4-5. Storage 0=default, 1=OFF, 2..16=0.1..8 seconds.
 * The 23 word to our DSP carries the zero-based time index or 0xff. */
volatile uint8_t panel_agc_value[PANEL_AGC_BANKS][3];
int panel_agc_bank(int m)
{
    switch(m) {
    case RADIO_LSB: case RADIO_USB: return 0;
    case RADIO_CW: case RADIO_CWR: return 1;
    case RADIO_RTTY: case RADIO_RTTYR: return 2;
    case RADIO_AM: return 3;
    default: return -1;
    }
}
int panel_agc_code(int m,int sel)
{
    static const uint8_t base[PANEL_AGC_BANKS][3]={{2,7,12},{0,3,5},{0,3,5},{9,11,13}};
    int k=panel_agc_bank(m);
    if(k<0 || sel<0 || sel>2) return 0;
    int x=panel_agc_value[k][sel];
    if(x==1) return 255;
    if(x<2 || x>16 || (k==3 ? x<4 : x>14)) return base[k][sel];
    return x-2;
}
void panel_agc_step(int m,int sel,int steps,int reset)
{
    int k=panel_agc_bank(m);
    if(k<0 || sel<0 || sel>2) return;
    if(reset) { panel_agc_value[k][sel]=0; return; }
    int x=panel_agc_code(m,sel), lo=k==3?2:0;
    int i=(x==255?0:x-lo+1)+(steps>13?13:steps< -13?-13:steps);
    panel_agc_value[k][sel]=i<1?1:(i>13?13:i)+lo+1;
}

int panel_if_mode(int m) { return m==RADIO_RTTYR ? RADIO_RTTY : m; }
int panel_if_step(int m) { return m==RADIO_AM?200:50; }

int panel_if_count(int mode)
{
    switch (filp_group(panel_if_mode(mode))) {
    case FILP_SSB: case FILP_CW: return 41; /* 50..500,600..3600 */
    case FILP_RTTY: return 32;               /* 50..500,600..2700 */
    case FILP_AM: return 50;                 /* 200..10000 */
    default: return 0;
    }
}
int panel_if_width(int m,int pos)
{
    if (pos<0 || pos>=panel_if_count(m)) return 0;
    if (m==RADIO_AM) return (pos+1)*200;
    return pos<10 ? (pos+1)*50 : (pos-4)*100;
}
int panel_if_turn(int m,int width,int steps)
{
    int n=panel_if_count(m),pos=0;
    if (!n || !steps) return width;
    while (pos<n-1 && panel_if_width(m,pos)<width) ++pos;
    /* A legacy extended width can be wider than the last OEM slot. */
    if (steps<0 && panel_if_width(m,pos)<width) ++pos;
    if (steps>n) steps=n;
    if (steps< -n) steps=-n;
    pos+=steps;
    return panel_if_width(m,pos<0?0:pos>=n?n-1:pos);
}
int panel_if_code(int m,int hz)
{
    m=panel_if_mode(m);
    int old=filp_find(m,hz);
    if (old>=0) return old+1;
    for (int i=0;i<panel_if_count(m);i++)
        if (panel_if_width(m,i)==hz) return IF_FINE_CODE+i;
    return -1;
}
int panel_if_decode(int m,int code)
{
    if (code<1 || code>255) return 0;
    m=panel_if_mode(m);
    return code>=IF_FINE_CODE?panel_if_width(m,code-IF_FINE_CODE):filp_width(m,code-1);
}

/* Exact 20/21 words from the existing IC-705 mode table. Radio and
 * simulator share this table. Unchanged slots go out bit for bit. */
uint32_t panel_if_stock(int m,int f)
{
    static const uint32_t table[7][RADIO_FILTERS]={
        [RADIO_LSB]={0x20C280C8,0x20C280A0,0x20C28078,0x20C2986C,0x20C2B060},
        [RADIO_USB]={0x208280C8,0x208280A0,0x20828078,0x2082986C,0x2082B060},
        [RADIO_CW]={0x2042983C,0x2103C20A,0x2103C205},
        [RADIO_CWR]={0x2042983C,0x2103C20A,0x2103C205},
        [RADIO_RTTY]={0x2042D088,0x210DD20A,0x210DD205},
        [RADIO_AM]={0x200118B4,0x20019078,0x2002083C},
        [RADIO_FM]={0x21000027,0x2100001D,0x21000017}
    };
    m=panel_if_mode(m);
    if (m==RADIO_DV) m=RADIO_FM;
    return m>=0 && m<=RADIO_FM && f>=0 && f<RADIO_FILTERS ? table[m][f] : 0;
}
/* lo is in 12.5 Hz, hi in 25 Hz. Preserve the word and sideband flags. */
static uint32_t make20(uint32_t w,int lo,int hi)
{
    int l=0x280+lo*2/25;
    if (l<0 || l>1023 || hi<0 || hi>6375 || lo>=hi) return w;
    return (w&0xfffc0000u)|((uint32_t)l<<8)|(uint32_t)(hi/25);
}
uint32_t panel_if_base(int m,int f,int code)
{
    uint32_t w=panel_if_stock(m,f);
    int hz=panel_if_decode(m,code),lo,hi;
    m=panel_if_mode(m);
    if (!w || !hz || !passband_edges(w,&lo,&hi) || hi-lo==hz) return w;
    if ((m==RADIO_LSB || m==RADIO_USB) && f<2) return w;
    if (m==RADIO_AM) return make20(w,-hz/2,hz/2);
    if (m==RADIO_LSB || m==RADIO_USB) {
        lo=1500-hz/2;
        if (lo<0) lo=0;
        return make20(w,lo,lo+hz);
    }
    /* CW/RTTY: keep the radio's own stock word when it has the width,
     * otherwise use the narrow centre in 0.625 Hz and a 50 Hz count. */
    for (int k=0;k<3;k++) {
        uint32_t original=panel_if_stock(m,k);
        if (passband_edges(original,&lo,&hi) && hi-lo==hz) return original;
    }
    return (panel_if_stock(m,1)&0xffffff00u)|(uint32_t)(hz/50);
}

uint32_t panel_if_clip(int m,uint32_t w,int hpf,int lpf)
{
    int lo,hi;
    if ((m!=RADIO_LSB && m!=RADIO_USB) || (!hpf && !lpf) ||
        !passband_edges(w,&lo,&hi)) return w;
    /* The legacy tone-control helper enforces 100 Hz. Do not double
     * an intentionally selected 50 Hz BPF. */
    if (hi-lo>=PASSBAND_MIN_W) return passband_word(w,hpf,lpf);
    if (hpf>0 && lo<hpf) return make20(w,hpf,hpf+50);
    if (lpf>0 && hi>lpf) return make20(w,lpf-50,lpf);
    return w;
}

static int limit(int x,int lo,int hi)
{
    return x<lo?lo:x>hi?hi:x;
}
uint32_t panel_if_twin(int m,uint32_t w,int a,int b,struct panel_edges *out)
{
    int lo=0,hi=0,step=panel_if_step(m);
    struct panel_edges e={0};
    if (!passband_edges(w,&lo,&hi)) {
        if (out) *out=e;
        return w;
    }
    e.lo=lo; e.hi=hi; e.width=hi-lo;
    if (panel_if_count(m) && (a||b)) {
        int min=-PASSBAND_SHIFT_MAX,max=PASSBAND_SHIFT_MAX;
        /* Keep AM's carrier within the overlap, and stay inside the
         * representable range of the two command formats. */
        if (m==RADIO_AM) {
            int side=(e.width/2-100)/step*step;
            if (side<max) max=side, min=-side;
        } else if (w>>24==0x21) {
            int c=(int)((w>>8)&4095u)*5/8;
            min=limit(min,-(c-1)/step*step,0);
            max=limit(max,0,(2559-c)/step*step);
        } else {
            /* The 20 word uses a signed low edge. A filter starting at
             * 0 Hz must still narrow at the top on a counterclockwise
             * detent. Its upper edge is unsigned and must stay >=25. */
            min=limit(min,-((hi-25)/step)*step,0);
            max=limit(max,0,((6375-hi)/step)*step);
        }
        a=limit(a/step*step,min,max);
        b=limit(b/step*step,min,max);
        int delta=(e.width-step)/step*step;
        b=limit(b,a-delta,a+delta);
        int high=a>b?a:b,low=a<b?a:b;
        if (w>>24==0x21) {
            int c=(int)((w>>8)&4095u)+(a+b)*4/5;
            w=(w&0xfff00000u)|((uint32_t)c<<8)|(uint32_t)((e.width-high+low)/50);
        } else {
            w=make20(w,lo+high,hi+low);
        }
        e.a=a; e.b=b;
        passband_edges(w,&e.lo,&e.hi);
        e.width=e.hi-e.lo;
        e.shift=(e.lo+e.hi-lo-hi)/2;
    }
    if (out) *out=e;
    return w;
}
