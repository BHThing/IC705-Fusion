/* Receiver test of the actual SHARC C, no radio and no TX commands. */
#include <stdio.h>
#include <math.h>
#include "host.h"
#include "panel_if.h"
#include "rx_dsp.h"
#include "../dsp/notch.h"
#include "../dsp/rx.h"
#include "../dsp/rxopt.h"

static void configure(int k,int width,int pos)
{
    uint32_t v=rx_dsp_notch_word(k,width,pos);
    CHECK_EQ(v>>24,RXOPT_WORD);
    CHECK_EQ((v>>16)&255,RXOPT_NOTCH);
    notch_word(v&65535);
}
static double tone(int hz,int mode)
{
    double a=0,b=0;
    for(int i=0;i<48000;i++){
        float x=(float)(0.19*sin(i*hz*(6.283185307179586/48000.0)));
        float y=notch_frame(x,mode);
        if (!isfinite(y) || fabs(y)>1.5) { CHECK(0); return 999; }
        if(i>36000){a+=x*x;b+=y*y;}
    }
    return 10*log10((b+1e-19)/a);
}
int main(void)
{
    static const int auto_modes[]={RX_LSB,RX_USB,RX_AM,RX_FM,RX_FMN};
    static const int manual_modes[]={RX_LSB,RX_USB,RX_AM,RX_CW,RX_CWR,RX_RTTY,RX_RTTYR};
    static const int blocked[]={RX_DMR,RX_DSTAR,RX_M17,RX_YSF,RX_WFM,RX_P25,RX_NXDN48,RX_NXDN96,RX_FDV};
    static const int tones[]={100,360,600,1110,1740,2200,3600,4990};
    for(int m=0;m<RADIO_MODES;m++) {
        int mask=panel_notch_modes(m);
        CHECK_EQ(panel_notch_kind(m,0),0);
        panel_notch_preferred=1;
        CHECK_EQ(panel_notch_kind(m,1),mask==3?1:mask);
        panel_notch_preferred=2;
        CHECK_EQ(panel_notch_kind(m,1),mask==3?2:mask);
        if(RADIO_MODE_DV(m) || m==RADIO_WFM || RADIO_MODE_FDV(m)) CHECK(!mask);
    }
    CHECK_EQ(panel_notch_modes(RADIO_FM),1);
    CHECK_EQ(panel_notch_modes(RADIO_RTTYR),2);
    CHECK_EQ(panel_notch_modes(RADIO_CW),2);
    CHECK_EQ(panel_notch_modes(RADIO_AM),3);
    configure(0,0,1000);CHECK(!notch_on);
    CHECK(tone(1000,RX_USB)==0);
    configure(2,1,-1);CHECK(!notch_on);
    configure(2,1,5100);CHECK(!notch_on);
    configure(2,3,2000);CHECK(!notch_on);
    notch_word(0xf7ff);CHECK(!notch_on);
    double amax=-300,mmax=-300;
    for(unsigned i=0;i<sizeof tones/sizeof *tones;i++){
        configure(1,1,1000);
        double an=tone(tones[i],auto_modes[i%5]);
        if(an>amax)amax=an;
        CHECK(an< -22.0);
        for(int w=0;w<3;w++) {
            configure(2,w,tones[i]);
            double mn=tone(tones[i],manual_modes[i%7]);
            if(mn>mmax)mmax=mn;
            CHECK(mn< -35.0);
        }
    }
    double stop[3];
    for(int w=0;w<3;w++){
        configure(2,w,1000);
        stop[w]=tone(1050,RX_LSB);
        CHECK(tone(2100,RX_USB)>-0.1);
        CHECK(tone(1000,RX_FM)==0);
    }
    CHECK(stop[0]<stop[1] && stop[1]<stop[2] && stop[0]< -5);
    for(int k=1;k<=2;k++) {
        configure(k,1,1000);
        for(unsigned j=0;j<sizeof blocked/sizeof *blocked;j++)
            CHECK(tone(1000,blocked[j])==0);
    }
    configure(1,1,0);
    CHECK(tone(1000,RX_CW)==0);
    CHECK(tone(1000,RX_RTTY)==0);
    uint32_t seed=3981;
    double src=0,err=0;
    for(int i=0;i<96000;i++){
        seed=1664525u*seed+1013904223u;
        float x=(float)(seed>>10)*0x1p-24f-0.125f;
        float e=notch_frame(x,RX_AM)-x;
        src+=x*x;err+=e*e;
    }
    CHECK(err/src<0.03);
    printf("Steady tone worst residual AN %.1f dB MN %.1f dB, "
           "white noise error/input %.4f, offset 50 Hz %.1f/%.1f/%.1f dB\n",
           amax,mmax,err/src,stop[0],stop[1],stop[2]);
    return check_done("p2_notch");
}
