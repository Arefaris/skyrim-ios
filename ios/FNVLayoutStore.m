#import "FNVLayoutStore.h"
#include "FNVDisplay.h"
#include <math.h>
#include <string.h>

NSNotificationName const FNVLayoutDidChangeNotification = @"FNVLayoutDidChange";

// Versioned so a future change of representation (say, per-set positions) can read the old
// one instead of guessing at it. The per-control keys below are the schema of v1.
static NSString *const kOverridesKey = @"fnv.layout.overrides.v1";
static NSString *const kKeyX = @"x", *const kKeyY = @"y", *const kKeySize = @"size";
static NSString *const kKeyHidePlay = @"hidePlay", *const kKeyHideMenu = @"hideMenu";

static const CGFloat kSizeLo = 0.5, kSizeHi = 2.0;           // free controls
static const CGFloat kAnchoredSizeLo = 0.7, kAnchoredSizeHi = 1.4;   // see FNVControlSizeRange

// ---- which control belongs where ----------------------------------------------------------
FNVLayoutSet FNVLayoutSetForMode(uint8_t mode) {
    return (mode & (FNVModeMenu | FNVModeJournal | FNVModeFrontend)) ? FNVLayoutSetMenu
                                                                      : FNVLayoutSetPlay;
}

BOOL FNVControlInSet(const FNVControl *c, FNVLayoutSet set) {
    uint8_t mask = set == FNVLayoutSetPlay ? FNVModePlay
                                           : (FNVModeMenu | FNVModeJournal | FNVModeFrontend);
    return (c->modes & mask) != 0;
}

BOOL FNVControlIsAnchored(const FNVControl *c) { return c->fx > 0; }

// Anything the frontend shows is a way through the intro videos or out of a sub-screen.
BOOL FNVControlIsEssential(const FNVControl *c) { return (c->modes & FNVModeFrontend) != 0; }

// A free control can be anything from half to double the table's size. An anchored one sits
// next to a glyph the game draws at a fixed size, so past roughly 1.4x it covers that glyph
// and below 0.7x it stops being a finger-sized target.
void FNVControlSizeRange(const FNVControl *c, CGFloat *lo, CGFloat *hi) {
    BOOL a = FNVControlIsAnchored(c);
    if (lo) *lo = a ? kAnchoredSizeLo : kSizeLo;
    if (hi) *hi = a ? kAnchoredSizeHi : kSizeHi;
}

// ---- placement ----------------------------------------------------------------------------
CGRect FNVLayoutImageRect(CGRect b) {
    unsigned ow = fnv_output_width(), oh = fnv_output_height();
    if (!ow || !oh || b.size.width <= 0 || b.size.height <= 0) return b;
    CGFloat aspect = (CGFloat)ow / (CGFloat)oh;
    CGFloat iw = b.size.width, ih = iw / aspect;
    if (ih > b.size.height) { ih = b.size.height; iw = ih * aspect; }
    return CGRectMake(b.origin.x + (b.size.width - iw) / 2,
                      b.origin.y + (b.size.height - ih) / 2, iw, ih);
}

// The expressions that used to live in layoutSubviews, moved here unchanged so the editor can
// ask for them too: bottom-right-relative points scaled by the global size, or a fraction of
// the picture for the controls that must line up with the game's own glyphs.
CGPoint FNVLayoutDefaultCenter(const FNVControl *c, FNVLayoutSpace sp) {
    if (c->fx > 0)
        return CGPointMake(CGRectGetMinX(sp.image) + sp.image.size.width * c->fx,
                           CGRectGetMinY(sp.image) + sp.image.size.height * c->fy);
    return CGPointMake(CGRectGetMaxX(sp.safe) - c->ax * sp.scale,
                       CGRectGetMaxY(sp.safe) - c->ay * sp.scale);
}

static CGFloat Clamp(CGFloat v, CGFloat lo, CGFloat hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Keep a disc of radius r wholly inside `safe`. If the area is smaller than the disc (a
// window being dragged very small) the disc is centred instead of being pushed out of range.
static CGPoint KeepInside(CGPoint p, CGFloat r, CGRect safe) {
    CGFloat minX = CGRectGetMinX(safe) + r, maxX = CGRectGetMaxX(safe) - r;
    CGFloat minY = CGRectGetMinY(safe) + r, maxY = CGRectGetMaxY(safe) - r;
    p.x = minX > maxX ? CGRectGetMidX(safe) : Clamp(p.x, minX, maxX);
    p.y = minY > maxY ? CGRectGetMidY(safe) : Clamp(p.y, minY, maxY);
    return p;
}

FNVPlacement FNVLayoutResolve(const FNVControl *c, FNVLayoutSet set, FNVLayoutSpace sp) {
    FNVControlOverride o = [FNVLayoutStore.shared overrideForControl:c];
    CGFloat lo, hi; FNVControlSizeRange(c, &lo, &hi);
    FNVPlacement out;
    out.radius = c->radius * sp.scale * Clamp(o.size, lo, hi);
    out.hidden = !FNVControlIsEssential(c) && (set == FNVLayoutSetPlay ? o.hiddenInPlay
                                                                       : o.hiddenInMenu);
    if (FNVControlIsAnchored(c)) {
        // Anchored to the picture, not to the safe area, and not clamped: it belongs where
        // the game's glyph is, even if that is partly outside a very small window.
        out.center = FNVLayoutDefaultCenter(c, sp);
    } else if (o.hasPosition) {
        out.center = KeepInside(CGPointMake(CGRectGetMinX(sp.safe) + sp.safe.size.width * o.fx,
                                            CGRectGetMinY(sp.safe) + sp.safe.size.height * o.fy),
                                out.radius, sp.safe);
    } else {
        // Defaults are clamped too. On the iPad this changes nothing, every table entry is
        // inside it; on a small Mac window the controls at 650 pt from the bottom used to
        // land above the top edge, out of reach.
        out.center = KeepInside(FNVLayoutDefaultCenter(c, sp), out.radius, sp.safe);
    }
    return out;
}

// ---- the store ----------------------------------------------------------------------------
static FNVControlOverride DefaultOverride(void) {
    return (FNVControlOverride){ NO, 0, 0, 1.0, NO, NO };
}

@implementation FNVLayoutStore {
    // id string -> {x, y, size, hidePlay, hideMenu}, only the keys that differ from default.
    NSMutableDictionary<NSString *, NSDictionary *> *_entries;
    BOOL _flushScheduled;
}

+ (instancetype)shared {
    static FNVLayoutStore *s; static dispatch_once_t once;
    dispatch_once(&once, ^{ s = [FNVLayoutStore new]; });
    return s;
}

- (instancetype)init {
    self = [super init];
    if (!self) return self;
    _entries = [NSMutableDictionary dictionary];
    // Defaults can hold anything if a previous build or a hand edit wrote it, so every value
    // is checked rather than trusted: wrong types and non-finite numbers are dropped, not
    // propagated into a frame.
    id raw = [NSUserDefaults.standardUserDefaults objectForKey:kOverridesKey];
    if ([raw isKindOfClass:NSDictionary.class]) {
        [(NSDictionary *)raw enumerateKeysAndObjectsUsingBlock:^(id k, id v, BOOL *stop) {
            if (![k isKindOfClass:NSString.class] || ![v isKindOfClass:NSDictionary.class]) return;
            NSDictionary *clean = [FNVLayoutStore sanitised:v];
            if (clean.count) _entries[k] = clean;
        }];
    }
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(flush)
        name:UIApplicationWillResignActiveNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(flush)
        name:UIApplicationWillTerminateNotification object:nil];
    return self;
}

+ (NSDictionary *)sanitised:(NSDictionary *)d {
    NSMutableDictionary *out = [NSMutableDictionary dictionary];
    NSNumber *x = d[kKeyX], *y = d[kKeyY], *z = d[kKeySize];
    if ([x isKindOfClass:NSNumber.class] && [y isKindOfClass:NSNumber.class] &&
        isfinite(x.doubleValue) && isfinite(y.doubleValue)) {
        out[kKeyX] = @(Clamp(x.doubleValue, 0, 1));
        out[kKeyY] = @(Clamp(y.doubleValue, 0, 1));
    }
    if ([z isKindOfClass:NSNumber.class] && isfinite(z.doubleValue))
        out[kKeySize] = @(Clamp(z.doubleValue, kSizeLo, kSizeHi));
    for (NSString *k in @[kKeyHidePlay, kKeyHideMenu])
        if ([d[k] isKindOfClass:NSNumber.class] && [d[k] boolValue]) out[k] = @YES;
    return out;
}

- (FNVControlOverride)overrideForControl:(const FNVControl *)c {
    FNVControlOverride o = DefaultOverride();
    NSDictionary *e = _entries[@(c->id)];
    if (!e) return o;
    if (e[kKeyX]) { o.hasPosition = YES; o.fx = [e[kKeyX] doubleValue]; o.fy = [e[kKeyY] doubleValue]; }
    if (e[kKeySize]) o.size = [e[kKeySize] doubleValue];
    o.hiddenInPlay = [e[kKeyHidePlay] boolValue];
    o.hiddenInMenu = [e[kKeyHideMenu] boolValue];
    return o;
}

- (void)setOverride:(FNVControlOverride)o forControl:(const FNVControl *)c {
    NSMutableDictionary *e = [NSMutableDictionary dictionary];
    // Anchored controls never carry a position, and essential ones never a hidden flag, even
    // if the caller supplies one: the resolver ignores them anyway, and leaving them out keeps
    // a stale value from coming alive if the table later changes a control's kind.
    if (o.hasPosition && !FNVControlIsAnchored(c) && isfinite(o.fx) && isfinite(o.fy)) {
        e[kKeyX] = @(Clamp(o.fx, 0, 1)); e[kKeyY] = @(Clamp(o.fy, 0, 1));
    }
    CGFloat lo, hi; FNVControlSizeRange(c, &lo, &hi);
    CGFloat size = isfinite(o.size) ? Clamp(o.size, lo, hi) : 1.0;
    if (fabs(size - 1.0) > 0.005) e[kKeySize] = @(size);
    if (!FNVControlIsEssential(c)) {
        if (o.hiddenInPlay) e[kKeyHidePlay] = @YES;
        if (o.hiddenInMenu) e[kKeyHideMenu] = @YES;
    }
    NSString *key = @(c->id);
    NSDictionary *old = _entries[key];
    if (e.count == 0) { if (!old) return; [_entries removeObjectForKey:key]; }
    else { if ([e isEqualToDictionary:old]) return; _entries[key] = e; }
    [self changed];
}

- (void)resetControl:(const FNVControl *)c { [self setOverride:DefaultOverride() forControl:c]; }

- (void)resetAll {
    if (!_entries.count) return;
    [_entries removeAllObjects];
    [self changed];
}

- (BOOL)hasAnyOverrides { return _entries.count > 0; }
- (BOOL)isModifiedControl:(const FNVControl *)c { return _entries[@(c->id)] != nil; }

- (void)changed {
    [NSNotificationCenter.defaultCenter postNotificationName:FNVLayoutDidChangeNotification object:self];
    if (_flushScheduled) return;
    _flushScheduled = YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.4 * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{ [self flush]; });
}

- (void)flush {
    _flushScheduled = NO;
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    if (_entries.count) [ud setObject:_entries forKey:kOverridesKey];
    else [ud removeObjectForKey:kOverridesKey];
}
@end
