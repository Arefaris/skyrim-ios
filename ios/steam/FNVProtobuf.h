#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Minimal Protocol Buffers wire encoder/decoder (proto2/proto3 wire format).
// Supports wire types:
//   0 = varint (int32, int64, uint32, uint64, bool, enum)
//   1 = 64-bit (fixed64, sfixed64, double)
//   2 = length-delimited (string, bytes, embedded messages)
//   5 = 32-bit (fixed32, sfixed32, float)

typedef enum {
    FNV_PB_WIRE_VARINT = 0,
    FNV_PB_WIRE_FIXED64 = 1,
    FNV_PB_WIRE_BYTES = 2,
    FNV_PB_WIRE_FIXED32 = 5,
} FNVPBWireType;

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
    bool error;
} FNVPBEncoder;

void fnv_pb_init(FNVPBEncoder *enc);
void fnv_pb_free(FNVPBEncoder *enc);

void fnv_pb_write_varint(FNVPBEncoder *enc, uint32_t field, uint64_t value);
void fnv_pb_write_bool(FNVPBEncoder *enc, uint32_t field, bool value);
void fnv_pb_write_fixed32(FNVPBEncoder *enc, uint32_t field, uint32_t value);
void fnv_pb_write_fixed64(FNVPBEncoder *enc, uint32_t field, uint64_t value);
void fnv_pb_write_bytes(FNVPBEncoder *enc, uint32_t field, const void *data, size_t len);
void fnv_pb_write_string(FNVPBEncoder *enc, uint32_t field, const char *str);

typedef struct {
    const uint8_t *ptr;
    const uint8_t *end;
    bool error;
} FNVPBReader;

typedef struct {
    uint32_t field;
    uint8_t wire_type;
    uint64_t varint;
    uint32_t fixed32;
    uint64_t fixed64;
    const uint8_t *bytes;
    size_t bytes_len;
} FNVPBField;

void fnv_pb_reader_init(FNVPBReader *r, const void *data, size_t len);
// Returns true if a field was read into `out`, false on EOF or parse error (check r->error).
bool fnv_pb_next(FNVPBReader *r, FNVPBField *out);

#ifdef __cplusplus
}
#endif
