#import "FNVSaveSync.h"
#import <UIKit/UIKit.h>

static NSString *const kFNVSaveErrorDomain = @"dev.fnvshim.savesync";

@implementation FNVSaveSyncReport
@end

static BOOL IsSaveFilename(NSString *name) {
    if (!name.length || [name hasPrefix:@"."]) return NO;
    NSString *lower = name.lowercaseString;
    if ([lower hasSuffix:@".tmp"]) return NO;
    return [lower hasSuffix:@".ess"] || [lower hasSuffix:@".ess.bak"];
}

static BOOL IsEssFilename(NSString *name) {
    if (!name.length || [name hasPrefix:@"."]) return NO;
    return [name.lowercaseString hasSuffix:@".ess"];
}

static NSError *SaveSyncErr(NSInteger code, NSString *msg) {
    return [NSError errorWithDomain:kFNVSaveErrorDomain
                               code:code
                           userInfo:@{NSLocalizedDescriptionKey: msg ?: @"Save sync failed"}];
}

static NSDictionary<NSString *, NSDate *> *CollectSaveMtimes(NSURL *dir, NSFileManager *fm, NSError **error) {
    NSMutableDictionary<NSString *, NSDate *> *map = [NSMutableDictionary dictionary];
    NSArray<NSURL *> *items = [fm contentsOfDirectoryAtURL:dir
                                includingPropertiesForKeys:@[NSURLContentModificationDateKey, NSURLIsRegularFileKey]
                                                   options:NSDirectoryEnumerationSkipsSubdirectoryDescendants
                                                     error:error];
    if (!items) return nil;
    for (NSURL *url in items) {
        NSString *name = url.lastPathComponent;
        if (!IsSaveFilename(name)) continue;
        NSNumber *isReg = nil;
        [url getResourceValue:&isReg forKey:NSURLIsRegularFileKey error:NULL];
        if (isReg && !isReg.boolValue) continue;
        NSDate *mtime = nil;
        [url getResourceValue:&mtime forKey:NSURLContentModificationDateKey error:NULL];
        if (!mtime) {
            NSDictionary *attrs = [fm attributesOfItemAtPath:url.path error:NULL];
            mtime = attrs[NSFileModificationDate] ?: [NSDate dateWithTimeIntervalSince1970:0];
        }
        map[name] = mtime;
    }
    return map;
}

static BOOL AtomicCopyPreservingMtime(NSURL *src, NSURL *dst, NSDate *mtime, NSFileManager *fm, NSError **error) {
    NSURL *dstDir = [dst URLByDeletingLastPathComponent];
    NSString *tmpName = [NSString stringWithFormat:@".%@.tmp.%u",
                         dst.lastPathComponent, arc4random()];
    NSURL *tmpURL = [dstDir URLByAppendingPathComponent:tmpName];
    [fm removeItemAtURL:tmpURL error:NULL];

    if (![fm copyItemAtURL:src toURL:tmpURL error:error]) {
        [fm removeItemAtURL:tmpURL error:NULL];
        return NO;
    }
    if (mtime) {
        [fm setAttributes:@{NSFileModificationDate: mtime} ofItemAtPath:tmpURL.path error:NULL];
    }
    if ([fm fileExistsAtPath:dst.path]) {
        if (![fm replaceItemAtURL:dst
                    withItemAtURL:tmpURL
                   backupItemName:nil
                          options:NSFileManagerItemReplacementUsingNewMetadataOnly
                 resultingItemURL:nil
                            error:error]) {
            [fm removeItemAtURL:tmpURL error:NULL];
            return NO;
        }
    } else {
        if (![fm moveItemAtURL:tmpURL toURL:dst error:error]) {
            [fm removeItemAtURL:tmpURL error:NULL];
            return NO;
        }
    }
    if (mtime) {
        [fm setAttributes:@{NSFileModificationDate: mtime} ofItemAtPath:dst.path error:NULL];
    }
    return YES;
}

FNVSaveSyncReport *FNVSaveSyncDirectories(NSURL *localSavesDir, NSURL *externalDir) {
    FNVSaveSyncReport *report = [FNVSaveSyncReport new];
    if (!localSavesDir || !externalDir) {
        report.error = SaveSyncErr(1, @"Missing save directory URL");
        return report;
    }

    NSFileManager *fm = NSFileManager.defaultManager;
    NSError *err = nil;
    if (![fm createDirectoryAtURL:localSavesDir withIntermediateDirectories:YES attributes:nil error:&err]) {
        report.error = err ?: SaveSyncErr(2, @"Could not create local saves directory");
        return report;
    }
    if (![fm createDirectoryAtURL:externalDir withIntermediateDirectories:YES attributes:nil error:&err]) {
        report.error = err ?: SaveSyncErr(3, @"Could not create sibling saves directory");
        return report;
    }

    NSDictionary<NSString *, NSDate *> *localMap = CollectSaveMtimes(localSavesDir, fm, &err);
    if (!localMap) {
        report.error = err ?: SaveSyncErr(4, @"Could not read local saves directory");
        return report;
    }
    NSDictionary<NSString *, NSDate *> *extMap = CollectSaveMtimes(externalDir, fm, &err);
    if (!extMap) {
        report.error = err ?: SaveSyncErr(5, @"Could not read sibling saves directory");
        return report;
    }

    NSMutableSet<NSString *> *allNames = [NSMutableSet setWithArray:localMap.allKeys];
    [allNames addObjectsFromArray:extMap.allKeys];

    for (NSString *name in allNames) {
        @autoreleasepool {
            NSDate *lDate = localMap[name];
            NSDate *eDate = extMap[name];
            NSURL *lURL = [localSavesDir URLByAppendingPathComponent:name];
            NSURL *eURL = [externalDir URLByAppendingPathComponent:name];

            if (lDate && !eDate) {
                NSError *copyErr = nil;
                if (!AtomicCopyPreservingMtime(lURL, eURL, lDate, fm, &copyErr)) {
                    report.error = copyErr;
                    return report;
                }
                report.pushedCount++;
            } else if (!lDate && eDate) {
                NSError *copyErr = nil;
                if (!AtomicCopyPreservingMtime(eURL, lURL, eDate, fm, &copyErr)) {
                    report.error = copyErr;
                    return report;
                }
                report.pulledCount++;
            } else if (lDate && eDate) {
                NSTimeInterval diff = [lDate timeIntervalSinceDate:eDate];
                if (diff > 1.0) {
                    NSError *copyErr = nil;
                    if (!AtomicCopyPreservingMtime(lURL, eURL, lDate, fm, &copyErr)) {
                        report.error = copyErr;
                        return report;
                    }
                    report.pushedCount++;
                } else if (diff < -1.0) {
                    NSError *copyErr = nil;
                    if (!AtomicCopyPreservingMtime(eURL, lURL, eDate, fm, &copyErr)) {
                        report.error = copyErr;
                        return report;
                    }
                    report.pulledCount++;
                }
            }
        }
    }

    NSDictionary<NSString *, NSDate *> *finalLocal = CollectSaveMtimes(localSavesDir, fm, NULL);
    NSUInteger essCount = 0;
    for (NSString *name in finalLocal) {
        if (IsEssFilename(name)) essCount++;
    }
    report.totalLocalSaves = essCount;
    return report;
}

@interface FNVSaveSync ()
@property (nonatomic, strong, nullable) NSURL *localSavesDirectory;
@property (nonatomic, strong, nullable) NSURL *siblingSavesDirectory;
@property (nonatomic, strong) dispatch_queue_t syncQueue;
@property (nonatomic, strong, nullable) dispatch_source_t watchTimer;
@property (nonatomic, copy, nullable) NSString *lastWatchSignature;
@end

@implementation FNVSaveSync

+ (instancetype)shared {
    static FNVSaveSync *inst;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        inst = [FNVSaveSync new];
    });
    return inst;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _syncQueue = dispatch_queue_create("dev.fnvshim.savesync.queue", DISPATCH_QUEUE_SERIAL);
    }
    return self;
}

- (void)configureWithGameRoot:(NSURL *)gameRoot {
    if (!gameRoot) return;
    NSURL *saves = [[gameRoot URLByAppendingPathComponent:@"UserDocuments" isDirectory:YES]
                    URLByAppendingPathComponent:@"My Games/Skyrim/Saves" isDirectory:YES];
    NSURL *sibling = [[gameRoot URLByDeletingLastPathComponent]
                      URLByAppendingPathComponent:@"Saves" isDirectory:YES];
    NSFileManager *fm = NSFileManager.defaultManager;
    [fm createDirectoryAtURL:saves withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtURL:sibling withIntermediateDirectories:YES attributes:nil error:NULL];
    self.localSavesDirectory = saves;
    self.siblingSavesDirectory = sibling;
}

- (FNVSaveSyncReport *)runSyncOnQueue {
    @autoreleasepool {
        NSURL *localDir = self.localSavesDirectory;
        NSURL *siblingDir = self.siblingSavesDirectory;
        if (!localDir || !siblingDir) {
            FNVSaveSyncReport *r = [FNVSaveSyncReport new];
            r.error = SaveSyncErr(1, @"Save directories not configured");
            return r;
        }
        FNVSaveSyncReport *report = FNVSaveSyncDirectories(localDir, siblingDir);
        if (report.pulledCount > 0 || report.pushedCount > 0 || report.error != nil) {
            fprintf(stderr, "[saves] sync: pulled=%lu pushed=%lu total=%lu err=%s\n",
                    (unsigned long)report.pulledCount,
                    (unsigned long)report.pushedCount,
                    (unsigned long)report.totalLocalSaves,
                    report.error ? report.error.localizedDescription.UTF8String : "none");
        }
        return report;
    }
}

- (FNVSaveSyncReport *)syncSynchronously {
    __block FNVSaveSyncReport *report = nil;
    dispatch_sync(self.syncQueue, ^{
        report = [self runSyncOnQueue];
    });
    return report;
}

- (void)syncNowWithCompletion:(void (^ _Nullable)(FNVSaveSyncReport *))completion {
    dispatch_async(self.syncQueue, ^{
        FNVSaveSyncReport *report = [self runSyncOnQueue];
        if (completion) {
            dispatch_async(dispatch_get_main_queue(), ^{
                completion(report);
            });
        }
    });
}

- (void)syncWithBackgroundTask {
    if (!self.localSavesDirectory || !self.siblingSavesDirectory) return;
    __block UIBackgroundTaskIdentifier bgID = UIBackgroundTaskInvalid;
    UIApplication *app = UIApplication.sharedApplication;
    bgID = [app beginBackgroundTaskWithName:@"FNVSaveSync" expirationHandler:^{
        if (bgID != UIBackgroundTaskInvalid) {
            [app endBackgroundTask:bgID];
            bgID = UIBackgroundTaskInvalid;
        }
    }];
    [self syncNowWithCompletion:^(FNVSaveSyncReport *report) {
        (void)report;
        if (bgID != UIBackgroundTaskInvalid) {
            [app endBackgroundTask:bgID];
            bgID = UIBackgroundTaskInvalid;
        }
    }];
}

- (NSString *)computeLocalSignature {
    NSURL *dir = self.localSavesDirectory;
    if (!dir) return @"";
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray<NSURL *> *items = [fm contentsOfDirectoryAtURL:dir
                                includingPropertiesForKeys:@[NSURLContentModificationDateKey, NSURLFileSizeKey]
                                                   options:NSDirectoryEnumerationSkipsSubdirectoryDescendants
                                                     error:NULL];
    NSMutableArray<NSURL *> *saves = [NSMutableArray array];
    for (NSURL *u in items) {
        if (IsEssFilename(u.lastPathComponent)) [saves addObject:u];
    }
    [saves sortUsingComparator:^NSComparisonResult(NSURL *a, NSURL *b) {
        return [a.lastPathComponent compare:b.lastPathComponent];
    }];
    NSMutableString *sig = [NSMutableString string];
    for (NSURL *u in saves) {
        NSDate *mtime = nil;
        NSNumber *fsize = nil;
        [u getResourceValue:&mtime forKey:NSURLContentModificationDateKey error:NULL];
        [u getResourceValue:&fsize forKey:NSURLFileSizeKey error:NULL];
        [sig appendFormat:@"%@:%.0f:%llu;", u.lastPathComponent,
         mtime ? mtime.timeIntervalSince1970 : 0.0,
         fsize ? fsize.unsignedLongLongValue : 0ULL];
    }
    return sig;
}

- (void)startWatchingLocalSaves {
    if (self.watchTimer) return;
    self.lastWatchSignature = [self computeLocalSignature];
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, self.syncQueue);
    dispatch_source_set_timer(timer,
                              dispatch_time(DISPATCH_TIME_NOW, (int64_t)(15 * NSEC_PER_SEC)),
                              (uint64_t)(15 * NSEC_PER_SEC),
                              (uint64_t)(2 * NSEC_PER_SEC));
    __weak typeof(self) weakSelf = self;
    dispatch_source_set_event_handler(timer, ^{
        __strong typeof(weakSelf) s = weakSelf;
        if (!s) return;
        NSString *cur = [s computeLocalSignature];
        if (![cur isEqualToString:s.lastWatchSignature ?: @""]) {
            s.lastWatchSignature = cur;
            [s runSyncOnQueue];
        }
    });
    self.watchTimer = timer;
    dispatch_resume(timer);
}

- (void)stopWatchingLocalSaves {
    if (self.watchTimer) {
        dispatch_source_cancel(self.watchTimer);
        self.watchTimer = nil;
    }
}

@end
