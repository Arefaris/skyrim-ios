#pragma once
#import <Foundation/Foundation.h>
#import "FNVSteamClient.h"

NS_ASSUME_NONNULL_BEGIN

// Keychain-backed storage for the user's Steam login credentials (steamID, accountName, refreshToken).
// Persists in the iOS Keychain across app updates and IPA reinstalls under the same signing team.
@interface FNVSteamAuthStore : NSObject

+ (BOOL)saveAuth:(FNVSteamAuthResult *)auth;
+ (FNVSteamAuthResult * _Nullable)loadAuth;
+ (void)clearAuth;
+ (BOOL)hasSavedAuth;

@end

NS_ASSUME_NONNULL_END
