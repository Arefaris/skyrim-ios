// Checks the pieces of the settings work that do not need a screen: the override layer, the
// resolver the overlay and the editor share, the settings model, and the INI write that makes
// the render scale real. Built for Mac Catalyst (see ios_layout_test.py) because the store
// speaks CGRect/UIKit types, but it opens no window.
#import <UIKit/UIKit.h>
#import "FNVLayoutStore.h"
#import "FNVLayoutProfiles.h"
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

static NSString *const kV1 = @"fnv.layout.overrides.v1";
static NSString *const kV2 = @"fnv.layout.overrides.v2";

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
    FNVControlOverride o = [st overrideForControl:jump inSet:FNVLayoutSetPlay];
    o.hasPosition = YES; o.fx = 0.25; o.fy = 0.75;
    [st setOverride:o forControl:jump inSet:FNVLayoutSetPlay];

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
    o.fx = 1.0; o.fy = 1.0; [st setOverride:o forControl:jump inSet:FNVLayoutSetPlay];
    FNVPlacement p = FNVLayoutResolve(jump, FNVLayoutSetPlay, tiny);
    CHECK(p.center.x + p.radius <= 300.01 && p.center.y + p.radius <= 200.01 &&
          p.center.x - p.radius >= -0.01 && p.center.y - p.radius >= -0.01, "tiny window escape");
    // A control bigger than the area is centred, not flung out of range.
    FNVLayoutSpace micro = Space(CGRectMake(0, 0, 40, 40), UIEdgeInsetsZero, 1.0);
    p = FNVLayoutResolve(jump, FNVLayoutSetPlay, micro);
    CHECK(NEAR(p.center.x, 20) && NEAR(p.center.y, 20), "oversized control not centred");
    [st resetAll];
}

// The L and R buttons sit on the journal's own tab icons by default, and used to be nailed
// there: a drag in the editor did nothing, which is the bug this covers. They move like any
// other button now, and Reset puts them back on the icon.
static void TestAnchoredIsMovable(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    const FNVControl *tabl = Find("tabl");
    FNVLayoutSpace sp = Space(CGRectMake(0, 0, 1194, 834), UIEdgeInsetsZero, 1.0);
    FNVPlacement glyph = FNVLayoutResolve(tabl, FNVLayoutSetMenu, sp);
    CHECK(NEAR(glyph.center.x, CGRectGetMinX(sp.image) + sp.image.size.width * tabl->fx),
          "default is not on the glyph");

    FNVControlOverride o = [st overrideForControl:tabl inSet:FNVLayoutSetMenu];
    o.hasPosition = YES; o.fx = 0.5; o.fy = 0.5; o.size = 1.8;
    [st setOverride:o forControl:tabl inSet:FNVLayoutSetMenu];
    FNVPlacement moved = FNVLayoutResolve(tabl, FNVLayoutSetMenu, sp);
    CHECK(NEAR(moved.center.x, CGRectGetMidX(sp.safe)) && NEAR(moved.center.y, CGRectGetMidY(sp.safe)),
          "anchored control did not move: %.1f,%.1f", moved.center.x, moved.center.y);
    CHECK(NEAR(moved.radius, tabl->radius * 1.8), "anchored size clamped: %.2f", moved.radius);
    CHECK([st overrideForControl:tabl inSet:FNVLayoutSetMenu].hasPosition, "position not stored");

    // A moved one is a safe-area fraction and is kept on screen like the rest.
    FNVLayoutSpace tiny = Space(CGRectMake(0, 0, 300, 200), UIEdgeInsetsZero, 1.0);
    o.fx = 1.0; o.fy = 1.0; [st setOverride:o forControl:tabl inSet:FNVLayoutSetMenu];
    FNVPlacement t = FNVLayoutResolve(tabl, FNVLayoutSetMenu, tiny);
    CHECK(t.center.x + t.radius <= 300.01 && t.center.y + t.radius <= 200.01, "moved anchor escaped");

    [st resetControl:tabl inSet:FNVLayoutSetMenu];
    FNVPlacement back = FNVLayoutResolve(tabl, FNVLayoutSetMenu, sp);
    CHECK(NEAR(back.center.x, glyph.center.x) && NEAR(back.center.y, glyph.center.y) &&
          NEAR(back.radius, glyph.radius), "reset did not put it back on the glyph");
    [st resetAll];
}

// Character creation cannot be finished without L, R and X -- LT and RT step the race menu's
// category strip and X is its Done (racesex_menu.gfx; see "menu only" in FNVTouchLayout.h) --
// and the overlay cannot tell that menu from another, so the three are in every menu. This pins
// what that does and does not mean: they are there in a plain menu and in the journal (whose
// mode carries the menu bit as well), and not in play, on the main menu or in a conversation,
// which is where a stray X would hurt most and where nothing wants them. It cannot say whether
// the race menu arrives as FNVModeMenu in the first place; that is a device log line.
static void TestCharacterCreationControls(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    const FNVControl *tabl = Find("tabl"), *tabr = Find("tabr"), *x = Find("xbutton");
    CHECK(tabl && tabr && x, "L, R or X missing from the table");
    if (!(tabl && tabr && x)) return;

    // What each sends: the two triggers, and the pad's X, which is Ready Weapon in play and
    // Done in the race menu.
    CHECK(tabl->kind == FNVControlTriggerLeft && tabr->kind == FNVControlTriggerRight, "L/R are not LT/RT");
    CHECK(x->kind == FNVControlButton && x->mask == 0x4000, "X is not the pad's X: %#x", x->mask);

    struct { const char *name; uint8_t mode; BOOL want; } cases[] = {
        { "a menu",          FNVModeMenu,                    YES },
        { "the journal",     FNVModeMenu | FNVModeJournal,   YES },
        { "play, sheathed",  FNVModeSheathed,                NO  },
        { "play, drawn",     FNVModeDrawn,                   NO  },
        { "the main menu",   FNVModeFrontend,                NO  },
        { "a conversation",  FNVModeDialogue,                NO  },
    };
    const FNVControl *three[] = { tabl, tabr, x };
    for (size_t k = 0; k < sizeof cases / sizeof cases[0]; k++)
        for (int i = 0; i < 3; i++)
            CHECK(((three[i]->modes & cases[k].mode) != 0) == cases[k].want,
                  "%s in %s: want %s", three[i]->id, cases[k].name, cases[k].want ? "shown" : "hidden");

    // They belong to the Menus layout and only to it. X in particular must not also be a
    // gameplay control: the overlay names the 0x4000 button "Draw" or "Sheathe" only when it is
    // one, so a menu-only X keeps its own caption.
    for (int i = 0; i < 3; i++) {
        CHECK(FNVControlInSet(three[i], FNVLayoutSetMenu) && !FNVControlInSet(three[i], FNVLayoutSetPlay),
              "%s is not menu-only", three[i]->id);
        CHECK(!FNVControlIsEssential(three[i]), "%s cannot be hidden, and a player must be able to", three[i]->id);
    }
    CHECK(!(x->modes & FNVModePlay), "X would be captioned Draw/Sheathe");
    int drawButtons = 0;
    for (NSUInteger i = 0; i < kFNVControlCount; i++)
        if (kFNVControls[i].mask == 0x4000 && (kFNVControls[i].modes & FNVModePlay)) drawButtons++;
    CHECK(drawButtons == 1, "%d gameplay controls send X", drawButtons);

    // Hiding is per layout and works: the player who finds a dead L in the Tween menu can remove it.
    FNVLayoutSpace sp = Space(CGRectMake(0, 0, 1194, 834), UIEdgeInsetsMake(24, 0, 20, 0), 1.0);
    CHECK(!FNVLayoutResolve(x, FNVLayoutSetMenu, sp).hidden, "X hidden by default");
    FNVControlOverride o = [st overrideForControl:x inSet:FNVLayoutSetMenu];
    o.hidden = YES; [st setOverride:o forControl:x inSet:FNVLayoutSetMenu];
    CHECK(FNVLayoutResolve(x, FNVLayoutSetMenu, sp).hidden, "X could not be hidden in menus");
    [st resetAll];

    // Where the three land, against everything else the menu mode shows, at the sizes and
    // scales the table is tuned for. L and R are on the game's header and X is in the thumb's
    // reach, so a collision would mean one of them is under another button.
    struct { CGRect b; UIEdgeInsets in; } screens[] = {
        { CGRectMake(0, 0, 1194, 834),  UIEdgeInsetsMake(24, 0, 20, 0) },     // 11-inch iPad
        { CGRectMake(0, 0, 1366, 1024), UIEdgeInsetsMake(24, 0, 20, 0) },     // 13-inch
    };
    for (int sc = 0; sc < 2; sc++)
        for (CGFloat s = 0.6; s <= 1.61; s += 0.5) {
            FNVLayoutSpace space = Space(screens[sc].b, screens[sc].in, s);
            uint8_t mode = FNVModeMenu | FNVModeJournal;
            for (int i = 0; i < 3; i++) {
                FNVPlacement a = FNVLayoutResolve(three[i], FNVLayoutSetMenu, space);
                for (NSUInteger j = 0; j < kFNVControlCount; j++) {
                    const FNVControl *c = &kFNVControls[j];
                    if (c == three[i] || !(c->modes & mode)) continue;
                    FNVPlacement b = FNVLayoutResolve(c, FNVLayoutSetMenu, space);
                    CGFloat d = hypot(a.center.x - b.center.x, a.center.y - b.center.y);
                    CHECK(d >= a.radius + b.radius - 0.01, "%s overlaps %s at %.0fx%.0f scale %.1f (%.0f apart, need %.0f)",
                          three[i]->id, c->id, screens[sc].b.size.width, screens[sc].b.size.height, s,
                          d, a.radius + b.radius);
                }
            }
        }
}

static void TestEssentialCannotHide(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    FNVLayoutSpace sp = Space(CGRectMake(0, 0, 1194, 834), UIEdgeInsetsZero, 1.0);
    const FNVControl *essential[] = { Find("primary"), Find("stats") };
    for (int k = 0; k < 2; k++) {
        const FNVControl *c = essential[k];
        for (FNVLayoutSet set = FNVLayoutSetPlay; set <= FNVLayoutSetMenu; set++) {
            FNVControlOverride e = [st overrideForControl:c inSet:set];
            e.hidden = YES;
            [st setOverride:e forControl:c inSet:set];
            CHECK(!FNVLayoutResolve(c, set, sp).hidden, "%s hidden in set %ld", c->id, (long)set);
        }
    }
    [st resetAll];
}

// The second editor bug: Back and Menu are one control in the table, shown in both layouts,
// and moving one used to move the other because position and size were stored once.
static void TestPlacementPerSet(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    const FNVControl *stats = Find("stats");      // "Menu" in play, "Back" in menus
    CHECK(FNVControlInSet(stats, FNVLayoutSetPlay) && FNVControlInSet(stats, FNVLayoutSetMenu),
          "stats is not in both layouts");
    FNVLayoutSpace sp = Space(CGRectMake(0, 0, 1194, 834), UIEdgeInsetsZero, 1.0);
    FNVPlacement playBefore = FNVLayoutResolve(stats, FNVLayoutSetPlay, sp);

    FNVControlOverride o = [st overrideForControl:stats inSet:FNVLayoutSetMenu];
    o.hasPosition = YES; o.fx = 0.2; o.fy = 0.8; o.size = 1.5;
    [st setOverride:o forControl:stats inSet:FNVLayoutSetMenu];

    FNVPlacement play = FNVLayoutResolve(stats, FNVLayoutSetPlay, sp);
    FNVPlacement menu = FNVLayoutResolve(stats, FNVLayoutSetMenu, sp);
    CHECK(NEAR(play.center.x, playBefore.center.x) && NEAR(play.center.y, playBefore.center.y) &&
          NEAR(play.radius, playBefore.radius),
          "moving Back in menus moved Menu in play: %.1f,%.1f r%.1f", play.center.x, play.center.y, play.radius);
    CHECK(NEAR(menu.center.x, CGRectGetMinX(sp.safe) + sp.safe.size.width * 0.2) &&
          NEAR(menu.radius, stats->radius * 1.5), "menu copy not placed");
    CHECK(![st isModifiedControl:stats inSet:FNVLayoutSetPlay], "play entry created");
    CHECK([st isModifiedControl:stats inSet:FNVLayoutSetMenu], "menu entry missing");

    // Resetting one layout leaves the other alone.
    FNVControlOverride p = [st overrideForControl:stats inSet:FNVLayoutSetPlay];
    p.hasPosition = YES; p.fx = 0.9; p.fy = 0.1;
    [st setOverride:p forControl:stats inSet:FNVLayoutSetPlay];
    [st resetControl:stats inSet:FNVLayoutSetPlay];
    CHECK(![st isModifiedControl:stats inSet:FNVLayoutSetPlay], "play reset left an entry");
    CHECK([st overrideForControl:stats inSet:FNVLayoutSetMenu].hasPosition, "play reset took the menu copy");
    [st resetAll];
}

static void TestHiddenPerSet(void) {
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll];
    const FNVControl *journal = Find("journal");
    FNVLayoutSpace sp = Space(CGRectMake(0, 0, 1194, 834), UIEdgeInsetsZero, 1.0);
    FNVControlOverride o = [st overrideForControl:journal inSet:FNVLayoutSetPlay];
    o.hidden = YES;
    [st setOverride:o forControl:journal inSet:FNVLayoutSetPlay];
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

    // A conversation is two buttons: pick a reply, end it. Every other control has to be out
    // of that set, which is the whole point of giving it one.
    CHECK(FNVLayoutSetForMode(FNVModeDialogue) == FNVLayoutSetMenu, "dialogue is placed from the menu layout");
    for (NSUInteger i = 0; i < kFNVControlCount; i++) {
        const FNVControl *c = &kFNVControls[i];
        BOOL want = !strcmp(c->id, "primary") || !strcmp(c->id, "stats");
        CHECK(((c->modes & FNVModeDialogue) != 0) == want, "%s in a conversation", c->id);
        if (want) CHECK(FNVControlInSet(c, FNVLayoutSetMenu), "%s not in the menu layout", c->id);
    }
}

static void TestResetAndPersistence(void) {
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll]; [st flush];
    CHECK([ud objectForKey:kV2] == nil, "reset left a key behind");

    const FNVControl *jump = Find("jump");
    FNVControlOverride o = [st overrideForControl:jump inSet:FNVLayoutSetPlay];
    o.hasPosition = YES; o.fx = 0.3; o.fy = 0.6; o.size = 1.5;
    [st setOverride:o forControl:jump inSet:FNVLayoutSetPlay]; [st flush];
    NSDictionary *raw = [ud objectForKey:kV2];
    CHECK([raw[@"jump"][@"play"][@"size"] doubleValue] == 1.5, "size not written");
    CHECK(raw[@"jump"][@"play"][@"hide"] == nil, "default flag written");
    CHECK(raw[@"jump"][@"menu"] == nil, "the other layout was written too");

    // A second instance, as after a relaunch, reads the same thing back.
    FNVLayoutStore *again = [FNVLayoutStore new];
    FNVControlOverride r = [again overrideForControl:jump inSet:FNVLayoutSetPlay];
    CHECK(r.hasPosition && NEAR(r.fx, 0.3) && NEAR(r.fy, 0.6) && NEAR(r.size, 1.5), "round trip");

    // Setting everything back by hand leaves the same as reset: no entry.
    o.hasPosition = NO; o.size = 1.0; [st setOverride:o forControl:jump inSet:FNVLayoutSetPlay];
    CHECK(![st isModifiedControl:jump inSet:FNVLayoutSetPlay] && ![st hasAnyOverrides],
          "entry survived being set to defaults");

    // Hostile defaults: wrong types, out of range, an id the table does not have, a layout
    // name that is not one, and a control whose value is not a dictionary of layouts.
    [ud setObject:@{ @"jump": @{ @"play": @{ @"x": @5, @"y": @"no", @"size": @99, @"hide": @"yes" } },
                     @"sneak": @{ @"menu": @{ @"x": @-3, @"y": @0.5, @"size": @0.01 } },
                     @"pov": @{ @"nowhere": @{ @"x": @0.5, @"y": @0.5 } },
                     @"ghost": @{ @"play": @{ @"x": @0.5, @"y": @0.5 } },
                     @"shout": @"junk" }
           forKey:kV2];
    FNVLayoutStore *bad = [FNVLayoutStore new];
    FNVControlOverride j = [bad overrideForControl:jump inSet:FNVLayoutSetPlay];
    CHECK(!j.hasPosition, "half a position accepted");
    CHECK(NEAR(j.size, 2.0), "size not clamped: %.2f", j.size);
    FNVControlOverride sn = [bad overrideForControl:Find("sneak") inSet:FNVLayoutSetMenu];
    CHECK(sn.hasPosition && NEAR(sn.fx, 0) && NEAR(sn.size, 0.5), "sneak clamp");
    CHECK(![bad isModifiedControl:Find("sneak") inSet:FNVLayoutSetPlay], "other layout invented");
    CHECK(![bad isModifiedControl:Find("pov") inSet:FNVLayoutSetPlay] &&
          ![bad isModifiedControl:Find("pov") inSet:FNVLayoutSetMenu], "unknown layout accepted");
    CHECK(![bad isModifiedControl:Find("shout") inSet:FNVLayoutSetPlay], "junk entry accepted");
    [ud removeObjectForKey:kV2];
    [st resetAll];
}

// A player who had already moved things when position was shared keeps them, in both layouts,
// and can move each copy on its own from then on.
static void TestMigrationFromV1(void) {
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    FNVLayoutStore *st = FNVLayoutStore.shared; [st resetAll]; [st flush];
    [ud removeObjectForKey:kV2];
    [ud setObject:@{ @"stats": @{ @"x": @0.4, @"y": @0.7, @"size": @1.25 },
                     @"journal": @{ @"hidePlay": @YES },
                     @"sneak": @{ @"x": @0.1, @"y": @0.2, @"hideMenu": @YES } }
           forKey:kV1];
    FNVLayoutStore *m = [FNVLayoutStore new];

    for (FNVLayoutSet set = FNVLayoutSetPlay; set <= FNVLayoutSetMenu; set++) {
        FNVControlOverride o = [m overrideForControl:Find("stats") inSet:set];
        CHECK(o.hasPosition && NEAR(o.fx, 0.4) && NEAR(o.fy, 0.7) && NEAR(o.size, 1.25),
              "stats lost its place in set %ld", (long)set);
    }
    CHECK([m overrideForControl:Find("journal") inSet:FNVLayoutSetPlay].hidden &&
          ![m overrideForControl:Find("journal") inSet:FNVLayoutSetMenu].hidden, "journal hide");
    CHECK(![m overrideForControl:Find("journal") inSet:FNVLayoutSetMenu].hasPosition,
          "a position appeared out of a hide flag");
    CHECK([m overrideForControl:Find("sneak") inSet:FNVLayoutSetMenu].hidden &&
          ![m overrideForControl:Find("sneak") inSet:FNVLayoutSetPlay].hidden, "sneak hide");
    // The old key is read once and taken away, and v2 is written in its place.
    CHECK([ud objectForKey:kV1] == nil, "v1 key left behind");
    CHECK([[ud objectForKey:kV2][@"stats"][@"menu"][@"x"] doubleValue] == 0.4, "v2 not written");
    [ud removeObjectForKey:kV2];
    [st resetAll];
}

// A device profile is a layout compiled in for one model of iPad: the default underneath the
// player's own changes, not a set of changes itself. What has to hold is that it is a floor
// the player can always get out from under, in both directions -- including showing a button
// the profile hides, which needs a stored "no" rather than an absent key.
static void TestDeviceProfile(void) {
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    [ud removeObjectForKey:kV2];
    NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:@"ios_layout_test_profile.json"];
    NSDictionary *profile = @{
        @"models": @[@"iPadTest1,1"], @"name": @"test iPad",
        @"layout": @{ @"jump":    @{ @"play": @{ @"x": @0.15, @"y": @0.35, @"size": @1.4 } },
                      @"journal": @{ @"play": @{ @"hide": @YES } },
                      @"stats":   @{ @"menu": @{ @"x": @0.2,  @"y": @0.9 } } } };
    [[NSJSONSerialization dataWithJSONObject:profile options:0 error:NULL] writeToFile:path atomically:YES];
    setenv("FNV_LAYOUT_PROFILE", path.UTF8String, 1);

    const FNVControl *jump = Find("jump"), *journal = Find("journal"), *stats = Find("stats");
    FNVLayoutStore *st = [FNVLayoutStore new];
    CHECK([st.profileName isEqualToString:@"test iPad"], "profile name: %s", st.profileName.UTF8String);

    // Untouched controls follow it, in the layout it names and no other.
    FNVControlOverride o = [st overrideForControl:jump inSet:FNVLayoutSetPlay];
    CHECK(o.hasPosition && NEAR(o.fx, 0.15) && NEAR(o.fy, 0.35) && NEAR(o.size, 1.4), "profile not applied");
    CHECK(![st isModifiedControl:jump inSet:FNVLayoutSetPlay], "profile counted as a player change");
    CHECK([st overrideForControl:stats inSet:FNVLayoutSetMenu].hasPosition &&
          ![st overrideForControl:stats inSet:FNVLayoutSetPlay].hasPosition, "profile leaked across layouts");
    CHECK([st overrideForControl:journal inSet:FNVLayoutSetPlay].hidden, "profile hide not applied");

    // The player wins, field by field: a size change leaves the profile's position in place.
    o.size = 0.8;
    [st setOverride:o forControl:jump inSet:FNVLayoutSetPlay];
    FNVControlOverride r = [st overrideForControl:jump inSet:FNVLayoutSetPlay];
    CHECK(NEAR(r.size, 0.8) && NEAR(r.fx, 0.15), "player size lost the profile position");
    CHECK([st isModifiedControl:jump inSet:FNVLayoutSetPlay], "player change not recorded");

    // Reset is back to the profile, not back to the table.
    [st resetControl:jump inSet:FNVLayoutSetPlay];
    r = [st overrideForControl:jump inSet:FNVLayoutSetPlay];
    CHECK(NEAR(r.size, 1.4) && NEAR(r.fx, 0.15), "reset went past the profile");

    // Putting a control back exactly where the profile has it stops overriding it.
    o = [st overrideForControl:jump inSet:FNVLayoutSetPlay];
    o.fx = 0.6; [st setOverride:o forControl:jump inSet:FNVLayoutSetPlay];
    CHECK([st isModifiedControl:jump inSet:FNVLayoutSetPlay], "move not recorded");
    o.fx = 0.15; [st setOverride:o forControl:jump inSet:FNVLayoutSetPlay];
    CHECK(![st isModifiedControl:jump inSet:FNVLayoutSetPlay], "a move onto the profile stayed an override");

    // Showing what the profile hides: an absent flag would mean "no opinion" and lose.
    FNVControlOverride j = [st overrideForControl:journal inSet:FNVLayoutSetPlay];
    j.hidden = NO;
    [st setOverride:j forControl:journal inSet:FNVLayoutSetPlay];
    CHECK(![st overrideForControl:journal inSet:FNVLayoutSetPlay].hidden, "profile overruled the player");
    CHECK([st isModifiedControl:journal inSet:FNVLayoutSetPlay], "showing it was not recorded");
    [st resetControl:journal inSet:FNVLayoutSetPlay];
    CHECK([st overrideForControl:journal inSet:FNVLayoutSetPlay].hidden, "reset lost the profile hide");

    // Without the profile the same defaults are the table's again.
    unsetenv("FNV_LAYOUT_PROFILE");
    [ud removeObjectForKey:kV2];
    FNVLayoutStore *plain = [FNVLayoutStore new];
    CHECK(plain.profileName == nil && ![plain overrideForControl:jump inSet:FNVLayoutSetPlay].hasPosition,
          "profile outlived the environment");
    [NSFileManager.defaultManager removeItemAtPath:path error:NULL];
    [FNVLayoutStore.shared resetAll];
}

// The profiles that ship are hand-written data in a source file, which is where a typo in a
// control id or a position outside 0..1 comes from. Nothing else checks them: a profile for a
// device nobody here owns is never seen until somebody with that device runs it.
static void TestShippedProfilesAreWellFormed(void) {
    unsetenv("FNV_LAYOUT_PROFILE");
    NSArray *models = @[@"iPad15,7", @"iPad15,8", @"Mac17,5", @"iPhone17,1", @""];
    for (NSString *model in models) {
        // Reached through the same lookup the app uses, so a profile keyed to a model that is
        // spelled wrong simply never appears here, which is the point of the loop.
        NSDictionary *layout = FNVLayoutProfileForModel(model);
        if (!layout) continue;
        CHECK(FNVLayoutProfileNameForModel(model).length, "%s: profile with no name", model.UTF8String);
        [layout enumerateKeysAndObjectsUsingBlock:^(NSString *cid, NSDictionary *sets, BOOL *stop) {
            const FNVControl *c = Find(cid.UTF8String);
            CHECK(c != NULL, "%s: no control called %s", model.UTF8String, cid.UTF8String);
            if (!c) return;
            [sets enumerateKeysAndObjectsUsingBlock:^(NSString *sk, NSDictionary *f, BOOL *s2) {
                BOOL play = [sk isEqualToString:@"play"];
                CHECK(play || [sk isEqualToString:@"menu"], "%s: %s has no layout called %s",
                      model.UTF8String, cid.UTF8String, sk.UTF8String);
                FNVLayoutSet set = play ? FNVLayoutSetPlay : FNVLayoutSetMenu;
                CHECK(FNVControlInSet(c, set), "%s: %s is not in the %s layout",
                      model.UTF8String, cid.UTF8String, sk.UTF8String);
                if (f[@"x"] || f[@"y"]) {
                    CHECK(f[@"x"] && f[@"y"], "%s: %s has half a position", model.UTF8String, cid.UTF8String);
                    for (NSString *k in @[@"x", @"y"]) {
                        double v = [f[k] doubleValue];
                        CHECK(v >= 0 && v <= 1, "%s: %s %s is %.3f", model.UTF8String, cid.UTF8String, k.UTF8String, v);
                    }
                }
                if (f[@"size"]) {
                    CGFloat lo, hi; FNVControlSizeRange(c, &lo, &hi);
                    double v = [f[@"size"] doubleValue];
                    CHECK(v >= lo && v <= hi, "%s: %s size is %.2f", model.UTF8String, cid.UTF8String, v);
                }
                if (f[@"hide"])
                    CHECK(!FNVControlIsEssential(c), "%s: %s cannot be hidden", model.UTF8String, cid.UTF8String);
                // The parentheses are load-bearing: the commas inside an array literal would
                // otherwise be read as more arguments to the macro.
                for (NSString *k in f)
                    CHECK(([@[@"x", @"y", @"size", @"hide"] containsObject:k]),
                          "%s: %s has an unknown field %s", model.UTF8String, cid.UTF8String, k.UTF8String);
            }];
        }];
    }
    // The one that ships today, reached the way a device reaches it.
    NSDictionary *a16 = FNVLayoutProfileForModel(@"iPad15,7");
    CHECK(a16 != nil, "the iPad (A16) profile is not reachable");
    CHECK(a16[@"tabl"][@"menu"][@"x"] != nil, "the A16 profile lost the moved journal tabs");
    CHECK(FNVLayoutProfileForModel(@"iPad99,9") == nil, "an unknown model matched a profile");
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
        TestAnchoredIsMovable();
        TestCharacterCreationControls();
        TestEssentialCannotHide();
        TestPlacementPerSet();
        TestHiddenPerSet();
        TestResetAndPersistence();
        TestMigrationFromV1();
        TestDeviceProfile();
        TestShippedProfilesAreWellFormed();
        TestRenderSizeMatchesDisplay();
        TestSettingsAndIni();
        [NSUserDefaults.standardUserDefaults removePersistentDomainForName:domain];
    }
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("ios layout/settings: all checks passed\n");
    return 0;
}
