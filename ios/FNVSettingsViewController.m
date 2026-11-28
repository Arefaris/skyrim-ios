#import "FNVSettingsViewController.h"
#import "FNVSettings.h"
#import "FNVLayoutStore.h"
#import "FNVLayoutProfiles.h"
#include "FNVDisplay.h"
#include "FNVPad.h"

// ---- rows ---------------------------------------------------------------------------------
// The screen is a list of small descriptions of rows, not a pile of controls wired by hand:
// each row knows how to read and write its own setting and what to say about it, so adding a
// setting is one entry and the "what takes effect when" note stays next to the thing it is
// about.
typedef NS_ENUM(NSInteger, FNVRowKind) { FNVRowSlider, FNVRowSegments, FNVRowAction };

@interface FNVRow : NSObject
@property (nonatomic) FNVRowKind kind;
@property (nonatomic, copy) NSString *title;
// slider
@property (nonatomic) double min, max, step;
@property (nonatomic, copy) double (^get)(void);
@property (nonatomic, copy) void (^set)(double);
@property (nonatomic, copy) NSString *(^valueText)(double);
// segments: titles, and the setting value each one stands for (their order is the screen's)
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
        _slider.value = (float)row.get();
    } else {
        [_segments removeAllSegments];
        for (NSUInteger i = 0; i < row.options.count; i++)
            [_segments insertSegmentWithTitle:row.options[i] atIndex:i animated:NO];
        double cur = row.get();
        for (NSUInteger i = 0; i < row.values.count; i++)
            if (row.values[i].doubleValue == cur) _segments.selectedSegmentIndex = (NSInteger)i;
    }
    [self refreshTexts];
}

- (void)refreshTexts {
    FNVRow *r = _row;
    _valueLabel.text = r.kind == FNVRowSlider && r.valueText ? r.valueText(r.get()) : nil;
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
    _row.set(v);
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
            if (s.renderScaleNeedsRestart)
                return [NSString stringWithFormat:@"Restart the game to apply. It is running at %ld%% now. After a restart: %@",
                        (long)s.launchRenderScalePct, size];
            return [size stringByAppendingString:@"The game picks its resolution when it starts, so a change takes effect the next time you launch it."];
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

    FNVRow *share = [FNVRow new];
    share.kind = FNVRowAction; share.title = @"Copy Layout for Sharing";
    share.action = ^{ [weak copyLayout]; };
    share.note = ^NSString *{
        NSString *model = FNVDeviceModelIdentifier();
        NSString *profile = FNVLayoutStore.shared.profileName;
        return profile.length
            ? [NSString stringWithFormat:@"This %@ starts from the built-in layout for the %@.",
                                         model.length ? model : @"device", profile]
            : [NSString stringWithFormat:@"No built-in layout for %@ yet, so this one starts from the standard positions.",
                                         model.length ? model : @"this device"];
    };

    FNVRow *reset = [FNVRow new];
    reset.kind = FNVRowAction; reset.title = @"Reset Settings to Defaults"; reset.destructive = YES;
    reset.action = ^{ [weak confirmReset]; };

    _titles = @[@"Graphics", @"On-screen controls", @"Layout", @""];
    _sections = @[@[scale, up, aa], @[vis, size, opacity, look, radius], @[edit, share], @[reset]];
    _footers = @[@"",
                 @"",
                 @"Move, resize or hide individual buttons, separately for play and for menus.\n\nCopying puts the whole arrangement on the clipboard as text. Send it in and it can ship as the starting layout for everyone with the same device.",
                 @"Resets the settings on this screen. It does not touch your control layout; reset that from the layout editor.\n\nThis screen opens from the Settings button in the top right of the main menu and of every in-game menu (press Menu in play to get to one). It is never on screen during play, so it cannot be hit in a fight."];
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

// Re-reads every visible label without touching the controls, so a slider being dragged is
// not rebuilt under the finger. Heights are recomputed only if a note changed length.
- (void)refresh {
    BOOL grew = NO;
    for (FNVSettingCell *c in _table.visibleCells) {
        if (![c isKindOfClass:FNVSettingCell.class]) continue;
        NSString *before = c.noteLabel.text;
        [c refreshTexts];
        if (![before ?: @"" isEqualToString:c.noteLabel.text ?: @""]) grew = YES;
    }
    if (grew) [_table performBatchUpdates:nil completion:nil];
}

// The clipboard, not a file: the point is to paste it into a message, and a file in a
// container the player cannot easily reach would need a share sheet to get to the same place.
- (void)copyLayout {
    NSDictionary *layout = [FNVLayoutStore.shared exportedLayout];
    NSError *e = nil;
    NSData *json = [NSJSONSerialization dataWithJSONObject:layout
                                                   options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys
                                                     error:&e];
    NSString *text = json ? [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding] : nil;
    if (!text) {
        [self alert:@"Could not copy the layout" message:e.localizedDescription ?: @"The layout could not be written out."];
        return;
    }
    UIPasteboard.generalPasteboard.string = text;
    NSUInteger n = ((NSDictionary *)layout[@"layout"]).count;
    [self alert:@"Layout copied"
        message:[NSString stringWithFormat:@"%lu button%@ with changes, as text on the clipboard. Paste it anywhere.",
                                           (unsigned long)n, n == 1 ? @"" : @"s"]];
}

- (void)alert:(NSString *)title message:(NSString *)message {
    UIAlertController *a = [UIAlertController alertControllerWithTitle:title message:message
                                                        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)confirmReset {
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Reset settings?"
        message:@"Graphics and control settings go back to their defaults. Your control layout is kept."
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
