#include <math.h>
#include "host.h"
#include "p2_cw_align.h"

static int16_t s[CW_ZERO_N];
static uint32_t seq=147;
static void make(int f,int alt,int vol,int noise)
{
    for(int i=0;i<CW_ZERO_N;i++){
        double t=i*6.28318530718/16000;
        seq=seq*1664525u+1013904223u;
        s[i]=(int16_t)(vol*(sin(f*t)+sin(alt*t))+noise*((int)(seq>>24)-128)/128);
    }
}
int main(void)
{
    int d;
    for(int pitch=300;pitch<=900;pitch+=5) {
        for(int x=-200;x<=200;x+=40){
            make(pitch+x,0,3000,70);
            CHECK(p2_cw_peak(s,pitch,0,-230,230,&d));
            CHECK(d>=x-2 && d<=x+2);
            CHECK(p2_cw_peak(s,pitch,1,-230,230,&d));
            CHECK(d>=-x-2 && d<=-x+2);
        }
    }
    make(500,700,4000,0);
    CHECK(!p2_cw_peak(s,600,0,-250,250,&d));
    make(900,0,4000,0);
    CHECK(!p2_cw_peak(s,600,0,-100,100,&d));
    make(535,0,4000,0);
    CHECK(p2_cw_peak(s,600,1,55,80,&d));
    CHECK(!p2_cw_peak(s,600,0,55,80,&d));
    make(0,0,0,0); CHECK(!p2_cw_peak(s,600,0,-600,600,&d));
    make(0,0,0,4000); CHECK(!p2_cw_peak(s,600,0,-600,600,&d));
    CHECK(!p2_cw_peak(s,999,0,-600,600,&d));
    struct p2_tone tone={0};
    CHECK(!p2_cw_agree(&tone,48,0,&d));
    CHECK(p2_cw_agree(&tone,49,0,&d)); CHECK_EQ(d,50);
    CHECK(!p2_cw_agree(&tone,48,1,&d));
    CHECK(!p2_cw_agree(&tone,-43,1,&d));
    CHECK(p2_cw_agree(&tone,-44,1,&d)); CHECK_EQ(d,-43);
    return check_done("p2_cw_align");
}
