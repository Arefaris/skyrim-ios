#pragma once
#import <Foundation/Foundation.h>
#import "FNVModArchive.h"

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, FNVFomodGroupType) {
    FNVFomodGroupSelectExactlyOne = 0,
    FNVFomodGroupSelectAtMostOne,
    FNVFomodGroupSelectAny,
    FNVFomodGroupSelectAtLeastOne,
    FNVFomodGroupSelectAll,
};

@interface FNVFomodFileSpec : NSObject
@property (nonatomic, copy) NSString *source;
@property (nonatomic, copy) NSString *destination;
@property (nonatomic) BOOL isFolder;
@property (nonatomic) NSInteger priority;
@end

@interface FNVFomodFlagDep : NSObject
@property (nonatomic, copy) NSString *flagName;
@property (nonatomic, copy) NSString *value;
@end

@interface FNVFomodPlugin : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic, copy) NSString *descriptionText;
@property (nonatomic, copy, nullable) NSString *imagePath;
@property (nonatomic, copy) NSArray<FNVFomodFileSpec *> *files;
@property (nonatomic, copy) NSDictionary<NSString *, NSString *> *conditionFlags;
@property (nonatomic) BOOL isRecommended;
@property (nonatomic) BOOL isRequired;
@end

@interface FNVFomodGroup : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic) FNVFomodGroupType type;
@property (nonatomic, copy) NSArray<FNVFomodPlugin *> *plugins;
@end

@interface FNVFomodStep : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic, copy) NSArray<FNVFomodFlagDep *> *visibleDeps;
@property (nonatomic) BOOL visibleOperatorAnd;
@property (nonatomic, copy) NSArray<FNVFomodGroup *> *groups;
- (BOOL)isVisibleForFlags:(NSDictionary<NSString *, NSString *> *)flags;
@end

@interface FNVFomodConditionalPattern : NSObject
@property (nonatomic, copy) NSArray<FNVFomodFlagDep *> *deps;
@property (nonatomic) BOOL operatorAnd;
@property (nonatomic, copy) NSArray<FNVFomodFileSpec *> *files;
- (BOOL)matchesFlags:(NSDictionary<NSString *, NSString *> *)flags;
@end

@interface FNVFomodConfig : NSObject
@property (nonatomic, copy) NSString *moduleName;
@property (nonatomic, copy, nullable) NSString *moduleImagePath;
@property (nonatomic, copy) NSString *fomodRootPrefix; // e.g. "" or "Wrapper/"
@property (nonatomic, copy) NSArray<FNVFomodFileSpec *> *requiredInstallFiles;
@property (nonatomic, copy) NSArray<FNVFomodStep *> *steps;
@property (nonatomic, copy) NSArray<FNVFomodConditionalPattern *> *conditionalPatterns;

+ (nullable NSString *)findModuleConfigEntryInEntries:(NSArray<FNVModArchiveEntry *> *)entries
                                        outRootPrefix:(NSString * _Nullable * _Nullable)outRootPrefix;

+ (nullable FNVFomodConfig *)parseModuleConfigXML:(NSData *)xmlData
                                       rootPrefix:(NSString *)rootPrefix
                                            error:(NSError **)error;

- (NSArray<FNVFomodStep *> *)visibleStepsForFlags:(NSDictionary<NSString *, NSString *> *)flags;

/// Returns map: lowercase normalized archive entry path -> Data-relative destination path.
- (NSDictionary<NSString *, NSString *> *)resolveArchivePathMapForSelectedPlugins:(NSArray<FNVFomodPlugin *> *)selected
                                                                          entries:(NSArray<FNVModArchiveEntry *> *)entries;

/// Helper resolving a FOMOD relative image path inside an archive.
- (nullable NSString *)resolveArchiveImagePath:(nullable NSString *)imagePath
                                       entries:(NSArray<FNVModArchiveEntry *> *)entries;

@end

NS_ASSUME_NONNULL_END
