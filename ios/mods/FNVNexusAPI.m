#import "FNVNexusAPI.h"
#import <Security/Security.h>

static NSString *const kNexusKeychainService = @"dev.fnvshim.skygame.nexus";
static NSString *const kNexusKeychainAccount = @"nexus_personal_api_key";

@implementation FNVNexusNXMLink
@end

@implementation FNVNexusModInfo
@end

static BOOL IsValidGameDomain(NSString *domain) {
    if (!domain.length || domain.length > 64) return NO;
    for (NSUInteger i = 0; i < domain.length; i++) {
        unichar c = [domain characterAtIndex:i];
        BOOL ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return NO;
    }
    return YES;
}

@implementation FNVNexusAPI

+ (nullable FNVNexusNXMLink *)parseNXMURL:(NSURL *)url {
    if (!url || [url.scheme caseInsensitiveCompare:@"nxm"] != NSOrderedSame) return nil;
    NSString *game = url.host.lowercaseString;
    if (!IsValidGameDomain(game)) return nil;

    // nxm://<game>/mods/<modID>/files/<fileID>?key=...&expires=...&user_id=...
    NSArray<NSString *> *parts = url.pathComponents;
    NSInteger modID = 0, fileID = 0;
    for (NSUInteger i = 0; i + 1 < parts.count; i++) {
        if ([parts[i] isEqualToString:@"mods"]) modID = [parts[i + 1] integerValue];
        else if ([parts[i] isEqualToString:@"files"]) fileID = [parts[i + 1] integerValue];
    }
    if (modID <= 0 || fileID <= 0) return nil;

    FNVNexusNXMLink *link = [FNVNexusNXMLink new];
    link.gameDomain = game.lowercaseString;
    link.modID = modID;
    link.fileID = fileID;

    NSURLComponents *comp = [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO];
    for (NSURLQueryItem *q in comp.queryItems) {
        if ([q.name isEqualToString:@"key"]) link.key = q.value;
        else if ([q.name isEqualToString:@"expires"]) link.expires = q.value;
        else if ([q.name isEqualToString:@"user_id"]) link.userID = q.value;
    }
    return link;
}

#pragma mark - Device-Only Keychain for Optional Nexus API Key

+ (NSMutableDictionary *)baseQuery {
    return [@{
        (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
        (__bridge id)kSecAttrService: kNexusKeychainService,
        (__bridge id)kSecAttrAccount: kNexusKeychainAccount,
    } mutableCopy];
}

+ (nullable NSString *)savedAPIKey {
    NSMutableDictionary *q = [self baseQuery];
    q[(__bridge id)kSecReturnData] = @YES;
    q[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
    CFTypeRef result = NULL;
    OSStatus st = SecItemCopyMatching((__bridge CFDictionaryRef)q, &result);
    if (st != errSecSuccess || !result) return nil;
    NSData *data = CFBridgingRelease(result);
    if (!data.length) return nil;
    NSString *key = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    return key.length ? key : nil;
}

+ (BOOL)hasAPIKey {
    return [self savedAPIKey].length > 0;
}

+ (BOOL)saveAPIKey:(NSString *)apiKey {
    NSString *trimmed = [apiKey stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    [self clearAPIKey];
    if (!trimmed.length) return YES;
    NSData *data = [trimmed dataUsingEncoding:NSUTF8StringEncoding];
    NSMutableDictionary *attrs = [self baseQuery];
    attrs[(__bridge id)kSecValueData] = data;
    attrs[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly;
    OSStatus st = SecItemAdd((__bridge CFDictionaryRef)attrs, NULL);
    return st == errSecSuccess;
}

+ (void)clearAPIKey {
    SecItemDelete((__bridge CFDictionaryRef)[self baseQuery]);
}

#pragma mark - Nexus Public v1 API

static NSError *NexusErr(NSInteger code, NSString *msg) {
    return [NSError errorWithDomain:@"FNVNexusAPI"
                               code:code
                           userInfo:@{NSLocalizedDescriptionKey: msg ?: @"Nexus Mods API error."}];
}

+ (NSMutableURLRequest *)requestWithURL:(NSURL *)url apiKey:(NSString *)apiKey {
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:url
                                                       cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                   timeoutInterval:20.0];
    [req setValue:@"SKYgame/0.1 (iOS)" forHTTPHeaderField:@"User-Agent"];
    [req setValue:@"SKYgame" forHTTPHeaderField:@"Application-Name"];
    [req setValue:@"0.1" forHTTPHeaderField:@"Application-Version"];
    [req setValue:@"application/json" forHTTPHeaderField:@"Accept"];
    if (apiKey.length) [req setValue:apiKey forHTTPHeaderField:@"apikey"];
    return req;
}

+ (void)fetchModInfoForGame:(NSString *)gameDomain
                      modID:(NSInteger)modID
                 completion:(void (^)(FNVNexusModInfo * _Nullable info, NSError * _Nullable error))completion {
    NSString *cleanGame = gameDomain.lowercaseString ?: @"skyrim";
    if (!IsValidGameDomain(cleanGame)) {
        if (completion) completion(nil, NexusErr(400, @"Invalid game domain."));
        return;
    }
    NSString *apiKey = [self savedAPIKey];
    if (!apiKey.length) {
        if (completion) completion(nil, NexusErr(401, @"No Nexus API key configured."));
        return;
    }
    NSString *urlStr = [NSString stringWithFormat:@"https://api.nexusmods.com/v1/games/%@/mods/%ld.json",
                        cleanGame, (long)modID];
    NSURL *url = [NSURL URLWithString:urlStr];
    if (!url) {
        if (completion) completion(nil, NexusErr(400, @"Invalid mod URL."));
        return;
    }
    NSURLRequest *req = [self requestWithURL:url apiKey:apiKey];
    [[NSURLSession.sharedSession dataTaskWithRequest:req
                                   completionHandler:^(NSData *data, NSURLResponse *resp, NSError *error) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (error || !data) {
                if (completion) completion(nil, error ?: NexusErr(500, @"Network error."));
                return;
            }
            NSInteger status = [(NSHTTPURLResponse *)resp statusCode];
            id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
            if (status < 200 || status >= 300 || ![json isKindOfClass:NSDictionary.class]) {
                NSString *msg = [json isKindOfClass:NSDictionary.class] ? json[@"message"] : nil;
                if (completion) completion(nil, NexusErr(status, msg ?: @"Could not load mod metadata."));
                return;
            }
            NSDictionary *d = json;
            FNVNexusModInfo *info = [FNVNexusModInfo new];
            info.modID = modID;
            info.name = [d[@"name"] isKindOfClass:NSString.class] ? d[@"name"] : @"Mod";
            info.version = [d[@"version"] isKindOfClass:NSString.class] ? d[@"version"] : @"1.0";
            info.author = [d[@"author"] isKindOfClass:NSString.class] ? d[@"author"] : @"";
            info.summary = [d[@"summary"] isKindOfClass:NSString.class] ? d[@"summary"] : @"";
            if (completion) completion(info, nil);
        });
    }] resume];
}

+ (void)fetchDownloadLinksForNXM:(FNVNexusNXMLink *)link
                      completion:(void (^)(NSArray<NSURL *> * _Nullable mirrors, NSError * _Nullable error))completion {
    if (!IsValidGameDomain(link.gameDomain.lowercaseString)) {
        if (completion) completion(nil, NexusErr(400, @"Invalid game domain."));
        return;
    }
    NSString *apiKey = [self savedAPIKey];
    if (!apiKey.length) {
        if (completion) completion(nil, NexusErr(401, @"Add your personal Nexus API key in Browser → Key for 1-click NXM downloads, or use Manual Download."));
        return;
    }
    NSURLComponents *comp = [NSURLComponents new];
    comp.scheme = @"https";
    comp.host = @"api.nexusmods.com";
    comp.path = [NSString stringWithFormat:@"/v1/games/%@/mods/%ld/files/%ld/download_link.json",
                 link.gameDomain.lowercaseString, (long)link.modID, (long)link.fileID];
    NSMutableArray<NSURLQueryItem *> *q = [NSMutableArray array];
    if (link.key.length) [q addObject:[NSURLQueryItem queryItemWithName:@"key" value:link.key]];
    if (link.expires.length) [q addObject:[NSURLQueryItem queryItemWithName:@"expires" value:link.expires]];
    if (q.count) comp.queryItems = q;

    NSURLRequest *req = [self requestWithURL:comp.URL apiKey:apiKey];
    [[NSURLSession.sharedSession dataTaskWithRequest:req
                                   completionHandler:^(NSData *data, NSURLResponse *resp, NSError *error) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (error || !data) {
                if (completion) completion(nil, error ?: NexusErr(500, @"Network error contacting Nexus API."));
                return;
            }
            NSInteger status = [(NSHTTPURLResponse *)resp statusCode];
            id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
            if (status < 200 || status >= 300 || ![json isKindOfClass:NSArray.class]) {
                NSString *msg = [json isKindOfClass:NSDictionary.class] ? json[@"message"] : nil;
                if (completion) completion(nil, NexusErr(status, msg ?: @"Nexus API refused download link request."));
                return;
            }
            NSMutableArray<NSURL *> *mirrors = [NSMutableArray array];
            for (id item in (NSArray *)json) {
                if (![item isKindOfClass:NSDictionary.class]) continue;
                NSString *uri = item[@"URI"];
                if ([uri isKindOfClass:NSString.class]) {
                    NSURL *u = [NSURL URLWithString:uri];
                    if (u && [u.scheme.lowercaseString isEqualToString:@"https"]) {
                        [mirrors addObject:u];
                    }
                }
            }
            if (!mirrors.count) {
                if (completion) completion(nil, NexusErr(404, @"No download mirrors returned by Nexus Mods."));
                return;
            }
            if (completion) completion([mirrors copy], nil);
        });
    }] resume];
}

@end
