#import "FNVLauncherViewController.h"
#import "FNVSettings.h"
#import "FNVSettingsViewController.h"
#import "FNVGameGraphics.h"
#import "FNVSteamClient.h"
#import "FNVSteamDownloader.h"
#import "FNVSteamStubUnpacker.h"
#import "FNVSteamAuthStore.h"
#import "FNVSteamCloud.h"
#import "FNVShaderPrewarm.h"
#import <CommonCrypto/CommonDigest.h>
#import <CoreImage/CoreImage.h>
#import <Metal/Metal.h>
#include "astc_cache.h"
#include <errno.h>

static NSString *FNVComputeFileSHA256(NSURL *url) {
    NSInputStream *stream = [NSInputStream inputStreamWithURL:url];
    if (!stream) return nil;
    CC_SHA256_CTX hash;
    CC_SHA256_Init(&hash);
    [stream open];
    uint8_t buffer[16384];
    NSInteger n = 0;
    while ((n = [stream read:buffer maxLength:sizeof(buffer)]) > 0) {
        CC_SHA256_Update(&hash, buffer, (CC_LONG)n);
    }
    [stream close];
    if (n < 0) return nil;
    uint8_t bytes[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(bytes, &hash);
    NSMutableString *result = [NSMutableString stringWithCapacity:CC_SHA256_DIGEST_LENGTH * 2];
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        [result appendFormat:@"%02x", bytes[i]];
    }
    return result;
}

FNVLauncherGameState FNVLauncherInspectGameRoot(NSURL *gameRoot,
                                                NSString *expectedExeSHA256,
                                                NSString * __autoreleasing *outDetail) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *esmURL = [gameRoot URLByAppendingPathComponent:@"Data/Skyrim.esm"];
    NSURL *exeURL = [gameRoot URLByAppendingPathComponent:@"TESV.exe"];
    BOOL hasESM = [fm fileExistsAtPath:esmURL.path];
    BOOL hasExe = [fm fileExistsAtPath:exeURL.path];
    if (!hasESM || !hasExe) {
        if (outDetail) {
            *outDetail = @"Skyrim game files were not found in Documents/Skyrim.";
        }
        return FNVLauncherGameStateMissingGame;
    }

    if (fnv_steamstub_has_bind_section(exeURL.fileSystemRepresentation)) {
        if (outDetail) {
            *outDetail = @"TESV.exe has SteamStub protection that needs to be unpacked.";
        }
        return FNVLauncherGameStateNeedsUnpack;
    }

    if (expectedExeSHA256.length > 0) {
        NSString *actual = FNVComputeFileSHA256(exeURL);
        if (![actual isEqualToString:[expectedExeSHA256 lowercaseString]]) {
            if (outDetail) {
                *outDetail = @"TESV.exe does not match the executable version this build expects.";
            }
            return FNVLauncherGameStateHashMismatch;
        }
    }

    if (outDetail) {
        *outDetail = @"Ready to launch.";
    }
    return FNVLauncherGameStateReady;
}

UIImage *FNVQRCodeImageForString(NSString *content, CGFloat dimension) {
    if (!content.length || dimension <= 0) return nil;
    NSData *data = [content dataUsingEncoding:NSUTF8StringEncoding];
    CIFilter *filter = [CIFilter filterWithName:@"CIQRCodeGenerator"];
    if (!filter) return nil;
    [filter setValue:data forKey:@"inputMessage"];
    [filter setValue:@"M" forKey:@"inputCorrectionLevel"];
    CIImage *ciImage = filter.outputImage;
    if (!ciImage) return nil;

    CIContext *ctx = [CIContext contextWithOptions:nil];
    CGImageRef cgImg = ctx ? [ctx createCGImage:ciImage fromRect:ciImage.extent] : NULL;
    if (!cgImg) {
        CIContext *sw = [CIContext contextWithOptions:@{kCIContextUseSoftwareRenderer: @YES}];
        cgImg = [sw createCGImage:ciImage fromRect:ciImage.extent];
    }
    if (!cgImg) return nil;

    size_t scale = 2;
    size_t px = (size_t)ceil(dimension) * scale;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, px, px, 8, px * 4, cs,
                                           kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(cs);
    if (!c) {
        CGImageRelease(cgImg);
        return nil;
    }
    CGContextSetRGBFillColor(c, 1.0, 1.0, 1.0, 1.0);
    CGContextFillRect(c, CGRectMake(0, 0, (CGFloat)px, (CGFloat)px));
    CGContextSetInterpolationQuality(c, kCGInterpolationNone);
    CGFloat pad = MAX(8.0 * scale, floor((CGFloat)px * 0.06));
    CGRect dst = CGRectMake(pad, pad, (CGFloat)px - 2 * pad, (CGFloat)px - 2 * pad);
    CGContextDrawImage(c, dst, cgImg);
    CGImageRef finalCG = CGBitmapContextCreateImage(c);
    CGContextRelease(c);
    CGImageRelease(cgImg);
    if (!finalCG) return nil;
    UIImage *result = [UIImage imageWithCGImage:finalCG scale:(CGFloat)scale orientation:UIImageOrientationUp];
    CGImageRelease(finalCG);
    return result;
}

#pragma mark - Scrim Gradient View

@interface FNVLauncherGradientView : UIView
@property (nonatomic, readonly) CAGradientLayer *gradientLayer;
@end

@implementation FNVLauncherGradientView
+ (Class)layerClass { return CAGradientLayer.class; }
- (CAGradientLayer *)gradientLayer { return (CAGradientLayer *)self.layer; }
@end

#pragma mark - Mods Placeholder Modal

@interface FNVModsPlaceholderViewController : UITableViewController
@property (nonatomic, copy) NSURL *gameRoot;
@property (nonatomic, copy) NSArray<NSString *> *detectedPlugins;
@end

@implementation FNVModsPlaceholderViewController

- (instancetype)initWithGameRoot:(NSURL *)gameRoot {
    self = [super initWithStyle:UITableViewStyleInsetGrouped];
    if (self) {
        _gameRoot = [gameRoot copy];
    }
    return self;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"Mods";
    self.navigationItem.rightBarButtonItem =
        [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                                                      target:self
                                                      action:@selector(closeTapped)];
    [self scanDataPlugins];
}

- (void)closeTapped {
    [self dismissViewControllerAnimated:YES completion:nil];
}

- (void)scanDataPlugins {
    NSURL *dataDir = [self.gameRoot URLByAppendingPathComponent:@"Data" isDirectory:YES];
    NSArray<NSString *> *items = [NSFileManager.defaultManager contentsOfDirectoryAtPath:dataDir.path error:NULL];
    NSMutableArray<NSString *> *plugins = [NSMutableArray array];
    for (NSString *name in items) {
        NSString *lower = name.lowercaseString;
        if ([lower hasSuffix:@".esm"] || [lower hasSuffix:@".esp"]) {
            [plugins addObject:name];
        }
    }
    NSArray<NSString *> *officialOrder = @[
        @"Skyrim.esm", @"Update.esm", @"Dawnguard.esm", @"HearthFires.esm", @"Dragonborn.esm",
        @"HighResTexturePack01.esp", @"HighResTexturePack02.esp", @"HighResTexturePack03.esp"
    ];
    [plugins sortUsingComparator:^NSComparisonResult(NSString *a, NSString *b) {
        NSUInteger ia = [officialOrder indexOfObject:a];
        NSUInteger ib = [officialOrder indexOfObject:b];
        if (ia != NSNotFound && ib != NSNotFound) return ia < ib ? NSOrderedAscending : NSOrderedDescending;
        if (ia != NSNotFound) return NSOrderedAscending;
        if (ib != NSNotFound) return NSOrderedDescending;
        BOOL ea = [a.lowercaseString hasSuffix:@".esm"];
        BOOL eb = [b.lowercaseString hasSuffix:@".esm"];
        if (ea != eb) return ea ? NSOrderedAscending : NSOrderedDescending;
        return [a localizedCaseInsensitiveCompare:b];
    }];
    self.detectedPlugins = plugins;
}

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tableView {
    (void)tableView;
    return 2;
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section {
    (void)tableView;
    if (section == 0) return 1;
    return MAX(1, (NSInteger)self.detectedPlugins.count);
}

- (NSString *)tableView:(UITableView *)tableView titleForHeaderInSection:(NSInteger)section {
    (void)tableView;
    return section == 0 ? @"Status" : @"Detected Plugins (Read-Only)";
}

- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath {
    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:@"modCell"];
    if (!cell) {
        cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"modCell"];
        cell.selectionStyle = UITableViewCellSelectionStyleNone;
    }
    if (indexPath.section == 0) {
        cell.imageView.image = [UIImage systemImageNamed:@"puzzlepiece.extension.fill"];
        cell.imageView.tintColor = [UIColor colorWithRed:0.83 green:0.64 blue:0.35 alpha:1.0];
        cell.textLabel.text = @"Mod Browser & Load Order Organizer";
        cell.textLabel.font = [UIFont systemFontOfSize:16 weight:UIFontWeightSemibold];
        cell.detailTextLabel.text = @"Coming in a future update. Only read-only plugin inspection is active right now.";
        cell.detailTextLabel.numberOfLines = 0;
        cell.detailTextLabel.textColor = UIColor.secondaryLabelColor;
        cell.accessoryType = UITableViewCellAccessoryNone;
    } else if (self.detectedPlugins.count == 0) {
        cell.imageView.image = nil;
        cell.textLabel.text = @"No .esm or .esp plugins found in Data/";
        cell.textLabel.font = [UIFont systemFontOfSize:15 weight:UIFontWeightRegular];
        cell.detailTextLabel.text = nil;
        cell.accessoryType = UITableViewCellAccessoryNone;
    } else {
        NSString *name = self.detectedPlugins[(NSUInteger)indexPath.row];
        BOOL isMaster = [name.lowercaseString hasSuffix:@".esm"];
        cell.imageView.image = [UIImage systemImageNamed:isMaster ? @"archivebox.fill" : @"doc.text"];
        cell.imageView.tintColor = isMaster
            ? [UIColor colorWithRed:0.83 green:0.64 blue:0.35 alpha:1.0]
            : UIColor.secondaryLabelColor;
        cell.textLabel.text = name;
        cell.textLabel.font = [UIFont monospacedSystemFontOfSize:15 weight:UIFontWeightMedium];
        cell.detailTextLabel.text = isMaster ? @"Master file (.esm)" : @"Plugin file (.esp)";
        cell.detailTextLabel.textColor = UIColor.secondaryLabelColor;
        cell.accessoryType = UITableViewCellAccessoryCheckmark;
    }
    return cell;
}

@end

#pragma mark - Launcher View Controller

typedef NS_ENUM(NSInteger, FNVSteamPanelPhase) {
    FNVSteamPanelQR = 0,
    FNVSteamPanelVerifying,
    FNVSteamPanelNotOwned,
    FNVSteamPanelDownloading,
    FNVSteamPanelError,
};

@interface FNVLauncherViewController ()
@property (nonatomic, copy) NSURL *gameRoot;
@property (nonatomic, copy, nullable) NSString *expectedExeSHA256;
@property (nonatomic, copy, nullable) void (^prepareCallback)(NSURL *gameRoot);
@property (nonatomic, copy) void (^playCallback)(void);
@property (nonatomic, readwrite) FNVLauncherGameState gameState;

@property (nonatomic, strong) UIImageView *bgImageView;
@property (nonatomic, strong) FNVLauncherGradientView *bgFallbackGradient;
@property (nonatomic, strong) FNVLauncherGradientView *scrimView;

// Left menu column
@property (nonatomic, strong) UIStackView *menuStack;
@property (nonatomic, strong, readwrite) UIButton *playButton;
@property (nonatomic, strong, readwrite) UIButton *graphicsButton;
@property (nonatomic, strong, readwrite) UIButton *modsButton;
@property (nonatomic, strong) UILabel *footerSummaryLabel;

// Special non-ready left views
@property (nonatomic, strong) UILabel *guideLabel;
@property (nonatomic, strong) UIButton *recheckButton;
@property (nonatomic, strong) UIButton *forceSteamButton;
@property (nonatomic, strong) UIView *unpackCard;
@property (nonatomic, strong) UILabel *unpackLabel;
@property (nonatomic, strong) UIActivityIndicatorView *unpackSpinner;
@property (nonatomic, strong) UIButton *retryUnpackButton;

// ASTC one-time texture optimization card
@property (nonatomic, strong) UIView *astcCard;
@property (nonatomic, strong) UILabel *astcTitleLabel;
@property (nonatomic, strong) UILabel *astcStatusLabel;
@property (nonatomic, strong) UIProgressView *astcProgressView;
@property (nonatomic, strong) UILabel *astcDetailLabel;
@property (nonatomic, strong) UIButton *astcSkipButton;
@property (nonatomic) BOOL astcBuilding;
@property (nonatomic) BOOL astcSkipped;
@property (nonatomic) BOOL shaderBuilding;
@property (nonatomic) BOOL shaderSkipped;

// Right Steam setup / download card
@property (nonatomic, strong) UIVisualEffectView *steamCard;
@property (nonatomic, strong) UILabel *steamCardTitle;
@property (nonatomic, strong, readwrite) UIImageView *qrImageView;
@property (nonatomic, strong) UIView *qrFrameView;
@property (nonatomic, strong) UILabel *steamStatusLabel;
@property (nonatomic, strong) UIActivityIndicatorView *steamSpinner;
@property (nonatomic, strong) UIProgressView *downloadProgressView;
@property (nonatomic, strong) UILabel *downloadDetailLabel;
@property (nonatomic, strong) UIButton *refreshQRButton;
@property (nonatomic, strong) UIButton *openSteamAppButton;
@property (nonatomic, strong) UIButton *tryAnotherAccountButton;
@property (nonatomic, strong) UIButton *retryDownloadButton;
@property (nonatomic, strong) UIButton *cancelDownloadButton;
@property (nonatomic, strong) UIButton *cancelCloudAuthButton;

// Steam runtime state
@property (nonatomic, strong, nullable) FNVSteamClient *steamClient;
@property (nonatomic, strong, nullable) FNVSteamDownloader *downloader;
@property (nonatomic, strong, nullable) FNVSteamQRSession *qrSession;
@property (nonatomic, strong, nullable) FNVSteamAuthResult *lastAuth;
@property (nonatomic, strong, nullable) FNVSteamOwnershipResult *lastOwnership;
@property (nonatomic, strong, nullable) NSTimer *qrPollTimer;
@property (nonatomic) BOOL qrPollInFlight;
@property (nonatomic) BOOL steamSetupActive;
@property (nonatomic) BOOL steamCloudAuthOnly;
@property (nonatomic) BOOL unpackingInFlight;
@property (nonatomic) FNVSteamPanelPhase steamPanelPhase;
@property (nonatomic, copy, nullable) NSString *stateDetailMessage;
@end

@implementation FNVLauncherViewController {
    volatile int _astcCancelFlag;
    volatile int _shaderCancelFlag;
}

typedef struct {
    __weak FNVLauncherViewController *vc;
} FNVAstcProgressBox;

static BOOL FNVDeviceNeedsASTCTextureCache(void) {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev) return NO;
    BOOL noBC = !dev.supportsBCTextureCompression || getenv("FNV_FORCE_ASTC") != NULL;
    return noBC && [dev supportsFamily:MTLGPUFamilyApple2];
}

static void FNVLauncherAstcProgress(uint32_t done, uint32_t total, const char *name, void *ctx) {
    FNVAstcProgressBox *box = (FNVAstcProgressBox *)ctx;
    NSString *item = name ? [NSString stringWithUTF8String:name] : @"";
    dispatch_async(dispatch_get_main_queue(), ^{
        FNVLauncherViewController *vc = box->vc;
        if (!vc || !vc.astcBuilding) return;
        float frac = total > 0 ? (float)done / (float)total : 0.0f;
        vc.astcProgressView.progress = MIN(1.0f, MAX(0.0f, frac));
        vc.astcStatusLabel.text = [NSString stringWithFormat:@"Optimizing textures for this iPad (%u / %u)...", done, total];
        vc.astcDetailLabel.text = item;
    });
}

- (instancetype)initWithGameRoot:(NSURL *)gameRoot
               expectedExeSHA256:(NSString *)expectedSHA256
                 prepareCallback:(void (^)(NSURL *))prepareCallback
                    playCallback:(void (^)(void))playCallback {
    self = [super initWithNibName:nil bundle:nil];
    if (self) {
        _gameRoot = [gameRoot copy];
        _expectedExeSHA256 = [expectedSHA256 copy];
        _prepareCallback = [prepareCallback copy];
        _playCallback = [playCallback copy];
        _gameState = FNVLauncherInspectGameRoot(gameRoot, expectedSHA256, NULL);
    }
    return self;
}

- (void)dealloc {
    _astcCancelFlag = 1;
    [NSNotificationCenter.defaultCenter removeObserver:self];
    [self stopQRPolling];
    [_downloader cancel];
    [_steamClient disconnect];
}

- (UIStatusBarStyle)preferredStatusBarStyle {
    return UIStatusBarStyleLightContent;
}

- (BOOL)prefersStatusBarHidden {
    return YES;
}

- (UIImage *)loadBackgroundImage {
    NSURL *url = [NSBundle.mainBundle URLForResource:@"LauncherBackground" withExtension:@"jpg"];
    if (url) {
        UIImage *img = [UIImage imageWithContentsOfFile:url.path];
        if (img) return img;
    }
    // Helpful fallback when running host layout tests outside the packaged app bundle
    NSArray<NSString *> *relPaths = @[
        @"ios/Assets/LauncherBackground.jpg",
        @"Assets/LauncherBackground.jpg",
    ];
    for (NSString *rel in relPaths) {
        if ([NSFileManager.defaultManager fileExistsAtPath:rel]) {
            UIImage *img = [UIImage imageWithContentsOfFile:rel];
            if (img) return img;
        }
    }
    return nil;
}

- (UIButton *)makeGoldPrimaryButtonWithTitle:(NSString *)title symbol:(NSString *)symbol action:(SEL)action {
    UIButtonConfiguration *cfg = [UIButtonConfiguration filledButtonConfiguration];
    cfg.title = title;
    if (symbol.length) cfg.image = [UIImage systemImageNamed:symbol];
    cfg.imagePadding = 10;
    cfg.cornerStyle = UIButtonConfigurationCornerStyleLarge;
    cfg.baseBackgroundColor = [UIColor colorWithRed:0.83 green:0.62 blue:0.30 alpha:1.0];
    cfg.baseForegroundColor = [UIColor colorWithRed:0.08 green:0.09 blue:0.12 alpha:1.0];
    cfg.contentInsets = NSDirectionalEdgeInsetsMake(14, 18, 14, 18);
    cfg.titleTextAttributesTransformer = ^NSDictionary *(NSDictionary *attrs) {
        NSMutableDictionary *d = [attrs mutableCopy];
        d[NSFontAttributeName] = [UIFont systemFontOfSize:18 weight:UIFontWeightBold];
        return d;
    };
    UIButton *btn = [UIButton buttonWithConfiguration:cfg primaryAction:nil];
    [btn addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    btn.translatesAutoresizingMaskIntoConstraints = NO;
    [btn.heightAnchor constraintGreaterThanOrEqualToConstant:52].active = YES;
    return btn;
}

- (UIButton *)makeGlassButtonWithTitle:(NSString *)title symbol:(NSString *)symbol action:(SEL)action {
    UIButtonConfiguration *cfg = [UIButtonConfiguration filledButtonConfiguration];
    cfg.title = title;
    if (symbol.length) cfg.image = [UIImage systemImageNamed:symbol];
    cfg.imagePadding = 10;
    cfg.cornerStyle = UIButtonConfigurationCornerStyleLarge;
    cfg.baseBackgroundColor = [[UIColor colorWithRed:0.12 green:0.15 blue:0.20 alpha:1.0] colorWithAlphaComponent:0.78];
    cfg.baseForegroundColor = [UIColor colorWithWhite:0.96 alpha:1.0];
    cfg.contentInsets = NSDirectionalEdgeInsetsMake(12, 16, 12, 16);
    cfg.titleTextAttributesTransformer = ^NSDictionary *(NSDictionary *attrs) {
        NSMutableDictionary *d = [attrs mutableCopy];
        d[NSFontAttributeName] = [UIFont systemFontOfSize:16 weight:UIFontWeightSemibold];
        return d;
    };
    UIButton *btn = [UIButton buttonWithConfiguration:cfg primaryAction:nil];
    btn.layer.cornerRadius = 12;
    btn.layer.borderWidth = 1.0;
    btn.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.20].CGColor;
    [btn addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    btn.translatesAutoresizingMaskIntoConstraints = NO;
    [btn.heightAnchor constraintGreaterThanOrEqualToConstant:46].active = YES;
    return btn;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithRed:0.05 green:0.07 blue:0.11 alpha:1.0];

    [self setupBackgroundViews];
    [self setupForegroundLayout];
    [self refreshGameState];

    [NSNotificationCenter.defaultCenter addObserver:self
                                           selector:@selector(handleWillEnterForeground)
                                               name:UIApplicationWillEnterForegroundNotification
                                             object:nil];
}

- (void)handleWillEnterForeground {
    if (self.downloader || self.unpackingInFlight || self.gameState == FNVLauncherGameStateReady) {
        return;
    }
    FNVLauncherGameState next = FNVLauncherInspectGameRoot(self.gameRoot, self.expectedExeSHA256, NULL);
    if (next != self.gameState) {
        self.steamSetupActive = NO;
        [self refreshGameState];
    }
}

- (void)viewWillDisappear:(BOOL)animated {
    [super viewWillDisappear:animated];
    if (self.isMovingFromParentViewController || self.isBeingDismissed) {
        _astcCancelFlag = 1;
        _shaderCancelFlag = 1;
        UIApplication.sharedApplication.idleTimerDisabled = NO;
        [self stopQRPolling];
        [self.downloader cancel];
        [self.steamClient disconnect];
    }
}

- (void)setupBackgroundViews {
    self.bgFallbackGradient = [[FNVLauncherGradientView alloc] initWithFrame:self.view.bounds];
    self.bgFallbackGradient.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.bgFallbackGradient.gradientLayer.colors = @[
        (id)[UIColor colorWithRed:0.07 green:0.11 blue:0.18 alpha:1.0].CGColor,
        (id)[UIColor colorWithRed:0.10 green:0.18 blue:0.24 alpha:1.0].CGColor,
        (id)[UIColor colorWithRed:0.05 green:0.07 blue:0.11 alpha:1.0].CGColor,
    ];
    self.bgFallbackGradient.gradientLayer.startPoint = CGPointMake(0, 0);
    self.bgFallbackGradient.gradientLayer.endPoint = CGPointMake(1, 1);
    [self.view addSubview:self.bgFallbackGradient];

    self.bgImageView = [[UIImageView alloc] initWithFrame:self.view.bounds];
    self.bgImageView.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.bgImageView.contentMode = UIViewContentModeScaleAspectFill;
    self.bgImageView.clipsToBounds = YES;
    self.bgImageView.image = [self loadBackgroundImage];
    [self.view addSubview:self.bgImageView];

    self.scrimView = [[FNVLauncherGradientView alloc] initWithFrame:self.view.bounds];
    self.scrimView.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.scrimView.gradientLayer.colors = @[
        (id)[UIColor colorWithRed:0.04 green:0.06 blue:0.09 alpha:0.86].CGColor,
        (id)[UIColor colorWithRed:0.04 green:0.06 blue:0.09 alpha:0.42].CGColor,
        (id)[UIColor colorWithRed:0.04 green:0.06 blue:0.09 alpha:0.66].CGColor,
    ];
    self.scrimView.gradientLayer.locations = @[@0.0, @0.52, @1.0];
    self.scrimView.gradientLayer.startPoint = CGPointMake(0.0, 0.5);
    self.scrimView.gradientLayer.endPoint = CGPointMake(1.0, 0.5);
    [self.view addSubview:self.scrimView];
}

- (void)setupForegroundLayout {
    UILayoutGuide *safe = self.view.safeAreaLayoutGuide;

    // --- Left Column ---
    UIStackView *leftCol = [[UIStackView alloc] init];
    leftCol.axis = UILayoutConstraintAxisVertical;
    leftCol.spacing = 14;
    leftCol.alignment = UIStackViewAlignmentFill;
    leftCol.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:leftCol];

    UILabel *kicker = [UILabel new];
    kicker.text = @"THE ELDER SCROLLS V";
    kicker.font = [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold];
    kicker.textColor = [UIColor colorWithRed:0.85 green:0.67 blue:0.38 alpha:1.0];
    NSMutableAttributedString *attr = [[NSMutableAttributedString alloc] initWithString:kicker.text];
    [attr addAttribute:NSKernAttributeName value:@(3.2) range:NSMakeRange(0, kicker.text.length)];
    kicker.attributedText = attr;

    UILabel *titleLabel = [UILabel new];
    titleLabel.text = @"SKYRIM";
    UIFont *serif = [UIFont fontWithName:@"Georgia-Bold" size:38];
    titleLabel.font = serif ?: [UIFont systemFontOfSize:38 weight:UIFontWeightBold];
    titleLabel.textColor = UIColor.whiteColor;
    titleLabel.adjustsFontSizeToFitWidth = YES;

    UIView *divider = [UIView new];
    divider.backgroundColor = [UIColor colorWithRed:0.83 green:0.64 blue:0.35 alpha:0.75];
    divider.translatesAutoresizingMaskIntoConstraints = NO;
    [divider.heightAnchor constraintEqualToConstant:1.5].active = YES;

    [leftCol addArrangedSubview:kicker];
    [leftCol setCustomSpacing:2 afterView:kicker];
    [leftCol addArrangedSubview:titleLabel];
    [leftCol setCustomSpacing:10 afterView:titleLabel];
    [leftCol addArrangedSubview:divider];
    [leftCol setCustomSpacing:18 afterView:divider];

    // Ready state menu stack
    self.playButton = [self makeGoldPrimaryButtonWithTitle:@"Play" symbol:@"play.fill" action:@selector(playTapped)];
    self.graphicsButton = [self makeGlassButtonWithTitle:@"Graphics Settings" symbol:@"slider.horizontal.3" action:@selector(graphicsTapped)];
    self.modsButton = [self makeGlassButtonWithTitle:@"Mods" symbol:@"puzzlepiece.extension" action:@selector(modsTapped)];

    self.footerSummaryLabel = [UILabel new];
    self.footerSummaryLabel.font = [UIFont systemFontOfSize:12.5 weight:UIFontWeightRegular];
    self.footerSummaryLabel.textColor = [UIColor colorWithWhite:0.78 alpha:1.0];
    self.footerSummaryLabel.numberOfLines = 0;

    self.menuStack = [[UIStackView alloc] initWithArrangedSubviews:@[
        self.playButton, self.graphicsButton, self.modsButton, self.footerSummaryLabel
    ]];
    self.menuStack.axis = UILayoutConstraintAxisVertical;
    self.menuStack.spacing = 10;
    [self.menuStack setCustomSpacing:12 afterView:self.modsButton];
    [leftCol addArrangedSubview:self.menuStack];

    // Missing / mismatch guide & actions
    self.guideLabel = [UILabel new];
    self.guideLabel.font = [UIFont systemFontOfSize:13.5 weight:UIFontWeightRegular];
    self.guideLabel.textColor = [UIColor colorWithWhite:0.86 alpha:1.0];
    self.guideLabel.numberOfLines = 0;
    [leftCol addArrangedSubview:self.guideLabel];

    self.recheckButton = [self makeGlassButtonWithTitle:@"Recheck Folder" symbol:@"arrow.clockwise" action:@selector(recheckTapped)];
    [leftCol addArrangedSubview:self.recheckButton];

    self.forceSteamButton = [self makeGoldPrimaryButtonWithTitle:@"Download from Steam" symbol:@"icloud.and.arrow.down" action:@selector(forceSteamSetupTapped)];
    [leftCol addArrangedSubview:self.forceSteamButton];

    // Unpack status view
    self.unpackCard = [UIView new];
    self.unpackCard.backgroundColor = [[UIColor blackColor] colorWithAlphaComponent:0.45];
    self.unpackCard.layer.cornerRadius = 12;
    self.unpackSpinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
    self.unpackSpinner.color = UIColor.whiteColor;
    self.unpackLabel = [UILabel new];
    self.unpackLabel.text = @"Preparing TESV.exe...";
    self.unpackLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightMedium];
    self.unpackLabel.textColor = UIColor.whiteColor;
    self.unpackLabel.numberOfLines = 0;
    self.retryUnpackButton = [self makeGlassButtonWithTitle:@"Retry Unpack" symbol:@"arrow.clockwise" action:@selector(retryUnpackTapped)];

    UIStackView *unpackRow = [[UIStackView alloc] initWithArrangedSubviews:@[self.unpackSpinner, self.unpackLabel]];
    unpackRow.axis = UILayoutConstraintAxisHorizontal;
    unpackRow.spacing = 10;
    unpackRow.alignment = UIStackViewAlignmentCenter;
    unpackRow.translatesAutoresizingMaskIntoConstraints = NO;
    [self.unpackCard addSubview:unpackRow];
    [NSLayoutConstraint activateConstraints:@[
        [unpackRow.topAnchor constraintEqualToAnchor:self.unpackCard.topAnchor constant:12],
        [unpackRow.bottomAnchor constraintEqualToAnchor:self.unpackCard.bottomAnchor constant:-12],
        [unpackRow.leadingAnchor constraintEqualToAnchor:self.unpackCard.leadingAnchor constant:14],
        [unpackRow.trailingAnchor constraintEqualToAnchor:self.unpackCard.trailingAnchor constant:-14],
    ]];
    [leftCol addArrangedSubview:self.unpackCard];
    [leftCol addArrangedSubview:self.retryUnpackButton];

    // ASTC one-time optimization card
    self.astcCard = [UIView new];
    self.astcCard.backgroundColor = [[UIColor blackColor] colorWithAlphaComponent:0.55];
    self.astcCard.layer.cornerRadius = 14;
    self.astcCard.layer.borderWidth = 1.0;
    self.astcCard.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.18].CGColor;
    self.astcTitleLabel = [UILabel new];
    self.astcTitleLabel.text = @"Optimizing Textures";
    self.astcTitleLabel.font = [UIFont systemFontOfSize:16 weight:UIFontWeightBold];
    self.astcTitleLabel.textColor = UIColor.whiteColor;
    self.astcStatusLabel = [UILabel new];
    self.astcStatusLabel.text = @"Preparing one-time ASTC texture cache...";
    self.astcStatusLabel.font = [UIFont systemFontOfSize:13 weight:UIFontWeightMedium];
    self.astcStatusLabel.textColor = [UIColor colorWithWhite:0.90 alpha:1.0];
    self.astcStatusLabel.numberOfLines = 0;
    self.astcProgressView = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    self.astcProgressView.progressTintColor = [UIColor colorWithRed:0.83 green:0.62 blue:0.30 alpha:1.0];
    self.astcProgressView.trackTintColor = [UIColor colorWithWhite:1.0 alpha:0.18];
    self.astcDetailLabel = [UILabel new];
    self.astcDetailLabel.font = [UIFont monospacedDigitSystemFontOfSize:11.5 weight:UIFontWeightRegular];
    self.astcDetailLabel.textColor = [UIColor colorWithWhite:0.72 alpha:1.0];
    self.astcDetailLabel.lineBreakMode = NSLineBreakByTruncatingMiddle;
    self.astcSkipButton = [self makeGlassButtonWithTitle:@"Skip for Now" symbol:@"forward.fill" action:@selector(skipAstcTapped)];
    UIStackView *astcStack = [[UIStackView alloc] initWithArrangedSubviews:@[
        self.astcTitleLabel, self.astcStatusLabel, self.astcProgressView, self.astcDetailLabel, self.astcSkipButton
    ]];
    astcStack.axis = UILayoutConstraintAxisVertical;
    astcStack.spacing = 8;
    astcStack.translatesAutoresizingMaskIntoConstraints = NO;
    [self.astcCard addSubview:astcStack];
    [NSLayoutConstraint activateConstraints:@[
        [astcStack.topAnchor constraintEqualToAnchor:self.astcCard.topAnchor constant:14],
        [astcStack.bottomAnchor constraintEqualToAnchor:self.astcCard.bottomAnchor constant:-14],
        [astcStack.leadingAnchor constraintEqualToAnchor:self.astcCard.leadingAnchor constant:14],
        [astcStack.trailingAnchor constraintEqualToAnchor:self.astcCard.trailingAnchor constant:-14],
    ]];
    [leftCol addArrangedSubview:self.astcCard];

    // --- Right Steam Card ---
    UIBlurEffect *blur = [UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemUltraThinMaterialDark];
    self.steamCard = [[UIVisualEffectView alloc] initWithEffect:blur];
    self.steamCard.layer.cornerRadius = 18;
    self.steamCard.layer.masksToBounds = YES;
    self.steamCard.layer.borderWidth = 1.0;
    self.steamCard.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.20].CGColor;
    self.steamCard.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:self.steamCard];

    UIStackView *cardStack = [UIStackView new];
    cardStack.axis = UILayoutConstraintAxisVertical;
    cardStack.alignment = UIStackViewAlignmentCenter;
    cardStack.spacing = 10;
    cardStack.translatesAutoresizingMaskIntoConstraints = NO;
    [self.steamCard.contentView addSubview:cardStack];

    self.steamCardTitle = [UILabel new];
    self.steamCardTitle.font = [UIFont systemFontOfSize:18 weight:UIFontWeightBold];
    self.steamCardTitle.textColor = UIColor.whiteColor;
    self.steamCardTitle.text = @"Sign In with Steam";
    self.steamCardTitle.textAlignment = NSTextAlignmentCenter;

    self.qrFrameView = [UIView new];
    self.qrFrameView.backgroundColor = UIColor.whiteColor;
    self.qrFrameView.layer.cornerRadius = 12;
    self.qrFrameView.translatesAutoresizingMaskIntoConstraints = NO;

    self.qrImageView = [UIImageView new];
    self.qrImageView.contentMode = UIViewContentModeScaleAspectFit;
    self.qrImageView.translatesAutoresizingMaskIntoConstraints = NO;
    [self.qrFrameView addSubview:self.qrImageView];

    self.steamSpinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleLarge];
    self.steamSpinner.color = [UIColor colorWithRed:0.85 green:0.67 blue:0.38 alpha:1.0];

    self.steamStatusLabel = [UILabel new];
    self.steamStatusLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightMedium];
    self.steamStatusLabel.textColor = [UIColor colorWithWhite:0.92 alpha:1.0];
    self.steamStatusLabel.numberOfLines = 0;
    self.steamStatusLabel.textAlignment = NSTextAlignmentCenter;

    self.downloadProgressView = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    self.downloadProgressView.progressTintColor = [UIColor colorWithRed:0.83 green:0.62 blue:0.30 alpha:1.0];
    self.downloadProgressView.trackTintColor = [UIColor colorWithWhite:1.0 alpha:0.18];
    self.downloadProgressView.translatesAutoresizingMaskIntoConstraints = NO;

    self.downloadDetailLabel = [UILabel new];
    self.downloadDetailLabel.font = [UIFont monospacedDigitSystemFontOfSize:12.5 weight:UIFontWeightRegular];
    self.downloadDetailLabel.textColor = [UIColor colorWithWhite:0.78 alpha:1.0];
    self.downloadDetailLabel.numberOfLines = 2;
    self.downloadDetailLabel.textAlignment = NSTextAlignmentCenter;

    self.refreshQRButton = [self makeGlassButtonWithTitle:@"Refresh QR" symbol:@"qrcode" action:@selector(refreshQRTapped)];
    self.openSteamAppButton = [self makeGoldPrimaryButtonWithTitle:@"Open in Steam App" symbol:@"arrow.up.forward.app" action:@selector(openSteamAppTapped)];
    self.tryAnotherAccountButton = [self makeGlassButtonWithTitle:@"Try Another Account" symbol:@"person.crop.circle.badge.xmark" action:@selector(refreshQRTapped)];
    self.retryDownloadButton = [self makeGoldPrimaryButtonWithTitle:@"Retry Download" symbol:@"arrow.clockwise" action:@selector(retryDownloadTapped)];
    self.cancelDownloadButton = [self makeGlassButtonWithTitle:@"Cancel" symbol:@"xmark" action:@selector(cancelDownloadTapped)];
    self.cancelCloudAuthButton = [self makeGlassButtonWithTitle:@"Cancel" symbol:@"xmark" action:@selector(cancelCloudAuthTapped)];

    UIStackView *qrButtonRow = [[UIStackView alloc] initWithArrangedSubviews:@[self.refreshQRButton, self.openSteamAppButton]];
    qrButtonRow.axis = UILayoutConstraintAxisHorizontal;
    qrButtonRow.spacing = 8;
    qrButtonRow.distribution = UIStackViewDistributionFillEqually;
    qrButtonRow.translatesAutoresizingMaskIntoConstraints = NO;

    [cardStack addArrangedSubview:self.steamCardTitle];
    [cardStack addArrangedSubview:self.qrFrameView];
    [cardStack addArrangedSubview:self.steamSpinner];
    [cardStack addArrangedSubview:self.steamStatusLabel];
    [cardStack addArrangedSubview:self.downloadProgressView];
    [cardStack addArrangedSubview:self.downloadDetailLabel];
    [cardStack addArrangedSubview:qrButtonRow];
    [cardStack addArrangedSubview:self.tryAnotherAccountButton];
    [cardStack addArrangedSubview:self.retryDownloadButton];
    [cardStack addArrangedSubview:self.cancelDownloadButton];
    [cardStack addArrangedSubview:self.cancelCloudAuthButton];

    [NSLayoutConstraint activateConstraints:@[
        // Left column anchors (landscape-first)
        [leftCol.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:32],
        [leftCol.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
        [leftCol.topAnchor constraintGreaterThanOrEqualToAnchor:safe.topAnchor constant:16],
        [leftCol.bottomAnchor constraintLessThanOrEqualToAnchor:safe.bottomAnchor constant:-16],
        [leftCol.widthAnchor constraintLessThanOrEqualToConstant:350],
        [leftCol.widthAnchor constraintEqualToAnchor:safe.widthAnchor multiplier:0.36],

        // Right Steam card
        [self.steamCard.leadingAnchor constraintGreaterThanOrEqualToAnchor:leftCol.trailingAnchor constant:28],
        [self.steamCard.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-28],
        [self.steamCard.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
        [self.steamCard.topAnchor constraintGreaterThanOrEqualToAnchor:safe.topAnchor constant:16],
        [self.steamCard.bottomAnchor constraintLessThanOrEqualToAnchor:safe.bottomAnchor constant:-16],
        [self.steamCard.widthAnchor constraintLessThanOrEqualToConstant:400],
        [self.steamCard.widthAnchor constraintGreaterThanOrEqualToConstant:300],

        // Card inner layout
        [cardStack.topAnchor constraintEqualToAnchor:self.steamCard.contentView.topAnchor constant:20],
        [cardStack.bottomAnchor constraintEqualToAnchor:self.steamCard.contentView.bottomAnchor constant:-20],
        [cardStack.leadingAnchor constraintEqualToAnchor:self.steamCard.contentView.leadingAnchor constant:20],
        [cardStack.trailingAnchor constraintEqualToAnchor:self.steamCard.contentView.trailingAnchor constant:-20],

        [self.qrFrameView.widthAnchor constraintEqualToConstant:176],
        [self.qrFrameView.heightAnchor constraintEqualToConstant:176],
        [self.qrImageView.topAnchor constraintEqualToAnchor:self.qrFrameView.topAnchor constant:6],
        [self.qrImageView.bottomAnchor constraintEqualToAnchor:self.qrFrameView.bottomAnchor constant:-6],
        [self.qrImageView.leadingAnchor constraintEqualToAnchor:self.qrFrameView.leadingAnchor constant:6],
        [self.qrImageView.trailingAnchor constraintEqualToAnchor:self.qrFrameView.trailingAnchor constant:-6],

        [self.downloadProgressView.widthAnchor constraintEqualToAnchor:cardStack.widthAnchor],
        [qrButtonRow.widthAnchor constraintEqualToAnchor:cardStack.widthAnchor],
        [self.tryAnotherAccountButton.widthAnchor constraintEqualToAnchor:cardStack.widthAnchor],
        [self.retryDownloadButton.widthAnchor constraintEqualToAnchor:cardStack.widthAnchor],
        [self.cancelDownloadButton.widthAnchor constraintEqualToAnchor:cardStack.widthAnchor],
        [self.cancelCloudAuthButton.widthAnchor constraintEqualToAnchor:cardStack.widthAnchor],
    ]];
}

#pragma mark - State Management & Refresh

- (void)refreshGameState {
    NSString *detail = nil;
    self.gameState = FNVLauncherInspectGameRoot(self.gameRoot, self.expectedExeSHA256, &detail);
    self.stateDetailMessage = detail;

    if (self.gameState == FNVLauncherGameStateReady) {
        self.steamSetupActive = NO;
        [self stopQRPolling];
        [self.steamClient disconnect];
        if (self.prepareCallback) self.prepareCallback(self.gameRoot);
        [self updateFooterSummary];
        const char *rootPath = self.gameRoot.fileSystemRepresentation;
        if (FNVDeviceNeedsASTCTextureCache() && !self.astcSkipped && !self.astcBuilding &&
            rootPath && astc_cache_has_bsa_textures(rootPath) && !astc_cache_is_ready(rootPath)) {
            [self startASTCOptimization];
        } else {
            [self maybeStartShaderOptimization];
        }
    }

    [self applyVisibleUIForState];

    if (self.gameState == FNVLauncherGameStateMissingGame && !self.steamSetupActive && !self.downloader) {
        [self startSteamQRFlow];
    } else if (self.gameState == FNVLauncherGameStateNeedsUnpack && !self.unpackingInFlight) {
        [self performAutoUnpack];
    }
}

- (void)updateFooterSummary {
    FNVSettings *s = FNVSettings.shared;
    NSString *presetName = s.gameGraphics ? FNVQualityPresetName([s.gameGraphics matchAtLaunch:NO].preset) : @"Default";
    NSString *scaleStr = [NSString stringWithFormat:@"%ld%% scale", (long)s.renderScalePct];
    FNVSteamCloud *cloud = [FNVSteamCloud shared];
    NSString *cloudStr = cloud.isSignedIn ? @" · Steam Cloud" : @"";
    const char *rootPath = self.gameRoot.fileSystemRepresentation;
    NSString *astcStr = (rootPath && astc_cache_is_ready(rootPath)) ? @" · ASTC cache" : @"";
    NSString *shaderStr = FNVShaderPrewarmIsReady(self.gameRoot) ? @" · Shader cache" : @"";
    self.footerSummaryLabel.text = [NSString stringWithFormat:@"Skyrim ready · Graphics: %@ (%@)%@%@%@", presetName, scaleStr, cloudStr, astcStr, shaderStr];
}

- (void)applyVisibleUIForState {
    BOOL ready = (self.gameState == FNVLauncherGameStateReady && !self.steamSetupActive);
    BOOL optimizing = (ready && (self.astcBuilding || self.shaderBuilding));
    BOOL unpacking = (self.gameState == FNVLauncherGameStateNeedsUnpack && !self.steamSetupActive);
    BOOL mismatch = (self.gameState == FNVLauncherGameStateHashMismatch && !self.steamSetupActive);
    BOOL showSteamCard = (self.gameState == FNVLauncherGameStateMissingGame || self.steamSetupActive);

    self.menuStack.hidden = !ready || optimizing;
    self.astcCard.hidden = !optimizing;
    self.unpackCard.hidden = !unpacking;
    self.retryUnpackButton.hidden = !(unpacking && !self.unpackingInFlight);
    self.guideLabel.hidden = !(mismatch || showSteamCard);
    self.recheckButton.hidden = self.steamCloudAuthOnly || !(mismatch || showSteamCard);
    self.forceSteamButton.hidden = !mismatch;
    self.steamCard.hidden = !showSteamCard;

    if (mismatch) {
        self.guideLabel.text = [NSString stringWithFormat:
            @"%@\n\nReplace TESV.exe in Documents/Skyrim or sign in to Steam to download a matching copy.",
            self.stateDetailMessage ?: @"TESV.exe version mismatch."];
    } else if (self.steamCloudAuthOnly && showSteamCard) {
        self.guideLabel.text =
            @"Scan the QR code with the Steam Mobile App (or tap Open in Steam App) to enable automatic Steam Cloud save sync.";
    } else if (showSteamCard) {
        self.guideLabel.text =
            @"Install Skyrim (2011) in either way:\n\n"
            @"• Steam QR: Scan the code with the Steam Mobile App (or tap Open in Steam App) to verify ownership and download.\n\n"
            @"• Manual PC Copy (no Steam sign-in): Transfer your own purchased PC copy of Skyrim (2011) into Files → On My iPad / iPhone → Skyrim (Documents/Skyrim), then tap Recheck Folder.";
    }

    if (unpacking && self.unpackingInFlight) {
        [self.unpackSpinner startAnimating];
    } else {
        [self.unpackSpinner stopAnimating];
    }

    if (showSteamCard) {
        [self applySteamCardPhaseUI];
    }
}

- (void)applySteamCardPhaseUI {
    FNVSteamPanelPhase p = self.steamPanelPhase;
    self.qrFrameView.hidden = (p != FNVSteamPanelQR);
    self.refreshQRButton.hidden = (p != FNVSteamPanelQR);
    self.openSteamAppButton.hidden = (p != FNVSteamPanelQR || !self.qrSession.challengeURL.length);
    self.steamSpinner.hidden = (p != FNVSteamPanelVerifying);
    if (p == FNVSteamPanelVerifying) [self.steamSpinner startAnimating];
    else [self.steamSpinner stopAnimating];

    self.downloadProgressView.hidden = (p != FNVSteamPanelDownloading);
    self.downloadDetailLabel.hidden = (p != FNVSteamPanelDownloading);
    self.cancelDownloadButton.hidden = (p != FNVSteamPanelDownloading);
    self.tryAnotherAccountButton.hidden = !(p == FNVSteamPanelNotOwned || (p == FNVSteamPanelError && !self.steamCloudAuthOnly));
    self.retryDownloadButton.hidden = !(p == FNVSteamPanelError && self.lastAuth != nil && !self.steamCloudAuthOnly);
    self.cancelCloudAuthButton.hidden = !(self.steamCloudAuthOnly && p != FNVSteamPanelDownloading);
}

#pragma mark - Ready Actions

- (void)playTapped {
    if (self.playCallback) self.playCallback();
}

- (void)graphicsTapped {
    FNVSettingsViewController *vc = [[FNVSettingsViewController alloc] initWithMode:FNVSettingsModeLauncher];
    __weak typeof(self) weakSelf = self;
    vc.steamCloudSignedInProvider = ^BOOL{
        return [FNVSteamCloud shared].isSignedIn;
    };
    vc.steamCloudStatusProvider = ^NSString *{
        FNVSteamCloud *cloud = [FNVSteamCloud shared];
        NSString *acct = cloud.signedInAccountName;
        NSString *prefix = acct.length ? [NSString stringWithFormat:@"Signed in as %@ · ", acct] : @"";
        return [NSString stringWithFormat:@"%@%@\nSaves sync automatically so they persist even if you reinstall the app.",
                prefix, cloud.lastSyncSummary];
    };
    vc.onSteamCloudSignIn = ^{
        [weakSelf dismissViewControllerAnimated:YES completion:^{
            [weakSelf startSteamCloudQRSignIn];
        }];
    };
    vc.onSteamCloudSyncNow = ^(void (^done)(void)) {
        [[FNVSteamCloud shared] syncNowWithCompletion:^(FNVSteamCloudSyncReport *report) {
            (void)report;
            [weakSelf updateFooterSummary];
            if (done) done();
        }];
    };
    vc.onSteamCloudSignOut = ^{
        [[FNVSteamCloud shared] signOut];
        [weakSelf updateFooterSummary];
    };
    vc.onDismiss = ^{ [weakSelf updateFooterSummary]; };
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:vc];
    nav.modalPresentationStyle = UIModalPresentationFormSheet;
    [self presentViewController:nav animated:YES completion:nil];
}

- (void)modsTapped {
    FNVModsPlaceholderViewController *mods = [[FNVModsPlaceholderViewController alloc] initWithGameRoot:self.gameRoot];
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:mods];
    nav.modalPresentationStyle = UIModalPresentationFormSheet;
    [self presentViewController:nav animated:YES completion:nil];
}

- (void)recheckTapped {
    self.steamSetupActive = NO;
    [self refreshGameState];
}

- (void)forceSteamSetupTapped {
    self.steamCloudAuthOnly = NO;
    self.steamSetupActive = YES;
    [self startSteamQRFlow];
}

- (void)startSteamCloudQRSignIn {
    self.steamCloudAuthOnly = YES;
    [self startSteamQRFlow];
}

- (void)cancelCloudAuthTapped {
    [self stopQRPolling];
    [self.steamClient disconnect];
    self.steamCloudAuthOnly = NO;
    self.steamSetupActive = NO;
    [self refreshGameState];
}

- (void)retryUnpackTapped {
    [self performAutoUnpack];
}

- (void)skipAstcTapped {
    if (self.astcBuilding) {
        _astcCancelFlag = 1;
        self.astcSkipped = YES;
        self.astcBuilding = NO;
        UIApplication.sharedApplication.idleTimerDisabled = NO;
        [self maybeStartShaderOptimization];
    } else if (self.shaderBuilding) {
        _shaderCancelFlag = 1;
        self.shaderSkipped = YES;
        self.shaderBuilding = NO;
        UIApplication.sharedApplication.idleTimerDisabled = NO;
    }
    [self updateFooterSummary];
    [self applyVisibleUIForState];
}

- (void)startASTCOptimization {
    if (self.astcBuilding) return;
    _astcCancelFlag = 0;
    self.astcBuilding = YES;
    UIApplication.sharedApplication.idleTimerDisabled = YES;
    self.astcTitleLabel.text = @"Optimizing Textures";
    self.astcProgressView.progress = 0.0f;
    self.astcStatusLabel.text = @"Optimizing textures for this iPad (one-time)...";
    self.astcDetailLabel.text = @"Scanning BSA archives...";
    [self applyVisibleUIForState];

    NSURL *root = self.gameRoot;
    FNVAstcProgressBox *box = (FNVAstcProgressBox *)calloc(1, sizeof(FNVAstcProgressBox));
    box->vc = self;
    __weak typeof(self) weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        char errBuf[256] = {0};
        volatile int dummyCancel = 0;
        FNVLauncherViewController *strongInit = weakSelf;
        volatile int *cancelPtr = strongInit ? &strongInit->_astcCancelFlag : &dummyCancel;
        int ok = astc_cache_build(root.fileSystemRepresentation, cancelPtr, FNVLauncherAstcProgress, box, errBuf, sizeof(errBuf));
        NSString *errMsg = (!ok && errBuf[0]) ? [NSString stringWithUTF8String:errBuf] : nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            free(box);
            FNVLauncherViewController *s = weakSelf;
            if (!s) return;
            s.astcBuilding = NO;
            UIApplication.sharedApplication.idleTimerDisabled = NO;
            if (!ok) {
                s.astcSkipped = YES;
                if (errMsg.length && !s->_astcCancelFlag) {
                    NSLog(@"[launcher] ASTC optimization skipped: %@", errMsg);
                }
            }
            [s updateFooterSummary];
            [s maybeStartShaderOptimization];
            [s applyVisibleUIForState];
        });
    });
}

- (void)maybeStartShaderOptimization {
    if (self.gameState != FNVLauncherGameStateReady || self.steamSetupActive) return;
    if (self.astcBuilding || self.shaderBuilding || self.shaderSkipped) return;
    if (!FNVShaderPrewarmNeedsRun(self.gameRoot)) return;
    [self startShaderOptimization];
}

- (void)startShaderOptimization {
    if (self.shaderBuilding) return;
    _shaderCancelFlag = 0;
    self.shaderBuilding = YES;
    UIApplication.sharedApplication.idleTimerDisabled = YES;
    self.astcTitleLabel.text = @"Optimizing Shaders";
    self.astcProgressView.progress = 0.0f;
    self.astcStatusLabel.text = @"Precompiling shaders for smooth gameplay (one-time)...";
    self.astcDetailLabel.text = @"Scanning shader archives...";
    [self applyVisibleUIForState];

    NSURL *root = self.gameRoot;
    __weak typeof(self) weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError *err = nil;
        BOOL ok = FNVShaderPrewarmRun(root, &self->_shaderCancelFlag, ^(NSUInteger done, NSUInteger total, NSUInteger compiled, NSString *phase) {
            (void)compiled;
            dispatch_async(dispatch_get_main_queue(), ^{
                FNVLauncherViewController *s = weakSelf;
                if (!s || !s.shaderBuilding) return;
                float frac = total > 0 ? (float)done / (float)total : 0.0f;
                s.astcProgressView.progress = MIN(1.0f, MAX(0.0f, frac));
                s.astcStatusLabel.text = total > 0
                    ? [NSString stringWithFormat:@"Precompiling shaders for smooth gameplay (%lu / %lu)...",
                       (unsigned long)done, (unsigned long)total]
                    : (phase ?: @"Scanning shader archives...");
                if (total > 0) {
                    s.astcDetailLabel.text = [NSString stringWithFormat:@"%u%% complete · prevents mid-combat shader hitches",
                                              (unsigned)(frac * 100.0f + 0.5f)];
                } else {
                    s.astcDetailLabel.text = phase ?: @"";
                }
            });
        }, &err);
        dispatch_async(dispatch_get_main_queue(), ^{
            FNVLauncherViewController *s = weakSelf;
            if (!s) return;
            s.shaderBuilding = NO;
            UIApplication.sharedApplication.idleTimerDisabled = NO;
            if (!ok) {
                s.shaderSkipped = YES;
                if (err && !s->_shaderCancelFlag) {
                    NSLog(@"[launcher] Shader prewarm skipped: %@", err.localizedDescription);
                }
            }
            [s updateFooterSummary];
            [s applyVisibleUIForState];
        });
    });
}

- (void)performAutoUnpack {
    if (self.unpackingInFlight) return;
    self.unpackingInFlight = YES;
    self.unpackLabel.text = @"Unpacking SteamStub protection on TESV.exe...";
    [self applyVisibleUIForState];

    NSURL *root = self.gameRoot;
    __weak typeof(self) weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *exePath = [root URLByAppendingPathComponent:@"TESV.exe"].path;
        NSString *bakPath = [root URLByAppendingPathComponent:@"TESV.exe.og"].path;
        NSString *tmpPath = [root URLByAppendingPathComponent:@"TESV.exe.unpacked"].path;
        if (![fm fileExistsAtPath:bakPath]) {
            [fm copyItemAtPath:exePath toPath:bakPath error:NULL];
        }
        char errBuf[256] = {0};
        BOOL ok = fnv_steamstub_unpack_file(exePath.fileSystemRepresentation,
                                            tmpPath.fileSystemRepresentation,
                                            errBuf, sizeof(errBuf));
        NSString *errText = ok ? nil : [NSString stringWithUTF8String:errBuf];
        if (ok && rename(tmpPath.fileSystemRepresentation, exePath.fileSystemRepresentation) != 0) {
            ok = NO;
            errText = [NSString stringWithFormat:@"Could not replace TESV.exe (%s)", strerror(errno)];
            [fm removeItemAtPath:tmpPath error:NULL];
        }
            dispatch_async(dispatch_get_main_queue(), ^{
            __strong typeof(weakSelf) s = weakSelf;
            if (!s) return;
            s.unpackingInFlight = NO;
            if (ok) {
                [fm removeItemAtURL:[root URLByAppendingPathComponent:@".steam_download_state.json"] error:NULL];
                [s refreshGameState];
            } else {
                s.unpackLabel.text = errText ?: @"Could not unpack TESV.exe.";
                [s applyVisibleUIForState];
            }
        });
    });
}

#pragma mark - Steam QR Auth & Download Flow

- (void)stopQRPolling {
    [self.qrPollTimer invalidate];
    self.qrPollTimer = nil;
    self.qrPollInFlight = NO;
}

- (void)startSteamQRFlow {
    self.steamSetupActive = YES;
    [self stopQRPolling];
    [self.downloader cancel];
    self.downloader = nil;
    self.lastOwnership = nil;
    self.qrSession = nil;

    [self.steamClient disconnect];
    self.steamClient = [FNVSteamClient new];

    self.steamPanelPhase = FNVSteamPanelVerifying;
    self.steamCardTitle.text = self.steamCloudAuthOnly ? @"Sign In for Steam Cloud" : @"Sign In with Steam";
    self.steamStatusLabel.text = @"Requesting Steam QR login session...";
    [self applyVisibleUIForState];

    __weak typeof(self) weakSelf = self;
    [self.steamClient beginQRAuthSessionWithCompletion:^(FNVSteamQRSession *session, NSError *error) {
        __strong typeof(weakSelf) s = weakSelf;
        if (!s || !s.steamSetupActive) return;
        if (error || !session) {
            s.steamPanelPhase = FNVSteamPanelError;
            s.steamCardTitle.text = @"Steam Connection Error";
            s.steamStatusLabel.text = error.localizedDescription ?: @"Could not start Steam QR login.";
            [s applyVisibleUIForState];
            return;
        }
        [s displayQRSession:session];
    }];
}

- (void)displayQRSession:(FNVSteamQRSession *)session {
    self.qrSession = session;
    self.steamPanelPhase = FNVSteamPanelQR;
    self.steamCardTitle.text = self.steamCloudAuthOnly ? @"Sign In for Steam Cloud" : @"Sign In with Steam";
    self.steamStatusLabel.text = @"Scan with the Steam Mobile App to sign in.";
    self.qrImageView.image = FNVQRCodeImageForString(session.challengeURL, 320);
    [self applyVisibleUIForState];

    [self stopQRPolling];
    __weak typeof(self) weakSelf = self;
    self.qrPollTimer = [NSTimer scheduledTimerWithTimeInterval:session.pollInterval
                                                       repeats:YES
                                                         block:^(NSTimer *timer) {
        (void)timer;
        [weakSelf pollQRSessionTick];
    }];
}

- (void)pollQRSessionTick {
    if (!self.qrSession || self.qrPollInFlight || self.steamPanelPhase != FNVSteamPanelQR) return;
    self.qrPollInFlight = YES;

    __weak typeof(self) weakSelf = self;
    [self.steamClient pollQRAuthSession:self.qrSession
                             completion:^(FNVSteamQRSession *updated,
                                          FNVSteamAuthResult *auth,
                                          BOOL remoteInteraction,
                                          BOOL expired,
                                          NSError *error) {
        __strong typeof(weakSelf) s = weakSelf;
        if (!s) return;
        s.qrPollInFlight = NO;
        if (s.steamPanelPhase != FNVSteamPanelQR) return;

        if (expired) {
            [s stopQRPolling];
            s.steamStatusLabel.text = @"QR code expired. Tap Refresh QR to generate a new one.";
            return;
        }
        if (error) {
            // Transient poll error; keep status visible and allow retry on next tick
            s.steamStatusLabel.text = error.localizedDescription;
            return;
        }
        if (updated) {
            s.qrSession = updated;
            s.qrImageView.image = FNVQRCodeImageForString(updated.challengeURL, 320);
            [s applyVisibleUIForState];
        }
        if (auth) {
            [s stopQRPolling];
            [s verifyOwnershipWithAuth:auth];
            return;
        }
        if (remoteInteraction) {
            s.steamStatusLabel.text = @"Scan detected — confirm sign-in in your Steam Mobile App...";
        }
    }];
}

- (void)refreshQRTapped {
    [self startSteamQRFlow];
}

- (void)openSteamAppTapped {
    if (!self.qrSession.challengeURL.length) return;
    NSURL *url = [NSURL URLWithString:self.qrSession.challengeURL];
    if (url) [UIApplication.sharedApplication openURL:url options:@{} completionHandler:nil];
}

- (void)verifyOwnershipWithAuth:(FNVSteamAuthResult *)auth {
    self.lastAuth = auth;

    if (self.steamCloudAuthOnly) {
        [FNVSteamAuthStore saveAuth:auth];
        [self.steamClient disconnect];
        self.steamPanelPhase = FNVSteamPanelVerifying;
        self.steamCardTitle.text = auth.accountName.length
            ? [NSString stringWithFormat:@"Signed in as %@", auth.accountName]
            : @"Steam Cloud";
        self.steamStatusLabel.text = @"Syncing Skyrim saves with Steam Cloud...";
        [self applyVisibleUIForState];

        __weak typeof(self) weakSelf = self;
        [[FNVSteamCloud shared] syncNowWithCompletion:^(FNVSteamCloudSyncReport *report) {
            (void)report;
            __strong typeof(weakSelf) s = weakSelf;
            if (!s) return;
            s.steamCloudAuthOnly = NO;
            s.steamSetupActive = NO;
            [s refreshGameState];
        }];
        return;
    }

    self.steamPanelPhase = FNVSteamPanelVerifying;
    self.steamCardTitle.text = auth.accountName.length
        ? [NSString stringWithFormat:@"Signed in as %@", auth.accountName]
        : @"Verifying Account";
    self.steamStatusLabel.text = @"Checking Skyrim (2011) license...";
    [self applyVisibleUIForState];

    __weak typeof(self) weakSelf = self;
    [self.steamClient verifySkyrimOwnershipWithAuth:auth
                                      statusHandler:^(NSString *status) {
        __strong typeof(weakSelf) s = weakSelf;
        if (s && s.steamPanelPhase == FNVSteamPanelVerifying) {
            s.steamStatusLabel.text = status;
        }
    } completion:^(FNVSteamOwnershipResult *result, NSError *error) {
        __strong typeof(weakSelf) s = weakSelf;
        if (!s) return;
        if (error || !result) {
            s.steamPanelPhase = FNVSteamPanelError;
            s.steamCardTitle.text = @"Verification Failed";
            s.steamStatusLabel.text = error.localizedDescription ?: @"Could not verify Steam account.";
            [s applyVisibleUIForState];
            return;
        }
        if (!result.ownsSkyrim2011) {
            s.lastAuth = nil;
            s.steamPanelPhase = FNVSteamPanelNotOwned;
            s.steamCardTitle.text = @"Skyrim (2011) Not Owned";
            s.steamStatusLabel.text = [NSString stringWithFormat:
                @"%@\n\nNote: The Elder Scrolls V: Skyrim (2011, AppID 72850) is required; Skyrim Special Edition (489830) is a separate Steam product.",
                result.detailMessage];
            [s applyVisibleUIForState];
            return;
        }
        [FNVSteamAuthStore saveAuth:auth];
        s.lastOwnership = result;
        [s beginGameDownloadWithOwnership:result];
    }];
}

- (void)beginGameDownloadWithOwnership:(FNVSteamOwnershipResult *)ownership {
    self.steamPanelPhase = FNVSteamPanelDownloading;
    self.steamCardTitle.text = @"Downloading Skyrim";
    self.steamStatusLabel.text = @"Preparing download...";
    self.downloadProgressView.progress = 0.0f;
    self.downloadDetailLabel.text = @"";
    [self applyVisibleUIForState];

    self.downloader = [[FNVSteamDownloader alloc] initWithSteamClient:self.steamClient gameRoot:self.gameRoot];
    __weak typeof(self) weakSelf = self;
    [self.downloader downloadDepots:ownership.depots
                             cellID:ownership.cellID
                    progressHandler:^(FNVSteamDownloadProgress *prog) {
        __strong typeof(weakSelf) s = weakSelf;
        if (!s || s.steamPanelPhase != FNVSteamPanelDownloading) return;
        s.steamStatusLabel.text = prog.totalDepots > 0
            ? [NSString stringWithFormat:@"%@ (Depot %u of %u)", prog.phase, prog.currentDepotIndex, prog.totalDepots]
            : prog.phase;
        if (prog.totalBytes > 0) {
            float frac = (float)((double)prog.bytesDownloaded / (double)prog.totalBytes);
            s.downloadProgressView.progress = MIN(1.0f, MAX(0.0f, frac));
            double doneMB = (double)prog.bytesDownloaded / (1024.0 * 1024.0);
            double totGB = (double)prog.totalBytes / (1024.0 * 1024.0 * 1024.0);
            double mbps = prog.bytesPerSecond / (1024.0 * 1024.0);
            NSString *fileShort = prog.currentFile.lastPathComponent ?: @"";
            s.downloadDetailLabel.text = [NSString stringWithFormat:
                @"%.0f MB / %.2f GB · %.1f MB/s\n%@", doneMB, totGB, mbps, fileShort];
        } else {
            s.downloadDetailLabel.text = prog.currentFile ?: @"";
        }
    } completion:^(BOOL success, NSError *error) {
        __strong typeof(weakSelf) s = weakSelf;
        if (!s) return;
        s.downloader = nil;
        if (success) {
            s.steamSetupActive = NO;
            [s refreshGameState];
            return;
        }
        s.steamPanelPhase = FNVSteamPanelError;
        s.steamCardTitle.text = @"Download Interrupted";
        s.steamStatusLabel.text = error.localizedDescription ?: @"Download did not finish.";
        [s applyVisibleUIForState];
    }];
}

- (void)retryDownloadTapped {
    if (!self.lastAuth) {
        [self startSteamQRFlow];
        return;
    }
    [self verifyOwnershipWithAuth:self.lastAuth];
}

- (void)cancelDownloadTapped {
    [self.downloader cancel];
}

@end
