/* APRS 1.0.1 ch.14 and Reply-ACK. Never use a truncated display string as a
 * transmission. Reject rather than clean up a malformed addressee or path. */
#include "p2_mail.h"
#include "lib.h"
static int alnum0(char c)
{
    return (c>='0'&&c<='9') || (c>='A'&&c<='Z') || (c>='a'&&c<='z');
}
static int eq(const char *a,const char *b) {return !strcmp(a,b);}
static int prefix(const char *a,const char *b) {return !strncmp(a,b,strlen(b));}
static int get(char *out,unsigned cap,const char *s,int n)
{
    if (n<1 || (unsigned)n>=cap) return 0;
    memcpy(out,s,(unsigned)n);out[n]=0;
    return 1;
}
static int findc(const char *s,int n,char c)
{
    int i=0;
    while (i<n && s[i]!=c) i++;
    return i;
}
int mail_identity(const char *s)
{
    if (!ax_call(s,1) || strlen(s)>9) return 0;
    /* Addressable individual station. No bulletins, telemetry aliases or
     * malformed -0 SSIDs, which AX.25 would silently lose on RF. */
    const char *suffix=strchr(s,'-');
    return !(suffix && suffix[1]=='0') && !prefix(s,"BLN") && !prefix(s,"NWS-") &&
           !prefix(s,"WIDE") && !prefix(s,"TRACE") && !prefix(s,"TCPIP") && !prefix(s,"TCPXX");
}
static int id(char *out,const char *s,int n)
{
    if (n<1 || n>5) return 0;
    for (int i=0;i<n;i++) if (!alnum0(s[i])) return 0;
    return get(out,6,s,n);
}
int mail_text(const char *s)
{
    if (!s || !s[0] || strlen(s)>MAIL_LEN || *s=='?' || prefix(s,"ack") || prefix(s,"rej") ||
        prefix(s,"PARM.") || prefix(s,"UNIT.") || prefix(s,"EQNS.") || prefix(s,"BITS.")) return 0;
    int seen=0;
    for (;*s;s++) {
        if (*s<32 || *s>126 || *s=='{' || *s=='|' || *s=='~') return 0;
        if (*s!=' ') seen=1;
    }
    return seen;
}
static int message(struct mail_event *e,const char *s,int n)
{
    if (n<12 || n>90 || *s!=':' || s[10]!=':') return 0;
    int k=10;
    while (k>1 && s[k-1]==' ') --k;
    if (!get(e->to,sizeof e->to,s+1,k-1) || !mail_identity(e->to) || eq(e->to,e->sender)) return 0;
    if (!get(e->data,sizeof e->data,s,n)) return 0;
    s+=11;n-=11;
    if (n>=3 && (!strncmp(s,"ack",3)||!strncmp(s,"rej",3))) {
        e->control=s[0]=='a'?1:2;
        if (n<=3) return 0;
        int split=findc(s+3,n-3,'}')+3;
        if (split<n && (split!=5 || (n!=6 && n!=8))) return 0;
        if (split+1<n && (!alnum0(s[split+1])||!alnum0(s[split+2]))) return 0;
        return id(e->reply,s+3,split-3);
    }
    k=findc(s,n,'{');
    if (!get(e->body,sizeof e->body,s,k) || !mail_text(e->body)) return 0;
    if (k==n) return 1;
    n-=k+1;s+=k+1;
    int split=findc(s,n,'}');
    if (!id(e->id,s,split)) return 0;
    if (split<n) {
        if (split!=2 || (n!=3 && n!=5)) return 0;
        if (n==5 && !id(e->reply,s+3,2)) return 0;
    }
    return 1;
}
/* Parse one source and path. A transmitted path is never copied from here. */
static int head(struct mail_event *e,const char *s,int n,int from_is)
{
    int h=findc(s,n,':'),k=findc(s,h,'>');
    if (h>=n-1 || k>=h || !get(e->sender,sizeof e->sender,s,k) || !mail_identity(e->sender)) return 0;
    int paths=0,via=0,q=0,server=0,internet=0,used=0;
    for (int pos=k+1;pos<=h;) {
        int next=pos+findc(s+pos,h-pos,',');
        int end=next;
        int star=end>pos && s[end-1]=='*';
        if (star) end--;
        char token[12];
        if (!get(token,sizeof token,s+pos,end-pos) || ++paths>14) return 0;
        if (paths==1) {
            if (star || !ax_call(token,0)) return 0;
            strcpy(e->dest,token);
        } else if (token[0]=='q') {
            if (!from_is || q || star || token[1]!='A' || !token[2] || token[3]) return 0;
            if (!eq(token,"qAC") && !eq(token,"qAR") &&
                !eq(token,"qAO") && !eq(token,"qAS")) e->private_path=1;
            if (eq(token,"qAC") || eq(token,"qAX")) internet=1;
            q=1;
        } else {
            if (star) used=1;
            if (prefix(token,"TCPXX") || prefix(token,"RFONLY") || prefix(token,"NOGATE") ||
                eq(token,"I") || prefix(token,"QA")) e->private_path=1;
            if (prefix(token,"TCPIP")||prefix(token,"TCPXX")) internet=1;
            if (q) {
                if (star || ++server>1) return 0;
                strcpy(e->entry,token);
                for (int i=0;token[i];i++) if (!alnum0(token[i]) && token[i]!='-') return 0;
            } else {
                if (!ax_call(token,0) || ++via>8) return 0;
                if ((prefix(token,"WIDE")||prefix(token,"TRACE")) && !strchr(token,'-')) used=1;
            }
        }
        if (next==h) break;
        pos=next+1;
    }
    if (!paths || (q && !server)) return 0;
    e->digital=used;
    e->seen_net=internet;
    e->heard=!from_is && !internet;
    e->route=from_is && !e->private_path && q && server;
    return h+1;
}
int mail_parse(const char *s,int n,int net,struct mail_event *e)
{
    if (!e) return 0;
    memset(e,0,sizeof *e);
    if (!s || n<5 || n>AX_LINE-2) return 0;
    for (int i=0;i<n;i++) if ((uint8_t)s[i]<32 || (uint8_t)s[i]>126) return 0;
    e->net=!!net;
    int h=head(e,s,n,net);
    if (!h) return 0;
    s+=h;n-=h;
    if (*s=='}') {
        /* One layer only. Keep the outer gate as a negative observation
         * for local reachability, and reply to the inner sender on RF. */
        if (net || e->private_path || e->seen_net) return 0;
        char outer[10];
        strcpy(outer,e->sender);
        s++;n--;
        h=head(e,s,n,0);
        if (!h || !e->seen_net || e->private_path || s[h]=='}') return 0;
        /* A gate involved in a third-party RF delivery identifies itself
         * in the inner header. No extra path, unrelated gate or TCPXX. */
        char path[25];
        int len=format(path,sizeof path,",TCPIP,%s*:",outer);
        if (h<=len || memcmp(s+h-len,path,(unsigned)len) || findc(s,h,',')!=h-len) return 0;
        e->inner=1;e->heard=0;e->route=0;
        strcpy(e->dest,outer);
        s+=h;n-=h;
    }
    if (s[0]==':') e->valid=message(e,s,n);
    return 1;
}
int mail_format(const struct mail_event *e,const char *own,char *out)
{
    if (!e || !out || !e->route || !e->net || !e->valid || e->inner ||
        !mail_identity(own) || eq(e->sender,own) || eq(e->to,own) || eq(e->entry,own)) return 0;
    return format(out,MAIL_INFO,"}%s>%s,TCPIP,%s*:%s",e->sender,e->dest,own,e->data);
}
