#import "FNVLayoutProfiles.h"
#include <sys/sysctl.h>

// Each entry: the models it covers, a name for the settings screen, and the layout itself in
// the same shape the store writes -- control id, then "play" or "menu", then any of
// x, y (centre as a fraction of the safe area), size (multiplier), hide.
//
// To add one: arrange the controls on the device, then Settings -> Copy Layout for Sharing,
// and paste what lands on the clipboard here as a new entry. The export is the merged, visible
// layout, so what you copy is what the next person gets.
static NSArray<NSDictionary *> *AllProfiles(void) {
    static NSArray *profiles;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        profiles = @[
            // No profiles yet. The first will be the 11-inch iPad (A16) this was built on.
        ];
    });
    return profiles;
}

NSString *FNVDeviceModelIdentifier(void) {
    static NSString *model;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        // On iOS hw.machine is the model ("iPad15,7") and hw.model is the board. Under Catalyst
        // the process is running on macOS, where that is the other way round.
#if TARGET_OS_MACCATALYST
        const char *name = "hw.model";
#else
        const char *name = "hw.machine";
#endif
        size_t n = 0;
        if (sysctlbyname(name, NULL, &n, NULL, 0) != 0 || n == 0 || n > 256) { model = @""; return; }
        char *buf = calloc(1, n + 1);
        if (!buf) { model = @""; return; }
        model = sysctlbyname(name, buf, &n, NULL, 0) == 0 ? @(buf) : @"";
        free(buf);
    });
    return model;
}

static NSDictionary *MatchedProfile(void) {
    static NSDictionary *found;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *me = FNVDeviceModelIdentifier();
        if (!me.length) return;
        for (NSDictionary *p in AllProfiles())
            for (NSString *m in (NSArray *)p[@"models"])
                if ([m isEqualToString:me]) { found = p; return; }
    });
    return found;
}

// FNV_LAYOUT_PROFILE=<path to a .json file>: use that profile instead of whatever this model
// matches. A profile is only worth shipping once somebody has played with it, and rebuilding
// the app to try one -- on a Mac that is not even the device it is for -- is the kind of loop
// that stops a profile from ever being tried. The file is the object Copy Layout produces;
// `models` in it is ignored, since naming the file is already the choice.
//
// Not cached: it is read once per store, and a test that wants a different profile should not
// have to be the first thing in the process to ask.
static NSDictionary *EnvProfile(void) {
    const char *path = getenv("FNV_LAYOUT_PROFILE");
    if (!path || !*path) return nil;
    NSData *d = [NSData dataWithContentsOfFile:@(path)];
    if (!d) { NSLog(@"[layout] FNV_LAYOUT_PROFILE: cannot read %s", path); return nil; }
    NSError *e = nil;
    id obj = [NSJSONSerialization JSONObjectWithData:d options:0 error:&e];
    if (![obj isKindOfClass:NSDictionary.class]) {
        NSLog(@"[layout] FNV_LAYOUT_PROFILE: %@", e.localizedDescription ?: @"not a JSON object");
        return nil;
    }
    return obj;
}

NSDictionary *FNVLayoutProfileForThisDevice(void) {
    NSDictionary *env = EnvProfile();
    if (env) return [env[@"layout"] isKindOfClass:NSDictionary.class] ? env[@"layout"] : nil;
    return MatchedProfile()[@"layout"];
}

NSString *FNVLayoutProfileNameForThisDevice(void) {
    NSDictionary *env = EnvProfile();
    if (env) return [env[@"name"] isKindOfClass:NSString.class] ? env[@"name"] : @"profile from FNV_LAYOUT_PROFILE";
    return MatchedProfile()[@"name"];
}
