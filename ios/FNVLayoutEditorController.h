#pragma once
#import <UIKit/UIKit.h>
#import "FNVLayoutStore.h"

// Full-screen layout editor, presented over the game (UIModalPresentationOverFullScreen) with
// the real overlay hidden underneath. It draws stand-ins for the controls using the same
// FNVLayoutResolve the overlay uses, so what is shown here is where the game will put them.
//
// Two layouts are editable, Gameplay and Menus. They are different sets of controls but not
// disjoint ones: a control that appears in both (Interact/Accept, Menu/Back, Journal) keeps a
// separate position, size and visibility in each, and the picker says which one an edit lands
// in. Back is pressed while reading a menu and Menu while fighting; one shared position means
// moving one moves the other, which is not what either hand asked for.
@interface FNVLayoutEditorController : UIViewController
@property (nonatomic) FNVLayoutSet layoutSet;          // which layout is showing first
@property (nonatomic, copy) void (^onDone)(void);
@end
