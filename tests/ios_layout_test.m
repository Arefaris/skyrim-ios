// Checks the pieces of the settings work that do not need a screen: the override layer, the
// resolver the overlay and the editor share, the settings model, and the INI write that makes
// the render scale real. Built for Mac Catalyst (see ios_layout_test.py) because the store
// speaks CGRect/UIKit types, but it opens no window.
#import <UIKit/UIKit.h>
#import "FNVLayoutStore.h"
#import "FNVSettings.h"
#include "FNVDisplay.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

// FNVSettings asks whether a pad is connected. The real one lives in FNVPad.c, which drags in
// the whole input layer; the test only needs to say yes or no.
static int g_pad;
int fnv_pad_connected(void) { return g_pad; }

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d  ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (double)(b)) < 0.01)

static const FNVControl *Find(const char *id) {
    for (NSUInteger i = 0; i < kFNVControlCount; i++)
        if (!strcmp(kFNVControls[i].id, id)) return &kFNVControls[i];
    return NULL;
}

// What FNVGameplayTouchView.layoutSubviews computed before the resolver existed, kept here
// verbatim as the reference the defaults must still match.
static CGPoint OldCenter(const FNVControl *c, CGRect bounds, UIEdgeInsets in, CGRect img, CGFloat s) {
    CGFloat right = bounds.size.width - in.right, bottom = bounds.size.height - in.bottom;
    return c->fx > 0 ? CGPointMake(CGRectGetMinX(img) + img.size.width * c->fx,
                                   CGRectGetMinY(img) + img.size.height * c->fy)
                     : CGPointMake(right - c->ax * s, bottom - c->ay * s);
}

static FNVLayoutSpace Space(CGRect bounds, UIEdgeInsets in, CGFloat s) {
    return (FNVLayoutSpace){ UIEdgeInsetsInsetRect(bounds, in), FNVLayoutImageRect(bounds), s };
}

static void TestDefaultsUnchanged(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    CGRect bounds = CGRectMake(0, 0, 1194, 834);          // 11-inch iPad, landscape
    UIEdgeInsets in = UIEdgeInsetsMake(24, 0, 20, 0);
    for (CGFloat s = 0.6; s <= 1.61; s += 0.5) {
        FNVLayoutSpace sp = Space(bounds, in, s);
        for (NSUInteger i = 0; i < kFNVControlCount; i++) {
            const FNVControl *c = &kFNVControls[i];
            FNVPlacement p = FNVLayoutResolve(c, FNVLayoutSetPlay, sp);
            CGPoint old = OldCenter(c, bounds, in, sp.image, s);
            CGFloat r = c->radius * s;
            BOOL oldInside = c->fx > 0 || (old.x - r >= sp.safe.origin.x && old.y - r >= sp.safe.origin.y &&
                                           old.x + r <= CGRectGetMaxX(sp.safe) && old.y + r <= CGRectGetMaxY(sp.safe));
            if (oldInside) {
                CHECK(NEAR(p.center.x, old.x) && NEAR(p.center.y, old.y),
                      "%s default moved at scale %.1f: %.1f,%.1f vs %.1f,%.1f", c->id, s,
                      p.center.x, p.center.y, old.x, old.y);
            } else {
                // The table's own offsets pushed it off the screen (pov, journal and menu are
                // 650 pt up: out of reach on an 11-inch iPad at 1.6x). The resolver keeps it in.
                CHECK(p.center.x - r >= sp.safe.origin.x - 0.01 && p.center.y - r >= sp.safe.origin.y - 0.01 &&
                      p.center.x + r <= CGRectGetMaxX(sp.safe) + 0.01 && p.center.y + r <= CGRectGetMaxY(sp.safe) + 0.01,
                      "%s still off screen at scale %.1f", c->id, s);
            }
            CHECK(NEAR(p.radius, c->radius * s), "%s radius", c->id);
            CHECK(!p.hidden, "%s hidden by default", c->id);
        }
    }
}

static void TestMoveSurvivesResize(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    const FNVControl *jump = Find("jump");
    FNVControlOverride o = [st overrideForControl:jump];
    o.hasPosition = YES; o.fx = 0.25; o.fy = 0.75;
    [st setOverride:o forControl:jump];

    // iPad, a Mac window, and the iPad again rotated 180 degrees (insets swap sides).
    struct { CGRect b; UIEdgeInsets in; } cases[] = {
        { CGRectMake(0, 0, 1194, 834), UIEdgeInsetsMake(24, 0, 20, 0) },
        { CGRectMake(0, 0, 1024, 768), UIEdgeInsetsMake(28, 0, 0, 0) },
        { CGRectMake(0, 0, 1366, 1024), UIEdgeInsetsMake(0, 20, 20, 20) },
    };
    for (int k = 0; k < 3; k++) {
        FNVLayoutSpace sp = Space(cases[k].b, cases[k].in, 1.0);
        FNVPlacement p = FNVLayoutResolve(jump, FNVLayoutSetPlay, sp);
        CGFloat ex = CGRectGetMinX(sp.safe) + sp.safe.size.width * 0.25;
        CGFloat ey = CGRectGetMinY(sp.safe) + sp.safe.size.height * 0.75;
        CHECK(NEAR(p.center.x, ex) && NEAR(p.center.y, ey), "case %d: %.1f,%.1f want %.1f,%.1f",
              k, p.center.x, p.center.y, ex, ey);
    }
    // A very small window: the control must still be inside it, never outside.
    FNVLayoutSpace tiny = Space(CGRectMake(0, 0, 300, 200), UIEdgeInsetsZero, 1.0);
    o.fx = 1.0; o.fy = 1.0; [st setOverride:o forControl:jump];
    FNVPlacement p = FNVLayoutResolve(jump, FNVLayoutSetPlay, tiny);
    CHECK(p.center.x + p.radius <= 300.01 && p.center.y + p.radius <= 200.01 &&
          p.center.x - p.radius >= -0.01 && p.center.y - p.radius >= -0.01, "tiny window escape");
    // A control bigger than the area is centred, not flung out of range.
    FNVLayoutSpace micro = Space(CGRectMake(0, 0, 40, 40), UIEdgeInsetsZero, 1.0);
    p = FNVLayoutResolve(jump, FNVLayoutSetPlay, micro);
    CHECK(NEAR(p.center.x, 20) && NEAR(p.center.y, 20), "oversized control not centred");
    [st resetAll];
}

static void TestAnchoredAndEssential(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    const FNVControl *tabl = Find("tabl"), *primary = Find("primary"), *stats = Find("stats");
    FNVLayoutSpace sp = Space(CGRectMake(0, 0, 1194, 834), UIEdgeInsetsZero, 1.0);
    FNVPlacement before = FNVLayoutResolve(tabl, FNVLayoutSetMenu, sp);

    FNVControlOverride o = [st overrideForControl:tabl];
    o.hasPosition = YES; o.fx = 0.5; o.fy = 0.5; o.size = 3.0;
    [st setOverride:o forControl:tabl];
    FNVPlacement after = FNVLayoutResolve(tabl, FNVLayoutSetMenu, sp);
    CHECK(NEAR(after.center.x, before.center.x) && NEAR(after.center.y, before.center.y),
          "anchored control moved");
    CHECK(NEAR(after.radius, tabl->radius * 1.4), "anchored size not clamped: %.2f", after.radius);
    CHECK(![st overrideForControl:tabl].hasPosition, "anchored position was stored");

    // Essential: hiding is refused, in both layouts.
    const FNVControl *essential[] = { primary, stats };
    for (int k = 0; k < 2; k++) {
        const FNVControl *c = essential[k];
        FNVControlOverride e = [st overrideForControl:c];
        e.hiddenInPlay = YES; e.hiddenInMenu = YES;
        [st setOverride:e forControl:c];
        CHECK(!FNVLayoutResolve(c, FNVLayoutSetPlay, sp).hidden, "%s hidden in play", c->id);
        CHECK(!FNVLayoutResolve(c, FNVLayoutSetMenu, sp).hidden, "%s hidden in menu", c->id);
    }
    [st resetAll];
}

static void TestHiddenPerSet(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    const FNVControl *journal = Find("journal");
    FNVLayoutSpace sp = Space(CGRectMake(0, 0, 1194, 834), UIEdgeInsetsZero, 1.0);
    FNVControlOverride o = [st overrideForControl:journal];
    o.hiddenInPlay = YES;
    [st setOverride:o forControl:journal];
    CHECK(FNVLayoutResolve(journal, FNVLayoutSetPlay, sp).hidden, "journal not hidden in play");
    CHECK(!FNVLayoutResolve(journal, FNVLayoutSetMenu, sp).hidden, "journal hidden in menu too");
    [st resetAll];
}

static void TestSetMembership(void) {
    CHECK(FNVLayoutSetForMode(0) == FNVLayoutSetPlay, "play");
    CHECK(FNVLayoutSetForMode(FNVModeDrawn) == FNVLayoutSetPlay, "drawn");
    CHECK(FNVLayoutSetForMode(FNVModeMenu) == FNVLayoutSetMenu, "menu");
    CHECK(FNVLayoutSetForMode(FNVModeMenu | FNVModeJournal) == FNVLayoutSetMenu, "journal");
    CHECK(FNVLayoutSetForMode(FNVModeFrontend) == FNVLayoutSetMenu, "frontend");
    CHECK(FNVControlInSet(Find("jump"), FNVLayoutSetPlay) && !FNVControlInSet(Find("jump"), FNVLayoutSetMenu), "jump");
    CHECK(FNVControlInSet(Find("shout"), FNVLayoutSetPlay), "shout is a gameplay control");
    CHECK(FNVControlInSet(Find("tabl"), FNVLayoutSetMenu) && !FNVControlInSet(Find("tabl"), FNVLayoutSetPlay), "tabl");
    CHECK(FNVControlInSet(Find("primary"), FNVLayoutSetPlay) && FNVControlInSet(Find("primary"), FNVLayoutSetMenu), "primary");
}

static void TestResetAndPersistence(void) {
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll]; [st flush];
    CHECK([ud objectForKey:@"fnv.layout.overrides.v1"] == nil, "reset left a key behind");

    const FNVControl *jump = Find("jump");
    FNVControlOverride o = [st overrideForControl:jump];
    o.hasPosition = YES; o.fx = 0.3; o.fy = 0.6; o.size = 1.5;
    [st setOverride:o forControl:jump]; [st flush];
    NSDictionary *raw = [ud objectForKey:@"fnv.layout.overrides.v1"];
    CHECK([raw[@"jump"][@"size"] doubleValue] == 1.5, "size not written");
    CHECK(raw[@"jump"][@"hidePlay"] == nil, "default flag written");

    // A second instance, as after a relaunch, reads the same thing back.
    FNVLayoutStore *again = [FNVLayoutStore new];
    FNVControlOverride r = [again overrideForControl:jump];
    CHECK(r.hasPosition && NEAR(r.fx, 0.3) && NEAR(r.fy, 0.6) && NEAR(r.size, 1.5), "round trip");

    // Setting everything back by hand leaves the same as reset: no entry.
    o.hasPosition = NO; o.size = 1.0; [st setOverride:o forControl:jump];
    CHECK(![st isModifiedControl:jump] && ![st hasAnyOverrides], "entry survived being set to defaults");

    // Hostile defaults: wrong types, out of range, an id the table does not have.
    [ud setObject:@{ @"jump": @{ @"x": @5, @"y": @"no", @"size": @99, @"hidePlay": @"yes" },
                     @"sneak": @{ @"x": @-3, @"y": @0.5, @"size": @0.01 },
                     @"ghost": @{ @"x": @0.5, @"y": @0.5 },
                     @"pov": @"junk" }
           forKey:@"fnv.layout.overrides.v1"];
    FNVLayoutStore *bad = [FNVLayoutStore new];
    FNVControlOverride j = [bad overrideForControl:jump];
    CHECK(!j.hasPosition, "half a position accepted");
    CHECK(NEAR(j.size, 2.0), "size not clamped: %.2f", j.size);
    FNVControlOverride sn = [bad overrideForControl:Find("sneak")];
    CHECK(sn.hasPosition && NEAR(sn.fx, 0) && NEAR(sn.size, 0.5), "sneak clamp");
    CHECK(![bad isModifiedControl:Find("pov")], "junk entry accepted");
    [ud removeObjectForKey:@"fnv.layout.overrides.v1"];
    [st resetAll];
}

static void TestRenderSizeMatchesDisplay(void) {
    // renderSizeForScale duplicates fnv_display_configure_scaled's rounding because the real
    // one cannot be called for a preview; this is what keeps the two from drifting.
    unsigned natives[][2] = { {2360, 1640}, {2732, 2048}, {2388, 1668}, {1600, 900}, {1024, 768}, {641, 481} };
    for (unsigned n = 0; n < 6; n++)
        for (unsigned pct = 50; pct <= 100; pct += 5) {
            fnv_display_configure_scaled(natives[n][0], natives[n][1], pct);
            CGSize want = CGSizeMake(fnv_display_width(), fnv_display_height());
            CGSize got = [FNVSettings renderSizeForScale:pct
                                                  output:CGSizeMake(fnv_output_width(), fnv_output_height())];
            CHECK(got.width == want.width && got.height == want.height,
                  "%ux%u @%u%%: preview %.0fx%.0f, real %.0fx%.0f", natives[n][0], natives[n][1], pct,
                  got.width, got.height, want.width, want.height);
        }
}

static NSString *Slurp(NSString *p) {
    return [NSString stringWithContentsOfFile:p encoding:NSISOLatin1StringEncoding error:NULL];
}

static void TestSettingsAndIni(void) {
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    FNVSettings *s = FNVSettings.shared;
    // Defaults equal what FNVApp used to hard-code and what the overlay starts with.
    CHECK(s.renderScalePct == 65 && s.upscaler == 1 && s.antiAliasing == 0, "graphics defaults");
    CHECK(s.controlScale == 1.0 && s.controlOpacity == 1.0 && s.lookGain == 1.0 && s.movementRadius == 62.0, "control defaults");
    CHECK(s.controlsVisibility == FNVControlsAutomatic, "visibility default");

    // Visibility: Always/Never are absolute; Automatic follows the pad, and today the pad is 0.
    g_pad = 0;
    s.controlsVisibility = FNVControlsAlways;    CHECK([s overlayWanted], "always, no pad");
    s.controlsVisibility = FNVControlsNever;     CHECK(![s overlayWanted], "never, no pad");
    s.controlsVisibility = FNVControlsAutomatic; CHECK([s overlayWanted], "automatic, no pad");
    g_pad = 1;
    s.controlsVisibility = FNVControlsAlways;    CHECK([s overlayWanted], "always, pad");
    s.controlsVisibility = FNVControlsAutomatic; CHECK(![s overlayWanted], "automatic, pad");
    g_pad = 0;

    // Setters clamp and snap; persist under the prefix.
    s.renderScalePct = 63;  CHECK(s.renderScalePct == 65, "snap 63 -> %ld", (long)s.renderScalePct);
    s.renderScalePct = 10;  CHECK(s.renderScalePct == 50, "floor");
    s.renderScalePct = 500; CHECK(s.renderScalePct == 100, "ceiling");
    s.lookGain = 99;        CHECK(s.lookGain == FNVSettings.lookGainMax, "gain clamp");
    s.controlOpacity = 0;   CHECK(s.controlOpacity == FNVSettings.controlOpacityMin, "opacity floor");
    CHECK([[ud objectForKey:@"fnv.settings.renderScalePct"] integerValue] == 100, "not persisted");
    s.upscaler = 0; s.antiAliasing = 2;
    CHECK(fnv_graphics_upscaler() == 0 && fnv_graphics_aa() == 2, "graphics not applied live");
    s.antiAliasing = 7; CHECK(s.antiAliasing == 2, "bad AA accepted");

    // Restart tracking: the launch value is what ConfigureDisplay ran with.
    [s resetGraphicsSettings]; [s resetControlSettings];
    NSString *dir = NSTemporaryDirectory();
    NSString *ini = [dir stringByAppendingPathComponent:@"ios_layout_test_prefs.ini"];
    NSString *bak = [ini stringByAppendingString:@".before-ios-settings"];
    [NSFileManager.defaultManager removeItemAtPath:bak error:NULL];
    NSString *crlf = @"[General]\r\nsLanguage=ENGLISH\r\n\r\n[Display]\r\nfGamma=1.0\r\niSize W=1600\r\niSize H=900\r\nbFull Screen=1\r\n\r\n[Grass]\r\nx=1\r\n";
    [crlf writeToFile:ini atomically:YES encoding:NSISOLatin1StringEncoding error:NULL];
    FNVSettingsConfigureDisplay(CGSizeMake(2360, 1640), ini);
    CHECK(!s.renderScaleNeedsRestart && s.launchRenderScalePct == 65, "launch scale");
    NSString *out = Slurp(ini);
    NSString *wantW = [NSString stringWithFormat:@"iSize W=%u\r\n", fnv_display_width()];
    NSString *wantH = [NSString stringWithFormat:@"iSize H=%u\r\n", fnv_display_height()];
    CHECK([out containsString:wantW] && [out containsString:wantH], "iSize not written: %s", out.UTF8String);
    CHECK([out containsString:@"fGamma=1.0\r\n"] && [out containsString:@"bFull Screen=1\r\n"] &&
          [out containsString:@"[Grass]\r\nx=1\r\n"] && [out containsString:@"sLanguage=ENGLISH\r\n"],
          "neighbouring lines disturbed");
    CHECK(![out containsString:@"1600"] && ![out containsString:@"900"], "old size left behind");
    CHECK([Slurp(bak) isEqualToString:crlf], "backup missing or wrong");

    // Second run with nothing to change leaves the file byte-identical, backup untouched.
    NSString *first = Slurp(ini);
    FNVSettingsConfigureDisplay(CGSizeMake(2360, 1640), ini);
    CHECK([Slurp(ini) isEqualToString:first], "idempotence");
    CHECK([Slurp(bak) isEqualToString:crlf], "backup overwritten");

    // Changing the scale mid-session is pending, not applied.
    s.renderScalePct = 80;
    CHECK(s.renderScaleNeedsRestart && s.launchRenderScalePct == 65, "restart not flagged");
    CHECK(fnv_display_width() == [FNVSettings renderSizeForScale:65 output:CGSizeMake(fnv_output_width(), fnv_output_height())].width,
          "display changed under the running guest");
    s.renderScalePct = 65; CHECK(!s.renderScaleNeedsRestart, "restart not cleared");

    // A file with no Display section, and one with no trailing newline, gain the keys.
    [@"[General]\nx=1" writeToFile:ini atomically:YES encoding:NSISOLatin1StringEncoding error:NULL];
    FNVSettingsConfigureDisplay(CGSizeMake(2360, 1640), ini);
    out = Slurp(ini);
    CHECK([out containsString:@"[Display]"] && [out containsString:[wantW stringByReplacingOccurrencesOfString:@"\r" withString:@""]], "missing section: %s", out.UTF8String);
    // A Display section that has the section but not the keys.
    [@"[Display]\nfGamma=1\n[Grass]\nq=1\n" writeToFile:ini atomically:YES encoding:NSISOLatin1StringEncoding error:NULL];
    FNVSettingsConfigureDisplay(CGSizeMake(2360, 1640), ini);
    out = Slurp(ini);
    NSRange disp = [out rangeOfString:@"iSize W="], grass = [out rangeOfString:@"[Grass]"];
    CHECK(disp.location != NSNotFound && disp.location < grass.location, "keys not inside [Display]: %s", out.UTF8String);
    // No file at all must not crash or create one.
    [NSFileManager.defaultManager removeItemAtPath:ini error:NULL];
    FNVSettingsConfigureDisplay(CGSizeMake(2360, 1640), ini);
    CHECK(![NSFileManager.defaultManager fileExistsAtPath:ini], "created a prefs file from nothing");

    [NSFileManager.defaultManager removeItemAtPath:bak error:NULL];
}

int main(void) {
    @autoreleasepool {
        NSString *domain = NSProcessInfo.processInfo.processName;
        [NSUserDefaults.standardUserDefaults removePersistentDomainForName:domain];
        TestSetMembership();
        TestDefaultsUnchanged();
        TestMoveSurvivesResize();
        TestAnchoredAndEssential();
        TestHiddenPerSet();
        TestResetAndPersistence();
        TestRenderSizeMatchesDisplay();
        TestSettingsAndIni();
        [NSUserDefaults.standardUserDefaults removePersistentDomainForName:domain];
    }
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("ios layout/settings: all checks passed\n");
    return 0;
}
