#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface FNVSaveSyncReport : NSObject
@property (nonatomic) NSUInteger pulledCount;
@property (nonatomic) NSUInteger pushedCount;
@property (nonatomic) NSUInteger totalLocalSaves;
@property (nonatomic, strong, nullable) NSError *error;
@end

// Additive bidirectional sync of .ess / .ess.bak save files between localSavesDir
// and externalDir (newest mtime wins; never deletes saves from either folder).
FNVSaveSyncReport *FNVSaveSyncDirectories(NSURL *localSavesDir, NSURL *externalDir);

@interface FNVSaveSync : NSObject

+ (instancetype)shared;

@property (nonatomic, readonly, nullable) NSURL *localSavesDirectory;
@property (nonatomic, readonly, nullable) NSURL *siblingSavesDirectory;

- (void)configureWithGameRoot:(NSURL *)gameRoot;
- (FNVSaveSyncReport *)syncSynchronously;
- (void)syncNowWithCompletion:(void (^ _Nullable)(FNVSaveSyncReport *report))completion;
- (void)syncWithBackgroundTask;

- (void)startWatchingLocalSaves;
- (void)stopWatchingLocalSaves;

@end

NS_ASSUME_NONNULL_END
