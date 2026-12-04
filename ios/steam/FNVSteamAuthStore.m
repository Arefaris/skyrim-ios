#import "FNVSteamAuthStore.h"
#import <Security/Security.h>

static NSString *const kFNVSteamKeychainService = @"dev.fnvshim.steam.auth";
static NSString *const kFNVSteamKeychainAccount = @"primary";

@implementation FNVSteamAuthStore

+ (NSDictionary *)baseQuery {
    return @{
        (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
        (__bridge id)kSecAttrService: kFNVSteamKeychainService,
        (__bridge id)kSecAttrAccount: kFNVSteamKeychainAccount,
    };
}

+ (BOOL)saveAuth:(FNVSteamAuthResult *)auth {
    if (!auth || auth.steamID == 0 || !auth.refreshToken.length) return NO;
    NSDictionary *payload = @{
        @"steamID": @(auth.steamID),
        @"accountName": auth.accountName ?: @"",
        @"refreshToken": auth.refreshToken,
    };
    NSData *json = [NSJSONSerialization dataWithJSONObject:payload options:0 error:NULL];
    if (!json) return NO;

    NSMutableDictionary *query = [[self baseQuery] mutableCopy];
    SecItemDelete((__bridge CFDictionaryRef)query);

    NSMutableDictionary *attrs = [query mutableCopy];
    attrs[(__bridge id)kSecValueData] = json;
    attrs[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly;
    OSStatus st = SecItemAdd((__bridge CFDictionaryRef)attrs, NULL);
    return st == errSecSuccess;
}

+ (FNVSteamAuthResult * _Nullable)loadAuth {
    NSMutableDictionary *query = [[self baseQuery] mutableCopy];
    query[(__bridge id)kSecReturnData] = @YES;
    query[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
    CFTypeRef result = NULL;
    OSStatus st = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
    if (st != errSecSuccess || !result) return nil;

    NSData *json = CFBridgingRelease(result);
    if (![json isKindOfClass:NSData.class] || !json.length) return nil;
    id obj = [NSJSONSerialization JSONObjectWithData:json options:0 error:NULL];
    if (![obj isKindOfClass:NSDictionary.class]) return nil;

    NSDictionary *d = (NSDictionary *)obj;
    uint64_t steamID = [d[@"steamID"] isKindOfClass:NSNumber.class] ? [d[@"steamID"] unsignedLongLongValue] : 0;
    NSString *token = [d[@"refreshToken"] isKindOfClass:NSString.class] ? d[@"refreshToken"] : nil;
    NSString *name = [d[@"accountName"] isKindOfClass:NSString.class] ? d[@"accountName"] : @"";
    if (steamID == 0 || !token.length) return nil;

    FNVSteamAuthResult *auth = [FNVSteamAuthResult new];
    auth.steamID = steamID;
    auth.accountName = name;
    auth.refreshToken = token;
    return auth;
}

+ (void)clearAuth {
    SecItemDelete((__bridge CFDictionaryRef)[self baseQuery]);
}

+ (BOOL)hasSavedAuth {
    return [self loadAuth] != nil;
}

@end
