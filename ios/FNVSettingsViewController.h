#pragma once
#import <UIKit/UIKit.h>

// The settings screen. Present it inside a UINavigationController as a form sheet: on the
// iPad that leaves the game and the on-screen controls visible and dimmed around it, so a
// change to size, opacity or sensitivity can be seen as it is made.
@interface FNVSettingsViewController : UIViewController
// "Edit Control Layout…". The owner dismisses this screen and presents the editor, because
// the editor is full screen, over the game, and is not a child of this sheet.
@property (nonatomic, copy) void (^onEditLayout)(void);
// Called when the player closes the screen: Done, or swiping the sheet down. Not called when
// the owner dismisses it itself to open the editor; the owner already knows about that.
@property (nonatomic, copy) void (^onDismiss)(void);
@end
