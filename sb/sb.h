#ifndef SB_H
#define SB_H

#include <stddef.h>
#include <stdint.h>

#define SB_HEADER_SIZE 16u
#define SB_STREAM_BUF 4096u

enum {
    SB_OK = 0,
    SB_E_IO = -1,
    SB_E_FORMAT = -2,
    SB_E_CHAR = -3,
    SB_E_CASE = -4,
    SB_E_SPACE = -5,
    SB_E_ABORT = -6
};

typedef size_t (*sb_read_fn)(void *ctx, void *dst, size_t n);
typedef int (*sb_sink_fn)(void *ctx, const uint8_t *chunk, size_t len);

typedef struct {
    uint64_t nibbles;
    unsigned flags;
} sb_info;

typedef struct {
    _Alignas(64) uint8_t buf[SB_STREAM_BUF];
    sb_read_fn read;
    void *ctx;
    sb_info info;
    uint64_t pairs_left;
    uint64_t nibbles_left;
    int error;
} sb_stream;

typedef struct {
    _Alignas(64) uint8_t buf[SB_STREAM_BUF];
    sb_sink_fn sink;
    void *ctx;
    sb_info info;
    uint64_t pairs_left;
    uint64_t nibbles_left;
    size_t fill;
    int ready;
    int error;
} sb_push;

void sb_push_init(sb_push *s, sb_sink_fn sink, void *ctx);
int sb_push_feed(sb_push *s, const void *data, size_t n);
int sb_push_finish(const sb_push *s);

size_t sb_encoded_size(size_t hex_len);
int sb_encode(const char *hex, size_t n, char *out, size_t cap, size_t *out_len);
int sb_decode(const char *sb, size_t n, void *out, size_t cap, size_t *out_len);

int sb_encode_file(const char *in_path, const char *out_path, int binary);
int sb_decode_file(const char *in_path, const char *out_path);

int sb_stream_open(sb_stream *s, sb_read_fn read, void *ctx);
int sb_stream_next(sb_stream *s, const uint8_t **chunk, size_t *len);
int sb_stream_run(sb_stream *s, sb_sink_fn sink, void *ctx);
size_t sb_file_reader(void *ctx, void *dst, size_t n);

const char *sb_strerror(int code);

#endif
