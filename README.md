[![DOI](https://zenodo.org)](https://doi.org/10.5281/zenodo.25840167)

# sb and sbLZ4

Dependency-free C11 codecs built on a 64-character ASCII-safe alphabet.

- **sb** is the compact text encoding for hexadecimal and binary data.
- **sbLZ4** is the low-RAM runtime mode for IoT devices: LZ4-compressed, CRC-checked data that is decoded and consumed one chunk at a time.

## Features

- No third-party libraries
- Full decompression and streaming decompression
- O(1) character decoding in the `sb` codec
- `sbLZ4` needs no heap and no `stdio` in its device-side code
- Round-trip tested on upper-case hex, lower-case hex and binary input

## Alphabet

```
0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_
```

## Which one should I use?

| | sb | sbLZ4 |
|---|---|---|
| Purpose | Shorten hex text | Run or process data on small devices |
| Compression | 3 hex digits to 2 characters | LZ4 per chunk, then 6-bit text blocks |
| Integrity | Length and format checks | CRC-16 per block |
| Target | PC, gateway, server | Microcontrollers |
| Source files | `sb.c`, `sb.h` | `sbx.c`, `sbx.h`, `sblz.c`, `sblz.h` |

`sb` makes hex text 33% smaller (excluding the header). Compared with **raw binary**, its output is about 33% larger.

The two file formats are **not compatible** with each other.

## Build

```sh
gcc -std=c11 -O3 sb.c main.c -o sb
gcc -std=c11 -Os sbx.c sblz.c sbx_demo.c -o sbxtool
```

Run either program without arguments to execute its tests.

## Command line

```sh
./sb e  data.hex data.sb        # encode hex text
./sb eb data.bin data.sb        # encode binary
./sb d  data.sb  out            # full decompression
./sb p  data.sb  out            # push-style streaming to a file
./sb s  data.sb                 # streaming to stdout

./sbxtool lzpack   app.bin app.sbx   # sbLZ4 pack
./sbxtool lzfull   app.sbx out.bin   # sbLZ4 full decompression
./sbxtool lzstream app.sbx out.bin   # sbLZ4 streaming
```

`sbxtool` accepts inputs up to 64 KB. Without the `lz` prefix, `pack`, `full` and `stream` use uncompressed `.sbx` blocks.

## sbLZ4 on a device

Supply a function that reads bytes from flash and returns 0 on success, and a function that consumes each decoded chunk.

```c
#include "sblz.h"

static int flash_read(void *ctx, uint32_t off, uint8_t *dst, uint16_t n);
static int consume(void *ctx, const uint8_t *data, uint16_t len);

static sbx reader;
static uint8_t work[SBLZ_CHUNK];

int load_app(void)
{
    sbx_init(&reader, flash_read, NULL);
    return sblz_foreach(&reader, work, consume, NULL);
}
```

For full decompression, call `sblz_decode_all(&reader, out, capacity, &length)`.

Earlier chunks reach `consume` before later blocks have been checked. If your application must be all-or-nothing, run one validation pass before acting on the data.

### Memory

| Mode | RAM, excluding stack and callbacks |
|---|---|
| Streaming | reader state (88 bytes on a 64-bit host) + `SBLZ_CHUNK` (default 256) |
| Full | reader state + output buffer |

`SBLZ_CHUNK` can be set from 64 to 32767, for example `-DSBLZ_CHUNK=128`. Use the same value for packing and decoding.

## Format specification

### sb (`.sb`)

A 16-character header followed by the body.

| Offset | Size | Content |
|---|---|---|
| 0 | 3 | `SB1` |
| 3 | 1 | Flags: bit 0 binary, bit 1 lower-case |
| 4 | 1 | Hex digit count modulo 3 |
| 5 | 11 | Hex digit count, 6 bits per character, most significant first |
| 16 | 2 × ⌈count / 3⌉ | Body, last group padded with zero bits |

### sbLZ4 (`.sbx`)

**Block layer.** Each block is 64 characters that decode to 48 bytes.

| Byte | Content |
|---|---|
| 0 | Payload length, 0 to 44. A zero-length block ends the stream |
| 1 | Block index modulo 256 |
| 2–45 | Payload, zero-padded |
| 46–47 | CRC-16 of bytes 0–45, polynomial `0x1021`, initial value `0xFFFF`, big-endian |

**Frame layer.** The block payloads form a sequence of independent frames.

| Field | Size | Content |
|---|---|---|
| Head | 2, little-endian | Bit 15: stored uncompressed. Bits 0–14: stored length |
| Size | 2, little-endian | Decoded length |
| Data | stored length | LZ4 block or raw bytes |

Four zero bytes end the frame sequence. This is not the standard `.lz4` file format.

## Limitations

- `sb` rejects mixed-case hex and whitespace.
- `sb` has no checksum. Its file functions use about 160 KB of static buffers, are not thread-safe, and are not meant for microcontrollers.
- `sbLZ4` streaming is sequential. Random access to compressed data is not supported.
- CRC-16 detects accidental corruption. It does not authenticate data, so do not rely on it for secure firmware updates.
- Native machine code cannot be executed from arbitrary chunks without a platform-specific overlay design.
- Not yet tested on physical microcontroller hardware.

## License

Not yet specified.
