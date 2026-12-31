#ifndef SBX_H
#define SBX_H

#include <stdint.h>

#define SBX_CHARS 64u
#define SBX_RAW 48u
#define SBX_DATA 44u

enum { SBX_OK = 0, SBX_END = 1, SBX_E_READ = -1, SBX_E_DATA = -2, SBX_E_SINK = -3, SBX_E_SPACE = -4 };

typedef int (*sbx_read_fn)(void *ctx, uint32_t off, uint8_t *dst, uint16_t n);
typedef int (*sbx_sink_fn)(void *ctx, const uint8_t *data, uint8_t len);

typedef struct {
    uint8_t buf[SBX_CHARS];
    sbx_read_fn read;
    void *ctx;
    uint32_t block;
    uint8_t len;
} sbx;

void sbx_init(sbx *s, sbx_read_fn read, void *ctx);
int sbx_load(sbx *s, uint32_t block);
int sbx_byte(sbx *s, uint32_t addr, uint8_t *out);
int sbx_foreach(sbx *s, sbx_sink_fn sink, void *ctx);
int sbx_decode_all(sbx *s, uint8_t *out, uint32_t cap, uint32_t *len);
uint16_t sbx_crc(const uint8_t *p, uint8_t n);

#endif
