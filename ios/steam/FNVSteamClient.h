#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern const uint32_t kFNVSkyrim2011AppID;

@interface FNVSteamDepotPlan : NSObject
@property (nonatomic) uint32_t depotID;
@property (nonatomic) uint32_t appID;
@property (nonatomic) uint64_t manifestID;
@property (nonatomic) uint64_t sizeBytes;
@property (nonatomic, strong) NSData *decryptionKey; // 32-byte AES-256 depot key
@property (nonatomic, copy) NSString *name;
@end

@interface FNVSteamQRSession : NSObject
@property (nonatomic) uint64_t clientID;
@property (nonatomic, copy) NSString *challengeURL;
@property (nonatomic, strong) NSData *requestID;
@property (nonatomic) NSTimeInterval pollInterval;
@end

@interface FNVSteamAuthResult : NSObject
@property (nonatomic, copy) NSString *accountName;
@property (nonatomic, copy) NSString *refreshToken;
@property (nonatomic) uint64_t steamID;
@end

typedef NS_ENUM(NSInteger, FNVSteamGuardType) {
    FNVSteamGuardNone               = 1,
    FNVSteamGuardEmailCode          = 2,
    FNVSteamGuardDeviceCode         = 3,
    FNVSteamGuardDeviceConfirmation = 4,
    FNVSteamGuardEmailConfirmation  = 5,
};

@interface FNVSteamAllowedConfirmation : NSObject
@property (nonatomic) FNVSteamGuardType type;
@property (nonatomic, copy, nullable) NSString *associatedMessage;
@end

@interface FNVSteamCredentialSession : NSObject
@property (nonatomic) uint64_t clientID;
@property (nonatomic, strong) NSData *requestID;
@property (nonatomic) uint64_t steamID;
@property (nonatomic) NSTimeInterval pollInterval;
@property (nonatomic, copy) NSArray<FNVSteamAllowedConfirmation *> *allowedConfirmations;
@end

@interface FNVSteamOwnershipResult : NSObject
@property (nonatomic) BOOL ownsSkyrim2011;
@property (nonatomic) uint32_t cellID;
@property (nonatomic, copy) NSString *accountName;
@property (nonatomic, copy) NSArray<FNVSteamDepotPlan *> *depots;
@property (nonatomic, copy) NSArray<NSNumber *> *ownedDLCAppIDs;
@property (nonatomic, copy) NSString *detailMessage;
@end

// Extracts the 64-bit SteamID ("sub" claim) from a Steam JWT refresh token. Returns 0 on failure.
uint64_t FNVSteamIDFromRefreshTokenJWT(NSString *jwt);

// Builds an ASN.1 PKCS#1 RSAPublicKey DER blob from Steam's hex modulus and exponent (requires >= 2048-bit key).
NSData * _Nullable FNVSteamBuildRSAPublicKeyDER(NSString *modHex, NSString *expHex);

// Encrypts raw UTF-8 password bytes using Steam's RSA public key (PKCS#1 v1.5) and returns base64 ciphertext.
NSString * _Nullable FNVSteamEncryptPasswordRSA(const uint8_t *utf8Bytes,
                                              size_t utf8Len,
                                              NSString *modHex,
                                              NSString *expHex,
                                              NSError **error);

// Parses CAuthentication_BeginAuthSessionViaCredentials_Response protobuf bytes.
FNVSteamCredentialSession * _Nullable FNVSteamParseCredentialAuthResponse(NSData *protoData,
                                                                          NSString * _Nullable * _Nullable outExtendedError);

// Self-contained Steam Web API + CM WebSocket client for QR / password auth, Skyrim (2011) license/PICS
// verification, depot decryption key retrieval, and CDN manifest request codes.
@interface FNVSteamClient : NSObject

@property (nonatomic, readonly) uint32_t currentCellID;

- (void)beginQRAuthSessionWithCompletion:(void (^)(FNVSteamQRSession * _Nullable session,
                                                   NSError * _Nullable error))completion;

- (void)pollQRAuthSession:(FNVSteamQRSession *)session
               completion:(void (^)(FNVSteamQRSession * _Nullable updatedSession,
                                    FNVSteamAuthResult * _Nullable authResult,
                                    BOOL remoteInteraction,
                                    BOOL expired,
                                    NSError * _Nullable error))completion;

// Credential login: encrypts passwordUTF8 in-place using Steam's RSA key, immediately zeroes passwordUTF8,
// and initiates an auth session. Does not store credentials anywhere.
- (void)beginCredentialAuthWithAccountName:(NSString *)accountName
                              passwordUTF8:(NSMutableData *)passwordUTF8
                                completion:(void (^)(FNVSteamCredentialSession * _Nullable session,
                                                     NSError * _Nullable error))completion;

- (void)submitSteamGuardCode:(NSString *)code
                    codeType:(FNVSteamGuardType)codeType
                     session:(FNVSteamCredentialSession *)session
                  completion:(void (^)(NSError * _Nullable error))completion;

- (void)pollCredentialAuthSession:(FNVSteamCredentialSession *)session
                       completion:(void (^)(FNVSteamAuthResult * _Nullable authResult,
                                            BOOL expired,
                                            NSError * _Nullable error))completion;

- (void)verifySkyrimOwnershipWithAuth:(FNVSteamAuthResult *)auth
                        statusHandler:(void (^ _Nullable)(NSString *status))statusHandler
                           completion:(void (^)(FNVSteamOwnershipResult * _Nullable result,
                                                NSError * _Nullable error))completion;

- (void)requestManifestCodeForAppID:(uint32_t)appID
                            depotID:(uint32_t)depotID
                         manifestID:(uint64_t)manifestID
                             branch:(NSString *)branch
                         completion:(void (^)(uint64_t manifestRequestCode,
                                              NSError * _Nullable error))completion;

- (void)connectWithAuth:(FNVSteamAuthResult *)auth
             completion:(void (^)(NSError * _Nullable error))completion;

- (void)callServiceMethod:(NSString *)methodName
                     body:(NSData *)body
                  timeout:(NSTimeInterval)timeout
               completion:(void (^)(int32_t eresult,
                                    NSData * _Nullable responseBody,
                                    NSError * _Nullable error))completion;

- (void)disconnect;

@end

NS_ASSUME_NONNULL_END
