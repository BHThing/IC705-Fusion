/* Bounded TNC2 parsing, no global state. Protocol references in
 * docs/FUSION-APRS.zh.md. Default qAO. Approved two-way sessions use qAR. */
#include "lib.h"
#include "p2_packet.h"
static int digit(char c) { return c>='0' && c<='9'; }
static int upper(char c) { return c>='A' && c<='Z'; }
static void field(char *out,int cap,const char *s,int n)
{
    int i=0;
    for (;i<cap-1 && i<n;i++) out[i]=s[i]>=' ' && s[i]<='~' ? s[i] : '.';
    out[i]=0;
}
static int base(const char *s,int n,int amateur)
{
    int k=0,letters=0,numbers=0;
    while (k<n && (upper(s[k]) || digit(s[k]))) {
        letters+=upper(s[k]); numbers+=digit(s[k]); k++;
    }
    if (k<1 || k>6 || (amateur && (!letters || !numbers || k<3))) return 0;
    if (k==n) return 1;
    if (s[k++]!='-' || k>=n || n-k>2 || (s[k]=='0' && n-k>1)) return 0;
    int ssid=0;
    for (;k<n;k++) {
        if (!digit(s[k])) return 0;
        ssid=ssid*10+s[k]-'0';
    }
    return ssid<=15;
}
int ax_call(const char *s,int amateur)
{
    return s && base(s,(int)strlen(s),amateur) && (!amateur || (strcmp(s,"N0CALL") && strncmp(s,"N0CALL-",7)));
}
static int idx(const char *s,int n,char c)
{
    for (int i=0;i<n;i++) if (s[i]==c) return i;
    return n;
}
static int eq(const char *s,int n,const char *lit)
{
    return n==(int)strlen(lit) && !memcmp(s,lit,(unsigned)n);
}
static int geo(int32_t lat,int32_t lon)
{
    return lat>=-90000000 && lat<=90000000 && lon>=-180000000 && lon<=180000000;
}
/* ddmm.hhN or dddmm.hhE. For ambiguity, centre the indicated area. */
static int degree(const char *s,int nd,int32_t *out)
{
    int deg=0,m=0,spaces=0;
    for (int i=0;i<nd;i++) {
        if (!digit(s[i])) return 0;
        deg=deg*10+s[i]-'0';
    }
    s+=nd;
    for (int i=0;i<5;i++) {
        if (i==2) { if (s[i]!='.') return 0; continue; }
        m*=10;
        if (s[i]==' ') { if (!spaces) m+=i==0?3:5; spaces++; }
        else if (!spaces && digit(s[i])) m+=s[i]-'0';
        else return 0;
    }
    if (m>=6000 || (s[5]!=(nd==2?'N':'E') && s[5]!=(nd==2?'S':'W'))) return 0;
    *out=(deg*1000000+(m*10000+30)/60)*(s[5]=='S'||s[5]=='W'?-1:1);
    return 1;
}
static int b91(const char *s)
{
    int v=0;
    for (int i=0;i<4;i++) {
        if (s[i]<33 || s[i]>123) return -1;
        v=v*91+s[i]-33;
    }
    return v;
}
static int position(struct ax_packet *p,const char *s,int n)
{
    int used;
    if (n>=19 && s[4]=='.' && digit(s[0])) {
        if (!degree(s,2,&p->lat) || !degree(s+9,3,&p->lon)) return 0;
        p->symbol[0]=s[8]; p->symbol[1]=s[18]; used=19;
    } else if (n>=13 && (s[0]=='/' || s[0]=='\\' || upper(s[0]) || (s[0]>='a' && s[0]<='j'))) {
        int a=b91(s+1), b=b91(s+5);
        if (a<0 || b<0) return 0;
        p->lat=90000000-(int32_t)(((int64_t)a*1000000+190463)/380926);
        p->lon=-180000000+(int32_t)(((int64_t)b*1000000+95231)/190463);
        p->symbol[0]=s[0]; p->symbol[1]=s[9]; used=13;
    } else return 0;
    if (!geo(p->lat,p->lon) || p->symbol[1]<'!' || p->symbol[1]>'~' ||
        !(p->symbol[0]=='/' || p->symbol[0]=='\\' || digit(p->symbol[0]) ||
          upper(p->symbol[0]) || (p->symbol[0]>='a' && p->symbol[0]<='j'))) return 0;
    p->located=1;
    if (p->kind!=AX_OBJECT) p->kind=p->symbol[1]=='&'?AX_IGATE:p->symbol[1]=='_'?AX_WEATHER:AX_POSITION;
    return used;
}
int ax_parse(const char *s,int n,struct ax_packet *p)
{
    if (!s || !p || n<5 || n>AX_LINE-2) return 0;
    for (int i=0;i<n;i++) if (!s[i] || s[i]=='\r' || s[i]=='\n') return 0;
    int h=idx(s,n,':'), k=idx(s,h,'>');
    if (h>=n-1 || k<1 || k>9 || k+1>=h || !base(s,k,0)) return 0;
    for (int i=k+1;i<h;i++) if (s[i]<33 || s[i]>126 || s[i]=='>') return 0;
    memset(p,0,sizeof *p); p->metres=p->bearing=-1;
    field(p->raw,sizeof p->raw,s,n);
    field(p->call,sizeof p->call,s,k);
    s+=h+1; n-=h+1;
    int skip=0;
    switch (*s) {
    case '!': case '=': skip=1;break;
    case '/': case '@': if (n>=8) skip=8;break;
    case ';':
        if (n>18 && (s[10]=='*'||s[10]=='_')) {
            p->kind=AX_OBJECT;field(p->to,sizeof p->to,s+1,9);
            if (s[10]=='*') skip=18;
        }
        break;
    case ')':
        for (int i=4;i<n && i<=10;i++) if (s[i]=='!' || s[i]=='_') {
            p->kind=AX_OBJECT;field(p->to,sizeof p->to,s+1,i-1);
            if (s[i]=='!') skip=i+1;
            break;
        }
        break;
    case ':':
        if (n>11 && s[10]==':') {
            p->kind=AX_MESSAGE;field(p->to,sizeof p->to,s+1,9);
            for (int i=8;i>=0 && p->to[i]==' ';i--) p->to[i]=0;
            s+=11; n-=11;
        }
        break;
    case '_':p->kind=AX_WEATHER;break;
    }
    if (skip) {
        int used=position(p,s+skip,n-skip);
        if (used) {s+=skip+used;n-=skip+used;}
        else p->symbol[0]=p->symbol[1]=0;
    }
    field(p->comment,sizeof p->comment,s,n);
    return 1;
}
/* Reject malformed, loop-producing, nested third-party and generic query
 * frames. Deduplication identity omits the digipeater path and trailing spaces. */
int ax_gate(const char *s,int n,const char *own,char out[AX_LINE+1],uint32_t *id,int mode)
{
    if (!s || !out || !id || !ax_call(own,1) || n<5 || n>AX_LINE-2) return 0;
    int h=idx(s,n,':'), k=idx(s,h,'>');
    if (h>=n-1 || k+1>=h || !base(s,k,0) || eq(s,k,own) || s[h+1]=='?' || s[h+1]=='}') return 0;
    for (int i=0;i<n;i++) if ((uint8_t)s[i]<32 || (uint8_t)s[i]==127) return 0;
    int dst=0,count=0;
    for (int i=k+1;i<h;) {
        int next=i+idx(s+i,h-i,','),end=next;
        if (!count) dst=end;
        if (end>i && s[end-1]=='*') { if (!count) return 0; end--; }
        int m=end-i;
        if (!base(s+i,m,0) || eq(s+i,m,"TCPIP") || eq(s+i,m,"TCPXX") ||
            eq(s+i,m,"NOGATE") || eq(s+i,m,"RFONLY") || eq(s+i,m,"I") || (m==3 && s[i]=='Q' && s[i+1]=='A') ||
            ++count>9 || next==h-1) return 0;
        i=next+1;
    }
    int a=(int)strlen(own);
    if (n+5+a+2>AX_LINE) return 0;
    memcpy(out,s,(unsigned)h);
    memcpy(out+h,mode==2?",qAR,":",qAO,",5);
    memcpy(out+h+5,own,(unsigned)a);
    memcpy(out+h+5+a,s+h,(unsigned)(n-h));
    int len=n+5+a;
    out[len++]='\r';out[len++]='\n';out[len]=0;
    while (n>h+1 && s[n-1]==' ') n--;
    *id=crc32_more(crc32(s,(uint32_t)dst),s+h,(uint32_t)(n-h));
    return len;
}
/* Accept an exact server response, never a substring such as "unverified". */
int ax_verified(const char *line,const char *user)
{
    if (!line || !user || strncmp(line,"# logresp ",10)) return 0;
    const char *p=line+10;
    int n=(int)strlen(user);
    if (strncmp(p,user,(unsigned)n) || p[n]!=' ') return 0;
    p+=n+1;
    if (!strncmp(p,"verified",8) && (!p[8] || p[8]==',' || p[8]==' ')) return 1;
    if (!strncmp(p,"unverified",10) && (!p[10] || p[10]==',' || p[10]==' ')) return -1;
    return 0;
}
static void coord(char *s,int32_t v)
{
    int u=(v<0?-v:v)+500; u/=1000;
    format(s,16,"%s%d.%03d",v<0?"-":"",u/1000,u%1000);
}
int ax_filter(char *out,int size,int32_t lat,int32_t lon,unsigned km)
{
    char a[16],b[16];
    if (!geo(lat,lon) || km<1 || km>500 || size<32) return 0;
    coord(a,lat);coord(b,lon);
    return format(out,size,"r/%s/%s/%u",a,b,km);
}
static void part(char *s,int32_t v,int lat)
{
    int x=(int)(((int64_t)(v<0?-v:v)*60+5000)/10000);
    format(s,14,lat?"%02d%02d.%02d%c":"%03d%02d.%02d%c",
           x/6000,x/100%60,x%100,lat?(v<0?'S':'N'):(v<0?'W':'E'));
}
int ax_beacon(char out[AX_LINE+1],const char *user,int32_t lat,int32_t lon,int gate)
{
    if (!ax_call(user,1) || !geo(lat,lon)) return 0;
    char a[14],b[14];part(a,lat,1);part(b,lon,0);
    if (!gate) return format(out,AX_LINE+1,"%s>APRS,TCPIP*:!%s/%s-Fusion P2.6\r\n",user,a,b);
    if (gate==2) return format(out,AX_LINE+1,"%s>APRS,TCPIP*:!%sT%s&Fusion P2.6 TX iGate\r\n",user,a,b);
    return format(out,AX_LINE+1,"%s>APRS,TCPIP*:!%sR%s&Fusion P2.6 RX iGate\r\n",user,a,b);
}
