#import "FNVLayoutEditorController.h"
#import "FNVSettings.h"

// A stand-in for one control. Round, like the real ones, and hit-tested as a circle so two
// neighbours whose square bounds overlap can still be told apart.
@interface FNVEditorDisc : UIView
@property (nonatomic) const FNVControl *control;
@property (nonatomic, strong) UILabel *caption;
@end
@implementation FNVEditorDisc
- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent *)e {
    CGFloat r = self.bounds.size.width / 2;
    return hypot(p.x - r, p.y - r) <= r;
}
@end

@interface FNVLayoutEditorController () <UIGestureRecognizerDelegate>
@end

@implementation FNVLayoutEditorController {
    NSMutableArray<FNVEditorDisc *> *_discs;
    FNVEditorDisc *_selected;
    CGPoint _dragStart;

    UIVisualEffectView *_bar;
    UISegmentedControl *_setPicker;
    UIButton *_resetAll;
    UILabel *_hint;

    UIVisualEffectView *_inspector;
    UILabel *_inspTitle, *_inspSub, *_inspNote, *_sizeValue, *_shownLabel;
    UISlider *_sizeSlider;
    UISwitch *_shown;
    UIButton *_resetOne;
    UIStackView *_inspStack;
}

- (instancetype)init {
    self = [super init];
    if (!self) return self;
    self.modalPresentationStyle = UIModalPresentationOverFullScreen;
    self.modalTransitionStyle = UIModalTransitionStyleCrossDissolve;
    // Dark regardless of the system setting: the panels float over a game picture that is dark
    // far more often than not, and a white sheet over a night scene hides what is being edited.
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    return self;
}

// ---- setup --------------------------------------------------------------------------------
- (void)viewDidLoad {
    [super viewDidLoad];
    // A dim, not an opaque cover: the game stays visible so the player can judge a placement
    // against the picture, while the real overlay (hidden by the owner) is not drawn twice.
    self.view.backgroundColor = [UIColor.blackColor colorWithAlphaComponent:0.42];

    _discs = [NSMutableArray array];
    for (NSUInteger i = 0; i < kFNVControlCount; i++) {
        FNVEditorDisc *d = [FNVEditorDisc new];
        d.control = &kFNVControls[i];
        d.layer.borderWidth = 1.5;
        d.caption = [UILabel new];
        d.caption.textColor = UIColor.whiteColor;
        d.caption.textAlignment = NSTextAlignmentCenter;
        d.caption.adjustsFontSizeToFitWidth = YES;
        d.caption.minimumScaleFactor = 0.6;
        [d addSubview:d.caption];
        UIPanGestureRecognizer *pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(pan:)];
        pan.maximumNumberOfTouches = 1;
        [d addGestureRecognizer:pan];
        [d addGestureRecognizer:[[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(tapDisc:)]];
        [self.view addSubview:d];
        [_discs addObject:d];
    }
    UITapGestureRecognizer *bg = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(tapBackground:)];
    bg.delegate = self;
    [self.view addGestureRecognizer:bg];

    [self buildBar];
    [self buildInspector];
    _setPicker.selectedSegmentIndex = self.layoutSet == FNVLayoutSetMenu ? 1 : 0;
    [self select:nil];
}

- (void)buildBar {
    _bar = [[UIVisualEffectView alloc] initWithEffect:[UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemMaterialDark]];
    _bar.layer.cornerRadius = 16; _bar.clipsToBounds = YES;
    _setPicker = [[UISegmentedControl alloc] initWithItems:@[@"Gameplay", @"Menus"]];
    [_setPicker addTarget:self action:@selector(setChanged) forControlEvents:UIControlEventValueChanged];

    UIButtonConfiguration *rc = [UIButtonConfiguration plainButtonConfiguration];
    rc.title = @"Reset to Defaults";
    rc.baseForegroundColor = UIColor.systemRedColor;
    _resetAll = [UIButton buttonWithConfiguration:rc primaryAction:nil];
    [_resetAll addTarget:self action:@selector(confirmResetAll) forControlEvents:UIControlEventTouchUpInside];

    UIButtonConfiguration *dc = [UIButtonConfiguration filledButtonConfiguration];
    dc.title = @"Done";
    UIButton *done = [UIButton buttonWithConfiguration:dc primaryAction:nil];
    [done addTarget:self action:@selector(done) forControlEvents:UIControlEventTouchUpInside];

    UIStackView *row = [[UIStackView alloc] initWithArrangedSubviews:@[_setPicker, _resetAll, done]];
    row.spacing = 10; row.alignment = UIStackViewAlignmentCenter;
    row.translatesAutoresizingMaskIntoConstraints = NO;
    [_bar.contentView addSubview:row];
    [NSLayoutConstraint activateConstraints:@[
        [row.leadingAnchor constraintEqualToAnchor:_bar.contentView.leadingAnchor constant:10],
        [row.trailingAnchor constraintEqualToAnchor:_bar.contentView.trailingAnchor constant:-10],
        [row.centerYAnchor constraintEqualToAnchor:_bar.contentView.centerYAnchor],
    ]];
    [self.view addSubview:_bar];

    _hint = [UILabel new];
    _hint.text = @"Drag a button to move it. Tap one to resize or hide it.";
    _hint.font = [UIFont systemFontOfSize:14 weight:UIFontWeightMedium];
    _hint.textColor = [UIColor.whiteColor colorWithAlphaComponent:0.85];
    _hint.textAlignment = NSTextAlignmentCenter;
    [self.view addSubview:_hint];
}

- (void)buildInspector {
    _inspector = [[UIVisualEffectView alloc] initWithEffect:[UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemMaterialDark]];
    _inspector.layer.cornerRadius = 16; _inspector.clipsToBounds = YES;

    _inspTitle = [UILabel new];
    _inspTitle.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
    _inspSub = [UILabel new];
    _inspSub.font = [UIFont systemFontOfSize:13]; _inspSub.textColor = UIColor.secondaryLabelColor;
    _inspSub.textAlignment = NSTextAlignmentRight;
    UIStackView *head = [[UIStackView alloc] initWithArrangedSubviews:@[_inspTitle, _inspSub]];

    UILabel *sizeName = [UILabel new]; sizeName.text = @"Size"; sizeName.font = [UIFont systemFontOfSize:15];
    _sizeSlider = [UISlider new];
    [_sizeSlider addTarget:self action:@selector(sizeMoved) forControlEvents:UIControlEventValueChanged];
    _sizeValue = [UILabel new];
    _sizeValue.font = [UIFont monospacedDigitSystemFontOfSize:14 weight:UIFontWeightRegular];
    _sizeValue.textColor = UIColor.secondaryLabelColor;
    [_sizeValue.widthAnchor constraintEqualToConstant:46].active = YES;
    [sizeName setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView *sizeRow = [[UIStackView alloc] initWithArrangedSubviews:@[sizeName, _sizeSlider, _sizeValue]];
    sizeRow.spacing = 10; sizeRow.alignment = UIStackViewAlignmentCenter;

    _shownLabel = [UILabel new]; _shownLabel.font = [UIFont systemFontOfSize:15];
    _shown = [UISwitch new];
    [_shown addTarget:self action:@selector(shownToggled) forControlEvents:UIControlEventValueChanged];
    UIStackView *shownRow = [[UIStackView alloc] initWithArrangedSubviews:@[_shownLabel, _shown]];
    shownRow.alignment = UIStackViewAlignmentCenter;

    _inspNote = [UILabel new];
    _inspNote.font = [UIFont systemFontOfSize:12]; _inspNote.numberOfLines = 0;
    _inspNote.textColor = UIColor.secondaryLabelColor;

    UIButtonConfiguration *rc = [UIButtonConfiguration plainButtonConfiguration];
    rc.title = @"Reset This Button";
    _resetOne = [UIButton buttonWithConfiguration:rc primaryAction:nil];
    _resetOne.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeading;
    [_resetOne addTarget:self action:@selector(resetOne) forControlEvents:UIControlEventTouchUpInside];

    _inspStack = [[UIStackView alloc] initWithArrangedSubviews:@[head, sizeRow, shownRow, _inspNote, _resetOne]];
    _inspStack.axis = UILayoutConstraintAxisVertical; _inspStack.spacing = 8;
    _inspStack.translatesAutoresizingMaskIntoConstraints = NO;
    [_inspector.contentView addSubview:_inspStack];
    [NSLayoutConstraint activateConstraints:@[
        [_inspStack.leadingAnchor constraintEqualToAnchor:_inspector.contentView.leadingAnchor constant:16],
        [_inspStack.trailingAnchor constraintEqualToAnchor:_inspector.contentView.trailingAnchor constant:-16],
        [_inspStack.topAnchor constraintEqualToAnchor:_inspector.contentView.topAnchor constant:12],
    ]];
    [self.view addSubview:_inspector];
}

// ---- geometry -----------------------------------------------------------------------------
- (CGRect)safeRect { return UIEdgeInsetsInsetRect(self.view.bounds, self.view.safeAreaInsets); }

- (FNVLayoutSpace)space {
    // The same clamp layoutSubviews applies to the size setting.
    CGFloat s = MAX(0.6, MIN(1.6, FNVSettings.shared.controlScale));
    return (FNVLayoutSpace){ [self safeRect], FNVLayoutImageRect(self.view.bounds), s };
}

- (FNVLayoutSet)currentSet { return _setPicker.selectedSegmentIndex == 1 ? FNVLayoutSetMenu : FNVLayoutSetPlay; }

// The captions the real overlay shows depend on game state it reads at runtime; the editor
// has no game state, so the two that change with the layout are named for the layout.
- (NSString *)captionFor:(const FNVControl *)c {
    if (c->kind == FNVControlPrimary) return [self currentSet] == FNVLayoutSetMenu ? @"Accept" : @"Interact";
    if (c->kind == FNVControlButton && c->mask == 0x2000) return [self currentSet] == FNVLayoutSetMenu ? @"Back" : @"Menu";
    return @(c->label);
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    CGRect safe = [self safeRect];
    CGFloat bw = MIN(safe.size.width - 32, 560);
    _bar.frame = CGRectMake(CGRectGetMidX(safe) - bw / 2, safe.origin.y + 10, bw, 54);
    _hint.frame = CGRectMake(safe.origin.x, CGRectGetMaxY(_bar.frame) + 6, safe.size.width, 20);
    [self layoutDiscs];
    [self placeInspector];
}

- (void)layoutDiscs {
    FNVLayoutSpace sp = [self space];
    FNVLayoutSet set = [self currentSet];
    // The overlay's own opacity setting is honoured, but not below a floor: a control the
    // player has made 20% opaque is invisible here, which is the one place it must be found.
    CGFloat alpha = MAX(0.6, FNVSettings.shared.controlOpacity);
    for (FNVEditorDisc *d in _discs) {
        const FNVControl *c = d.control;
        d.hidden = !FNVControlInSet(c, set);
        if (d.hidden) continue;
        FNVPlacement p = FNVLayoutResolve(c, set, sp);
        d.bounds = CGRectMake(0, 0, p.radius * 2, p.radius * 2);
        d.center = p.center;
        d.layer.cornerRadius = p.radius;
        d.caption.text = [self captionFor:c];
        d.caption.frame = CGRectInset(d.bounds, 5, p.radius - 11);
        d.caption.font = [UIFont systemFontOfSize:MAX(9.0, p.radius * 0.30) weight:UIFontWeightSemibold];
        BOOL sel = d == _selected;
        // A hidden control stays on the canvas, faint and dashed in spirit, because it is the
        // only way to get it back.
        d.alpha = p.hidden ? 0.3 : alpha;
        d.backgroundColor = [UIColor.blackColor colorWithAlphaComponent:p.hidden ? 0.15 : 0.45];
        d.layer.borderColor = (sel ? UIColor.systemYellowColor : [UIColor.whiteColor colorWithAlphaComponent:0.7]).CGColor;
        d.layer.borderWidth = sel ? 3.5 : 1.5;
    }
}

- (void)placeInspector {
    _inspector.hidden = _selected == nil;
    if (!_selected) return;
    CGRect safe = [self safeRect];
    CGFloat w = MIN(safe.size.width - 32, 430);
    CGFloat inner = w - 32;
    CGSize fit = [_inspStack systemLayoutSizeFittingSize:CGSizeMake(inner, UILayoutFittingCompressedSize.height)
                          withHorizontalFittingPriority:UILayoutPriorityRequired
                                verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
    CGFloat h = fit.height + 24;
    CGRect bottom = CGRectMake(CGRectGetMidX(safe) - w / 2, CGRectGetMaxY(safe) - h - 12, w, h);
    CGRect top = CGRectMake(bottom.origin.x, CGRectGetMaxY(_bar.frame) + 30, w, h);
    // Bottom centre is the quietest part of the default layout, but a control the player has
    // moved there should not be hidden under the panel that edits it.
    _inspector.frame = CGRectIntersectsRect(bottom, _selected.frame) ? top : bottom;
}

// ---- selection and inspector --------------------------------------------------------------
- (void)select:(FNVEditorDisc *)d {
    _selected = d;
    _hint.hidden = d != nil;
    if (d) [self refreshInspector];
    [self layoutDiscs];
    [self placeInspector];
}

- (void)refreshInspector {
    const FNVControl *c = _selected.control;
    FNVLayoutSet set = [self currentSet];
    FNVControlOverride o = [FNVLayoutStore.shared overrideForControl:c inSet:set];
    BOOL anchored = FNVControlIsAnchored(c), essential = FNVControlIsEssential(c);
    BOOL both = FNVControlInSet(c, FNVLayoutSetPlay) && FNVControlInSet(c, FNVLayoutSetMenu);
    NSString *here = set == FNVLayoutSetPlay ? @"Gameplay" : @"Menus";

    _inspTitle.text = [self captionFor:c];
    _inspSub.text = c->modes == FNVModeDrawn ? @"with the weapon drawn"
                  : c->modes == FNVModeMenu ? @"in menus, not on the main menu" : @"";
    CGFloat lo, hi; FNVControlSizeRange(c, &lo, &hi);
    _sizeSlider.minimumValue = (float)lo; _sizeSlider.maximumValue = (float)hi;
    _sizeSlider.value = (float)o.size;
    _sizeValue.text = [NSString stringWithFormat:@"%.0f%%", o.size * 100];
    _shownLabel.text = [NSString stringWithFormat:@"Show in %@", here];
    _shown.on = !o.hidden || essential;
    _shown.enabled = !essential;

    NSMutableArray<NSString *> *notes = [NSMutableArray array];
    if (anchored) [notes addObject:@"Starts beside the game's own tab icon and follows the picture while it is there. Drag it anywhere; Reset puts it back on the icon."];
    if (essential) [notes addObject:@"Always shown: it is the only way to accept and go back on the main menu."];
    if (both) [notes addObject:[NSString stringWithFormat:@"The same button appears in both layouts, with its own position, size and visibility in each. You are editing %@.", here]];
    _inspNote.text = [notes componentsJoinedByString:@" "];
    _inspNote.hidden = notes.count == 0;

    // A control in one layout only has one copy, so "this button" is unambiguous; one in both
    // needs to say which copy goes back, or a player resets Back and wonders why Menu did not.
    UIButtonConfiguration *rc = _resetOne.configuration;
    rc.title = both ? [NSString stringWithFormat:@"Reset in %@", here] : @"Reset This Button";
    _resetOne.configuration = rc;
    _resetOne.enabled = [FNVLayoutStore.shared isModifiedControl:c inSet:set];
}

- (void)setChanged {
    [self select:nil];      // the selected control may not exist in the other layout
}

- (void)tapDisc:(UITapGestureRecognizer *)g { [self select:(FNVEditorDisc *)g.view]; }
- (void)tapBackground:(UITapGestureRecognizer *)g { [self select:nil]; }

// Taps on the bar, the panel and the controls are theirs; only the empty canvas deselects.
- (BOOL)gestureRecognizer:(UIGestureRecognizer *)g shouldReceiveTouch:(UITouch *)t {
    for (UIView *v = t.view; v && v != self.view; v = v.superview)
        if (v == _bar || v == _inspector || [v isKindOfClass:FNVEditorDisc.class]) return NO;
    return YES;
}

// ---- editing ------------------------------------------------------------------------------
- (void)pan:(UIPanGestureRecognizer *)g {
    FNVEditorDisc *d = (FNVEditorDisc *)g.view;
    if (g.state == UIGestureRecognizerStateBegan) { [self select:d]; _dragStart = d.center; }
    if (g.state != UIGestureRecognizerStateChanged && g.state != UIGestureRecognizerStateBegan) {
        if (g.state == UIGestureRecognizerStateEnded) [FNVLayoutStore.shared flush];
        return;
    }
    const FNVControl *c = d.control;
    CGPoint t = [g translationInView:self.view];
    CGPoint p = CGPointMake(_dragStart.x + t.x, _dragStart.y + t.y);
    CGFloat r = d.bounds.size.width / 2;
    // Stay clear of the top bar. A control dropped underneath it could not be picked up again.
    CGRect bar = CGRectInset(_bar.frame, -4, -4);
    if (p.x + r > CGRectGetMinX(bar) && p.x - r < CGRectGetMaxX(bar))
        p.y = MAX(p.y, CGRectGetMaxY(bar) + r);
    CGRect safe = [self safeRect];
    FNVLayoutSet set = [self currentSet];
    FNVControlOverride o = [FNVLayoutStore.shared overrideForControl:c inSet:set];
    o.hasPosition = YES;
    o.fx = safe.size.width > 0 ? (p.x - CGRectGetMinX(safe)) / safe.size.width : 0.5;
    o.fy = safe.size.height > 0 ? (p.y - CGRectGetMinY(safe)) / safe.size.height : 0.5;
    [FNVLayoutStore.shared setOverride:o forControl:c inSet:set];
    [self layoutDiscs];
    [self placeInspector];
    _resetOne.enabled = YES;
}

- (void)sizeMoved {
    if (!_selected) return;
    double v = round(_sizeSlider.value / 0.05) * 0.05;
    const FNVControl *c = _selected.control;
    FNVLayoutSet set = [self currentSet];
    FNVControlOverride o = [FNVLayoutStore.shared overrideForControl:c inSet:set];
    o.size = v;
    [FNVLayoutStore.shared setOverride:o forControl:c inSet:set];
    _sizeValue.text = [NSString stringWithFormat:@"%.0f%%", v * 100];
    _resetOne.enabled = [FNVLayoutStore.shared isModifiedControl:c inSet:set];
    [self layoutDiscs];
    [self placeInspector];
}

- (void)shownToggled {
    if (!_selected) return;
    const FNVControl *c = _selected.control;
    FNVLayoutSet set = [self currentSet];
    FNVControlOverride o = [FNVLayoutStore.shared overrideForControl:c inSet:set];
    o.hidden = !_shown.on;
    [FNVLayoutStore.shared setOverride:o forControl:c inSet:set];
    _resetOne.enabled = [FNVLayoutStore.shared isModifiedControl:c inSet:set];
    [self layoutDiscs];
}

- (void)resetOne {
    if (!_selected) return;
    [FNVLayoutStore.shared resetControl:_selected.control inSet:[self currentSet]];
    [self refreshInspector];
    [self layoutDiscs];
    [self placeInspector];
}

- (void)confirmResetAll {
    NSString *profile = FNVLayoutStore.shared.profileName;
    NSString *where = profile.length
        ? [NSString stringWithFormat:@"Every button goes back to the built-in layout for the %@, and hidden buttons come back. This covers both Gameplay and Menus.", profile]
        : @"Every button goes back to its original position and size, and hidden buttons come back. This covers both Gameplay and Menus.";
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Reset layout to defaults?"
        message:where
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Reset" style:UIAlertActionStyleDestructive handler:^(UIAlertAction *x) {
        [FNVLayoutStore.shared resetAll];
        if (self->_selected) [self refreshInspector];
        [self layoutDiscs];
        [self placeInspector];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)done {
    [FNVLayoutStore.shared flush];
    if (self.onDone) self.onDone();
}
@end
