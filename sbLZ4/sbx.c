#include "sbx.h"

#define NONE UINT32_MAX

static int value(uint8_t c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    if (c >= 'a' && c <= 'z') return c - 'a' + 36;
    if (c == '-') return 62;
    if (c == '_') return 63;
    return -1;
}

uint16_t sbx_crc(const uint8_t *p, uint8_t n)
{
    uint16_t crc = 0xFFFF;
    while (n--) {
        crc ^= (uint16_t)((uint16_t)*p++ << 8);
        for (uint8_t i = 0; i < 8; i++)
            crc = (uint16_t)((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    return crc;
}

void sbx_init(sbx *s, sbx_read_fn read, void *ctx)
{
    s->read = read;
    s->ctx = ctx;
    s->block = NONE;
    s->len = 0;
}

int sbx_load(sbx *s, uint32_t block)
{
    uint8_t o = 0;

    if (block == s->block) return SBX_OK;
    s->block = NONE;
    if (block > UINT32_MAX / SBX_CHARS) return SBX_E_DATA;
    if (s->read(s->ctx, block * SBX_CHARS, s->buf, SBX_CHARS)) return SBX_E_READ;
    for (uint8_t i = 0; i < SBX_CHARS; i += 4) {
        uint32_t v = 0;
        for (uint8_t k = 0; k < 4; k++) {
            int d = value(s->buf[i + k]);
            if (d < 0) return SBX_E_DATA;
            v = v << 6 | (uint32_t)d;
        }
        s->buf[o++] = (uint8_t)(v >> 16);
        s->buf[o++] = (uint8_t)(v >> 8);
        s->buf[o++] = (uint8_t)v;
    }
    uint16_t stored = (uint16_t)((uint16_t)s->buf[SBX_RAW - 2] << 8 | s->buf[SBX_RAW - 1]);
    if (sbx_crc(s->buf, SBX_RAW - 2) != stored || s->buf[0] > SBX_DATA ||
        s->buf[1] != (uint8_t)block)
        return SBX_E_DATA;
    s->len = s->buf[0];
    s->block = block;
    return SBX_OK;
}

int sbx_byte(sbx *s, uint32_t addr, uint8_t *out)
{
    int rc = sbx_load(s, addr / SBX_DATA);
    if (rc) return rc;
    uint8_t off = (uint8_t)(addr % SBX_DATA);
    if (off >= s->len) return SBX_END;
    *out = s->buf[2 + off];
    return SBX_OK;
}

int sbx_foreach(sbx *s, sbx_sink_fn sink, void *ctx)
{
    for (uint32_t b = 0;; b++) {
        int rc = sbx_load(s, b);
        if (rc) return rc;
        if (s->len == 0) return SBX_OK;
        if (sink(ctx, s->buf + 2, s->len)) return SBX_E_SINK;
    }
}

int sbx_decode_all(sbx *s, uint8_t *out, uint32_t cap, uint32_t *len)
{
    uint32_t total = 0;

    *len = 0;
    for (uint32_t b = 0;; b++) {
        int rc = sbx_load(s, b);
        if (rc) return rc;
        if (s->len == 0) break;
        if (s->len > cap - total) return SBX_E_SPACE;
        for (uint8_t i = 0; i < s->len; i++) out[total++] = s->buf[2 + i];
    }
    *len = total;
    return SBX_OK;
}
