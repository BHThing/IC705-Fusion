/* Fusion P2.5 APRS. Different tasks run these three small loops:
 * UI binds the FM decoder, card task records observations, Wi-Fi handles
 * one dedicated TCP socket. In particular no SD, DNS or parsing in the
 * modem callback, no Tx functions in this unit, no IS -> RF bridge. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "p2_gate.h"
#include "aprs_rx.h"
#include "p2_coord.h"
#include "page_mem.h"
#include "radio.h"
#include "utc_clock.h"
#include "shackbox_map.h"

#define PREF 0x705025a1u
#define QN 5
#define DUPE 48
#define WAIT_LINK 18000u
#define MAX_LIVE 15000u
#define DROP_DEVICE 120000u
#define RETRY 30000u
#define ENTER() taskENTER_CRITICAL()
#define LEAVE() taskEXIT_CRITICAL()

struct ingress { uint32_t hz,ms,version; int len; char data[AX_LINE]; };
struct fifo { struct ingress line[QN]; unsigned w,r; };
static struct fifo air,web;
static struct ax_packet *book;              /* owned for this boot after first use */
static struct p2_gate_info pub;
static char code[7];                        /* never written to settings or logs */
static uint32_t epoch=1,once,barrier;
static int loaded,watching,init_error;

static uint32_t milliseconds(void) {return (uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;}
static int due(uint32_t now,uint32_t until) {return (int32_t)(now-until)>=0;}
static int fm(void)
{
    return radio.mode==RADIO_FM && radio.hz && !radio_tx.on &&
        (!radio_want_hz || radio_want_hz==radio.hz) &&
        (radio_want_mode<0 || radio_want_mode==RADIO_FM);
}
static int bound(void) {return fm() && pub.cfg.rx && radio.hz==pub.cfg.hz;}
static int save(struct settings *s,void *arg)
{
    struct saved_aprs *p=arg;
    if (!memcmp(&s->packet,p,sizeof *p)) return 0;
    s->packet=*p;
    return 1;
}
static void persist(void) { settings_update(save,&pub.cfg); }
static void invalidate(void)
{
    ++epoch;
    once=0;
    pub.relay=pub.minutes=0;
    pub.phase=pub.connect?IG_WIFI:IG_OFF;
}
static void init(void)
{
    if (loaded || !settings_ready()) return;
    struct saved_aprs d;
    SETTINGS_FIELD(packet,&d);
    if (d.version!=PREF) d=(struct saved_aprs){.version=PREF,.follow=1};
    if (d.server>=4) d.server=0;
    if (d.km<1 || d.km>500) d.km=50;
    if (d.scale>50000 || !p2_coord_valid(d.lat,d.lon)) d.scale=0;
    if (!d.hz || !radio_can_tune(d.hz) || !radio_mode_ok(RADIO_FM,d.hz)) d.hz=d.rx=0;
    d.rx=d.rx==1;
    d.rfcall[sizeof d.rfcall-1]=0;
    if (!ax_call(d.rfcall,1)) d.rfcall[0]=0;
    d.user[sizeof d.user-1]=0;
    if (!ax_call(d.user,1)) {
        char call[12];
        SETTINGS_FIELD(ft8_call,&call);
        call[11]=0;
        if (!ax_call(call,1)) {
            settings_read(offsetof(struct settings,my_call),call,9);
            call[8]=0;
        }
        d.user[0]=0;
        if (ax_call(call,1)) strcpy(d.user,call);
    }
    ENTER();pub.cfg=d;loaded=1;LEAVE();
}
static int have_book(void)
{
    if (book) return 1;
    size_t bytes=(P2_RF_ROWS+P2_IS_ROWS)*sizeof *book;
    struct ax_packet *p=page_mem_take(bytes,"APRS RX history");
    if (!p) return 0;
    memset(p,0,(unsigned)bytes);
    ENTER();book=p;LEAVE();
    return 1;
}
void p2_gate_gui(void)
{
    init();
    int live=bound();
    if (!book && !init_error) {
        ENTER();int need=live || air.w!=air.r;LEAVE();
        if (need) init_error=!have_book();
    }
    if (live!=watching) {
        aprs_rx_use(APRS_RX_MONITOR,live);
        watching=live;
    }
    ENTER();
    pub.watch=live && book && !aprs_rx_no_mem();
    pub.read_error=init_error || (live && aprs_rx_no_mem());
    LEAVE();
}
uint32_t p2_gate_hz(void) {return pub.cfg.hz;}
void p2_gate_read(struct p2_gate_info *out)
{
    ENTER();*out=pub;LEAVE();
}
void p2_gate_view(int32_t lat,int32_t lon,unsigned mpp,int follow)
{
    if (!loaded || !p2_coord_valid(lat,lon) || !mpp || mpp>50000) return;
    ENTER();
    pub.cfg.lat=lat;pub.cfg.lon=lon;pub.cfg.scale=(uint16_t)mpp;
    pub.cfg.follow=!!follow;
    LEAVE();persist();
}
int p2_gate_identity(int secret,const char *s)
{
    if (!s || !loaded) return G_NOT_READY;
    int n=(int)strlen(s);
    if (secret==2) {
        if (n && !ax_call(s,1)) return G_NO_CALL;
        ENTER();
        memset(pub.cfg.rfcall,0,sizeof pub.cfg.rfcall);
        strcpy(pub.cfg.rfcall,s);
        LEAVE();persist();
        return G_GOOD;
    }
    if (secret) {
        int u=0;
        if (n>5) return G_BAD_PASS;
        for (int i=0;i<n;i++) {
            if (s[i]<'0' || s[i]>'9') return G_BAD_PASS;
            u=u*10+s[i]-'0';
        }
        if (u>32767) return G_BAD_PASS;
    } else if (!ax_call(s,1)) return G_NO_CALL;
    ENTER();
    pub.connect=0;invalidate();
    memset(code,0,sizeof code);
    if (secret) strcpy(code,s);
    else {
        memset(pub.cfg.user,0,sizeof pub.cfg.user);
        strcpy(pub.cfg.user,s);pub.near=0;
    }
    pub.pass=code[0]!=0;
    LEAVE();
    if (!secret) persist();
    return G_GOOD;
}
int p2_gate_control(int which,int value)
{
    init();
    if (!loaded) return G_NOT_READY;
    if ((which==G_NET || which==G_BIND || which==G_RX) && value && !have_book()) return G_NO_MEM;
    if (which==G_BIND && !fm()) return G_FM_FIRST;
    if ((which==G_POST || (which==G_AUTO && value)) && !p2_place_effective(&(struct saved_place){0}))
        return G_NEED_POSITION;
    uint32_t now=milliseconds();
    int save_it=0,rc=G_GOOD;
    ENTER();
    switch (which) {
    case G_BIND:
        pub.cfg.hz=radio.hz;pub.cfg.rx=1;init_error=0;
        pub.relay=pub.manual=0;save_it=1;break;
    case G_RX:
        if (value && !pub.cfg.hz) {rc=G_NOT_BOUND;break;}
        pub.cfg.rx=!!value;pub.relay=pub.manual=0;init_error=0;save_it=1;break;
    case G_MANUAL:
        if (value && (!bound() || !pub.watch)) { rc=G_NOT_BOUND;break; }
        pub.manual=!!value;break;
    case G_NEAR:
        pub.near=!!value;break;
    case G_RADIUS:
        if (value<1 || value>500) {rc=G_NOT_READY;break;}
        pub.cfg.km=(uint16_t)value;save_it=1;break;
    case G_SERVER:
        if (value<0 || value>3) {rc=G_NOT_READY;break;}
        pub.connect=pub.near=pub.pass=0;memset(code,0,sizeof code);
        invalidate();pub.cfg.server=(uint8_t)value;save_it=1;break;
    case G_RECONNECT:
    case G_NET:
        if (value && !ax_call(pub.cfg.user,1)) {rc=G_NO_CALL;break;}
        pub.connect=!!value;invalidate();
        if (!value) {
            memset(code,0,sizeof code);pub.pass=pub.near=0;
        }
        break;
    case G_RF:
        if (value && pub.phase!=IG_OK) { rc=G_NEED_VERIFY;break; }
        if (value && !pub.watch) {rc=G_NOT_BOUND;break;}
        pub.relay=!!value;break;
    case G_POST:
        if (pub.phase!=IG_OK) {rc=G_NEED_VERIFY;break;}
        if (once) {rc=G_BUSY;break;}
        if (barrier && !due(now,barrier)) {rc=G_COOLDOWN;break;}
        once=1;break;
    case G_AUTO:
        if (value && pub.phase!=IG_OK) {rc=G_NEED_VERIFY;break;}
        if (value && value!=10 && value!=30 && value!=60) {rc=G_NOT_READY;break;}
        pub.minutes=(uint8_t)value;break;
    case G_FORGET:
        pub.connect=0;invalidate();
        memset(code,0,sizeof code);pub.pass=pub.near=0;break;
    default:rc=G_NOT_READY;
    }
    LEAVE();
    if (save_it) persist();
    if (which==G_BIND || which==G_RX) p2_gate_gui();
    return rc;
}
const char *p2_gate_server(unsigned n)
{
    static const char *const names[]={"rotate.aprs2.net","asia.aprs2.net","euro.aprs2.net","noam.aprs2.net"};
    return names[n<4?n:0];
}
static void enqueue(struct fifo *q,const char *s,int n)
{
    if (n<5 || n>AX_LINE-2) return;
    uint32_t ms=milliseconds();
    ENTER();
    if (q->w-q->r>=QN) pub.dropped++;
    else {
        struct ingress *a=&q->line[q->w++%QN];
        a->ms=ms;a->len=n;a->hz=q==&air?radio.hz:0;
        a->version=q==&air && pub.relay && pub.phase==IG_OK && bound()?epoch:0;
        memcpy(a->data,s,(unsigned)n);a->data[n]=0;
    }
    LEAVE();
}
void p2_gate_rf(const char *s,int n)
{
    if (s && fm() && (!pub.cfg.rx || bound())) enqueue(&air,s,n);
}
uint32_t p2_gate_generation(void) {return __atomic_load_n(&pub.seq,__ATOMIC_ACQUIRE);}
int p2_gate_history(int net,unsigned newest,struct ax_packet *p)
{
    int ok=0;
    unsigned cap=net?P2_IS_ROWS:P2_RF_ROWS,base=net?P2_RF_ROWS:0;
    ENTER();
    uint32_t count=net?pub.net:pub.rf;
    if (book && newest<count && newest<cap) {
        *p=book[base+(count-newest-1)%cap];ok=1;
    }
    LEAVE();
    return ok;
}
static struct fifo outbound;
static void record(struct ingress *f,int net)
{
    static struct ax_packet p;
    if (!ax_parse(f->data,f->len,&p)) return;
    p.net=(uint8_t)net;
    p.at=f->ms/1000; p.utc=utc_clock_unix(); p.hz=f->hz;
    /* The decoder also knows Mic-E. Look up only the fresh matching
     * station for those frames, never borrow a fix for a text message. */
    const char *info=strchr(f->data,':');
    if (!net && !p.located && info && (info[1]=='\'' || info[1]==96)) {
        uint32_t cursor=aprs_rx_pos_seq();
        for (int j=0;j<APRS_POS_N && cursor;j++) {
            struct aprs_pos pos;
            if (!aprs_rx_pos(--cursor,&pos) && (int32_t)(pos.when_ms-f->ms)>=0 &&
                pos.when_ms-f->ms<=1500 && !strcmp(pos.call,p.call)) {
                p.lat=pos.lat_e6;p.lon=pos.lon_e6;p.located=1;p.kind=AX_POSITION;
                break;
            }
        }
    }
    struct saved_place site;
    if (p.located && p2_place_operating(&site)) {
        p.metres=(int32_t)sbx_map_distance_m(site.lat_e6,site.lon_e6,p.lat,p.lon);
        p.bearing=(int16_t)sbx_map_bearing_deg(site.lat_e6,site.lon_e6,p.lat,p.lon);
    }
    ENTER();
    if (book) {
        unsigned i=net?P2_RF_ROWS+pub.net++%P2_IS_ROWS:pub.rf++%P2_RF_ROWS;
        p.seq=pub.seq+1;
        book[i]=p;
        __atomic_store_n(&pub.seq,p.seq,__ATOMIC_RELEASE);
    }
    if (!net && f->version && f->version==epoch && pub.phase==IG_OK && pub.relay) {
        if (outbound.w-outbound.r>=QN) pub.dropped++;
        else outbound.line[outbound.w++%QN]=*f;
    }
    LEAVE();
}
void p2_gate_card(void)
{
    /* One bounded batch per service pass. A producer never waits for a
     * reader, even if the SD owner is loading a large map. */
    static struct ingress tmp;
    for (int i=0;i<2;i++) {
        struct fifo *q=i?&web:&air;
        for (int k=0;k<QN;k++) {
            ENTER();int avail=book && q->r!=q->w;
            if (avail) tmp=q->line[q->r++%QN];
            LEAVE();
            if (!avail) break;
            record(&tmp,i);
        }
    }
}

/* This state belongs solely to the Wi-Fi task. We never borrow the socket
 * for weather/Winlink/updates and never call a network API on a UI thread. */
enum { D_IDLE, D_LINK, D_AUTH, D_RUN, D_PAUSE };
enum { SEND_LOGIN, SEND_FILTER, SEND_UP, SEND_SITE, SEND_AUTO };
static struct {
    struct gate_login req;
    int stage,kind,used,bad,cr,sent,total,minute,with_location;
    char line[AX_LINE+1],tx[AX_LINE+1],filter[40];
    uint8_t in[512];
    uint32_t first,last,retry,send_at,check,period,last_rf,start;
    uint32_t dupe[DUPE],stamp[DUPE];
    unsigned index;
} wire;

static void phase(unsigned state)
{
    ENTER();
    if (wire.req.version==epoch) pub.phase=(uint8_t)state;
    LEAVE();
}
static int close_wire(int lost,int reason,uint32_t now)
{
    if (wire.stage!=D_IDLE) ig_socket_end(lost);
    wire.stage=reason==IG_RETRY?D_PAUSE:D_IDLE;
    wire.used=wire.bad=wire.cr=wire.sent=wire.total=wire.minute=0;
    memset(wire.tx,0,sizeof wire.tx);
    memset(wire.req.code,0,sizeof wire.req.code);
    wire.retry=now+RETRY;
    ENTER();
    if (epoch==wire.req.version) {
        pub.phase=(uint8_t)reason;
        if (reason==IG_DENIED) {
            pub.connect=pub.relay=pub.minutes=pub.near=0;
            memset(code,0,sizeof code);
            pub.pass=0;
        }
    }
    once=0;
    outbound.r=outbound.w;
    LEAVE();
    return 0;
}
void p2_gate_lost(void) {close_wire(1,pub.connect?IG_WIFI:IG_OFF,0);}
static int target_filter(char f[40])
{
    struct saved_place site;
    f[0]=0;
    if (!wire.req.near || !p2_place_effective(&site)) return 0;
    return ax_filter(f,40,site.lat_e6,site.lon_e6,wire.req.km);
}
static void output(int kind,int size,uint32_t now)
{
    wire.total=size;wire.sent=0;wire.kind=kind;wire.send_at=now;
    /* The desired filter may change between short nonblocking writes.
     * Track the data in this particular buffer, not the next request. */
    wire.with_location=(kind==SEND_LOGIN || kind==SEND_FILTER) && wire.filter[0];
}
static void login(uint32_t now)
{
    struct gate_login *r=&wire.req;
    int use=target_filter(wire.filter);
    int n=format(wire.tx,sizeof wire.tx,"user %s pass %s vers IC705Fusion 2.5%s%s\r\n",
                 r->user,r->code[0]?r->code:"-1",use?" filter ":"",wire.filter);
    output(SEND_LOGIN,n,now);
    wire.stage=D_AUTH;
    wire.first=wire.last=now;wire.check=now+30000u;
    phase(IG_LOGIN);
}
static int incoming(int n,uint32_t now)
{
    for (int i=0;i<n;i++) {
        unsigned b=wire.in[i];
        if (b=='\n') {
            wire.line[wire.used]=0;
            if (!wire.bad && wire.used) {
                if (wire.line[0]=='#') {
                    int result=ax_verified(wire.line,wire.req.user);
                    if (result && wire.stage==D_AUTH && !wire.total) {
                        if (wire.req.code[0] && result<0) return IG_DENIED;
                        wire.stage=D_RUN;
                        phase(result>0 && wire.req.code[0]?IG_OK:IG_RX);
                    }
                } else if (wire.stage==D_RUN) enqueue(&web,wire.line,wire.used);
            }
            wire.bad=wire.cr=wire.used=0;
            wire.last=now;
        } else if (!b || wire.cr || wire.used>=AX_LINE-1) wire.bad=1;
        else if (b=='\r') wire.cr=1;
        else if (!wire.bad) wire.line[wire.used++]=(char)b;
    }
    return 0;
}
static int repeat(uint32_t id,uint32_t now)
{
    for (unsigned j=0;j<DUPE && j<wire.index;j++)
        if (id==wire.dupe[j] && now-wire.stamp[j]<30000u) return 1;
    unsigned next=wire.index++%DUPE;
    wire.dupe[next]=id;
    wire.stamp[next]=now;
    return 0;
}
static void gate_next(uint32_t now)
{
    if (now-wire.last_rf<400u) return;
    static struct ingress a;
    ENTER();
    int have=outbound.r!=outbound.w;
    if (have) a=outbound.line[outbound.r++%QN];
    LEAVE();
    if (!have) return;
    uint32_t id;
    int len=ax_gate(a.data,a.len,wire.req.user,wire.tx,&id);
    if (!len || a.version!=wire.req.version || !wire.req.relay || !bound() ||
        a.hz!=radio.hz || now-a.ms>MAX_LIVE || repeat(id,now)) {
        ENTER();pub.discard++;LEAVE();
        return;
    }
    output(SEND_UP,len,now);
}
static void plan(uint32_t now)
{
    if (due(now,wire.check)) {
        char f[40];
        target_filter(f);
        wire.check=now+30000u;
        if (strcmp(f,wire.filter)) {
            strcpy(wire.filter,f);
            output(SEND_FILTER,format(wire.tx,sizeof wire.tx,"#filter %s\r\n",f[0]?f:"default"),now);
            return;
        }
    }
    if (wire.minute!=wire.req.minutes) {
        wire.minute=wire.req.minutes;
        wire.period=now+(uint32_t)wire.minute*60000u;
    }
    ENTER();
    int request=once,send=pub.phase==IG_OK && (!barrier || due(now,barrier));
    LEAVE();
    if (send && (request || (wire.minute && due(now,wire.period)))) {
        struct saved_place site;
        if (p2_place_effective(&site)) {
            int n=ax_beacon(wire.tx,wire.req.user,site.lat_e6,site.lon_e6,wire.req.relay && bound());
            if (n) output(request?SEND_SITE:SEND_AUTO,n,now);
        } else {
            ENTER();once=0;pub.discard++;LEAVE();
            wire.period=now+60000u;
        }
        return;
    }
    gate_next(now);
}
static int send_part(uint32_t now)
{
    ENTER();
    int stop=epoch!=wire.req.version || !pub.connect ||
          (wire.kind==SEND_UP && (!pub.relay || !bound())) ||
          (wire.kind==SEND_AUTO && wire.minute!=pub.minutes) ||
          (wire.with_location && !pub.near);
    LEAVE();
    if (stop || now-wire.send_at>10000u) return -1;
    int n=ig_socket_send((const uint8_t *)wire.tx+wire.sent,wire.total-wire.sent);
    if (n<0) return -1;
    wire.sent+=n;
    if (wire.sent==wire.total) {
        ENTER();
        if (wire.kind==SEND_UP) {pub.relayed++;wire.last_rf=now;}
        if (wire.kind==SEND_SITE || wire.kind==SEND_AUTO) {
            pub.posted++;once=0;barrier=now+60000u;
            wire.period=now+(uint32_t)wire.minute*60000u;
        }
        LEAVE();
        if (wire.kind==SEND_LOGIN) memset(wire.tx,0,sizeof wire.tx);
        wire.sent=wire.total=0;
    }
    return n;
}
int p2_gate_wifi(int connected,uint32_t now)
{
    struct gate_login *r=&wire.req;
    ENTER();
    int changed=epoch!=r->version,run=pub.connect,off=pub.phase==IG_DENIED;
    LEAVE();
    if (changed || !run || !connected) {
        if (wire.stage!=D_IDLE) close_wire(0,run?IG_WIFI:(off?IG_DENIED:IG_OFF),now);
        if (!run) return 0;
        if (!connected) {phase(IG_WIFI);return 0;}
    }
    ENTER();
    /* A user can disconnect, change identity or choose another server while
     * an old socket is closing. Never re-use that session with a new epoch. */
    if (wire.stage!=D_IDLE && epoch!=r->version) {
        LEAVE();
        return close_wire(0,IG_WIFI,now);
    }
    if (r->near!=pub.near || r->km!=pub.cfg.km) wire.check=now;
    r->version=epoch;r->enabled=pub.connect;r->server=pub.cfg.server;
    r->near=pub.near;r->km=pub.cfg.km;r->relay=pub.relay;r->minutes=pub.minutes;
    memcpy(r->user,pub.cfg.user,sizeof r->user);memcpy(r->code,code,sizeof code);
    if (wire.stage==D_PAUSE) pub.wait_ms=due(now,wire.retry)?0:wire.retry-now;
    if (wire.stage==D_RUN) pub.seen_ms=now-wire.last;
    LEAVE();
    if (!r->enabled) return close_wire(0,IG_OFF,now);
    if (wire.stage==D_PAUSE && !due(now,wire.retry)) return 0;
    if (wire.stage==D_IDLE || wire.stage==D_PAUSE) {
        phase(IG_DNS);wire.stage=D_LINK;
        if (ig_socket_start(p2_gate_server(r->server))<0) return close_wire(0,IG_RETRY,now);
        wire.first=now;phase(IG_CONNECT);return 1;
    }
    if (wire.stage==D_LINK) {
        int ok=ig_socket_link();
        if (ok<0 || now-wire.first>WAIT_LINK) return close_wire(0,IG_RETRY,now);
        if (!ok) return 0;
        login(now);
    }
    if ((wire.stage==D_AUTH && now-wire.first>WAIT_LINK) || now-wire.last>DROP_DEVICE)
        return close_wire(0,IG_RETRY,now);
    int activity=0;
    if (wire.stage==D_RUN && !wire.total) plan(now);
    if (wire.total) {
        int n=send_part(now);
        if (n<0) return close_wire(0,IG_RETRY,now);
        activity=n>0;
    }
    int n=ig_socket_read(wire.in,sizeof wire.in);
    if (n<0) return close_wire(0,IG_RETRY,now);
    if (n>0) {
        int cause=incoming(n,now);
        if (cause) return close_wire(0,cause,now);
    }
    return activity || n>0;
}

#if SIM
/* Simulator-only, explicitly armed fake peer. It cannot open a socket. */
static int sim_peer,sim_login;
void p2_gate_sim_is(const char *s) {enqueue(&web,s,(int)strlen(s));}
void p2_gate_sim_peer(int status) {sim_peer=status;}
void p2_gate_sim_service(void) {p2_gate_wifi(sim_peer>0,milliseconds());}
int ig_socket_start(const char *host){(void)host;sim_login=0;return sim_peer==3?-1:0;}
int ig_socket_link(void){return sim_peer==4?0:1;}
int ig_socket_read(uint8_t *d,int n)
{
    if (!sim_login || sim_peer==5) return 0;
    sim_login=0;
    return format((char *)d,n,"# logresp %s %s, server MOCK\r\n",wire.req.user,
                  wire.req.code[0] && sim_peer==1?"verified":"unverified");
}
int ig_socket_send(const uint8_t *d,int n)
{
    if (n>5 && !memcmp(d,"user ",5)) sim_login=1;
    return n;
}
void ig_socket_end(int lost){(void)lost;sim_login=0;}
#endif
