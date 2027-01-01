/* Real 20/21 command geometry: every supported BW, edge, shape bank,
 * stock width and encoded setting, including the 50 Hz BPF. */
#include "host.h"
#include "panel_if.h"
#include "filpreset.h"
#include "passband.h"

static void check_width(int m,int hz,int code)
{
    int first=m==RADIO_USB || m==RADIO_LSB?2:0;
    for (int i=first;i<first+3;i++) {
        int lo=0,hi=0;
        uint32_t w=panel_if_base(m,i,code);
        CHECK(passband_edges(w,&lo,&hi));
        CHECK_EQ(hi-lo,hz);
        CHECK_EQ(panel_if_clip(m,w,0,0),w);
        CHECK_EQ(panel_if_twin(m,w,0,0,0),w);
        int step=panel_if_step(m);
        for (int a=-1200;a<=1200;a+=step) for (int b=-1200;b<=1200;b+=step) {
            struct panel_edges e;
            int x=0,y=0;
            uint32_t p=panel_if_twin(m,w,a,b,&e);
            CHECK(passband_edges(p,&x,&y));
            CHECK_EQ(p>>24,w>>24);
            CHECK_EQ(x,e.lo);
            CHECK_EQ(y,e.hi);
            CHECK_EQ(x,lo+(e.a>e.b?e.a:e.b));
            CHECK_EQ(y,hi+(e.a<e.b?e.a:e.b));
            CHECK_EQ(e.width,hz-(e.a>e.b?e.a-e.b:e.b-e.a));
            CHECK_EQ(e.shift,(e.a+e.b)/2);
            CHECK(e.width>=step && e.width<=hz);
            CHECK_EQ(e.width%step,0);
            CHECK_EQ(e.shift%(step/2),0);
            if (m==RADIO_AM) CHECK(x<0 && y>0);
        }
    }
}

int main(void)
{
    static const unsigned steps[]={1,10,100,500,1000,5000,6250,8333,9000,10000,12500,20000,25000,50000,100000};
    for (unsigned i=0;i<sizeof steps/sizeof steps[0];i++) {
        CHECK_EQ(panel_step_factor(0,steps[i],1),steps[i]<=1000?5:2);
        CHECK_EQ(panel_step_factor(1,steps[i],1),1);
        CHECK_EQ(panel_step_factor(2,steps[i],1),2);
        for (int j=0;j<3;j++) CHECK_EQ(panel_step_factor(j,steps[i],0),1);
    }
    for (int h=0;h<128;h++) for (int m=0;m<RADIO_MODES;m++) {
        int simple=!(h&(16|32|64)), rit=(h&8)!=0;
        int expected=!RADIO_MODE_DV(m) && !RADIO_MODE_FDV(m) &&
                     (h&7)==3 && (simple || rit);
        CHECK_EQ(panel_monitor(m,h&1,h&2,h&4,h&8,h&16,h&32,h&64),expected);
    }
    for (int m=0;m<RADIO_MODES;m++) {
        int i=panel_data_bank(m);
        if (m!=RADIO_USB && m!=RADIO_LSB && m!=RADIO_FM && m!=RADIO_AM) {
            CHECK_EQ(i,-1); CHECK_EQ(panel_data_toggle(m),-1); continue;
        }
        CHECK(i>=0 && i<PANEL_DATA_N);
        CHECK_EQ(panel_data_toggle(m),1);
        for (int s=0;s<3;s++) {
            int ssb=m==RADIO_USB || m==RADIO_LSB;
            int width=ssb?(s==0?3000:s==1?1200:500):0;
            CHECK_EQ(panel_data_nominal(m,s),width);
            int def=panel_data_code(m,s,42);
            CHECK_EQ(panel_if_decode(m,def),width);
            if (ssb) {
                int lo,hi;
                CHECK(passband_edges(panel_if_base(m,s+2,def),&lo,&hi));
                CHECK_EQ(hi-lo,width);
            }
            if (m!=RADIO_FM) {
                int v=panel_if_code(m,m==RADIO_AM?3600:250);
                CHECK(panel_data_change(m,s,v));
                CHECK_EQ(panel_data_code(m,s,42),v);
                uint8_t c[3]; CHECK_EQ(panel_data_export(i,c),1);
                CHECK_EQ(panel_data_toggle(m),0);
                CHECK_EQ(panel_data_code(m,s,42),42);
                panel_data_restore(i,1,c);
                CHECK_EQ(panel_data_code(m,s,42),v);
            }
        }
        uint8_t blank[3]={0};
        panel_data_restore(i,0,blank);
    }
    static const int modes[]={RADIO_LSB,RADIO_USB,RADIO_CW,RADIO_CWR,RADIO_AM,RADIO_RTTY,RADIO_RTTYR};
    for (unsigned j=0;j<sizeof modes/sizeof modes[0];j++) {
        int m=modes[j],n=panel_if_count(m);
        CHECK_EQ(n,m==RADIO_AM?50:(m==RADIO_RTTY || m==RADIO_RTTYR)?32:41);
        CHECK_EQ(panel_if_width(m,-1),0);
        CHECK_EQ(panel_if_width(m,n),0);
        int hz=m==RADIO_AM?200:50;
        for (int i=0;i<n;i++) {
            CHECK_EQ(panel_if_width(m,i),hz);
            int code=panel_if_code(m,hz);
            CHECK(code>=1 && code<=255);
            CHECK_EQ(panel_if_decode(m,code),hz);
            CHECK_EQ(panel_if_turn(m,hz,1),panel_if_width(m,i==n-1?i:i+1));
            CHECK_EQ(panel_if_turn(m,hz,-1),panel_if_width(m,i?i-1:0));
            check_width(m,hz,code);
            hz+=m==RADIO_AM?200:hz<500?50:100;
        }
        for (int c=0;c<=255;c++) {
            int b=panel_if_mode(m);
            if (c<IF_FINE_CODE) CHECK_EQ(panel_if_decode(m,c),c?filp_width(b,c-1):0);
            else CHECK_EQ(panel_if_decode(m,c),panel_if_width(m,c-IF_FINE_CODE));
        }
    }
    for (int m=0;m<RADIO_MODES;m++) {
        CHECK_EQ(panel_if_decode(m,-1),0);
        CHECK_EQ(panel_if_decode(m,256),0);
        CHECK_EQ(panel_if_stock(m,-1),0);
        CHECK_EQ(panel_if_stock(m,5),0);
        for (int f=0;f<5;f++) CHECK_EQ(panel_if_stock(m,f),panel_if_base(m,f,0));
    }
    static const int fixed[]={15000,10000,7000};
    for (int f=0;f<3;f++) {
        int lo,hi;
        uint32_t word=panel_if_stock(RADIO_FM,f);
        CHECK_EQ(word,panel_if_stock(RADIO_DV,f));
        CHECK(passband_edges(word,&lo,&hi));
        CHECK_EQ(hi-lo,fixed[f]);
        CHECK_EQ(panel_if_twin(RADIO_FM,word,1200,-1200,0),word);
        CHECK_EQ(panel_if_twin(RADIO_DV,word,1200,-1200,0),word);
    }
    for (unsigned j=0;j<sizeof modes/sizeof *modes;j++) {
        int m=modes[j];
        for (int a=0;a<3;a++) {
            int original=panel_agc_code(m,a);
            panel_agc_step(m,a,-40,0);
            CHECK_EQ(panel_agc_code(m,a),255);
            for (int i=0;i<13;i++) {
                panel_agc_step(m,a,1,0);
                CHECK_EQ(panel_agc_code(m,a),i+(m==RADIO_AM?2:0));
            }
            panel_agc_step(m,a,1,0);
            CHECK_EQ(panel_agc_code(m,a),m==RADIO_AM?14:12);
            panel_agc_step(m,a,0,1);
            CHECK_EQ(panel_agc_code(m,a),original);
        }
    }
    CHECK_EQ(panel_agc_code(RADIO_FM,1),0);
    return check_done("panel_if");
}
