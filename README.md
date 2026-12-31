# sbLZ4

**sbLZ4** is a compact C library combining two layers: **SBX** (a base64-like text-block container with CRC-16 for byte/block-level reading using a fixed amount of RAM) and **SBLZ** (an LZ4 frame stream decoder that reads directly from `sbx`).

## Purpose

This project is designed for RAM-constrained environments or situations where binary data must be stored or transmitted over safe character channels (e.g., flash/ROM read on demand, embedded devices, or testing a VM executing bytecode directly from encoded blocks):

- **Block-level integrity:** Each `sbx` block packs 48 raw bytes into 64 characters (`0-9`, `A-Z`, `a-z`, `-`, `_`) along with a block index and CRC-16 (`0x1021`, initialized to `0xFFFF`), ensuring any single-character modification is detected upon loading.
- **Random / address-based access without full decompression:** `sbx_byte()` loads only the block containing the requested address and caches the current block inside the `sbx` struct.
- **Lightweight framing with SBLZ:** Splits data into frames up to `SBLZ_CHUNK` bytes (default 256), supporting both LZ4-compressed frames and raw frames (when compression does not save space), terminated by a `0, 0` sentinel frame.
- **Flexible output modes:** Supports streaming chunks via callbacks (`*_foreach`) or decoding everything into a buffer (`*_decode_all`).

## File Responsibilities

- **`sbx.h`**: Declares frame constants (`SBX_CHARS = 64`, `SBX_RAW = 48`, `SBX_DATA = 44`), status codes (`SBX_OK`, `SBX_END`, `SBX_E_*`), read/sink callback types, the `sbx` struct, and the SBX API.
- **`sbx.c`**: Implements character decoding, CRC-16 calculation, initialization (`sbx_init`), cached block loading and validation (`sbx_load`), byte-addressed reading (`sbx_byte`), streaming (`sbx_foreach`), and full decoding (`sbx_decode_all`).
- **`sblz.h`**: Declares `SBLZ_CHUNK` (with a `_Static_assert` enforcing `64..32767`), the `sblz_sink_fn` callback type, and the two LZ4 frame decoding functions (`sblz_foreach`, `sblz_decode_all`).
- **`sblz.c`**: Implements the `sblz` frame reader on top of `sbx`, validates headers/sizes, decodes LZ4-style token/literal/match sequences (or copies raw frames), and outputs data per frame or all at once.
- **`sbx_demo.c`**: Sample program and CLI tool containing the `pack`/LZ4 framing encoder (`lz_frames`), a stack VM executing bytecode directly from `sbx` (computing the sum `1..100 = 5050`), a single-character corruption detection test, and file processing modes (`pack`, `full`, `stream`, `lzpack`, `lzfull`, `lzstream`).

## Build and Quick Start

```sh
cc -std=c11 -O2 -Wall -Wextra sbx.c sblz.c sbx_demo.c -o sbx_demo
./sbx_demo
```

File processing mode (3 arguments):

```sh
./sbx_demo <mode> <input> <output>
```

Where `<mode>` can be `pack`, `full`, `stream`, `lzpack`, `lzfull`, or `lzstream` (raw input limit is `HOST_MAX = 65536` bytes, and input/output paths cannot be identical).

## Technical Notes

- `sbx_load()` validates the low byte of the block index (`(uint8_t)block`), which matches the 8-bit index stored in each block header.
- `sblz` reads directly through `sbx_byte()` one byte at a time, keeping the code minimal at the cost of higher function-call overhead for high-throughput workloads.
