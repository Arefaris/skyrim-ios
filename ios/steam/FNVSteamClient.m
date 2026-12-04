#import "FNVSteamClient.h"
#import "FNVProtobuf.h"
#import "FNVSteamVDF.h"
#import "FNVSteamChunk.h"
#import <Security/Security.h>
#include <string.h>

const uint32_t kFNVSkyrim2011AppID = 72850u;

static NSString *const kSteamClientErrorDomain = @"dev.fnvshim.steam.client";
static const uint32_t kProtoMask = 0x80000000u;

typedef NS_ENUM(uint32_t, FNVEMsg) {
    FNVEMsgMulti                          = 1,
    FNVEMsgServiceMethodResponse          = 147,
    FNVEMsgServiceMethodCallFromClient    = 151,
    FNVEMsgClientHeartBeat                = 703,
    FNVEMsgClientLogOnResponse            = 751,
    FNVEMsgClientLicenseList              = 780,
    FNVEMsgClientGetDepotDecryptionKey    = 5438,
    FNVEMsgClientGetDepotDecryptionKeyRsp = 5439,
    FNVEMsgClientLogon                    = 5514,
    FNVEMsgClientPICSProductInfoRequest   = 8903,
    FNVEMsgClientPICSProductInfoResponse  = 8904,
    FNVEMsgClientPICSAccessTokensRequest  = 8905,
    FNVEMsgClientPICSAccessTokensResponse = 8906,
};

@implementation FNVSteamDepotPlan
@end

@implementation FNVSteamQRSession
@end

@implementation FNVSteamAuthResult
@end

@implementation FNVSteamAllowedConfirmation
@end

@implementation FNVSteamCredentialSession
@end

@implementation FNVSteamOwnershipResult
@end

static NSError *SteamErr(NSInteger code, NSString *msg) {
    return [NSError errorWithDomain:kSteamClientErrorDomain
                               code:code
                           userInfo:@{NSLocalizedDescriptionKey: msg ?: @"Steam error"}];
}

static void SecureZeroBytes(void *ptr, size_t len) {
    if (!ptr || len == 0) return;
    volatile uint8_t *vp = (volatile uint8_t *)ptr;
    while (len--) *vp++ = 0;
}

static void WipeMutableData(NSMutableData * _Nullable data) {
    if (!data) return;
    if (data.length > 0) {
        SecureZeroBytes(data.mutableBytes, data.length);
    }
    [data setLength:0];
}

static NSString *URLEncodeString(NSString *value) {
    NSMutableCharacterSet *allowed = [[NSCharacterSet characterSetWithCharactersInString:
        @"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~"] mutableCopy];
    return [value stringByAddingPercentEncodingWithAllowedCharacters:allowed] ?: @"";
}

static NSString *URLEncodeBase64FormValue(NSData *protoData) {
    return URLEncodeString([protoData base64EncodedStringWithOptions:0]);
}

static NSData * _Nullable DecodeHexBytes(NSString *hex) {
    if (!hex.length || (hex.length & 1u) != 0) return nil;
    NSUInteger n = hex.length / 2;
    NSMutableData *out = [NSMutableData dataWithCapacity:n];
    for (NSUInteger i = 0; i < hex.length; i += 2) {
        unichar c0 = [hex characterAtIndex:i];
        unichar c1 = [hex characterAtIndex:i + 1];
        uint8_t hi = 0, lo = 0;
        if (c0 >= '0' && c0 <= '9') hi = (uint8_t)(c0 - '0');
        else if (c0 >= 'a' && c0 <= 'f') hi = (uint8_t)(c0 - 'a' + 10);
        else if (c0 >= 'A' && c0 <= 'F') hi = (uint8_t)(c0 - 'A' + 10);
        else return nil;
        if (c1 >= '0' && c1 <= '9') lo = (uint8_t)(c1 - '0');
        else if (c1 >= 'a' && c1 <= 'f') lo = (uint8_t)(c1 - 'a' + 10);
        else if (c1 >= 'A' && c1 <= 'F') lo = (uint8_t)(c1 - 'A' + 10);
        else return nil;
        uint8_t b = (uint8_t)((hi << 4) | lo);
        [out appendBytes:&b length:1];
    }
    return out;
}

static void AppendDERLength(NSMutableData *buf, size_t len) {
    if (len < 128) {
        uint8_t b = (uint8_t)len;
        [buf appendBytes:&b length:1];
        return;
    }
    uint8_t tmp[sizeof(size_t)];
    size_t cnt = 0;
    size_t v = len;
    while (v > 0) {
        tmp[cnt++] = (uint8_t)(v & 0xFFu);
        v >>= 8;
    }
    uint8_t tag = (uint8_t)(0x80u | cnt);
    [buf appendBytes:&tag length:1];
    for (size_t i = cnt; i > 0; i--) {
        [buf appendBytes:&tmp[i - 1] length:1];
    }
}

static void AppendASN1Integer(NSMutableData *buf, const uint8_t *bytes, size_t len) {
    while (len > 1 && bytes[0] == 0) {
        bytes++;
        len--;
    }
    BOOL needSignPad = (len == 0 || (bytes[0] & 0x80u) != 0);
    size_t total = len + (needSignPad ? 1u : 0u);
    uint8_t tag = 0x02;
    [buf appendBytes:&tag length:1];
    AppendDERLength(buf, total);
    if (needSignPad) {
        uint8_t zero = 0x00;
        [buf appendBytes:&zero length:1];
    }
    if (len > 0) [buf appendBytes:bytes length:len];
}

NSData * _Nullable FNVSteamBuildRSAPublicKeyDER(NSString *modHex, NSString *expHex) {
    NSData *modData = DecodeHexBytes(modHex);
    NSData *expData = DecodeHexBytes(expHex);
    if (!modData.length || !expData.length) return nil;

    const uint8_t *mp = (const uint8_t *)modData.bytes;
    size_t mlen = modData.length;
    while (mlen > 0 && mp[0] == 0) { mp++; mlen--; }
    // Reject weak RSA keys (< 2048-bit) to prevent key-downgrade substitution.
    if (mlen < 256) return nil;

    const uint8_t *ep = (const uint8_t *)expData.bytes;
    size_t elen = expData.length;
    while (elen > 0 && ep[0] == 0) { ep++; elen--; }
    if (elen == 0) return nil;

    NSMutableData *body = [NSMutableData dataWithCapacity:mlen + elen + 16];
    AppendASN1Integer(body, mp, mlen);
    AppendASN1Integer(body, ep, elen);

    NSMutableData *seq = [NSMutableData dataWithCapacity:body.length + 8];
    uint8_t seqTag = 0x30;
    [seq appendBytes:&seqTag length:1];
    AppendDERLength(seq, body.length);
    [seq appendData:body];
    return seq;
}

NSString * _Nullable FNVSteamEncryptPasswordRSA(const uint8_t *utf8Bytes,
                                              size_t utf8Len,
                                              NSString *modHex,
                                              NSString *expHex,
                                              NSError **error) {
    if (!utf8Bytes || utf8Len == 0) {
        if (error) *error = SteamErr(10, @"Password must not be empty");
        return nil;
    }
    NSData *derKey = FNVSteamBuildRSAPublicKeyDER(modHex, expHex);
    if (!derKey) {
        if (error) *error = SteamErr(11, @"Invalid or weak Steam RSA public key");
        return nil;
    }
    NSDictionary *attrs = @{
        (__bridge id)kSecAttrKeyType: (__bridge id)kSecAttrKeyTypeRSA,
        (__bridge id)kSecAttrKeyClass: (__bridge id)kSecAttrKeyClassPublic,
    };
    CFErrorRef cfErr = NULL;
    SecKeyRef key = SecKeyCreateWithData((__bridge CFDataRef)derKey, (__bridge CFDictionaryRef)attrs, &cfErr);
    if (!key) {
        if (error) *error = cfErr ? (__bridge_transfer NSError *)cfErr : SteamErr(12, @"Could not load Steam RSA key");
        else if (cfErr) CFRelease(cfErr);
        return nil;
    }

    NSData *plainRef = [NSData dataWithBytesNoCopy:(void *)utf8Bytes length:utf8Len freeWhenDone:NO];
    CFDataRef cipherRef = SecKeyCreateEncryptedData(key,
                                                    kSecKeyAlgorithmRSAEncryptionPKCS1,
                                                    (__bridge CFDataRef)plainRef,
                                                    &cfErr);
    CFRelease(key);
    if (!cipherRef) {
        if (error) *error = cfErr ? (__bridge_transfer NSError *)cfErr : SteamErr(13, @"Password RSA encryption failed");
        else if (cfErr) CFRelease(cfErr);
        return nil;
    }
    NSData *cipherData = CFBridgingRelease(cipherRef);
    return [cipherData base64EncodedStringWithOptions:0];
}

FNVSteamCredentialSession * _Nullable FNVSteamParseCredentialAuthResponse(NSData *protoData,
                                                                          NSString * _Nullable * _Nullable outExtendedError) {
    if (!protoData.length) return nil;
    FNVSteamCredentialSession *session = [FNVSteamCredentialSession new];
    session.pollInterval = 5.0;
    NSMutableArray<FNVSteamAllowedConfirmation *> *confirmations = [NSMutableArray array];
    NSString *extErr = nil;

    FNVPBReader r;
    fnv_pb_reader_init(&r, protoData.bytes, protoData.length);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        switch (f.field) {
        case 1:
            if (f.wire_type == FNV_PB_WIRE_VARINT) session.clientID = f.varint;
            break;
        case 2:
            if (f.wire_type == FNV_PB_WIRE_BYTES) session.requestID = [NSData dataWithBytes:f.bytes length:f.bytes_len];
            break;
        case 3:
            if (f.wire_type == FNV_PB_WIRE_FIXED32) {
                float iv = 5.0f;
                memcpy(&iv, &f.fixed32, 4);
                if (iv < 2.0f) iv = 2.0f;
                if (iv > 10.0f) iv = 10.0f;
                session.pollInterval = (NSTimeInterval)iv;
            }
            break;
        case 4:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                FNVSteamAllowedConfirmation *c = [FNVSteamAllowedConfirmation new];
                c.type = FNVSteamGuardNone;
                FNVPBReader cr;
                fnv_pb_reader_init(&cr, f.bytes, f.bytes_len);
                FNVPBField cf;
                while (fnv_pb_next(&cr, &cf)) {
                    if (cf.field == 1 && cf.wire_type == FNV_PB_WIRE_VARINT) {
                        c.type = (FNVSteamGuardType)cf.varint;
                    } else if (cf.field == 2 && cf.wire_type == FNV_PB_WIRE_BYTES) {
                        c.associatedMessage = [[NSString alloc] initWithBytes:cf.bytes length:cf.bytes_len encoding:NSUTF8StringEncoding];
                    }
                }
                [confirmations addObject:c];
            }
            break;
        case 5:
            if (f.wire_type == FNV_PB_WIRE_VARINT) session.steamID = f.varint;
            break;
        case 8:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                extErr = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            }
            break;
        default:
            break;
        }
    }

    if (outExtendedError) *outExtendedError = extErr;
    session.allowedConfirmations = confirmations;
    if (r.error || session.clientID == 0 || !session.requestID.length) return nil;
    return session;
}

uint64_t FNVSteamIDFromRefreshTokenJWT(NSString *jwt) {
    if (!jwt.length) return 0;
    NSArray<NSString *> *parts = [jwt componentsSeparatedByString:@"."];
    if (parts.count < 2) return 0;
    NSString *payload = [[parts[1] stringByReplacingOccurrencesOfString:@"-" withString:@"+"]
                         stringByReplacingOccurrencesOfString:@"_" withString:@"/"];
    NSUInteger rem = payload.length % 4;
    if (rem == 2) payload = [payload stringByAppendingString:@"=="];
    else if (rem == 3) payload = [payload stringByAppendingString:@"="];
    else if (rem == 1) return 0;

    NSData *jsonData = [[NSData alloc] initWithBase64EncodedString:payload options:0];
    if (!jsonData) return 0;
    id obj = [NSJSONSerialization JSONObjectWithData:jsonData options:0 error:NULL];
    if (![obj isKindOfClass:NSDictionary.class]) return 0;
    id sub = ((NSDictionary *)obj)[@"sub"];
    if ([sub isKindOfClass:NSString.class]) {
        return strtoull(((NSString *)sub).UTF8String, NULL, 10);
    }
    if ([sub isKindOfClass:NSNumber.class]) {
        return ((NSNumber *)sub).unsignedLongLongValue;
    }
    return 0;
}

static uint32_t ReadLE32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void AppendLE32(NSMutableData *buf, uint32_t v) {
    uint8_t b[4] = {
        (uint8_t)(v & 0xFFu),
        (uint8_t)((v >> 8) & 0xFFu),
        (uint8_t)((v >> 16) & 0xFFu),
        (uint8_t)((v >> 24) & 0xFFu),
    };
    [buf appendBytes:b length:4];
}

static NSData *BuildDeviceDetailsProto(void) {
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_string(&enc, 1, "Skyrim iOS Launcher"); // device_friendly_name
    fnv_pb_write_varint(&enc, 2, 1);                     // k_EAuthTokenPlatformType_SteamClient
    fnv_pb_write_varint(&enc, 3, 16);                    // os_type
    fnv_pb_write_varint(&enc, 4, 1);                     // gaming_device_type
    NSData *d = enc.error ? nil : [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);
    return d ?: [NSData data];
}

static NSData *EncodeProtobufHeader(uint64_t steamID,
                                    int32_t sessionID,
                                    uint64_t jobSource,
                                    uint64_t jobTarget,
                                    NSString * _Nullable targetJobName) {
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    if (steamID != 0) fnv_pb_write_fixed64(&enc, 1, steamID);
    if (sessionID != 0) fnv_pb_write_varint(&enc, 2, (uint64_t)(int64_t)sessionID);
    if (jobSource != 0) fnv_pb_write_fixed64(&enc, 10, jobSource);
    if (jobTarget != 0) fnv_pb_write_fixed64(&enc, 11, jobTarget);
    if (targetJobName.length > 0) fnv_pb_write_string(&enc, 12, targetJobName.UTF8String);
    NSData *d = enc.error ? nil : [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);
    return d ?: [NSData data];
}

typedef struct {
    uint64_t steamID;
    int32_t sessionID;
    uint64_t jobSource;
    uint64_t jobTarget;
    int32_t eresult;
} FNVDecodedPBHeader;

static FNVDecodedPBHeader DecodeProtobufHeader(const uint8_t *bytes, size_t len) {
    FNVDecodedPBHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    FNVPBReader r;
    fnv_pb_reader_init(&r, bytes, len);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        switch (f.field) {
        case 1:  if (f.wire_type == FNV_PB_WIRE_FIXED64) hdr.steamID = f.fixed64; break;
        case 2:  if (f.wire_type == FNV_PB_WIRE_VARINT)  hdr.sessionID = (int32_t)f.varint; break;
        case 10: if (f.wire_type == FNV_PB_WIRE_FIXED64) hdr.jobSource = f.fixed64; break;
        case 11: if (f.wire_type == FNV_PB_WIRE_FIXED64) hdr.jobTarget = f.fixed64; break;
        case 13: if (f.wire_type == FNV_PB_WIRE_VARINT)  hdr.eresult = (int32_t)f.varint; break;
        default: break;
        }
    }
    return hdr;
}

typedef BOOL (^FNVPacketWaiterHandler)(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *body);

@interface FNVSteamPendingRequest : NSObject
@property (nonatomic) uint64_t jobID;
@property (nonatomic) uint32_t expectedEMsg;
@property (nonatomic) uint32_t filterDepotID;
@property (nonatomic, copy) FNVPacketWaiterHandler handler; // return YES when request finished
@property (nonatomic, strong, nullable) dispatch_source_t timeoutTimer;
@end

@implementation FNVSteamPendingRequest
@end

@interface FNVSteamLicense : NSObject
@property (nonatomic) uint32_t packageID;
@property (nonatomic) uint64_t accessToken;
@end

@implementation FNVSteamLicense
@end

@interface FNVSteamClient ()
@property (nonatomic, strong) NSURLSession *httpSession;
@property (nonatomic, strong, nullable) NSURLSession *wsSession;
@property (nonatomic, strong, nullable) NSURLSessionWebSocketTask *wsTask;
@property (nonatomic, strong) dispatch_queue_t queue;
@property (nonatomic, strong, nullable) dispatch_source_t heartbeatTimer;

@property (nonatomic) uint64_t steamID;
@property (nonatomic) int32_t clientSessionID;
@property (nonatomic) uint32_t cellID;
@property (nonatomic) uint64_t nextJobID;
@property (nonatomic) BOOL loggedOn;
@property (nonatomic) BOOL licenseListReceived;
@property (nonatomic, strong) NSMutableArray<FNVSteamLicense *> *licenses;
@property (nonatomic, copy, nullable) void (^licenseListNotify)(void);
@property (nonatomic, strong) NSMutableArray<FNVSteamPendingRequest *> *pendingRequests;
@end

@implementation FNVSteamClient

- (instancetype)init {
    self = [super init];
    if (self) {
        NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.URLCache = nil;
        cfg.HTTPCookieStorage = nil;
        cfg.HTTPShouldSetCookies = NO;
        cfg.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        cfg.timeoutIntervalForRequest = 20.0;
        cfg.timeoutIntervalForResource = 30.0;
        _httpSession = [NSURLSession sessionWithConfiguration:cfg];
        _queue = dispatch_queue_create("com.fnv.steam.client", DISPATCH_QUEUE_SERIAL);
        _nextJobID = 1;
        _licenses = [NSMutableArray array];
        _pendingRequests = [NSMutableArray array];
    }
    return self;
}

- (void)dealloc {
    [self disconnectOnQueue];
    [_httpSession invalidateAndCancel];
}

#pragma mark - Web API QR Auth

- (void)postSteamAPIPath:(NSString *)path
               protoData:(NSData *)protoData
              completion:(void (^)(NSInteger eresult, NSData * _Nullable body, NSError * _Nullable error))completion {
    NSURL *url = [NSURL URLWithString:[@"https://api.steampowered.com" stringByAppendingString:path]];
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:url];
    req.HTTPMethod = @"POST";
    [req setValue:@"application/x-www-form-urlencoded" forHTTPHeaderField:@"Content-Type"];
    NSString *form = [@"input_protobuf_encoded=" stringByAppendingString:URLEncodeBase64FormValue(protoData)];
    req.HTTPBody = [form dataUsingEncoding:NSUTF8StringEncoding];

    NSURLSessionDataTask *task = [self.httpSession dataTaskWithRequest:req
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            if (error) {
                completion(0, nil, error);
                return;
            }
            NSHTTPURLResponse *http = (NSHTTPURLResponse *)response;
            NSInteger status = http.statusCode;
            NSInteger eresult = 1;
            NSString *hdrVal = http.allHeaderFields[@"X-eresult"] ?: http.allHeaderFields[@"x-eresult"];
            if (hdrVal.length > 0) eresult = hdrVal.integerValue;
            if (status < 200 || status >= 300) {
                completion(eresult, data, SteamErr(status, [NSString stringWithFormat:@"Steam HTTP %ld (eresult %ld)",
                                                            (long)status, (long)eresult]));
                return;
            }
            completion(eresult, data, nil);
        }];
    [task resume];
}

- (void)getSteamAPIPath:(NSString *)path
             completion:(void (^)(NSInteger eresult, NSData * _Nullable body, NSError * _Nullable error))completion {
    NSURL *url = [NSURL URLWithString:[@"https://api.steampowered.com" stringByAppendingString:path]];
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:url];
    req.HTTPMethod = @"GET";

    NSURLSessionDataTask *task = [self.httpSession dataTaskWithRequest:req
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            if (error) {
                completion(0, nil, error);
                return;
            }
            NSHTTPURLResponse *http = (NSHTTPURLResponse *)response;
            NSInteger status = http.statusCode;
            NSInteger eresult = 1;
            NSString *hdrVal = http.allHeaderFields[@"X-eresult"] ?: http.allHeaderFields[@"x-eresult"];
            if (hdrVal.length > 0) eresult = hdrVal.integerValue;
            if (status < 200 || status >= 300) {
                completion(eresult, data, SteamErr(status, [NSString stringWithFormat:@"Steam HTTP %ld (eresult %ld)",
                                                            (long)status, (long)eresult]));
                return;
            }
            completion(eresult, data, nil);
        }];
    [task resume];
}

- (void)beginCredentialAuthWithAccountName:(NSString *)accountName
                              passwordUTF8:(NSMutableData *)passwordUTF8
                                completion:(void (^)(FNVSteamCredentialSession * _Nullable, NSError * _Nullable))completion {
    NSString *trimmedUser = [accountName stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!trimmedUser.length || passwordUTF8.length == 0) {
        WipeMutableData(passwordUTF8);
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(nil, SteamErr(1, @"Enter both your Steam username and password."));
        });
        return;
    }

    NSString *rsaPath = [NSString stringWithFormat:
        @"/IAuthenticationService/GetPasswordRSAPublicKey/v1/?account_name=%@&format=protobuf_raw",
        URLEncodeString(trimmedUser)];
    [self getSteamAPIPath:rsaPath completion:^(NSInteger rsaER, NSData *rsaBody, NSError *rsaErr) {
        if (rsaErr || rsaER != 1 || !rsaBody.length) {
            WipeMutableData(passwordUTF8);
            NSError *outErr = rsaErr ?: SteamErr(rsaER, [NSString stringWithFormat:@"Could not fetch Steam RSA key (EResult %ld)", (long)rsaER]);
            dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, outErr); });
            return;
        }

        NSString *modHex = nil, *expHex = nil;
        uint64_t keyTimestamp = 0;
        FNVPBReader r;
        fnv_pb_reader_init(&r, rsaBody.bytes, rsaBody.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 1 && f.wire_type == FNV_PB_WIRE_BYTES) {
                modHex = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            } else if (f.field == 2 && f.wire_type == FNV_PB_WIRE_BYTES) {
                expHex = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            } else if (f.field == 3 && f.wire_type == FNV_PB_WIRE_VARINT) {
                keyTimestamp = f.varint;
            }
        }
        if (r.error || !modHex.length || !expHex.length || keyTimestamp == 0) {
            WipeMutableData(passwordUTF8);
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(nil, SteamErr(2, @"Steam returned an incomplete RSA key response."));
            });
            return;
        }

        NSError *encErr = nil;
        NSString *encPassword = FNVSteamEncryptPasswordRSA((const uint8_t *)passwordUTF8.bytes,
                                                           passwordUTF8.length,
                                                           modHex, expHex, &encErr);
        // Zero plaintext password bytes in RAM immediately after encryption, before making any network call.
        WipeMutableData(passwordUTF8);

        if (!encPassword.length) {
            NSError *outErr = encErr ?: SteamErr(3, @"Password encryption failed.");
            dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, outErr); });
            return;
        }

        FNVPBEncoder enc;
        fnv_pb_init(&enc);
        fnv_pb_write_string(&enc, 1, "SKYgame iOS");
        fnv_pb_write_string(&enc, 2, trimmedUser.UTF8String);
        fnv_pb_write_string(&enc, 3, encPassword.UTF8String);
        fnv_pb_write_varint(&enc, 4, keyTimestamp);
        fnv_pb_write_bool(&enc, 5, true); // remember_login -> return refresh token
        fnv_pb_write_varint(&enc, 6, 1);  // k_EAuthTokenPlatformType_SteamClient
        fnv_pb_write_varint(&enc, 7, 1);  // persistent session
        fnv_pb_write_string(&enc, 8, "Client");
        NSData *dev = BuildDeviceDetailsProto();
        fnv_pb_write_bytes(&enc, 9, dev.bytes, dev.length);
        NSData *reqData = enc.error ? nil : [NSData dataWithBytes:enc.buf length:enc.len];
        fnv_pb_free(&enc);

        if (!reqData) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(nil, SteamErr(4, @"Failed to encode Steam login request."));
            });
            return;
        }

        [self postSteamAPIPath:@"/IAuthenticationService/BeginAuthSessionViaCredentials/v1/?format=protobuf_raw"
                     protoData:reqData
                    completion:^(NSInteger eresult, NSData *body, NSError *error) {
            if (error) {
                dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, error); });
                return;
            }
            if (eresult == 5) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(nil, SteamErr(5, @"Incorrect Steam username or password."));
                });
                return;
            }
            if (eresult == 84) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(nil, SteamErr(84, @"Too many login attempts. Wait a few minutes before retrying."));
                });
                return;
            }
            if (eresult != 1) {
                NSString *ext = nil;
                (void)FNVSteamParseCredentialAuthResponse(body, &ext);
                NSString *msg = ext.length ? ext : [NSString stringWithFormat:@"Steam sign-in rejected (EResult %ld)", (long)eresult];
                dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, SteamErr(eresult, msg)); });
                return;
            }

            NSString *extErr = nil;
            FNVSteamCredentialSession *session = FNVSteamParseCredentialAuthResponse(body, &extErr);
            if (!session) {
                NSString *msg = extErr.length ? extErr : @"Steam returned an incomplete login session.";
                dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, SteamErr(6, msg)); });
                return;
            }
            dispatch_async(dispatch_get_main_queue(), ^{ completion(session, nil); });
        }];
    }];
}

- (void)submitSteamGuardCode:(NSString *)code
                    codeType:(FNVSteamGuardType)codeType
                     session:(FNVSteamCredentialSession *)session
                  completion:(void (^)(NSError * _Nullable))completion {
    NSString *trimmedCode = [code stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!trimmedCode.length) {
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(SteamErr(1, @"Enter the Steam Guard verification code."));
        });
        return;
    }

    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_varint(&enc, 1, session.clientID);
    fnv_pb_write_fixed64(&enc, 2, session.steamID);
    fnv_pb_write_string(&enc, 3, trimmedCode.UTF8String);
    fnv_pb_write_varint(&enc, 4, (uint64_t)codeType);
    NSData *reqData = enc.error ? nil : [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    if (!reqData) {
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(SteamErr(2, @"Failed to encode Steam Guard code request."));
        });
        return;
    }

    [self postSteamAPIPath:@"/IAuthenticationService/UpdateAuthSessionWithSteamGuardCode/v1/?format=protobuf_raw"
                 protoData:reqData
                completion:^(NSInteger eresult, NSData *body, NSError *error) {
        (void)body;
        if (error) {
            dispatch_async(dispatch_get_main_queue(), ^{ completion(error); });
            return;
        }
        if (eresult == 65 || eresult == 88) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(SteamErr(eresult, @"Incorrect Steam Guard code. Check the code and try again."));
            });
            return;
        }
        if (eresult != 1) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(SteamErr(eresult, [NSString stringWithFormat:@"Steam Guard check failed (EResult %ld)", (long)eresult]));
            });
            return;
        }
        dispatch_async(dispatch_get_main_queue(), ^{ completion(nil); });
    }];
}

- (void)pollCredentialAuthSession:(FNVSteamCredentialSession *)session
                       completion:(void (^)(FNVSteamAuthResult * _Nullable, BOOL, NSError * _Nullable))completion {
    FNVSteamQRSession *qrWrap = [FNVSteamQRSession new];
    qrWrap.clientID = session.clientID;
    qrWrap.requestID = session.requestID;
    qrWrap.pollInterval = session.pollInterval;
    [self pollQRAuthSession:qrWrap
                 completion:^(FNVSteamQRSession *updated, FNVSteamAuthResult *authResult, BOOL remoteInteraction, BOOL expired, NSError *error) {
        (void)updated;
        (void)remoteInteraction;
        completion(authResult, expired, error);
    }];
}

- (void)beginQRAuthSessionWithCompletion:(void (^)(FNVSteamQRSession * _Nullable, NSError * _Nullable))completion {
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_string(&enc, 1, "Skyrim iOS Launcher");
    fnv_pb_write_varint(&enc, 2, 1); // k_EAuthTokenPlatformType_SteamClient
    NSData *dev = BuildDeviceDetailsProto();
    fnv_pb_write_bytes(&enc, 3, dev.bytes, dev.length);
    fnv_pb_write_string(&enc, 4, "Client");
    NSData *reqData = enc.error ? nil : [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    if (!reqData) {
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(nil, SteamErr(1, @"Failed to encode QR auth request"));
        });
        return;
    }

    [self postSteamAPIPath:@"/IAuthenticationService/BeginAuthSessionViaQR/v1/?format=protobuf_raw"
                 protoData:reqData
                completion:^(NSInteger eresult, NSData *body, NSError *error) {
        if (error) {
            dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, error); });
            return;
        }
        if (eresult != 1) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(nil, SteamErr(eresult, [NSString stringWithFormat:@"Steam BeginAuthSessionViaQR failed (EResult %ld)", (long)eresult]));
            });
            return;
        }

        FNVSteamQRSession *session = [FNVSteamQRSession new];
        session.pollInterval = 5.0;
        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 1 && f.wire_type == FNV_PB_WIRE_VARINT) {
                session.clientID = f.varint;
            } else if (f.field == 2 && f.wire_type == FNV_PB_WIRE_BYTES) {
                session.challengeURL = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            } else if (f.field == 3 && f.wire_type == FNV_PB_WIRE_BYTES) {
                session.requestID = [NSData dataWithBytes:f.bytes length:f.bytes_len];
            } else if (f.field == 4 && f.wire_type == FNV_PB_WIRE_FIXED32) {
                float iv = 5.0f;
                memcpy(&iv, &f.fixed32, 4);
                if (iv < 3.0f) iv = 3.0f;
                if (iv > 10.0f) iv = 10.0f;
                session.pollInterval = (NSTimeInterval)iv;
            }
        }
        if (r.error || session.clientID == 0 || !session.challengeURL.length || !session.requestID.length) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(nil, SteamErr(2, @"Steam returned an incomplete QR session response"));
            });
            return;
        }
        dispatch_async(dispatch_get_main_queue(), ^{ completion(session, nil); });
    }];
}

- (void)pollQRAuthSession:(FNVSteamQRSession *)session
               completion:(void (^)(FNVSteamQRSession * _Nullable, FNVSteamAuthResult * _Nullable, BOOL, BOOL, NSError * _Nullable))completion {
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_varint(&enc, 1, session.clientID);
    fnv_pb_write_bytes(&enc, 2, session.requestID.bytes, session.requestID.length);
    NSData *reqData = enc.error ? nil : [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    if (!reqData) {
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(nil, nil, NO, NO, SteamErr(3, @"Failed to encode QR poll request"));
        });
        return;
    }

    [self postSteamAPIPath:@"/IAuthenticationService/PollAuthSessionStatus/v1/?format=protobuf_raw"
                 protoData:reqData
                completion:^(NSInteger eresult, NSData *body, NSError *error) {
        if (error) {
            if (eresult == 27) {
                dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, nil, NO, YES, nil); });
                return;
            }
            dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, nil, NO, NO, error); });
            return;
        }
        if (eresult == 27) {
            dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, nil, NO, YES, nil); });
            return;
        }
        if (eresult != 1) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(nil, nil, NO, NO,
                           SteamErr(eresult, [NSString stringWithFormat:@"Steam auth poll failed (EResult %ld)", (long)eresult]));
            });
            return;
        }

        uint64_t newClientID = 0;
        NSString *newChallengeURL = nil;
        NSString *refreshToken = nil;
        NSString *accountName = nil;
        BOOL hadRemote = NO;

        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 1 && f.wire_type == FNV_PB_WIRE_VARINT) {
                newClientID = f.varint;
            } else if (f.field == 2 && f.wire_type == FNV_PB_WIRE_BYTES) {
                newChallengeURL = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            } else if (f.field == 3 && f.wire_type == FNV_PB_WIRE_BYTES) {
                refreshToken = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            } else if (f.field == 5 && f.wire_type == FNV_PB_WIRE_VARINT) {
                hadRemote = (f.varint != 0);
            } else if (f.field == 6 && f.wire_type == FNV_PB_WIRE_BYTES) {
                accountName = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            }
        }

        FNVSteamQRSession *updated = nil;
        if (newClientID != 0 || newChallengeURL.length > 0) {
            updated = [FNVSteamQRSession new];
            updated.clientID = newClientID != 0 ? newClientID : session.clientID;
            updated.challengeURL = newChallengeURL.length > 0 ? newChallengeURL : session.challengeURL;
            updated.requestID = session.requestID;
            updated.pollInterval = session.pollInterval;
        }

        FNVSteamAuthResult *auth = nil;
        if (refreshToken.length > 0) {
            auth = [FNVSteamAuthResult new];
            auth.refreshToken = refreshToken;
            auth.accountName = accountName ?: @"";
            auth.steamID = FNVSteamIDFromRefreshTokenJWT(refreshToken);
            if (auth.steamID == 0) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(updated, nil, hadRemote, NO, SteamErr(4, @"Could not decode SteamID from token"));
                });
                return;
            }
        }

        dispatch_async(dispatch_get_main_queue(), ^{
            completion(updated, auth, hadRemote, NO, nil);
        });
    }];
}

#pragma mark - CM WebSocket & Framing

- (void)disconnect {
    dispatch_async(self.queue, ^{
        [self disconnectOnQueue];
    });
}

- (void)disconnectOnQueue {
    if (self.heartbeatTimer) {
        dispatch_source_cancel(self.heartbeatTimer);
        self.heartbeatTimer = nil;
    }
    NSArray<FNVSteamPendingRequest *> *reqs = [self.pendingRequests copy];
    [self.pendingRequests removeAllObjects];
    for (FNVSteamPendingRequest *req in reqs) {
        if (req.timeoutTimer) {
            dispatch_source_cancel(req.timeoutTimer);
            req.timeoutTimer = nil;
        }
    }
    self.loggedOn = NO;
    self.licenseListReceived = NO;
    self.licenseListNotify = nil;
    if (self.wsTask) {
        [self.wsTask cancelWithCloseCode:NSURLSessionWebSocketCloseCodeNormalClosure reason:nil];
        self.wsTask = nil;
    }
    if (self.wsSession) {
        [self.wsSession invalidateAndCancel];
        self.wsSession = nil;
    }
}

- (void)fetchCMServersWithCompletion:(void (^)(NSArray<NSString *> * _Nullable endpoints, NSError * _Nullable error))completion {
    NSURL *url = [NSURL URLWithString:@"https://api.steampowered.com/ISteamDirectory/GetCMListForConnect/v1/?cellid=0&cmtype=websockets"];
    NSURLSessionDataTask *t = [self.httpSession dataTaskWithURL:url
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            if (error) { completion(nil, error); return; }
            id root = [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
            if (![root isKindOfClass:NSDictionary.class]) {
                completion(nil, SteamErr(10, @"Invalid CM server list response"));
                return;
            }
            id resp = ((NSDictionary *)root)[@"response"];
            NSArray *list = [resp isKindOfClass:NSDictionary.class] ? ((NSDictionary *)resp)[@"serverlist"] : nil;
            NSMutableArray<NSString *> *endpoints = [NSMutableArray array];
            if ([list isKindOfClass:NSArray.class]) {
                for (id item in list) {
                    if (![item isKindOfClass:NSDictionary.class]) continue;
                    NSString *ep = ((NSDictionary *)item)[@"endpoint"];
                    if ([ep isKindOfClass:NSString.class] && ep.length > 0) {
                        [endpoints addObject:ep];
                    }
                }
            }
            if (endpoints.count == 0) {
                completion(nil, SteamErr(11, @"No Steam WebSocket CM servers returned"));
                return;
            }
            completion(endpoints, nil);
        }];
    [t resume];
}

- (void)startHeartbeatTimerOnQueue:(int)intervalSeconds {
    if (self.heartbeatTimer) {
        dispatch_source_cancel(self.heartbeatTimer);
        self.heartbeatTimer = nil;
    }
    int secs = intervalSeconds >= 10 ? intervalSeconds : 30;
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, self.queue);
    dispatch_source_set_timer(timer,
                              dispatch_time(DISPATCH_TIME_NOW, (int64_t)secs * NSEC_PER_SEC),
                              (uint64_t)secs * NSEC_PER_SEC,
                              (uint64_t)1 * NSEC_PER_SEC);
    __weak typeof(self) weakSelf = self;
    dispatch_source_set_event_handler(timer, ^{
        __strong typeof(self) s = weakSelf;
        if (!s || !s.wsTask || !s.loggedOn) return;
        [s sendProtoEMsgOnQueue:FNVEMsgClientHeartBeat jobID:0 targetJobName:nil body:[NSData data] completion:nil];
    });
    self.heartbeatTimer = timer;
    dispatch_resume(timer);
}

- (void)sendProtoEMsgOnQueue:(uint32_t)emsg
                       jobID:(uint64_t)jobID
               targetJobName:(NSString * _Nullable)targetJobName
                        body:(NSData *)body
                  completion:(void (^ _Nullable)(NSError * _Nullable))completion {
    if (!self.wsTask) {
        if (completion) completion(SteamErr(12, @"WebSocket not connected"));
        return;
    }
    NSData *hdr = EncodeProtobufHeader(self.steamID, self.clientSessionID, jobID, 0, targetJobName);
    NSMutableData *pkt = [NSMutableData dataWithCapacity:8 + hdr.length + body.length];
    AppendLE32(pkt, emsg | kProtoMask);
    AppendLE32(pkt, (uint32_t)hdr.length);
    [pkt appendData:hdr];
    if (body.length > 0) [pkt appendData:body];

    NSURLSessionWebSocketMessage *msg = [[NSURLSessionWebSocketMessage alloc] initWithData:pkt];
    [self.wsTask sendMessage:msg completionHandler:^(NSError * _Nullable err) {
        if (completion) {
            dispatch_async(self.queue, ^{ completion(err); });
        }
    }];
}

- (void)addWaiterForEMsgOnQueue:(uint32_t)emsg
                          jobID:(uint64_t)jobID
                  filterDepotID:(uint32_t)filterDepotID
                        timeout:(NSTimeInterval)timeoutSec
                        handler:(FNVPacketWaiterHandler)handler
                      onTimeout:(void (^)(void))onTimeout {
    FNVSteamPendingRequest *req = [FNVSteamPendingRequest new];
    req.expectedEMsg = emsg;
    req.jobID = jobID;
    req.filterDepotID = filterDepotID;
    req.handler = handler;

    __weak typeof(self) weakSelf = self;
    __weak typeof(req) weakReq = req;
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, self.queue);
    dispatch_source_set_timer(timer,
                              dispatch_time(DISPATCH_TIME_NOW, (int64_t)(timeoutSec * NSEC_PER_SEC)),
                              DISPATCH_TIME_FOREVER,
                              NSEC_PER_SEC / 4);
    dispatch_source_set_event_handler(timer, ^{
        __strong typeof(self) s = weakSelf;
        __strong typeof(req) r = weakReq;
        if (!s || !r) return;
        if ([s.pendingRequests containsObject:r]) {
            [s.pendingRequests removeObject:r];
            if (r.timeoutTimer) {
                dispatch_source_cancel(r.timeoutTimer);
                r.timeoutTimer = nil;
            }
            onTimeout();
        }
    });
    req.timeoutTimer = timer;
    [self.pendingRequests addObject:req];
    dispatch_resume(timer);
}

- (void)receiveLoopOnQueueForTask:(NSURLSessionWebSocketTask *)task {
    __weak typeof(self) weakSelf = self;
    [task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage *message, NSError *error) {
        __strong typeof(self) s = weakSelf;
        if (!s) return;
        dispatch_async(s.queue, ^{
            if (s.wsTask != task) return;
            if (error) {
                // Fail any open requests cleanly
                NSArray<FNVSteamPendingRequest *> *reqs = [s.pendingRequests copy];
                [s.pendingRequests removeAllObjects];
                for (FNVSteamPendingRequest *req in reqs) {
                    if (req.timeoutTimer) {
                        dispatch_source_cancel(req.timeoutTimer);
                        req.timeoutTimer = nil;
                    }
                    FNVDecodedPBHeader empty;
                    memset(&empty, 0, sizeof(empty));
                    req.handler(0, &empty, [NSData data]);
                }
                return;
            }
            if (message.type == NSURLSessionWebSocketMessageTypeData && message.data.length >= 8) {
                [s handleRawPacketOnQueue:message.data];
            }
            [s receiveLoopOnQueueForTask:task];
        });
    }];
}

- (void)handleRawPacketOnQueue:(NSData *)data {
    const uint8_t *b = (const uint8_t *)data.bytes;
    size_t len = data.length;
    if (len < 8) return;

    uint32_t rawEMsg = ReadLE32(b);
    if ((rawEMsg & kProtoMask) == 0) return; // Non-proto packet ignored
    uint32_t emsg = rawEMsg & ~kProtoMask;
    uint32_t hdrLen = ReadLE32(b + 4);
    if ((size_t)8 + hdrLen > len) return;

    FNVDecodedPBHeader hdr = DecodeProtobufHeader(b + 8, hdrLen);
    NSData *body = [NSData dataWithBytes:b + 8 + hdrLen length:len - 8 - hdrLen];

    if (hdr.sessionID != 0 && self.clientSessionID == 0) {
        self.clientSessionID = hdr.sessionID;
    }
    if (hdr.steamID != 0 && self.steamID == 0) {
        self.steamID = hdr.steamID;
    }

    if (emsg == FNVEMsgMulti) {
        uint32_t sizeUnzipped = 0;
        NSData *msgBody = nil;
        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 1 && f.wire_type == FNV_PB_WIRE_VARINT) {
                sizeUnzipped = (uint32_t)f.varint;
            } else if (f.field == 2 && f.wire_type == FNV_PB_WIRE_BYTES) {
                msgBody = [NSData dataWithBytes:f.bytes length:f.bytes_len];
            }
        }
        if (!msgBody.length) return;
        NSData *unpacked = msgBody;
        if (sizeUnzipped > 0) {
            unpacked = FNVSteamGunzip(msgBody, sizeUnzipped, NULL);
            if (!unpacked) return;
        }
        const uint8_t *ub = (const uint8_t *)unpacked.bytes;
        size_t ulen = unpacked.length;
        size_t off = 0;
        while (off + 4 <= ulen) {
            uint32_t subLen = ReadLE32(ub + off);
            off += 4;
            if (subLen == 0 || off + subLen > ulen) break;
            NSData *subPkt = [NSData dataWithBytes:ub + off length:subLen];
            [self handleRawPacketOnQueue:subPkt];
            off += subLen;
        }
        return;
    }

    if (emsg == FNVEMsgClientLicenseList) {
        NSMutableArray<FNVSteamLicense *> *parsed = [NSMutableArray array];
        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 2 && f.wire_type == FNV_PB_WIRE_BYTES) {
                uint32_t pkgID = 0;
                uint64_t tok = 0;
                FNVPBReader lr;
                fnv_pb_reader_init(&lr, f.bytes, f.bytes_len);
                FNVPBField lf;
                while (fnv_pb_next(&lr, &lf)) {
                    if (lf.field == 1 && lf.wire_type == FNV_PB_WIRE_VARINT) pkgID = (uint32_t)lf.varint;
                    else if (lf.field == 17 && lf.wire_type == FNV_PB_WIRE_VARINT) tok = lf.varint;
                }
                if (pkgID != 0) {
                    FNVSteamLicense *lic = [FNVSteamLicense new];
                    lic.packageID = pkgID;
                    lic.accessToken = tok;
                    [parsed addObject:lic];
                }
            }
        }
        self.licenses = parsed;
        self.licenseListReceived = YES;
        if (self.licenseListNotify) {
            void (^cb)(void) = self.licenseListNotify;
            self.licenseListNotify = nil;
            cb();
        }
    }

    // Dispatch to matching pending requests
    NSArray<FNVSteamPendingRequest *> *snapshot = [self.pendingRequests copy];
    for (FNVSteamPendingRequest *req in snapshot) {
        if (req.expectedEMsg != emsg) continue;
        if (req.jobID != 0 && hdr.jobTarget != 0 && hdr.jobTarget != req.jobID) continue;
        if (req.jobID != 0 && hdr.jobTarget == 0 && emsg == FNVEMsgClientGetDepotDecryptionKeyRsp) {
            // Match by depotID if CM omitted jobid_target
            uint32_t rspDepot = 0;
            FNVPBReader dr;
            fnv_pb_reader_init(&dr, body.bytes, body.length);
            FNVPBField df;
            while (fnv_pb_next(&dr, &df)) {
                if (df.field == 2 && df.wire_type == FNV_PB_WIRE_VARINT) rspDepot = (uint32_t)df.varint;
            }
            if (req.filterDepotID != 0 && rspDepot != req.filterDepotID) continue;
        } else if (req.jobID != 0 && hdr.jobTarget == 0 && emsg != FNVEMsgClientLogOnResponse) {
            // For non-logon job calls (PICS/Service), require jobid_target match if provided, else still deliver if same expectedEMsg and only waiter
            if (emsg == FNVEMsgServiceMethodResponse) continue;
        }

        BOOL done = req.handler(emsg, &hdr, body);
        if (done) {
            [self.pendingRequests removeObject:req];
            if (req.timeoutTimer) {
                dispatch_source_cancel(req.timeoutTimer);
                req.timeoutTimer = nil;
            }
        }
        break;
    }
}

#pragma mark - Connect & Logon

- (void)connectAndLogonWithAuth:(FNVSteamAuthResult *)auth
                      endpoints:(NSArray<NSString *> *)endpoints
                          index:(NSUInteger)index
                     completion:(void (^)(NSError * _Nullable error))completion {
    if (index >= endpoints.count || index >= 3) {
        completion(SteamErr(20, @"Unable to connect to any Steam CM server"));
        return;
    }
    dispatch_async(self.queue, ^{
        [self disconnectOnQueue];
        self.steamID = auth.steamID;
        self.clientSessionID = 0;

        NSString *ep = endpoints[index];
        NSString *wsURLStr = [NSString stringWithFormat:@"wss://%@/cmsocket/", ep];
        NSURL *wsURL = [NSURL URLWithString:wsURLStr];
        NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = 20.0;
        self.wsSession = [NSURLSession sessionWithConfiguration:cfg];
        self.wsTask = [self.wsSession webSocketTaskWithURL:wsURL];
        self.wsTask.maximumMessageSize = 32 * 1024 * 1024;
        [self.wsTask resume];
        [self receiveLoopOnQueueForTask:self.wsTask];

        __block BOOL finished = NO;
        __weak typeof(self) weakSelf = self;
        [self addWaiterForEMsgOnQueue:FNVEMsgClientLogOnResponse
                                jobID:0
                        filterDepotID:0
                              timeout:15.0
                              handler:^BOOL(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *body) {
            __strong typeof(weakSelf) s = weakSelf;
            if (!s) return YES;
            if (finished) return YES;
            finished = YES;
            if (emsg == 0) {
                [s connectAndLogonWithAuth:auth endpoints:endpoints index:index + 1 completion:completion];
                return YES;
            }
            int32_t eresult = 0;
            int32_t heartbeat = 30;
            uint32_t cell = 0;
            FNVPBReader r;
            fnv_pb_reader_init(&r, body.bytes, body.length);
            FNVPBField f;
            while (fnv_pb_next(&r, &f)) {
                if (f.field == 1 && f.wire_type == FNV_PB_WIRE_VARINT) eresult = (int32_t)f.varint;
                else if (f.field == 2 && f.wire_type == FNV_PB_WIRE_VARINT) heartbeat = (int32_t)f.varint;
                else if (f.field == 7 && f.wire_type == FNV_PB_WIRE_VARINT) cell = (uint32_t)f.varint;
            }
            if (eresult != 1) {
                [s disconnectOnQueue];
                completion(SteamErr(eresult, [NSString stringWithFormat:@"Steam logon rejected (EResult %d)", eresult]));
                return YES;
            }
            if (hdr->sessionID != 0) s.clientSessionID = hdr->sessionID;
            s.cellID = cell;
            s.loggedOn = YES;
            fprintf(stderr, "[steam] logged on CM (cell=%u)\n", cell);
            [s startHeartbeatTimerOnQueue:heartbeat];
            completion(nil);
            return YES;
        } onTimeout:^{
            __strong typeof(weakSelf) s = weakSelf;
            if (!s || finished) return;
            finished = YES;
            [s connectAndLogonWithAuth:auth endpoints:endpoints index:index + 1 completion:completion];
        }];

        FNVPBEncoder enc;
        fnv_pb_init(&enc);
        fnv_pb_write_varint(&enc, 1, 65580); // protocol_version
        fnv_pb_write_varint(&enc, 3, 0);     // cell_id
        fnv_pb_write_varint(&enc, 5, 1771);  // client_package_version
        fnv_pb_write_string(&enc, 6, "english");
        fnv_pb_write_varint(&enc, 7, 16);    // client_os_type
        fnv_pb_write_bool(&enc, 8, false);   // should_remember_password
        if (auth.accountName.length > 0) fnv_pb_write_string(&enc, 50, auth.accountName.UTF8String);
        fnv_pb_write_string(&enc, 108, auth.refreshToken.UTF8String);
        NSData *logonBody = [NSData dataWithBytes:enc.buf length:enc.len];
        fnv_pb_free(&enc);

        [self sendProtoEMsgOnQueue:FNVEMsgClientLogon jobID:0 targetJobName:nil body:logonBody completion:^(NSError *sendErr) {
            if (sendErr && !finished) {
                finished = YES;
                [self connectAndLogonWithAuth:auth endpoints:endpoints index:index + 1 completion:completion];
            }
        }];
    });
}

#pragma mark - License, PICS, Ownership, Keys

- (void)waitForLicenseListOnQueue:(void (^)(NSArray<FNVSteamLicense *> *licenses))completion {
    if (self.licenseListReceived) {
        completion([self.licenses copy]);
        return;
    }
    __block BOOL called = NO;
    __weak typeof(self) weakSelf = self;
    self.licenseListNotify = ^{
        __strong typeof(self) s = weakSelf;
        if (!s || called) return;
        called = YES;
        completion([s.licenses copy]);
    };
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(6 * NSEC_PER_SEC)), self.queue, ^{
        __strong typeof(self) s = weakSelf;
        if (!s || called) return;
        called = YES;
        s.licenseListNotify = nil;
        completion([s.licenses copy]);
    });
}

- (void)fetchOwnedAppIDsBatchOnQueue:(NSArray<FNVSteamLicense *> *)licenses
                               index:(NSUInteger)startIdx
                               owned:(NSMutableSet<NSNumber *> *)owned
                          completion:(void (^)(NSSet<NSNumber *> *ownedAppIDs, NSError * _Nullable error))completion {
    if (startIdx >= licenses.count) {
        completion(owned, nil);
        return;
    }
    NSUInteger endIdx = MIN(startIdx + 64, licenses.count);
    uint64_t jobID = self.nextJobID++;

    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    for (NSUInteger i = startIdx; i < endIdx; i++) {
        FNVSteamLicense *lic = licenses[i];
        FNVPBEncoder p;
        fnv_pb_init(&p);
        fnv_pb_write_varint(&p, 1, lic.packageID);
        if (lic.accessToken != 0) fnv_pb_write_varint(&p, 2, lic.accessToken);
        fnv_pb_write_bytes(&enc, 1, p.buf, p.len);
        fnv_pb_free(&p);
    }
    fnv_pb_write_bool(&enc, 3, false); // meta_data_only
    NSData *reqBody = [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    __weak typeof(self) weakSelf = self;
    [self addWaiterForEMsgOnQueue:FNVEMsgClientPICSProductInfoResponse
                            jobID:jobID
                    filterDepotID:0
                          timeout:20.0
                          handler:^BOOL(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *body) {
        (void)hdr;
        __strong typeof(weakSelf) s = weakSelf;
        if (!s) return YES;
        if (emsg == 0) {
            completion(owned, SteamErr(21, @"Disconnected while reading package info"));
            return YES;
        }
        BOOL pending = NO;
        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 3 && f.wire_type == FNV_PB_WIRE_BYTES) {
                const uint8_t *vdfBuf = NULL;
                size_t vdfLen = 0;
                FNVPBReader pr;
                fnv_pb_reader_init(&pr, f.bytes, f.bytes_len);
                FNVPBField pf;
                while (fnv_pb_next(&pr, &pf)) {
                    if (pf.field == 5 && pf.wire_type == FNV_PB_WIRE_BYTES) {
                        vdfBuf = pf.bytes;
                        vdfLen = pf.bytes_len;
                    }
                }
                if (vdfBuf && vdfLen > 4) {
                    const size_t maxAppIDs = 4096;
                    uint32_t *appids = (uint32_t *)malloc(maxAppIDs * sizeof(uint32_t));
                    if (appids) {
                        size_t n = fnv_vdf_bin_extract_appids(vdfBuf, vdfLen, appids, maxAppIDs);
                        for (size_t k = 0; k < n; k++) [owned addObject:@(appids[k])];
                        free(appids);
                    }
                }
            } else if (f.field == 6 && f.wire_type == FNV_PB_WIRE_VARINT) {
                pending = (f.varint != 0);
            }
        }
        if (!pending) {
            [s fetchOwnedAppIDsBatchOnQueue:licenses index:endIdx owned:owned completion:completion];
            return YES;
        }
        return NO;
    } onTimeout:^{
        completion(owned, SteamErr(22, @"Timed out reading Steam package info"));
    }];

    [self sendProtoEMsgOnQueue:FNVEMsgClientPICSProductInfoRequest jobID:jobID targetJobName:nil body:reqBody completion:nil];
}

- (void)fetchOwnedAppIDsFromLicensesOnQueue:(NSArray<FNVSteamLicense *> *)licenses
                                 completion:(void (^)(NSSet<NSNumber *> *ownedAppIDs, NSError * _Nullable error))completion {
    NSMutableSet<NSNumber *> *owned = [NSMutableSet set];
    if (licenses.count == 0) {
        completion(owned, nil);
        return;
    }
    [self fetchOwnedAppIDsBatchOnQueue:licenses index:0 owned:owned completion:completion];
}

- (void)fetchAppAccessTokenOnQueue:(uint32_t)appID completion:(void (^)(uint64_t token, NSError * _Nullable error))completion {
    uint64_t jobID = self.nextJobID++;
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_varint(&enc, 2, appID); // appids
    NSData *reqBody = [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    [self addWaiterForEMsgOnQueue:FNVEMsgClientPICSAccessTokensResponse
                            jobID:jobID
                    filterDepotID:0
                          timeout:20.0
                          handler:^BOOL(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *body) {
        (void)hdr;
        if (emsg == 0) {
            completion(0, SteamErr(23, @"Disconnected while fetching app token"));
            return YES;
        }
        uint64_t token = 0;
        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 3 && f.wire_type == FNV_PB_WIRE_BYTES) {
                uint32_t aid = 0;
                uint64_t tok = 0;
                FNVPBReader ar;
                fnv_pb_reader_init(&ar, f.bytes, f.bytes_len);
                FNVPBField af;
                while (fnv_pb_next(&ar, &af)) {
                    if (af.field == 1 && af.wire_type == FNV_PB_WIRE_VARINT) aid = (uint32_t)af.varint;
                    else if (af.field == 2 && af.wire_type == FNV_PB_WIRE_VARINT) tok = af.varint;
                }
                if (aid == appID) token = tok;
            }
        }
        completion(token, nil);
        return YES;
    } onTimeout:^{
        completion(0, SteamErr(24, @"Timed out fetching app access token"));
    }];

    [self sendProtoEMsgOnQueue:FNVEMsgClientPICSAccessTokensRequest jobID:jobID targetJobName:nil body:reqBody completion:nil];
}

- (void)fetchAppInfoBufferOnQueue:(uint32_t)appID
                      accessToken:(uint64_t)token
                       completion:(void (^)(NSData * _Nullable vdfBuffer, NSError * _Nullable error))completion {
    uint64_t jobID = self.nextJobID++;
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    FNVPBEncoder appMsg;
    fnv_pb_init(&appMsg);
    fnv_pb_write_varint(&appMsg, 1, appID);
    if (token != 0) fnv_pb_write_varint(&appMsg, 2, token);
    fnv_pb_write_bool(&appMsg, 3, false); // only_public
    fnv_pb_write_bytes(&enc, 2, appMsg.buf, appMsg.len);
    fnv_pb_free(&appMsg);
    fnv_pb_write_bool(&enc, 3, false); // meta_data_only
    NSData *reqBody = [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    __block NSData *foundBuffer = nil;
    [self addWaiterForEMsgOnQueue:FNVEMsgClientPICSProductInfoResponse
                            jobID:jobID
                    filterDepotID:0
                          timeout:20.0
                          handler:^BOOL(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *body) {
        (void)hdr;
        if (emsg == 0) {
            completion(nil, SteamErr(25, @"Disconnected while fetching app info"));
            return YES;
        }
        BOOL pending = NO;
        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 1 && f.wire_type == FNV_PB_WIRE_BYTES) {
                uint32_t aid = 0;
                const uint8_t *bufPtr = NULL;
                size_t bufLen = 0;
                FNVPBReader ar;
                fnv_pb_reader_init(&ar, f.bytes, f.bytes_len);
                FNVPBField af;
                while (fnv_pb_next(&ar, &af)) {
                    if (af.field == 1 && af.wire_type == FNV_PB_WIRE_VARINT) aid = (uint32_t)af.varint;
                    else if (af.field == 5 && af.wire_type == FNV_PB_WIRE_BYTES) {
                        bufPtr = af.bytes;
                        bufLen = af.bytes_len;
                    }
                }
                if (aid == appID && bufPtr && bufLen > 0) {
                    foundBuffer = [NSData dataWithBytes:bufPtr length:bufLen];
                }
            } else if (f.field == 6 && f.wire_type == FNV_PB_WIRE_VARINT) {
                pending = (f.varint != 0);
            }
        }
        if (!pending) {
            completion(foundBuffer, foundBuffer ? nil : SteamErr(26, @"App info missing from Steam PICS response"));
            return YES;
        }
        return NO;
    } onTimeout:^{
        completion(nil, SteamErr(27, @"Timed out waiting for Steam app info"));
    }];

    [self sendProtoEMsgOnQueue:FNVEMsgClientPICSProductInfoRequest jobID:jobID targetJobName:nil body:reqBody completion:nil];
}

- (void)fetchDepotKeyOnQueue:(uint32_t)depotID
                       appID:(uint32_t)appID
                  completion:(void (^)(int32_t eresult, NSData * _Nullable key, NSError * _Nullable error))completion {
    uint64_t jobID = self.nextJobID++;
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_varint(&enc, 1, depotID);
    fnv_pb_write_varint(&enc, 2, appID);
    NSData *reqBody = [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    [self addWaiterForEMsgOnQueue:FNVEMsgClientGetDepotDecryptionKeyRsp
                            jobID:jobID
                    filterDepotID:depotID
                          timeout:20.0
                          handler:^BOOL(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *body) {
        (void)hdr;
        if (emsg == 0) {
            completion(0, nil, SteamErr(28, @"Disconnected while fetching depot key"));
            return YES;
        }
        int32_t eresult = 0;
        NSData *key = nil;
        FNVPBReader r;
        fnv_pb_reader_init(&r, body.bytes, body.length);
        FNVPBField f;
        while (fnv_pb_next(&r, &f)) {
            if (f.field == 1 && f.wire_type == FNV_PB_WIRE_VARINT) eresult = (int32_t)f.varint;
            else if (f.field == 3 && f.wire_type == FNV_PB_WIRE_BYTES) {
                key = [NSData dataWithBytes:f.bytes length:f.bytes_len];
            }
        }
        completion(eresult, key, nil);
        return YES;
    } onTimeout:^{
        completion(0, nil, SteamErr(29, [NSString stringWithFormat:@"Timed out requesting key for depot %u", depotID]));
    }];

    [self sendProtoEMsgOnQueue:FNVEMsgClientGetDepotDecryptionKey jobID:jobID targetJobName:nil body:reqBody completion:nil];
}

- (void)fetchKeysForCandidateDepotsOnQueue:(NSArray<FNVSteamDepotPlan *> *)candidates
                                     index:(NSUInteger)index
                                  accepted:(NSMutableArray<FNVSteamDepotPlan *> *)accepted
                                completion:(void (^)(NSArray<FNVSteamDepotPlan *> *depots, BOOL anyAccessDenied, NSError * _Nullable error))completion
                           anyAccessDenied:(BOOL)anyDenied {
    if (index >= candidates.count) {
        completion(accepted, anyDenied, nil);
        return;
    }
    FNVSteamDepotPlan *plan = candidates[index];
    [self fetchDepotKeyOnQueue:plan.depotID appID:plan.appID completion:^(int32_t eresult, NSData *key, NSError *error) {
        if (error) {
            completion(accepted, anyDenied, error);
            return;
        }
        BOOL denied = anyDenied;
        if (eresult == 1 && key.length == 32) {
            plan.decryptionKey = key;
            [accepted addObject:plan];
        } else {
            denied = YES;
        }
        [self fetchKeysForCandidateDepotsOnQueue:candidates index:index + 1 accepted:accepted completion:completion anyAccessDenied:denied];
    }];
}

static BOOL IsAllowedDLCAppID(uint32_t dlcAppID) {
    // Story DLCs: Dawnguard (211720), Hearthfire (220760), Dragonborn (226880).
    // HighResTexturePack DLCs (202485-202487) are intentionally excluded on iOS to preserve device memory and storage.
    return dlcAppID == 211720u || dlcAppID == 220760u || dlcAppID == 226880u;
}

- (void)verifySkyrimOwnershipWithAuth:(FNVSteamAuthResult *)auth
                        statusHandler:(void (^)(NSString *))statusHandler
                           completion:(void (^)(FNVSteamOwnershipResult * _Nullable, NSError * _Nullable))completion {
    void (^reportStatus)(NSString *) = ^(NSString *s) {
        if (!statusHandler) return;
        dispatch_async(dispatch_get_main_queue(), ^{ statusHandler(s); });
    };

    reportStatus(@"Connecting to Steam...");
    [self fetchCMServersWithCompletion:^(NSArray<NSString *> *endpoints, NSError *err) {
        if (err) {
            dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, err); });
            return;
        }
        reportStatus(@"Signing in to Steam CM...");
        [self connectAndLogonWithAuth:auth endpoints:endpoints index:0 completion:^(NSError *logonErr) {
            if (logonErr) {
                dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, logonErr); });
                return;
            }
            reportStatus(@"Checking Skyrim (2011) license...");
            [self waitForLicenseListOnQueue:^(NSArray<FNVSteamLicense *> *licenses) {
                fprintf(stderr, "[steam] received %lu license(s)\n", (unsigned long)licenses.count);
                [self fetchOwnedAppIDsFromLicensesOnQueue:licenses completion:^(NSSet<NSNumber *> *ownedAppIDs, NSError *pkgErr) {
                    if (pkgErr) {
                        dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, pkgErr); });
                        return;
                    }
                    fprintf(stderr, "[steam] owned appids count=%lu, owns72850=%d\n",
                            (unsigned long)ownedAppIDs.count,
                            [ownedAppIDs containsObject:@(kFNVSkyrim2011AppID)] ? 1 : 0);
                    reportStatus(@"Loading Skyrim (2011) depot manifests...");
                    [self fetchAppAccessTokenOnQueue:kFNVSkyrim2011AppID completion:^(uint64_t appTok, NSError *tokErr) {
                        if (tokErr) {
                            dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, tokErr); });
                            return;
                        }
                        [self fetchAppInfoBufferOnQueue:kFNVSkyrim2011AppID accessToken:appTok completion:^(NSData *vdfBuf, NSError *infoErr) {
                            if (infoErr) {
                                dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, infoErr); });
                                return;
                            }
                            FNVSteamDepotInfo rawDepots[64];
                            size_t count = fnv_vdf_text_parse_depots((const char *)vdfBuf.bytes, vdfBuf.length, rawDepots, 64);

                            NSMutableArray<FNVSteamDepotPlan *> *candidates = [NSMutableArray array];
                            NSMutableSet<NSNumber *> *ownedDLCs = [NSMutableSet set];
                            const uint32_t storyDLCs[] = { 211720u, 220760u, 226880u };
                            for (size_t k = 0; k < 3; k++) {
                                if ([ownedAppIDs containsObject:@(storyDLCs[k])]) {
                                    [ownedDLCs addObject:@(storyDLCs[k])];
                                }
                            }

                            for (size_t i = 0; i < count; i++) {
                                FNVSteamDepotInfo *d = &rawDepots[i];
                                if (d->manifest_id == 0) continue;
                                if (d->shared_install) continue;
                                if (d->depot_from_app != 0 && d->depot_from_app != kFNVSkyrim2011AppID) continue;
                                if (d->oslist[0] != 0) {
                                    NSString *os = [[NSString stringWithUTF8String:d->oslist] lowercaseString];
                                    if (![os containsString:@"windows"]) continue;
                                }
                                if (d->language[0] != 0) {
                                    NSString *lang = [[NSString stringWithUTF8String:d->language] lowercaseString];
                                    if (![lang isEqualToString:@"english"]) continue;
                                }
                                if (d->dlc_app_id != 0) {
                                    if (!IsAllowedDLCAppID(d->dlc_app_id)) continue;
                                    if (![ownedAppIDs containsObject:@(d->dlc_app_id)]) continue;
                                }
                                FNVSteamDepotPlan *plan = [FNVSteamDepotPlan new];
                                plan.depotID = d->depot_id;
                                plan.appID = kFNVSkyrim2011AppID;
                                plan.manifestID = d->manifest_id;
                                plan.sizeBytes = d->size_bytes;
                                plan.name = [NSString stringWithFormat:@"Depot %u", d->depot_id];
                                [candidates addObject:plan];
                            }

                            BOOL licenseOwnsBase = [ownedAppIDs containsObject:@(kFNVSkyrim2011AppID)];
                            if (!licenseOwnsBase || candidates.count == 0) {
                                FNVSteamOwnershipResult *res = [FNVSteamOwnershipResult new];
                                res.ownsSkyrim2011 = NO;
                                res.cellID = self.cellID;
                                res.accountName = auth.accountName ?: @"";
                                res.depots = @[];
                                res.ownedDLCAppIDs = @[];
                                res.detailMessage = @"Skyrim (2011, AppID 72850) was not found in this Steam account's licenses.";
                                [self disconnectOnQueue];
                                dispatch_async(dispatch_get_main_queue(), ^{ completion(res, nil); });
                                return;
                            }

                            reportStatus(@"Requesting depot decryption keys...");
                            fprintf(stderr, "[steam] candidate depots=%lu\n", (unsigned long)candidates.count);
                            NSMutableArray<FNVSteamDepotPlan *> *accepted = [NSMutableArray array];
                            [self fetchKeysForCandidateDepotsOnQueue:candidates index:0 accepted:accepted
                                                          completion:^(NSArray<FNVSteamDepotPlan *> *depots, BOOL anyDenied, NSError *keyErr) {
                                if (keyErr) {
                                    dispatch_async(dispatch_get_main_queue(), ^{ completion(nil, keyErr); });
                                    return;
                                }
                                BOOL hasBaseContent = NO, hasBaseExe = NO;
                                for (FNVSteamDepotPlan *p in depots) {
                                    if (p.depotID == 72851u) hasBaseContent = YES;
                                    if (p.depotID == 72852u) hasBaseExe = YES;
                                }
                                fprintf(stderr, "[steam] accepted depots=%lu (baseContent=%d baseExe=%d denied=%d)\n",
                                        (unsigned long)depots.count, hasBaseContent ? 1 : 0, hasBaseExe ? 1 : 0, anyDenied ? 1 : 0);
                                FNVSteamOwnershipResult *res = [FNVSteamOwnershipResult new];
                                res.cellID = self.cellID;
                                res.accountName = auth.accountName ?: @"";
                                res.ownedDLCAppIDs = [[ownedDLCs allObjects] sortedArrayUsingSelector:@selector(compare:)];
                                if (hasBaseContent && hasBaseExe) {
                                    res.ownsSkyrim2011 = YES;
                                    res.depots = depots;
                                    res.detailMessage = @"Skyrim (2011) verified.";
                                } else {
                                    res.ownsSkyrim2011 = NO;
                                    res.depots = @[];
                                    res.detailMessage = anyDenied
                                        ? @"Steam did not grant depot decryption keys for Skyrim (2011, AppID 72850)."
                                        : @"Required Skyrim (2011) depots (72851/72852) were unavailable.";
                                    [self disconnectOnQueue];
                                }
                                dispatch_async(dispatch_get_main_queue(), ^{ completion(res, nil); });
                            } anyAccessDenied:NO];
                        }];
                    }];
                }];
            }];
        }];
    }];
}

- (void)requestManifestCodeForAppID:(uint32_t)appID
                            depotID:(uint32_t)depotID
                         manifestID:(uint64_t)manifestID
                             branch:(NSString *)branch
                         completion:(void (^)(uint64_t, NSError * _Nullable))completion {
    dispatch_async(self.queue, ^{
        if (!self.wsTask || !self.loggedOn) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(0, SteamErr(30, @"Not connected to Steam CM"));
            });
            return;
        }
        uint64_t jobID = self.nextJobID++;
        FNVPBEncoder enc;
        fnv_pb_init(&enc);
        fnv_pb_write_varint(&enc, 1, appID);
        fnv_pb_write_varint(&enc, 2, depotID);
        fnv_pb_write_varint(&enc, 3, manifestID);
        fnv_pb_write_string(&enc, 4, (branch.length ? branch : @"public").UTF8String);
        NSData *body = [NSData dataWithBytes:enc.buf length:enc.len];
        fnv_pb_free(&enc);

        [self addWaiterForEMsgOnQueue:FNVEMsgServiceMethodResponse
                                jobID:jobID
                        filterDepotID:0
                              timeout:20.0
                              handler:^BOOL(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *respBody) {
            if (emsg == 0) {
                fprintf(stderr, "[steam] manifest code disconnected (depot=%u)\n", depotID);
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(0, SteamErr(31, @"Disconnected while requesting manifest code"));
                });
                return YES;
            }
            if (hdr->eresult != 0 && hdr->eresult != 1) {
                fprintf(stderr, "[steam] manifest code error (depot=%u eresult=%d)\n", depotID, hdr->eresult);
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(0, SteamErr(hdr->eresult,
                                           [NSString stringWithFormat:@"GetManifestRequestCode failed (EResult %d)", hdr->eresult]));
                });
                return YES;
            }
            uint64_t code = 0;
            FNVPBReader r;
            fnv_pb_reader_init(&r, respBody.bytes, respBody.length);
            FNVPBField f;
            while (fnv_pb_next(&r, &f)) {
                if (f.field == 1 && f.wire_type == FNV_PB_WIRE_VARINT) code = f.varint;
            }
            if (code == 0) {
                fprintf(stderr, "[steam] manifest code empty (depot=%u len=%lu)\n",
                        depotID, (unsigned long)respBody.length);
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(0, SteamErr(32, @"Steam returned an empty manifest request code"));
                });
                return YES;
            }
            dispatch_async(dispatch_get_main_queue(), ^{ completion(code, nil); });
            return YES;
        } onTimeout:^{
            fprintf(stderr, "[steam] manifest code timeout (depot=%u manifest=%llu)\n", depotID, manifestID);
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(0, SteamErr(33, @"Timed out requesting manifest code"));
            });
        }];

        [self sendProtoEMsgOnQueue:FNVEMsgServiceMethodCallFromClient
                             jobID:jobID
                     targetJobName:@"ContentServerDirectory.GetManifestRequestCode#1"
                              body:body
                        completion:nil];
    });
}

- (uint32_t)currentCellID {
    return self.cellID;
}

- (void)connectWithAuth:(FNVSteamAuthResult *)auth
             completion:(void (^)(NSError * _Nullable error))completion {
    if (!auth || auth.steamID == 0 || !auth.refreshToken.length) {
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            completion(SteamErr(1, @"Missing Steam sign-in credentials"));
        });
        return;
    }
    [self fetchCMServersWithCompletion:^(NSArray<NSString *> *endpoints, NSError *err) {
        if (err) {
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                completion(err);
            });
            return;
        }
        [self connectAndLogonWithAuth:auth endpoints:endpoints index:0 completion:^(NSError *logonErr) {
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                completion(logonErr);
            });
        }];
    }];
}

- (void)callServiceMethod:(NSString *)methodName
                     body:(NSData *)body
                  timeout:(NSTimeInterval)timeout
               completion:(void (^)(int32_t eresult,
                                    NSData * _Nullable responseBody,
                                    NSError * _Nullable error))completion {
    dispatch_async(self.queue, ^{
        if (!self.wsTask || !self.loggedOn) {
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                completion(0, nil, SteamErr(30, @"Not connected to Steam CM"));
            });
            return;
        }
        uint64_t jobID = self.nextJobID++;
        NSTimeInterval t = timeout > 0 ? timeout : 20.0;
        [self addWaiterForEMsgOnQueue:FNVEMsgServiceMethodResponse
                                jobID:jobID
                        filterDepotID:0
                              timeout:t
                              handler:^BOOL(uint32_t emsg, const FNVDecodedPBHeader *hdr, NSData *respBody) {
            if (emsg == 0) {
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                    completion(0, nil, SteamErr(31, [NSString stringWithFormat:@"Disconnected during %@", methodName]));
                });
                return YES;
            }
            int32_t er = hdr->eresult;
            NSData *copy = respBody ? [respBody copy] : [NSData data];
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                completion(er, copy, nil);
            });
            return YES;
        } onTimeout:^{
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                completion(0, nil, SteamErr(33, [NSString stringWithFormat:@"Timed out waiting for %@", methodName]));
            });
        }];

        [self sendProtoEMsgOnQueue:FNVEMsgServiceMethodCallFromClient
                             jobID:jobID
                     targetJobName:methodName
                              body:(body ?: [NSData data])
                        completion:nil];
    });
}

@end
