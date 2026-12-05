#pragma once
#import <UIKit/UIKit.h>
#import "FNVFomodParser.h"
#import "FNVModArchive.h"

NS_ASSUME_NONNULL_BEGIN

/// Dark Nordic-gold step-by-step FOMOD installer wizard modeled after Mod Organizer 2.
@interface FNVFomodWizardViewController : UIViewController

- (instancetype)initWithConfig:(FNVFomodConfig *)config
                    archiveURL:(NSURL *)archiveURL
                       entries:(NSArray<FNVModArchiveEntry *> *)entries
                    completion:(void (^)(NSDictionary<NSString *, NSString *> * _Nullable resolvedPathMap,
                                         NSString * _Nullable modName))completion;

@end

NS_ASSUME_NONNULL_END
