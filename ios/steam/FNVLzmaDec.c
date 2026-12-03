#include "FNVLzmaDec.h"
#include <stdlib.h>
#include <string.h>

#define kNumTopBits 24
#define kTopValue (1u << kNumTopBits)
#define kNumBitModelTotalBits 11
#define kBitModelTotal (1u << kNumBitModelTotalBits)
#define kNumMoveBits 5

#define kNumStates 12
#define kNumPosBitsMax 4
#define kNumPosStatesMax (1u << kNumPosBitsMax)
#define kLenNumLowBits 3
#define kLenNumLowSymbols (1u << kLenNumLowBits)
#define kLenNumMidBits 3
#define kLenNumMidSymbols (1u << kLenNumMidBits)
#define kLenNumHighBits 8
#define kLenNumHighSymbols (1u << kLenNumHighBits)
#define kMatchMinLen 2
#define kNumLenToPosStates 4
#define kNumPosSlotBits 6
#define kStartPosModelIndex 4
#define kEndPosModelIndex 14
#define kNumFullDistances (1u << (kEndPosModelIndex >> 1))
#define kNumAlignBits 4
#define kAlignTableSize (1u << kNumAlignBits)

typedef uint16_t Prob;

typedef struct {
    const uint8_t *src;
    const uint8_t *end;
    uint32_t range;
    uint32_t code;
    bool err;
} RangeDec;

static void rc_init(RangeDec *rc, const uint8_t *src, size_t len) {
    rc->src = src;
    rc->end = src + len;
    rc->range = 0xFFFFFFFFu;
    rc->code = 0;
    rc->err = false;
    if (len < 5 || src[0] != 0) {
        rc->err = true;
        return;
    }
    rc->src++;
    for (int i = 0; i < 4; i++) {
        rc->code = (rc->code << 8) | *rc->src++;
    }
}

static void rc_normalize(RangeDec *rc) {
    if (rc->range < kTopValue) {
        if (rc->src >= rc->end) {
            rc->err = true;
            return;
        }
        rc->range <<= 8;
        rc->code = (rc->code << 8) | *rc->src++;
    }
}

static uint32_t rc_bit(RangeDec *rc, Prob *p) {
    rc_normalize(rc);
    if (rc->err) return 0;
    uint32_t v = *p;
    uint32_t bound = (rc->range >> kNumBitModelTotalBits) * v;
    if (rc->code < bound) {
        rc->range = bound;
        *p = (Prob)(v + ((kBitModelTotal - v) >> kNumMoveBits));
        return 0;
    } else {
        rc->range -= bound;
        rc->code -= bound;
        *p = (Prob)(v - (v >> kNumMoveBits));
        return 1;
    }
}

static uint32_t rc_direct(RangeDec *rc, unsigned numBits) {
    uint32_t res = 0;
    for (unsigned i = 0; i < numBits; i++) {
        rc_normalize(rc);
        if (rc->err) return 0;
        rc->range >>= 1;
        uint32_t t = (rc->code - rc->range) >> 31;
        rc->code -= rc->range & (t - 1u);
        res = (res << 1) | (1u - t);
    }
    return res;
}

static uint32_t bt_decode(RangeDec *rc, Prob *probs, unsigned numBits) {
    uint32_t m = 1;
    for (unsigned i = 0; i < numBits; i++) {
        m = (m << 1) | rc_bit(rc, &probs[m]);
    }
    return m - (1u << numBits);
}

static uint32_t bt_reverse_decode(RangeDec *rc, Prob *probs, unsigned numBits) {
    uint32_t m = 1;
    uint32_t sym = 0;
    for (unsigned i = 0; i < numBits; i++) {
        uint32_t bit = rc_bit(rc, &probs[m]);
        m = (m << 1) | bit;
        sym |= (bit << i);
    }
    return sym;
}

typedef struct {
    Prob choice;
    Prob choice2;
    Prob low[kNumPosStatesMax][kLenNumLowSymbols];
    Prob mid[kNumPosStatesMax][kLenNumMidSymbols];
    Prob high[kLenNumHighSymbols];
} LenDec;

static void len_init(LenDec *ld) {
    size_t n = sizeof(*ld) / sizeof(Prob);
    Prob *p = (Prob *)ld;
    for (size_t i = 0; i < n; i++) p[i] = kBitModelTotal / 2;
}

static uint32_t len_decode(LenDec *ld, RangeDec *rc, uint32_t posState) {
    if (rc_bit(rc, &ld->choice) == 0) {
        return bt_decode(rc, ld->low[posState], kLenNumLowBits);
    }
    if (rc_bit(rc, &ld->choice2) == 0) {
        return kLenNumLowSymbols + bt_decode(rc, ld->mid[posState], kLenNumMidBits);
    }
    return kLenNumLowSymbols + kLenNumMidSymbols + bt_decode(rc, ld->high, kLenNumHighBits);
}

static void init_probs(Prob *p, size_t count) {
    for (size_t i = 0; i < count; i++) p[i] = kBitModelTotal / 2;
}

bool fnv_lzma1_decode(const uint8_t props[5],
                      const uint8_t *src, size_t src_len,
                      uint8_t *dst, size_t dst_len) {
    if (!props || !src || (!dst && dst_len > 0)) return false;
    if (dst_len == 0) return true;

    uint8_t d = props[0];
    if (d >= 9 * 5 * 5) return false;
    unsigned lc = d % 9;
    d /= 9;
    unsigned lp = d % 5;
    unsigned pb = d / 5;
    if (lc + lp > 12) return false;

    uint32_t posMask = (1u << pb) - 1u;
    uint32_t lpMask = (1u << lp) - 1u;

    size_t numLitProbs = ((size_t)0x300) << (lc + lp);
    Prob *litProbs = (Prob *)malloc(numLitProbs * sizeof(Prob));
    if (!litProbs) return false;
    init_probs(litProbs, numLitProbs);

    Prob isMatch[kNumStates][kNumPosStatesMax];
    Prob isRep[kNumStates];
    Prob isRepG0[kNumStates];
    Prob isRepG1[kNumStates];
    Prob isRepG2[kNumStates];
    Prob isRep0Long[kNumStates][kNumPosStatesMax];
    Prob posSlot[kNumLenToPosStates][1u << kNumPosSlotBits];
    Prob posDecoders[kNumFullDistances - kEndPosModelIndex + 1];
    Prob posAlign[kAlignTableSize];

    init_probs(&isMatch[0][0], sizeof(isMatch) / sizeof(Prob));
    init_probs(isRep, sizeof(isRep) / sizeof(Prob));
    init_probs(isRepG0, sizeof(isRepG0) / sizeof(Prob));
    init_probs(isRepG1, sizeof(isRepG1) / sizeof(Prob));
    init_probs(isRepG2, sizeof(isRepG2) / sizeof(Prob));
    init_probs(&isRep0Long[0][0], sizeof(isRep0Long) / sizeof(Prob));
    init_probs(&posSlot[0][0], sizeof(posSlot) / sizeof(Prob));
    init_probs(posDecoders, sizeof(posDecoders) / sizeof(Prob));
    init_probs(posAlign, sizeof(posAlign) / sizeof(Prob));

    LenDec lenDec, repLenDec;
    len_init(&lenDec);
    len_init(&repLenDec);

    RangeDec rc;
    rc_init(&rc, src, src_len);

    uint32_t state = 0;
    uint32_t rep0 = 1, rep1 = 1, rep2 = 1, rep3 = 1;
    size_t pos = 0;

    while (pos < dst_len && !rc.err) {
        uint32_t posState = (uint32_t)pos & posMask;
        if (rc_bit(&rc, &isMatch[state][posState]) == 0) {
            uint8_t prevByte = pos > 0 ? dst[pos - 1] : 0;
            size_t litIdx = (((pos & lpMask) << lc) + (prevByte >> (8 - lc))) * 0x300;
            Prob *probs = &litProbs[litIdx];
            uint32_t sym = 1;
            if (state >= 7) {
                if (rep0 > pos) { rc.err = true; break; }
                uint32_t matchByte = dst[pos - rep0];
                do {
                    uint32_t matchBit = (matchByte >> 7) & 1u;
                    matchByte <<= 1;
                    uint32_t bit = rc_bit(&rc, &probs[((1u + matchBit) << 8) + sym]);
                    sym = (sym << 1) | bit;
                    if (matchBit != bit) {
                        while (sym < 0x100) sym = (sym << 1) | rc_bit(&rc, &probs[sym]);
                        break;
                    }
                } while (sym < 0x100);
            } else {
                while (sym < 0x100) sym = (sym << 1) | rc_bit(&rc, &probs[sym]);
            }
            dst[pos++] = (uint8_t)(sym - 0x100);
            state = state < 4 ? 0 : (state < 10 ? state - 3 : state - 6);
        } else {
            uint32_t len = 0;
            if (rc_bit(&rc, &isRep[state]) != 0) {
                if (rc_bit(&rc, &isRepG0[state]) == 0) {
                    if (rc_bit(&rc, &isRep0Long[state][posState]) == 0) {
                        state = state < 7 ? 9 : 11;
                        if (rep0 > pos) { rc.err = true; break; }
                        dst[pos] = dst[pos - rep0];
                        pos++;
                        continue;
                    }
                } else {
                    uint32_t dist;
                    if (rc_bit(&rc, &isRepG1[state]) == 0) {
                        dist = rep1;
                    } else {
                        if (rc_bit(&rc, &isRepG2[state]) == 0) {
                            dist = rep2;
                        } else {
                            dist = rep3;
                            rep3 = rep2;
                        }
                        rep2 = rep1;
                    }
                    rep1 = rep0;
                    rep0 = dist;
                }
                len = kMatchMinLen + len_decode(&repLenDec, &rc, posState);
                state = state < 7 ? 8 : 11;
            } else {
                rep3 = rep2;
                rep2 = rep1;
                rep1 = rep0;
                len = kMatchMinLen + len_decode(&lenDec, &rc, posState);
                state = state < 7 ? 7 : 10;
                uint32_t lenState = len - kMatchMinLen;
                if (lenState >= kNumLenToPosStates) lenState = kNumLenToPosStates - 1;
                uint32_t slot = bt_decode(&rc, posSlot[lenState], kNumPosSlotBits);
                if (slot >= kStartPosModelIndex) {
                    uint32_t numDirectBits = (slot >> 1) - 1u;
                    uint32_t dist = (2u | (slot & 1u)) << numDirectBits;
                    if (slot < kEndPosModelIndex) {
                        dist += bt_reverse_decode(&rc, &posDecoders[dist - slot], numDirectBits);
                    } else {
                        dist += rc_direct(&rc, numDirectBits - kNumAlignBits) << kNumAlignBits;
                        dist += bt_reverse_decode(&rc, posAlign, kNumAlignBits);
                    }
                    if (dist == 0xFFFFFFFFu) break; // end-of-stream marker
                    rep0 = dist + 1u;
                } else {
                    rep0 = slot + 1u;
                }
            }
            if (rc.err || rep0 == 0 || rep0 > pos || len > dst_len - pos) {
                rc.err = true;
                break;
            }
            for (uint32_t i = 0; i < len; i++) {
                dst[pos] = dst[pos - rep0];
                pos++;
            }
        }
    }

    free(litProbs);
    return !rc.err && pos == dst_len;
}
