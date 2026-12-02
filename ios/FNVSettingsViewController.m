#import "FNVSettingsViewController.h"
#import "FNVSettings.h"
#import "FNVGameGraphics.h"
#import "FNVLayoutStore.h"
#include "FNVDisplay.h"
#include "FNVPad.h"

// ---- rows ---------------------------------------------------------------------------------
// The screen is a list of small descriptions of rows, not a pile of controls wired by hand:
// each row knows how to read and write its own setting and what to say about it, so adding a
// setting is one entry and the "what takes effect when" note stays next to the thing it is
// about.
typedef NS_ENUM(NSInteger, FNVRowKind) { FNVRowSlider, FNVRowSegments, FNVRowAction, FNVRowInfo };

@interface FNVRow : NSObject
@property (nonatomic) FNVRowKind kind;
@property (nonatomic, copy) NSString *title;
// slider
@property (nonatomic) double min, max, step;
@property (nonatomic, copy) double (^get)(void);
@property (nonatomic, copy) void (^set)(double);
@property (nonatomic, copy) NSString *(^valueText)(double);
// A slider whose setting is a file write: it is committed when the finger lifts, not on every
// tick of the drag (that would be dozens of rewrites of SkyrimPrefs.ini per gesture), and the
// value label follows the thumb in the meantime.
@property (nonatomic) BOOL commitOnRelease;
// segments: titles, and the setting value each one stands for (their order is the screen's).
// `valueText` labels the current value here too, which is how a row says "Custom".
@property (nonatomic, copy) NSArray<NSString *> *options;
@property (nonatomic, copy) NSArray<NSNumber *> *values;
// What this setting does and when. Orange when `warn` says the player has something pending.
@property (nonatomic, copy) NSString *(^note)(void);
@property (nonatomic, copy) BOOL (^warn)(void);
// action
@property (nonatomic, copy) void (^action)(void);
@property (nonatomic) BOOL destructive, disclosure;
@end
@implementation FNVRow @end

// ---- cell ---------------------------------------------------------------------------------
@interface FNVSettingCell : UITableViewCell
@property (nonatomic, strong) FNVRow *row;
@property (nonatomic, strong) UILabel *titleLabel, *valueLabel, *noteLabel;
@property (nonatomic, strong) UISlider *slider;
@property (nonatomic, strong) UISegmentedControl *segments;
- (void)refreshTexts;
// Puts the control back to what the setting is now, for when the setting changed from somewhere
// else (a preset moves a dozen rows at once, a write that failed must not leave the control
// showing a value the file does not have).
- (void)syncControl;
@end

@implementation FNVSettingCell
- (instancetype)initWithStyle:(UITableViewCellStyle)style reuseIdentifier:(NSString *)rid {
    self = [super initWithStyle:style reuseIdentifier:rid];
    if (!self) return self;
    self.selectionStyle = UITableViewCellSelectionStyleNone;
    _titleLabel = [UILabel new];
    _titleLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    _valueLabel = [UILabel new];
    _valueLabel.font = [UIFont monospacedDigitSystemFontOfSize:15 weight:UIFontWeightRegular];
    _valueLabel.textColor = UIColor.secondaryLabelColor;
    _valueLabel.textAlignment = NSTextAlignmentRight;
    [_valueLabel setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [_valueLabel setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView *top = [[UIStackView alloc] initWithArrangedSubviews:@[_titleLabel, _valueLabel]];
    top.spacing = 12;

    _slider = [UISlider new];
    [_slider addTarget:self action:@selector(sliderMoved) forControlEvents:UIControlEventValueChanged];
    [_slider addTarget:self action:@selector(sliderReleased)
      forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside | UIControlEventTouchCancel];
    _segments = [UISegmentedControl new];
    [_segments addTarget:self action:@selector(segmentPicked) forControlEvents:UIControlEventValueChanged];

    _noteLabel = [UILabel new];
    _noteLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote];
    _noteLabel.numberOfLines = 0;

    UIStackView *stack = [[UIStackView alloc] initWithArrangedSubviews:@[top, _slider, _segments, _noteLabel]];
    stack.axis = UILayoutConstraintAxisVertical;
    stack.spacing = 8;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [self.contentView addSubview:stack];
    UILayoutGuide *g = self.contentView.layoutMarginsGuide;
    [NSLayoutConstraint activateConstraints:@[
        [stack.leadingAnchor constraintEqualToAnchor:g.leadingAnchor],
        [stack.trailingAnchor constraintEqualToAnchor:g.trailingAnchor],
        [stack.topAnchor constraintEqualToAnchor:self.contentView.topAnchor constant:10],
        [stack.bottomAnchor constraintEqualToAnchor:self.contentView.bottomAnchor constant:-10],
    ]];
    return self;
}

- (void)setRow:(FNVRow *)row {
    _row = row;
    BOOL slider = row.kind == FNVRowSlider;
    _slider.hidden = !slider;
    _segments.hidden = slider;
    _titleLabel.text = row.title;
    _slider.accessibilityLabel = _segments.accessibilityLabel = row.title;
    if (slider) {
        _slider.minimumValue = (float)row.min; _slider.maximumValue = (float)row.max;
    } else {
        [_segments removeAllSegments];
        for (NSUInteger i = 0; i < row.options.count; i++)
            [_segments insertSegmentWithTitle:row.options[i] atIndex:i animated:NO];
    }
    [self syncControl];
    [self refreshTexts];
}

- (void)syncControl {
    FNVRow *r = _row;
    if (!r) return;
    double cur = r.get();
    if (r.kind == FNVRowSlider) {
        if (_slider.isTracking) return;       // never move a slider under the finger
        _slider.value = isnan(cur) ? (float)r.min : (float)cur;
    } else {
        // Cells are reused between rows, so a value that matches no segment ("Custom", or a
        // number the control has no segment for) must clear the selection, not inherit one.
        _segments.selectedSegmentIndex = UISegmentedControlNoSegment;
        for (NSUInteger i = 0; i < r.values.count; i++)
            if (r.values[i].doubleValue == cur) _segments.selectedSegmentIndex = (NSInteger)i;
    }
}

- (void)refreshTexts {
    FNVRow *r = _row;
    _valueLabel.text = r.valueText ? r.valueText(r.get()) : nil;
    NSString *n = r.note ? r.note() : nil;
    _noteLabel.text = n;
    _noteLabel.hidden = n.length == 0;
    _noteLabel.textColor = (r.warn && r.warn()) ? UIColor.systemOrangeColor : UIColor.secondaryLabelColor;
}

- (void)sliderMoved {
    // Snap to the row's step so the stored value is one the label can show exactly.
    double v = round(_slider.value / _row.step) * _row.step;
    v = MAX(_row.min, MIN(_row.max, v));
    _slider.value = (float)v;
    if (_row.commitOnRelease) { _valueLabel.text = _row.valueText ? _row.valueText(v) : nil; return; }
    _row.set(v);
}
- (void)sliderReleased {
    if (!_row.commitOnRelease) return;
    double v = round(_slider.value / _row.step) * _row.step;
    _row.set(MAX(_row.min, MIN(_row.max, v)));
}
- (void)segmentPicked {
    NSInteger i = _segments.selectedSegmentIndex;
    if (i < 0 || i >= (NSInteger)_row.values.count) return;
    _row.set(_row.values[(NSUInteger)i].doubleValue);
}
@end

// ---- the screen ---------------------------------------------------------------------------
@interface FNVSettingsViewController () <UITableViewDataSource, UITableViewDelegate,
                                         UIAdaptivePresentationControllerDelegate>
@end

@implementation FNVSettingsViewController {
    UITableView *_table;
    NSArray<NSString *> *_titles;
    NSArray<NSArray<FNVRow *> *> *_sections;
    NSArray<NSString *> *_footers;
}

static NSString *Pct(double v) { return [NSString stringWithFormat:@"%.0f%%", v * 100.0]; }

// Where the output resolution comes from before the first frame: the panel size the host was
// configured with. fnv_output_* is zero only in a build that has not configured the display.
static CGSize OutputSize(void) { return CGSizeMake(fnv_output_width(), fnv_output_height()); }

- (FNVRow *)sliderTitled:(NSString *)t min:(double)lo max:(double)hi step:(double)st
                     get:(double (^)(void))get set:(void (^)(double))set
                    text:(NSString *(^)(double))text note:(NSString *(^)(void))note {
    FNVRow *r = [FNVRow new];
    r.kind = FNVRowSlider; r.title = t; r.min = lo; r.max = hi; r.step = st;
    r.get = get; r.set = set; r.valueText = text; r.note = note;
    return r;
}

- (FNVRow *)segmentsTitled:(NSString *)t options:(NSArray<NSString *> *)o values:(NSArray<NSNumber *> *)v
                       get:(double (^)(void))get set:(void (^)(double))set note:(NSString *(^)(void))note {
    FNVRow *r = [FNVRow new];
    r.kind = FNVRowSegments; r.title = t; r.options = o; r.values = v;
    r.get = get; r.set = set; r.note = note;
    return r;
}

// ---- game graphics (SkyrimPrefs.ini) ------------------------------------------------------
// Everything in this block is read by the game when it STARTS. Each row therefore says two
// things when they differ: what the file will give the next launch (the control) and what the
// running game was started with (the orange note), so a change is never a silent no-op.

static const FNVQualityPreset kPresetValues[] = { FNVPresetLow, FNVPresetMedium, FNVPresetHigh, FNVPresetVeryHigh };
static NSArray<NSNumber *> *PresetValues(void) { return @[@0, @1, @2, @3]; }
static NSArray<NSString *> *PresetTitles(void) { return @[@"Low", @"Medium", @"High", @"Very High"]; }

// A number for the "running with" half of a note. The launch value can be absent: the shipped
// default file has no iShadowMapResolution, and the game then uses a value of its own.
static NSString *Running(double v, NSString *format) {
    return isnan(v) ? @"its built-in value" : [NSString stringWithFormat:format, v];
}

// Appended to a row's own text when its setting has been changed since the game started.
static NSString *Pending(NSString *plain, BOOL changed, NSString *runningWith) {
    if (!changed) return plain;
    return [NSString stringWithFormat:@"%@\nRestart the game to apply. It is running with %@ now.", plain, runningWith];
}

- (FNVRow *)infoRow:(NSString *)text {
    FNVRow *r = [FNVRow new];
    r.kind = FNVRowInfo; r.note = ^NSString *{ return text; };
    return r;
}

// The preset row, and through `detailRows` the rows under it. With no prefs file there is
// nothing to read or write, and the screen says so rather than showing controls that do nothing.
- (NSArray<FNVRow *> *)presetRows:(NSArray<FNVRow *> **)detailRows {
    FNVGameGraphics *g = FNVSettings.shared.gameGraphics;
    __weak typeof(self) weak = self;
    if (!g) {
        *detailRows = @[];
        return @[[self infoRow:@"SkyrimPrefs.ini was not found, so the game's own graphics settings are not available. The settings under Rendering below still work."]];
    }

    NSMutableArray<FNVRow *> *detail = [NSMutableArray array];

    FNVRow *preset = nil;
    if (g.presetsAvailable) {
        preset = [self segmentsTitled:@"Quality preset" options:PresetTitles() values:PresetValues()
            get:^double{ return (double)[g matchAtLaunch:NO].preset; }
            set:^(double v){ [weak choosePreset:kPresetValues[(NSInteger)v]]; }
            note:^NSString *{ return [g presetStatusText]; }];
        preset.valueText = ^NSString *(double v){ return v < 0 ? @"Custom" : FNVQualityPresetName((FNVQualityPreset)v); };
        preset.warn = ^BOOL{ return [g changedSinceLaunch]; };
    } else {
        preset = [self infoRow:[NSString stringWithFormat:@"%@ Quality presets and the grouped distance settings are not offered without them; the settings below that do not need them still work.", g.presetProblem]];
    }

    // ---- single settings, each with its own scale
    FNVRow *tex = [self segmentsTitled:@"Texture detail" options:@[@"Full", @"Half", @"Quarter"] values:@[@0, @1, @2]
        get:^double{ return [g valueOfKnob:FNVKnobTextureSkip atLaunch:NO]; }
        set:^(double v){ [weak setKnob:FNVKnobTextureSkip value:v]; }
        note:^NSString *{
            NSString *run = Running([g valueOfKnob:FNVKnobTextureSkip atLaunch:YES], @"iTexMipMapSkip %.0f");
            return Pending(@"How large the game's textures are loaded. Each step down loads every texture one size smaller, half the width and height; skipping one level is what stopped the early out-of-memory crashes on the iPad.",
                           [g knobChangedSinceLaunch:FNVKnobTextureSkip], run);
        }];
    tex.valueText = ^NSString *(double v){
        return isnan(v) ? @"Not set" : (v == 0 ? @"Full size" : (v == 1 ? @"Half size" : (v == 2 ? @"Quarter size" : [NSString stringWithFormat:@"Skip %.0f", v])));
    };
    tex.warn = ^BOOL{ return [g knobChangedSinceLaunch:FNVKnobTextureSkip]; };

    FNVRow *aniso = [self segmentsTitled:@"Anisotropic filtering" options:@[@"Off", @"2×", @"4×", @"8×", @"16×"]
        values:@[@1, @2, @4, @8, @16]
        get:^double{ return [g valueOfKnob:FNVKnobAnisotropy atLaunch:NO]; }
        set:^(double v){ [weak setKnob:FNVKnobAnisotropy value:v]; }
        note:^NSString *{
            double run = [g valueOfKnob:FNVKnobAnisotropy atLaunch:YES];
            return Pending(@"Keeps textures sharp when seen at a slant, such as the ground ahead of you. Higher costs more GPU time.",
                           [g knobChangedSinceLaunch:FNVKnobAnisotropy], run <= 1 ? @"Off" : Running(run, @"%.0f×"));
        }];
    aniso.valueText = ^NSString *(double v){ return isnan(v) ? @"Not set" : (v <= 1 ? @"Off" : [NSString stringWithFormat:@"%.0f×", v]); };
    aniso.warn = ^BOOL{ return [g knobChangedSinceLaunch:FNVKnobAnisotropy]; };

    FNVRow *shRes = [self segmentsTitled:@"Shadow resolution" options:@[@"512", @"1024", @"2048", @"4096"]
        values:@[@512, @1024, @2048, @4096]
        get:^double{ return [g valueOfKnob:FNVKnobShadowResolution atLaunch:NO]; }
        set:^(double v){ [weak setKnob:FNVKnobShadowResolution value:v]; }
        note:^NSString *{
            double run = [g valueOfKnob:FNVKnobShadowResolution atLaunch:YES];
            return Pending(@"How sharp shadow edges are. Each step up quadruples the size of the shadow maps.",
                           [g knobChangedSinceLaunch:FNVKnobShadowResolution], Running(run, @"%.0f"));
        }];
    shRes.valueText = ^NSString *(double v){ return isnan(v) ? @"Not set" : [NSString stringWithFormat:@"%.0f", v]; };
    shRes.warn = ^BOOL{ return [g knobChangedSinceLaunch:FNVKnobShadowResolution]; };

    FNVRow *shDist = [self sliderTitled:@"Shadow distance" min:FNVGameGraphics.shadowDistanceMin max:FNVGameGraphics.shadowDistanceMax step:500
        get:^double{ return [g valueOfKnob:FNVKnobShadowDistance atLaunch:NO]; }
        set:^(double v){
            double cur = [g valueOfKnob:FNVKnobShadowDistance atLaunch:NO];
            if (!isnan(cur) && fabs(cur - v) < 0.5) return;         // lifting the finger without moving is not a change
            [weak setKnob:FNVKnobShadowDistance value:v];
        }
        text:^NSString *(double v){ return isnan(v) ? @"Not set" : [NSString stringWithFormat:@"%.0f", v]; }
        note:^NSString *{
            double run = [g valueOfKnob:FNVKnobShadowDistance atLaunch:YES];
            return Pending(@"How far from you shadows are drawn. The presets use 2000 (Low), 2500 (Medium), 4000 (High) and 8000 (Very High).",
                           [g knobChangedSinceLaunch:FNVKnobShadowDistance], Running(run, @"%.0f"));
        }];
    shDist.commitOnRelease = YES;
    shDist.warn = ^BOOL{ return [g knobChangedSinceLaunch:FNVKnobShadowDistance]; };

    [detail addObjectsFromArray:@[tex, aniso, shRes, shDist]];

    // ---- groups: the presets' own grouping, one preset's values for just these settings
    if (g.presetsAvailable) {
        struct { FNVGraphicsGroup group; NSString *note; } groups[] = {
            { FNVGroupDrawDistance, @"How far objects, actors and items stay visible before fading out, how far terrain detail reaches, and when meshes switch to simpler versions." },
            { FNVGroupTrees, @"How far away trees are loaded, and where they switch to their simpler version." },
            { FNVGroupGrass, @"Where grass starts to fade out, and whether the game uses its 3.0 grass shader. Low sets the fade distance to 0." },
            { FNVGroupWater, @"What the water reflects. Low: the sky only. Medium: the land. High: land, trees and objects. Very High: all of them and the sky." },
        };
        for (size_t i = 0; i < sizeof groups / sizeof groups[0]; i++) {
            FNVGraphicsGroup grp = groups[i].group; NSString *text = groups[i].note;
            FNVRow *r = [self segmentsTitled:FNVGraphicsGroupName(grp) options:PresetTitles() values:PresetValues()
                get:^double{ return (double)[g presetOfGroup:grp atLaunch:NO]; }
                set:^(double v){ [weak setGroup:grp toPreset:kPresetValues[(NSInteger)v]]; }
                note:^NSString *{
                    NSString *plain = [g presetOfGroup:grp atLaunch:NO] == FNVPresetCustom
                        ? [text stringByAppendingString:@" Your values match none of the presets; choosing one replaces them."] : text;
                    return Pending(plain, [g groupChangedSinceLaunch:grp],
                                   FNVQualityPresetName([g presetOfGroup:grp atLaunch:YES]));
                }];
            r.valueText = ^NSString *(double v){ return FNVQualityPresetName((FNVQualityPreset)v); };
            r.warn = ^BOOL{ return [g groupChangedSinceLaunch:grp]; };
            [detail addObject:r];
        }
    }
    *detailRows = detail;
    return @[preset];
}

// A tap on a preset. Applying one writes a few dozen settings, so when that would throw away
// values the player set by hand, or make the textures bigger on a device that runs close to its
// memory limit, it asks first and says exactly what changes.
- (void)choosePreset:(FNVQualityPreset)preset {
    FNVGameGraphics *g = FNVSettings.shared.gameGraphics;
    FNVPresetMatch *now = [g matchAtLaunch:NO];
    FNVPresetPlan *plan = [g planForPreset:preset keepTextureDetail:NO];
    if (plan.changes == 0) { [_table reloadData]; return; }
    BOOL replacesCustom = now.preset == FNVPresetCustom;
    if (!replacesCustom && !plan.raisesTextureMemory) { [self apply:preset keepTexture:NO]; return; }

    NSMutableString *msg = [NSMutableString string];
    if (replacesCustom)
        [msg appendFormat:@"Your settings are not exactly one preset. This sets %lu of them to %@'s values, replacing any you chose yourself. ",
            (unsigned long)plan.changes, FNVQualityPresetName(preset)];
    if (plan.raisesTextureMemory)
        [msg appendFormat:@"It also loads full-size textures instead of smaller ones (iTexMipMapSkip %ld to %ld). Smaller textures are what stopped the early out-of-memory crashes, so this uses more memory. ",
            (long)plan.textureSkipNow, (long)plan.textureSkipThen];
    [msg appendString:@"Only graphics settings change; your controls, volumes and the rest of the file stay as they are. It takes effect the next time you launch the game."];
    [msg appendString:g.backupExists
        ? @"\n\nThe copy of your file from before this screen first changed it is kept as it is (SkyrimPrefs.ini.before-ios-graphics)."
        : @"\n\nA copy of your file as it is now is kept first, as SkyrimPrefs.ini.before-ios-graphics."];

    UIAlertController *a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Apply %@?", FNVQualityPresetName(preset)]
        message:msg preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction *x) {
        [self->_table reloadData];            // the segment the finger moved to is not the setting
    }]];
    if (plan.raisesTextureMemory)
        [a addAction:[UIAlertAction actionWithTitle:@"Apply, keep my texture detail" style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
            [self apply:preset keepTexture:YES];
        }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Apply" style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
        [self apply:preset keepTexture:NO];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)apply:(FNVQualityPreset)preset keepTexture:(BOOL)keep {
    if (![FNVSettings.shared.gameGraphics applyPreset:preset keepTextureDetail:keep]) [self reportWriteFailure];
}
- (void)setKnob:(FNVGraphicsKnob)k value:(double)v {
    if (![FNVSettings.shared.gameGraphics setKnob:k value:v]) [self reportWriteFailure];
}
- (void)setGroup:(FNVGraphicsGroup)g toPreset:(FNVQualityPreset)p {
    if (![FNVSettings.shared.gameGraphics setGroup:g toPreset:p]) [self reportWriteFailure];
}
// The model re-reads the file after every attempt, so the controls already show what is really
// there; this only says why they snapped back.
- (void)reportWriteFailure {
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Could not save"
        message:@"SkyrimPrefs.ini was not changed. The settings shown are what the file holds."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)buildRows {
    FNVSettings *s = FNVSettings.shared;

    // ---- Graphics ----
    FNVRow *scale = [self sliderTitled:@"Render scale"
        min:FNVSettings.renderScaleMin max:FNVSettings.renderScaleMax step:5
        get:^double{ return (double)s.renderScalePct; }
        set:^(double v){ s.renderScalePct = (NSInteger)v; }
        text:^NSString *(double v){ return [NSString stringWithFormat:@"%.0f%%", v]; }
        note:^NSString *{
            CGSize out = OutputSize();
            CGSize in = [FNVSettings renderSizeForScale:s.renderScalePct output:out];
            NSString *size = in.width ? [NSString stringWithFormat:@"%.0f × %.0f, scaled to %.0f × %.0f. ",
                                         in.width, in.height, out.width, out.height] : @"";
            // The guest chooses its resolution once, when it starts, so this is the one setting
            // here that cannot apply live. Say so up front rather than letting the player drag
            // the slider and wonder why nothing happened.
            // Measured on the iPad on 30 November (docs/WORK-PLAN.md item 3): the GPU's median
            // frame was 18.8 to 23.3 ms against 20.6 to 25.1 ms for the main thread, so the
            // device is no longer waiting on drawing and a lower scale mostly costs sharpness.
            // Still adjustable and visible, but not offered as the thing that will fix speed.
            NSString *lever = @" Lowering it costs sharpness and now buys little speed: on the iPad the game's own processing takes about as long per frame as the drawing does.";
            if (s.renderScaleNeedsRestart)
                return [NSString stringWithFormat:@"Restart the game to apply. It is running at %ld%% now. After a restart: %@%@",
                        (long)s.launchRenderScalePct, size, lever];
            return [[size stringByAppendingString:@"The game picks its resolution when it starts, so a change takes effect the next time you launch it."]
                    stringByAppendingString:lever];
        }];
    scale.warn = ^BOOL{ return s.renderScaleNeedsRestart; };

    FNVRow *up = [self segmentsTitled:@"Upscaler"
        options:@[@"Bilinear", @"MetalFX Spatial"] values:@[@0, @1]
        get:^double{ return (double)s.upscaler; }
        set:^(double v){ s.upscaler = (NSInteger)v; }
        note:^NSString *{
            // The renderer only upscales a picture that is not already output-sized, and the
            // size it renders at was fixed at launch, so it is the launch scale that decides.
            if (s.launchRenderScalePct >= 100)
                return @"No effect right now: this session renders at full resolution, so there is nothing to scale up. Applies immediately once you render below 100%.";
            return @"Applies immediately. MetalFX Spatial reconstructs more detail than Bilinear, at some GPU cost.";
        }];

    FNVRow *aa = [self segmentsTitled:@"Anti-aliasing"
        options:@[@"Off", @"SMAA", @"FXAA"] values:@[@0, @1, @2]
        get:^double{ return (double)s.antiAliasing; }
        set:^(double v){ s.antiAliasing = (NSInteger)v; }
        note:^NSString *{
            return @"Applies immediately. Runs on the game's internal image, before it is scaled up. SMAA makes more passes per frame than FXAA.";
        }];

    // ---- Controls ----
    FNVRow *vis = [self segmentsTitled:@"On-screen controls"
        options:@[@"Always", @"Automatic", @"Never"]
        values:@[@(FNVControlsAlways), @(FNVControlsAutomatic), @(FNVControlsNever)]
        get:^double{ return (double)s.controlsVisibility; }
        set:^(double v){ s.controlsVisibility = (FNVControlsVisibility)(NSInteger)v; }
        note:^NSString *{
            switch (s.controlsVisibility) {
            case FNVControlsAlways: return @"The controls are always on screen.";
            case FNVControlsNever:
                return @"Hidden, and they no longer take touches: for playing with a gamepad. The Settings button still shows in menus so you can bring them back.";
            case FNVControlsAutomatic:
                if (!FNVSettingsControllerDetectionWired)
                    return @"Hides the controls while a gamepad is connected. Gamepad support is not built yet, so for now this behaves exactly like Always.";
                return fnv_pad_connected() ? @"A gamepad is connected, so the controls are hidden."
                                           : @"No gamepad connected, so the controls are showing. They hide when one connects.";
            }
            return nil;
        }];
    vis.warn = ^BOOL{ return s.controlsVisibility == FNVControlsAutomatic && !FNVSettingsControllerDetectionWired; };

    FNVRow *size = [self sliderTitled:@"Control size"
        min:FNVSettings.controlScaleMin max:FNVSettings.controlScaleMax step:0.05
        get:^double{ return s.controlScale; } set:^(double v){ s.controlScale = (CGFloat)v; }
        text:^NSString *(double v){ return Pct(v); }
        note:^NSString *{ return @"Scales every button. Resize one button on its own from Edit Control Layout."; }];

    FNVRow *opacity = [self sliderTitled:@"Control opacity"
        min:FNVSettings.controlOpacityMin max:FNVSettings.controlOpacityMax step:0.05
        get:^double{ return s.controlOpacity; } set:^(double v){ s.controlOpacity = (CGFloat)v; }
        text:^NSString *(double v){ return Pct(v); } note:nil];

    FNVRow *look = [self sliderTitled:@"Camera sensitivity"
        min:FNVSettings.lookGainMin max:FNVSettings.lookGainMax step:0.1
        get:^double{ return s.lookGain; } set:^(double v){ s.lookGain = (CGFloat)v; }
        text:^NSString *(double v){ return [NSString stringWithFormat:@"%.1f×", v]; }
        note:^NSString *{ return @"How far the camera turns for the same finger movement."; }];

    FNVRow *radius = [self sliderTitled:@"Movement stick radius"
        min:FNVSettings.movementRadiusMin max:FNVSettings.movementRadiusMax step:2
        get:^double{ return s.movementRadius; } set:^(double v){ s.movementRadius = (CGFloat)v; }
        text:^NSString *(double v){ return [NSString stringWithFormat:@"%.0f pt", v]; }
        note:^NSString *{ return @"How far your thumb moves from where it lands for full speed. Smaller reaches full speed sooner."; }];

    FNVRow *edit = [FNVRow new];
    edit.kind = FNVRowAction; edit.title = @"Edit Control Layout…"; edit.disclosure = YES;
    __weak typeof(self) weak = self;
    edit.action = ^{ if (weak.onEditLayout) weak.onEditLayout(); };

    FNVRow *reset = [FNVRow new];
    reset.kind = FNVRowAction; reset.title = @"Reset Settings to Defaults"; reset.destructive = YES;
    reset.action = ^{ [weak confirmReset]; };

    // The order is the order of importance to someone who opened this to "make it run better":
    // what the game itself will do (which preset, then the individual settings), then the
    // rendering this app adds around it, then the controls.
    NSArray<FNVRow *> *detail = nil;
    NSArray<FNVRow *> *presetSection = [self presetRows:&detail];
    NSMutableArray<NSString *> *titles = [NSMutableArray array], *footers = [NSMutableArray array];
    NSMutableArray<NSArray<FNVRow *> *> *sections = [NSMutableArray array];
    void (^add)(NSString *, NSArray<FNVRow *> *, NSString *) = ^(NSString *t, NSArray<FNVRow *> *r, NSString *f) {
        [titles addObject:t]; [sections addObject:r]; [footers addObject:f];
    };
    add(@"Game graphics", presetSection,
        FNVSettings.shared.gameGraphics
        ? @"Skyrim reads these when it starts. A change is saved to SkyrimPrefs.ini now and takes effect the next time you launch the game; the note under a setting says what the running game started with. Only the settings you change are written: the rest of the file stays as it is, and a copy of it from before your first change is kept as SkyrimPrefs.ini.before-ios-graphics."
        : @"");
    if (detail.count)
        add(@"Detail", detail, @"Anti-aliasing is set under Rendering; the anti-aliasing lines in the preset files are not used.");
    add(@"Rendering", @[scale, up, aa], @"Upscaler and anti-aliasing apply at once. Render scale applies the next time you launch the game.");
    add(@"On-screen controls", @[vis, size, opacity, look, radius], @"");
    add(@"Layout", @[edit], @"Move, resize or hide individual buttons, separately for play and for menus.");
    add(@"", @[reset],
        @"Resets render scale, upscaler, anti-aliasing and the controls on this screen. It does not touch the game graphics above (choose a preset to change those) or your control layout; reset that from the layout editor.\n\nThis screen opens from the Settings button in the top right of the main menu and of every in-game menu (press Menu in play to get to one). It is never on screen during play, so it cannot be hit in a fight.");
    _titles = titles; _sections = sections; _footers = footers;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"Settings";
    self.navigationItem.rightBarButtonItem =
        [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                                                      target:self action:@selector(done)];
    [self buildRows];
    _table = [[UITableView alloc] initWithFrame:self.view.bounds style:UITableViewStyleInsetGrouped];
    _table.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _table.dataSource = self; _table.delegate = self;
    _table.rowHeight = UITableViewAutomaticDimension;
    _table.estimatedRowHeight = 96;
    [self.view addSubview:_table];
    // The render scale's "restart" state and the upscaler's note depend on other settings, and
    // the settings can change from elsewhere, so re-read the labels whenever any of them does.
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(refresh)
        name:FNVSettingsDidChangeNotification object:nil];
    // A preset moves a dozen rows at once, and the controls must follow the file, not the tap.
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(refresh)
        name:FNVGameGraphicsDidChangeNotification object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    // The game writes to this file too, so what the screen shows is read when it opens.
    [FNVSettings.shared.gameGraphics reload];
    [_table reloadData];
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    // A sheet can also be dismissed by swiping it down, which never passes through done.
    self.navigationController.presentationController.delegate = self;
}
- (void)presentationControllerDidDismiss:(UIPresentationController *)p {
    if (self.onDismiss) self.onDismiss();
}

- (void)dealloc { [NSNotificationCenter.defaultCenter removeObserver:self]; }

- (void)done {
    [self dismissViewControllerAnimated:YES completion:^{
        if (self.onDismiss) self.onDismiss();
    }];
}

// Re-reads every visible label, and puts each control back to what its setting is now, except a
// slider being dragged: it is not rebuilt under the finger. Heights are recomputed only if a
// note changed length.
- (void)refresh {
    BOOL grew = NO;
    for (FNVSettingCell *c in _table.visibleCells) {
        if (![c isKindOfClass:FNVSettingCell.class]) continue;
        NSString *before = c.noteLabel.text;
        [c syncControl];
        [c refreshTexts];
        if (![before ?: @"" isEqualToString:c.noteLabel.text ?: @""]) grew = YES;
    }
    if (grew) [_table performBatchUpdates:nil completion:nil];
}

- (void)confirmReset {
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Reset settings?"
        message:@"Render scale, upscaler, anti-aliasing and the control settings go back to their defaults. The game graphics (SkyrimPrefs.ini) and your control layout are kept."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Reset" style:UIAlertActionStyleDestructive handler:^(UIAlertAction *x) {
        [FNVSettings.shared resetGraphicsSettings];
        [FNVSettings.shared resetControlSettings];
        [self->_table reloadData];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

// ---- table --------------------------------------------------------------------------------
- (NSInteger)numberOfSectionsInTableView:(UITableView *)t { return (NSInteger)_sections.count; }
- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s { return (NSInteger)_sections[(NSUInteger)s].count; }
- (NSString *)tableView:(UITableView *)t titleForHeaderInSection:(NSInteger)s {
    return _titles[(NSUInteger)s].length ? _titles[(NSUInteger)s] : nil;
}
- (NSString *)tableView:(UITableView *)t titleForFooterInSection:(NSInteger)s {
    return _footers[(NSUInteger)s].length ? _footers[(NSUInteger)s] : nil;
}

- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)ip {
    FNVRow *row = _sections[(NSUInteger)ip.section][(NSUInteger)ip.row];
    if (row.kind == FNVRowAction) {
        UITableViewCell *c = [t dequeueReusableCellWithIdentifier:@"action"]
            ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"action"];
        UIListContentConfiguration *cfg = [UIListContentConfiguration cellConfiguration];
        cfg.text = row.title;
        cfg.textProperties.color = row.destructive ? UIColor.systemRedColor : UIColor.labelColor;
        c.contentConfiguration = cfg;
        c.accessoryType = row.disclosure ? UITableViewCellAccessoryDisclosureIndicator : UITableViewCellAccessoryNone;
        return c;
    }
    if (row.kind == FNVRowInfo) {
        UITableViewCell *c = [t dequeueReusableCellWithIdentifier:@"info"]
            ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"info"];
        UIListContentConfiguration *cfg = [UIListContentConfiguration cellConfiguration];
        cfg.text = row.note();
        cfg.textProperties.font = [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote];
        cfg.textProperties.color = UIColor.secondaryLabelColor;
        cfg.textProperties.numberOfLines = 0;
        c.contentConfiguration = cfg;
        c.selectionStyle = UITableViewCellSelectionStyleNone;
        return c;
    }
    NSString *rid = row.kind == FNVRowSlider ? @"slider" : @"segments";
    FNVSettingCell *c = [t dequeueReusableCellWithIdentifier:rid]
        ?: [[FNVSettingCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:rid];
    c.row = row;
    return c;
}

- (void)tableView:(UITableView *)t didSelectRowAtIndexPath:(NSIndexPath *)ip {
    FNVRow *row = _sections[(NSUInteger)ip.section][(NSUInteger)ip.row];
    [t deselectRowAtIndexPath:ip animated:YES];
    if (row.kind == FNVRowAction && row.action) row.action();
}
@end
