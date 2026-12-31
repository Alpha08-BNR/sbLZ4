#ifndef SBLZ_H
#define SBLZ_H

#include "sbx.h"

#ifndef SBLZ_CHUNK
#define SBLZ_CHUNK 256u
#endif

_Static_assert(SBLZ_CHUNK >= 64u && SBLZ_CHUNK <= 32767u, "SBLZ_CHUNK");

typedef int (*sblz_sink_fn)(void *ctx, const uint8_t *data, uint16_t len);

int sblz_foreach(sbx *s, uint8_t work[SBLZ_CHUNK], sblz_sink_fn sink, void *ctx);
int sblz_decode_all(sbx *s, uint8_t *out, uint32_t cap, uint32_t *len);

#endif
