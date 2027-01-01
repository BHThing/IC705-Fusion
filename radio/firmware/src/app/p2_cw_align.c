/* Find a single steady peak inside the actual passband. The estimate
 * uses receive audio, never microphone audio. Called from the GUI task.
 * 16 kHz -> 8 kHz, Hann FFT, then interpolate around the log-power peak. */
#include "p2_cw_align.h"
#include "audio_spec.h"

#define BINS 193                   /* 0..3000 Hz */
static int16_t half[AUDIO_SPEC_N],db[BINS];
_Static_assert(CW_ZERO_N==2*AUDIO_SPEC_N+2,"decimator input");
int p2_cw_peak(const int16_t *audio,int pitch,int reverse,int lo,int hi,int *delta)
{
    if (!audio || !delta || pitch<300 || pitch>900 || hi<=lo ||
        lo< -6000 || hi>6000) return 0;
    for(int i=0;i<AUDIO_SPEC_N;i++) {
        const int16_t *s=audio+2*i;
        half[i]=(int16_t)((s[0]+3*(int32_t)s[1]+3*(int32_t)s[2]+s[3])/8);
    }
    audio_spec(half,db,BINS);
    int peak=0,sum=0;
    int a=pitch+(reverse?-hi:lo),b=pitch+(reverse?-lo:hi);
    for(int i=4;i<BINS-1;i++) {
        int f=(i*125+4)/8;
        sum+=db[i];
        if(f>=a-8 && f<=b+8 && (!peak || db[i]>db[peak]))peak=i;
    }
    if(!peak || db[peak]<260 || db[peak]<sum/(BINS-5)+140) return 0;
    /* Do not choose arbitrarily between two similar-strength CW stations. */
    for(int i=4;i<BINS-1;i++) {
        int f=(i*125+4)/8;
        if((i<peak-2 || i>peak+2) && f>=a && f<=b && db[i]>db[peak]-60) return 0;
    }
    int up=db[peak]-db[peak-1],down=db[peak]-db[peak+1];
    if(up<0 || down<0 || up+down<30) return 0;
    int sub=(up-down)*500/(up+down);
    int f=((1000*peak+sub)*125+4000)/8000;
    int d=reverse?pitch-f:f-pitch;
    if(d<lo || d>hi) return 0;
    *delta=d;
    return 1;
}
int p2_cw_agree(struct p2_tone *tone,int delta,int fine,int *adjust)
{
    if (!tone || !adjust || delta< -3000 || delta>3000) return 0;
    if (!tone->count || tone->correction-delta>5 || delta-tone->correction>5) {
        tone->count=1; tone->correction=delta;
        return 0;
    }
    int d=(tone->correction+delta)/2;
    *adjust=fine?d:(d+(d<0?-5:5))/10*10;
    tone->count=0;
    return 1;
}
