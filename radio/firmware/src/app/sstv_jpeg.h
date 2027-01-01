#ifndef SSTV_JPEG_H
#define SSTV_JPEG_H
#include <stdint.h>
/* Card task only, scratch owned by the decoder. Decode the three IC-705
 * picture sizes to an RGB565 SSTV BMP. Never publish a partial result. */
struct sstv_source;
int sstv_jpeg(const uint8_t *src, uint32_t size, uint8_t *bmp, struct sstv_source *full);
#endif
