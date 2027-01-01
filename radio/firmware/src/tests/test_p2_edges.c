#include "host.h"
#include "p2_edges.h"
#include "radio.h"
int main(void)
{
    uint32_t l,h,m,n;
    CHECK_EQ(p2_edge_band(0),-1);
    CHECK_EQ(p2_edge_band(29999),-1);
    CHECK_EQ(p2_edge_band(200000000),15);
    CHECK_EQ(p2_edge_band(200000001),-1);
    CHECK_EQ(p2_edge_band(399999999),-1);
    CHECK_EQ(p2_edge_band(470000000),16);
    CHECK_EQ(p2_edge_band(470000001),-1);
    CHECK_EQ(p2_edge_band(UINT32_MAX),-1);
    CHECK(!p2_edge_limits(17,&l,&h));
    CHECK(!p2_edge_decode(0,4,0,&l,&h));
    CHECK(!p2_edge_decode(-1,1,7,&l,&h));
    CHECK(!p2_edge_limits(-1,0,0));
    CHECK(!p2_edge_encode(0,UINT32_MAX,0));
    for (int k=0;k<P2_EDGE_BANDS;k++) {
        CHECK(p2_edge_limits(k,&m,&n));
        CHECK_EQ(p2_edge_band(m*1000),k);
        CHECK_EQ(p2_edge_band(n*1000-1),k);
        CHECK(!p2_edge_encode(k,m-1,m+1));
        CHECK(!p2_edge_encode(k,n-1,n+1));
        CHECK(!p2_edge_encode(k,m,m+1001));
        CHECK(!p2_edge_encode(k,n,n));
        for (int i=0;i<4;i++) {
            CHECK(p2_edge_decode(k,i,0,&l,&h));
            CHECK(p2_edge_encode(k,l,h));
            uint32_t a,b;
            CHECK(p2_edge_decode(k,i,UINT32_MAX,&a,&b));
            CHECK_EQ(l,a);
            CHECK_EQ(h,b);
            for (uint32_t j=0;j<1024;j++) {
                CHECK(p2_edge_decode(k,i,(m<<10)|j,&a,&b));
                if (j>0 && j<=1000 && m+j<=n) {
                    CHECK_EQ(a,m); CHECK_EQ(b,m+j);
                } else {
                    CHECK_EQ(a,l); CHECK_EQ(b,h);
                }
            }
        }
        for(uint32_t f=m;f<n;f+=7) {
            uint32_t q=p2_edge_encode(k,f,f+1);
            CHECK(q);
            CHECK(p2_edge_decode(k,3,q,&l,&h));
            CHECK_EQ(l,f); CHECK_EQ(h,f+1);
        }
    }
    CHECK(scope_delta_ok(1,1+8388608u));
    CHECK(!scope_delta_ok(1,1+8388609u));
    CHECK(scope_delta_ok(1+8388607u,1));
    CHECK(!scope_delta_ok(1+8388608u,1));
    CHECK(!scope_delta_ok(0,UINT32_MAX));
    CHECK(!scope_delta_ok(UINT32_MAX,0));
    return check_done("p2_edges");
}
