#pragma once
#import <Foundation/Foundation.h>
#import "FNVSteamClient.h"

NS_ASSUME_NONNULL_BEGIN

@interface FNVSteamManifestChunk : NSObject
@property (nonatomic, strong) NSData *sha1; // 20 bytes
@property (nonatomic) BOOL hasAdler32;
@property (nonatomic) uint32_t adler32;
@property (nonatomic) uint64_t offset;
@property (nonatomic) uint32_t originalSize;
@property (nonatomic) uint32_t compressedSize;
@end

@interface FNVSteamManifestFile : NSObject
@property (nonatomic, copy) NSString *relativePath;
@property (nonatomic) uint64_t sizeBytes;
@property (nonatomic) uint32_t flags;
@property (nonatomic, strong, nullable) NSData *shaContent; // 20 bytes
@property (nonatomic, copy) NSArray<FNVSteamManifestChunk *> *chunks;
@property (nonatomic) BOOL isDirectory;
@property (nonatomic) BOOL isSymlink;
@end

@interface FNVSteamDownloadProgress : NSObject
@property (nonatomic, copy) NSString *phase;
@property (nonatomic, copy) NSString *currentFile;
@property (nonatomic) uint64_t bytesDownloaded;
@property (nonatomic) uint64_t totalBytes;
@property (nonatomic) double bytesPerSecond;
@property (nonatomic) uint32_t currentDepotIndex;
@property (nonatomic) uint32_t totalDepots;
@end

// Parses a raw (or ZIP-wrapped) Steam depot manifest into file/chunk mappings.
// If metadata specifies encrypted filenames, `depotKey` (32 bytes) is used to decrypt them.
NSArray<FNVSteamManifestFile *> * _Nullable FNVSteamParseManifestData(NSData *rawData,
                                                                      NSData * _Nullable depotKey,
                                                                      NSError **error);

@interface FNVSteamDownloader : NSObject

- (instancetype)initWithSteamClient:(FNVSteamClient *)client gameRoot:(NSURL *)gameRoot;

- (void)downloadDepots:(NSArray<FNVSteamDepotPlan *> *)depots
                cellID:(uint32_t)cellID
       progressHandler:(void (^ _Nullable)(FNVSteamDownloadProgress *progress))progressHandler
            completion:(void (^)(BOOL success, NSError * _Nullable error))completion;

- (void)cancel;

@end

NS_ASSUME_NONNULL_END
