#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Must be called at least once before bc_to_astc_block / bc_to_astc_level (safe to call from
// multiple threads; uses pthread_once internally).
void bc_to_astc_init(void);

// Transcode one 4x4 DXT/BC block into one 16-byte ASTC 4x4 block.
//   bc = 1: BC1 / DXT1 (RGBA8 output; transparent black mapped to alpha 0)
//   bc = 2: BC2 / DXT2 / DXT3 (RGBA8 output)
//   bc = 3: BC3 / DXT4 / DXT5 (RGBA8 output)
//   bc = 4: BC4 / ATI1 (luminance R in all RGB channels, A=255; Metal views swizzle to R,R,R,1)
//   bc = 5: BC5 / ATI2 (ch0 in L=RGB, ch1 in A; Metal views swizzle to A,R,1,1 so X=R, Y=G)
void bc_to_astc_block(int bc, const uint8_t *src, uint8_t dst[16]);

// Transcode one texture mip level from DXT/BC block rows of `pitch` bytes into tightly
// packed ASTC 4x4 blocks: ((w + 3) / 4) * ((h + 3) / 4) * 16 bytes.
void bc_to_astc_level(int bc, const uint8_t *src, uint32_t pitch, uint32_t w, uint32_t h, uint8_t *dst);

// Exposed for test verification of the 0..47 color endpoint unquantization LUT and BISE tables.
uint8_t bc_astc_unquant48(uint8_t q);

#ifdef __cplusplus
}
#endif
