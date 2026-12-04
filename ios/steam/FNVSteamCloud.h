#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface FNVSteamCloudFile : NSObject
@property (nonatomic, copy) NSString *cloudPath;
@property (nonatomic, copy) NSString *basename;
@property (nonatomic, strong, nullable) NSData *sha1; // 20 bytes
@property (nonatomic) uint64_t timestamp;
@property (nonatomic) uint32_t rawFileSize;
@property (nonatomic) uint32_t persistState; // 0 = persisted, 1 = forgotten, 2 = deleted
@end

@interface FNVSteamCloudSyncReport : NSObject
@property (nonatomic) NSUInteger downloadedCount;
@property (nonatomic) NSUInteger uploadedCount;
@property (nonatomic) NSUInteger remoteEssCount;
@property (nonatomic) NSUInteger selectedCount;
@property (nonatomic, strong, nullable) NSError *error;
@end

// Joins a Steam Cloud path_prefixes entry and relative filename cleanly.
NSString *FNVSteamCloudJoinPath(NSString * _Nullable prefix, NSString *fileName);

// Selects persisted .ess files to download:
// - If `limit <= 0`: all persisted .ess files sorted newest first.
// - If `limit > 0`: up to 4 newest autosave/quicksave .ess files plus the `limit` newest
//   non-autosave .ess files, sorted newest first.
NSArray<FNVSteamCloudFile *> *FNVSteamCloudSelectFilesToDownload(NSArray<FNVSteamCloudFile *> *remoteFiles,
                                                                 NSInteger limit);

// Parses CCloud_GetAppFileChangelist_Response protobuf bytes and infers the upload prefix.
NSArray<FNVSteamCloudFile *> *FNVSteamCloudParseChangelistResponse(NSData *protoData,
                                                                   NSString * _Nullable * _Nullable outUploadPrefix);

@interface FNVSteamCloud : NSObject

+ (instancetype)shared;

@property (nonatomic, readonly, nullable) NSURL *localSavesDirectory;
@property (nonatomic, readonly) BOOL isSignedIn;
@property (nonatomic, readonly, nullable) NSString *signedInAccountName;
@property (nonatomic, readonly) NSString *lastSyncSummary;

- (void)configureWithGameRoot:(NSURL *)gameRoot;
- (void)syncNowWithCompletion:(void (^ _Nullable)(FNVSteamCloudSyncReport *report))completion;
- (void)syncWithBackgroundTask;
- (void)signOut;

@end

NS_ASSUME_NONNULL_END
