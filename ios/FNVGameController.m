#import "FNVGameController.h"
#import "FNVSettings.h"
#include "FNVPad.h"
#import <GameController/GameController.h>
#include <math.h>
#include <stdio.h>

static const float kStickDeadzone = 0.08f;
static const float kTriggerDeadzone = 0.04f;

static void DeadzoneStick(float rawX, float rawY, float dz, int16_t *outX, int16_t *outY) {
    float mag = hypotf(rawX, rawY);
    if (mag <= dz || mag < 1e-6f) {
        *outX = 0;
        *outY = 0;
        return;
    }
    float norm = (mag - dz) / (1.0f - dz);
    if (norm > 1.0f) norm = 1.0f;
    float scale = norm / mag;
    float sx = fmaxf(-1.0f, fminf(1.0f, rawX * scale));
    float sy = fmaxf(-1.0f, fminf(1.0f, rawY * scale));
    *outX = (int16_t)lroundf(sx * 32767.0f);
    *outY = (int16_t)lroundf(sy * 32767.0f);
}

static uint8_t DeadzoneTrigger(float v, float dz) {
    if (v <= dz) return 0;
    float norm = (v - dz) / (1.0f - dz);
    if (norm > 1.0f) norm = 1.0f;
    return (uint8_t)lroundf(norm * 255.0f);
}

@implementation FNVGameController {
    BOOL _started;
    BOOL _paused;
    BOOL _wasConnected;
    NSTimer *_pollTimer;
    __weak GCExtendedGamepad *_boundPad;
}

+ (instancetype)shared {
    static FNVGameController *s;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ s = [FNVGameController new]; });
    return s;
}

- (void)start {
    if (_started) return;
    _started = YES;

    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    __weak typeof(self) weakSelf = self;
    [nc addObserverForName:GCControllerDidConnectNotification
                    object:nil
                     queue:NSOperationQueue.mainQueue
                usingBlock:^(NSNotification *n) { (void)n; [weakSelf poll]; }];
    [nc addObserverForName:GCControllerDidDisconnectNotification
                    object:nil
                     queue:NSOperationQueue.mainQueue
                usingBlock:^(NSNotification *n) { (void)n; [weakSelf poll]; }];
    [nc addObserverForName:GCControllerDidBecomeCurrentNotification
                    object:nil
                     queue:NSOperationQueue.mainQueue
                usingBlock:^(NSNotification *n) { (void)n; [weakSelf poll]; }];

    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];

    _pollTimer = [NSTimer timerWithTimeInterval:(1.0 / 120.0)
                                         target:self
                                       selector:@selector(poll)
                                       userInfo:nil
                                        repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:_pollTimer forMode:NSRunLoopCommonModes];
    [self poll];
}

- (void)setPaused:(BOOL)paused {
    BOOL next = paused ? YES : NO;
    if (next == _paused) return;
    _paused = next;
    if (_paused) {
        fnv_pad_physical_state(NULL, 0);
    } else if (_started) {
        [self poll];
    }
}

- (GCController *)activeController {
    GCController *cur = GCController.current;
    if (cur.extendedGamepad) return cur;
    for (GCController *c in GCController.controllers) {
        if (c.extendedGamepad) return c;
    }
    return nil;
}

- (void)bindHandlerForPad:(GCExtendedGamepad *)pad {
    if (_boundPad == pad) return;
    if (_boundPad) _boundPad.valueChangedHandler = nil;
    _boundPad = pad;
    if (pad) {
        __weak typeof(self) weakSelf = self;
        pad.valueChangedHandler = ^(GCExtendedGamepad *gp, GCControllerElement *el) {
            (void)gp; (void)el;
            [weakSelf poll];
        };
    }
}

- (void)poll {
    if (_paused) return;

    GCController *controller = [self activeController];
    GCExtendedGamepad *pad = controller.extendedGamepad;
    [self bindHandlerForPad:pad];

    FNVPadState state = {0};
    if (pad) {
        DeadzoneStick(pad.leftThumbstick.xAxis.value, pad.leftThumbstick.yAxis.value,
                      kStickDeadzone, &state.lx, &state.ly);
        DeadzoneStick(pad.rightThumbstick.xAxis.value, pad.rightThumbstick.yAxis.value,
                      kStickDeadzone, &state.rx, &state.ry);
        state.left_trigger = DeadzoneTrigger(pad.leftTrigger.value, kTriggerDeadzone);
        state.right_trigger = DeadzoneTrigger(pad.rightTrigger.value, kTriggerDeadzone);
        if (pad.dpad.up.isPressed)    state.buttons |= 0x0001;
        if (pad.dpad.down.isPressed)  state.buttons |= 0x0002;
        if (pad.dpad.left.isPressed)  state.buttons |= 0x0004;
        if (pad.dpad.right.isPressed) state.buttons |= 0x0008;
        if (pad.buttonMenu.isPressed) state.buttons |= 0x0010;
        if (pad.buttonOptions.isPressed) state.buttons |= 0x0020;
        if (pad.leftThumbstickButton.isPressed)  state.buttons |= 0x0040;
        if (pad.rightThumbstickButton.isPressed) state.buttons |= 0x0080;
        if (pad.leftShoulder.isPressed)  state.buttons |= 0x0100;
        if (pad.rightShoulder.isPressed) state.buttons |= 0x0200;
        if (pad.buttonA.isPressed) state.buttons |= 0x1000;
        if (pad.buttonB.isPressed) state.buttons |= 0x2000;
        if (pad.buttonX.isPressed) state.buttons |= 0x4000;
        if (pad.buttonY.isPressed) state.buttons |= 0x8000;
    }

    BOOL isConnected = (pad != nil);
    fnv_pad_physical_state(&state, isConnected ? 1 : 0);

    if (isConnected != _wasConnected) {
        _wasConnected = isConnected;
        if (isConnected) {
            const char *name = controller.vendorName.UTF8String ?: "Extended Gamepad";
            fprintf(stderr, "[gamepad] connected: %s\n", name);
        } else {
            fprintf(stderr, "[gamepad] disconnected\n");
        }
        [NSNotificationCenter.defaultCenter postNotificationName:FNVSettingsDidChangeNotification object:FNVSettings.shared];
    }
}

- (void)dealloc {
    [_pollTimer invalidate];
    if (_boundPad) _boundPad.valueChangedHandler = nil;
    [NSNotificationCenter.defaultCenter removeObserver:self];
}
@end
