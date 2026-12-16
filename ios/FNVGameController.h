#pragma once
#import <Foundation/Foundation.h>

@interface FNVGameController : NSObject
+ (instancetype)shared;
- (void)start;
- (void)setPaused:(BOOL)paused;
@end
