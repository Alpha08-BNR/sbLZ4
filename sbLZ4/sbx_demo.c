#include "sblz.h"
#include <stdio.h>
#include <string.h>

enum { HALT, PUSH, ADD, SUB, DUP, JNZ, PRINT, SWAP, DROP, NOP, OVER };

typedef struct { const uint8_t *p; uint32_t n, reads; } flash;

static int flash_read(void *ctx, uint32_t off, uint8_t *dst, uint16_t n)
{
    flash *f = ctx;
    if (off > f->n || n > f->n - off) return 1;
    memcpy(dst, f->p + off, n);
    f->reads++;
    return 0;
}

static uint32_t pack(const uint8_t *in, uint32_t n, uint8_t *out)
{
    static const char a[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";
    uint32_t pos = 0, o = 0;
    uint8_t block = 0, len;

    do {
        uint8_t raw[SBX_RAW] = {0};
        len = (uint8_t)(n - pos < SBX_DATA ? n - pos : SBX_DATA);
        raw[0] = len;
        raw[1] = block++;
        memcpy(raw + 2, in + pos, len);
        pos += len;
        uint16_t crc = sbx_crc(raw, SBX_RAW - 2);
        raw[SBX_RAW - 2] = (uint8_t)(crc >> 8);
        raw[SBX_RAW - 1] = (uint8_t)crc;
        for (uint32_t i = 0; i < SBX_RAW; i += 3) {
            uint32_t v = (uint32_t)raw[i] << 16 | (uint32_t)raw[i + 1] << 8 | raw[i + 2];
            for (int k = 18; k >= 0; k -= 6) out[o++] = (uint8_t)a[(v >> k) & 63];
        }
    } while (len);
    return o;
}

static int fetch(sbx *s, uint32_t *pc, uint8_t *v)
{
    return sbx_byte(s, (*pc)++, v) == SBX_OK ? 0 : -1;
}

static int run(sbx *s, int32_t *result)
{
    int32_t st[8];
    uint8_t sp = 0, op, hi, lo;
    uint32_t pc = 0;

    for (uint32_t steps = 0; steps < 100000; steps++) {
        if (fetch(s, &pc, &op)) return -1;
        if (op == HALT) return 0;
        if (op == NOP) continue;
        if (op == PUSH || op == JNZ) {
            if (fetch(s, &pc, &hi) || fetch(s, &pc, &lo)) return -1;
            uint16_t arg = (uint16_t)(hi << 8 | lo);
            if (op == PUSH) {
                if (sp == 8) return -1;
                st[sp++] = arg;
            } else {
                if (sp == 0) return -1;
                if (st[--sp]) pc = arg;
            }
            continue;
        }
        if (sp == 0) return -1;
        if (op == PRINT) {
            *result = st[sp - 1];
            printf("VM output: %ld\n", (long)*result);
        } else if (op == DROP) {
            sp--;
        } else if (op == DUP) {
            if (sp == 8) return -1;
            st[sp] = st[sp - 1];
            sp++;
        } else {
            if (sp < 2) return -1;
            if (op == ADD) {
                st[sp - 2] += st[sp - 1];
                sp--;
            } else if (op == SUB) {
                st[sp - 2] -= st[sp - 1];
                sp--;
            } else if (op == SWAP) {
                int32_t t = st[sp - 1];
                st[sp - 1] = st[sp - 2];
                st[sp - 2] = t;
            } else if (op == OVER) {
                if (sp == 8) return -1;
                st[sp] = st[sp - 2];
                sp++;
            } else {
                return -1;
            }
        }
    }
    return -1;
}

#define HOST_MAX 65536u

static uint8_t plain[HOST_MAX + 1];
#define STREAM_MAX (HOST_MAX + HOST_MAX / 8u)

static uint8_t stream[STREAM_MAX];
static uint8_t packed[(STREAM_MAX / SBX_DATA + 3) * SBX_CHARS];

static uint8_t *put_length(uint8_t *o, uint32_t n)
{
    for (; n >= 255; n -= 255) *o++ = 255;
    *o++ = (uint8_t)n;
    return o;
}

static uint8_t *sequence(uint8_t *o, const uint8_t *lit, uint32_t n, uint32_t off, uint32_t match)
{
    uint32_t m = match ? match - 4 : 0;
    *o++ = (uint8_t)((n < 15 ? n : 15) << 4 | (m < 15 ? m : 15));
    if (n >= 15) o = put_length(o, n - 15);
    memcpy(o, lit, n);
    o += n;
    if (match) {
        *o++ = (uint8_t)off;
        *o++ = (uint8_t)(off >> 8);
        if (m >= 15) o = put_length(o, m - 15);
    }
    return o;
}

static uint32_t lz4_pack(const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint16_t table[4096] = {0};
    uint32_t i = 0, anchor = 0;
    uint8_t *o = out;

    while (i + 12 <= n) {
        uint32_t v;
        memcpy(&v, in + i, 4);
        uint32_t h = (v * 2654435761u) >> 20, ref = table[h];
        table[h] = (uint16_t)(i + 1);
        if (!ref || memcmp(in + ref - 1, in + i, 4)) {
            i++;
            continue;
        }
        uint32_t m = 4;
        while (i + m < n - 5 && in[ref - 1 + m] == in[i + m]) m++;
        o = sequence(o, in + anchor, i - anchor, i - (ref - 1), m);
        i += m;
        anchor = i;
    }
    o = sequence(o, in + anchor, n - anchor, 0, 0);
    return (uint32_t)(o - out);
}

static uint32_t lz_frames(const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint8_t tmp[SBLZ_CHUNK + SBLZ_CHUNK / 255 + 16];
    uint32_t o = 0;

    for (uint32_t i = 0; i < n; i += SBLZ_CHUNK) {
        uint32_t size = n - i < SBLZ_CHUNK ? n - i : SBLZ_CHUNK;
        uint32_t c = lz4_pack(in + i, size, tmp);
        uint32_t raw = c >= size, len = raw ? size : c;
        uint32_t head = len | (raw ? 0x8000u : 0);
        out[o++] = (uint8_t)head;
        out[o++] = (uint8_t)(head >> 8);
        out[o++] = (uint8_t)size;
        out[o++] = (uint8_t)(size >> 8);
        memcpy(out + o, raw ? in + i : tmp, len);
        o += len;
    }
    memset(out + o, 0, 4);
    return o + 4;
}

static int lz_sink(void *ctx, const uint8_t *data, uint16_t len)
{
    return fwrite(data, 1, len, ctx) != len;
}

static int write_sink(void *ctx, const uint8_t *data, uint8_t len)
{
    return fwrite(data, 1, len, ctx) != len;
}

static int tool(const char *mode, const char *in_path, const char *out_path)
{
    int lz = strncmp(mode, "lz", 2) == 0;
    if (lz) mode += 2;
    int packing = strcmp(mode, "pack") == 0;
    if (!packing && strcmp(mode, "full") && strcmp(mode, "stream")) return 2;
    if (strcmp(in_path, out_path) == 0) return 1;

    FILE *in = fopen(in_path, "rb");
    if (!in) return 1;
    uint8_t *src = packing ? plain : packed;
    size_t cap = packing ? sizeof plain : sizeof packed;
    size_t n = fread(src, 1, cap, in);
    int bad = ferror(in) || !feof(in);
    fclose(in);
    if (bad || (packing && n > HOST_MAX)) return 1;

    FILE *out = fopen(out_path, "wb");
    if (!out) return 1;
    int rc = 0;
    flash f = {packed, (uint32_t)n, 0};
    sbx s;
    sbx_init(&s, flash_read, &f);
    if (packing) {
        uint32_t m = lz ? pack(stream, lz_frames(plain, (uint32_t)n, stream), packed)
                        : pack(plain, (uint32_t)n, packed);
        rc = fwrite(packed, 1, m, out) != m;
    } else if (strcmp(mode, "full") == 0) {
        uint32_t len = 0;
        rc = lz ? sblz_decode_all(&s, plain, HOST_MAX, &len)
                : sbx_decode_all(&s, plain, HOST_MAX, &len);
        if (!rc) rc = fwrite(plain, 1, len, out) != len;
    } else {
        uint8_t work[SBLZ_CHUNK];
        rc = lz ? sblz_foreach(&s, work, lz_sink, out) : sbx_foreach(&s, write_sink, out);
    }
    if (fclose(out)) rc = 1;
    if (rc) {
        remove(out_path);
        fprintf(stderr, "error %d\n", rc);
    }
    return rc != 0;
}

int main(int argc, char **argv)
{
    if (argc == 4) return tool(argv[1], argv[2], argv[3]);
    if (argc != 1) return 2;

    uint8_t prog[64], image[256];
    uint32_t n = 0;
    static const uint8_t head[] = {PUSH, 0, 0, PUSH, 0, 100};
    static const uint8_t body[] = {SWAP, OVER, ADD, SWAP, PUSH, 0, 1, SUB, DUP, JNZ, 0, 40,
                                   DROP, PRINT, HALT};

    memcpy(prog, head, sizeof head);
    n = sizeof head;
    while (n < 40) prog[n++] = NOP;
    memcpy(prog + n, body, sizeof body);
    n += sizeof body;

    flash f = {image, pack(prog, n, image), 0};
    sbx s;
    int32_t result = 0;

    sbx_init(&s, flash_read, &f);
    if (run(&s, &result) || result != 5050) return 1;
    printf("program %u bytes, state RAM %u bytes, block loads %u\n",
           (unsigned)n, (unsigned)sizeof s, (unsigned)f.reads);

    for (uint32_t i = 0; i < f.n; i++) {
        uint8_t old = image[i];
        image[i] = old == 'A' ? 'B' : 'A';
        sbx_init(&s, flash_read, &f);
        int bad = 0;
        for (uint32_t b = 0; b < f.n / SBX_CHARS; b++)
            if (sbx_load(&s, b) != SBX_OK) bad = 1;
        if (!bad) return 2;
        image[i] = old;
    }
    uint8_t whole[64];
    uint32_t len = 0;
    sbx_init(&s, flash_read, &f);
    if (sbx_decode_all(&s, whole, sizeof whole, &len) || len != n || memcmp(whole, prog, n))
        return 3;
    sbx_init(&s, flash_read, &f);
    if (sbx_decode_all(&s, whole, n - 1, &len) != SBX_E_SPACE) return 4;
    puts("full decompression matches the original data");
    puts("every single-character substitution was detected");
    return 0;
}
