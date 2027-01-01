/* Separate sources and preserved original display lines. Only p2_letter and
 * p2_mail may construct an eligible third-party message for the radio. */
#ifndef P2_PACKET_H
#define P2_PACKET_H
#include <stdint.h>
#define AX_LINE 512
#define AX_CALL 11
enum { AX_TEXT, AX_POSITION, AX_MESSAGE, AX_WEATHER, AX_OBJECT, AX_IGATE };
struct ax_packet {
    int32_t lat,lon;
    uint32_t seq,at,utc,hz;
    int32_t metres;                 /* -1 without both positions at receipt */
    int16_t bearing;                /* true north, at receipt */
    uint8_t located,kind,net,mail;
    char call[AX_CALL],symbol[3],to[11],comment[70],raw[174],number[6];
};
int ax_call(const char *s,int require_digit);
int ax_parse(const char *s,int n,struct ax_packet *p);
int ax_gate(const char *s,int n,const char *own,char out[AX_LINE+1],uint32_t *id,int mode);
int ax_verified(const char *line,const char *user);
int ax_filter(char *out,int size,int32_t lat,int32_t lon,unsigned km);
int ax_beacon(char out[AX_LINE+1],const char *user,int32_t lat,int32_t lon,int gate);
#endif
