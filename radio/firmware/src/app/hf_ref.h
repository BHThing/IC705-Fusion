/* HAMQSL / N0NBH global day and night guidance, distinct from PROP's
 * path estimator and from the radio's measured receive level. */
#ifndef HF_REF_H
#define HF_REF_H
#include <stdint.h>

enum { HF_UNKNOWN, HF_POOR, HF_FAIR, HF_GOOD };
enum { HF_DAY, HF_NIGHT };
#define HF_GROUPS 4
#define HF_INTERVAL 3600u              /* provider's minimum polling interval */
#define HF_EXPIRES 10800u              /* three hours after source time */
#define HF_MAGIC 0x31464853u           /* SHF1 */

/* A little-endian 36 byte record. The request time is persisted even
 * after a failed request, so reopening the app does not hammer a server. */
struct hf_ref {
    uint32_t magic, asked, updated;
    uint16_t sfi, spots, a, k;
    uint8_t level[2][HF_GROUPS];        /* 80-40, 30-20, 17-15 and 12-10 m */
    uint32_t reserved;
    uint32_t crc;
};

int hf_valid(const struct hf_ref *p);
void hf_seal(struct hf_ref *p);
int hf_fresh(const struct hf_ref *p, uint32_t now);
int hf_due(const struct hf_ref *p, uint32_t now);
int hf_group(uint32_t hz);              /* -1 = no guidance for this band */
uint32_t hf_colour(int level);
int hf_period(uint32_t utc, int fix, int32_t lat, int32_t lon, const char *grid);

/* Each binary keeps its own copy. Only the card task accesses FAT. */
void hf_card_load(void);
int hf_ref_get(struct hf_ref *out);     /* false until the card task has looked */
void hf_publish(const struct hf_ref *p);
void hf_card_poll(void);
int hf_card_state(void);                /* 1 saved, -1 failed, 0 none, 2 pending */
#endif
