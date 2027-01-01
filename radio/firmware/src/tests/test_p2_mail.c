/* Synthetic packets only. No driver, modem, socket, public APRS-IS or PTT. */
#include "FreeRTOS.h"
#include "host.h"
#include "lib.h"
#include "p2_mail.h"
#define F 144640000u
#define ME "K1ABC-9"
#define YOU "W8TEST-9"
#define N "K8NET"
#define TO ":K1ABC-9  :"
#define DIRECT "W8TEST-9>APRS:>direct"
#define REMOTE "K8NET>APRS,TCPIP*,qAC,T2TEST::W8TEST-9 :HELLO{Ab123"
static struct mail_row row;
static struct mail_job job;
static struct mail_view v;
static uint32_t key;
static void init(void)
{
    mail_reset();CHECK_EQ(mail_authorize(ME,F),M_OK);
    CHECK(mail_matches(ME,F));CHECK(!mail_matches(ME,F+1));
}
static uint8_t input(const char *s,int net,uint32_t at)
{
    struct mail_event e;
    if (!mail_parse(s,(int)strlen(s),net,&e)) return 0;
    e.hz=net?0:F;e.time=at;e.permit=mail_ticket();
    return mail_observe(&e,at,F);
}
static void send_at(uint32_t t)
{
    CHECK_EQ(mail_send(YOU,"TEST NOW",t,4000,&key),M_OK);
    CHECK(mail_pick(t,1,&job));CHECK_EQ(job.kind,MAIL_USER);
    CHECK_STR(job.from,ME);CHECK_EQ(job.hz,F);
    CHECK(mail_by_key(key,&row));CHECK_EQ(row.tries,0);
    CHECK(mail_live(&job,t));
    mail_finish(&job,t,M_OK);
    CHECK(mail_get(0,&row));CHECK_EQ(row.tries,1);CHECK_EQ(row.state,M_WAIT);
}
static void retry(uint32_t now)
{
    init();send_at(now);
    char original[MAIL_INFO];strcpy(original,job.info);
    CHECK(!strncmp(original,":W8TEST-9 :TEST NOW{",20));
    for (int i=1;i<5;i++) {
        now+=30000;
        CHECK(!mail_pick(now-1,1,&job));
        CHECK(mail_pick(now,1,&job));CHECK_STR(job.info,original);
        mail_finish(&job,now,M_OK);
        CHECK(mail_get(0,&row));CHECK_EQ(row.tries,i+1);
    }
    CHECK(!mail_pick(now+30000,1,&job));CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_TIMEOUT);
    CHECK(!mail_cancel(key));
}
static void responses(void)
{
    char s[120];
    init();send_at(1000);
    format(s,sizeof s,YOU ">APRS:" TO "ack%s",row.id);
    input(s,1,1001);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_WAIT);
    input(s,0,999);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_WAIT);
    format(s,sizeof s,"W8TEST-8>APRS:" TO "ack%s",row.id);
    input(s,0,1004);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_WAIT);
    format(s,sizeof s,YOU ">APRS::K1ABC-8  :ack%s",row.id);
    input(s,0,1005);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_WAIT);
    input(YOU ">APRS:" TO "ack999",0,1006);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_WAIT);
    format(s,sizeof s,YOU ">APRS:" TO "ack%s",row.id);
    CHECK(input(s,0,1008)&M_REPLY);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_ACKED);
    CHECK(!mail_pick(50000,1,&job));CHECK_EQ(mail_clear(),0);CHECK(!mail_get(0,&row));
    send_at(51000);
    format(s,sizeof s,YOU ">APRS:" TO "rej%s",row.id);
    input(s,0,51999);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_REJ);
    CHECK(!mail_pick(82000,1,&job));
    send_at(90000);
    format(s,sizeof s,"N1GAT>APRS:}" YOU ">APZ705,TCPIP,N1GAT*:" TO "ack%s",row.id);
    CHECK(input(s,0,90100)&M_WRAPPED);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_ACKED);
    init();send_at(1);CHECK(mail_cancel(key));
    CHECK(!mail_pick(35000,1,&job));CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_CANCEL);
    send_at(37000);mail_retry(0);mail_retry(1);
    CHECK(!mail_pick(67000,1,&job));CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_TIMEOUT);
    init();mail_retry(0);send_at(100);
    CHECK(!mail_pick(30100,1,&job));CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_TIMEOUT);
    init();send_at(1000);mail_stop(M_BAND);CHECK(!mail_pick(32000,1,&job));
    CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_CANCEL);
    CHECK_EQ(mail_send(YOU,"NO",1001,500,&key),M_LOCK);
    init();
    for (int i=0;i<4;i++) CHECK_EQ(mail_send(YOU,"OK",i+1,500,&key),M_OK);
    CHECK_EQ(mail_send(YOU,"OVER",6,500,&key),M_FULL);
    CHECK_EQ(mail_clear(),4);CHECK(mail_cancel(key));CHECK_EQ(mail_clear(),3);
    CHECK_EQ(mail_send(YOU,"OK",8,500,&key),M_OK);
    CHECK(!mail_pick(60010,0,&job));CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_FAILED);
    init();CHECK_EQ(mail_send("BLN1","B",10,0,&key),M_INVALID);
    CHECK_EQ(mail_send(ME,"B",10,0,&key),M_INVALID);
    CHECK_EQ(mail_send(YOU,"   ",10,0,&key),M_INVALID);
    CHECK_EQ(mail_send(YOU,"A{1",10,0,&key),M_INVALID);
    CHECK_EQ(mail_send(YOU,"ACK",10,0,&key),M_OK);
    CHECK(mail_pick(100,1,&job));mail_finish(&job,110,M_LOCK);
    CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_FAILED);
    CHECK(!mail_pick(40000,1,&job));
    init();send_at(4011); /* UTC ^ now = 15, ID 16 */
    format(s,sizeof s,YOU ">APRS:" TO "OK{X2}%s",row.id);
    input(s,0,4300);CHECK(mail_get(0,&row));CHECK_EQ(row.state,M_ACKED);
}
static void acks(void)
{
    init();input(YOU ">APRS:" TO "HI{X1",0,200);
    CHECK(!mail_pick(250,1,&job));CHECK_EQ(mail_ack(1),M_OK);
    input(YOU ">APRS:" TO "HI",0,301);
    input(YOU ">APRS:" TO "ack12",0,302);
    input("N1GAT>APRS:}" YOU ">APRS,TCPIP,OTHER*:" TO "TEST{Y2",0,302);
    input("N1GAT>APRS:}" YOU ">APRS,TCPIP*:" TO "TEST{Y3",0,302);
    input("N1GAT>APRS:}" YOU ">APRS,WIDE1-1,TCPIP,N1GAT*:" TO "TEST{Y4",0,302);
    CHECK(!mail_pick(302,1,&job));
    input(YOU ">APRS:" TO "rej12",0,303);
    input(YOU ">APRS::BLN1     :HI{1",0,304);
    input(YOU ">APRS::K1ABC-8  :HI{1",0,305);
    input(YOU ">APRS:" TO "HI{1",1,306);
    CHECK(!mail_pick(800,1,&job));
    CHECK(input(YOU ">APRS:" TO "HI{X1",0,900)&M_DUP);
    CHECK(!mail_pick(901,0,&job));CHECK(mail_pick(902,1,&job));
    CHECK_EQ(job.kind,MAIL_ACK);CHECK_STR(job.info,":W8TEST-9 :ackX1");
    mail_finish(&job,905,M_OK);
    CHECK(input(YOU ">APRS:" TO "HI{X1",0,4000)&M_DUP);
    CHECK(!mail_pick(6099,1,&job));
    CHECK(input(YOU ">APRS:" TO "HI{X1",0,31000)&M_DUP);
    CHECK(mail_pick(31001,1,&job));
    CHECK_STR(job.info,":W8TEST-9 :ackX1");mail_finish(&job,31001,M_OK);
    mail_read(&v);CHECK_EQ(v.acks,2);CHECK_EQ(v.duplicate,3);
    input("N1GAT>APRS:}" YOU ">APRS,TCPIP,N1GAT*:" TO "TEST{A2",0,40000);
    CHECK(mail_pick(40001,1,&job));CHECK_STR(job.info,":W8TEST-9 :ackA2");
    mail_ack(0);CHECK(!mail_live(&job,40002));CHECK(!mail_pick(40004,1,&job));
    mail_ack(1);input(YOU ">APRS:" TO "EXPIRE{BB",0,40010);
    CHECK(!mail_pick(55010,1,&job));mail_read(&v);CHECK_EQ(v.lost,1);
}
static void bridge(void)
{
    init();
    CHECK_EQ(mail_gateway(1,"K1ABC-7"),M_CALL);input(DIRECT,0,1);input(REMOTE,1,10);
    CHECK(!mail_pick(20,1,&job));
    CHECK_EQ(mail_gateway(1,ME),M_OK);
    input(REMOTE,1,30);CHECK(mail_pick(31,1,&job));
    CHECK_EQ(job.kind,MAIL_BRIDGE);CHECK_STR(job.from,ME);
    CHECK_STR(job.info,"}K8NET>APRS,TCPIP,K1ABC-9*::W8TEST-9 :HELLO{Ab123");
    mail_finish(&job,31,M_OK);input(REMOTE,1,6000);
    CHECK(!mail_pick(6001,1,&job));mail_read(&v);CHECK_EQ(v.down,1);
    input(REMOTE,1,30031);CHECK(mail_pick(30032,1,&job));
    mail_gateway(0,0);CHECK(!mail_live(&job,30033));CHECK(!mail_pick(30034,1,&job));
    const char *blocks[]={
        "W8TEST-9>APRS,WIDE1-1*:>used",
        "W8TEST-9>APRS,NOGATE:>no",
        "W8TEST-9>APRS,TCPIP*:>inet",
        "W8TEST-9>APRS,TCPXX*:>inet",
        "W8TEST-9>APRS:}W9TST>APRS,TCPIP,W8TEST-9*:>gate",
        "W8TEST-8>APRS:>different",
        "W8TEST-9>APRS,WIDE2*:>digi"
    };
    for (unsigned i=0;i<sizeof blocks/sizeof blocks[0];i++) {
        init();mail_gateway(1,ME);input(blocks[i],0,1);input(REMOTE,1,20);CHECK(!mail_pick(21,1,&job));
    }
    const char *reject[]={
        "K8NET>APRS,qAC,T2::W8TEST-9 :?PING",
        "K8NET>APRS,qAC,T2::W8TEST-9 :PARM.A,B",
        "K8NET>APRS,qAC,T2:!4000.00N/11600.00E>",
        "K8NET>APRS,TCPXX*,qAC,T2::W8TEST-9 :xx",
        "K8NET>APRS,TCPIP*,qAX,T2::W8TEST-9 :xx",
        "K8NET>APRS,RFONLY,qAR,T2::W8TEST-9 :xx",
        "K8NET>APRS,NOGATE,qAO,T2::W8TEST-9 :xx",
        "K8NET>APRS,qAC,T2:}N1NET>APRS::W8TEST-9 :xx",
        "K8NET>APRS,qAC,T2::W8TEST-9 :xx{123456",
        "K8NET>APRS,qAC,T2::W8TEST-9 :xx{1\r\n",
        "K8NET>APRS,qAC,T2::W8TEST-9 :xx|bad",
        "K8NET>APRS,qAC,T2::W8TEST-8 :xx",
        "K8NET>APRS::W8TEST-9 :xx",
        ME ">APRS,qAC,T2::W8TEST-9 :xx",
        "K8NET>APRS,qAR," ME "::W8TEST-9 :own-gate",
        "K8NET>APRS,qAR," ME ":" TO "loop"
    };
    for (unsigned i=0;i<sizeof reject/sizeof reject[0];i++) {
        init();mail_gateway(1,ME);input(DIRECT,0,1);input(reject[i],1,21);CHECK(!mail_pick(22,1,&job));
    }
    init();mail_gateway(1,ME);input(DIRECT,0,1);input(REMOTE,1,MAIL_HEARD+1);CHECK(!mail_pick(MAIL_HEARD+2,1,&job));
    init();mail_gateway(1,ME);input(DIRECT,0,1);input("K8NET>APRS,WIDE1-1*:>rf",0,10);input(REMOTE,1,12);
    CHECK(!mail_pick(13,1,&job));
    init();mail_gateway(1,ME);input(DIRECT,0,1);input("W8TEST-9>APRS,TCPIP*,qAC,T2:>net",1,10);
    input(REMOTE,1,12);CHECK(!mail_pick(13,1,&job));
    init();mail_gateway(1,ME);input(DIRECT,0,1);input(REMOTE,1,10);
    input("K8NET>APRS:>newly local",0,11);CHECK(!mail_pick(14,1,&job));
    init();mail_gateway(1,ME);input(DIRECT,0,1);
    input("K8NET>APRS,qAR,W1XYZ::W8TEST-9 :ackXV",1,12);
    CHECK(mail_pick(13,1,&job));CHECK_STR(job.info,"}K8NET>APRS,TCPIP,K1ABC-9*::W8TEST-9 :ackXV");
    mail_stop(M_STOP);CHECK(!mail_live(&job,14));
}
int main(void)
{
    retry(2000);retry(0xfffffe50u);responses();acks();bridge();
    return check_done("test_p2_mail");
}
