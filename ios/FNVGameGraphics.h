#pragma once
#import <Foundation/Foundation.h>

// The graphics settings Skyrim itself reads, out of the player's SkyrimPrefs.ini.
//
// Skyrim has no graphics menu of its own: on Windows they live in the launcher, which writes
// the values of low.ini / medium.ini / high.ini / VeryHigh.ini into SkyrimPrefs.ini. There is
// no launcher here, so this is that part of it, for the settings screen. Foundation only, so
// everything in it is tested without a window (tests/ios_layout_test.m).
//
// What it does, and the decisions under it
// ----------------------------------------
// * A preset is MERGED into the player's file, never copied over it. The four preset files are
//   fragments: they hold [Display], [LOD], [TerrainManager], [Grass], [Imagespace], [Water],
//   [BlurShaderHDR] and [Decals] and nothing else -- no [MAIN] (bGamepadEnable), no [Controls],
//   no [AudioMenu], no iSize W/H. Copied over SkyrimPrefs.ini, a preset would silently reset
//   the player's controls, volumes and the render size this app wrote. Merged, only the 40 keys
//   the preset states change and every other line, comment and key the game added is left as
//   it was. This is what macos/FNVApp.m's applyIniSettings does too; that code's own preset
//   TABLE, though, is a hand-tuned mapping that does not match the shipped files (its Low
//   writes anisotropy 0 and shadow distance 1500; low.ini says 1 and 2000), so "which preset"
//   here means the shipped files' values, which the player can check against the files they
//   have.
//
// * "Which preset is in effect" is judged on the file as it is now: Low, Medium, High or Very
//   High when every one of that preset's keys holds that preset's value (numerically, so 2500
//   equals 2500.0000), and Custom otherwise. A key the file lacks counts as different: the
//   game falls back to a built-in value we cannot see, so a match cannot be claimed.
//
// * Three of the preset keys are not taken from a preset and are not judged: iMultiSample,
//   iWaterMultisamples and bFXAAEnabled. Anti-aliasing is the app's own setting; and the D3D9
//   layer passes the game's multisample type straight to Metal (d3d9_metal.m creates real
//   multisample targets at the render size), so taking Medium's 4 or High's 8 would multiply the
//   memory of the main render target and depth buffer on a device with a hard memory ceiling.
//   VeryHigh's 16 is refused by CheckDeviceMultiSampleType (anything above 8), and what the game
//   does after a refusal is not verified. The macOS launcher never writes them either.
//
// * iTexMipMapSkip IS part of a preset, and is the one setting a preset can make worse: skip 1
//   halves texture memory and is what stopped the early out-of-memory crashes, while Medium,
//   High and Very High all say 0. planForPreset: reports it, so the screen can ask first and
//   offer "apply, but keep my texture detail".
//
// * Shadow resolution is three keys. The preset files set only iShadowMapResolution; the shipped
//   default file has iShadowMapResolutionPrimary 2048 / Secondary 1024 and NO iShadowMapResolution,
//   and the macOS launcher writes all three together (Secondary half of Primary, floor 512) in
//   the configuration it benchmarked. A file with only the Primary/Secondary pair crashed on the
//   Mac (docs/SESSION-REPORT-2026-11-19.md section 8: Metal "depthAttachmentPixelFormat ... is
//   not depth renderable"), so every preset and every shadow-resolution change writes all
//   three. Which of the three the engine reads in which situation is not verified.
//
// * Everything here is read by the game when it STARTS. A change is written at once and takes
//   effect the next launch; captureLaunchState records what the file held when the guest was
//   started, so the screen can say "running with X now, Y next launch" instead of looking like
//   it did nothing.
//
// Writing, and why it cannot leave the file wrong
// ------------------------------------------------
// The loose end in docs/WORK-PLAN.md is a script whose restore-on-exit never fired. Nothing here
// has a restore step: no value is ever written temporarily, so there is nothing to forget to
// undo. Each change is one complete, valid file, written atomically (a temporary file renamed
// over the original: a kill mid-write leaves the old file, not half of one), only when something
// actually differs (so applying the same thing twice is a byte-identical no-op), and read back
// afterwards. Before the first change the file is copied to SkyrimPrefs.ini.before-ios-graphics,
// and that copy is never overwritten: it is the player's file as it was the moment this screen
// first touched it. (SkyrimPrefs.ini.before-ios-settings, from the render-scale code, is older:
// from before the app first wrote iSize, which on a device that has run for weeks predates the
// player's own edits.) If the copy cannot be made, nothing is written.
//
// One writer this cannot control: the guest has its own WritePrivateProfileStringA, and the Mac's
// SkyrimPrefs.ini shows it appending keys of its own. Whether it writes the graphics keys back
// with the values it loaded (undoing a change made here while the game runs) is NOT verified.
// The screen re-reads the file every time it opens, so it would show the reverted value rather
// than pretend; docs/TOUCH-SETTINGS.md has the check that settles it.
//
// Main thread only.

// ---- INI text -----------------------------------------------------------------------------

// One `key=value` line of a section. `ident` is "section/key" lowercased, which is what a
// setting IS: GetPrivateProfile compares section and key case-insensitively.
@interface FNVIniEntry : NSObject
@property (nonatomic, readonly, copy) NSString *section, *key, *value, *ident;
+ (instancetype)section:(NSString *)section key:(NSString *)key value:(NSString *)value;
@end

// Every key=value in a file, in order. The first occurrence of a setting is the one
// GetPrivateProfile returns, so callers building a lookup should keep the first.
NSArray<FNVIniEntry *> *FNVIniParse(NSString *text);

// `text` with each edit applied and nothing else touched: a key that exists is changed in
// place (in every occurrence, keeping its own line ending); a key that does not exist is added
// at the end of its section; a section that does not exist is added at the end of the file. A
// value that already equals the edit (numerically, when both are numbers) is left alone, so an
// edit that changes nothing returns the very same string. When anything changed the result ends
// with a line terminator: the guest appends to this file without checking for one, which on the
// Mac produced `bReflectSky=0iWaterReflectHeight=512` out of two lines.
NSString *FNVIniApply(NSString *text, NSArray<FNVIniEntry *> *edits);

// Numbers compare as numbers ("2500" equals "2500.0000"), anything else case-insensitively;
// nil equals only nil.
BOOL FNVIniValuesEqual(NSString *a, NSString *b);

typedef NS_ENUM(NSInteger, FNVIniWrite) {
    FNVIniWriteFailed = -1,    // nothing was changed
    FNVIniWriteUnchanged = 0,  // already held these values; the file was not touched
    FNVIniWriteChanged = 1,
};
// Applies `edits` to the file at `path` (Latin-1: Skyrim's INIs are not UTF-8). `backupSuffix`,
// if given, names a copy of the original made once, before the first change, and never
// replaced. Does not create a file that is not there.
FNVIniWrite FNVIniMergeFile(NSString *path, NSArray<FNVIniEntry *> *edits, NSString *backupSuffix);

// ---- presets ------------------------------------------------------------------------------

typedef NS_ENUM(NSInteger, FNVQualityPreset) {
    FNVPresetCustom = -1,
    FNVPresetLow = 0, FNVPresetMedium = 1, FNVPresetHigh = 2, FNVPresetVeryHigh = 3,
};
#define FNV_PRESET_COUNT 4

NSString *FNVQualityPresetName(FNVQualityPreset p);       // "Low", "Very High", "Custom"
NSString *FNVQualityPresetFileName(FNVQualityPreset p);   // "low.ini" ... "VeryHigh.ini"

// A setting where the file and a preset disagree.
@interface FNVPresetDifference : NSObject
@property (nonatomic, readonly, copy) NSString *key;      // spelled as the preset spells it
@property (nonatomic, readonly, copy) NSString *have;     // nil: the file has no such key
@property (nonatomic, readonly, copy) NSString *want;
@end

@interface FNVPresetMatch : NSObject
// The preset whose every setting the file holds, else FNVPresetCustom.
@property (nonatomic, readonly) FNVQualityPreset preset;
// The preset it differs from least (lowest on a tie); equal to `preset` when that is not Custom.
@property (nonatomic, readonly) FNVQualityPreset closest;
// Where it differs from `closest`: settings with a different value first, then settings the
// file does not have.
@property (nonatomic, readonly) NSArray<FNVPresetDifference *> *differences;
@property (nonatomic, readonly) NSUInteger compared;      // how many settings were compared
@property (nonatomic, readonly) NSUInteger missing;       // how many of `differences` are absent from the file
// Close enough that naming `closest` helps: a handful of differences, not most of the file.
// The shipped default file differs from every preset in 24 to 39 of 40 settings.
@property (nonatomic, readonly) BOOL isNearClosest;
@end

// What applying a preset would do, so the screen can ask before it does it.
@interface FNVPresetPlan : NSObject
@property (nonatomic, readonly) NSUInteger changes;       // settings that would change
@property (nonatomic, readonly) NSInteger textureSkipNow, textureSkipThen;   // -1: not in the file
@property (nonatomic, readonly) BOOL raisesTextureMemory; // skip would go down, so textures get bigger
@end

// Settings that are one control each, with their own scale.
typedef NS_ENUM(NSInteger, FNVGraphicsKnob) {
    FNVKnobTextureSkip,       // iTexMipMapSkip: 0 full size, 1 half, 2 quarter
    FNVKnobAnisotropy,        // iMaxAnisotropy: 1 (off), 2, 4, 8, 16
    FNVKnobShadowResolution,  // iShadowMapResolution (and Primary/Secondary): 512, 1024, 2048, 4096
    FNVKnobShadowDistance,    // fShadowDistance
};

// Groups of keys that move together, each set to the value one preset gives it. They are the
// preset files' own grouping (by section) so no new scale is invented: the control for a group
// is "Low / Medium / High / Very High", and Custom when its keys match none of them.
typedef NS_ENUM(NSInteger, FNVGraphicsGroup) {
    FNVGroupDrawDistance,     // [LOD] fade multipliers, [TerrainManager] block distances, mesh LOD fade
    FNVGroupTrees,            // fTreeLoadDistance, fTreesMidLODSwitchDist
    FNVGroupGrass,            // [Grass]: fGrassStartFadeDistance, b30GrassVS
    FNVGroupWater,            // [Water]: the four reflection switches
};
#define FNV_GROUP_COUNT 4
NSString *FNVGraphicsGroupName(FNVGraphicsGroup g);

extern NSNotificationName const FNVGameGraphicsDidChangeNotification;

@interface FNVGameGraphics : NSObject
// `presetDirectory` is where low.ini ... VeryHigh.ini are (next to TESV.exe); may be nil.
- (instancetype)initWithPrefsPath:(NSString *)prefsPath presetDirectory:(NSString *)presetDirectory;

@property (nonatomic, readonly, copy) NSString *prefsPath;
@property (nonatomic, readonly) BOOL available;           // the prefs file exists and was read
@property (nonatomic, readonly) BOOL presetsAvailable;    // all four preset files were found and read
@property (nonatomic, readonly, copy) NSString *presetProblem;   // why not, in words for the screen

// Re-reads the prefs file and the presets. Cheap (about 10 KB); the screen calls it whenever it
// appears, since the game writes to the file too.
- (void)reload;

// Remembers what the file holds now as what the game is running with. Call once, after the
// launch-time writes and before the guest starts.
- (void)captureLaunchState;

// Presets.
- (FNVPresetMatch *)matchAtLaunch:(BOOL)atLaunch;
- (FNVPresetPlan *)planForPreset:(FNVQualityPreset)preset keepTextureDetail:(BOOL)keep;
- (BOOL)applyPreset:(FNVQualityPreset)preset keepTextureDetail:(BOOL)keep;

// The words for the line under the preset control: which preset the file is, or "Custom" and in
// what way it is not one (the settings that differ, named as the file spells them, and that the
// game falls back to values of its own for any the file lacks), and when a change is waiting
// for a restart, what the running game started with. In the model, not the view, so the tests
// can hold the one sentence this whole feature exists to produce.
- (NSString *)presetStatusText;

// Groups.
- (FNVQualityPreset)presetOfGroup:(FNVGraphicsGroup)g atLaunch:(BOOL)atLaunch;
- (BOOL)setGroup:(FNVGraphicsGroup)g toPreset:(FNVQualityPreset)preset;
- (BOOL)groupChangedSinceLaunch:(FNVGraphicsGroup)g;

// Single settings. NAN when the file does not say. A value off the control's scale is refused.
- (double)valueOfKnob:(FNVGraphicsKnob)k atLaunch:(BOOL)atLaunch;
- (BOOL)setKnob:(FNVGraphicsKnob)k value:(double)v;
- (BOOL)knobChangedSinceLaunch:(FNVGraphicsKnob)k;
+ (double)shadowDistanceMin;
+ (double)shadowDistanceMax;

// True when a change made since the game started has not been picked up by it yet.
- (BOOL)changedSinceLaunch;

// The copy of the player's file made before this screen first changed it.
+ (NSString *)backupSuffix;
- (NSString *)backupPath;
- (BOOL)backupExists;

// One line for the log: which preset the file is, and the settings people ask about.
- (NSString *)summaryAtLaunch:(BOOL)atLaunch;
@end
