#import <AVFoundation/AVFoundation.h>
#import "FNVNativeMedia.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <TargetConditionals.h>
void fnv_video_all_active(int active);
void fnv_dshow_all_active(int active);
static AVAudioEngine *audioEngine;
static AVAudioSourceNode *audioSource;
static AVAudioFormat *audioFormat;
static BOOL mediaActive = YES;
static BOOL observersInstalled = NO;

static int fnv_is_headless(void) {
    const char *v = getenv("FNV_HEADLESS");
    if (!v || !v[0]) v = getenv("SKYRIM_HEADLESS");
    return v && v[0] && strcmp(v, "0") != 0;
}

static void fnv_audio_log_route(const char *tag) {
#if TARGET_OS_IPHONE
    AVAudioSession *session = AVAudioSession.sharedInstance;
    AVAudioSessionPortDescription *out = session.currentRoute.outputs.firstObject;
    const char *name = out.portName.UTF8String ?: "none";
    const char *type = out.portType.UTF8String ?: "unknown";
    fprintf(stderr, "[audio] %s: route=%s (%s), %.0f Hz\n",
            tag, name, type, session.sampleRate);
#else
    (void)tag;
#endif
}

static void fnv_audio_rebuild_connections(void) {
    if (!audioEngine || !audioSource || !audioFormat) return;
    if (![audioEngine.attachedNodes containsObject:audioSource]) {
        [audioEngine attachNode:audioSource];
    }
    [audioEngine disconnectNodeOutput:audioSource];
    [audioEngine disconnectNodeOutput:audioEngine.mainMixerNode];
    [audioEngine connect:audioSource to:audioEngine.mainMixerNode format:audioFormat];
    [audioEngine connect:audioEngine.mainMixerNode to:audioEngine.outputNode format:nil];
}

static void fnv_audio_install_observers(void) {
    if (observersInstalled) return;
    observersInstalled = YES;
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;

    [nc addObserverForName:AVAudioEngineConfigurationChangeNotification
                    object:nil
                     queue:nil
                usingBlock:^(NSNotification *note) {
        dispatch_async(dispatch_get_main_queue(), ^{
            @synchronized(AVAudioEngine.class) {
                if (!audioEngine || note.object != audioEngine) return;
                fnv_audio_log_route("config changed");
                if (!mediaActive) return;
#if TARGET_OS_IPHONE
                NSError *err = nil;
                [AVAudioSession.sharedInstance setActive:YES error:&err];
#endif
                fnv_audio_rebuild_connections();
                [audioEngine prepare];
                NSError *startErr = nil;
                if (!audioEngine.running && ![audioEngine startAndReturnError:&startErr]) {
                    fprintf(stderr, "[audio] restart after config change failed: %s\n",
                            startErr.localizedDescription.UTF8String ?: "unknown");
                }
            }
        });
    }];

#if TARGET_OS_IPHONE
    [nc addObserverForName:AVAudioSessionRouteChangeNotification
                    object:AVAudioSession.sharedInstance
                     queue:nil
                usingBlock:^(NSNotification *note) {
        NSInteger reason = [note.userInfo[AVAudioSessionRouteChangeReasonKey] integerValue];
        dispatch_async(dispatch_get_main_queue(), ^{
            @synchronized(AVAudioEngine.class) {
                char tag[64];
                snprintf(tag, sizeof(tag), "route change (%ld)", (long)reason);
                fnv_audio_log_route(tag);
                if (mediaActive && audioEngine && !audioEngine.running) {
                    fnv_audio_start();
                }
            }
        });
    }];

    [nc addObserverForName:AVAudioSessionInterruptionNotification
                    object:AVAudioSession.sharedInstance
                     queue:nil
                usingBlock:^(NSNotification *note) {
        NSUInteger type = [note.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue];
        dispatch_async(dispatch_get_main_queue(), ^{
            @synchronized(AVAudioEngine.class) {
                if (type == AVAudioSessionInterruptionTypeBegan) {
                    [audioEngine pause];
                    fprintf(stderr, "[audio] interrupted\n");
                } else if (type == AVAudioSessionInterruptionTypeEnded) {
                    fprintf(stderr, "[audio] interruption ended\n");
                    if (mediaActive) fnv_audio_start();
                }
            }
        });
    }];

    [nc addObserverForName:AVAudioSessionMediaServicesWereResetNotification
                    object:AVAudioSession.sharedInstance
                     queue:nil
                usingBlock:^(NSNotification *note) {
        (void)note;
        dispatch_async(dispatch_get_main_queue(), ^{
            @synchronized(AVAudioEngine.class) {
                fprintf(stderr, "[audio] media services reset\n");
                [audioEngine stop];
                audioEngine = nil;
                audioSource = nil;
                if (mediaActive) fnv_audio_start();
            }
        });
    }];
#endif
}

int fnv_audio_start(void) {
    if (fnv_is_headless()) {
        static int logged = 0;
        if (!logged) { logged = 1; fprintf(stderr, "[audio] headless mode: audio output disabled\n"); }
        return 1;
    }
    @synchronized(AVAudioEngine.class) {
        NSError *error = nil;
#if TARGET_OS_IPHONE
        AVAudioSession *session = AVAudioSession.sharedInstance;
        if (![session setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault options:0 error:&error] ||
            ![session setActive:YES error:&error]) {
            fprintf(stderr, "[audio] session failed: %s\n", error.localizedDescription.UTF8String);
            return 0;
        }
#endif
        if (!audioFormat) {
            audioFormat = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000 channels:2];
        }
        if (!audioEngine) {
            audioEngine = [AVAudioEngine new];
            audioSource = [[AVAudioSourceNode alloc] initWithFormat:audioFormat renderBlock:^OSStatus(BOOL *silence, const AudioTimeStamp *time, AVAudioFrameCount frames, AudioBufferList *data) {
                (void)time;
                *silence = NO;
                if (data->mNumberBuffers == 2)
                    fnv_audio_mix(data->mBuffers[0].mData, data->mBuffers[1].mData, frames, 48000);
                else
                    for (unsigned i = 0; i < data->mNumberBuffers; i++)
                        memset(data->mBuffers[i].mData, 0, data->mBuffers[i].mDataByteSize);
                return noErr;
            }];
            fnv_audio_rebuild_connections();
        }
        fnv_audio_install_observers();
        if (!audioEngine.running && mediaActive) {
            [audioEngine prepare];
            if (![audioEngine startAndReturnError:&error]) {
                fprintf(stderr, "[audio] output failed: %s\n", error.localizedDescription.UTF8String);
                return 0;
            }
        }
        static int readyLogged = 0;
        if (!readyLogged) {
            readyLogged = 1;
            fprintf(stderr, "[audio] native stereo PCM output ready at 48000 Hz\n");
        }
        fnv_audio_log_route("active");
        return 1;
    }
}

void fnv_media_active(int active) {
    if (fnv_is_headless()) return;
    @synchronized(AVAudioEngine.class) {
        mediaActive = !!active;
        if (!active) [audioEngine pause];
        else if (audioEngine) fnv_audio_start();
    }
    fnv_video_all_active(active);
    fnv_dshow_all_active(active);
}
