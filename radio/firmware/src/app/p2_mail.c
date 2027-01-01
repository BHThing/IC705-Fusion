/* Bounded message engine. Values are monotonic milliseconds (wrap safe).
 * Only the GUI selects a job. Its RF adapter must recheck the job and all
 * radio interlocks, then call mail_finish on the result, never on a key tap. */
#include "p2_mail.h"
#include "lib.h"
#define PEERS 48
#define RECENT 32
#define SPOOL 6
#define BUSY_MAX 60000u
#define HISTORY 1800000u
#define ACK_GAP 12000u
struct peer {
    char call[10];
    uint8_t direct;
    uint32_t last,local;
};
struct seen {
    uint32_t sig,at;
    uint8_t type;
};
struct pending {
    struct mail_job job;
    uint32_t crc;
    char to[10],sender[10];
};
static struct {
    struct mail_row out[MAIL_ROWS];
    struct pending q[SPOOL];
    struct peer heard[PEERS];
    struct seen recent[RECENT];
    /* Negative station cache (two half-hour banks). A collision can only
     * cause a refusal. A busy IS feed cannot evict an active safety veto. */
    uint32_t ip[2][128];
    uint32_t epoch,token,next,at,hz,ip_at,hold_at,first[MAIL_ROWS];
    uint8_t first_ip,bank,overflow,guard,bridge,head,stop_retry;
    char own[10];
    struct mail_view v;
} m;
static int eq(const char *a,const char *b){return !strcmp(a,b);}
static int due(uint32_t now,uint32_t at){return (int32_t)(now-at)>=0;}
static int active(const struct mail_row *p){return p->key && p->state<=M_WAIT;}
static uint32_t key_next(void)
{
    if (!++m.token) ++m.token;
    return m.token;
}
static void change(void){m.v.serial++;}
static void invalidate(void){if (!++m.epoch) ++m.epoch;change();}
uint32_t mail_ticket(void){return m.epoch;}
void mail_reset(void){memset(&m,0,sizeof m);}
static struct mail_row *lookup(uint32_t key)
{
    if (key) for (int i=0;i<MAIL_ROWS;i++) if (m.out[i].key==key) return &m.out[i];
    return 0;
}
int mail_get(int row,struct mail_row *out)
{
    if (row<0 || row>=MAIL_ROWS || !m.out[row].key) return 0;
    *out=m.out[row];return 1;
}
int mail_by_key(uint32_t key,struct mail_row *out)
{
    struct mail_row *p=lookup(key);
    if (!p) return 0;
    *out=*p;return 1;
}
void mail_read(struct mail_view *v)
{
    *v=m.v;v->retry=!m.stop_retry;v->online=m.bridge;
    v->active=m.own[0]!=0;
    v->waiting=v->queued=0;
    for (int i=0;i<MAIL_ROWS;i++) v->waiting+=(uint8_t)active(&m.out[i]);
    for (int i=0;i<SPOOL;i++) v->queued+=m.q[i].job.key!=0;
}
int mail_needed(void)
{
    if (m.bridge || m.v.ack) return 1;
    for (int i=0;i<MAIL_ROWS;i++) if (active(&m.out[i])) return 1;
    return 0;
}
static void forget_jobs(int kind)
{
    for (int i=0;i<SPOOL;i++) if (!kind || m.q[i].job.kind==kind) m.q[i].job.key=0;
}
void mail_stop(int why)
{
    if (!m.own[0] && !m.bridge && !m.v.ack) return;
    for (int i=0;i<MAIL_ROWS;i++) if (active(&m.out[i])) {
        m.out[i].state=M_CANCEL;m.out[i].reason=(uint8_t)why;
    }
    m.v.reason=(uint8_t)why;
    m.own[0]=0;m.v.ack=m.bridge=0;forget_jobs(0);invalidate();
}
int mail_authorize(const char *own,uint32_t hz)
{
    if (!mail_identity(own) || !hz) return M_CALL;
    if (!eq(m.own,own) || m.hz!=hz) {
        mail_stop(M_STOP);
        if (m.hz!=hz) {
            memset(m.heard,0,sizeof m.heard);
            m.overflow=0;
        }
        m.hz=hz;
        strcpy(m.own,own);invalidate();
    }
    m.v.reason=0;
    return M_OK;
}
int mail_matches(const char *own,uint32_t hz)
{
    return m.own[0] && own && m.hz==hz && eq(own,m.own);
}
int mail_gateway(int on,const char *gate)
{
    if (on && (!m.own[0] || !gate || !eq(gate,m.own))) return M_CALL;
    if (!!on!=m.bridge) {
        m.bridge=!!on;
        forget_jobs(MAIL_BRIDGE);
        invalidate();
    }
    return M_OK;
}
int mail_ack(int on)
{
    if (on && !m.own[0]) return M_LOCK;
    if (!!on!=m.v.ack) {
        m.v.ack=!!on;
        forget_jobs(MAIL_ACK);invalidate();
    }
    return M_OK;
}
void mail_retry(int on)
{
    m.stop_retry=!on;
    if (!on) for (int i=0;i<MAIL_ROWS;i++) if (active(&m.out[i]))
        m.out[i].limit=m.out[i].tries?m.out[i].tries:1;
    change();
}
int mail_cancel(uint32_t key)
{
    struct mail_row *p=lookup(key);
    if (!p || !active(p)) return 0;
    p->state=M_CANCEL;p->reason=M_STOP;change();return 1;
}
int mail_clear(void)
{
    int keep=0;
    for (int i=0;i<MAIL_ROWS;i++) if (active(&m.out[i])) {
        m.out[keep]=m.out[i];m.first[keep++]=m.first[i];
    }
    for (int i=keep;i<MAIL_ROWS;i++) memset(&m.out[i],0,sizeof m.out[i]);
    change();return keep;
}
int mail_send(const char *to,const char *text,uint32_t now,uint32_t utc,uint32_t *key)
{
    if (!m.own[0]) return M_LOCK;
    if (!mail_identity(to) || eq(to,m.own) || !mail_text(text)) return M_INVALID;
    int i=MAIL_ROWS-1;
    while (i>=0 && active(&m.out[i])) i--;
    if (i<0) return M_FULL;
    for (;i>0;i--) {m.out[i]=m.out[i-1];m.first[i]=m.first[i-1];}
    struct mail_row *p=&m.out[0];
    memset(p,0,sizeof *p);m.first[0]=0;
    p->key=key_next();p->hz=m.hz;p->at=utc;p->deadline=now;p->limit=m.stop_retry?1:MAIL_MAX;
    strcpy(p->to,to);strcpy(p->own,m.own);strcpy(p->text,text);
    if (!m.next) m.next=(utc^now)%99999u;
    int clash;
    do {
        m.next=m.next%99999u+1;
        format(p->id,sizeof p->id,"%u",(unsigned)m.next);
        clash=0;
        for (int j=1;j<MAIL_ROWS;j++) if (eq(m.out[j].id,p->id)) clash=1;
    } while (clash);
    if (key) *key=p->key;
    change();return M_OK;
}
/* Rotate on elapsed time, not UTC. The previous bank conservatively
 * retains Internet observations for 30..60 minutes. */
static void roll(uint32_t now)
{
    if (!m.first_ip) {m.ip_at=now;m.first_ip=1;}
    if (now-m.ip_at>=MAIL_HEARD) {
        if (now-m.ip_at>=2*MAIL_HEARD) memset(m.ip,0,sizeof m.ip);
        m.bank^=1;
        memset(m.ip[m.bank],0,sizeof m.ip[0]);
        m.ip_at=now;
    }
}
static int ip(const char *call,int put)
{
    uint32_t x=crc32(call,strlen(call));
    int hit=1;
    for (int i=0;i<3;i++) {
        unsigned w=(x>>5)&127u;
        uint32_t bit=1u<<(x&31);
        if (put) m.ip[m.bank][w]|=bit;
        if (!((m.ip[0][w]|m.ip[1][w])&bit)) hit=0;
        x=(x>>10)^(x<<22);
    }
    return hit;
}
static struct peer *heard(const char *call,uint32_t now,int make)
{
    struct peer *empty=0;
    for (int i=0;i<PEERS;i++) {
        struct peer *p=&m.heard[i];
        if (!p->call[0] || now-p->last>=MAIL_HEARD) {if (!empty) empty=p;}
        else if (eq(call,p->call)) return p;
    }
    if (!make) return 0;
    if (!empty) {m.overflow=1;m.hold_at=now;return 0;}
    memset(empty,0,sizeof *empty);strcpy(empty->call,call);
    return empty;
}
static int eligible(const char *to,const char *sender,uint32_t now)
{
    if (m.overflow && now-m.hold_at<MAIL_HEARD) return 0;
    struct peer *p=heard(to,now,0);
    return p && p->direct && now-p->local<MAIL_HEARD && !ip(to,0) && !heard(sender,now,0) &&
           !eq(to,m.own) && !eq(sender,m.own);
}
static uint32_t hash(const struct mail_event *e,int body)
{
    uint32_t x=crc32(e->sender,strlen(e->sender)+1);
    x=crc32_more(x,e->to,strlen(e->to)+1);
    return crc32_more(x,body?e->data:e->id,strlen(body?e->data:e->id));
}
static int recent(uint32_t sig,int type,uint32_t now,uint32_t age,int put)
{
    for (int i=0;i<RECENT;i++) {
        struct seen *p=&m.recent[i];
        if (p->type==type && p->sig==sig && now-p->at<age) return 1;
    }
    if (put) m.recent[m.head++%RECENT]=(struct seen){sig,now,(uint8_t)type};
    return 0;
}
static void address(char *out,int size,const char *call,const char *body,const char *id)
{
    char field[10]="         ";
    memcpy(field,call,strlen(call));
    if (id) format(out,size,":%s:%s{%s",field,body,id);
    else format(out,size,":%s:ack%s",field,body);
}
static int enqueue(const struct mail_event *e,int kind,uint32_t now,uint32_t crc)
{
    struct pending *free_slot=0;
    for (int i=0;i<SPOOL;i++) {
        struct pending *p=&m.q[i];
        if (p->job.key && p->job.kind==kind && crc==p->crc) return 0;
        if (!p->job.key && !free_slot) free_slot=p;
    }
    if (!free_slot) {m.v.lost++;change();return 0;}
    struct pending *p=free_slot;
    if (kind==MAIL_ACK) address(p->job.info,MAIL_INFO,e->sender,e->id,0);
    else if (!mail_format(e,m.own,p->job.info)) return 0;
    p->crc=crc;strcpy(p->sender,e->sender);strcpy(p->to,e->to);
    p->job.key=key_next();p->job.hz=m.hz;p->job.expiry=e->time+MAIL_LEASE;
    p->job.kind=(uint8_t)kind;strcpy(p->job.from,m.own);
    recent(crc,kind,now,kind==MAIL_ACK?ACK_GAP:MAIL_WAIT,1);
    change();return 1;
}

uint8_t mail_observe(const struct mail_event *e,uint32_t now,uint32_t hz)
{
    if (!e->sender[0] || now-e->time>=MAIL_LEASE) return 0;
    roll(now);
    int own=m.own[0] && eq(e->to,m.own);
    if (e->seen_net) ip(e->sender,1);
    if (e->inner) ip(e->dest,1);
    /* A direct, unconsumed RF path is stronger than a digi copy. Never
     * learn reachability from the third-party source or an IP path. */
    if (!e->net && hz && e->hz==hz) {
        if (m.hz!=hz) {
            mail_stop(M_BAND);m.hz=hz;
            memset(m.heard,0,sizeof m.heard);m.overflow=0;
        }
        if (e->heard && !eq(e->sender,m.own)) {
            struct peer *p=heard(e->sender,now,1);
            if (p) {
                p->last=e->time;
                if (e->private_path) p->direct=0;
                else if (!e->digital) {p->local=e->time;p->direct=1;}
            }
        }
    }
    if (!e->valid) return 0;
    uint8_t flags=(e->inner?M_WRAPPED:0)|(e->control?M_REPLY:0)|(own?M_MINE:0);
    int duplicate=0;
    uint32_t sig=hash(e,0);
    if (!e->control && e->id[0]) {
        /* Numbers can be reused. Deduplicate identical contents only. */
        uint32_t identity=hash(e,1);
        duplicate=recent(identity,10+e->net,now,HISTORY,1);
        if (duplicate) {m.v.duplicate++;flags|=M_DUP;change();}
    }
    /* Only genuinely received RF can acknowledge a locally transmitted
     * message, including one correctly wrapped by a remote gate. */
    if (e->net) {
        if (m.bridge && e->permit && e->permit==m.epoch) {
            uint32_t fingerprint=hash(e,1);
            if (!e->route || eq(e->entry,m.own) || !eligible(e->to,e->sender,now) ||
                recent(fingerprint,MAIL_BRIDGE,now,MAIL_WAIT,0) ||
                !enqueue(e,MAIL_BRIDGE,now,fingerprint)) {m.v.filter++;change();}
        }
        return flags;
    }
    if (!hz || e->hz!=hz || m.hz!=hz || !own ||
        (!e->inner && e->seen_net) || eq(e->sender,m.own)) return flags;
    if (e->reply[0]) {
        for (int i=0;i<MAIL_ROWS;i++) {
            struct mail_row *p=&m.out[i];
            if (p->key && p->state==M_WAIT && p->tries && eq(p->own,e->to) &&
                p->hz==hz && eq(p->to,e->sender) && eq(p->id,e->reply) &&
                due(e->time,m.first[i]) && (p->tries<p->limit || !due(e->time,p->deadline))) {
                p->state=e->control==2?M_REJ:M_ACKED;change();break;
            }
        }
    }
    if (e->id[0] && !e->control && m.v.ack && e->permit && e->permit==m.epoch &&
        !recent(sig,MAIL_ACK,now,ACK_GAP,0)) enqueue(e,MAIL_ACK,now,sig);
    return flags;
}
int mail_live(const struct mail_job *job,uint32_t now)
{
    if (!job->key || !mail_matches(job->from,job->hz) || due(now,job->expiry)) return 0;
    if (job->kind==MAIL_USER) {
        struct mail_row *p=lookup(job->key);
        return p && active(p) && p->tries<p->limit;
    }
    for (int i=0;i<SPOOL;i++) if (m.q[i].job.key==job->key) {
        if (job->kind==MAIL_ACK) return m.v.ack;
        return m.bridge && eligible(m.q[i].to,m.q[i].sender,now);
    }
    return 0;
}
int mail_pick(uint32_t now,int clear,struct mail_job *out)
{
    roll(now);
    if (!m.own[0]) return 0;
    if (m.guard && now-m.at>=MAIL_GAP) m.guard=0;
    if (m.guard) clear=0;
    struct pending *pending=0;
    for (int i=0;i<SPOOL;i++) {
        struct pending *p=&m.q[i];
        if (!p->job.key) continue;
        if (!mail_live(&p->job,now)) {
            p->job.key=0;m.v.lost++;change();continue;
        }
        if (!pending || p->job.kind<pending->job.kind ||
            (p->job.kind==pending->job.kind && (int32_t)(p->job.expiry-pending->job.expiry)<0)) pending=p;
    }
    struct mail_row *next=0;
    for (int i=0;i<MAIL_ROWS;i++) {
        struct mail_row *p=&m.out[i];
        if (!active(p) || !due(now,p->deadline)) continue;
        if (p->tries>=p->limit || now-p->deadline>=BUSY_MAX) {
            p->state=p->tries?M_TIMEOUT:M_FAILED;
            p->reason=p->tries>=p->limit?M_OK:M_BUSY;
            change();continue;
        }
        if (!next || (int32_t)(p->deadline-next->deadline)<=0) next=p;
    }
    if (!clear || (!pending && !next)) return 0;
    if (pending && (pending->job.kind==MAIL_ACK || !next)) *out=pending->job;
    else {
        out->kind=MAIL_USER;out->key=next->key;out->hz=next->hz;
        out->expiry=next->deadline+BUSY_MAX;
        strcpy(out->from,next->own);
        address(out->info,sizeof out->info,next->to,next->text,next->id);
    }
    return 1;
}
void mail_finish(const struct mail_job *job,uint32_t now,int why)
{
    if (!job->key) return;
    m.at=now;m.guard=1;m.v.reason=(uint8_t)why;
    if (job->kind==MAIL_USER) {
        struct mail_row *p=lookup(job->key);
        if (p && active(p)) {
            if (why!=M_OK) {p->state=M_FAILED;p->reason=(uint8_t)why;}
            else {
                if (!p->tries) m.first[p-m.out]=now;
                p->tries++;p->state=M_WAIT;p->deadline=now+MAIL_WAIT;
            }
        }
    } else for (int i=0;i<SPOOL;i++) if (m.q[i].job.key==job->key) {
        m.q[i].job.key=0;
        if (why!=M_OK) m.v.lost++;
        else if (job->kind==MAIL_ACK) m.v.acks++;
        else m.v.down++;
        break;
    }
    change();
}
