#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface FNVModArchiveEntry : NSObject
@property (nonatomic, copy) NSString *path;        // normalized '/' separators, no leading '/'
@property (nonatomic) uint64_t size;
@property (nonatomic) BOOL isDirectory;
@end

/// Universal mod archive reader & safe extractor powered by iOS system libarchive (.zip, .7z, .rar).
@interface FNVModArchive : NSObject

+ (nullable NSArray<FNVModArchiveEntry *> *)listEntriesAtURL:(NSURL *)archiveURL
                                                       error:(NSError **)error;

+ (nullable NSData *)readEntryNamed:(NSString *)entryPath
                   fromArchiveAtURL:(NSURL *)archiveURL
                           maxBytes:(NSUInteger)maxBytes
                              error:(NSError **)error;

/// Extracts entries for which `pathMapper(entry.path)` returns a non-empty Data-relative path.
/// If `pathMapper` is nil, extracts all regular files preserving normalized paths (and strips
/// leading unsafe segments). Enforces strict path traversal & symlink rejection.
+ (BOOL)extractArchiveAtURL:(NSURL *)archiveURL
                toDirectory:(NSURL *)destDir
                 pathMapper:(NSString * _Nullable (^ _Nullable)(NSString *archivePath))mapper
                   progress:(void (^ _Nullable)(NSUInteger doneFiles,
                                                NSUInteger totalFiles,
                                                uint64_t doneBytes,
                                                uint64_t totalBytes))progress
                      error:(NSError **)error;

/// Detects a Data-root prefix inside Nexus mod archives (e.g. "", "Data/", "ModName/Data/", or "ModName/").
+ (NSString *)detectSmartRootPrefixForEntries:(NSArray<FNVModArchiveEntry *> *)entries;

/// Helper that normalizes a raw archive path ('\' -> '/', collapses '//', strips leading './' or '/'),
/// or returns nil if unsafe (contains '..' segment or empty after stripping).
+ (nullable NSString *)normalizedSafeRelativePath:(NSString *)rawPath;

@end

NS_ASSUME_NONNULL_END
