#import "FNVSteamCloud.h"
#import "FNVSteamAuthStore.h"
#import "FNVSteamClient.h"
#import "FNVSteamChunk.h"
#import "FNVProtobuf.h"
#import "../FNVSettings.h"
#import "../FNVSaveSync.h"
#import <CommonCrypto/CommonDigest.h>
#import <UIKit/UIKit.h>

static NSString *const kCloudErrorDomain = @"dev.fnvshim.steam.cloud";
static NSString *const kCloudLastSummaryKey = @"fnv.steamCloud.lastSummary";
static NSString *const kDefaultUploadPrefix = @"%WinMyDocuments%My Games/Skyrim/Saves/";

@implementation FNVSteamCloudFile
@end

@implementation FNVSteamCloudSyncReport
@end

static NSError *CloudErr(NSInteger code, NSString *msg) {
    return [NSError errorWithDomain:kCloudErrorDomain
                               code:code
                           userInfo:@{NSLocalizedDescriptionKey: msg ?: @"Steam Cloud sync failed"}];
}

static NSString *BaseFilename(NSString *path) {
    if (!path.length) return @"";
    NSString *norm = [path stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
    NSRange pct = [norm rangeOfString:@"%" options:NSBackwardsSearch];
    if (pct.location != NSNotFound && [norm rangeOfString:@"/" options:NSBackwardsSearch].location == NSNotFound) {
        norm = [norm substringFromIndex:pct.location + 1];
    }
    return norm.lastPathComponent ?: @"";
}

static BOOL IsEssFile(NSString *name) {
    return name.length > 0 && [name.lowercaseString hasSuffix:@".ess"];
}

static BOOL IsAutoOrQuickSave(NSString *basename) {
    NSString *lower = basename.lowercaseString;
    return [lower hasPrefix:@"autosave"] || [lower hasPrefix:@"quicksave"];
}

NSString *FNVSteamCloudJoinPath(NSString * _Nullable prefix, NSString *fileName) {
    NSString *f = fileName ?: @"";
    if (!prefix.length) return f;
    unichar last = [prefix characterAtIndex:prefix.length - 1];
    BOOL prefixEndsSep = (last == '/' || last == '\\' || last == '%');
    unichar first = f.length ? [f characterAtIndex:0] : 0;
    BOOL fileStartsSep = (first == '/' || first == '\\');
    if (prefixEndsSep && fileStartsSep) {
        return [prefix stringByAppendingString:[f substringFromIndex:1]];
    }
    if (prefixEndsSep || fileStartsSep) {
        return [prefix stringByAppendingString:f];
    }
    return [NSString stringWithFormat:@"%@/%@", prefix, f];
}

static NSString *DirectoryPrefixForCloudPath(NSString *cloudPath) {
    if (!cloudPath.length) return kDefaultUploadPrefix;
    NSRange slash = [cloudPath rangeOfString:@"/" options:NSBackwardsSearch];
    NSRange bslash = [cloudPath rangeOfString:@"\\" options:NSBackwardsSearch];
    NSUInteger sepEnd = 0;
    if (slash.location != NSNotFound) sepEnd = MAX(sepEnd, slash.location + 1);
    if (bslash.location != NSNotFound) sepEnd = MAX(sepEnd, bslash.location + 1);
    if (sepEnd > 0) return [cloudPath substringToIndex:sepEnd];
    NSRange pct = [cloudPath rangeOfString:@"%" options:NSBackwardsSearch];
    if (pct.location != NSNotFound) return [cloudPath substringToIndex:pct.location + 1];
    return kDefaultUploadPrefix;
}

NSArray<FNVSteamCloudFile *> *FNVSteamCloudSelectFilesToDownload(NSArray<FNVSteamCloudFile *> *remoteFiles,
                                                                 NSInteger limit) {
    // Keep only persisted .ess saves and deduplicate by case-insensitive basename (newest wins).
    NSMutableDictionary<NSString *, FNVSteamCloudFile *> *byName = [NSMutableDictionary dictionary];
    for (FNVSteamCloudFile *f in remoteFiles) {
        if (f.persistState != 0) continue;
        NSString *base = f.basename.length ? f.basename : BaseFilename(f.cloudPath);
        if (!IsEssFile(base)) continue;
        NSString *key = base.lowercaseString;
        FNVSteamCloudFile *existing = byName[key];
        if (!existing || f.timestamp > existing.timestamp) {
            byName[key] = f;
        }
    }

    NSComparisonResult (^byNewest)(FNVSteamCloudFile *, FNVSteamCloudFile *) =
        ^NSComparisonResult(FNVSteamCloudFile *a, FNVSteamCloudFile *b) {
            if (a.timestamp > b.timestamp) return NSOrderedAscending;
            if (a.timestamp < b.timestamp) return NSOrderedDescending;
            return [a.basename localizedCaseInsensitiveCompare:b.basename];
        };

    NSArray<FNVSteamCloudFile *> *all = [byName.allValues sortedArrayUsingComparator:byNewest];
    if (limit <= 0) {
        return all;
    }

    NSMutableArray<FNVSteamCloudFile *> *autos = [NSMutableArray array];
    NSMutableArray<FNVSteamCloudFile *> *manuals = [NSMutableArray array];
    for (FNVSteamCloudFile *f in all) {
        NSString *base = f.basename.length ? f.basename : BaseFilename(f.cloudPath);
        if (IsAutoOrQuickSave(base)) {
            [autos addObject:f];
        } else {
            [manuals addObject:f];
        }
    }

    NSMutableArray<FNVSteamCloudFile *> *selected = [NSMutableArray array];
    NSUInteger autoCap = MIN(autos.count, (NSUInteger)4);
    for (NSUInteger i = 0; i < autoCap; i++) [selected addObject:autos[i]];
    NSUInteger manualCap = MIN(manuals.count, (NSUInteger)limit);
    for (NSUInteger i = 0; i < manualCap; i++) [selected addObject:manuals[i]];

    [selected sortUsingComparator:byNewest];
    return selected;
}

typedef struct {
    NSString * __unsafe_unretained fileName;
    NSData * __unsafe_unretained sha1;
    uint64_t timestamp;
    uint32_t rawFileSize;
    uint32_t persistState;
    uint32_t prefixIndex;
    BOOL hasPrefixIndex;
} ParsedAppFileRaw;

NSArray<FNVSteamCloudFile *> *FNVSteamCloudParseChangelistResponse(NSData *protoData,
                                                                   NSString * _Nullable * _Nullable outUploadPrefix) {
    if (!protoData.length) {
        if (outUploadPrefix) *outUploadPrefix = kDefaultUploadPrefix;
        return @[];
    }

    NSMutableArray<NSString *> *prefixes = [NSMutableArray array];
    NSMutableArray<NSDictionary *> *rawEntries = [NSMutableArray array];

    FNVPBReader r;
    fnv_pb_reader_init(&r, protoData.bytes, protoData.length);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        if (f.field == 4 && f.wire_type == FNV_PB_WIRE_BYTES) {
            NSString *p = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            [prefixes addObject:(p ?: @"")];
        } else if (f.field == 2 && f.wire_type == FNV_PB_WIRE_BYTES) {
            NSString *fname = nil;
            NSData *sha = nil;
            uint64_t ts = 0;
            uint32_t rawSz = 0;
            uint32_t pstate = 0;
            uint32_t pidx = 0;
            BOOL hasPidx = NO;

            FNVPBReader fr;
            fnv_pb_reader_init(&fr, f.bytes, f.bytes_len);
            FNVPBField ff;
            while (fnv_pb_next(&fr, &ff)) {
                switch (ff.field) {
                case 1:
                    if (ff.wire_type == FNV_PB_WIRE_BYTES) {
                        fname = [[NSString alloc] initWithBytes:ff.bytes length:ff.bytes_len encoding:NSUTF8StringEncoding];
                    }
                    break;
                case 2:
                    if (ff.wire_type == FNV_PB_WIRE_BYTES) {
                        sha = [NSData dataWithBytes:ff.bytes length:ff.bytes_len];
                    }
                    break;
                case 3:
                    if (ff.wire_type == FNV_PB_WIRE_VARINT) ts = ff.varint;
                    break;
                case 4:
                    if (ff.wire_type == FNV_PB_WIRE_VARINT) rawSz = (uint32_t)ff.varint;
                    break;
                case 5:
                    if (ff.wire_type == FNV_PB_WIRE_VARINT) pstate = (uint32_t)ff.varint;
                    break;
                case 7:
                    if (ff.wire_type == FNV_PB_WIRE_VARINT) {
                        pidx = (uint32_t)ff.varint;
                        hasPidx = YES;
                    }
                    break;
                default:
                    break;
                }
            }
            if (fname.length > 0) {
                [rawEntries addObject:@{
                    @"name": fname,
                    @"sha": sha ?: [NSData data],
                    @"ts": @(ts),
                    @"sz": @(rawSz),
                    @"state": @(pstate),
                    @"hasPidx": @(hasPidx),
                    @"pidx": @(pidx),
                }];
            }
        }
    }

    NSMutableArray<FNVSteamCloudFile *> *out = [NSMutableArray arrayWithCapacity:rawEntries.count];
    NSString *inferredPrefix = nil;
    for (NSDictionary *d in rawEntries) {
        NSString *name = d[@"name"];
        BOOL hasPidx = [d[@"hasPidx"] boolValue];
        uint32_t pidx = [d[@"pidx"] unsignedIntValue];
        NSString *prefix = (hasPidx && pidx < prefixes.count) ? prefixes[pidx] : nil;

        FNVSteamCloudFile *cf = [FNVSteamCloudFile new];
        cf.cloudPath = FNVSteamCloudJoinPath(prefix, name);
        cf.basename = BaseFilename(cf.cloudPath);
        NSData *sha = d[@"sha"];
        cf.sha1 = sha.length ? sha : nil;
        cf.timestamp = [d[@"ts"] unsignedLongLongValue];
        cf.rawFileSize = [d[@"sz"] unsignedIntValue];
        cf.persistState = [d[@"state"] unsignedIntValue];
        [out addObject:cf];

        if (!inferredPrefix && cf.persistState == 0 && IsEssFile(cf.basename)) {
            inferredPrefix = DirectoryPrefixForCloudPath(cf.cloudPath);
        }
    }

    if (outUploadPrefix) {
        *outUploadPrefix = inferredPrefix.length ? inferredPrefix : kDefaultUploadPrefix;
    }
    return out;
}

static NSData *ComputeFileSHA1(NSURL *url) {
    NSInputStream *stream = [NSInputStream inputStreamWithURL:url];
    if (!stream) return nil;
    [stream open];
    CC_SHA1_CTX ctx;
    CC_SHA1_Init(&ctx);
    uint8_t buf[65536];
    NSInteger n = 0;
    while ((n = [stream read:buf maxLength:sizeof(buf)]) > 0) {
        CC_SHA1_Update(&ctx, buf, (CC_LONG)n);
    }
    [stream close];
    if (n < 0) return nil;
    uint8_t digest[CC_SHA1_DIGEST_LENGTH];
    CC_SHA1_Final(digest, &ctx);
    return [NSData dataWithBytes:digest length:CC_SHA1_DIGEST_LENGTH];
}

static NSData *ComputeDataSHA1(NSData *data) {
    uint8_t digest[CC_SHA1_DIGEST_LENGTH];
    CC_SHA1(data.bytes, (CC_LONG)data.length, digest);
    return [NSData dataWithBytes:digest length:CC_SHA1_DIGEST_LENGTH];
}

static NSString *HTTPMethodName(int32_t code) {
    switch (code) {
    case 1: return @"GET";
    case 2: return @"HEAD";
    case 3: return @"POST";
    case 4: return @"PUT";
    case 5: return @"DELETE";
    case 6: return @"OPTIONS";
    case 7: return @"PATCH";
    default: return @"PUT";
    }
}

@interface FNVCloudHTTPHeader : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic, copy) NSString *value;
@end

@implementation FNVCloudHTTPHeader
@end

@interface FNVCloudUploadBlock : NSObject
@property (nonatomic, copy) NSString *urlHost;
@property (nonatomic, copy) NSString *urlPath;
@property (nonatomic) BOOL useHTTPS;
@property (nonatomic) int32_t httpMethod;
@property (nonatomic, copy) NSArray<FNVCloudHTTPHeader *> *headers;
@property (nonatomic) uint64_t blockOffset;
@property (nonatomic) uint32_t blockLength;
@property (nonatomic, strong, nullable) NSData *explicitBodyData;
@end

@implementation FNVCloudUploadBlock
@end

@interface FNVSteamCloud ()
@property (nonatomic, strong, nullable) NSURL *localSavesDirectory;
@property (nonatomic, strong) dispatch_queue_t queue;
@property (nonatomic, strong) NSURLSession *httpSession;
@property (atomic) BOOL syncing;
@end

@implementation FNVSteamCloud

+ (instancetype)shared {
    static FNVSteamCloud *inst;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        inst = [FNVSteamCloud new];
    });
    return inst;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _queue = dispatch_queue_create("dev.fnvshim.steam.cloud", DISPATCH_QUEUE_SERIAL);
        NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.URLCache = nil;
        cfg.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        cfg.timeoutIntervalForRequest = 30.0;
        cfg.timeoutIntervalForResource = 120.0;
        _httpSession = [NSURLSession sessionWithConfiguration:cfg];
    }
    return self;
}

- (void)configureWithGameRoot:(NSURL *)gameRoot {
    if (!gameRoot) return;
    NSURL *saves = [[gameRoot URLByAppendingPathComponent:@"UserDocuments" isDirectory:YES]
                    URLByAppendingPathComponent:@"My Games/Skyrim/Saves" isDirectory:YES];
    [NSFileManager.defaultManager createDirectoryAtURL:saves withIntermediateDirectories:YES attributes:nil error:NULL];
    self.localSavesDirectory = saves;
}

- (BOOL)isSignedIn {
    return [FNVSteamAuthStore hasSavedAuth];
}

- (NSString * _Nullable)signedInAccountName {
    return [FNVSteamAuthStore loadAuth].accountName;
}

- (NSString *)lastSyncSummary {
    NSString *s = [[NSUserDefaults standardUserDefaults] stringForKey:kCloudLastSummaryKey];
    return s.length ? s : @"Not synced yet";
}

- (void)signOut {
    [FNVSteamAuthStore clearAuth];
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:kCloudLastSummaryKey];
}

#pragma mark - Blocking Helpers on Serial Cloud Queue

- (NSData * _Nullable)callClient:(FNVSteamClient *)client
                          method:(NSString *)method
                            body:(NSData *)body
                         timeout:(NSTimeInterval)timeout
                           error:(NSError **)error {
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    __block int32_t outER = 0;
    __block NSData *outData = nil;
    __block NSError *outErr = nil;
    [client callServiceMethod:method body:body timeout:timeout
                   completion:^(int32_t eresult, NSData *responseBody, NSError *err) {
        outER = eresult;
        outData = responseBody;
        outErr = err;
        dispatch_semaphore_signal(sem);
    }];
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    if (outErr) {
        if (error) *error = outErr;
        return nil;
    }
    if (outER != 0 && outER != 1) {
        if (error) *error = CloudErr(outER, [NSString stringWithFormat:@"%@ failed (EResult %d)", method, outER]);
        return nil;
    }
    return outData;
}

- (NSData * _Nullable)httpRequestMethod:(NSString *)method
                                   host:(NSString *)host
                                   path:(NSString *)path
                                  https:(BOOL)useHTTPS
                                headers:(NSArray<FNVCloudHTTPHeader *> *)headers
                                   body:(NSData * _Nullable)body
                                  error:(NSError **)error {
    if (!host.length || !path.length) {
        if (error) *error = CloudErr(20, @"Missing Steam Cloud storage URL");
        return nil;
    }
    NSString *normPath = [path hasPrefix:@"/"] ? path : [@"/" stringByAppendingString:path];
    NSString *scheme = useHTTPS ? @"https" : @"http";
    NSURL *url = [NSURL URLWithString:[NSString stringWithFormat:@"%@://%@%@", scheme, host, normPath]];
    if (!url) {
        if (error) *error = CloudErr(21, @"Invalid Steam Cloud storage URL");
        return nil;
    }
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:url];
    req.HTTPMethod = method.length ? method : @"GET";
    for (FNVCloudHTTPHeader *h in headers) {
        if (!h.name.length) continue;
        if ([h.name.lowercaseString isEqualToString:@"content-length"]) continue;
        if ([h.name.lowercaseString isEqualToString:@"host"] &&
            [h.value.lowercaseString isEqualToString:url.host.lowercaseString]) {
            continue;
        }
        [req setValue:h.value forHTTPHeaderField:h.name];
    }
    if (body) req.HTTPBody = body;

    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    __block NSData *outData = nil;
    __block NSError *outErr = nil;
    NSURLSessionDataTask *task = [self.httpSession dataTaskWithRequest:req
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *err) {
            if (err) {
                outErr = err;
            } else {
                NSHTTPURLResponse *http = (NSHTTPURLResponse *)response;
                if (http.statusCode < 200 || http.statusCode >= 300) {
                    outErr = CloudErr(http.statusCode,
                                      [NSString stringWithFormat:@"Cloud HTTP %ld (%@)",
                                       (long)http.statusCode, host]);
                } else {
                    outData = data ?: [NSData data];
                }
            }
            dispatch_semaphore_signal(sem);
        }];
    [task resume];
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    if (error) *error = outErr;
    return outData;
}

- (NSData * _Nullable)fetchEncryptionKeyWithClient:(FNVSteamClient *)client
                                             cache:(NSData * __strong *)cachedKey
                                             error:(NSError **)error {
    if (*cachedKey && (*cachedKey).length == 32) return *cachedKey;
    NSData *rsp = [self callClient:client method:@"Cloud.GetClientEncryptionKey#1" body:[NSData data] timeout:15.0 error:error];
    if (!rsp) return nil;
    NSData *key = nil;
    FNVPBReader r;
    fnv_pb_reader_init(&r, rsp.bytes, rsp.length);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        if (f.field == 1 && f.wire_type == FNV_PB_WIRE_BYTES) {
            key = [NSData dataWithBytes:f.bytes length:f.bytes_len];
        }
    }
    if (key.length != 32) {
        if (error) *error = CloudErr(22, @"Invalid Steam Cloud client encryption key");
        return nil;
    }
    *cachedKey = key;
    return key;
}

- (BOOL)downloadCloudFile:(FNVSteamCloudFile *)cf
                   client:(FNVSteamClient *)client
              localDirURL:(NSURL *)localDir
             encKeyCache:(NSData * __strong *)encKeyCache
                    error:(NSError **)error {
    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_varint(&enc, 1, kFNVSkyrim2011AppID);
    fnv_pb_write_string(&enc, 2, cf.cloudPath.UTF8String);
    fnv_pb_write_varint(&enc, 3, 1); // realm
    NSData *reqBody = [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    NSData *rsp = [self callClient:client method:@"Cloud.ClientFileDownload#1" body:reqBody timeout:25.0 error:error];
    if (!rsp) return NO;

    uint32_t rawSize = cf.rawFileSize;
    NSData *expectedSHA = cf.sha1;
    uint64_t ts = cf.timestamp;
    BOOL explicitDelete = NO;
    NSString *urlHost = nil;
    NSString *urlPath = nil;
    BOOL useHTTPS = YES;
    BOOL encrypted = NO;
    NSMutableArray<FNVCloudHTTPHeader *> *headers = [NSMutableArray array];

    FNVPBReader r;
    fnv_pb_reader_init(&r, rsp.bytes, rsp.length);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        switch (f.field) {
        case 3: if (f.wire_type == FNV_PB_WIRE_VARINT) rawSize = (uint32_t)f.varint; break;
        case 4: if (f.wire_type == FNV_PB_WIRE_BYTES) expectedSHA = [NSData dataWithBytes:f.bytes length:f.bytes_len]; break;
        case 5: if (f.wire_type == FNV_PB_WIRE_VARINT) ts = f.varint; break;
        case 6: if (f.wire_type == FNV_PB_WIRE_VARINT) explicitDelete = (f.varint != 0); break;
        case 7: if (f.wire_type == FNV_PB_WIRE_BYTES) urlHost = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding]; break;
        case 8: if (f.wire_type == FNV_PB_WIRE_BYTES) urlPath = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding]; break;
        case 9: if (f.wire_type == FNV_PB_WIRE_VARINT) useHTTPS = (f.varint != 0); break;
        case 11: if (f.wire_type == FNV_PB_WIRE_VARINT) encrypted = (f.varint != 0); break;
        case 10:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                FNVCloudHTTPHeader *h = [FNVCloudHTTPHeader new];
                FNVPBReader hr;
                fnv_pb_reader_init(&hr, f.bytes, f.bytes_len);
                FNVPBField hf;
                while (fnv_pb_next(&hr, &hf)) {
                    if (hf.field == 1 && hf.wire_type == FNV_PB_WIRE_BYTES)
                        h.name = [[NSString alloc] initWithBytes:hf.bytes length:hf.bytes_len encoding:NSUTF8StringEncoding];
                    else if (hf.field == 2 && hf.wire_type == FNV_PB_WIRE_BYTES)
                        h.value = [[NSString alloc] initWithBytes:hf.bytes length:hf.bytes_len encoding:NSUTF8StringEncoding];
                }
                if (h.name.length) [headers addObject:h];
            }
            break;
        default:
            break;
        }
    }

    if (explicitDelete) return YES;
    NSData *payload = [self httpRequestMethod:@"GET" host:urlHost path:urlPath https:useHTTPS headers:headers body:nil error:error];
    if (!payload) return NO;

    if (encrypted) {
        NSData *key = [self fetchEncryptionKeyWithClient:client cache:encKeyCache error:error];
        if (!key) return NO;
        payload = FNVSteamDecryptData(payload, key, error);
        if (!payload) return NO;
    }

    if (payload.length >= 2) {
        const uint8_t *b = (const uint8_t *)payload.bytes;
        if (payload.length >= 4 && b[0] == 'P' && b[1] == 'K' && b[2] == 0x03 && b[3] == 0x04) {
            payload = FNVSteamDecompressPayload(payload, rawSize, error);
            if (!payload) return NO;
        } else if (payload.length >= 3 && b[0] == 'V' && b[1] == 'Z' && b[2] == 'a') {
            payload = FNVSteamDecompressPayload(payload, rawSize, error);
            if (!payload) return NO;
        } else if (b[0] == 0x1F && b[1] == 0x8B) {
            payload = FNVSteamGunzip(payload, rawSize, error);
            if (!payload) return NO;
        }
    }

    if (expectedSHA.length == CC_SHA1_DIGEST_LENGTH) {
        NSData *gotSHA = ComputeDataSHA1(payload);
        if (![gotSHA isEqualToData:expectedSHA]) {
            if (error) *error = CloudErr(23, [NSString stringWithFormat:@"SHA-1 mismatch for %@", cf.basename]);
            return NO;
        }
    }

    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *dst = [localDir URLByAppendingPathComponent:cf.basename];
    NSURL *tmp = [localDir URLByAppendingPathComponent:[NSString stringWithFormat:@".%@.cloudtmp.%u", cf.basename, arc4random()]];
    NSError *writeErr = nil;
    if (![payload writeToURL:tmp options:0 error:&writeErr]) {
        if (error) *error = writeErr;
        return NO;
    }
    NSDate *mtime = ts > 0 ? [NSDate dateWithTimeIntervalSince1970:(NSTimeInterval)ts] : [NSDate date];
    [fm setAttributes:@{NSFileModificationDate: mtime} ofItemAtPath:tmp.path error:NULL];
    if ([fm fileExistsAtPath:dst.path]) {
        if (![fm replaceItemAtURL:dst withItemAtURL:tmp backupItemName:nil
                          options:NSFileManagerItemReplacementUsingNewMetadataOnly resultingItemURL:nil error:&writeErr]) {
            [fm removeItemAtURL:tmp error:NULL];
            if (error) *error = writeErr;
            return NO;
        }
    } else if (![fm moveItemAtURL:tmp toURL:dst error:&writeErr]) {
        [fm removeItemAtURL:tmp error:NULL];
        if (error) *error = writeErr;
        return NO;
    }
    [fm setAttributes:@{NSFileModificationDate: mtime} ofItemAtPath:dst.path error:NULL];
    return YES;
}

- (BOOL)uploadLocalFileURL:(NSURL *)localURL
                 cloudPath:(NSString *)cloudPath
                   batchID:(uint64_t)batchID
                    client:(FNVSteamClient *)client
                     error:(NSError **)error {
    NSData *raw = [NSData dataWithContentsOfURL:localURL options:0 error:error];
    if (!raw) return NO;
    NSData *sha1 = ComputeDataSHA1(raw);
    NSDate *mtime = nil;
    [localURL getResourceValue:&mtime forKey:NSURLContentModificationDateKey error:NULL];
    uint64_t ts = mtime ? (uint64_t)MAX(1.0, mtime.timeIntervalSince1970) : (uint64_t)[[NSDate date] timeIntervalSince1970];

    FNVPBEncoder enc;
    fnv_pb_init(&enc);
    fnv_pb_write_varint(&enc, 1, kFNVSkyrim2011AppID);
    fnv_pb_write_varint(&enc, 2, (uint32_t)raw.length);
    fnv_pb_write_varint(&enc, 3, (uint32_t)raw.length);
    fnv_pb_write_bytes(&enc, 4, sha1.bytes, sha1.length);
    fnv_pb_write_varint(&enc, 5, ts);
    fnv_pb_write_string(&enc, 6, cloudPath.UTF8String);
    fnv_pb_write_varint(&enc, 7, 0xFFFFFFFFu); // platforms_to_sync = all
    fnv_pb_write_varint(&enc, 9, client.currentCellID);
    fnv_pb_write_bool(&enc, 10, false); // can_encrypt
    fnv_pb_write_bool(&enc, 11, false); // is_shared_file
    fnv_pb_write_varint(&enc, 13, batchID);
    NSData *beginBody = [NSData dataWithBytes:enc.buf length:enc.len];
    fnv_pb_free(&enc);

    NSData *rsp = [self callClient:client method:@"Cloud.ClientBeginFileUpload#1" body:beginBody timeout:25.0 error:error];
    if (!rsp) return NO;

    BOOL encryptFile = NO;
    NSMutableArray<FNVCloudUploadBlock *> *blocks = [NSMutableArray array];
    FNVPBReader r;
    fnv_pb_reader_init(&r, rsp.bytes, rsp.length);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        if (f.field == 1 && f.wire_type == FNV_PB_WIRE_VARINT) {
            encryptFile = (f.varint != 0);
        } else if (f.field == 2 && f.wire_type == FNV_PB_WIRE_BYTES) {
            FNVCloudUploadBlock *blk = [FNVCloudUploadBlock new];
            blk.useHTTPS = YES;
            blk.httpMethod = 4; // PUT
            NSMutableArray<FNVCloudHTTPHeader *> *hdrs = [NSMutableArray array];
            FNVPBReader br;
            fnv_pb_reader_init(&br, f.bytes, f.bytes_len);
            FNVPBField bf;
            while (fnv_pb_next(&br, &bf)) {
                switch (bf.field) {
                case 1: if (bf.wire_type == FNV_PB_WIRE_BYTES) blk.urlHost = [[NSString alloc] initWithBytes:bf.bytes length:bf.bytes_len encoding:NSUTF8StringEncoding]; break;
                case 2: if (bf.wire_type == FNV_PB_WIRE_BYTES) blk.urlPath = [[NSString alloc] initWithBytes:bf.bytes length:bf.bytes_len encoding:NSUTF8StringEncoding]; break;
                case 3: if (bf.wire_type == FNV_PB_WIRE_VARINT) blk.useHTTPS = (bf.varint != 0); break;
                case 4: if (bf.wire_type == FNV_PB_WIRE_VARINT) blk.httpMethod = (int32_t)bf.varint; break;
                case 6: if (bf.wire_type == FNV_PB_WIRE_VARINT) blk.blockOffset = bf.varint; break;
                case 7: if (bf.wire_type == FNV_PB_WIRE_VARINT) blk.blockLength = (uint32_t)bf.varint; break;
                case 8: if (bf.wire_type == FNV_PB_WIRE_BYTES) blk.explicitBodyData = [NSData dataWithBytes:bf.bytes length:bf.bytes_len]; break;
                case 5:
                    if (bf.wire_type == FNV_PB_WIRE_BYTES) {
                        FNVCloudHTTPHeader *h = [FNVCloudHTTPHeader new];
                        FNVPBReader hr;
                        fnv_pb_reader_init(&hr, bf.bytes, bf.bytes_len);
                        FNVPBField hf;
                        while (fnv_pb_next(&hr, &hf)) {
                            if (hf.field == 1 && hf.wire_type == FNV_PB_WIRE_BYTES)
                                h.name = [[NSString alloc] initWithBytes:hf.bytes length:hf.bytes_len encoding:NSUTF8StringEncoding];
                            else if (hf.field == 2 && hf.wire_type == FNV_PB_WIRE_BYTES)
                                h.value = [[NSString alloc] initWithBytes:hf.bytes length:hf.bytes_len encoding:NSUTF8StringEncoding];
                        }
                        if (h.name.length) [hdrs addObject:h];
                    }
                    break;
                default:
                    break;
                }
            }
            blk.headers = hdrs;
            [blocks addObject:blk];
        }
    }

    BOOL transferOK = YES;
    NSError *transferErr = nil;
    if (encryptFile) {
        transferOK = NO;
        transferErr = CloudErr(30, @"Steam requested encrypted upload which is disabled");
    } else {
        for (FNVCloudUploadBlock *blk in blocks) {
            @autoreleasepool {
                NSData *blkBody = blk.explicitBodyData;
                if (!blkBody && blk.blockLength > 0) {
                    if (blk.blockOffset + blk.blockLength > raw.length) {
                        transferOK = NO;
                        transferErr = CloudErr(31, @"Upload block range out of bounds");
                        break;
                    }
                    blkBody = [raw subdataWithRange:NSMakeRange((NSUInteger)blk.blockOffset, (NSUInteger)blk.blockLength)];
                }
                NSError *httpErr = nil;
                if (![self httpRequestMethod:HTTPMethodName(blk.httpMethod)
                                        host:blk.urlHost
                                        path:blk.urlPath
                                       https:blk.useHTTPS
                                     headers:blk.headers
                                        body:blkBody
                                       error:&httpErr]) {
                    transferOK = NO;
                    transferErr = httpErr;
                    break;
                }
            }
        }
    }

    FNVPBEncoder commitEnc;
    fnv_pb_init(&commitEnc);
    fnv_pb_write_bool(&commitEnc, 1, transferOK ? true : false);
    fnv_pb_write_varint(&commitEnc, 2, kFNVSkyrim2011AppID);
    fnv_pb_write_bytes(&commitEnc, 3, sha1.bytes, sha1.length);
    fnv_pb_write_string(&commitEnc, 4, cloudPath.UTF8String);
    NSData *commitBody = [NSData dataWithBytes:commitEnc.buf length:commitEnc.len];
    fnv_pb_free(&commitEnc);

    NSError *commitErr = nil;
    [self callClient:client method:@"Cloud.ClientCommitFileUpload#1" body:commitBody timeout:20.0 error:&commitErr];

    if (!transferOK) {
        if (error) *error = transferErr;
        return NO;
    }
    if (commitErr) {
        if (error) *error = commitErr;
        return NO;
    }
    return YES;
}

#pragma mark - Sync Orchestration

- (void)syncNowWithCompletion:(void (^ _Nullable)(FNVSteamCloudSyncReport *))completion {
    FNVSteamAuthResult *auth = [FNVSteamAuthStore loadAuth];
    NSURL *localDir = self.localSavesDirectory;
    NSInteger syncLimit = FNVSettings.shared.steamCloudSyncCount;

    dispatch_async(self.queue, ^{
        @autoreleasepool {
            FNVSteamCloudSyncReport *report = [FNVSteamCloudSyncReport new];
            if (!auth || !localDir) {
                if (completion) dispatch_async(dispatch_get_main_queue(), ^{ completion(report); });
                return;
            }
            if (self.syncing) {
                if (completion) dispatch_async(dispatch_get_main_queue(), ^{ completion(report); });
                return;
            }
            self.syncing = YES;

            NSFileManager *fm = NSFileManager.defaultManager;
            [fm createDirectoryAtURL:localDir withIntermediateDirectories:YES attributes:nil error:NULL];
            if ([FNVSaveSync shared].localSavesDirectory) {
                [[FNVSaveSync shared] syncSynchronously];
            }

            FNVSteamClient *client = [FNVSteamClient new];
            dispatch_semaphore_t connSem = dispatch_semaphore_create(0);
            __block NSError *connErr = nil;
            [client connectWithAuth:auth completion:^(NSError *err) {
                connErr = err;
                dispatch_semaphore_signal(connSem);
            }];
            dispatch_semaphore_wait(connSem, DISPATCH_TIME_FOREVER);

            if (connErr) {
                report.error = connErr;
            } else {
                FNVPBEncoder clReq;
                fnv_pb_init(&clReq);
                fnv_pb_write_varint(&clReq, 1, kFNVSkyrim2011AppID);
                fnv_pb_write_varint(&clReq, 2, 0); // synced_change_number
                NSData *clReqData = [NSData dataWithBytes:clReq.buf length:clReq.len];
                fnv_pb_free(&clReq);

                NSError *stepErr = nil;
                NSData *clRsp = [self callClient:client method:@"Cloud.GetAppFileChangelist#1" body:clReqData timeout:25.0 error:&stepErr];
                if (!clRsp) {
                    report.error = stepErr;
                } else {
                    NSString *uploadPrefix = nil;
                    NSArray<FNVSteamCloudFile *> *remoteAll = FNVSteamCloudParseChangelistResponse(clRsp, &uploadPrefix);

                    NSMutableDictionary<NSString *, FNVSteamCloudFile *> *remoteByName = [NSMutableDictionary dictionary];
                    NSUInteger essTotal = 0;
                    for (FNVSteamCloudFile *f in remoteAll) {
                        if (f.persistState == 0 && IsEssFile(f.basename)) {
                            essTotal++;
                            NSString *k = f.basename.lowercaseString;
                            FNVSteamCloudFile *ex = remoteByName[k];
                            if (!ex || f.timestamp > ex.timestamp) remoteByName[k] = f;
                        }
                    }
                    report.remoteEssCount = essTotal;

                    NSArray<FNVSteamCloudFile *> *toConsider = FNVSteamCloudSelectFilesToDownload(remoteAll, syncLimit);
                    report.selectedCount = toConsider.count;

                    // Scan local saves before download & upload
                    NSArray<NSURL *> *localItems = [fm contentsOfDirectoryAtURL:localDir
                                                     includingPropertiesForKeys:@[NSURLContentModificationDateKey]
                                                                        options:NSDirectoryEnumerationSkipsSubdirectoryDescendants
                                                                          error:NULL];
                    NSMutableDictionary<NSString *, NSURL *> *localByName = [NSMutableDictionary dictionary];
                    for (NSURL *u in localItems) {
                        if (IsEssFile(u.lastPathComponent)) localByName[u.lastPathComponent.lowercaseString] = u;
                    }

                    // 1. Download missing / newer selected saves from Steam Cloud
                    NSData *encKeyCache = nil;
                    for (FNVSteamCloudFile *cf in toConsider) {
                        @autoreleasepool {
                            NSURL *localURL = localByName[cf.basename.lowercaseString];
                            if (localURL) {
                                NSData *lSHA = ComputeFileSHA1(localURL);
                                if (lSHA && cf.sha1 && [lSHA isEqualToData:cf.sha1]) continue;
                                NSDate *lDate = nil;
                                [localURL getResourceValue:&lDate forKey:NSURLContentModificationDateKey error:NULL];
                                uint64_t lTS = lDate ? (uint64_t)lDate.timeIntervalSince1970 : 0;
                                if (lTS > cf.timestamp + 2) continue; // local copy is newer -> upload instead
                            }
                            NSError *dlErr = nil;
                            if ([self downloadCloudFile:cf client:client localDirURL:localDir encKeyCache:&encKeyCache error:&dlErr]) {
                                report.downloadedCount++;
                                localByName[cf.basename.lowercaseString] = [localDir URLByAppendingPathComponent:cf.basename];
                            } else if (!report.error) {
                                report.error = dlErr;
                            }
                        }
                    }

                    // 2. Determine local saves needing upload (new locally or newer mtime + different SHA1)
                    NSMutableArray<NSDictionary *> *uploadPlan = [NSMutableArray array];
                    for (NSString *key in localByName) {
                        NSURL *localURL = localByName[key];
                        FNVSteamCloudFile *remote = remoteByName[key];
                        NSDate *lDate = nil;
                        [localURL getResourceValue:&lDate forKey:NSURLContentModificationDateKey error:NULL];
                        uint64_t lTS = lDate ? (uint64_t)lDate.timeIntervalSince1970 : 0;
                        BOOL shouldUpload = NO;
                        NSString *cloudPath = nil;
                        if (!remote || remote.persistState != 0) {
                            shouldUpload = YES;
                            cloudPath = FNVSteamCloudJoinPath(uploadPrefix, localURL.lastPathComponent);
                        } else {
                            NSData *lSHA = ComputeFileSHA1(localURL);
                            if (lSHA && (!remote.sha1 || ![lSHA isEqualToData:remote.sha1]) && lTS > remote.timestamp + 2) {
                                shouldUpload = YES;
                                cloudPath = remote.cloudPath;
                            }
                        }
                        if (shouldUpload && cloudPath.length) {
                            [uploadPlan addObject:@{@"url": localURL, @"cloudPath": cloudPath}];
                        }
                    }

                    if (uploadPlan.count > 0) {
                        FNVPBEncoder batchEnc;
                        fnv_pb_init(&batchEnc);
                        fnv_pb_write_varint(&batchEnc, 1, kFNVSkyrim2011AppID);
                        fnv_pb_write_string(&batchEnc, 2, "iPad");
                        for (NSDictionary *item in uploadPlan) {
                            fnv_pb_write_string(&batchEnc, 3, ((NSString *)item[@"cloudPath"]).UTF8String);
                        }
                        fnv_pb_write_varint(&batchEnc, 5, 1);
                        NSData *batchBody = [NSData dataWithBytes:batchEnc.buf length:batchEnc.len];
                        fnv_pb_free(&batchEnc);

                        NSError *batchErr = nil;
                        NSData *batchRsp = [self callClient:client method:@"Cloud.BeginAppUploadBatch#1" body:batchBody timeout:20.0 error:&batchErr];
                        uint64_t batchID = 0;
                        if (batchRsp) {
                            FNVPBReader br;
                            fnv_pb_reader_init(&br, batchRsp.bytes, batchRsp.length);
                            FNVPBField bf;
                            while (fnv_pb_next(&br, &bf)) {
                                if (bf.field == 1 && bf.wire_type == FNV_PB_WIRE_VARINT) batchID = bf.varint;
                            }
                        }
                        if (!batchRsp || batchID == 0) {
                            if (!report.error) report.error = batchErr ?: CloudErr(35, @"BeginAppUploadBatch failed");
                        } else {
                            BOOL allOK = YES;
                            for (NSDictionary *item in uploadPlan) {
                                @autoreleasepool {
                                    NSError *upErr = nil;
                                    if ([self uploadLocalFileURL:item[@"url"]
                                                       cloudPath:item[@"cloudPath"]
                                                         batchID:batchID
                                                          client:client
                                                           error:&upErr]) {
                                        report.uploadedCount++;
                                    } else {
                                        allOK = NO;
                                        if (!report.error) report.error = upErr;
                                    }
                                }
                            }
                            FNVPBEncoder doneEnc;
                            fnv_pb_init(&doneEnc);
                            fnv_pb_write_varint(&doneEnc, 1, kFNVSkyrim2011AppID);
                            fnv_pb_write_varint(&doneEnc, 2, batchID);
                            fnv_pb_write_varint(&doneEnc, 3, allOK ? 1 : 2);
                            NSData *doneBody = [NSData dataWithBytes:doneEnc.buf length:doneEnc.len];
                            fnv_pb_free(&doneEnc);
                            [self callClient:client method:@"Cloud.CompleteAppUploadBatchBlocking#1" body:doneBody timeout:20.0 error:NULL];
                        }
                    }
                }
            }

            [client disconnect];

            NSString *summary = report.error
                ? [NSString stringWithFormat:@"Issue: %@", report.error.localizedDescription]
                : [NSString stringWithFormat:@"%lu downloaded, %lu uploaded (%lu in cloud, %lu selected)",
                   (unsigned long)report.downloadedCount,
                   (unsigned long)report.uploadedCount,
                   (unsigned long)report.remoteEssCount,
                   (unsigned long)report.selectedCount];
            [[NSUserDefaults standardUserDefaults] setObject:summary forKey:kCloudLastSummaryKey];
            fprintf(stderr, "[steam-cloud] %s\n", summary.UTF8String);

            if ([FNVSaveSync shared].localSavesDirectory &&
                (report.downloadedCount > 0 || report.uploadedCount > 0)) {
                [[FNVSaveSync shared] syncSynchronously];
            }

            self.syncing = NO;
            if (completion) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(report);
                });
            }
        }
    });
}

- (void)syncWithBackgroundTask {
    if (!self.isSignedIn || !self.localSavesDirectory) return;
    __block UIBackgroundTaskIdentifier bgID = UIBackgroundTaskInvalid;
    UIApplication *app = UIApplication.sharedApplication;
    bgID = [app beginBackgroundTaskWithName:@"FNVSteamCloudSync" expirationHandler:^{
        if (bgID != UIBackgroundTaskInvalid) {
            [app endBackgroundTask:bgID];
            bgID = UIBackgroundTaskInvalid;
        }
    }];
    [self syncNowWithCompletion:^(FNVSteamCloudSyncReport *report) {
        (void)report;
        if (bgID != UIBackgroundTaskInvalid) {
            [app endBackgroundTask:bgID];
            bgID = UIBackgroundTaskInvalid;
        }
    }];
}

@end
