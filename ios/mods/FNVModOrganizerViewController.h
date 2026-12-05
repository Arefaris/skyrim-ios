#pragma once
#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

/// Mod Organizer 2-inspired native iOS UI with 3 tabs: Mods, Plugins, and built-in Nexus Mods browser.
@interface FNVModOrganizerViewController : UIViewController

@property (nonatomic, copy, nullable) void (^onDismiss)(void);
@property (nonatomic, strong, readonly) UISegmentedControl *modeSegment;

- (instancetype)initWithGameRoot:(NSURL *)gameRoot;

/// Handles a cold/warm launch `nxm://` URL routed from SceneDelegate.
- (void)handleIncomingNXMURL:(NSURL *)url;

@end

NS_ASSUME_NONNULL_END
