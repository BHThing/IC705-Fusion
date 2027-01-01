/* Synthetic SPORT4A I/Q through the production SHARC receiver C.
 * No RF, codec, AGC, oscillator error, analog filter or hardware timing.
 * Use power before the speaker path so FM and the ARM link are testable. */
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include "rx.h"
#include "armlink.h"
#include "filt.h"

int rx_ours, link_rate_word, link_play_word, link_out;
static int checked;
static double response(const struct rx_machine *r,int mode,int lo,int hi,
                       int pitch,int shape,int hz)
{
    struct rx_setup s={mode,lo,hi,pitch,0,shape};
    /* NFM exposes a smoothed meter (time constant 100 ms), unlike
     * the instantaneous envelope power of the other receivers. */
    const int n=(hi-lo<300 || r==&rx_nfm)?48000:6000;
    const double scale=0.1*2147483648.;
    double sum=0;
    assert(hi>lo);
    r->reset(&s);
    for (int i=0;i<n;++i) {
        double angle=6.283185307179586*hz*i/48000.;
        struct rx_frame f={(int)(scale*cos(angle)),(int)(-scale*sin(angle)),0,0};
        float audio=r->frame(&f),power=r->power();
        assert(isfinite(audio) && isfinite(power) && power>=0 && power<1);
        if (i>=n/2) sum+=power;
    }
    ++checked;
    return 10*log10(sum/(n/2)/0.01+1e-14);
}

static void pair(const struct rx_machine *r,int mode,int lo,int hi,int pitch,
                 int shape,int inside,int outside)
{
    double pass=response(r,mode,lo,hi,pitch,shape,inside);
    double stop=response(r,mode,lo,hi,pitch,shape,outside);
    printf("%-5s %02x %6d..%-5d Hz  in %6d %6.2f dB  out %6d %7.2f dB\n",
           r->name,mode,lo,hi,inside,pass,outside,stop);
    assert(pass>-3.0 && pass<3.0 && stop<-36);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    for (int sign=-1;sign<=1;sign+=2) {
        pair(&rx_am,RX_AM,sign<0?-3000:-600,sign<0?600:3000,0,0,2000*sign,-2000*sign);
        int ssb=sign<0?RX_LSB:RX_USB;
        for (int shape=0;shape<=1;shape++) {
            pair(&rx_ssb,ssb,300,2700,0,shape,1800*sign,3700*sign);
            pair(&rx_ssb,ssb,1475,1525,0,shape,1500*sign,1700*sign);
            pair(&rx_ssb,sign<0?RX_CWR:RX_CW,575,625,600,shape,0,100*sign);
        }
        pair(&rx_ssb,sign<0?RX_RTTY:RX_RTTYR,2186,2236,2211,0,0,100*sign);
    }
    pair(&rx_am,RX_AM,-100,100,0,0,40,400);
    pair(&rx_am,RX_AM,-5000,5000,0,0,4000,8000);
    for (int i=0;i<3;i++) {
        const int half[]={7500,5000,3500};
        int h=half[i];
        pair(&rx_link,RX_DSTAR,-h,h,0,0,h*4/5,h*2);
        pair(&rx_nfm,i?RX_FMN:RX_FM,-h,h,0,0,h*4/5,h*2);
    }
    /* The narrower D-STAR choices must have measurable selectivity at
     * the same frequency. All other digital protocols remain independent. */
    assert(response(&rx_link,RX_DSTAR,-7500,7500,0,0,6000)>-2);
    assert(response(&rx_link,RX_DSTAR,-3500,3500,0,0,6000)<-45);
    for (int m=RX_DMR;m<=RX_NXDN96;++m) {
        double a=response(&rx_link,m,-7500,7500,0,0,5200);
        double b=response(&rx_link,m,-3500,3500,0,0,5200);
        assert(fabs(a-b)<0.02);
        if (m==RX_NXDN48) assert(b<-45);
        else assert(b>-2);
    }
    printf("PASS %d synthetic I/Q response measurements\n",checked);
    return 0;
}
