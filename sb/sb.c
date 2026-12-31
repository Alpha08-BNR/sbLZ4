#include "sb.h"
#include <stdio.h>
#include <string.h>

#define FLAG_BINARY 1u
#define FLAG_LOWER 2u
#define IO_PAIRS 32768u
#define STREAM_PAIRS 1364u
#define MAX_NIBBLES (UINT64_C(1) << 62)

_Static_assert(STREAM_PAIRS % 2u == 0u && STREAM_PAIRS * 3u <= SB_STREAM_BUF, "stream chunk");

static const char ALPHA[65] =
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";

static const uint8_t REV[256] = {
    ['0']=1,['1']=2,['2']=3,['3']=4,['4']=5,['5']=6,['6']=7,['7']=8,
    ['8']=9,['9']=10,['A']=11,['B']=12,['C']=13,['D']=14,['E']=15,['F']=16,
    ['G']=17,['H']=18,['I']=19,['J']=20,['K']=21,['L']=22,['M']=23,['N']=24,
    ['O']=25,['P']=26,['Q']=27,['R']=28,['S']=29,['T']=30,['U']=31,['V']=32,
    ['W']=33,['X']=34,['Y']=35,['Z']=36,['a']=37,['b']=38,['c']=39,['d']=40,
    ['e']=41,['f']=42,['g']=43,['h']=44,['i']=45,['j']=46,['k']=47,['l']=48,
    ['m']=49,['n']=50,['o']=51,['p']=52,['q']=53,['r']=54,['s']=55,['t']=56,
    ['u']=57,['v']=58,['w']=59,['x']=60,['y']=61,['z']=62,['-']=63,['_']=64
};

static const uint8_t HEX[256] = {
    ['0']=1,['1']=2,['2']=3,['3']=4,['4']=5,
    ['5']=6,['6']=7,['7']=8,['8']=9,['9']=10,
    ['A']=32|11,['B']=32|12,['C']=32|13,['D']=32|14,['E']=32|15,['F']=32|16,
    ['a']=64|11,['b']=64|12,['c']=64|13,['d']=64|14,['e']=64|15,['f']=64|16
};

static inline void put12(uint8_t *out, uint32_t v)
{
    out[0] = (uint8_t)ALPHA[(v >> 6) & 0x3F];
    out[1] = (uint8_t)ALPHA[v & 0x3F];
}

static size_t enc_block(int binary, const uint8_t *restrict in, size_t n,
                        uint8_t *restrict out, uint32_t *bad, uint32_t *cases)
{
    size_t i = 0, o = 0;
    uint32_t b = 0, c = 0;

    if (binary) {
        for (; i + 3 <= n; i += 3, o += 4) {
            uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8 | in[i + 2];
            put12(out + o, v >> 12);
            put12(out + o + 2, v & 0xFFF);
        }
        if (i < n) {
            uint32_t v = (uint32_t)in[i] << 16;
            if (n - i == 2) v |= (uint32_t)in[i + 1] << 8;
            put12(out + o, v >> 12);
            o += 2;
            if (n - i == 2) {
                put12(out + o, v & 0xFFF);
                o += 2;
            }
        }
        return o;
    }

    for (; i + 3 <= n; i += 3, o += 2) {
        uint32_t x = HEX[in[i]], y = HEX[in[i + 1]], z = HEX[in[i + 2]];
        uint32_t a = (x & 31) - 1u, d = (y & 31) - 1u, e = (z & 31) - 1u;
        b |= a | d | e;
        c |= x | y | z;
        put12(out + o, (a << 8 | d << 4 | e) & 0xFFF);
    }
    if (i < n) {
        uint32_t v = 0;
        for (size_t k = 0; k < 3; k++) {
            uint32_t d = 0;
            if (i + k < n) {
                uint32_t x = HEX[in[i + k]];
                d = (x & 31) - 1u;
                c |= x;
                b |= d;
            }
            v = v << 4 | (d & 15);
        }
        put12(out + o, v);
        o += 2;
    }
    *bad |= b;
    *cases |= c;
    return o;
}

static int enc_status(uint32_t bad, uint32_t cases)
{
    if (bad > 15) return SB_E_CHAR;
    if ((cases & 96) == 96) return SB_E_CASE;
    return SB_OK;
}

static void make_header(uint8_t h[SB_HEADER_SIZE], uint64_t nibbles, unsigned flags)
{
    memcpy(h, "SB1", 3);
    h[3] = (uint8_t)ALPHA[flags];
    h[4] = (uint8_t)ALPHA[nibbles % 3];
    for (unsigned i = 0; i < 11; i++)
        h[5 + i] = (uint8_t)ALPHA[(nibbles >> (60 - 6 * i)) & 0x3F];
}

static int parse_header(const uint8_t h[SB_HEADER_SIZE], sb_info *info)
{
    uint64_t len = 0;
    unsigned flags = REV[h[3]] - 1u;
    unsigned rem = REV[h[4]] - 1u;

    if (memcmp(h, "SB1", 3) != 0 || flags > 2 || rem > 2) return SB_E_FORMAT;
    for (unsigned i = 0; i < 11; i++) {
        uint32_t v = REV[h[5 + i]] - 1u;
        if (v > (i == 0 ? 3u : 63u)) return SB_E_FORMAT;
        len = len << 6 | v;
    }
    if (len > MAX_NIBBLES || len % 3 != rem || ((flags & FLAG_BINARY) && (len & 1)))
        return SB_E_FORMAT;
    info->nibbles = len;
    info->flags = flags;
    return SB_OK;
}

static int dec_chunk(unsigned flags, const uint8_t *in, size_t pairs,
                     uint64_t *left, uint8_t *out, size_t *out_len)
{
    uint32_t bad = 0;
    uint8_t pad = 0;
    size_t n, made, o = 0;

    if (flags & FLAG_BINARY) {
        size_t i = 0;
        for (; i + 2 <= pairs; i += 2, o += 3) {
            uint32_t a = REV[in[2 * i]] - 1u, b = REV[in[2 * i + 1]] - 1u;
            uint32_t c = REV[in[2 * i + 2]] - 1u, d = REV[in[2 * i + 3]] - 1u;
            uint32_t v = a << 18 | b << 12 | c << 6 | d;
            bad |= a | b | c | d;
            out[o] = (uint8_t)(v >> 16);
            out[o + 1] = (uint8_t)(v >> 8);
            out[o + 2] = (uint8_t)v;
        }
        if (i < pairs) {
            uint32_t a = REV[in[2 * i]] - 1u, b = REV[in[2 * i + 1]] - 1u;
            uint32_t v = a << 6 | b;
            bad |= a | b;
            out[o++] = (uint8_t)(v >> 4);
            pad |= (uint8_t)(v & 0x0F);
        }
        made = o;
        n = *left / 2 < made ? (size_t)(*left / 2) : made;
        for (size_t k = n; k < made; k++) pad |= out[k];
        *left -= 2 * (uint64_t)n;
    } else {
        const char *digits = (flags & FLAG_LOWER) ? "0123456789abcdef" : "0123456789ABCDEF";
        for (size_t i = 0; i < pairs; i++, o += 3) {
            uint32_t a = REV[in[2 * i]] - 1u, b = REV[in[2 * i + 1]] - 1u;
            uint32_t v = a << 6 | b;
            bad |= a | b;
            out[o] = (uint8_t)digits[(v >> 8) & 0x0F];
            out[o + 1] = (uint8_t)digits[(v >> 4) & 0x0F];
            out[o + 2] = (uint8_t)digits[v & 0x0F];
        }
        made = o;
        n = *left < made ? (size_t)*left : made;
        for (size_t k = n; k < made; k++) pad |= (uint8_t)(out[k] ^ '0');
        *left -= n;
    }
    if (bad > 63) return SB_E_CHAR;
    if (pad) return SB_E_FORMAT;
    *out_len = n;
    return SB_OK;
}

size_t sb_encoded_size(size_t hex_len)
{
    return SB_HEADER_SIZE + 2 * (hex_len / 3 + (hex_len % 3 != 0));
}

int sb_encode(const char *hex, size_t n, char *out, size_t cap, size_t *out_len)
{
    uint32_t bad = 0, cases = 0;
    uint8_t *o = (uint8_t *)out;

    if ((uint64_t)n > MAX_NIBBLES || cap < sb_encoded_size(n)) return SB_E_SPACE;
    size_t body = enc_block(0, (const uint8_t *)hex, n, o + SB_HEADER_SIZE, &bad, &cases);
    int rc = enc_status(bad, cases);
    if (rc) return rc;
    make_header(o, n, (cases & 64) ? FLAG_LOWER : 0);
    *out_len = SB_HEADER_SIZE + body;
    return SB_OK;
}

int sb_decode(const char *sb, size_t n, void *out, size_t cap, size_t *out_len)
{
    const uint8_t *in = (const uint8_t *)sb;
    uint8_t *dst = out;
    uint8_t tail[6];
    sb_info info;
    size_t a = 0, b = 0;

    if (n < SB_HEADER_SIZE) return SB_E_FORMAT;
    int rc = parse_header(in, &info);
    if (rc) return rc;
    uint64_t pairs = (info.nibbles + 2) / 3;
    if ((uint64_t)(n - SB_HEADER_SIZE) != 2 * pairs) return SB_E_FORMAT;
    uint64_t need = (info.flags & FLAG_BINARY) ? info.nibbles / 2 : info.nibbles;
    if (need > cap) return SB_E_SPACE;

    uint64_t left = info.nibbles;
    size_t bulk = pairs ? (size_t)((pairs - 1) & ~UINT64_C(1)) : 0;
    in += SB_HEADER_SIZE;
    if (bulk) {
        rc = dec_chunk(info.flags, in, bulk, &left, dst, &a);
        if (rc) return rc;
    }
    if (pairs) {
        rc = dec_chunk(info.flags, in + 2 * bulk, (size_t)pairs - bulk, &left, tail, &b);
        if (rc) return rc;
        memcpy(dst + a, tail, b);
    }
    *out_len = a + b;
    return SB_OK;
}

static size_t read_full(sb_read_fn read, void *ctx, uint8_t *dst, size_t n)
{
    size_t got = 0;
    while (got < n) {
        size_t r = read(ctx, dst + got, n - got);
        if (r == 0 || r > n - got) break;
        got += r;
    }
    return got;
}

size_t sb_file_reader(void *ctx, void *dst, size_t n)
{
    return fread(dst, 1, n, (FILE *)ctx);
}

static _Alignas(64) uint8_t io_in[2 * IO_PAIRS];
static _Alignas(64) uint8_t io_out[3 * IO_PAIRS];

static int encode_stream(FILE *in, FILE *out, int binary)
{
    uint8_t header[SB_HEADER_SIZE] = {0};
    uint32_t bad = 0, cases = 0;
    uint64_t total = 0;
    const size_t want = 3 * (IO_PAIRS / 2);
    size_t got;

    if (fwrite(header, 1, sizeof header, out) != sizeof header) return SB_E_IO;
    do {
        got = read_full(sb_file_reader, in, io_in, want);
        total += binary ? 2 * (uint64_t)got : got;
        size_t made = enc_block(binary, io_in, got, io_out, &bad, &cases);
        int rc = enc_status(bad, cases);
        if (rc) return rc;
        if (fwrite(io_out, 1, made, out) != made) return SB_E_IO;
    } while (got == want);

    if (ferror(in)) return SB_E_IO;
    make_header(header, total, binary ? FLAG_BINARY : (cases & 64) ? FLAG_LOWER : 0);
    if (fseek(out, 0, SEEK_SET) != 0) return SB_E_IO;
    if (fwrite(header, 1, sizeof header, out) != sizeof header) return SB_E_IO;
    return SB_OK;
}

static int decode_stream(FILE *in, FILE *out)
{
    sb_info info;

    if (read_full(sb_file_reader, in, io_in, SB_HEADER_SIZE) != SB_HEADER_SIZE)
        return SB_E_FORMAT;
    int rc = parse_header(io_in, &info);
    if (rc) return rc;

    uint64_t pairs = (info.nibbles + 2) / 3;
    uint64_t left = info.nibbles;
    while (pairs) {
        size_t p = pairs < IO_PAIRS ? (size_t)pairs : IO_PAIRS;
        size_t made = 0;
        if (read_full(sb_file_reader, in, io_in, 2 * p) != 2 * p) return SB_E_FORMAT;
        rc = dec_chunk(info.flags, io_in, p, &left, io_out, &made);
        if (rc) return rc;
        if (fwrite(io_out, 1, made, out) != made) return SB_E_IO;
        pairs -= p;
    }
    if (fgetc(in) != EOF) return SB_E_FORMAT;
    return ferror(in) ? SB_E_IO : SB_OK;
}

static int with_files(const char *in_path, const char *out_path, int mode)
{
    if (strcmp(in_path, out_path) == 0) return SB_E_IO;
    FILE *in = fopen(in_path, "rb");
    if (!in) return SB_E_IO;
    FILE *out = fopen(out_path, "wb");
    if (!out) {
        fclose(in);
        return SB_E_IO;
    }
    setvbuf(in, NULL, _IONBF, 0);
    setvbuf(out, NULL, _IONBF, 0);
    int rc = mode < 0 ? decode_stream(in, out) : encode_stream(in, out, mode);
    fclose(in);
    if (fclose(out) != 0 && rc == SB_OK) rc = SB_E_IO;
    if (rc) remove(out_path);
    return rc;
}

int sb_encode_file(const char *in_path, const char *out_path, int binary)
{
    return with_files(in_path, out_path, binary != 0);
}

int sb_decode_file(const char *in_path, const char *out_path)
{
    return with_files(in_path, out_path, -1);
}

int sb_stream_open(sb_stream *s, sb_read_fn read, void *ctx)
{
    s->read = read;
    s->ctx = ctx;
    s->pairs_left = 0;
    s->nibbles_left = 0;
    s->error = SB_E_FORMAT;
    if (read_full(read, ctx, s->buf, SB_HEADER_SIZE) != SB_HEADER_SIZE) return s->error;
    s->error = parse_header(s->buf, &s->info);
    if (s->error) return s->error;
    s->pairs_left = (s->info.nibbles + 2) / 3;
    s->nibbles_left = s->info.nibbles;
    return SB_OK;
}

int sb_stream_next(sb_stream *s, const uint8_t **chunk, size_t *len)
{
    if (s->error) return s->error;
    if (s->pairs_left == 0) {
        if (s->read(s->ctx, s->buf, 1) != 0) return s->error = SB_E_FORMAT;
        return 0;
    }
    size_t p = s->pairs_left < STREAM_PAIRS ? (size_t)s->pairs_left : STREAM_PAIRS;
    uint8_t *src = s->buf + SB_STREAM_BUF - 2 * p;
    if (read_full(s->read, s->ctx, src, 2 * p) != 2 * p) return s->error = SB_E_FORMAT;
    int rc = dec_chunk(s->info.flags, src, p, &s->nibbles_left, s->buf, len);
    if (rc) return s->error = rc;
    s->pairs_left -= p;
    *chunk = s->buf;
    return 1;
}

int sb_stream_run(sb_stream *s, sb_sink_fn sink, void *ctx)
{
    const uint8_t *chunk;
    size_t len;
    int rc;

    while ((rc = sb_stream_next(s, &chunk, &len)) == 1)
        if (sink(ctx, chunk, len) != 0) return SB_E_ABORT;
    return rc;
}

void sb_push_init(sb_push *s, sb_sink_fn sink, void *ctx)
{
    s->sink = sink;
    s->ctx = ctx;
    s->pairs_left = 0;
    s->nibbles_left = 0;
    s->fill = 0;
    s->ready = 0;
    s->error = SB_OK;
}

int sb_push_feed(sb_push *s, const void *data, size_t n)
{
    const uint8_t *in = data;

    while (n && !s->error) {
        size_t p = s->pairs_left < STREAM_PAIRS ? (size_t)s->pairs_left : STREAM_PAIRS;
        size_t need = s->ready ? 2 * p : SB_HEADER_SIZE;
        if (need == 0) return s->error = SB_E_FORMAT;

        uint8_t *dst = s->ready ? s->buf + SB_STREAM_BUF - need : s->buf;
        size_t take = need - s->fill < n ? need - s->fill : n;
        memcpy(dst + s->fill, in, take);
        s->fill += take;
        in += take;
        n -= take;
        if (s->fill < need) break;
        s->fill = 0;

        if (!s->ready) {
            s->error = parse_header(s->buf, &s->info);
            if (s->error) break;
            s->ready = 1;
            s->pairs_left = (s->info.nibbles + 2) / 3;
            s->nibbles_left = s->info.nibbles;
        } else {
            size_t len = 0;
            s->error = dec_chunk(s->info.flags, dst, p, &s->nibbles_left, s->buf, &len);
            if (s->error) break;
            s->pairs_left -= p;
            if (s->sink(s->ctx, s->buf, len) != 0) s->error = SB_E_ABORT;
        }
    }
    return s->error;
}

int sb_push_finish(const sb_push *s)
{
    if (s->error) return s->error;
    return s->ready && s->pairs_left == 0 && s->fill == 0 ? SB_OK : SB_E_FORMAT;
}

const char *sb_strerror(int code)
{
    switch (code) {
    case SB_OK: return "OK";
    case SB_E_IO: return "file read/write error";
    case SB_E_FORMAT: return "corrupted or truncated .sb file";
    case SB_E_CHAR: return "invalid character";
    case SB_E_CASE: return "mixed-case hex input";
    case SB_E_SPACE: return "buffer too small";
    case SB_E_ABORT: return "aborted by callback";
    default: return "unknown error";
    }
}
