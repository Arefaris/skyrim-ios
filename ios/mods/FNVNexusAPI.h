#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface FNVNexusNXMLink : NSObject
@property (nonatomic, copy) NSString *gameDomain;
@property (nonatomic) NSInteger modID;
@property (nonatomic) NSInteger fileID;
@property (nonatomic, copy, nullable) NSString *key;
@property (nonatomic, copy, nullable) NSString *expires;
@property (nonatomic, copy, nullable) NSString *userID;
@end

@interface FNVNexusModInfo : NSObject
@property (nonatomic) NSInteger modID;
@property (nonatomic, copy) NSString *name;
@property (nonatomic, copy) NSString *version;
@property (nonatomic, copy) NSString *author;
@property (nonatomic, copy) NSString *summary;
@end

@interface FNVNexusAPI : NSObject

+ (nullable FNVNexusNXMLink *)parseNXMURL:(NSURL *)url;

// Device-only Keychain storage for optional Nexus personal API key (needed only for 1-click nxm://).
+ (nullable NSString *)savedAPIKey;
+ (BOOL)hasAPIKey;
+ (BOOL)saveAPIKey:(NSString *)apiKey;
+ (void)clearAPIKey;

+ (void)fetchModInfoForGame:(NSString *)gameDomain
                      modID:(NSInteger)modID
                 completion:(void (^)(FNVNexusModInfo * _Nullable info, NSError * _Nullable error))completion;

+ (void)fetchDownloadLinksForNXM:(FNVNexusNXMLink *)link
                      completion:(void (^)(NSArray<NSURL *> * _Nullable mirrors, NSError * _Nullable error))completion;

@end

NS_ASSUME_NONNULL_END
