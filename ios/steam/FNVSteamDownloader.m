#import "FNVSteamDownloader.h"
#import "FNVProtobuf.h"
#import "FNVSteamChunk.h"
#import "FNVSteamStubUnpacker.h"
#import <CommonCrypto/CommonDigest.h>
#import <UIKit/UIKit.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

static NSString *const kDownloaderErrorDomain = @"dev.fnvshim.steam.downloader";
static const uint64_t kDiskHeadroomBytes = 512ULL * 1024ULL * 1024ULL;
static const NSInteger kMaxConcurrentChunks = 4;

@implementation FNVSteamManifestChunk
@end

@implementation FNVSteamManifestFile
@end

@implementation FNVSteamDownloadProgress
@end

static NSError *DlErr(NSInteger code, NSString *msg) {
    return [NSError errorWithDomain:kDownloaderErrorDomain
                               code:code
                           userInfo:@{NSLocalizedDescriptionKey: msg ?: @"Download error"}];
}

static uint32_t ReadLE32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static NSString *HexLower(NSData *data) {
    const uint8_t *b = (const uint8_t *)data.bytes;
    NSMutableString *s = [NSMutableString stringWithCapacity:data.length * 2];
    for (NSUInteger i = 0; i < data.length; i++) [s appendFormat:@"%02x", b[i]];
    return s;
}

static NSString *SanitizeRelativePath(NSString *rawPath) {
    if (!rawPath.length) return nil;
    NSString *slash = [rawPath stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
    while ([slash hasPrefix:@"/"]) slash = [slash substringFromIndex:1];
    NSMutableArray<NSString *> *parts = [NSMutableArray array];
    for (NSString *comp in [slash componentsSeparatedByString:@"/"]) {
        if (!comp.length || [comp isEqualToString:@"."]) continue;
        if ([comp isEqualToString:@".."]) return nil;
        [parts addObject:comp];
    }
    return parts.count ? [parts componentsJoinedByString:@"/"] : nil;
}

static FNVSteamManifestChunk *ParseChunkProto(const uint8_t *bytes, size_t len) {
    FNVSteamManifestChunk *chunk = [FNVSteamManifestChunk new];
    FNVPBReader r;
    fnv_pb_reader_init(&r, bytes, len);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        switch (f.field) {
        case 1:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                chunk.sha1 = [NSData dataWithBytes:f.bytes length:f.bytes_len];
            }
            break;
        case 2:
            if (f.wire_type == FNV_PB_WIRE_FIXED32) {
                chunk.adler32 = f.fixed32;
                chunk.hasAdler32 = YES;
            } else if (f.wire_type == FNV_PB_WIRE_VARINT) {
                chunk.adler32 = (uint32_t)f.varint;
                chunk.hasAdler32 = YES;
            }
            break;
        case 3:
            if (f.wire_type == FNV_PB_WIRE_VARINT) chunk.offset = f.varint;
            break;
        case 4:
            if (f.wire_type == FNV_PB_WIRE_VARINT) chunk.originalSize = (uint32_t)f.varint;
            break;
        case 5:
            if (f.wire_type == FNV_PB_WIRE_VARINT) chunk.compressedSize = (uint32_t)f.varint;
            break;
        default:
            break;
        }
    }
    return chunk.sha1.length == CC_SHA1_DIGEST_LENGTH ? chunk : nil;
}

static FNVSteamManifestFile *ParseFileMappingProto(const uint8_t *bytes, size_t len) {
    FNVSteamManifestFile *mf = [FNVSteamManifestFile new];
    NSMutableArray<FNVSteamManifestChunk *> *chunks = [NSMutableArray array];
    NSString *linkTarget = nil;

    FNVPBReader r;
    fnv_pb_reader_init(&r, bytes, len);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        switch (f.field) {
        case 1:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                mf.relativePath = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            }
            break;
        case 2:
            if (f.wire_type == FNV_PB_WIRE_VARINT) mf.sizeBytes = f.varint;
            break;
        case 3:
            if (f.wire_type == FNV_PB_WIRE_VARINT) mf.flags = (uint32_t)f.varint;
            break;
        case 4:
            // sha_filename (20 bytes)
            break;
        case 5:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                mf.shaContent = [NSData dataWithBytes:f.bytes length:f.bytes_len];
            }
            break;
        case 6:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                FNVSteamManifestChunk *c = ParseChunkProto(f.bytes, f.bytes_len);
                if (c) [chunks addObject:c];
            }
            break;
        case 7:
            if (f.wire_type == FNV_PB_WIRE_BYTES) {
                linkTarget = [[NSString alloc] initWithBytes:f.bytes length:f.bytes_len encoding:NSUTF8StringEncoding];
            }
            break;
        default:
            break;
        }
    }
    mf.isDirectory = (mf.flags & 0x40u) != 0;
    mf.isSymlink = ((mf.flags & 0x200u) != 0) || (linkTarget.length > 0);
    mf.chunks = chunks;
    return mf;
}

NSArray<FNVSteamManifestFile *> *FNVSteamParseManifestData(NSData *rawData,
                                                           NSData *depotKey,
                                                           NSError **error) {
    if (!rawData.length) {
        if (error) *error = DlErr(1, @"Empty manifest data");
        return nil;
    }
    NSData *payload = rawData;
    const uint8_t *hdr = (const uint8_t *)rawData.bytes;
    if (rawData.length >= 4 && hdr[0] == 'P' && hdr[1] == 'K' && hdr[2] == 0x03 && hdr[3] == 0x04) {
        payload = FNVSteamDecompressPayload(rawData, 0, error);
        if (!payload) return nil;
    }

    const uint8_t *b = (const uint8_t *)payload.bytes;
    size_t len = payload.length;
    size_t pos = 0;

    NSData *payloadProto = nil;
    BOOL filenamesEncrypted = NO;

    while (pos + 4 <= len) {
        uint32_t magic = ReadLE32(b + pos);
        pos += 4;
        if (magic == 0x32C415ABu) break; // EOF magic
        if (pos + 4 > len) {
            if (error) *error = DlErr(2, @"Truncated manifest section header");
            return nil;
        }
        uint32_t blockLen = ReadLE32(b + pos);
        pos += 4;
        if ((size_t)blockLen > len - pos) {
            if (error) *error = DlErr(3, @"Truncated manifest section body");
            return nil;
        }
        const uint8_t *block = b + pos;
        pos += blockLen;

        if (magic == 0x71F617D0u) {
            payloadProto = [NSData dataWithBytes:block length:blockLen];
        } else if (magic == 0x1F4812BEu) {
            FNVPBReader r;
            fnv_pb_reader_init(&r, block, blockLen);
            FNVPBField f;
            while (fnv_pb_next(&r, &f)) {
                if (f.field == 4 && f.wire_type == FNV_PB_WIRE_VARINT) {
                    filenamesEncrypted = (f.varint != 0);
                }
            }
        }
    }

    if (!payloadProto) {
        if (error) *error = DlErr(4, @"Manifest payload block missing");
        return nil;
    }

    NSMutableArray<FNVSteamManifestFile *> *files = [NSMutableArray array];
    FNVPBReader r;
    fnv_pb_reader_init(&r, payloadProto.bytes, payloadProto.length);
    FNVPBField f;
    while (fnv_pb_next(&r, &f)) {
        if (f.field == 1 && f.wire_type == FNV_PB_WIRE_BYTES) {
            FNVSteamManifestFile *mf = ParseFileMappingProto(f.bytes, f.bytes_len);
            if (!mf.relativePath.length) continue;

            NSString *plainPath = mf.relativePath;
            if (filenamesEncrypted) {
                if (depotKey.length != 32) {
                    if (error) *error = DlErr(5, @"Missing depot key to decrypt manifest filenames");
                    return nil;
                }
                NSError *decErr = nil;
                plainPath = FNVSteamDecryptFilename(mf.relativePath, depotKey, &decErr);
                if (!plainPath) {
                    if (error) *error = decErr;
                    return nil;
                }
            }
            NSString *clean = SanitizeRelativePath(plainPath);
            if (!clean) {
                if (error) *error = DlErr(6, @"Unsafe relative path in manifest");
                return nil;
            }
            mf.relativePath = clean;
            [files addObject:mf];
        }
    }
    return files;
}

@interface FNVDownloadFileState : NSObject
@property (nonatomic, strong) FNVSteamDepotPlan *depot;
@property (nonatomic, strong) FNVSteamManifestFile *manifestFile;
@property (nonatomic, copy) NSString *destinationPath;
@property (nonatomic, copy) NSString *checkpointKey;
@property (nonatomic) NSInteger remainingChunks;
@property (nonatomic) BOOL failed;
@end

@implementation FNVDownloadFileState
@end

@interface FNVDownloadChunkWork : NSObject
@property (nonatomic, strong) FNVDownloadFileState *fileState;
@property (nonatomic, strong) FNVSteamManifestChunk *chunk;
@end

@implementation FNVDownloadChunkWork
@end

@interface FNVSteamDownloader ()
@property (nonatomic, strong) FNVSteamClient *client;
@property (nonatomic, strong) NSURL *gameRoot;
@property (nonatomic, strong) NSURLSession *cdnSession;
@property (nonatomic, strong) dispatch_queue_t workQueue;
@property (nonatomic, strong) NSLock *stateLock;
@property (atomic) BOOL cancelled;
@property (atomic) BOOL active;
@end

@implementation FNVSteamDownloader

- (instancetype)initWithSteamClient:(FNVSteamClient *)client gameRoot:(NSURL *)gameRoot {
    self = [super init];
    if (self) {
        _client = client;
        _gameRoot = gameRoot;
        NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.URLCache = nil;
        cfg.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        cfg.HTTPMaximumConnectionsPerHost = kMaxConcurrentChunks;
        cfg.timeoutIntervalForRequest = 30.0;
        cfg.timeoutIntervalForResource = 120.0;
        _cdnSession = [NSURLSession sessionWithConfiguration:cfg];
        _workQueue = dispatch_queue_create("com.fnv.steam.downloader", DISPATCH_QUEUE_SERIAL);
        _stateLock = [NSLock new];
    }
    return self;
}

- (void)dealloc {
    [_cdnSession invalidateAndCancel];
}

- (void)setIdleTimerDisabled:(BOOL)disabled {
    dispatch_async(dispatch_get_main_queue(), ^{
        UIApplication.sharedApplication.idleTimerDisabled = disabled;
    });
}

- (void)cancel {
    self.cancelled = YES;
    [self.cdnSession getAllTasksWithCompletionHandler:^(NSArray<__kindof NSURLSessionTask *> *tasks) {
        for (NSURLSessionTask *t in tasks) [t cancel];
    }];
}

#pragma mark - Synchronous HTTP helper on worker thread

- (NSData * _Nullable)fetchURLSync:(NSURL *)url error:(NSError **)error {
    if (self.cancelled) {
        if (error) *error = DlErr(99, @"Download cancelled");
        return nil;
    }
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    __block NSData *outData = nil;
    __block NSError *outErr = nil;

    NSURLSessionDataTask *task = [self.cdnSession dataTaskWithURL:url
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *err) {
            if (err) {
                outErr = err;
            } else {
                NSHTTPURLResponse *http = (NSHTTPURLResponse *)response;
                if (http.statusCode < 200 || http.statusCode >= 300) {
                    outErr = DlErr(http.statusCode,
                                   [NSString stringWithFormat:@"CDN HTTP %ld for %@", (long)http.statusCode, url.host]);
                } else {
                    outData = data;
                }
            }
            dispatch_semaphore_signal(sem);
        }];
    [task resume];
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    if (error) *error = outErr;
    return outData;
}

- (NSArray<NSString *> *)fetchCDNVHostsForCellID:(uint32_t)cellID {
    NSString *urlStr = [NSString stringWithFormat:
        @"https://api.steampowered.com/IContentServerDirectoryService/GetServersForSteamPipe/v1/?cell_id=%u", cellID];
    NSData *data = [self fetchURLSync:[NSURL URLWithString:urlStr] error:NULL];
    NSMutableArray<NSDictionary *> *candidates = [NSMutableArray array];
    if (data) {
        id root = [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
        id resp = [root isKindOfClass:NSDictionary.class] ? ((NSDictionary *)root)[@"response"] : nil;
        NSArray *servers = [resp isKindOfClass:NSDictionary.class] ? ((NSDictionary *)resp)[@"servers"] : nil;
        if ([servers isKindOfClass:NSArray.class]) {
            for (id item in servers) {
                if (![item isKindOfClass:NSDictionary.class]) continue;
                NSDictionary *d = (NSDictionary *)item;
                NSString *type = d[@"type"];
                NSString *https = d[@"https_support"];
                NSString *vhost = d[@"vhost"];
                if (![vhost isKindOfClass:NSString.class] || !vhost.length) continue;
                if ([https isKindOfClass:NSString.class] && [https isEqualToString:@"unavailable"]) continue;
                if ([d[@"use_as_proxy"] boolValue]) continue;
                NSArray *allowedApps = d[@"allowed_app_ids"];
                if ([allowedApps isKindOfClass:NSArray.class] && allowedApps.count > 0 &&
                    ![allowedApps containsObject:@(kFNVSkyrim2011AppID)]) {
                    continue;
                }
                if ([type isKindOfClass:NSString.class] &&
                    ([type isEqualToString:@"CDN"] || [type isEqualToString:@"SteamCache"])) {
                    [candidates addObject:d];
                }
            }
        }
    }
    [candidates sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) {
        double la = [a[@"weighted_load"] doubleValue] ?: [a[@"load"] doubleValue];
        double lb = [b[@"weighted_load"] doubleValue] ?: [b[@"load"] doubleValue];
        if (la < lb) return NSOrderedAscending;
        if (la > lb) return NSOrderedDescending;
        return NSOrderedSame;
    }];
    NSMutableArray<NSString *> *vhosts = [NSMutableArray array];
    for (NSDictionary *d in candidates) {
        NSString *v = d[@"vhost"];
        if (v.length && ![vhosts containsObject:v]) [vhosts addObject:v];
    }
    if (vhosts.count == 0) {
        [vhosts addObjectsFromArray:@[
            @"cache1-fra1.steamcontent.com",
            @"fastly.cdn.steampipe.steamcontent.com",
        ]];
    }
    return vhosts;
}

- (NSData * _Nullable)downloadFromCDNVHosts:(NSArray<NSString *> *)vhosts
                               startHostIdx:(NSUInteger)startIdx
                                   urlPath:(NSString *)urlPath
                                     error:(NSError **)error {
    NSError *lastErr = nil;
    NSUInteger count = vhosts.count;
    NSUInteger attempts = MIN(MAX(count * 2, (NSUInteger)4), (NSUInteger)8);
    for (NSUInteger a = 0; a < attempts; a++) {
        if (self.cancelled) {
            if (error) *error = DlErr(99, @"Download cancelled");
            return nil;
        }
        if (a > 0) {
            usleep(250000);
            if (self.cancelled) {
                if (error) *error = DlErr(99, @"Download cancelled");
                return nil;
            }
        }
        NSData *found = nil;
        NSError *attemptErr = nil;
        @autoreleasepool {
            NSString *host = vhosts[(startIdx + a) % count];
            NSURL *url = [NSURL URLWithString:[NSString stringWithFormat:@"https://%@%@", host, urlPath]];
            NSError *err = nil;
            NSData *data = [self fetchURLSync:url error:&err];
            if (data) {
                found = data;
            } else {
                attemptErr = err;
            }
        }
        if (found) return found;
        lastErr = attemptErr;
    }
    if (error) *error = lastErr ?: DlErr(20, @"All CDN attempts failed");
    return nil;
}

#pragma mark - Checkpoints & File Helpers

- (NSURL *)checkpointURL {
    return [self.gameRoot URLByAppendingPathComponent:@".steam_download_state.json"];
}

- (NSMutableDictionary<NSString *, NSDictionary *> *)loadCheckpoint {
    NSData *d = [NSData dataWithContentsOfURL:[self checkpointURL]];
    if (!d) return [NSMutableDictionary dictionary];
    id obj = [NSJSONSerialization JSONObjectWithData:d options:NSJSONReadingMutableContainers error:NULL];
    if ([obj isKindOfClass:NSDictionary.class]) {
        return [(NSDictionary *)obj mutableCopy];
    }
    return [NSMutableDictionary dictionary];
}

- (void)saveCheckpoint:(NSDictionary *)dict {
    NSData *d = [NSJSONSerialization dataWithJSONObject:dict options:0 error:NULL];
    if (d) [d writeToURL:[self checkpointURL] atomically:YES];
}

static BOOL VerifyFileSHA1(NSString *path, NSData *expectedSHA1) {
    if (expectedSHA1.length != CC_SHA1_DIGEST_LENGTH) return YES;
    NSInputStream *stream = [NSInputStream inputStreamWithFileAtPath:path];
    if (!stream) return NO;
    [stream open];
    CC_SHA1_CTX ctx;
    CC_SHA1_Init(&ctx);
    uint8_t buf[65536];
    NSInteger n = 0;
    while ((n = [stream read:buf maxLength:sizeof(buf)]) > 0) {
        CC_SHA1_Update(&ctx, buf, (CC_LONG)n);
    }
    [stream close];
    if (n < 0) return NO;
    uint8_t digest[CC_SHA1_DIGEST_LENGTH];
    CC_SHA1_Final(digest, &ctx);
    return memcmp(digest, expectedSHA1.bytes, CC_SHA1_DIGEST_LENGTH) == 0;
}

static BOOL PWriteAll(NSString *path, uint64_t offset, const void *bytes, size_t len, NSError **error) {
    int fd = open(path.fileSystemRepresentation, O_RDWR);
    if (fd < 0) {
        if (error) *error = DlErr(errno, [NSString stringWithFormat:@"open failed for %@ (%s)", path.lastPathComponent, strerror(errno)]);
        return NO;
    }
    const uint8_t *p = (const uint8_t *)bytes;
    size_t written = 0;
    while (written < len) {
        ssize_t w = pwrite(fd, p + written, len - written, (off_t)(offset + written));
        if (w < 0) {
            if (errno == EINTR) continue;
            int e = errno;
            close(fd);
            if (error) *error = DlErr(e, [NSString stringWithFormat:@"pwrite failed for %@ (%s)", path.lastPathComponent, strerror(e)]);
            return NO;
        }
        written += (size_t)w;
    }
    close(fd);
    return YES;
}

- (BOOL)checkDiskSpaceForRequiredBytes:(uint64_t)requiredBytes error:(NSError **)error {
    NSFileManager *fm = NSFileManager.defaultManager;
    [fm createDirectoryAtURL:self.gameRoot withIntermediateDirectories:YES attributes:nil error:NULL];
    NSDictionary *vals = [self.gameRoot resourceValuesForKeys:@[NSURLVolumeAvailableCapacityForImportantUsageKey,
                                                               NSURLVolumeAvailableCapacityKey] error:NULL];
    NSNumber *availNum = vals[NSURLVolumeAvailableCapacityForImportantUsageKey] ?: vals[NSURLVolumeAvailableCapacityKey];
    if (!availNum) return YES; // If volume cannot report capacity, proceed cleanly.
    uint64_t avail = availNum.unsignedLongLongValue;
    uint64_t needed = requiredBytes + kDiskHeadroomBytes;
    if (avail < needed) {
        double needGB = (double)needed / (1024.0 * 1024.0 * 1024.0);
        double availGB = (double)avail / (1024.0 * 1024.0 * 1024.0);
        if (error) {
            *error = DlErr(40, [NSString stringWithFormat:
                                @"Not enough free storage (need %.1f GB with headroom, %.1f GB available).",
                                needGB, availGB]);
        }
        return NO;
    }
    return YES;
}

#pragma mark - Main Download Orchestration

- (void)downloadDepots:(NSArray<FNVSteamDepotPlan *> *)depots
                cellID:(uint32_t)cellID
       progressHandler:(void (^)(FNVSteamDownloadProgress *))progressHandler
            completion:(void (^)(BOOL, NSError * _Nullable))completion {
    if (self.active) {
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(NO, DlErr(1, @"A download is already in progress"));
        });
        return;
    }
    if (depots.count == 0) {
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(NO, DlErr(2, @"No depots selected for download"));
        });
        return;
    }

    self.cancelled = NO;
    self.active = YES;
    [self setIdleTimerDisabled:YES];

    void (^emitProgress)(NSString *, NSString *, uint64_t, uint64_t, double, uint32_t, uint32_t) =
        ^(NSString *phase, NSString *file, uint64_t done, uint64_t total, double bps, uint32_t depotIdx, uint32_t totalDepots) {
            if (!progressHandler) return;
            FNVSteamDownloadProgress *p = [FNVSteamDownloadProgress new];
            p.phase = phase ?: @"";
            p.currentFile = file ?: @"";
            p.bytesDownloaded = done;
            p.totalBytes = total;
            p.bytesPerSecond = bps;
            p.currentDepotIndex = depotIdx;
            p.totalDepots = totalDepots;
            dispatch_async(dispatch_get_main_queue(), ^{ progressHandler(p); });
        };

    void (^finish)(BOOL, NSError *) = ^(BOOL ok, NSError *err) {
        if (!ok && err) {
            fprintf(stderr, "[steam] download failed: %s\n", err.localizedDescription.UTF8String);
        }
        self.active = NO;
        [self setIdleTimerDisabled:NO];
        [self.client disconnect];
        dispatch_async(dispatch_get_main_queue(), ^{ completion(ok, err); });
    };

    dispatch_async(self.workQueue, ^{
        NSFileManager *fm = NSFileManager.defaultManager;
        NSError *dirErr = nil;
        if (![fm createDirectoryAtURL:self.gameRoot withIntermediateDirectories:YES attributes:nil error:&dirErr]) {
            finish(NO, dirErr ?: DlErr(10, @"Could not create Skyrim directory"));
            return;
        }

        uint32_t totalDepots = (uint32_t)depots.count;
        emitProgress(@"Discovering CDN servers...", @"", 0, 0, 0, 0, totalDepots);
        NSArray<NSString *> *vhosts = [self fetchCDNVHostsForCellID:cellID];
        fprintf(stderr, "[steam] CDN servers=%lu for %u depot(s)\n", (unsigned long)vhosts.count, totalDepots);

        NSMutableDictionary<NSString *, NSDictionary *> *checkpoint = [self loadCheckpoint];
        NSMutableArray<NSArray<FNVSteamManifestFile *> *> *depotManifests = [NSMutableArray arrayWithCapacity:depots.count];

        uint64_t totalAllBytes = 0;
        uint64_t remainingAllBytes = 0;
        uint64_t completedInitialBytes = 0;

        for (NSUInteger dIdx = 0; dIdx < depots.count; dIdx++) {
            if (self.cancelled) {
                finish(NO, DlErr(99, @"Download cancelled"));
                return;
            }
            BOOL failed = NO;
            NSError *failErr = nil;
            @autoreleasepool {
                FNVSteamDepotPlan *depot = depots[dIdx];
                emitProgress(@"Fetching manifests",
                             [NSString stringWithFormat:@"Depot %u (%llu)", depot.depotID, depot.manifestID],
                             0, 0, 0, (uint32_t)(dIdx + 1), totalDepots);

                dispatch_semaphore_t codeSem = dispatch_semaphore_create(0);
                __block uint64_t reqCode = 0;
                __block NSError *codeErr = nil;
                [self.client requestManifestCodeForAppID:depot.appID
                                                 depotID:depot.depotID
                                              manifestID:depot.manifestID
                                                  branch:@"public"
                                              completion:^(uint64_t code, NSError *err) {
                    reqCode = code;
                    codeErr = err;
                    dispatch_semaphore_signal(codeSem);
                }];
                dispatch_semaphore_wait(codeSem, DISPATCH_TIME_FOREVER);
                if (codeErr || reqCode == 0) {
                    failed = YES;
                    failErr = codeErr ?: DlErr(11, @"Failed to obtain manifest request code");
                } else {
                    NSString *mPath = [NSString stringWithFormat:@"/depot/%u/manifest/%llu/5/%llu",
                                       depot.depotID, depot.manifestID, reqCode];
                    NSError *dlErr = nil;
                    NSData *rawManifest = [self downloadFromCDNVHosts:vhosts startHostIdx:dIdx urlPath:mPath error:&dlErr];
                    if (!rawManifest) {
                        failed = YES;
                        failErr = dlErr;
                    } else {
                        NSError *parseErr = nil;
                        NSArray<FNVSteamManifestFile *> *files = FNVSteamParseManifestData(rawManifest, depot.decryptionKey, &parseErr);
                        if (!files) {
                            failed = YES;
                            failErr = parseErr;
                        } else {
                            fprintf(stderr, "[steam] depot %u: parsed %lu manifest entry(ies)\n",
                                    depot.depotID, (unsigned long)files.count);
                            [depotManifests addObject:files];

                            for (FNVSteamManifestFile *mf in files) {
                                if (mf.isDirectory || mf.isSymlink) continue;
                                totalAllBytes += mf.sizeBytes;
                                NSString *cpKey = [NSString stringWithFormat:@"%u:%@", depot.depotID, mf.relativePath];
                                NSDictionary *entry = checkpoint[cpKey];
                                NSString *dest = [self.gameRoot.path stringByAppendingPathComponent:mf.relativePath];
                                NSDictionary *attrs = [fm attributesOfItemAtPath:dest error:NULL];
                                if (entry && attrs && [entry[@"size"] unsignedLongLongValue] == mf.sizeBytes &&
                                    [attrs[NSFileSize] unsignedLongLongValue] == mf.sizeBytes) {
                                    completedInitialBytes += mf.sizeBytes;
                                } else {
                                    remainingAllBytes += mf.sizeBytes;
                                }
                            }
                        }
                    }
                }
            }
            if (failed) {
                finish(NO, failErr);
                return;
            }
        }

        NSError *spaceErr = nil;
        if (![self checkDiskSpaceForRequiredBytes:remainingAllBytes error:&spaceErr]) {
            finish(NO, spaceErr);
            return;
        }
        fprintf(stderr, "[steam] starting download: total=%llu remaining=%llu bytes\n", totalAllBytes, remainingAllBytes);
        [self.client disconnect];

        __block uint64_t bytesDownloaded = completedInitialBytes;
        NSDate *startTime = [NSDate date];
        __block NSTimeInterval lastReportTime = 0;

        for (NSUInteger dIdx = 0; dIdx < depots.count; dIdx++) {
            if (self.cancelled) {
                finish(NO, DlErr(99, @"Download cancelled"));
                return;
            }
            FNVSteamDepotPlan *depot = depots[dIdx];
            NSArray<FNVSteamManifestFile *> *files = depotManifests[dIdx];
            uint32_t depotNum = (uint32_t)(dIdx + 1);

            NSMutableArray<FNVDownloadChunkWork *> *chunkQueue = [NSMutableArray array];
            BOOL setupFailed = NO;
            NSError *setupErr = nil;
            for (FNVSteamManifestFile *mf in files) {
                @autoreleasepool {
                    NSString *dest = [self.gameRoot.path stringByAppendingPathComponent:mf.relativePath];
                    if (mf.isDirectory) {
                        [fm createDirectoryAtPath:dest withIntermediateDirectories:YES attributes:nil error:NULL];
                        continue;
                    }
                    if (mf.isSymlink) continue;

                    NSString *cpKey = [NSString stringWithFormat:@"%u:%@", depot.depotID, mf.relativePath];
                    NSDictionary *entry = checkpoint[cpKey];
                    NSDictionary *attrs = [fm attributesOfItemAtPath:dest error:NULL];
                    if (entry && attrs && [entry[@"size"] unsignedLongLongValue] == mf.sizeBytes &&
                        [attrs[NSFileSize] unsignedLongLongValue] == mf.sizeBytes) {
                        continue;
                    }

                    NSString *parentDir = [dest stringByDeletingLastPathComponent];
                    [fm createDirectoryAtPath:parentDir withIntermediateDirectories:YES attributes:nil error:NULL];

                    int fd = open(dest.fileSystemRepresentation, O_CREAT | O_RDWR, 0644);
                    if (fd < 0) {
                        setupFailed = YES;
                        setupErr = DlErr(errno, [NSString stringWithFormat:@"Failed creating %@ (%s)", mf.relativePath, strerror(errno)]);
                        break;
                    }
                    if (ftruncate(fd, (off_t)mf.sizeBytes) != 0) {
                        int e = errno;
                        close(fd);
                        setupFailed = YES;
                        setupErr = DlErr(e, [NSString stringWithFormat:@"Failed sizing %@ (%s)", mf.relativePath, strerror(e)]);
                        break;
                    }
                    close(fd);

                    if (mf.chunks.count == 0) {
                        checkpoint[cpKey] = @{@"size": @(mf.sizeBytes), @"sha1": mf.shaContent ? HexLower(mf.shaContent) : @""};
                        continue;
                    }

                    FNVDownloadFileState *fs = [FNVDownloadFileState new];
                    fs.depot = depot;
                    fs.manifestFile = mf;
                    fs.destinationPath = dest;
                    fs.checkpointKey = cpKey;
                    fs.remainingChunks = (NSInteger)mf.chunks.count;
                    for (FNVSteamManifestChunk *c in mf.chunks) {
                        FNVDownloadChunkWork *w = [FNVDownloadChunkWork new];
                        w.fileState = fs;
                        w.chunk = c;
                        [chunkQueue addObject:w];
                    }
                }
            }
            if (setupFailed) {
                finish(NO, setupErr);
                return;
            }

            if (chunkQueue.count == 0) {
                fprintf(stderr, "[steam] depot %u complete\n", depot.depotID);
                continue;
            }

            __block NSError *fatalErr = nil;
            __block NSUInteger nextWorkIdx = 0;
            __block NSUInteger filesSinceCheckpoint = 0;
            dispatch_semaphore_t workersDone = dispatch_semaphore_create(0);
            NSInteger workerCount = MIN(kMaxConcurrentChunks, (NSInteger)chunkQueue.count);
            __block NSInteger activeWorkers = workerCount;

            for (NSInteger wIdx = 0; wIdx < workerCount; wIdx++) {
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                    while (true) {
                        if (self.cancelled) break;
                        BOOL shouldBreak = NO;
                        @autoreleasepool {
                            FNVDownloadChunkWork *work = nil;
                            [self.stateLock lock];
                            if (!fatalErr && nextWorkIdx < chunkQueue.count) {
                                work = chunkQueue[nextWorkIdx++];
                            }
                            [self.stateLock unlock];
                            if (!work) {
                                shouldBreak = YES;
                            } else {
                                FNVDownloadFileState *fs = work.fileState;
                                if (fs && !fs.failed) {
                                    NSString *chunkPath = [NSString stringWithFormat:@"/depot/%u/chunk/%@",
                                                           depot.depotID, HexLower(work.chunk.sha1)];
                                    NSError *cErr = nil;
                                    NSData *rawChunk = [self downloadFromCDNVHosts:vhosts
                                                                      startHostIdx:(NSUInteger)wIdx
                                                                           urlPath:chunkPath
                                                                             error:&cErr];
                                    if (!rawChunk) {
                                        [self.stateLock lock];
                                        if (!fatalErr) fatalErr = cErr;
                                        fs.failed = YES;
                                        [self.stateLock unlock];
                                        shouldBreak = YES;
                                    } else {
                                        NSData *plain = FNVSteamProcessChunk(rawChunk,
                                                                             depot.decryptionKey,
                                                                             work.chunk.originalSize,
                                                                             work.chunk.sha1,
                                                                             work.chunk.hasAdler32,
                                                                             work.chunk.adler32,
                                                                             &cErr);
                                        rawChunk = nil;
                                        if (!plain) {
                                            [self.stateLock lock];
                                            if (!fatalErr) fatalErr = cErr;
                                            fs.failed = YES;
                                            [self.stateLock unlock];
                                            shouldBreak = YES;
                                        } else if (!PWriteAll(fs.destinationPath, work.chunk.offset, plain.bytes, plain.length, &cErr)) {
                                            plain = nil;
                                            [self.stateLock lock];
                                            if (!fatalErr) fatalErr = cErr;
                                            fs.failed = YES;
                                            [self.stateLock unlock];
                                            shouldBreak = YES;
                                        } else {
                                            NSUInteger plainLen = plain.length;
                                            plain = nil;

                                            BOOL fileJustCompleted = NO;
                                            NSString *completedPath = nil;
                                            NSString *completedKey = nil;
                                            FNVSteamManifestFile *completedMF = nil;

                                            BOOL shouldEmitProgress = NO;
                                            uint64_t snapDone = 0;
                                            double snapBps = 0.0;
                                            NSString *snapFile = nil;

                                            [self.stateLock lock];
                                            bytesDownloaded += plainLen;
                                            fs.remainingChunks -= 1;
                                            if (fs.remainingChunks == 0 && !fs.failed) {
                                                fileJustCompleted = YES;
                                                completedPath = fs.destinationPath;
                                                completedKey = fs.checkpointKey;
                                                completedMF = fs.manifestFile;
                                            }
                                            NSTimeInterval now = -[startTime timeIntervalSinceNow];
                                            if (now - lastReportTime >= 0.25 || bytesDownloaded >= totalAllBytes) {
                                                lastReportTime = now;
                                                double elapsed = MAX(0.1, now);
                                                double sessionBytes = bytesDownloaded > completedInitialBytes
                                                    ? (double)(bytesDownloaded - completedInitialBytes) : 0.0;
                                                shouldEmitProgress = YES;
                                                snapDone = bytesDownloaded;
                                                snapBps = sessionBytes / elapsed;
                                                snapFile = fs.manifestFile.relativePath;
                                            }
                                            [self.stateLock unlock];

                                            if (shouldEmitProgress) {
                                                emitProgress(@"Downloading", snapFile,
                                                             snapDone, totalAllBytes, snapBps, depotNum, totalDepots);
                                            }

                                            if (fileJustCompleted && completedMF) {
                                                if (!VerifyFileSHA1(completedPath, completedMF.shaContent)) {
                                                    [self.stateLock lock];
                                                    if (!fatalErr) {
                                                        fatalErr = DlErr(30, [NSString stringWithFormat:@"File verification failed for %@",
                                                                              completedMF.relativePath]);
                                                    }
                                                    fs.failed = YES;
                                                    [self.stateLock unlock];
                                                    shouldBreak = YES;
                                                } else {
                                                    if (completedMF.sizeBytes >= 64ULL * 1024ULL * 1024ULL) {
                                                        fprintf(stderr, "[steam] file complete: %s (%llu bytes)\n",
                                                                completedMF.relativePath.UTF8String, completedMF.sizeBytes);
                                                    }
                                                    [self.stateLock lock];
                                                    checkpoint[completedKey] = @{
                                                        @"size": @(completedMF.sizeBytes),
                                                        @"sha1": completedMF.shaContent ? HexLower(completedMF.shaContent) : @"",
                                                    };
                                                    filesSinceCheckpoint++;
                                                    if (completedMF.sizeBytes >= 16ULL * 1024ULL * 1024ULL ||
                                                        filesSinceCheckpoint >= 20) {
                                                        filesSinceCheckpoint = 0;
                                                        [self saveCheckpoint:checkpoint];
                                                    }
                                                    [self.stateLock unlock];
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        if (shouldBreak) break;
                    }

                    [self.stateLock lock];
                    activeWorkers--;
                    BOOL allDone = (activeWorkers == 0);
                    [self.stateLock unlock];
                    if (allDone) dispatch_semaphore_signal(workersDone);
                });
            }

            dispatch_semaphore_wait(workersDone, DISPATCH_TIME_FOREVER);
            [self saveCheckpoint:checkpoint];

            if (self.cancelled) {
                finish(NO, DlErr(99, @"Download cancelled"));
                return;
            }
            if (fatalErr) {
                finish(NO, fatalErr);
                return;
            }
            fprintf(stderr, "[steam] depot %u complete\n", depot.depotID);
        }

        // Verify expected core files exist before unpacking
        emitProgress(@"Verifying", @"TESV.exe", totalAllBytes, totalAllBytes, 0, totalDepots, totalDepots);
        NSString *esmPath = [self.gameRoot URLByAppendingPathComponent:@"Data/Skyrim.esm"].path;
        NSString *exePath = [self.gameRoot URLByAppendingPathComponent:@"TESV.exe"].path;
        if (![fm fileExistsAtPath:esmPath] || ![fm fileExistsAtPath:exePath]) {
            finish(NO, DlErr(50, @"Download finished, but Data/Skyrim.esm or TESV.exe is missing."));
            return;
        }

        // Unpack SteamStub Variant 2.1 on TESV.exe if wrapped
        if (fnv_steamstub_has_bind_section(exePath.fileSystemRepresentation)) {
            emitProgress(@"Unpacking TESV.exe", @"TESV.exe", totalAllBytes, totalAllBytes, 0, totalDepots, totalDepots);
            NSString *backupPath = [self.gameRoot URLByAppendingPathComponent:@"TESV.exe.og"].path;
            if (![fm fileExistsAtPath:backupPath]) {
                [fm copyItemAtPath:exePath toPath:backupPath error:NULL];
            }
            NSString *unpackedPath = [self.gameRoot URLByAppendingPathComponent:@"TESV.exe.unpacked"].path;
            char errBuf[256] = {0};
            if (!fnv_steamstub_unpack_file(exePath.fileSystemRepresentation,
                                           unpackedPath.fileSystemRepresentation,
                                           errBuf, sizeof(errBuf))) {
                [fm removeItemAtPath:unpackedPath error:NULL];
                finish(NO, DlErr(51, [NSString stringWithFormat:@"Could not unpack TESV.exe (%s)", errBuf]));
                return;
            }
            if (rename(unpackedPath.fileSystemRepresentation, exePath.fileSystemRepresentation) != 0) {
                int e = errno;
                [fm removeItemAtPath:unpackedPath error:NULL];
                finish(NO, DlErr(e, @"Could not move unpacked TESV.exe into place"));
                return;
            }
            fprintf(stderr, "[steam] unpacked SteamStub on TESV.exe\n");
        }

        [fm removeItemAtURL:[self checkpointURL] error:NULL];
        fprintf(stderr, "[steam] download complete\n");
        emitProgress(@"Ready", @"", totalAllBytes, totalAllBytes, 0, totalDepots, totalDepots);
        finish(YES, nil);
    });
}

@end
