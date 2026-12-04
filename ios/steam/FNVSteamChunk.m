#import "FNVSteamChunk.h"
#import "FNVLzmaDec.h"
#import <CommonCrypto/CommonCryptor.h>
#import <CommonCrypto/CommonDigest.h>
#include <zlib.h>

static NSString *const FNVSteamChunkErrorDomain = @"dev.fnvshim.steam.chunk";

static NSError *ChunkErr(NSInteger code, NSString *msg) {
    return [NSError errorWithDomain:FNVSteamChunkErrorDomain
                               code:code
                           userInfo:@{NSLocalizedDescriptionKey: msg ?: @"Chunk error"}];
}

static uint16_t ReadU16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t ReadU32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t FNVSteamAdler32(const void *data, size_t len) {
    const uint32_t mod = 65521u;
    const uint8_t *p = (const uint8_t *)data;
    uint32_t a = 0, b = 0; // Steam starts at a=0, b=0 (DepotDownloader/SteamKit2 AdlerHash)
    size_t i = 0;
    while (i < len) {
        size_t block = len - i;
        if (block > 5552) block = 5552;
        for (size_t j = 0; j < block; j++) {
            a += p[i + j];
            b += a;
        }
        a %= mod;
        b %= mod;
        i += block;
    }
    return (b << 16) | a;
}

NSData *FNVSteamGunzip(NSData *gzData, NSUInteger expectedSize, NSError **error) {
    if (!gzData.length) {
        if (error) *error = ChunkErr(1, @"Empty gzip data");
        return nil;
    }
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        if (error) *error = ChunkErr(2, @"inflateInit2 failed");
        return nil;
    }
    zs.next_in = (Bytef *)gzData.bytes;
    zs.avail_in = (uInt)gzData.length;

    NSUInteger cap = expectedSize > 0 ? expectedSize : MAX((NSUInteger)4096, gzData.length * 4);
    NSMutableData *out = [[NSMutableData alloc] initWithLength:cap];
    int status = Z_OK;
    do {
        if (zs.total_out >= out.length) {
            [out increaseLengthBy:MAX((NSUInteger)4096, out.length)];
        }
        zs.next_out = (Bytef *)out.mutableBytes + zs.total_out;
        zs.avail_out = (uInt)(out.length - zs.total_out);
        status = inflate(&zs, Z_NO_FLUSH);
    } while (status == Z_OK);

    inflateEnd(&zs);
    if (status != Z_STREAM_END) {
        if (error) *error = ChunkErr(3, [NSString stringWithFormat:@"gzip inflate failed (%d)", status]);
        return nil;
    }
    out.length = (NSUInteger)zs.total_out;
    return out;
}

NSData *FNVSteamDecryptData(NSData *encrypted, NSData *depotKey, NSError **error) {
    if (depotKey.length != kCCKeySizeAES256) {
        if (error) *error = ChunkErr(10, @"Invalid depot key length");
        return nil;
    }
    if (encrypted.length < 32 || (encrypted.length % kCCBlockSizeAES128) != 0) {
        if (error) *error = ChunkErr(11, @"Invalid AES encrypted block length");
        return nil;
    }
    const uint8_t *raw = (const uint8_t *)encrypted.bytes;
    uint8_t iv[kCCBlockSizeAES128];
    size_t ivOut = 0;
    CCCryptorStatus st = CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionECBMode,
                                 depotKey.bytes, depotKey.length,
                                 NULL, raw, kCCBlockSizeAES128,
                                 iv, sizeof(iv), &ivOut);
    if (st != kCCSuccess || ivOut != sizeof(iv)) {
        if (error) *error = ChunkErr(12, [NSString stringWithFormat:@"AES-ECB IV decrypt failed (%d)", (int)st]);
        return nil;
    }

    size_t cipherLen = encrypted.length - kCCBlockSizeAES128;
    NSMutableData *plain = [[NSMutableData alloc] initWithLength:cipherLen + kCCBlockSizeAES128];
    size_t plainOut = 0;
    st = CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding,
                 depotKey.bytes, depotKey.length,
                 iv, raw + kCCBlockSizeAES128, cipherLen,
                 plain.mutableBytes, plain.length, &plainOut);
    if (st != kCCSuccess) {
        if (error) *error = ChunkErr(13, [NSString stringWithFormat:@"AES-CBC decrypt failed (%d)", (int)st]);
        return nil;
    }
    plain.length = (NSUInteger)plainOut;
    return plain;
}

NSString *FNVSteamDecryptFilename(NSString *base64Encrypted, NSData *depotKey, NSError **error) {
    NSData *cipher = [[NSData alloc] initWithBase64EncodedString:base64Encrypted
                                                         options:NSDataBase64DecodingIgnoreUnknownCharacters];
    if (!cipher.length) {
        if (error) *error = ChunkErr(14, @"Invalid base64 filename");
        return nil;
    }
    NSData *plain = FNVSteamDecryptData(cipher, depotKey, error);
    if (!plain) return nil;
    const uint8_t *b = (const uint8_t *)plain.bytes;
    NSUInteger len = plain.length;
    while (len > 0 && b[len - 1] == 0) len--;
    NSString *s = [[NSString alloc] initWithBytes:b length:len encoding:NSUTF8StringEncoding];
    if (!s) s = [[NSString alloc] initWithBytes:b length:len encoding:NSISOLatin1StringEncoding];
    if (!s) {
        if (error) *error = ChunkErr(15, @"Filename is not valid UTF-8");
        return nil;
    }
    return [s stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
}

static NSData *DecompressVZip(const uint8_t *bytes, size_t len, NSError **error) {
    // 7-byte header ('V','Z','a' + 4B timestamp/crc) + 5-byte LZMA props + stream + 10-byte footer (4B crc32, 4B size, 'z','v')
    if (len < 22) {
        if (error) *error = ChunkErr(20, @"Truncated VZip payload");
        return nil;
    }
    if (bytes[0] != 'V' || bytes[1] != 'Z' || bytes[2] != 'a' ||
        bytes[len - 2] != 'z' || bytes[len - 1] != 'v') {
        if (error) *error = ChunkErr(21, @"Invalid VZip header or footer magic");
        return nil;
    }
    uint32_t expectedCRC = ReadU32(bytes + len - 10);
    uint32_t uncompSize = ReadU32(bytes + len - 6);
    if (uncompSize > 64u * 1024u * 1024u) {
        if (error) *error = ChunkErr(22, @"VZip uncompressed size exceeds safety cap");
        return nil;
    }
    NSMutableData *out = [[NSMutableData alloc] initWithLength:uncompSize];
    if (!fnv_lzma1_decode(bytes + 7, bytes + 12, len - 22, (uint8_t *)out.mutableBytes, uncompSize)) {
        if (error) *error = ChunkErr(23, @"LZMA1 decode failed");
        return nil;
    }
    uLong gotCRC = crc32(0L, (const Bytef *)out.bytes, (uInt)uncompSize);
    if ((uint32_t)gotCRC != expectedCRC) {
        if (error) *error = ChunkErr(24, [NSString stringWithFormat:@"VZip CRC32 mismatch (got %#x, want %#x)",
                                          (uint32_t)gotCRC, expectedCRC]);
        return nil;
    }
    return out;
}

static NSData *DecompressZipEntry(const uint8_t *bytes, size_t len, NSUInteger expectedSize, NSError **error) {
    if (len < 30 || bytes[0] != 'P' || bytes[1] != 'K' || bytes[2] != 0x03 || bytes[3] != 0x04) {
        if (error) *error = ChunkErr(30, @"Invalid ZIP local header");
        return nil;
    }
    uint16_t method = ReadU16(bytes + 8);
    uint32_t expectedCRC = ReadU32(bytes + 14);
    uint32_t compSize = ReadU32(bytes + 18);
    uint32_t uncompSize = ReadU32(bytes + 22);
    uint16_t nameLen = ReadU16(bytes + 26);
    uint16_t extraLen = ReadU16(bytes + 28);
    size_t dataOffset = (size_t)30 + nameLen + extraLen;
    if (dataOffset > len) {
        if (error) *error = ChunkErr(31, @"Truncated ZIP entry header");
        return nil;
    }
    size_t avail = len - dataOffset;
    size_t streamLen = (compSize > 0 && compSize <= avail) ? compSize : avail;

    if (method == 0) {
        NSData *out = [[NSData alloc] initWithBytes:bytes + dataOffset length:streamLen];
        if (expectedCRC != 0 && (uint32_t)crc32(0L, out.bytes, (uInt)out.length) != expectedCRC) {
            if (error) *error = ChunkErr(32, @"ZIP stored CRC32 mismatch");
            return nil;
        }
        return out;
    }
    if (method != 8) {
        if (error) *error = ChunkErr(33, [NSString stringWithFormat:@"Unsupported ZIP method %u", method]);
        return nil;
    }

    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        if (error) *error = ChunkErr(34, @"ZIP inflateInit2 failed");
        return nil;
    }
    zs.next_in = (Bytef *)(bytes + dataOffset);
    zs.avail_in = (uInt)streamLen;

    NSUInteger cap = uncompSize > 0 ? uncompSize : (expectedSize > 0 ? expectedSize : MAX((NSUInteger)4096, streamLen * 4));
    NSMutableData *out = [[NSMutableData alloc] initWithLength:cap];
    int status = Z_OK;
    do {
        if (zs.total_out >= out.length) {
            [out increaseLengthBy:MAX((NSUInteger)4096, out.length)];
        }
        zs.next_out = (Bytef *)out.mutableBytes + zs.total_out;
        zs.avail_out = (uInt)(out.length - zs.total_out);
        status = inflate(&zs, Z_NO_FLUSH);
    } while (status == Z_OK);
    inflateEnd(&zs);

    if (status != Z_STREAM_END) {
        if (error) *error = ChunkErr(35, [NSString stringWithFormat:@"ZIP deflate failed (%d)", status]);
        return nil;
    }
    out.length = (NSUInteger)zs.total_out;
    if (expectedCRC != 0 && (uint32_t)crc32(0L, out.bytes, (uInt)out.length) != expectedCRC) {
        if (error) *error = ChunkErr(36, @"ZIP deflate CRC32 mismatch");
        return nil;
    }
    return out;
}

NSData *FNVSteamDecompressPayload(NSData *compressed, NSUInteger expectedSize, NSError **error) {
    if (!compressed.length) {
        if (error) *error = ChunkErr(40, @"Empty compressed payload");
        return nil;
    }
    const uint8_t *b = (const uint8_t *)compressed.bytes;
    size_t len = compressed.length;
    if (len >= 3 && b[0] == 'V' && b[1] == 'Z' && b[2] == 'a') {
        return DecompressVZip(b, len, error);
    }
    if (len >= 4 && b[0] == 'P' && b[1] == 'K' && b[2] == 0x03 && b[3] == 0x04) {
        return DecompressZipEntry(b, len, expectedSize, error);
    }
    if (len >= 4 && b[0] == 'V' && b[1] == 'S' && b[2] == 'Z' && b[3] == 'a') {
        if (error) *error = ChunkErr(41, @"VZstd (zstd) chunk format is not supported by this decoder");
        return nil;
    }
    if (error) *error = ChunkErr(42, @"Unrecognized Steam compressed payload header");
    return nil;
}

NSData *FNVSteamProcessChunk(NSData *rawChunk,
                             NSData *depotKey,
                             uint32_t expectedUncompressedSize,
                             NSData *expectedSHA1,
                             BOOL verifyAdler32,
                             uint32_t expectedAdler32,
                             NSError **error) {
    NSData *decrypted = FNVSteamDecryptData(rawChunk, depotKey, error);
    if (!decrypted) return nil;
    NSData *plain = FNVSteamDecompressPayload(decrypted, expectedUncompressedSize, error);
    decrypted = nil;
    if (!plain) return nil;

    if (expectedUncompressedSize > 0 && plain.length != expectedUncompressedSize) {
        if (error) *error = ChunkErr(50, [NSString stringWithFormat:@"Chunk size mismatch (got %lu, want %u)",
                                          (unsigned long)plain.length, expectedUncompressedSize]);
        return nil;
    }
    if (expectedSHA1.length == CC_SHA1_DIGEST_LENGTH) {
        uint8_t sha[CC_SHA1_DIGEST_LENGTH];
        CC_SHA1(plain.bytes, (CC_LONG)plain.length, sha);
        if (memcmp(sha, expectedSHA1.bytes, CC_SHA1_DIGEST_LENGTH) != 0) {
            if (error) *error = ChunkErr(51, @"Chunk SHA-1 verification failed");
            return nil;
        }
    }
    if (verifyAdler32) {
        uint32_t adler = FNVSteamAdler32(plain.bytes, plain.length);
        if (adler != expectedAdler32) {
            if (error) *error = ChunkErr(52, [NSString stringWithFormat:@"Chunk Adler-32 mismatch (got %#x, want %#x)",
                                              adler, expectedAdler32]);
            return nil;
        }
    }
    return plain;
}
