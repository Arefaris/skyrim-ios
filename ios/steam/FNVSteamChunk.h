#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

// Steam's modified Adler-32 (initial accumulator a = 0, b = 0 instead of 1, 0).
uint32_t FNVSteamAdler32(const void *data, size_t len);

// Gunzips a gzip stream (used for EMsgMulti when size_unzipped > 0).
NSData * _Nullable FNVSteamGunzip(NSData *gzData, NSUInteger expectedSize, NSError **error);

// Decrypts a Steam AES-256 payload where the first 16 bytes are AES-256-ECB encrypted IV
// and the remainder is AES-256-CBC with PKCS7 padding.
NSData * _Nullable FNVSteamDecryptData(NSData *encrypted, NSData *depotKey, NSError **error);

// Decrypts a Base64-encoded encrypted filename from a depot manifest and normalizes separators to '/'.
NSString * _Nullable FNVSteamDecryptFilename(NSString *base64Encrypted, NSData *depotKey, NSError **error);

// Decompresses a Steam chunk or manifest payload (supports VZip 'VZa'..'zv' and ZIP 'PK\x03\x04').
NSData * _Nullable FNVSteamDecompressPayload(NSData *compressed, NSUInteger expectedSize, NSError **error);

// Decrypts, decompresses, and verifies a CDN depot chunk against expected size, SHA-1, and Adler-32.
NSData * _Nullable FNVSteamProcessChunk(NSData *rawChunk,
                                        NSData *depotKey,
                                        uint32_t expectedUncompressedSize,
                                        NSData * _Nullable expectedSHA1,
                                        BOOL verifyAdler32,
                                        uint32_t expectedAdler32,
                                        NSError **error);

NS_ASSUME_NONNULL_END
