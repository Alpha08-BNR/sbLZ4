#include "sb.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MAX_N 300000u
#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d, n=%zu, mode=%d\n", __LINE__, g_n, g_mode); \
    return 1; } } while (0)

static char src[MAX_N], enc[2 * MAX_N], dec[MAX_N + 64];
static size_t g_n;
static int g_mode;
static sb_stream stream;
static sb_push push;

typedef struct { size_t pos; } verify_ctx;

static int verify_sink(void *ctx, const uint8_t *chunk, size_t len)
{
    verify_ctx *v = ctx;
    if (v->pos + len > g_n || memcmp(src + v->pos, chunk, len) != 0) return 1;
    v->pos += len;
    return 0;
}

static int stdout_sink(void *ctx, const uint8_t *chunk, size_t len)
{
    return fwrite(chunk, 1, len, ctx) != len;
}

static int write_all(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(p, 1, n, f) == n;
    return (fclose(f) == 0) && ok;
}

static size_t read_all(const char *path, void *p, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) return (size_t)-1;
    size_t n = fread(p, 1, cap, f);
    fclose(f);
    return n;
}

static int push_test(size_t elen)
{
    static const size_t steps[] = {1, 7, 64, 1000, 5000};
    for (size_t k = 0; k < sizeof steps / sizeof *steps; k++) {
        verify_ctx v = {0};
        sb_push_init(&push, verify_sink, &v);
        for (size_t i = 0; i < elen; i += steps[k]) {
            size_t m = elen - i < steps[k] ? elen - i : steps[k];
            CHECK(sb_push_feed(&push, enc + i, m) == SB_OK);
        }
        CHECK(sb_push_finish(&push) == SB_OK && v.pos == g_n);
    }
    verify_ctx v = {0};
    sb_push_init(&push, verify_sink, &v);
    CHECK(sb_push_feed(&push, enc, elen - 1) == SB_OK);
    CHECK(sb_push_finish(&push) == SB_E_FORMAT);
    CHECK(sb_push_feed(&push, enc + elen - 1, 1) == SB_OK);
    CHECK(sb_push_feed(&push, "0", 1) == SB_E_FORMAT);
    return 0;
}

static int push_file(const char *in_path, const char *out_path)
{
    uint8_t piece[64];
    size_t n;
    int rc = SB_OK;

    if (strcmp(in_path, out_path) == 0) return SB_E_IO;
    FILE *in = fopen(in_path, "rb");
    if (!in) return SB_E_IO;
    FILE *out = fopen(out_path, "wb");
    if (!out) {
        fclose(in);
        return SB_E_IO;
    }
    sb_push_init(&push, stdout_sink, out);
    while (rc == SB_OK && (n = fread(piece, 1, sizeof piece, in)) > 0)
        rc = sb_push_feed(&push, piece, n);
    if (rc == SB_OK) rc = ferror(in) ? SB_E_IO : sb_push_finish(&push);
    fclose(in);
    if (fclose(out) != 0 && rc == SB_OK) rc = SB_E_IO;
    if (rc) remove(out_path);
    return rc;
}

static int round_trip(size_t n, int mode)
{
    static const char *sets[2] = {"0123456789ABCDEF", "0123456789abcdef"};
    size_t elen = 0, dlen = 0;
    uint32_t r = (uint32_t)n * 2654435761u + 1u;

    g_n = n;
    g_mode = mode;
    for (size_t i = 0; i < n; i++) {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        src[i] = mode == 2 ? (char)(r >> 24) : sets[mode][r >> 28];
    }
    CHECK(write_all("t_src.bin", src, n));
    CHECK(sb_encode_file("t_src.bin", "t_enc.sb", mode == 2) == SB_OK);
    elen = read_all("t_enc.sb", enc, sizeof enc);
    CHECK(elen != (size_t)-1);

    if (mode != 2) {
        static char mem[MAX_N + 64];
        size_t mlen = 0;
        CHECK(sb_encode(src, n, mem, sizeof mem, &mlen) == SB_OK);
        CHECK(mlen == elen && memcmp(mem, enc, elen) == 0);
    }

    CHECK(sb_decode(enc, elen, dec, n, &dlen) == SB_OK);
    CHECK(dlen == n && memcmp(src, dec, n) == 0);

    CHECK(sb_decode_file("t_enc.sb", "t_dec.bin") == SB_OK);
    CHECK(read_all("t_dec.bin", dec, sizeof dec) == n && memcmp(src, dec, n) == 0);

    FILE *f = fopen("t_enc.sb", "rb");
    CHECK(f != NULL);
    setvbuf(f, NULL, _IONBF, 0);
    verify_ctx v = {0};
    int rc = sb_stream_open(&stream, sb_file_reader, f);
    if (rc == SB_OK) rc = sb_stream_run(&stream, verify_sink, &v);
    fclose(f);
    CHECK(rc == SB_OK && v.pos == n);
    if (push_test(elen)) return 1;
    return 0;
}

static int error_tests(void)
{
    char out[64], back[64];
    size_t n = 0, m = 0;

    CHECK(sb_encode("12G", 3, out, sizeof out, &n) == SB_E_CHAR);
    CHECK(sb_encode("1", 1, out, sizeof out, &n) == SB_OK);
    CHECK(sb_encode("aB", 2, out, sizeof out, &n) == SB_E_CASE);
    CHECK(sb_encode("ABCD", 4, out, sizeof out, &n) == SB_OK);
    CHECK(sb_decode(out, n - 1, back, sizeof back, &m) == SB_E_FORMAT);
    CHECK(sb_decode(out, n, back, 3, &m) == SB_E_SPACE);
    out[n - 1] = '1';
    CHECK(sb_decode(out, n, back, sizeof back, &m) == SB_E_FORMAT);
    out[n - 1] = '*';
    CHECK(sb_decode(out, n, back, sizeof back, &m) == SB_E_CHAR);
    return 0;
}

static int self_test(void)
{
    static const size_t big[] = {4091, 4092, 4093, 8184, 8185, 49151, 49152, 49153,
                                 98303, 98304, 98305, 147456, 299999};
    for (int mode = 0; mode < 3; mode++) {
        for (size_t n = 0; n <= 600; n++)
            if (round_trip(n, mode)) return 1;
        for (size_t i = 0; i < sizeof big / sizeof *big; i++)
            if (round_trip(big[i], mode)) return 1;
    }
    if (error_tests()) return 1;
    remove("t_src.bin");
    remove("t_enc.sb");
    remove("t_dec.bin");
    puts("ALL TESTS PASSED: upper hex, lower hex, binary; memory, full, streaming");

    size_t elen = 0, dlen = 0;
    memset(src, 'A', MAX_N);
    clock_t t0 = clock();
    for (int i = 0; i < 1000; i++)
        if (sb_encode(src, MAX_N, enc, sizeof enc, &elen) != SB_OK) return 1;
    clock_t t1 = clock();
    for (int i = 0; i < 1000; i++)
        if (sb_decode(enc, elen, dec, sizeof dec, &dlen) != SB_OK) return 1;
    clock_t t2 = clock();
    double mb = 1000.0 * MAX_N / 1e6;
    printf("encode %.0f MB/s, decode %.0f MB/s (hex bytes)\n",
           mb * CLOCKS_PER_SEC / (double)(t1 - t0 + 1),
           mb * CLOCKS_PER_SEC / (double)(t2 - t1 + 1));
    return 0;
}

int main(int argc, char **argv)
{
    int rc;

    if (argc == 1) return self_test();
    if (argc == 4 && strcmp(argv[1], "e") == 0) {
        rc = sb_encode_file(argv[2], argv[3], 0);
    } else if (argc == 4 && strcmp(argv[1], "eb") == 0) {
        rc = sb_encode_file(argv[2], argv[3], 1);
    } else if (argc == 4 && strcmp(argv[1], "d") == 0) {
        rc = sb_decode_file(argv[2], argv[3]);
    } else if (argc == 4 && strcmp(argv[1], "p") == 0) {
        rc = push_file(argv[2], argv[3]);
    } else if (argc == 3 && strcmp(argv[1], "s") == 0) {
        FILE *f = fopen(argv[2], "rb");
        if (!f) {
            rc = SB_E_IO;
        } else {
            setvbuf(f, NULL, _IONBF, 0);
            rc = sb_stream_open(&stream, sb_file_reader, f);
            if (rc == SB_OK) rc = sb_stream_run(&stream, stdout_sink, stdout);
            fclose(f);
        }
    } else {
        fprintf(stderr, "usage: %s [e|eb|d in out] | [p in.sb out] | [s in.sb]\n", argv[0]);
        return 2;
    }
    if (rc) fprintf(stderr, "%s\n", sb_strerror(rc));
    return rc != 0;
}
