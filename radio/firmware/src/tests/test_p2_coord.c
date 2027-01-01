/* Decimal editor, RMC capture, age and saved source policy. No real location data. */
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "gps_angle.h"
#include "../app/p2_coord.c"
#include "../app/p2_position.c"

uint32_t gps_pos_ms;
int gps_pos_valid;
struct gps_state gps;
static struct saved_place site;
static int requested;
int gps_wanted(void) { return requested; }
void settings_read(size_t off, void *dst, size_t n)
{
    CHECK(off==offsetof(struct settings,place));
    CHECK(n==sizeof site);
    memcpy(dst,&site,sizeof site);
}

static void decimal(void)
{
    int32_t x;
    char text[COORD_CHARS];
    const char *invalid[]={"",".","1.",".5","+12","-65","90.000001","91","181","0010",
        "360.0","9999999999"," 42","45°","1,5","1..2","1.0000000","1.234567e-1","nan"};
    for (unsigned i=0;i<sizeof invalid/sizeof invalid[0];++i) {
        x=17;
        CHECK(!p2_coord_parse(invalid[i],0,0,&x));
        CHECK_EQ(x,17);
    }
    CHECK(!p2_coord_parse(NULL,0,0,&x));
    CHECK(!p2_coord_parse("1",0,0,NULL));
    CHECK(!p2_coord_parse("180.000001",1,1,&x));
    CHECK(p2_coord_parse("180",1,1,&x) && x==-180000000);
    CHECK(p2_coord_parse("90.000000",0,0,&x) && x==90000000);
    CHECK(p2_coord_parse("009.02",1,1,&x) && x==-9020000);
    CHECK(p2_coord_parse("0.000001",0,1,&x) && x==-1);
    CHECK(p2_coord_parse("00.000000",1,1,&x) && x==0);
    p2_coord_text(INT32_MIN,text);
    CHECK(!text[0]);
    for (int32_t v=-180000000;v<=180000000;v+=13847) {
        p2_coord_text(v,text);
        CHECK(strlen(text)<=10);
        CHECK(p2_coord_parse(text,1,v<0,&x) && x==v);
    }
    p2_coord_text(-180000000,text);
    CHECK(!strcmp(text,"180.000000"));
    char g[7];
    p2_coord_grid(0,0,g);
    CHECK(!strcmp(g,"JJ00aa"));
    p2_coord_grid(40000000,116000000,g);
    CHECK(!strcmp(g,"ON80aa"));
    p2_coord_grid(-90000000,-180000000,g);
    CHECK(!strcmp(g,"AA00aa"));
    p2_coord_grid(90000000,180000000,g);
    CHECK(!strcmp(g,"RR99xx"));
    p2_coord_grid(41714000,-72727000,g);
    CHECK(!strcmp(g,"FN31pr"));
    p2_coord_grid(90000001,0,g);
    CHECK(!*g);
    p2_coord_grid(0,INT32_MIN,g);
    CHECK(!*g);
}

static void nmea(void)
{
    int32_t x=3;
    CHECK(gps_angle_e6("4807.038","N",0,&x) && x==48117300);
    CHECK(gps_angle_e6("01131.000","E",1,&x) && x==11516666);
    CHECK(gps_angle_e6("3159.9999999","S",0,&x) && x==-31999999);
    CHECK(gps_angle_e6("18000.0000","W",1,&x) && x==-180000000);
    CHECK(gps_angle_e6("0000","S",0,&x) && !x);
    CHECK(gps_angle_e6("00000","E",1,&x) && !x);
    CHECK(!gps_angle_e6("9000.000001","N",0,&x));
    CHECK(!gps_angle_e6("18000.0000001","W",1,&x));
    CHECK(!gps_angle_e6("1260.0000","S",0,&x));
    CHECK(!gps_angle_e6("4059.5","S",1,&x));
    CHECK(!gps_angle_e6("4040.0000","W",0,&x));
    CHECK(!gps_angle_e6("4040.0000","NN",0,&x));
    CHECK(!gps_angle_e6("4040.0000","",0,&x));
    CHECK(!gps_angle_e6("08901.059a","W",1,&x));
    CHECK(!gps_angle_e6("0401.","N",0,&x));
    CHECK(!gps_angle_e6("0","N",0,&x));
    CHECK(!gps_angle_e6("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx","S",0,&x));
    CHECK(!x);
}

static void policy(void)
{
    struct saved_place v;
    CHECK(p2_place_effective(&v)==SITE_NONE);
    gps.on=gps.fix=gps_pos_valid=gps.quality=requested=1;
    gps.lat_e6=-8500000;
    gps.lon_e6=179000000;
    gps.alt_dm=-33;
    host_rtos_ticks=3000;
    CHECK(p2_place_effective(&v)==SITE_GPS && v.alt_dm==-33);
    host_rtos_ticks++;
    CHECK(p2_place_effective(&v)==SITE_NONE);
    gps_pos_ms=UINT32_MAX-200;
    host_rtos_ticks=24;
    CHECK(p2_place_effective(&v)==SITE_GPS && v.lat_e6==-8500000);
    gps_pos_valid=0;
    CHECK(p2_place_effective(&v)==SITE_NONE);
    gps_pos_valid=1; requested=0;
    CHECK(!p2_place_live(&v));
    requested=1;
    gps.lat_e6=90000001;
    CHECK(!p2_place_live(&v));
    gps.lat_e6=0;
    gps.alt_dm=INT32_MAX;
    CHECK(p2_place_live(&v) && v.alt_dm==0);
    v.use_fixed=PLACE_FIXED;
    site=v;
    CHECK(p2_place_effective(&v)==SITE_FIXED);
    gps.lon_e6=-172000000;
    CHECK(p2_place_live(&v) && v.lon_e6==-172000000);
    CHECK(p2_place_effective(&v)==SITE_FIXED && v.lon_e6==179000000);
    struct saved_place zero={0,0,0,PLACE_MANUAL,PLACE_FIXED,PLACE_SIGNATURE};
    site=zero;
    CHECK(p2_place_effective(&v)==SITE_FIXED && v.lon_e6==0 && v.lat_e6==0);
    site.signature=0;
    CHECK(p2_place_effective(&v)==SITE_GPS);
    site=zero; site.origin=3;
    CHECK(!p2_place_saved(&v));
    site=zero; site.use_fixed=1;
    CHECK(!p2_place_saved(&v));
    site=zero; site.alt_dm=-10001;
    CHECK(!p2_place_saved(&v));
    site=zero; site.lat_e6=91000000;
    CHECK(!p2_place_saved(&v));
    site=zero; site.lon_e6=-180000001;
    CHECK(!p2_place_saved(&v));
    site=zero; site.use_fixed=0;
    gps.on=gps.fix=0;
    CHECK(p2_place_saved(&v) && p2_place_effective(&v)==SITE_NONE);
    site.use_fixed=PLACE_FIXED;
    CHECK(p2_place_effective(&v)==SITE_FIXED);
    CHECK(!gps.on && !gps.fix && gps.lon_e6==-172000000);
}

int main(void)
{
    decimal();
    nmea();
    policy();
    return check_done("p2_coord");
}
