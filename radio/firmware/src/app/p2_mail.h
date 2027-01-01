/* Shared between the card task (received frames) and the GUI (operator and
 * schedule). No keying, socket, settings or time access in the engine. */
#ifndef APP_P2_MAIL_H
#define APP_P2_MAIL_H
#include "p2_packet.h"
#define MAIL_ROWS 4
#define MAIL_LEN 67
#define MAIL_INFO 146
#define MAIL_WAIT 30000u
#define MAIL_MAX 5
#define MAIL_HEARD 1800000u
#define MAIL_GAP 5000u
#define MAIL_LEASE 15000u
enum { M_QUEUED, M_WAIT, M_ACKED, M_REJ, M_TIMEOUT, M_CANCEL, M_FAILED };
enum { MAIL_NONE, MAIL_ACK, MAIL_USER, MAIL_BRIDGE };
enum { M_OK, M_LOCK, M_CALL, M_FULL, M_BAND, M_INVALID, M_BUSY, M_STOP, M_OFF, M_IDLE, M_OTHER };
enum { M_DUP=1, M_REPLY=2, M_WRAPPED=4, M_MINE=8, M_UNREAD=16, M_ALERT=32 };
struct mail_row {
    uint32_t key,at,deadline,hz;
    char own[10],to[10],text[MAIL_LEN+1],id[6];
    uint8_t state,tries,limit,reason;
};
struct mail_view {
    uint32_t serial,acks,down,filter,duplicate,lost;
    uint8_t ack,retry,active,waiting,queued,online,reason;
};
struct mail_job {
    uint32_t key,hz,expiry;
    uint8_t kind;
    char from[10],info[MAIL_INFO];
};
struct mail_event {
    uint32_t time,hz,permit;
    uint8_t net,inner,route,control,private_path,digital,seen_net,heard,valid;
    char sender[10],dest[10],entry[12],to[10],id[6],reply[6],body[MAIL_LEN+1],data[92];
};
/* Pure helpers. Events are constructed before entering the short shared section. */
int mail_parse(const char *s,int n,int net,struct mail_event *e);
int mail_identity(const char *s);
int mail_text(const char *s);
int mail_format(const struct mail_event *e,const char *own,char *out);
/* Externally serialized operations. All storage lasts for this boot only. */
uint32_t mail_ticket(void);
void mail_read(struct mail_view *v);
int mail_get(int row,struct mail_row *out);
int mail_by_key(uint32_t key,struct mail_row *out);
void mail_reset(void);
int mail_authorize(const char *own,uint32_t hz);
int mail_matches(const char *own,uint32_t hz);
int mail_ack(int on);
void mail_retry(int on);
int mail_gateway(int on,const char *gate);
void mail_stop(int why);
int mail_cancel(uint32_t key);
int mail_clear(void);
int mail_send(const char *to,const char *text,uint32_t now,uint32_t utc,uint32_t *key);
uint8_t mail_observe(const struct mail_event *e,uint32_t now,uint32_t hz);
int mail_pick(uint32_t now,int clear,struct mail_job *out);
int mail_live(const struct mail_job *job,uint32_t now);
void mail_finish(const struct mail_job *job,uint32_t now,int why);
int mail_needed(void);
/* Front-panel adapter. */
int p2_mail_call(char *out);
int p2_mail_arm(int down);
void p2_mail_poll(void);
int p2_mail_key(int mode,int src);
int p2_tools_blocks_mail(void);
void p2_mail_view(struct mail_view *v);
int p2_mail_row(int row,uint32_t key,struct mail_row *out);
void p2_mail_abort(void);
#endif
