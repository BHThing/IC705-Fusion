/* P2.6. UI requests, packet history, and the Wi-Fi task's connection. */
#ifndef APP_P2_GATE_H
#define APP_P2_GATE_H
#include "p2_packet.h"
#include "settings.h"
#define P2_RF_ROWS 64
#define P2_IS_ROWS 32
#define P2_LOCAL 8
enum { NOTICE_AUTO, NOTICE_TAP, NOTICE_POS, NOTICE_MSG };
enum { G_ALERT=64, G_SECS=7, G_KEEP=3, G_MUTE=5, G_POSITION=8 };
enum gate_phase { IG_OFF, IG_WIFI, IG_DNS, IG_CONNECT, IG_LOGIN, IG_RX, IG_OK, IG_DENIED, IG_RETRY, IG_FULL };
enum { G_BIND, G_RX, G_NEAR, G_SERVER, G_RADIUS, G_NET, G_RF, G_POST, G_AUTO, G_RECONNECT, G_FORGET, G_MANUAL };
enum { G_GOOD, G_FM_FIRST, G_NO_CALL, G_NEED_VERIFY, G_BAD_PASS, G_NEED_POSITION,
       G_NOT_BOUND, G_NOT_READY, G_COOLDOWN, G_BUSY, G_NO_MEM, G_RF_ID };
struct p2_gate_info {
    struct saved_aprs cfg;
    uint32_t seq,rf,net,relayed,discard,dropped,posted,wait_ms,seen_ms;
    uint8_t phase,connect,near,relay,minutes,pass,watch,read_error,manual;
    uint8_t unread,local,location,pend;
};
struct gate_login {
    char user[12],code[7];
    uint32_t version;
    uint16_t km;
    uint8_t enabled,server,near,relay,minutes;
};
void p2_gate_gui(void);                     /* GUI owns the decoder demand */
void p2_gate_rf(const char *line,int n);    /* the modem's frame callback */
void p2_gate_card(void);                    /* remote task, drains both input queues */
void p2_gate_read(struct p2_gate_info *out);
uint32_t p2_gate_hz(void);
int p2_gate_control(int which,int value);
int p2_gate_identity(int secret,const char *s);
int p2_gate_history(int net,unsigned newest,struct ax_packet *p);
uint32_t p2_gate_generation(void);
int p2_gate_letter(unsigned newest,struct ax_packet *p);
int p2_gate_notice(int which,struct ax_packet *p);
int p2_gate_unread(uint32_t seq,int unread);
void p2_gate_view(int32_t lat,int32_t lon,unsigned mpp,int follow);
const char *p2_gate_server(unsigned n);
int p2_gate_wifi(int connected,uint32_t now);
void p2_gate_lost(void);
/* Transport owned solely by the normal Wi-Fi task. */
int ig_socket_start(const char *host);
int ig_socket_link(void);
int ig_socket_read(uint8_t *dst,int n);
int ig_socket_send(const uint8_t *data,int n);
void ig_socket_end(int lost);
#if SIM
void p2_gate_sim_is(const char *line);
void p2_gate_sim_peer(int status);
void p2_gate_sim_service(void);
#endif
#endif
