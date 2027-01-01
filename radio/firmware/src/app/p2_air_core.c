/* C4FM picture receiver, from the public notes on camera-microphone
 * transmissions in forshaws/YSF-XTRA docs/C4FM-PICTURE-FORMAT.md (e1cc084).
 * This handles FT5D-style Nd_, Nb_ and Ne_ records. No YSFD datagrams,
 * geolocation, network, transmission or user-controlled filenames here. */
#include "p2_air_core.h"
#include "photo_check.h"
#include <string.h>

static unsigned be16(const uint8_t *a){return (unsigned)a[0]*256u+a[1];}
static unsigned be32(const uint8_t *a){return (be16(a)<<16)|be16(a+2);}
void air_init(struct air_rx *r,uint8_t *jpeg)
{
    memset(r,0,sizeof *r);
    r->jpeg=jpeg;
}
static int bad(struct air_rx *r)
{
    air_init(r,r->jpeg);
    return AIR_BAD;
}
int air_baseline(const uint8_t *p,unsigned n,unsigned *w,unsigned *h)
{
    return photo_sane(p,n,AIR_MAX,w,h);
}
/* n includes ETX and the last byte, excludes frame padding. */
static int checked(const uint8_t *p,unsigned n)
{
    unsigned v=0;
    if(n<2||p[n-2]!=3)return 0;
    for(unsigned i=0;i<n-1;i++)v+=p[i];
    return (v&255)==p[n-1];
}
static int desc_ok(const uint8_t *p,unsigned n)
{
    if(n<82||p[23]!='P')return 0;
    unsigned room=n;
    while(n>80&&!p[n-1])--n;
    if(checked(p,n))return 1;
    return n<room && p[n-1]==3 && p[n]==0 && checked(p,n+1);
}
static int append_part(struct air_rx *r,const uint8_t *from,unsigned n)
{
    unsigned rem=r->need-r->part_n;
    if(n>rem)n=rem;
    memcpy(r->part+r->part_n,from,n);
    r->part_n+=n;
    if(r->part_n<r->need)return AIR_NONE;
    if(!checked(r->part,r->need))return bad(r);
    unsigned count=r->need-12u;
    if(count>r->expect-r->received)return bad(r);
    memcpy(r->jpeg+r->received,r->part+10,count);
    for(unsigned i=0;i<count;i++)r->total=(uint16_t)(r->total+r->part[10+i]);
    r->received+=count;
    r->number=(r->number+1)&65535u;
    ++r->blocks;
    r->need=r->part_n=0;
    return AIR_NEXT;
}
static int block(struct air_rx *r,unsigned n)
{
    const uint8_t *b=r->block;
    if(n<80||memcmp(b,"*****",5))return r->expect?bad(r):AIR_NONE;
    if(!r->need && !memcmp(b+61,"Nd_",3)) {
        if(!desc_ok(b+60,n-60))return bad(r);
        unsigned size=be32(b+88);
        if(size<32||size>AIR_MAX||!r->jpeg)return bad(r);
        memcpy(r->owner,b+5,15);
        r->code=(b[60]+1)&255;
        r->sc=r->sc_in;
        r->expect=size;
        r->received=r->total=r->blocks=r->need=r->part_n=0;
        return AIR_START;
    }
    if(!r->expect)return AIR_NONE;
    if(memcmp(b+5,r->owner,15)||r->sc!=r->sc_in)return bad(r);
    if(r->need) {
        if(b[60])return bad(r);
        return append_part(r,b+61,n-61);
    }
    unsigned num=be16(b+66);
    if(!memcmp(b+61,"Nb_3P",5)) {
        unsigned len=be16(b+68);
        if(!len)len=AIR_CHUNK;
        unsigned rem=r->expect-r->received;
        if( !rem || len!=(rem>AIR_CHUNK ? AIR_CHUNK : rem) || b[60]!=r->code ||
            (r->blocks && num!=r->number))return bad(r);
        r->number=num;
        r->need=12+len;
        r->part_n=0;
        return append_part(r,b+60,n-60);
    }
    if(memcmp(b+61,"Ne_3P",5)||!checked(b+60,14)||b[60]!=((r->code+1)&255)||
       num!=r->number||!r->blocks||r->received!=r->expect||
       be16(b+70)!=r->total || !air_baseline(r->jpeg,r->received,0,0))return bad(r);
    r->expect=0;
    return AIR_COMPLETE;
}
int air_feed(struct air_rx *r,const struct air_frame *f)
{
    if(!f->ok||f->ft>7||f->fn>f->ft||f->fn!=r->fn)return bad(r);
    if(!f->fn) {
        r->ft=f->ft;
        r->sc_in=f->dgid;
    }
    if(r->ft!=f->ft||f->dgid!=r->sc_in)return bad(r);
    memcpy(r->block+AIR_FRAME*r->fn,f->bytes,AIR_FRAME);
    if(++r->fn<=r->ft)return AIR_NONE;
    r->fn=0;
    return block(r,AIR_FRAME*(r->ft+1));
}
