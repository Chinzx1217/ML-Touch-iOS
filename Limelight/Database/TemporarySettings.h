//
//  TemporarySettings.h
//  Moonlight
//
//  Created by Cameron Gutman on 12/1/15.
//  Copyright © 2015 Moonlight Stream. All rights reserved.
//

#import "Settings+CoreDataClass.h"

// Touch mod: the control mode picked for the stream that is about to start.
// Stored in NSUserDefaults so the Core Data model stays untouched.
#define ML_TOUCH_FOLLOW_SETTINGS 0  // whatever the settings page says (original behaviour)
#define ML_TOUCH_TRACKPAD        1  // trackpad mouse, nothing on the picture
#define ML_TOUCH_ABSOLUTE        2  // tap = click at that spot
#define ML_TOUCH_NATIVE          3  // real multi-touch passed to the host (Sunshine)
#define ML_TOUCH_KEYS_ACTION     4  // on-screen key layer, action game keys (keyboard + mouse)
#define ML_TOUCH_KEYS_SHOOTER    5  // on-screen key layer, shooter keys (keyboard + mouse)
#define ML_TOUCH_TRACKPAD_PAD    6  // trackpad mouse + the original on-screen gamepad
#define ML_TOUCH_MODE_KEY @"mlSessionTouchMode"

// Settings page values (NSUserDefaults)
#define ML_DEFAULT_MODE_KEY @"mlDefaultTouchMode"   // 0 = ask at every connection, else ML_TOUCH_* + 100
#define ML_SENSITIVITY_KEY  @"mlKeySensitivity"     // host pixels per point dragged
#define ML_KEY_SCALE_KEY    @"mlKeyScale"           // button size multiplier
#define ML_KEY_ALPHA_KEY    @"mlKeyAlpha"           // button opacity

static inline float MLFloatSetting(NSString* key, float fallback, float min, float max) {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    if ([defaults objectForKey:key] == nil) {
        return fallback;
    }
    float value = [defaults floatForKey:key];
    return value < min ? min : (value > max ? max : value);
}

#define ML_DIRECT_TAP_KEY   @"mlKeyDirectTap"       // empty areas: NO = trackpad style, YES = click where touched

static inline BOOL MLDirectTap(void) {
    return [[NSUserDefaults standardUserDefaults] boolForKey:ML_DIRECT_TAP_KEY];
}

static inline float MLKeySensitivity(void) { return MLFloatSetting(ML_SENSITIVITY_KEY, 2.0f, 0.5f, 6.0f); }
static inline float MLKeyScale(void) { return MLFloatSetting(ML_KEY_SCALE_KEY, 1.0f, 0.6f, 1.6f); }
static inline float MLKeyAlpha(void) { return MLFloatSetting(ML_KEY_ALPHA_KEY, 1.0f, 0.2f, 1.0f); }

// The settings page selector: ask, key layer (action), key layer (shooter),
// native multi-touch, follow the original settings above it.
static inline NSInteger MLIndexToDefaultMode(NSInteger index) {
    switch (index) {
        case 1: return 100 + 4;
        case 2: return 100 + 5;
        case 3: return 100 + 3;
        case 4: return 100 + 0;
        default: return 0;
    }
}

static inline NSInteger MLDefaultModeToIndex(NSInteger stored) {
    switch (stored) {
        case 100 + 4: return 1;
        case 100 + 5: return 2;
        case 100 + 3: return 3;
        case 100 + 0: return 4;
        default: return 0;
    }
}

static inline NSInteger MLSessionTouchMode(void) {
    return [[NSUserDefaults standardUserDefaults] integerForKey:ML_TOUCH_MODE_KEY];
}

static inline BOOL MLEffectiveAbsoluteTouch(BOOL settingsAbsolute) {
    NSInteger mode = MLSessionTouchMode();
    return mode == ML_TOUCH_FOLLOW_SETTINGS ? settingsAbsolute : mode == ML_TOUCH_ABSOLUTE;
}

static inline BOOL MLNativeTouch(void) {
    return MLSessionTouchMode() == ML_TOUCH_NATIVE;
}

static inline BOOL MLKeyLayer(void) {
    NSInteger mode = MLSessionTouchMode();
    return mode == ML_TOUCH_KEYS_ACTION || mode == ML_TOUCH_KEYS_SHOOTER;
}

// Switches from the settings page. A switch that was never touched keeps its default.
#define ML_EDGE_PANEL_KEY     @"mlEdgePanel"      // right-edge strip + shortcut panel (default on)
#define ML_CUSTOM_KEYS_KEY    @"mlCustomKeysOn"   // own on-screen keys (default off)
#define ML_EXT_KEYBOARD_KEY   @"mlExtKeyboard"    // external keyboard / keyboard-mode pads (default on)
#define ML_FAST_KEYBOARD_KEY  @"mlFastKeyboard"   // iOS 12 direct keyboard path (default off)

static inline BOOL MLBoolSetting(NSString* key, BOOL fallback) {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    return [defaults objectForKey:key] == nil ? fallback : [defaults boolForKey:key];
}

static inline BOOL MLEdgePanelOn(void) { return MLBoolSetting(ML_EDGE_PANEL_KEY, YES); }
static inline BOOL MLCustomKeysOn(void) { return MLBoolSetting(ML_CUSTOM_KEYS_KEY, NO); }
static inline BOOL MLExtKeyboardOn(void) { return MLBoolSetting(ML_EXT_KEYBOARD_KEY, YES); }
static inline BOOL MLFastKeyboardOn(void) { return MLBoolSetting(ML_FAST_KEYBOARD_KEY, NO); }

// Gamepad the PC sees: 0 = Xbox 360 (XInput, default), 1 = PlayStation DS4 (DirectInput games)
#define ML_PAD_TYPE_KEY       @"mlPadType"
static inline BOOL MLPadTypePS(void) { return [[NSUserDefaults standardUserDefaults] integerForKey:ML_PAD_TYPE_KEY] == 1; }

// Stream resolution: 0 = as on the settings page, 1 = this device's own screen, 2 = the PC's (1920x1080)
#define ML_RES_FOLLOW_KEY     @"mlResFollow"
static inline NSInteger MLResFollow(void) { return [[NSUserDefaults standardUserDefaults] integerForKey:ML_RES_FOLLOW_KEY]; }

// Ultra-low-latency mode (rhythm games): frames go to the decoder the moment they
// arrive (no display-link wait, no frame pacing) and the audio queue is kept short
#define ML_ULTRA_LOW_KEY      @"mlUltraLow"
static inline BOOL MLUltraLowLatency(void) { return MLBoolSetting(ML_ULTRA_LOW_KEY, NO); }

// Performance overlay: off by default, each line switchable on its own
#define ML_PERF_ON_KEY        @"mlPerfOn"
#define ML_PERF_ITEMS_KEY     @"mlPerfItems"
#define ML_PERF_NET       (1 << 0)   // network round trip
#define ML_PERF_HOST      (1 << 1)   // PC capture + encode time
#define ML_PERF_DEVICE    (1 << 2)   // receive + queue on this device
#define ML_PERF_TOTAL     (1 << 3)   // estimated end-to-end
#define ML_PERF_HOST_FPS  (1 << 4)   // frames the PC delivered per second
#define ML_PERF_DEV_FPS   (1 << 5)   // frames this device showed per second
#define ML_PERF_DROPS     (1 << 6)   // frames lost on the network
#define ML_PERF_VIDEO     (1 << 7)   // resolution / bitrate / codec
#define ML_PERF_CPU       (1 << 8)   // this app's CPU use on the device
static inline BOOL MLPerfOn(void) { return MLBoolSetting(ML_PERF_ON_KEY, NO); }
static inline NSInteger MLPerfItems(void) {
    id v = [[NSUserDefaults standardUserDefaults] objectForKey:ML_PERF_ITEMS_KEY];
    return v ? [v integerValue] : (ML_PERF_NET | ML_PERF_TOTAL | ML_PERF_HOST_FPS | ML_PERF_DEV_FPS);
}

// Clock and battery kept at the top left during a stream (both default off;
// switched by tapping them in the side bar)
#define ML_CLOCK_ON_KEY       @"mlClockOn"
#define ML_BATTERY_ON_KEY     @"mlBatteryOn"
static inline BOOL MLClockOn(void) { return MLBoolSetting(ML_CLOCK_ON_KEY, NO); }
static inline BOOL MLBatteryOn(void) { return MLBoolSetting(ML_BATTERY_ON_KEY, NO); }

// Gyro: 0 = off, 1 = gyro aim (turns into mouse movement, works in any PC game),
// 2 = gamepad motion (the PlayStation pad the PC sees gets real gyro/accel data)
#define ML_GYRO_MODE_KEY      @"mlGyroMode"
#define ML_GYRO_SENS_KEY      @"mlGyroSens"
#define ML_GYRO_INVERT_KEY    @"mlGyroInvertY"
static inline NSInteger MLGyroMode(void) { return [[NSUserDefaults standardUserDefaults] integerForKey:ML_GYRO_MODE_KEY]; }
static inline float MLGyroSensitivity(void) { return MLFloatSetting(ML_GYRO_SENS_KEY, 1.0f, 0.2f, 4.0f); }

// Edge handles (side bar = white, see-through keyboard = orange): look and size
#define ML_HANDLE_LEN_KEY     @"mlHandleLen"      // line length, points
#define ML_HANDLE_THICK_KEY   @"mlHandleThick"    // line thickness, points
#define ML_HANDLE_ALPHA_KEY   @"mlHandleAlpha"    // opacity
#define ML_KB_HANDLE_KEY      @"mlKbHandleOn"     // keyboard handle shown (default on)
static inline float MLHandleLen(void) { return MLFloatSetting(ML_HANDLE_LEN_KEY, 64, 30, 160); }
static inline float MLHandleThick(void) { return MLFloatSetting(ML_HANDLE_THICK_KEY, 6, 3, 14); }
static inline float MLHandleAlpha(void) { return MLFloatSetting(ML_HANDLE_ALPHA_KEY, 0.55f, 0.2f, 1.0f); }
static inline BOOL MLKbHandleOn(void) { return MLBoolSetting(ML_KB_HANDLE_KEY, YES); }

// Device screen in landscape pixels (iPad mini 2: 2048x1536)
static inline CGSize MLDeviceStreamSize(void) {
    CGSize native = [UIScreen mainScreen].nativeBounds.size;
    CGFloat w = MAX(native.width, native.height), h = MIN(native.width, native.height);
    // Encoders want even sizes
    return CGSizeMake(((int)w) & ~1, ((int)h) & ~1);
}

// The original on-screen gamepad: in its own mode always, never in the other modes;
// "follow the settings" does what the original settings page says
static inline BOOL MLOnScreenPadOn(BOOL settingsAbsolute, BOOL settingsPadOn) {
    NSInteger mode = MLSessionTouchMode();
    if (mode == ML_TOUCH_FOLLOW_SETTINGS) {
        return settingsPadOn && !settingsAbsolute;
    }
    return mode == ML_TOUCH_TRACKPAD_PAD;
}

// The PC's own screen during a stream: off (default) or showing the same picture.
// Done by the helper on the PC, asked for with a key combo (see MLXSendPcScreen).
#define ML_PC_SCREEN_KEY      @"mlPcScreen"
static inline BOOL MLPcScreenOn(void) { return [[NSUserDefaults standardUserDefaults] integerForKey:ML_PC_SCREEN_KEY] == 1; }

// The PC screen's own resolution, as the helper last reported it
#define ML_PC_W_KEY           @"mlPcW"
#define ML_PC_H_KEY           @"mlPcH"
static inline CGSize MLPcStreamSize(void) {
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    NSInteger w = [d integerForKey:ML_PC_W_KEY], h = [d integerForKey:ML_PC_H_KEY];
    return w >= 640 && h >= 480 && w <= 4096 && h <= 4096 ? CGSizeMake(w & ~1, h & ~1) : CGSizeMake(1920, 1080);
}

// Where the sound plays: 0 = this device (default), 1 = the PC, 2 = both.
// Never chosen here: the original "play audio on PC" switch decides.
#define ML_AUDIO_OUT_KEY      @"mlAudioOut"
static inline NSInteger MLAudioOut(BOOL originalOnPC) {
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    if ([d objectForKey:ML_AUDIO_OUT_KEY] == nil) {
        return originalOnPC ? 2 : 0;
    }
    return [d integerForKey:ML_AUDIO_OUT_KEY];
}

@interface TemporarySettings : NSObject

@property (nonatomic, retain) Settings * parent;

@property (nonatomic, retain) NSNumber * bitrate;
@property (nonatomic, retain) NSNumber * framerate;
@property (nonatomic, retain) NSNumber * height;
@property (nonatomic, retain) NSNumber * width;
@property (nonatomic, retain) NSNumber * audioConfig;
@property (nonatomic, retain) NSNumber * onscreenControls;
@property (nonatomic, retain) NSString * uniqueId;
@property (nonatomic) enum {
    CODEC_PREF_AUTO,
    CODEC_PREF_H264,
    CODEC_PREF_HEVC,
    CODEC_PREF_AV1,
} preferredCodec;
@property (nonatomic) BOOL useFramePacing;
@property (nonatomic) BOOL multiController;
@property (nonatomic) BOOL swapABXYButtons;
@property (nonatomic) BOOL playAudioOnPC;
@property (nonatomic) BOOL optimizeGames;
@property (nonatomic) BOOL enableHdr;
@property (nonatomic) BOOL btMouseSupport;
@property (nonatomic) BOOL absoluteTouchMode;
@property (nonatomic) BOOL statsOverlay;

- (id) initFromSettings:(Settings*)settings;

@end
