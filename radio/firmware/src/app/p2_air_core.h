/* RX only. Fractions of an image are never files. The RAM limit also
 * bounds the CPU and card footprint of a single received message. */
#ifndef APP_P2_AIR_CORE_H
#define APP_P2_AIR_CORE_H
#include <stdint.h>
enum { AIR_MAX=65536, AIR_CHUNK=1024, AIR_FRAME=40 };
enum { AIR_NONE=0, AIR_START, AIR_NEXT, AIR_COMPLETE, AIR_BAD=-1 };
/* fn,ft are decoded FICH values. ok requires a good FICH and both DCHs. */
struct air_frame { uint8_t fn,ft,ok,dgid,bytes[AIR_FRAME]; };
struct air_rx {
    uint8_t block[320], part[12+AIR_CHUNK], owner[15];
    unsigned fn,ft,expect,received,part_n,need,number,blocks,code,sc,sc_in;
    uint16_t total;
    uint8_t *jpeg;
};
void air_init(struct air_rx *r,uint8_t *jpeg);
int air_feed(struct air_rx *r,const struct air_frame *f);
int air_baseline(const uint8_t *data,unsigned n,unsigned *w,unsigned *h);
#endif
