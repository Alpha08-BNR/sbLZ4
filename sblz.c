#include "sblz.h"

typedef struct { sbx *s; uint32_t pos, end; } input;

static int next(input *in, uint8_t *b)
{
    if (in->pos >= in->end) return SBX_E_DATA;
    int rc = sbx_byte(in->s, in->pos++, b);
    return rc == SBX_END ? SBX_E_DATA : rc;
}

static int word(input *in, uint16_t *v)
{
    uint8_t lo, hi;
    int rc = next(in, &lo);
    if (!rc) rc = next(in, &hi);
    if (!rc) *v = (uint16_t)(lo | (uint16_t)hi << 8);
    return rc;
}

static int extend(input *in, uint32_t *n)
{
    uint8_t b;
    if (*n != 15) return SBX_OK;
    do {
        int rc = next(in, &b);
        if (rc) return rc;
        *n += b;
        if (*n > SBLZ_CHUNK) return SBX_E_DATA;
    } while (b == 255);
    return SBX_OK;
}

static int literals(input *in, uint8_t *dst, uint32_t n)
{
    while (n--) {
        int rc = next(in, dst++);
        if (rc) return rc;
    }
    return SBX_OK;
}

static int lz4_chunk(input *in, uint8_t *dst, uint32_t size)
{
    uint32_t o = 0;

    for (;;) {
        uint8_t token;
        uint16_t off;
        int rc = next(in, &token);
        if (rc) return rc;
        uint32_t lit = token >> 4, match = token & 15u;
        if ((rc = extend(in, &lit))) return rc;
        if (lit > size - o) return SBX_E_DATA;
        if ((rc = literals(in, dst + o, lit))) return rc;
        o += lit;
        if (in->pos == in->end) return o == size ? SBX_OK : SBX_E_DATA;
        if ((rc = word(in, &off))) return rc;
        if ((rc = extend(in, &match))) return rc;
        match += 4;
        if (off == 0 || off > o || match > size - o) return SBX_E_DATA;
        for (; match; match--, o++) dst[o] = dst[o - off];
    }
}

static int frame(input *in, uint8_t *dst, uint32_t cap, uint16_t *len)
{
    uint16_t head, size;
    int rc;

    in->end = in->pos + 4;
    if ((rc = word(in, &head)) || (rc = word(in, &size))) return rc;
    uint32_t n = head & 0x7FFFu;
    *len = size;
    if (head == 0 && size == 0) return SBX_OK;
    if (n == 0 || size == 0 || size > SBLZ_CHUNK) return SBX_E_DATA;
    if (size > cap) return SBX_E_SPACE;
    in->end = in->pos + n;
    if (head & 0x8000u) return n == size ? literals(in, dst, n) : SBX_E_DATA;
    return lz4_chunk(in, dst, size);
}

int sblz_foreach(sbx *s, uint8_t work[SBLZ_CHUNK], sblz_sink_fn sink, void *ctx)
{
    input in = {s, 0, 0};
    uint16_t len;

    for (;;) {
        int rc = frame(&in, work, SBLZ_CHUNK, &len);
        if (rc || len == 0) return rc;
        if (sink(ctx, work, len)) return SBX_E_SINK;
    }
}

int sblz_decode_all(sbx *s, uint8_t *out, uint32_t cap, uint32_t *total)
{
    input in = {s, 0, 0};
    uint32_t o = 0;
    uint16_t len;

    *total = 0;
    for (;;) {
        int rc = frame(&in, out + o, cap - o, &len);
        if (rc) return rc;
        if (len == 0) break;
        o += len;
    }
    *total = o;
    return SBX_OK;
}
