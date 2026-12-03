#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Decodes a raw LZMA1 stream (without the 8-byte .lzma uncompressed size header)
// using the 5-byte LZMA properties (`props[0]` = lc + 9*(lp + 9*pb), `props[1..4]` = dictSize LE).
// Writes `dst_len` bytes into `dst`. Returns true on success.
bool fnv_lzma1_decode(const uint8_t props[5],
                      const uint8_t *src, size_t src_len,
                      uint8_t *dst, size_t dst_len);

#ifdef __cplusplus
}
#endif
