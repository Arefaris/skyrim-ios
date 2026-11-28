#pragma once
#import <Foundation/Foundation.h>

// Built-in control layouts, one per device we have arranged by hand.
//
// The table in FNVTouchLayout.h is one set of numbers for every screen there is. A layout that
// falls under the thumbs of an 11-inch iPad is not the one for a 13-inch, and the first thing
// anybody does on a new device is spend ten minutes in the editor arriving at roughly the
// arrangement somebody else already arrived at for the same hardware. A profile is that work,
// kept: the player's own arrangement, exported from the editor and pasted in here, becomes
// what the next person with that model sees on their first launch.
//
// A profile is a DEFAULT, not a stored change. It sits between the table and the player's own
// overrides, so:
//   * a control the player has never touched follows the profile, including after an update
//     that improves it;
//   * a control the player has moved stays where they put it -- the profile cannot reach back
//     in and overwrite an arrangement already made;
//   * Reset, for one button or for all of them, lands on the profile, because on this device
//     the profile is what "default" means.
//
// Matching is by model identifier (`iPad15,7`), not by screen size: two devices with the same
// screen can have different safe areas, and a model is what the person reporting a layout can
// actually tell you. Models not listed fall through to the table, which is what every device
// used before any of this existed.

// "iPad15,7", "Mac16,10", or "" if the system will not say.
NSString *FNVDeviceModelIdentifier(void);

// The layout for this device, in the store's own id -> set -> {x,y,size,hide} shape, or nil.
NSDictionary *FNVLayoutProfileForThisDevice(void);

// What to call it on screen ("iPad (A16)"), or nil when nothing matched.
NSString *FNVLayoutProfileNameForThisDevice(void);

// The same two, for a model named outright rather than asked of the system. The built-in
// table only, without the FNV_LAYOUT_PROFILE override: this is how the tests reach a profile
// for a device nobody here is holding, which is otherwise never exercised until somebody with
// that iPad runs the app.
NSDictionary *FNVLayoutProfileForModel(NSString *model);
NSString *FNVLayoutProfileNameForModel(NSString *model);
