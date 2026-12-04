#import "FNVSaveSync.h"
#import <UIKit/UIKit.h>

static NSString *const kFNVSaveBookmarkKey = @"fnv.saveSync.bookmark";
static NSString *const kFNVSaveFolderNameKey = @"fnv.saveSync.folderName";
static NSString *const kFNVSaveLastDateKey = @"fnv.saveSync.lastDate";
static NSString *const kFNVSaveLastSummaryKey = @"fnv.saveSync.lastSummary";
static NSString *const kFNVSaveErrorDomain = @"dev.fnvshim.savesync";

@implementation FNVSaveSyncReport
@end

static BOOL IsSaveFilename(NSString *name) {
    if (!name.length || [name hasPrefix:@"."]) return NO;
    NSString *lower = name.lowercaseString;
    if ([lower hasSuffix:@".tmp"] || [lower hasSuffix:@".icloud"]) return NO;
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
                                includingPropertiesForKeys:@[NSURLContentModificationDateKey,
                                                             NSURLIsRegularFileKey,
                                                             NSURLIsUbiquitousItemKey,
                                                             NSURLUbiquitousItemDownloadingStatusKey]
                                                   options:NSDirectoryEnumerationSkipsSubdirectoryDescendants
                                                     error:error];
    if (!items) return nil;
    for (NSURL *url in items) {
        NSString *name = url.lastPathComponent;
        if ([name.lowercaseString hasSuffix:@".icloud"] &&
            ([name.lowercaseString containsString:@".ess"])) {
            [fm startDownloadingUbiquitousItemAtURL:url error:NULL];
            continue;
        }
        if (!IsSaveFilename(name)) continue;
        NSNumber *isReg = nil;
        [url getResourceValue:&isReg forKey:NSURLIsRegularFileKey error:NULL];
        if (isReg && !isReg.boolValue) continue;
        NSNumber *isUbiq = nil;
        [url getResourceValue:&isUbiq forKey:NSURLIsUbiquitousItemKey error:NULL];
        if (isUbiq.boolValue) {
            NSString *dlStatus = nil;
            [url getResourceValue:&dlStatus forKey:NSURLUbiquitousItemDownloadingStatusKey error:NULL];
            if (dlStatus && [dlStatus isEqualToString:NSURLUbiquitousItemDownloadingStatusNotDownloaded]) {
                [fm startDownloadingUbiquitousItemAtURL:url error:NULL];
                continue;
            }
        }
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
        report.error = err ?: SaveSyncErr(3, @"Could not create external saves directory");
        return report;
    }

    NSDictionary<NSString *, NSDate *> *localMap = CollectSaveMtimes(localSavesDir, fm, &err);
    if (!localMap) {
        report.error = err ?: SaveSyncErr(4, @"Could not read local saves directory");
        return report;
    }
    NSDictionary<NSString *, NSDate *> *extMap = CollectSaveMtimes(externalDir, fm, &err);
    if (!extMap) {
        report.error = err ?: SaveSyncErr(5, @"Could not read external saves directory");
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
    [NSFileManager.defaultManager createDirectoryAtURL:saves withIntermediateDirectories:YES attributes:nil error:NULL];
    self.localSavesDirectory = saves;
}

- (BOOL)hasLinkedExternalFolder {
    return [[NSUserDefaults standardUserDefaults] dataForKey:kFNVSaveBookmarkKey].length > 0;
}

- (NSString * _Nullable)linkedFolderName {
    return [[NSUserDefaults standardUserDefaults] stringForKey:kFNVSaveFolderNameKey];
}

- (NSDate * _Nullable)lastSyncDate {
    return [[NSUserDefaults standardUserDefaults] objectForKey:kFNVSaveLastDateKey];
}

- (NSString *)lastSyncSummary {
    NSString *s = [[NSUserDefaults standardUserDefaults] stringForKey:kFNVSaveLastSummaryKey];
    return s.length ? s : @"Not synced yet";
}

- (NSArray<NSURL *> *)localSaveFiles {
    NSURL *dir = self.localSavesDirectory;
    if (!dir) return @[];
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray<NSURL *> *items = [fm contentsOfDirectoryAtURL:dir
                                includingPropertiesForKeys:@[NSURLContentModificationDateKey]
                                                   options:NSDirectoryEnumerationSkipsSubdirectoryDescendants
                                                     error:NULL];
    NSMutableArray<NSURL *> *saves = [NSMutableArray array];
    for (NSURL *u in items) {
        if (IsEssFilename(u.lastPathComponent)) [saves addObject:u];
    }
    [saves sortUsingComparator:^NSComparisonResult(NSURL *a, NSURL *b) {
        NSDate *da = nil, *db = nil;
        [a getResourceValue:&da forKey:NSURLContentModificationDateKey error:NULL];
        [b getResourceValue:&db forKey:NSURLContentModificationDateKey error:NULL];
        if (da && db) return [db compare:da];
        return [b.lastPathComponent localizedCaseInsensitiveCompare:a.lastPathComponent];
    }];
    return saves;
}

- (BOOL)linkExternalFolderURL:(NSURL *)folderURL error:(NSError **)error {
    if (!folderURL) {
        if (error) *error = SaveSyncErr(10, @"No folder selected");
        return NO;
    }
    BOOL accessed = [folderURL startAccessingSecurityScopedResource];
    NSError *bmErr = nil;
    NSData *bookmark = [folderURL bookmarkDataWithOptions:0
                           includingResourceValuesForKeys:nil
                                            relativeToURL:nil
                                                    error:&bmErr];
    if (accessed) [folderURL stopAccessingSecurityScopedResource];
    if (!bookmark) {
        if (error) *error = bmErr ?: SaveSyncErr(11, @"Could not save access to the selected folder");
        return NO;
    }
    NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
    [ud setObject:bookmark forKey:kFNVSaveBookmarkKey];
    [ud setObject:(folderURL.lastPathComponent ?: @"External Folder") forKey:kFNVSaveFolderNameKey];
    [ud removeObjectForKey:kFNVSaveLastSummaryKey];
    [ud synchronize];
    return YES;
}

- (void)unlinkExternalFolder {
    NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
    [ud removeObjectForKey:kFNVSaveBookmarkKey];
    [ud removeObjectForKey:kFNVSaveFolderNameKey];
    [ud removeObjectForKey:kFNVSaveLastDateKey];
    [ud removeObjectForKey:kFNVSaveLastSummaryKey];
    [ud synchronize];
}

- (void)syncNowWithCompletion:(void (^ _Nullable)(FNVSaveSyncReport *))completion {
    NSURL *localDir = self.localSavesDirectory;
    NSData *bookmark = [[NSUserDefaults standardUserDefaults] dataForKey:kFNVSaveBookmarkKey];
    dispatch_async(self.syncQueue, ^{
        @autoreleasepool {
            FNVSaveSyncReport *report = nil;
            if (!localDir || !bookmark.length) {
                report = [FNVSaveSyncReport new];
                report.totalLocalSaves = self.localSaveFiles.count;
            } else {
                BOOL stale = NO;
                NSError *resErr = nil;
                NSURL *extURL = [NSURL URLByResolvingBookmarkData:bookmark
                                                         options:0
                                                   relativeToURL:nil
                                             bookmarkDataIsStale:&stale
                                                           error:&resErr];
                if (!extURL) {
                    report = [FNVSaveSyncReport new];
                    report.totalLocalSaves = self.localSaveFiles.count;
                    report.error = resErr ?: SaveSyncErr(12, @"External save folder is unavailable");
                } else {
                    BOOL accessed = [extURL startAccessingSecurityScopedResource];
                    if (stale) {
                        NSData *refreshed = [extURL bookmarkDataWithOptions:0
                                             includingResourceValuesForKeys:nil
                                                              relativeToURL:nil
                                                                      error:NULL];
                        if (refreshed) {
                            [[NSUserDefaults standardUserDefaults] setObject:refreshed forKey:kFNVSaveBookmarkKey];
                        }
                    }

                    NSFileCoordinator *coord = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
                    __block FNVSaveSyncReport *innerReport = nil;
                    NSError *coordErr = nil;
                    [coord coordinateWritingItemAtURL:extURL
                                              options:NSFileCoordinatorWritingForMerging
                                                error:&coordErr
                                           byAccessor:^(NSURL *newURL) {
                        innerReport = FNVSaveSyncDirectories(localDir, newURL);
                    }];
                    if (accessed) [extURL stopAccessingSecurityScopedResource];

                    if (!innerReport) {
                        report = [FNVSaveSyncReport new];
                        report.totalLocalSaves = self.localSaveFiles.count;
                        report.error = coordErr ?: SaveSyncErr(13, @"Could not access external folder");
                    } else {
                        report = innerReport;
                    }
                }

                NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
                [ud setObject:[NSDate date] forKey:kFNVSaveLastDateKey];
                NSString *summary = report.error
                    ? [NSString stringWithFormat:@"Sync issue: %@", report.error.localizedDescription]
                    : [NSString stringWithFormat:@"Synced · %lu restored, %lu backed up (%lu total)",
                       (unsigned long)report.pulledCount,
                       (unsigned long)report.pushedCount,
                       (unsigned long)report.totalLocalSaves];
                [ud setObject:summary forKey:kFNVSaveLastSummaryKey];
                fprintf(stderr, "[saves] sync: pulled=%lu pushed=%lu total=%lu err=%s\n",
                        (unsigned long)report.pulledCount,
                        (unsigned long)report.pushedCount,
                        (unsigned long)report.totalLocalSaves,
                        report.error ? report.error.localizedDescription.UTF8String : "none");
            }

            if (completion) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    completion(report);
                });
            }
        }
    });
}

- (void)syncWithBackgroundTask {
    if (!self.hasLinkedExternalFolder || !self.localSavesDirectory) return;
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
    NSArray<NSURL *> *files = [self localSaveFiles];
    NSMutableString *sig = [NSMutableString string];
    for (NSURL *u in files) {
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
        if (!s || !s.hasLinkedExternalFolder) return;
        NSString *cur = [s computeLocalSignature];
        if (![cur isEqualToString:s.lastWatchSignature ?: @""]) {
            s.lastWatchSignature = cur;
            [s syncNowWithCompletion:nil];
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

- (NSUInteger)importSaveURLs:(NSArray<NSURL *> *)urls error:(NSError **)error {
    NSURL *localDir = self.localSavesDirectory;
    if (!localDir) {
        if (error) *error = SaveSyncErr(20, @"Local saves directory is not configured");
        return 0;
    }
    NSFileManager *fm = NSFileManager.defaultManager;
    NSError *dirErr = nil;
    if (![fm createDirectoryAtURL:localDir withIntermediateDirectories:YES attributes:nil error:&dirErr]) {
        if (error) *error = dirErr;
        return 0;
    }

    NSUInteger imported = 0;
    for (NSURL *src in urls) {
        BOOL accessed = [src startAccessingSecurityScopedResource];
        NSString *name = src.lastPathComponent;
        if (IsSaveFilename(name)) {
            NSDate *mtime = nil;
            [src getResourceValue:&mtime forKey:NSURLContentModificationDateKey error:NULL];
            NSURL *dst = [localDir URLByAppendingPathComponent:name];
            NSError *copyErr = nil;
            if (AtomicCopyPreservingMtime(src, dst, mtime, fm, &copyErr)) {
                imported++;
            } else if (error && !*error) {
                *error = copyErr;
            }
        }
        if (accessed) [src stopAccessingSecurityScopedResource];
    }

    if (imported > 0 && self.hasLinkedExternalFolder) {
        [self syncNowWithCompletion:nil];
    }
    return imported;
}

@end
