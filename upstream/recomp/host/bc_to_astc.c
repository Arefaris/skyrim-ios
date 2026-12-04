#include "bc_to_astc.h"
#include <pthread.h>
#include <string.h>

static pthread_once_t g_astc_init_once = PTHREAD_ONCE_INIT;

// Reverse lookups populated once from the Khronos ASTC 1.3 BISE decoders.
static uint8_t g_trits_to_T[3][3][3][3][3];
static uint8_t g_quints_to_Q[5][5][5];

// 0..47 (1 trit + 4 bits) endpoint unquantization table (Khronos ASTC Table C.2.15 / C=22)
// and inverse nearest-index lookup for fast 8-bit -> quantized [0..47] mapping.
static uint8_t g_unquant48[48];
static uint8_t g_quant48[256];

static void decode_trit_block(uint8_t T, int t[5]) {
    uint8_t C;
    if (((T >> 2) & 0x7u) == 0x7u) {
        C = (uint8_t)((((T >> 5) & 0x7u) << 2) | (T & 0x3u));
        t[4] = 2;
        t[3] = 2;
    } else {
        C = T & 0x1Fu;
        if (((T >> 5) & 0x3u) == 0x3u) {
            t[4] = 2;
            t[3] = (T >> 7) & 0x1u;
        } else {
            t[4] = (T >> 7) & 0x1u;
            t[3] = (T >> 5) & 0x3u;
        }
    }
    if ((C & 0x3u) == 0x3u) {
        t[2] = 2;
        t[1] = (C >> 4) & 0x1u;
        uint8_t c3 = (C >> 3) & 0x1u;
        uint8_t c2 = (C >> 2) & 0x1u;
        t[0] = (int)((c3 << 1) | (c2 & (uint8_t)~c3));
    } else if (((C >> 2) & 0x3u) == 0x3u) {
        t[2] = 2;
        t[1] = 2;
        t[0] = C & 0x3u;
    } else {
        t[2] = (C >> 4) & 0x1u;
        t[1] = (C >> 2) & 0x3u;
        t[0] = C & 0x3u;
    }
}

static void decode_quint_block(uint8_t Q, int q[3]) {
    uint8_t C;
    if (((Q >> 1) & 0x3u) == 0x3u && ((Q >> 5) & 0x3u) == 0x0u) {
        uint8_t q0b = Q & 0x1u;
        uint8_t q4b = ((Q >> 4) & 0x1u) & (uint8_t)~q0b;
        uint8_t q3b = ((Q >> 3) & 0x1u) & (uint8_t)~q0b;
        q[2] = (int)((q0b << 2) | (q4b << 1) | q3b);
        q[1] = 4;
        q[0] = 4;
        return;
    }
    if (((Q >> 1) & 0x3u) == 0x3u) {
        q[2] = 4;
        uint8_t hi = (Q >> 3) & 0x3u;
        uint8_t mid = (~(Q >> 5)) & 0x3u;
        C = (uint8_t)((hi << 3) | (mid << 1) | (Q & 0x1u));
    } else {
        q[2] = (Q >> 5) & 0x3u;
        C = Q & 0x1Fu;
    }
    if ((C & 0x7u) == 5u) {
        q[1] = 4;
        q[0] = (C >> 3) & 0x3u;
    } else {
        q[1] = (C >> 3) & 0x3u;
        q[0] = C & 0x7u;
    }
}

static void astc_tables_init(void) {
    memset(g_trits_to_T, 0xFF, sizeof(g_trits_to_T));
    for (int T = 0; T < 256; T++) {
        int t[5];
        decode_trit_block((uint8_t)T, t);
        if (t[0] < 3 && t[1] < 3 && t[2] < 3 && t[3] < 3 && t[4] < 3) {
            if (g_trits_to_T[t[0]][t[1]][t[2]][t[3]][t[4]] == 0xFF)
                g_trits_to_T[t[0]][t[1]][t[2]][t[3]][t[4]] = (uint8_t)T;
        }
    }
    memset(g_quints_to_Q, 0xFF, sizeof(g_quints_to_Q));
    for (int Q = 0; Q < 128; Q++) {
        int q[3];
        decode_quint_block((uint8_t)Q, q);
        if (q[0] < 5 && q[1] < 5 && q[2] < 5) {
            if (g_quints_to_Q[q[0]][q[1]][q[2]] == 0xFF)
                g_quints_to_Q[q[0]][q[1]][q[2]] = (uint8_t)Q;
        }
    }

    // Khronos ASTC 1.3 range 0..47 (1 trit + 4 bits): bits = dcba.
    // A = 0x1FF * a, B = (d<<8)|(c<<7)|(b<<6)|(d<<2)|(c<<1)|b, C = 22.
    // Wait: Khronos stores sym in [0..47] where BISE emits low bits dcba and trit t:
    //   sym = (t << 4) | bits  (so bits = sym & 15, t = sym >> 4).
    for (int sym = 0; sym < 48; sym++) {
        uint32_t t = (uint32_t)(sym >> 4);
        uint32_t bits = (uint32_t)(sym & 15);
        uint32_t a = bits & 1u;
        uint32_t b = (bits >> 1) & 1u;
        uint32_t c = (bits >> 2) & 1u;
        uint32_t d = (bits >> 3) & 1u;
        uint32_t A = a ? 0x1FFu : 0u;
        uint32_t B = (d << 8) | (c << 7) | (b << 6) | (d << 2) | (c << 1) | b;
        uint32_t T = t * 22u + B;
        T ^= A;
        T = (A & 0x80u) | (T >> 2);
        g_unquant48[sym] = (uint8_t)T;
    }

    for (int v = 0; v < 256; v++) {
        int best_sym = 0;
        int best_err = 1000;
        for (int sym = 0; sym < 48; sym++) {
            int err = (int)g_unquant48[sym] - v;
            if (err < 0) err = -err;
            if (err < best_err) {
                best_err = err;
                best_sym = sym;
            }
        }
        g_quant48[v] = (uint8_t)best_sym;
    }
}

void bc_to_astc_init(void) {
    pthread_once(&g_astc_init_once, astc_tables_init);
}

uint8_t bc_astc_unquant48(uint8_t q) {
    bc_to_astc_init();
    return q < 48 ? g_unquant48[q] : 0;
}

typedef struct {
    uint64_t lo, hi;
} astc128_t;

static inline void set_bits(astc128_t *blk, int pos, int nbits, uint64_t val) {
    uint64_t mask = (nbits == 64) ? ~0ULL : ((1ULL << nbits) - 1ULL);
    val &= mask;
    if (pos < 64) {
        blk->lo |= (val << pos);
        if (pos + nbits > 64) blk->hi |= (val >> (64 - pos));
    } else {
        blk->hi |= (val << (pos - 64));
    }
}

// Writes weight bit index `bit_idx` into ASTC block bit `127 - bit_idx`.
static inline void set_weight_bit(astc128_t *blk, int bit_idx, uint32_t bit) {
    if (!bit) return;
    int pos = 127 - bit_idx;
    if (pos >= 64) blk->hi |= (1ULL << (pos - 64));
    else blk->lo |= (1ULL << pos);
}

static inline void write_weight_bits_lsb(astc128_t *blk, int *bit_pos, uint32_t val, int nbits) {
    for (int i = 0; i < nbits; i++) {
        set_weight_bit(blk, (*bit_pos)++, (val >> i) & 1u);
    }
}

static inline void write_bits_lsb(astc128_t *blk, int *bit_pos, uint32_t val, int nbits) {
    set_bits(blk, *bit_pos, nbits, val);
    *bit_pos += nbits;
}

// Encode N symbols in range 0..47 (1 trit + 4 bits) into endpoint bitstream starting at *bit_pos.
static void encode_ise_trit4(astc128_t *blk, int *bit_pos, const uint8_t *syms, int n) {
    for (int base = 0; base < n; base += 5) {
        int cnt = n - base;
        if (cnt > 5) cnt = 5;
        int t[5] = {0, 0, 0, 0, 0};
        uint8_t b[5] = {0, 0, 0, 0, 0};
        for (int i = 0; i < cnt; i++) {
            t[i] = syms[base + i] >> 4;
            b[i] = syms[base + i] & 0xFu;
        }
        uint8_t T = g_trits_to_T[t[0]][t[1]][t[2]][t[3]][t[4]];
        // ASTC ISE trit group interleaving: b0, T[1:0], b1, T[3:2], b2, T[4], b3, T[6:5], b4, T[7]
        write_bits_lsb(blk, bit_pos, b[0], 4);
        write_bits_lsb(blk, bit_pos, T & 0x3u, 2);
        if (cnt == 1) break;
        write_bits_lsb(blk, bit_pos, b[1], 4);
        write_bits_lsb(blk, bit_pos, (T >> 2) & 0x3u, 2);
        if (cnt == 2) break;
        write_bits_lsb(blk, bit_pos, b[2], 4);
        write_bits_lsb(blk, bit_pos, (T >> 4) & 0x1u, 1);
        if (cnt == 3) break;
        write_bits_lsb(blk, bit_pos, b[3], 4);
        write_bits_lsb(blk, bit_pos, (T >> 5) & 0x3u, 2);
        if (cnt == 4) break;
        write_bits_lsb(blk, bit_pos, b[4], 4);
        write_bits_lsb(blk, bit_pos, (T >> 7) & 0x1u, 1);
    }
}

// Encode N weights in range 0..2 (1 trit, k=0) into reversed weight bitstream.
static void encode_weights_trit(astc128_t *blk, const uint8_t *w, int n) {
    int bp = 0;
    for (int base = 0; base < n; base += 5) {
        int cnt = n - base;
        if (cnt > 5) cnt = 5;
        int t[5] = {0, 0, 0, 0, 0};
        for (int i = 0; i < cnt; i++) t[i] = w[base + i];
        uint8_t T = g_trits_to_T[t[0]][t[1]][t[2]][t[3]][t[4]];
        write_weight_bits_lsb(blk, &bp, T & 0x3u, 2);
        if (cnt == 1) break;
        write_weight_bits_lsb(blk, &bp, (T >> 2) & 0x3u, 2);
        if (cnt == 2) break;
        write_weight_bits_lsb(blk, &bp, (T >> 4) & 0x1u, 1);
        if (cnt == 3) break;
        write_weight_bits_lsb(blk, &bp, (T >> 5) & 0x3u, 2);
        if (cnt == 4) break;
        write_weight_bits_lsb(blk, &bp, (T >> 7) & 0x1u, 1);
    }
}

// Encode N weights in range 0..4 (1 quint, k=0) into reversed weight bitstream.
static void encode_weights_quint(astc128_t *blk, const uint8_t *w, int n) {
    int bp = 0;
    for (int base = 0; base < n; base += 3) {
        int cnt = n - base;
        if (cnt > 3) cnt = 3;
        int q[3] = {0, 0, 0};
        for (int i = 0; i < cnt; i++) q[i] = w[base + i];
        uint8_t Q = g_quints_to_Q[q[0]][q[1]][q[2]];
        write_weight_bits_lsb(blk, &bp, Q & 0x7u, 3);
        if (cnt == 1) break;
        write_weight_bits_lsb(blk, &bp, (Q >> 3) & 0x3u, 2);
        if (cnt == 2) break;
        write_weight_bits_lsb(blk, &bp, (Q >> 5) & 0x3u, 2);
    }
}

static inline void emit_block(const astc128_t *blk, uint8_t dst[16]) {
    memcpy(dst, &blk->lo, 8);
    memcpy(dst + 8, &blk->hi, 8);
}

static void emit_void_extent(uint8_t dst[16], uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    astc128_t blk;
    // Khronos void-extent block: bits [0..11] = 0xDFC, all extent fields = all 1s (0xFFF)
    // which equals 0xFFFFFFFFFFFFFDFC in low 64 bits.
    blk.lo = 0xFFFFFFFFFFFFFDFCULL;
    uint16_t r16 = (uint16_t)((r << 8) | r);
    uint16_t g16 = (uint16_t)((g << 8) | g);
    uint16_t b16 = (uint16_t)((b << 8) | b);
    uint16_t a16 = (uint16_t)((a << 8) | a);
    blk.hi = (uint64_t)r16 | ((uint64_t)g16 << 16) | ((uint64_t)b16 << 32) | ((uint64_t)a16 << 48);
    emit_block(&blk, dst);
}

static inline void unpack_rgb565(uint16_t c, uint8_t *r, uint8_t *g, uint8_t *b) {
    *r = (uint8_t)(((c >> 11) & 31u) * 255u / 31u);
    *g = (uint8_t)(((c >> 5) & 63u) * 255u / 63u);
    *b = (uint8_t)((c & 31u) * 255u / 31u);
}

static void decode_bc_channel(const uint8_t *b, uint8_t out[16]) {
    uint8_t e0 = b[0], e1 = b[1], t[8];
    t[0] = e0;
    t[1] = e1;
    if (e0 > e1) {
        for (int i = 0; i < 6; i++) t[2 + i] = (uint8_t)(((6 - i) * e0 + (1 + i) * e1) / 7);
    } else {
        for (int i = 0; i < 4; i++) t[2 + i] = (uint8_t)(((4 - i) * e0 + (1 + i) * e1) / 5);
        t[6] = 0;
        t[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
    for (int i = 0; i < 16; i++) out[i] = t[(bits >> (3 * i)) & 7u];
}

static void encode_single_rgba_2bit(uint8_t dst[16],
                                    uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                                    uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1,
                                    const uint8_t w[16]) {
    astc128_t blk = {0, 0};
    uint8_t ww[16];
    memcpy(ww, w, 16);
    if ((int)r1 + g1 + b1 < (int)r0 + g0 + b0) {
        uint8_t t;
        t = r0; r0 = r1; r1 = t;
        t = g0; g0 = g1; g1 = t;
        t = b0; b0 = b1; b1 = t;
        t = a0; a0 = a1; a1 = t;
        for (int i = 0; i < 16; i++) ww[i] = (uint8_t)(3u - ww[i]);
    }
    // Single-plane 4x4 2-bit weights (mode=0x048), 1 partition, CEM=12 (RGBA direct)
    set_bits(&blk, 0, 11, 0x042u);
    set_bits(&blk, 11, 2, 0u);
    set_bits(&blk, 13, 4, 12u);
    uint8_t ep[8] = {r0, r1, g0, g1, b0, b1, a0, a1};
    for (int i = 0; i < 8; i++) set_bits(&blk, 17 + i * 8, 8, ep[i]);
    int bp = 0;
    for (int i = 0; i < 16; i++) write_weight_bits_lsb(&blk, &bp, ww[i], 2);
    emit_block(&blk, dst);
}

static void encode_dual_rgba_2bit(uint8_t dst[16],
                                  uint8_t r0, uint8_t g0, uint8_t b0,
                                  uint8_t r1, uint8_t g1, uint8_t b1,
                                  uint8_t a0, uint8_t a1,
                                  const uint8_t w0[16], const uint8_t w1[16]) {
    astc128_t blk = {0, 0};
    uint8_t qr0 = g_quant48[r0], qr1 = g_quant48[r1];
    uint8_t qg0 = g_quant48[g0], qg1 = g_quant48[g1];
    uint8_t qb0 = g_quant48[b0], qb1 = g_quant48[b1];
    uint8_t qa0 = g_quant48[a0], qa1 = g_quant48[a1];

    uint8_t ww0[16];
    memcpy(ww0, w0, 16);

    // Blue-contraction check MUST run on the quantized 0..47 endpoint values the GPU decodes.
    int s0 = (int)g_unquant48[qr0] + g_unquant48[qg0] + g_unquant48[qb0];
    int s1 = (int)g_unquant48[qr1] + g_unquant48[qg1] + g_unquant48[qb1];
    if (s1 < s0) {
        uint8_t t;
        t = qr0; qr0 = qr1; qr1 = t;
        t = qg0; qg0 = qg1; qg1 = t;
        t = qb0; qb0 = qb1; qb1 = t;
        for (int i = 0; i < 16; i++) ww0[i] = (uint8_t)(3u - ww0[i]);
    }
    // Note: in dual-plane mode with CCS=3 (alpha), alpha endpoints only invert if a1 < a0 swaps
    // with blue-contraction — keeping s1 >= s0 ensures blue-contraction never triggers, so
    // alpha stays exact in order [a0, a1].

    // Dual-plane 4x4 2-bit weights (mode=0x448), 1 partition, CEM=12 (RGBA direct),
    // 8 endpoints in 0..47 BISE (45 bits: 17..61), CCS=3 at bits 62..63, 32 weights at 64..127.
    set_bits(&blk, 0, 11, 0x442u);
    set_bits(&blk, 11, 2, 0u);
    set_bits(&blk, 13, 4, 12u);
    int ep_pos = 17;
    uint8_t syms[8] = {qr0, qr1, qg0, qg1, qb0, qb1, qa0, qa1};
    encode_ise_trit4(&blk, &ep_pos, syms, 8);
    set_bits(&blk, 62, 2, 3u); // CCS = 3 -> plane 1 drives Alpha
    int bp = 0;
    for (int i = 0; i < 16; i++) {
        write_weight_bits_lsb(&blk, &bp, ww0[i], 2);
        write_weight_bits_lsb(&blk, &bp, w1[i], 2);
    }
    emit_block(&blk, dst);
}

static void transcode_bc1(const uint8_t *b, uint8_t dst[16]) {
    uint16_t c0 = (uint16_t)(b[0] | (b[1] << 8));
    uint16_t c1 = (uint16_t)(b[2] | (b[3] << 8));
    uint8_t r0, g0, b0, r1, g1, b1;
    unpack_rgb565(c0, &r0, &g0, &b0);
    unpack_rgb565(c1, &r1, &g1, &b1);

    uint8_t idx[16];
    int all_same = 1, has_idx3 = 0;
    for (int i = 0; i < 16; i++) {
        idx[i] = (uint8_t)((b[4 + (i >> 2)] >> ((i & 3) * 2)) & 3u);
        if (idx[i] != idx[0]) all_same = 0;
        if (idx[i] == 3u) has_idx3 = 1;
    }

    if (all_same) {
        uint8_t cr = r0, cg = g0, cb = b0, ca = 255;
        if (c0 > c1) {
            static const uint8_t kLut4[4][2] = {{3, 0}, {0, 3}, {2, 1}, {1, 2}};
            uint32_t w0 = kLut4[idx[0]][0], w1 = kLut4[idx[0]][1];
            cr = (uint8_t)((w0 * r0 + w1 * r1) / 3u);
            cg = (uint8_t)((w0 * g0 + w1 * g1) / 3u);
            cb = (uint8_t)((w0 * b0 + w1 * b1) / 3u);
        } else {
            if (idx[0] == 1) { cr = r1; cg = g1; cb = b1; }
            else if (idx[0] == 2) {
                cr = (uint8_t)((r0 + r1) / 2u);
                cg = (uint8_t)((g0 + g1) / 2u);
                cb = (uint8_t)((b0 + b1) / 2u);
            } else if (idx[0] == 3) {
                cr = cg = cb = ca = 0;
            }
        }
        emit_void_extent(dst, cr, cg, cb, ca);
        return;
    }

    if (c0 > c1) {
        // 4-colour opaque -> single-plane CEM=8, 2-bit weights (mode 0x048)
        static const uint8_t kMap4[4] = {0, 3, 1, 2};
        uint8_t w[16];
        for (int i = 0; i < 16; i++) w[i] = kMap4[idx[i]];
        if ((int)r1 + g1 + b1 < (int)r0 + g0 + b0) {
            uint8_t t;
            t = r0; r0 = r1; r1 = t;
            t = g0; g0 = g1; g1 = t;
            t = b0; b0 = b1; b1 = t;
            for (int i = 0; i < 16; i++) w[i] = (uint8_t)(3u - w[i]);
        }
        astc128_t blk = {0, 0};
        set_bits(&blk, 0, 11, 0x042u);
        set_bits(&blk, 11, 2, 0u);
        set_bits(&blk, 13, 4, 8u);
        uint8_t ep[6] = {r0, r1, g0, g1, b0, b1};
        for (int i = 0; i < 6; i++) set_bits(&blk, 17 + i * 8, 8, ep[i]);
        int bp = 0;
        for (int i = 0; i < 16; i++) write_weight_bits_lsb(&blk, &bp, w[i], 2);
        emit_block(&blk, dst);
        return;
    }

    if (!has_idx3) {
        // 3-colour opaque -> single-plane CEM=8, trit weights 0..2 (mode 0x054)
        static const uint8_t kMap3[4] = {0, 2, 1, 0};
        uint8_t w[16];
        for (int i = 0; i < 16; i++) w[i] = kMap3[idx[i]];
        if ((int)r1 + g1 + b1 < (int)r0 + g0 + b0) {
            uint8_t t;
            t = r0; r0 = r1; r1 = t;
            t = g0; g0 = g1; g1 = t;
            t = b0; b0 = b1; b1 = t;
            for (int i = 0; i < 16; i++) w[i] = (uint8_t)(2u - w[i]);
        }
        astc128_t blk = {0, 0};
        set_bits(&blk, 0, 11, 0x051u);
        set_bits(&blk, 11, 2, 0u);
        set_bits(&blk, 13, 4, 8u);
        uint8_t ep[6] = {r0, r1, g0, g1, b0, b1};
        for (int i = 0; i < 6; i++) set_bits(&blk, 17 + i * 8, 8, ep[i]);
        encode_weights_trit(&blk, w, 16);
        emit_block(&blk, dst);
        return;
    }

    // c0 <= c1 WITH index 3 (transparent black): dual-plane CEM=12 (0x502)
    // Remap RGB for idx==3 pixels towards the dark/nearest color or keep endpoint pair cleanly,
    // while plane 1 weight is 0 for idx==3 (alpha=0) and 3 for idx!=3 (alpha=255).
    static const uint8_t kMap3To4[4] = {0, 3, 2, 0};
    // Note: for idx==2, midpoint (r0+r1)/2 corresponds to weight 1.5 -> weight 2 is close to
    // weight 1.5 (weights 0, 1, 2, 3 map to 0/3, 1/3, 2/3, 3/3 -> average error ~1/6).
    uint8_t w0[16], w1[16];
    for (int i = 0; i < 16; i++) {
        w0[i] = kMap3To4[idx[i]];
        w1[i] = (idx[i] == 3u) ? 0u : 3u;
    }
    encode_dual_rgba_2bit(dst, r0, g0, b0, r1, g1, b1, 0, 255, w0, w1);
}

static void transcode_bc2_bc3(const uint8_t *b, int is_bc3, uint8_t dst[16]) {
    uint8_t alpha[16];
    if (is_bc3) {
        decode_bc_channel(b, alpha);
    } else {
        for (int i = 0; i < 16; i++) {
            uint8_t v = (uint8_t)((b[i >> 1] >> ((i & 1) * 4)) & 0xFu);
            alpha[i] = (uint8_t)(v * 17u);
        }
    }

    const uint8_t *cb = b + 8;
    uint16_t c0 = (uint16_t)(cb[0] | (cb[1] << 8));
    uint16_t c1 = (uint16_t)(cb[2] | (cb[3] << 8));
    uint8_t r0, g0, b0, r1, g1, b1;
    unpack_rgb565(c0, &r0, &g0, &b0);
    unpack_rgb565(c1, &r1, &g1, &b1);

    // BC2 and BC3 always use the 4-colour block formula regardless of c0 <= c1.
    static const uint8_t kMap4[4] = {0, 3, 1, 2};
    uint8_t w0[16];
    for (int i = 0; i < 16; i++) {
        uint8_t idx = (uint8_t)((cb[4 + (i >> 2)] >> ((i & 3) * 2)) & 3u);
        w0[i] = kMap4[idx];
    }

    uint8_t amin = 255, amax = 0;
    for (int i = 0; i < 16; i++) {
        if (alpha[i] < amin) amin = alpha[i];
        if (alpha[i] > amax) amax = alpha[i];
    }

    if (amin == amax) {
        encode_single_rgba_2bit(dst, r0, g0, b0, amin, r1, g1, b1, amax, w0);
        return;
    }

    uint8_t qa0 = g_quant48[amin], qa1 = g_quant48[amax];
    int u0 = g_unquant48[qa0], u1 = g_unquant48[qa1];
    uint8_t w1[16];
    int span = u1 - u0;
    for (int i = 0; i < 16; i++) {
        if (span <= 0) {
            w1[i] = 0;
        } else {
            int q = ((int)alpha[i] - u0) * 3;
            int wi = (q + span / 2) / span;
            if (wi < 0) wi = 0;
            if (wi > 3) wi = 3;
            w1[i] = (uint8_t)wi;
        }
    }
    encode_dual_rgba_2bit(dst, r0, g0, b0, r1, g1, b1, amin, amax, w0, w1);
}

static void transcode_bc4(const uint8_t *b, uint8_t dst[16]) {
    uint8_t val[16];
    decode_bc_channel(b, val);
    uint8_t vmin = 255, vmax = 0;
    for (int i = 0; i < 16; i++) {
        if (val[i] < vmin) vmin = val[i];
        if (val[i] > vmax) vmax = val[i];
    }
    if (vmin == vmax) {
        emit_void_extent(dst, vmin, vmin, vmin, 255);
        return;
    }

    uint8_t e0 = vmin, e1 = vmax;
    uint8_t w[16];
    uint32_t mode = 0x053u;
    int wbits = 3;
    if (b[0] > b[1]) {
        // Exact 8-level match: e0=b[0], e1=b[1], idx [0,1,2..7] -> weight [0,7,1..6]
        static const uint8_t kMap8[8] = {0, 7, 1, 2, 3, 4, 5, 6};
        e0 = b[0];
        e1 = b[1];
        uint64_t bits = 0;
        for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
        for (int i = 0; i < 16; i++) w[i] = kMap8[(bits >> (3 * i)) & 7u];
    } else {
        // e0 <= e1 uses special 0/255 values; encode 5-bit weights (mode 0x253) across 0..31.
        mode = 0x253u;
        wbits = 5;
        int span = (int)e1 - (int)e0;
        for (int i = 0; i < 16; i++) {
            int wi = (((int)val[i] - e0) * 31 + span / 2) / span;
            if (wi < 0) wi = 0;
            if (wi > 31) wi = 31;
            w[i] = (uint8_t)wi;
        }
    }

    // Single-plane 4x4 3-bit (0x053) or 5-bit (0x253) weights, CEM=0 (Luminance direct, 2 endpoint bytes)
    astc128_t blk = {0, 0};
    set_bits(&blk, 0, 11, mode);
    set_bits(&blk, 11, 2, 0u);
    set_bits(&blk, 13, 4, 0u);
    set_bits(&blk, 17, 8, e0);
    set_bits(&blk, 25, 8, e1);
    int bp = 0;
    for (int i = 0; i < 16; i++) write_weight_bits_lsb(&blk, &bp, w[i], wbits);
    emit_block(&blk, dst);
}

static void transcode_bc5(const uint8_t *b, uint8_t dst[16]) {
    uint8_t ch0[16], ch1[16];
    decode_bc_channel(b, ch0);
    decode_bc_channel(b + 8, ch1);

    uint8_t min0 = 255, max0 = 0, min1 = 255, max1 = 0;
    for (int i = 0; i < 16; i++) {
        if (ch0[i] < min0) min0 = ch0[i];
        if (ch0[i] > max0) max0 = ch0[i];
        if (ch1[i] < min1) min1 = ch1[i];
        if (ch1[i] > max1) max1 = ch1[i];
    }

    if (min0 == max0 && min1 == max1) {
        emit_void_extent(dst, min0, min0, min0, min1);
        return;
    }

    if (min0 == max0 || min1 == max1) {
        // One channel constant -> single-plane CEM=4 (LA direct: l0, l1, a0, a1), 3-bit weights (0x05C)
        uint8_t l0 = min0, l1 = max0, a0 = min1, a1 = max1;
        uint8_t w[16];
        if (min1 == max1) {
            if (b[0] > b[1]) {
                static const uint8_t kMap8[8] = {0, 7, 1, 2, 3, 4, 5, 6};
                l0 = b[0]; l1 = b[1];
                uint64_t bits = 0;
                for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
                for (int i = 0; i < 16; i++) w[i] = kMap8[(bits >> (3 * i)) & 7u];
            } else {
                int span = (int)max0 - (int)min0;
                for (int i = 0; i < 16; i++) {
                    int wi = (((int)ch0[i] - min0) * 7 + span / 2) / span;
                    w[i] = (uint8_t)(wi < 0 ? 0 : (wi > 7 ? 7 : wi));
                }
            }
        } else {
            if (b[8] > b[9]) {
                static const uint8_t kMap8[8] = {0, 7, 1, 2, 3, 4, 5, 6};
                a0 = b[8]; a1 = b[9];
                uint64_t bits = 0;
                for (int i = 0; i < 6; i++) bits |= (uint64_t)b[10 + i] << (8 * i);
                for (int i = 0; i < 16; i++) w[i] = kMap8[(bits >> (3 * i)) & 7u];
            } else {
                int span = (int)max1 - (int)min1;
                for (int i = 0; i < 16; i++) {
                    int wi = (((int)ch1[i] - min1) * 7 + span / 2) / span;
                    w[i] = (uint8_t)(wi < 0 ? 0 : (wi > 7 ? 7 : wi));
                }
            }
        }
        astc128_t blk = {0, 0};
        set_bits(&blk, 0, 11, 0x053u);
        set_bits(&blk, 11, 2, 0u);
        set_bits(&blk, 13, 4, 4u);
        set_bits(&blk, 17, 8, l0);
        set_bits(&blk, 25, 8, l1);
        set_bits(&blk, 33, 8, a0);
        set_bits(&blk, 41, 8, a1);
        int bp = 0;
        for (int i = 0; i < 16; i++) write_weight_bits_lsb(&blk, &bp, w[i], 3);
        emit_block(&blk, dst);
        return;
    }

    // Both channels vary -> dual-plane 4x4 quint weights (0x458), CEM=4 (LA direct, 8-bit endpoints),
    // CCS=3 (bits 51..52), 32 quint weights = 75 bits (bits 53..127).
    uint8_t w[32];
    int span0 = (int)max0 - (int)min0;
    int span1 = (int)max1 - (int)min1;
    for (int i = 0; i < 16; i++) {
        int w0 = (((int)ch0[i] - min0) * 4 + span0 / 2) / span0;
        int w1 = (((int)ch1[i] - min1) * 4 + span1 / 2) / span1;
        w[i * 2 + 0] = (uint8_t)(w0 < 0 ? 0 : (w0 > 4 ? 4 : w0));
        w[i * 2 + 1] = (uint8_t)(w1 < 0 ? 0 : (w1 > 4 ? 4 : w1));
    }

    astc128_t blk = {0, 0};
    set_bits(&blk, 0, 11, 0x452u);
    set_bits(&blk, 11, 2, 0u);
    set_bits(&blk, 13, 4, 4u);
    set_bits(&blk, 17, 8, min0);
    set_bits(&blk, 25, 8, max0);
    set_bits(&blk, 33, 8, min1);
    set_bits(&blk, 41, 8, max1);
    // For dual-plane 4x4 quint weights (32 symbols): ceil(32 * 7 / 3) = 75 bits -> 128 - 75 = 53,
    // so CCS sits directly below the weight field at bits 51..52 (above endpoints 17..48).
    set_bits(&blk, 51, 2, 3u);
    encode_weights_quint(&blk, w, 32);
    emit_block(&blk, dst);
}

void bc_to_astc_block(int bc, const uint8_t *src, uint8_t dst[16]) {
    bc_to_astc_init();
    switch (bc) {
    case 1: transcode_bc1(src, dst); break;
    case 2: transcode_bc2_bc3(src, 0, dst); break;
    case 3: transcode_bc2_bc3(src, 1, dst); break;
    case 4: transcode_bc4(src, dst); break;
    case 5: transcode_bc5(src, dst); break;
    default: emit_void_extent(dst, 255, 0, 255, 255); break;
    }
}

void bc_to_astc_level(int bc, const uint8_t *src, uint32_t pitch, uint32_t w, uint32_t h, uint8_t *dst) {
    bc_to_astc_init();
    uint32_t bw = (w + 3u) / 4u;
    uint32_t bh = (h + 3u) / 4u;
    uint32_t blk_sz = (bc == 1 || bc == 4) ? 8u : 16u;
    for (uint32_t by = 0; by < bh; by++) {
        const uint8_t *srow = src + (size_t)by * pitch;
        uint8_t *drow = dst + (size_t)by * bw * 16u;
        for (uint32_t bx = 0; bx < bw; bx++) {
            bc_to_astc_block(bc, srow + (size_t)bx * blk_sz, drow + (size_t)bx * 16u);
        }
    }
}
