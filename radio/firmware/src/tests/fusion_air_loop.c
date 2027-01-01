/* Host-only offline test. Exercise the live YSF frame decoder before the
 * Fusion reassembler, including FICH and each of the two data channels.
 * Input: repeating fn,ft,dgid,40 DCH bytes. Output: complete JPEG, if any.
 * Only this test includes the static codec primitives. Nothing keys a radio. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "p2_air_core.h"
#include "../modes/ysf_core.c"

int main(int argc, char **argv)
{
    static uint8_t jpeg[AIR_MAX];
    struct air_rx air;
    ysf_rx rx;
    uint8_t packet[43], dib[YSF_FRAME_DIBITS];
    unsigned frames=0, bursts=0, bad=0, complete=0, correct=0;
    int mode=argc>1 ? argv[1][0] : '0';
    air_init(&air,jpeg);
    ysf_rx_init(&rx);
    while(fread(packet,1,sizeof packet,stdin)==sizeof packet){
        ysf_fich_t h={.fi=YSF_FI_CC,.dt=YSF_DT_DFR,.fn=packet[0],.ft=packet[1],.sc=packet[2]};
        put_sync(dib);
        fich_put(&h,dib);
        dch_put(packet+3,20,0,dib);
        dch_put(packet+23,20,1,dib);
        ++frames;
        if(mode=='1'){
            dib[YSF_SYNC_DIBITS+12]^=1;
            dib[123]^=1;
            dib[164]^=1;
        }
        if((mode=='2'||mode=='3') && frames==12) {
            /* Take an entire DCH out of an otherwise intact frame. */
            for(int j=0;j<5;j++)
                memset(dib+120+72*j+(mode=='3'?36:0),0,36);
            bursts++;
        }
        int got=0;
        for(int i=0;i<YSF_FRAME_DIBITS;i++){
            ysf_rx_event_t event=ysf_rx_dibit(&rx,dib[i]);
            if(event!=YSF_RX_FRAME)continue;
            ++got;
            assert(rx.fich_ok && rx.fich.fi==YSF_FI_CC && rx.fich.dt==YSF_DT_DFR && rx.dch_n==2);
            assert(rx.fich.ft==h.ft && rx.fich.fn==h.fn && rx.fich.sc==h.sc);
            struct air_frame f={.fn=rx.fich.fn,.ft=rx.fich.ft,.dgid=rx.fich.sc,.ok=rx.dch_ok[0]&&rx.dch_ok[1]};
            memcpy(f.bytes,rx.dch,sizeof f.bytes);
            if(f.ok) {
                ++correct;
                assert(memcmp(f.bytes,packet+3,AIR_FRAME)==0);
            } else {
                ++bad;
                assert((mode=='2' && !rx.dch_ok[0])||(mode=='3' && !rx.dch_ok[1]));
            }
            if(air_feed(&air,&f)==AIR_COMPLETE){
                ++complete;
                assert(fwrite(air.jpeg,1,air.received,stdout)==air.received);
            }
        }
        assert(got==1);
    }
    assert(!ferror(stdin) && frames>12 && correct+bad==frames && bursts==bad);
    assert(complete==(bursts?0:1));
    fprintf(stderr,"mode=%c frames=%u DCH_errors=%u complete=%u\n",mode,frames,bad,complete);
    return 0;
}
