/* IC-705 JP IM `5-5 / 5-6. All endpoints in integral kHz. A zero or
 * invalid override falls back to the individual preset. */
#include "p2_edges.h"
struct group { uint32_t low,high,edge[P2_EDGE_N][2]; };
static const struct group groups[P2_EDGE_BANDS]={
    {30,1600,{{500,1500},{500,1500},{500,1500},{500,550}}},
    {1600,2000,{{1800,2000},{1800,1830},{1900,1930},{1800,1850}}},
    {2000,6000,{{3500,4000},{3500,3575},{3750,3850},{3500,3550}}},
    {6000,8000,{{7000,7300},{7000,7030},{7030,7200},{7000,7050}}},
    {8000,11000,{{10100,10150},{10100,10130},{10130,10150},{10100,10150}}},
    {11000,15000,{{14000,14350},{14000,14100},{14100,14350},{14000,14050}}},
    {15000,20000,{{18068,18168},{18068,18110},{18110,18168},{18000,18050}}},
    {20000,22000,{{21000,21450},{21000,21150},{21150,21450},{21000,21050}}},
    {22000,26000,{{24890,24990},{24890,24930},{24930,24990},{24900,24950}}},
    {26000,30000,{{28000,29000},{28000,28200},{28200,29000},{28000,28100}}},
    {30000,45000,{{30000,31000},{30000,31000},{30000,31000},{30000,30100}}},
    {45000,60000,{{50000,51000},{50000,50100},{50100,50300},{50000,50100}}},
    {60000,74800,{{70000,70500},{70000,70250},{70250,70500},{70000,70100}}},
    {74800,108000,{{76000,77000},{85000,86000},{94000,95000},{76000,77000}}},
    {108000,137000,{{118000,119000},{126500,127500},{135000,136000},{118000,118200}}},
    {137000,200000,{{144000,144500},{144500,145500},{145800,146000},{144000,144200}}},
    {400000,470000,{{430000,430500},{432500,433500},{435000,436000},{430000,430200}}}
};
int p2_edge_band(uint32_t hz)
{
    for (int k=0;k<P2_EDGE_BANDS;k++) {
        const struct group *g=&groups[k];
        if (hz>=g->low*1000u &&
           (hz<g->high*1000u || (k>=P2_EDGE_BANDS-2 && hz==g->high*1000u))) return k;
    }
    return -1;
}
int p2_edge_limits(int band, uint32_t *lo,uint32_t *hi)
{
    if ((unsigned)band>=P2_EDGE_BANDS || !lo || !hi) return 0;
    *lo=groups[band].low;
    *hi=groups[band].high;
    return 1;
}
uint32_t p2_edge_encode(int band,uint32_t lo,uint32_t hi)
{
    uint32_t l,h;
    if (!p2_edge_limits(band,&l,&h) || lo<l || hi>h || hi<=lo || hi-lo>1000) return 0;
    return (lo<<10)|(hi-lo);
}
int p2_edge_decode(int band,int index,uint32_t packed,uint32_t *lo,uint32_t *hi)
{
    if ((unsigned)index>=P2_EDGE_N || (unsigned)band>=P2_EDGE_BANDS || !lo || !hi) return 0;
    uint32_t l=packed>>10,h=l+(packed&1023u);
    if (!p2_edge_encode(band,l,h)) {
        l=groups[band].edge[index][0];
        h=groups[band].edge[index][1];
    }
    *lo=l;
    *hi=h;
    return 1;
}
