#include "FNVProtobuf.h"
#include <stdlib.h>
#include <string.h>

static bool pb_reserve(FNVPBEncoder *enc, size_t extra) {
    if (enc->error) return false;
    if (extra > SIZE_MAX - enc->len) { enc->error = true; return false; }
    size_t need = enc->len + extra;
    if (need <= enc->cap) return true;
    size_t cap = enc->cap ? enc->cap : 64;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    uint8_t *p = (uint8_t *)realloc(enc->buf, cap);
    if (!p) { enc->error = true; return false; }
    enc->buf = p;
    enc->cap = cap;
    return true;
}

static void pb_put_byte(FNVPBEncoder *enc, uint8_t b) {
    if (!pb_reserve(enc, 1)) return;
    enc->buf[enc->len++] = b;
}

static void pb_put_raw(FNVPBEncoder *enc, const void *data, size_t len) {
    if (len == 0) return;
    if (!pb_reserve(enc, len)) return;
    memcpy(enc->buf + enc->len, data, len);
    enc->len += len;
}

static void pb_put_varint_raw(FNVPBEncoder *enc, uint64_t v) {
    uint8_t tmp[10];
    size_t n = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7Fu);
        v >>= 7;
        if (v) b |= 0x80u;
        tmp[n++] = b;
    } while (v);
    pb_put_raw(enc, tmp, n);
}

static void pb_put_tag(FNVPBEncoder *enc, uint32_t field, uint8_t wire_type) {
    pb_put_varint_raw(enc, ((uint64_t)field << 3) | (uint64_t)(wire_type & 7u));
}

void fnv_pb_init(FNVPBEncoder *enc) {
    memset(enc, 0, sizeof(*enc));
}

void fnv_pb_free(FNVPBEncoder *enc) {
    free(enc->buf);
    memset(enc, 0, sizeof(*enc));
}

void fnv_pb_write_varint(FNVPBEncoder *enc, uint32_t field, uint64_t value) {
    pb_put_tag(enc, field, FNV_PB_WIRE_VARINT);
    pb_put_varint_raw(enc, value);
}

void fnv_pb_write_bool(FNVPBEncoder *enc, uint32_t field, bool value) {
    fnv_pb_write_varint(enc, field, value ? 1u : 0u);
}

void fnv_pb_write_fixed32(FNVPBEncoder *enc, uint32_t field, uint32_t value) {
    pb_put_tag(enc, field, FNV_PB_WIRE_FIXED32);
    uint8_t b[4] = {
        (uint8_t)(value & 0xFFu),
        (uint8_t)((value >> 8) & 0xFFu),
        (uint8_t)((value >> 16) & 0xFFu),
        (uint8_t)((value >> 24) & 0xFFu),
    };
    pb_put_raw(enc, b, 4);
}

void fnv_pb_write_fixed64(FNVPBEncoder *enc, uint32_t field, uint64_t value) {
    pb_put_tag(enc, field, FNV_PB_WIRE_FIXED64);
    uint8_t b[8] = {
        (uint8_t)(value & 0xFFu),
        (uint8_t)((value >> 8) & 0xFFu),
        (uint8_t)((value >> 16) & 0xFFu),
        (uint8_t)((value >> 24) & 0xFFu),
        (uint8_t)((value >> 32) & 0xFFu),
        (uint8_t)((value >> 40) & 0xFFu),
        (uint8_t)((value >> 48) & 0xFFu),
        (uint8_t)((value >> 56) & 0xFFu),
    };
    pb_put_raw(enc, b, 8);
}

void fnv_pb_write_bytes(FNVPBEncoder *enc, uint32_t field, const void *data, size_t len) {
    pb_put_tag(enc, field, FNV_PB_WIRE_BYTES);
    pb_put_varint_raw(enc, (uint64_t)len);
    if (len > 0 && data) pb_put_raw(enc, data, len);
}

void fnv_pb_write_string(FNVPBEncoder *enc, uint32_t field, const char *str) {
    size_t n = str ? strlen(str) : 0;
    fnv_pb_write_bytes(enc, field, str, n);
}

void fnv_pb_reader_init(FNVPBReader *r, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    r->ptr = p;
    r->end = (p && len) ? (p + len) : p;
    r->error = false;
    (void)pb_put_byte;
}

static bool pb_read_varint(FNVPBReader *r, uint64_t *out) {
    uint64_t val = 0;
    unsigned shift = 0;
    while (r->ptr < r->end) {
        uint8_t b = *r->ptr++;
        if (shift >= 64 || (shift == 63 && b > 1)) {
            r->error = true;
            return false;
        }
        val |= (uint64_t)(b & 0x7Fu) << shift;
        if (!(b & 0x80u)) {
            *out = val;
            return true;
        }
        shift += 7;
    }
    r->error = true;
    return false;
}

bool fnv_pb_next(FNVPBReader *r, FNVPBField *out) {
    if (r->error || r->ptr >= r->end) return false;
    memset(out, 0, sizeof(*out));
    uint64_t tag = 0;
    if (!pb_read_varint(r, &tag)) return false;
    if (tag == 0 || (tag >> 3) > UINT32_MAX) {
        r->error = true;
        return false;
    }
    out->field = (uint32_t)(tag >> 3);
    out->wire_type = (uint8_t)(tag & 7u);
    switch (out->wire_type) {
    case FNV_PB_WIRE_VARINT:
        return pb_read_varint(r, &out->varint);
    case FNV_PB_WIRE_FIXED64:
        if ((size_t)(r->end - r->ptr) < 8) { r->error = true; return false; }
        uint64_t v64 = 0;
        for (int i = 0; i < 8; i++) v64 |= ((uint64_t)r->ptr[i]) << (8 * i);
        r->ptr += 8;
        out->fixed64 = v64;
        return true;
    case FNV_PB_WIRE_BYTES: {
        uint64_t n = 0;
        if (!pb_read_varint(r, &n)) return false;
        if (n > (uint64_t)(r->end - r->ptr)) { r->error = true; return false; }
        out->bytes = r->ptr;
        out->bytes_len = (size_t)n;
        r->ptr += (size_t)n;
        return true;
    }
    case FNV_PB_WIRE_FIXED32:
        if ((size_t)(r->end - r->ptr) < 4) { r->error = true; return false; }
        uint32_t v32 = 0;
        for (int i = 0; i < 4; i++) v32 |= ((uint32_t)r->ptr[i]) << (8 * i);
        r->ptr += 4;
        out->fixed32 = v32;
        return true;
    default:
        r->error = true;
        return false;
    }
}
