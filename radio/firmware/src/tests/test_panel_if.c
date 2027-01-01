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
    return check_done("panel_if");
}
