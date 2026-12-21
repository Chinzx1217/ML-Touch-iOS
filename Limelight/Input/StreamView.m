//
//  StreamView.m
//  Moonlight
//
//  Created by Cameron Gutman on 10/19/14.
//  Copyright (c) 2014 Moonlight Stream. All rights reserved.
//

#import "StreamView.h"
#include <Limelight.h>
#import "DataManager.h"
#import "ControllerSupport.h"
#import "KeyboardSupport.h"
#import "RelativeTouchHandler.h"
#import "AbsoluteTouchHandler.h"
#import "KeyboardInputField.h"
#if !TARGET_OS_TV
#import "MLKeyOverlay.h"
#import "MLStreamExtras.h"
#import "HttpManager.h"
#import "AppAssetResponse.h"
#else
@class MLKeyOverlay;
#endif

static const double X1_MOUSE_SPEED_DIVISOR = 2.5;

@implementation StreamView {
    OnScreenControls* onScreenControls;
    
    KeyboardInputField* keyInputField;
    BOOL isInputingText;
    NSMutableSet* keysDown;
    
    float streamAspectRatio;
    
    // iOS 13.4 mouse support
    NSInteger lastMouseButtonMask;
    float lastMouseX;
    float lastMouseY;
    CGPoint lastScrollTranslation;
    
    // Citrix X1 mouse support
    X1Mouse* x1mouse;
    double accumulatedMouseDeltaX;
    double accumulatedMouseDeltaY;
    
    UIResponder* touchHandler;

    // Touch mod: fingers are passed to the host as real touches
    BOOL nativeTouch;
    BOOL nativeTouchSuppressed;
    // Each finger gets a small id (0-15) for as long as it touches the screen,
    // like a real touch screen reports it. Key: the UITouch, value: its id.
    NSMutableDictionary<NSValue*, NSNumber*>* nativePointerIds;
    uint16_t nativePointerIdsInUse;

    // Touch mod: on-screen key layer (keyboard + mouse), nil in the other modes
    MLKeyOverlay* keyOverlay;

#if !TARGET_OS_TV
    // Touch mod: side bar, own on-screen keys, keyboards (every mode)
    MLXSideBar* sideBar;
    MLXCustomKeysView* customKeys;
    MLXGlassKeyboard* glassKeyboard;
    MLXKeyRow* keyRow;
    CGRect mlSystemKeyboardFrame;
    MLXPerfOverlay* perfOverlay;
    MLXStatusOverlay* statusOverlay;
    MLXGyro* gyro;
    MLXKbHandle* kbHandle;
    // what is needed to switch the control mode during the stream
    BOOL mlSettingsAbsolute;
    OnScreenControlsLevel mlOscLevel;
    __weak ControllerSupport* mlControllerSupport;
#endif

    id<UserInteractionDelegate> interactionDelegate;
    NSTimer* interactionTimer;
    BOOL hasUserInteracted;
    
    NSDictionary<NSString *, NSNumber *> *dictCodes;
}

- (void) setupStreamView:(ControllerSupport*)controllerSupport
     interactionDelegate:(id<UserInteractionDelegate>)interactionDelegate
                  config:(StreamConfiguration*)streamConfig {
    self->interactionDelegate = interactionDelegate;
    self->streamAspectRatio = (float)streamConfig.width / (float)streamConfig.height;
    
    TemporarySettings* settings = [[[DataManager alloc] init] getSettings];
    
    keysDown = [[NSMutableSet alloc] init];
    keyInputField = [[KeyboardInputField alloc] initWithFrame:CGRectZero];
    [keyInputField setKeyboardType:UIKeyboardTypeDefault];
    [keyInputField setAutocorrectionType:UITextAutocorrectionTypeNo];
    [keyInputField setAutocapitalizationType:UITextAutocapitalizationTypeNone];
    [keyInputField setSpellCheckingType:UITextSpellCheckingTypeNo];
    [self addSubview:keyInputField];
    
#if TARGET_OS_TV
    // tvOS requires RelativeTouchHandler to manage Apple Remote input
    self->touchHandler = [[RelativeTouchHandler alloc] initWithView:self];
#else
    // iOS uses RelativeTouchHandler or AbsoluteTouchHandler depending on user preference
    BOOL absoluteTouch = MLEffectiveAbsoluteTouch(settings.absoluteTouchMode);
    nativeTouch = MLNativeTouch();
    if (absoluteTouch) {
        self->touchHandler = [[AbsoluteTouchHandler alloc] initWithView:self];
    }
    else {
        self->touchHandler = [[RelativeTouchHandler alloc] initWithView:self];
    }
    
    onScreenControls = [[OnScreenControls alloc] initWithView:self controllerSup:controllerSupport streamConfig:streamConfig];
    OnScreenControlsLevel level = (OnScreenControlsLevel)[settings.onscreenControls integerValue];
    mlSettingsAbsolute = settings.absoluteTouchMode;
    mlOscLevel = level;
    mlControllerSupport = controllerSupport;
    if (nativeTouch) {
        Log(LOG_I, @"On-screen controls disabled in native multi-touch mode");
        [onScreenControls setLevel:OnScreenControlsLevelOff];
    }
    else if (MLKeyLayer()) {
        Log(LOG_I, @"On-screen controls replaced by the key layer");
        [onScreenControls setLevel:OnScreenControlsLevelOff];

        NSInteger layout = MLSessionTouchMode() == ML_TOUCH_KEYS_SHOOTER ? ML_LAYOUT_SHOOTER : ML_LAYOUT_ACTION;
        keyOverlay = [[MLKeyOverlay alloc] initWithFrame:self.bounds layout:layout storeKey:MLKeyLayoutStoreKey(layout)];
        __weak StreamView* weakSelf = self;
        keyOverlay.videoPoint = ^CGPoint(CGPoint viewPoint) {
            return [weakSelf adjustCoordinatesForVideoArea:viewPoint];
        };
        keyOverlay.videoSize = ^CGSize(void) {
            return [weakSelf getVideoAreaSize];
        };
        [self addSubview:keyOverlay];
    }
    else if (absoluteTouch) {
        Log(LOG_I, @"On-screen controls disabled in absolute touch mode");
        [onScreenControls setLevel:OnScreenControlsLevelOff];
    }
    else if (!MLOnScreenPadOn(settings.absoluteTouchMode, level != OnScreenControlsLevelOff)) {
        Log(LOG_I, @"Trackpad mode without on-screen controls");
        [onScreenControls setLevel:OnScreenControlsLevelOff];
    }
    else if (level == OnScreenControlsLevelAuto || level == OnScreenControlsLevelOff) {
        // (Off here = the pad was picked as control mode, whatever the settings page says)
        [controllerSupport initAutoOnScreenControlMode:onScreenControls];
    }
    else {
        Log(LOG_I, @"Setting manual on-screen controls level: %d", (int)level);
        [onScreenControls setLevel:level];
    }
    
    // It would be nice to just use GCMouse on iOS 14+ and the older API on iOS 13
    // but unfortunately that isn't possible today. GCMouse doesn't recognize many
    // mice correctly, but UIKit does. We will register for both and ignore UIKit
    // events if a GCMouse is connected.
    if (@available(iOS 13.4, *)) {
        [self addInteraction:[[UIPointerInteraction alloc] initWithDelegate:self]];
        
        UIPanGestureRecognizer *discreteMouseWheelRecognizer = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(mouseWheelMovedDiscrete:)];
        discreteMouseWheelRecognizer.maximumNumberOfTouches = 0;
        discreteMouseWheelRecognizer.allowedScrollTypesMask = UIScrollTypeMaskDiscrete;
        discreteMouseWheelRecognizer.allowedTouchTypes = @[@(UITouchTypeIndirectPointer)];
        [self addGestureRecognizer:discreteMouseWheelRecognizer];
        
        UIPanGestureRecognizer *continuousMouseWheelRecognizer = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(mouseWheelMovedContinuous:)];
        continuousMouseWheelRecognizer.maximumNumberOfTouches = 0;
        continuousMouseWheelRecognizer.allowedScrollTypesMask = UIScrollTypeMaskContinuous;
        continuousMouseWheelRecognizer.allowedTouchTypes = @[@(UITouchTypeIndirectPointer)];
        [self addGestureRecognizer:continuousMouseWheelRecognizer];
    }
    
#if defined(__IPHONE_16_1) || defined(__TVOS_16_1)
    if (@available(iOS 16.1, *)) {
        UIHoverGestureRecognizer *stylusHoverRecognizer = [[UIHoverGestureRecognizer alloc] initWithTarget:self action:@selector(sendStylusHoverEvent:)];
        stylusHoverRecognizer.allowedTouchTypes = @[@(UITouchTypePencil)];
        [self addGestureRecognizer:stylusHoverRecognizer];
    }
#endif
#endif
    
    x1mouse = [[X1Mouse alloc] init];
    x1mouse.delegate = self;
    
    if (settings.btMouseSupport) {
        [x1mouse start];
    }
    
#if !TARGET_OS_TV
    [self setupStreamExtras];
#endif

    // This is critical to ensure keyboard events are delivered to this
    // StreamView and not our parent UIView, especially on tvOS.
    [self becomeFirstResponder];
}

#if !TARGET_OS_TV
// Touch mod: views that sit above the stream in every control mode. They live
// in the screen's root view (see mlOverlayHost) and are put there once this
// view is on screen. Fingers on them never reach the PC.
- (void)setupStreamExtras {
    __weak StreamView* weakSelf = self;

    customKeys = [[MLXCustomKeysView alloc] initWithFrame:self.bounds];
    customKeys.hidden = !MLCustomKeysOn();
    customKeys.editingChanged = ^(BOOL editing) {
        // Nothing may stay held on the PC while keys are being arranged
        StreamView* strongSelf = weakSelf;
        if (editing && strongSelf != nil) {
            [strongSelf->keyOverlay releaseAll];
        }
    };

    if (MLEdgePanelOn()) {
        sideBar = [[MLXSideBar alloc] initWithFrame:self.bounds];
        sideBar.customKeys = customKeys;
        sideBar.toggleKeyboard = ^{
            [weakSelf mlToggleKeyboard];
        };
        sideBar.glassKeyboard = ^{
            [weakSelf mlShowGlassKeyboard:YES];
        };
        sideBar.endStream = ^{
            [weakSelf.mlControl mlEndStream];
        };
        sideBar.reconnect = ^(int width, int height, int fps, int kbps) {
            [weakSelf.mlControl mlRestartWithWidth:width height:height fps:fps bitrateKbps:kbps];
        };
        sideBar.streamInfo = ^NSString* {
            StreamConfiguration* config = [weakSelf.mlControl mlStreamConfig];
            if (config == nil) {
                return @"";
            }
            return [NSString stringWithFormat:@"%d×%d · %d FPS · %.1f Mbps", config.width, config.height, config.frameRate, config.bitRate / 1000.0];
        };
        sideBar.currentSize = ^CGSize {
            StreamConfiguration* config = [weakSelf.mlControl mlStreamConfig];
            return CGSizeMake(config.width, config.height);
        };
        sideBar.currentFps = ^int {
            return [weakSelf.mlControl mlStreamConfig].frameRate;
        };
        sideBar.currentKbps = ^int {
            return [weakSelf.mlControl mlStreamConfig].bitRate;
        };
        sideBar.customKeysSwitched = ^(BOOL on) {
            StreamView* strongSelf = weakSelf;
            if (strongSelf == nil) {
                return;
            }
            if (!on) {
                [strongSelf->customKeys releaseAll];
                strongSelf->customKeys.editing = NO;
            }
            strongSelf->customKeys.hidden = !on;
        };
        sideBar.perfChanged = ^{
            StreamView* strongSelf = weakSelf;
            if (strongSelf != nil) {
                [strongSelf->perfOverlay refreshSettings];
            }
        };
        sideBar.statusChanged = ^{
            StreamView* strongSelf = weakSelf;
            if (strongSelf != nil) {
                [strongSelf->statusOverlay refreshSettings];
                [strongSelf->perfOverlay setNeedsLayout];   // makes room below
            }
        };
        sideBar.fetchPcScreen = ^(void (^done)(NSInteger screens)) {
            [weakSelf mlFetchPcScreen:done];
        };
        sideBar.handleLookChanged = ^{
            StreamView* strongSelf = weakSelf;
            if (strongSelf != nil) {
                [strongSelf->kbHandle applyLook];
                strongSelf->kbHandle.hidden = !MLKbHandleOn();
            }
        };

        // Orange handle: swipe in to show / hide the see-through keyboard
        kbHandle = [[MLXKbHandle alloc] initWithFrame:self.bounds];
        kbHandle.hidden = !MLKbHandleOn();
        kbHandle.toggled = ^{
            StreamView* strongSelf = weakSelf;
            if (strongSelf == nil) {
                return;
            }
            if (strongSelf->glassKeyboard.superview != nil) {
                [strongSelf mlHideGlassKeyboard];
            }
            else {
                [strongSelf mlShowGlassKeyboard:YES];
            }
        };
        sideBar.touchModeSwitched = ^(NSInteger mode) {
            [weakSelf mlSwitchTouchMode:mode];
        };
        sideBar.touchModeNow = ^NSInteger(void) {
            return [weakSelf mlTouchModeNow];
        };
        sideBar.gyroChanged = ^{
            StreamView* strongSelf = weakSelf;
            if (strongSelf != nil) {
                [strongSelf->gyro refresh];
            }
        };
    }

    // Performance overlay (off unless switched on) and gyro (off unless switched on)
    perfOverlay = [[MLXPerfOverlay alloc] initWithFrame:CGRectZero];
    perfOverlay.streamInfo = ^NSString* {
        StreamConfiguration* config = [weakSelf.mlControl mlStreamConfig];
        if (config == nil) {
            return @"";
        }
        return [NSString stringWithFormat:@"%d×%d · %d FPS · %.0f Mbps", config.width, config.height, config.frameRate, config.bitRate / 1000.0];
    };
    [UIDevice currentDevice].batteryMonitoringEnabled = YES;
    statusOverlay = [[MLXStatusOverlay alloc] initWithFrame:CGRectZero];
    gyro = [[MLXGyro alloc] init];

    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(mlKeyboardWillChange:)
                                                 name:UIKeyboardWillChangeFrameNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(mlReleaseAllKeys)
                                                 name:UIApplicationWillResignActiveNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(mlKeyboardWillHide:)
                                                 name:UIKeyboardWillHideNotification object:nil];

    // iOS 12 direct keyboard path (settings switch)
    BOOL fast = MLExtKeyboardOn() && MLFastKeyboardOn() && MLXInstallHardwareKeys();
    MLXSetHardwareKeysLive(fast);
    Log(LOG_I, @"Touch mod: side bar %d, custom keys %d, keyboard %d, direct keyboard %d",
        MLEdgePanelOn(), MLCustomKeysOn(), MLExtKeyboardOn(), fast);
}

// The stream is up: the PC's own screen is off unless asked for
- (void)mlConnected {
    if (!MLPcScreenOn()) {
        return;
    }
    __weak StreamView* weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.0 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (weakSelf.window != nil) {
            MLXSendPcScreen(YES);
        }
    });
}

// The helper on the PC appends a status line to the box art files, so it comes
// over the normal paired connection. screens: real monitors, -1 = no helper.
- (void)mlFetchPcScreen:(void (^)(NSInteger screens))done {
    StreamConfiguration* config = [self.mlControl mlStreamConfig];
    NSString* host = config.host, * app = config.appID;
    unsigned short port = config.httpsPort;
    NSData* cert = config.serverCert;
    if (host == nil || app == nil) {
        done(-1);
        return;
    }
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSInteger screens = -1, w = 0, h = 0;
        HttpManager* http = [[HttpManager alloc] initWithAddress:host httpsPort:port serverCert:cert];
        NSURLRequest* plain = [http newAppAssetRequestWithAppId:app];
        if (plain != nil) {
            NSMutableURLRequest* request = [plain mutableCopy];
            request.cachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
            AppAssetResponse* response = [[AppAssetResponse alloc] init];
            [http executeRequestSynchronously:[HttpRequest requestForResponse:response withUrlRequest:request]];
            NSData* data = response.data;
            NSRange mark = data == nil ? NSMakeRange(NSNotFound, 0)
                : [data rangeOfData:[@"MLTOUCH1 " dataUsingEncoding:NSASCIIStringEncoding] options:NSDataSearchBackwards range:NSMakeRange(0, data.length)];
            if (mark.location != NSNotFound) {
                NSString* line = [[NSString alloc] initWithData:[data subdataWithRange:NSMakeRange(mark.location, data.length - mark.location)]
                                                       encoding:NSASCIIStringEncoding];
                for (NSString* part in [line componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]) {
                    NSArray<NSString*>* kv = [part componentsSeparatedByString:@"="];
                    if (kv.count != 2) {
                        continue;
                    }
                    if ([kv[0] isEqualToString:@"screens"]) { screens = [kv[1] integerValue]; }
                    if ([kv[0] isEqualToString:@"w"]) { w = [kv[1] integerValue]; }
                    if ([kv[0] isEqualToString:@"h"]) { h = [kv[1] integerValue]; }
                }
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            if (w > 0 && h > 0) {
                [[NSUserDefaults standardUserDefaults] setInteger:w forKey:ML_PC_W_KEY];
                [[NSUserDefaults standardUserDefaults] setInteger:h forKey:ML_PC_H_KEY];
            }
            done(screens);
        });
    });
}

- (void)didMoveToWindow {
    [super didMoveToWindow];
    UIView* host = [self.mlControl mlOverlayHost];
    if (self.window == nil || host == nil) {
        return;
    }
    // Above the stream and above whatever the screen added after it
    if (perfOverlay != nil) {
        [host addSubview:perfOverlay];
        [host bringSubviewToFront:perfOverlay];
        [perfOverlay refreshSettings];
        [perfOverlay setNeedsLayout];
    }
    if (statusOverlay != nil) {
        [host addSubview:statusOverlay];
        [host bringSubviewToFront:statusOverlay];
        [statusOverlay refreshSettings];
        [statusOverlay setNeedsLayout];
    }
    for (UIView* view in @[customKeys ?: [NSNull null], kbHandle ?: [NSNull null], sideBar ?: [NSNull null]]) {
        if (![view isKindOfClass:[UIView class]]) {
            continue;
        }
        view.frame = host.bounds;
        [host addSubview:view];
        [host bringSubviewToFront:view];
    }
    [gyro refresh];
}

- (void)willMoveToWindow:(UIWindow *)newWindow {
    [super willMoveToWindow:newWindow];
    if (newWindow == nil) {
        // The stream is going away: let go of everything held on the PC
        MLXSetHardwareKeysLive(NO);
        [customKeys releaseAll];
        [glassKeyboard releaseAll];
        [keyRow releaseAll];
        [sideBar stop];
        [perfOverlay stop];
        [perfOverlay removeFromSuperview];
        [statusOverlay stop];
        [statusOverlay removeFromSuperview];
        [gyro stop];
        [kbHandle stop];
        [kbHandle removeFromSuperview];
        mlxPadFlags = 0;
        mlxPadLT = mlxPadRT = 0;
        if (mlxPadArrived) {
            MLXSendPadState();
        }
        mlxPadArrived = NO;
        [customKeys removeFromSuperview];
        [sideBar removeFromSuperview];
        [glassKeyboard removeFromSuperview];
        [[NSNotificationCenter defaultCenter] removeObserver:self name:UIKeyboardWillChangeFrameNotification object:nil];
        [[NSNotificationCenter defaultCenter] removeObserver:self name:UIKeyboardWillHideNotification object:nil];
        [[NSNotificationCenter defaultCenter] removeObserver:self name:UIApplicationWillResignActiveNotification object:nil];
    }
}

// The picture keeps its shape when the screen turns (portrait works too)
- (void)layoutSubviews {
    [super layoutSubviews];
    Class layerClass = NSClassFromString(@"AVSampleBufferDisplayLayer");
    CGSize video = [self getVideoAreaSize];
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    for (CALayer* layer in self.layer.sublayers) {
        if (layerClass != Nil && [layer isKindOfClass:layerClass]) {
            layer.position = CGPointMake(CGRectGetMidX(self.bounds), CGRectGetMidY(self.bounds));
            layer.bounds = CGRectMake(0, 0, video.width, video.height);
        }
    }
    [CATransaction commit];
    [self mlAvoidKeyboardAnimated:NO duration:0 curve:0];
}

#pragma mark Touch mod: keyboards

// How far the keyboards reach into the screen from the bottom (host points)
- (CGFloat)mlKeyboardCover {
    UIView* host = [self.mlControl mlOverlayHost];
    CGFloat cover = 0;
    if (!CGRectIsEmpty(mlSystemKeyboardFrame) && host != nil) {
        CGRect local = [host convertRect:mlSystemKeyboardFrame fromView:nil];
        cover = MAX(0, CGRectGetMaxY(host.bounds) - CGRectGetMinY(local));
    }
    if (glassKeyboard != nil && glassKeyboard.superview != nil && !glassKeyboard.hidden && glassKeyboard.docked) {
        cover = MAX(cover, glassKeyboard.frame.size.height);
    }
    return cover;
}

// Lift the picture just enough to clear the keyboard, using only the black
// space above it (the picture is never pushed off the top).
- (void)mlAvoidKeyboardAnimated:(BOOL)animated duration:(double)duration curve:(NSInteger)curve {
    UIView* host = [self.mlControl mlOverlayHost];
    UIView* moving = (self.superview == host || self.superview == nil) ? self : self.superview;
    if (host == nil) {
        return;
    }
    CGSize video = [self getVideoAreaSize];
    CGFloat top = (self.bounds.size.height - video.height) / 2;
    CGFloat bottom = top + video.height;
    CGFloat overlap = bottom - (host.bounds.size.height - [self mlKeyboardCover]);
    CGFloat shift = MAX(0, MIN(overlap, top));
    CGAffineTransform target = CGAffineTransformMakeTranslation(0, -shift);
    if (CGAffineTransformEqualToTransform(moving.transform, target)) {
        return;
    }
    if (!animated) {
        moving.transform = target;
        return;
    }
    [UIView animateWithDuration:duration > 0 ? duration : 0.25
                          delay:0
                        options:(UIViewAnimationOptions)(curve << 16) | UIViewAnimationOptionBeginFromCurrentState
                     animations:^{ moving.transform = target; }
                     completion:nil];
}

- (void)mlKeyboardWillChange:(NSNotification*)note {
    mlSystemKeyboardFrame = [note.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
    double duration = [note.userInfo[UIKeyboardAnimationDurationUserInfoKey] doubleValue];
    NSInteger curve = [note.userInfo[UIKeyboardAnimationCurveUserInfoKey] integerValue];
    UIView* host = [self.mlControl mlOverlayHost];
    if (isInputingText && host != nil) {
        // A Bluetooth keyboard is connected: iOS shows only the key row, not
        // the keyboard. Put the see-through keyboard up instead.
        CGRect local = [host convertRect:mlSystemKeyboardFrame fromView:nil];
        CGFloat visible = CGRectGetMaxY(host.bounds) - CGRectGetMinY(local);
        if (visible > 0 && visible < 120 && (glassKeyboard == nil || glassKeyboard.superview == nil)) {
            [self mlShowGlassKeyboard:NO];
        }
    }
    [self mlAvoidKeyboardAnimated:YES duration:duration curve:curve];
}

- (void)mlKeyboardWillHide:(NSNotification*)note {
    mlSystemKeyboardFrame = CGRectZero;
    [keyRow releaseAll];
    double duration = [note.userInfo[UIKeyboardAnimationDurationUserInfoKey] doubleValue];
    NSInteger curve = [note.userInfo[UIKeyboardAnimationCurveUserInfoKey] integerValue];
    [self mlAvoidKeyboardAnimated:YES duration:duration curve:curve];
}

// The control mode really in use (settings may say one thing, the host allow another)
- (NSInteger)mlTouchModeNow {
    if (MLKeyLayer()) {
        return MLSessionTouchMode();
    }
    if (nativeTouch) {
        return ML_TOUCH_NATIVE;
    }
    if ([touchHandler isKindOfClass:[AbsoluteTouchHandler class]]) {
        return ML_TOUCH_ABSOLUTE;
    }
    return MLOnScreenPadOn(mlSettingsAbsolute, mlOscLevel != OnScreenControlsLevelOff) ? ML_TOUCH_TRACKPAD_PAD : ML_TOUCH_TRACKPAD;
}

// Side bar: switch between real touch, the two mouse styles and the key layer
// while streaming. Everything the old mode held is let go first.
- (void)mlSwitchTouchMode:(NSInteger)mode {
    if ([self nativeTouchActive]) {
        LiSendTouchEvent(LI_TOUCH_EVENT_CANCEL_ALL, 0, 0, 0, 0, 0, 0, LI_ROT_UNKNOWN);
    }
    [self forgetNativePointerIds];
    nativeTouchSuppressed = NO;
    [touchHandler touchesCancelled:[NSSet set] withEvent:nil];
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
    if (keyOverlay != nil) {
        [keyOverlay releaseAll];
        [keyOverlay removeFromSuperview];
        keyOverlay = nil;
    }

    [[NSUserDefaults standardUserDefaults] setInteger:mode forKey:ML_TOUCH_MODE_KEY];
    nativeTouch = MLNativeTouch();
    BOOL absoluteTouch = MLEffectiveAbsoluteTouch(mlSettingsAbsolute);
    if (absoluteTouch) {
        touchHandler = [[AbsoluteTouchHandler alloc] initWithView:self];
    }
    else {
        touchHandler = [[RelativeTouchHandler alloc] initWithView:self];
    }

    if (!MLOnScreenPadOn(mlSettingsAbsolute, mlOscLevel != OnScreenControlsLevelOff)) {
        [onScreenControls setLevel:OnScreenControlsLevelOff];
    }
    else if ((mlOscLevel == OnScreenControlsLevelAuto || mlOscLevel == OnScreenControlsLevelOff) && mlControllerSupport != nil) {
        [mlControllerSupport initAutoOnScreenControlMode:onScreenControls];
    }
    else {
        [onScreenControls setLevel:mlOscLevel];
    }

    if (MLKeyLayer()) {
        NSInteger layout = MLSessionTouchMode() == ML_TOUCH_KEYS_SHOOTER ? ML_LAYOUT_SHOOTER : ML_LAYOUT_ACTION;
        keyOverlay = [[MLKeyOverlay alloc] initWithFrame:self.bounds layout:layout storeKey:MLKeyLayoutStoreKey(layout)];
        __weak StreamView* weakSelf = self;
        keyOverlay.videoPoint = ^CGPoint(CGPoint viewPoint) {
            return [weakSelf adjustCoordinatesForVideoArea:viewPoint];
        };
        keyOverlay.videoSize = ^CGSize(void) {
            return [weakSelf getVideoAreaSize];
        };
        [self addSubview:keyOverlay];
    }
    Log(LOG_I, @"Touch mod: control mode switched to %d", (int)mode);
    [self showTouchModeStatus];
}

// Every key held by the touch mod's own keyboards and keys goes up on the PC
- (void)mlReleaseAllKeys {
    [glassKeyboard releaseAll];
    [customKeys releaseAll];
    [keyRow releaseAll];
    [keyOverlay releaseAll];
}

// fromBar = opened on purpose (long press in the side bar)
- (void)mlShowGlassKeyboard:(BOOL)fromBar {
    UIView* host = [self.mlControl mlOverlayHost];
    if (host == nil) {
        return;
    }
    if (glassKeyboard == nil) {
        glassKeyboard = [[MLXGlassKeyboard alloc] initWithFrame:CGRectZero];
        __weak StreamView* weakSelf = self;
        glassKeyboard.closed = ^{
            [weakSelf mlHideGlassKeyboard];
        };
        glassKeyboard.dockedFrame = ^CGRect {
            return [weakSelf mlGlassDockedFrame];
        };
        glassKeyboard.layoutChanged = ^{
            [weakSelf mlAvoidKeyboardAnimated:YES duration:0.2 curve:UIViewAnimationCurveEaseOut];
        };
    }
    if (glassKeyboard.superview != nil) {
        return;
    }
    if (fromBar && isInputingText) {
        [self mlToggleKeyboard];
    }
    CGFloat w = host.bounds.size.width, h = host.bounds.size.height;
    [host addSubview:glassKeyboard];
    [host bringSubviewToFront:glassKeyboard];
    // The handles stay on top so the keyboard can always be hidden again
    if (kbHandle != nil) {
        [host bringSubviewToFront:kbHandle];
    }
    if (sideBar != nil) {
        [host bringSubviewToFront:sideBar];
    }
    glassKeyboard.alpha = 1;
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    if ([d objectForKey:@"mlKbX"] != nil && [d objectForKey:@"mlKbY"] != nil) {
        // Where it was left last time, faded in
        CGSize size = [glassKeyboard floatingSizeIn:host.bounds.size];
        CGFloat fx = MAX(0, MIN(1, [d doubleForKey:@"mlKbX"])), fy = MAX(0, MIN(1, [d doubleForKey:@"mlKbY"]));
        glassKeyboard.docked = NO;
        glassKeyboard.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin |
                                         UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleBottomMargin;
        glassKeyboard.frame = CGRectMake(fx * (w - size.width), fy * (h - size.height), size.width, size.height);
        glassKeyboard.alpha = 0;
        [UIView animateWithDuration:0.2 animations:^{
            self->glassKeyboard.alpha = 1;
        }];
        return;
    }
    glassKeyboard.docked = YES;
    glassKeyboard.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleTopMargin;
    CGRect docked = [self mlGlassDockedFrame];
    glassKeyboard.frame = CGRectOffset(docked, 0, h - docked.origin.y);
    [UIView animateWithDuration:0.25 delay:0 options:UIViewAnimationOptionCurveEaseOut animations:^{
        self->glassKeyboard.frame = docked;
    } completion:nil];
    [self mlAvoidKeyboardAnimated:YES duration:0.25 curve:UIViewAnimationCurveEaseOut];
}

// Docked at the bottom, above the system key row when that is showing
- (CGRect)mlGlassDockedFrame {
    UIView* host = [self.mlControl mlOverlayHost];
    if (host == nil) {
        return CGRectZero;
    }
    CGFloat w = host.bounds.size.width, h = host.bounds.size.height;
    CGFloat kh = (w > h ? h * 0.42 : h * 0.30) + 34;
    CGFloat bottom = h;
    if (!CGRectIsEmpty(mlSystemKeyboardFrame)) {
        bottom = MIN(h, CGRectGetMinY([host convertRect:mlSystemKeyboardFrame fromView:nil]));
    }
    return CGRectMake(0, bottom - kh, w, kh);
}

- (void)mlHideGlassKeyboard {
    if (glassKeyboard.superview == nil) {
        return;
    }
    [glassKeyboard releaseAll];
    UIView* host = glassKeyboard.superview;
    MLXGlassKeyboard* keyboard = glassKeyboard;
    BOOL docked = keyboard.docked;
    [UIView animateWithDuration:0.2 delay:0 options:UIViewAnimationOptionCurveEaseIn animations:^{
        if (docked) {
            CGRect f = keyboard.frame;
            f.origin.y = host.bounds.size.height;
            keyboard.frame = f;
        }
        else {
            keyboard.alpha = 0;   // a floating one just fades where it is
        }
    } completion:^(BOOL finished) {
        [keyboard removeFromSuperview];
        keyboard.alpha = 1;
        [self mlAvoidKeyboardAnimated:YES duration:0.2 curve:UIViewAnimationCurveEaseOut];
    }];
    if (isInputingText) {
        [self mlToggleKeyboard];
    }
}

- (void)mlEditKeyRow {
    UIView* host = [self.mlControl mlOverlayHost];
    if (host == nil) {
        return;
    }
    BOOL reopen = isInputingText;
    if (isInputingText) {
        [self mlToggleKeyboard];
    }
    NSMutableArray<NSNumber*>* codes = [[NSMutableArray alloc] init];
    for (NSArray* item in MLXKeyRowItems()) {
        [codes addObject:item[1]];
    }
    __weak StreamView* weakSelf = self;
    MLXShowKeyPicker(host, @"键盘上方这一排放哪些键（点选 / 取消）", MLXKeyboardKeyList(), [NSSet setWithArray:codes], YES,
        ^(NSString* name, NSInteger code, BOOL on) {
            if (on && ![codes containsObject:@(code)]) {
                [codes addObject:@(code)];
            }
            else if (!on) {
                [codes removeObject:@(code)];
            }
            [[NSUserDefaults standardUserDefaults] setObject:codes forKey:MLXKeyRowStore];
        },
        ^{
            StreamView* strongSelf = weakSelf;
            [strongSelf->keyRow rebuild];
            if (reopen) {
                [strongSelf mlToggleKeyboard];
            }
        });
}
#endif

- (void)startInteractionTimer {
    // Restart user interaction tracking
    hasUserInteracted = NO;
    
    BOOL timerAlreadyRunning = interactionTimer != nil;
    
    // Start/restart the timer
    [interactionTimer invalidate];
    interactionTimer = [NSTimer scheduledTimerWithTimeInterval:2.0
                        target:self
                        selector:@selector(interactionTimerExpired:)
                        userInfo:nil
                        repeats:NO];
    
    // Notify the delegate if this was a new user interaction
    if (!timerAlreadyRunning) {
        [interactionDelegate userInteractionBegan];
    }
}

- (void)interactionTimerExpired:(NSTimer *)timer {
    if (!hasUserInteracted) {
        // User has finished touching the screen
        interactionTimer = nil;
        [interactionDelegate userInteractionEnded];
    }
    else {
        // User is still touching the screen. Restart the timer.
        [self startInteractionTimer];
    }
}

- (void) showOnScreenControls {
#if !TARGET_OS_TV
    [onScreenControls show];
#endif
}

- (OnScreenControlsLevel) getCurrentOscState {
    if (onScreenControls == nil) {
        return OnScreenControlsLevelOff;
    }
    else {
        return [onScreenControls getLevel];
    }
}

- (CGSize) getVideoAreaSize {
    if (self.bounds.size.width > self.bounds.size.height * streamAspectRatio) {
        return CGSizeMake(self.bounds.size.height * streamAspectRatio, self.bounds.size.height);
    } else {
        return CGSizeMake(self.bounds.size.width, self.bounds.size.width / streamAspectRatio);
    }
}

- (CGPoint) adjustCoordinatesForVideoArea:(CGPoint)point {
    // These are now relative to the StreamView, however we need to scale them
    // further to make them relative to the actual video portion.
    float x = point.x - self.bounds.origin.x;
    float y = point.y - self.bounds.origin.y;
    
    // For some reason, we don't seem to always get to the bounds of the window
    // so we'll subtract 1 pixel if we're to the left/below of the origin and
    // and add 1 pixel if we're to the right/above. It should be imperceptible
    // to the user but it will allow activation of gestures that require contact
    // with the edge of the screen (like Aero Snap).
    if (x < self.bounds.size.width / 2) {
        x--;
    }
    else {
        x++;
    }
    if (y < self.bounds.size.height / 2) {
        y--;
    }
    else {
        y++;
    }
    
    // This logic mimics what iOS does with AVLayerVideoGravityResizeAspect
    CGSize videoSize = [self getVideoAreaSize];
    CGPoint videoOrigin = CGPointMake(self.bounds.size.width / 2 - videoSize.width / 2,
                                      self.bounds.size.height / 2 - videoSize.height / 2);
    
    // Confine the cursor to the video region. We don't just discard events outside
    // the region because we won't always get one exactly when the mouse leaves the region.
    return CGPointMake(MIN(MAX(x, videoOrigin.x), videoOrigin.x + videoSize.width) - videoOrigin.x,
                       MIN(MAX(y, videoOrigin.y), videoOrigin.y + videoSize.height) - videoOrigin.y);
}

#if !TARGET_OS_TV

- (uint16_t)getRotationFromAzimuthAngle:(float)azimuthAngle {
    // iOS reports azimuth of 0 when the stylus is pointing west, but Moonlight expects
    // rotation of 0 to mean the stylus is pointing north. Rotate the azimuth angle
    // clockwise by 90 degrees to convert from iOS to Moonlight rotation conventions.
    int32_t rotationAngle = (azimuthAngle - M_PI_2) * (180.f / M_PI);
    if (rotationAngle < 0) {
        rotationAngle += 360;
    }
    return (uint16_t)rotationAngle;
}

- (uint8_t)getTiltFromAltitudeAngle:(float)altitudeAngle {
    // iOS reports an altitude of 0 when the stylus is parallel to the touch surface,
    // while Moonlight expects a tilt of 0 when the stylus is perpendicular to the surface.
    // Subtract the tilt angle from 90 to convert from iOS to Moonlight tilt conventions.
    uint8_t altitudeDegs = abs((int16_t)(altitudeAngle * (180.f / M_PI)));
    return 90 - MIN(90, altitudeDegs);
}

- (BOOL)sendStylusEvent:(UITouch*)event {
    uint8_t type;
    
    // Don't touch stylus events if the host doesn't support them. We want to pass
    // them as normal touches for legacy hosts that don't understand pen events.
    if (!(LiGetHostFeatureFlags() & LI_FF_PEN_TOUCH_EVENTS)) {
        return NO;
    }
    
    switch (event.phase) {
        case UITouchPhaseBegan:
            type = LI_TOUCH_EVENT_DOWN;
            break;
        case UITouchPhaseMoved:
            type = LI_TOUCH_EVENT_MOVE;
            break;
        case UITouchPhaseEnded:
            type = LI_TOUCH_EVENT_UP;
            break;
        case UITouchPhaseCancelled:
            type = LI_TOUCH_EVENT_CANCEL;
            break;
        default:
            return YES;
    }

    CGPoint location = [self adjustCoordinatesForVideoArea:[event locationInView:self]];
    CGSize videoSize = [self getVideoAreaSize];
    
    return LiSendPenEvent(type, LI_TOOL_TYPE_PEN, 0, location.x / videoSize.width, location.y / videoSize.height,
                          (event.force / event.maximumPossibleForce) / sin(event.altitudeAngle),
                          0.0f, 0.0f,
                          [self getRotationFromAzimuthAngle:[event azimuthAngleInView:self]],
                          [self getTiltFromAltitudeAngle:event.altitudeAngle]) != LI_ERR_UNSUPPORTED;
}

- (void)sendStylusHoverEvent:(UIHoverGestureRecognizer*)gesture API_AVAILABLE(ios(13.0)) {
    uint8_t type;
    
    switch (gesture.state) {
        case UIGestureRecognizerStateBegan:
        case UIGestureRecognizerStateChanged:
            type = LI_TOUCH_EVENT_HOVER;
            break;

        case UIGestureRecognizerStateEnded:
            type = LI_TOUCH_EVENT_HOVER_LEAVE;
            break;

        default:
            return;
    }

    CGPoint location = [self adjustCoordinatesForVideoArea:[gesture locationInView:self]];
    CGSize videoSize = [self getVideoAreaSize];
    
    float distance = 0.0f;
#if defined(__IPHONE_16_1) || defined(__TVOS_16_1)
    if (@available(iOS 16.1, *)) {
        distance = gesture.zOffset;
    }
#endif
    
    uint16_t rotationAngle = LI_ROT_UNKNOWN;
    uint8_t tiltAngle = LI_TILT_UNKNOWN;
#if defined(__IPHONE_16_4) || defined(__TVOS_16_4)
    if (@available(iOS 16.4, *)) {
        rotationAngle = [self getRotationFromAzimuthAngle:[gesture azimuthAngleInView:self]];
        tiltAngle = [self getTiltFromAltitudeAngle:gesture.altitudeAngle];
    }
#endif
    
    LiSendPenEvent(type, LI_TOOL_TYPE_PEN, 0, location.x / videoSize.width, location.y / videoSize.height,
                   distance, 0.0f, 0.0f, rotationAngle, tiltAngle);
}

#endif

// Touch mod: native multi-touch is only used when it was picked for this
// stream and the host (Sunshine) says it understands touch events.
- (BOOL)nativeTouchActive {
#if TARGET_OS_TV
    return NO;
#else
    return nativeTouch && (LiGetHostFeatureFlags() & LI_FF_PEN_TOUCH_EVENTS);
#endif
}

- (void)endNativeSuppressionIfIdle:(UIEvent *)event {
    if (!nativeTouchSuppressed) {
        return;
    }
    for (UITouch* touch in [event allTouches]) {
        if (touch.phase != UITouchPhaseEnded && touch.phase != UITouchPhaseCancelled) {
            return;
        }
    }
    nativeTouchSuppressed = NO;
    // The host already let go of every finger (cancel all): start ids afresh
    [self forgetNativePointerIds];
}

- (void)forgetNativePointerIds {
    [nativePointerIds removeAllObjects];
    nativePointerIdsInUse = 0;
}

// Touch mod: the smallest free id for a new finger, like a real touch screen
// (VoidLink does the same). -1 when 16 fingers are already down.
- (int)takeNativePointerIdFor:(UITouch*)touch {
    if (nativePointerIds == nil) {
        nativePointerIds = [[NSMutableDictionary alloc] init];
    }
    NSValue* key = [NSValue valueWithNonretainedObject:touch];
    NSNumber* existing = nativePointerIds[key];
    if (existing != nil) {
        return [existing intValue];
    }
    for (int i = 0; i < 16; i++) {
        if (!(nativePointerIdsInUse & (1 << i))) {
            nativePointerIdsInUse |= (1 << i);
            nativePointerIds[key] = @(i);
            return i;
        }
    }
    return -1;
}

- (int)nativePointerIdFor:(UITouch*)touch {
    NSNumber* existing = nativePointerIds[[NSValue valueWithNonretainedObject:touch]];
    return existing != nil ? [existing intValue] : -1;
}

- (void)releaseNativePointerIdFor:(UITouch*)touch {
    NSValue* key = [NSValue valueWithNonretainedObject:touch];
    NSNumber* existing = nativePointerIds[key];
    if (existing != nil) {
        nativePointerIdsInUse &= ~(1 << [existing intValue]);
        [nativePointerIds removeObjectForKey:key];
    }
}

- (void)sendNativeTouches:(NSSet *)touches {
    if (nativeTouchSuppressed) {
        // The four-finger keyboard gesture cancelled every touch on the host.
        // Stay quiet until all of those fingers have left the screen.
        return;
    }
    CGSize videoSize = [self getVideoAreaSize];

    for (UITouch* touch in touches) {
        uint8_t type;
        int pointerId;
        switch (touch.phase) {
            case UITouchPhaseBegan:
                type = LI_TOUCH_EVENT_DOWN;
                pointerId = [self takeNativePointerIdFor:touch];
                break;
            case UITouchPhaseMoved:
                type = LI_TOUCH_EVENT_MOVE;
                pointerId = [self nativePointerIdFor:touch];
                break;
            case UITouchPhaseEnded:
                type = LI_TOUCH_EVENT_UP;
                pointerId = [self nativePointerIdFor:touch];
                break;
            case UITouchPhaseCancelled:
                type = LI_TOUCH_EVENT_CANCEL;
                pointerId = [self nativePointerIdFor:touch];
                break;
            default:
                // Stationary fingers have nothing new to report
                continue;
        }
        if (pointerId < 0) {
            // A finger the host never saw go down (or a 17th finger): skip it
            continue;
        }

        CGPoint location = [self adjustCoordinatesForVideoArea:[touch locationInView:self]];

        // Pressure and contact size are unknown on this hardware (0 = not reported)
        LiSendTouchEvent(type, (uint32_t)pointerId,
                         location.x / videoSize.width, location.y / videoSize.height,
                         0.0f, 0.0f, 0.0f, LI_ROT_UNKNOWN);

        if (type == LI_TOUCH_EVENT_UP || type == LI_TOUCH_EVENT_CANCEL) {
            [self releaseNativePointerIdFor:touch];
        }
    }
}

// Touch mod: say plainly, once the stream is up, whether the fingers really go
// to the PC as touches. Without this the stream silently fell back to a
// trackpad mouse when the host did not offer touch, which looked like a bug.
- (void)showTouchModeStatus {
#if !TARGET_OS_TV
    if (!nativeTouch) {
        return;
    }
    BOOL hostTouch = (LiGetHostFeatureFlags() & LI_FF_PEN_TOUCH_EVENTS) != 0;
    NSString* text = hostTouch
        ? @"多点触控直传：已开启（每根手指都会传到电脑）"
        : @"电脑的 Sunshine 没有提供触控，这次只能当鼠标用。\n请在电脑上更新 Sunshine，并在设置里打开「原生笔/触控」。";

    UILabel* label = [[UILabel alloc] init];
    label.text = text;
    label.numberOfLines = 0;
    label.textAlignment = NSTextAlignmentCenter;
    label.font = [UIFont boldSystemFontOfSize:17];
    label.textColor = [UIColor whiteColor];
    label.backgroundColor = hostTouch ? [UIColor colorWithRed:0.10 green:0.45 blue:0.20 alpha:0.85]
                                      : [UIColor colorWithRed:0.65 green:0.12 blue:0.10 alpha:0.90];
    label.layer.cornerRadius = 10;
    label.clipsToBounds = YES;
    label.userInteractionEnabled = NO;

    CGFloat maxWidth = MIN(self.bounds.size.width - 40, 620);
    CGSize fit = [label sizeThatFits:CGSizeMake(maxWidth - 32, CGFLOAT_MAX)];
    label.frame = CGRectMake(0, 0, MIN(maxWidth, fit.width + 32), fit.height + 24);
    label.center = CGPointMake(self.bounds.size.width / 2, 24 + label.frame.size.height / 2);
    [self addSubview:label];

    [UIView animateWithDuration:0.6
                          delay:hostTouch ? 3.0 : 8.0
                        options:UIViewAnimationOptionCurveEaseIn
                     animations:^{ label.alpha = 0; }
                     completion:^(BOOL finished) { [label removeFromSuperview]; }];
#endif
}

- (void)touchesBegan:(NSSet *)touches withEvent:(UIEvent *)event {
    if ([self handleMouseButtonEvent:BUTTON_ACTION_PRESS
                          forTouches:touches
                           withEvent:event]) {
        // If it's a mouse event, we're done
        return;
    }
    
    Log(LOG_D, @"Touch down");
    
    // Notify of user interaction and start expiration timer
    [self startInteractionTimer];
    
#if !TARGET_OS_TV
    if (@available(iOS 13.4, *)) {
        for (UITouch* touch in touches) {
            if (touch.type == UITouchTypePencil) {
                if ([self sendStylusEvent:touch]) {
                    return;
                }
            }
        }
    }
#endif
    
    // Touch mod: in native mode every finger goes to the host as a real touch.
    // The keyboard gesture moves to four fingers so three-finger play is not lost.
    BOOL native = [self nativeTouchActive];
    if (native) {
        [self sendNativeTouches:touches];
        if ([[event allTouches] count] == 4 && !nativeTouchSuppressed) {
            LiSendTouchEvent(LI_TOUCH_EVENT_CANCEL_ALL, 0, 0, 0, 0, 0, 0, LI_ROT_UNKNOWN);
            nativeTouchSuppressed = YES;
        }
    }

    // Touch mod: the key layer takes every finger. Stick, camera and two keys
    // can be four fingers at once, so its keyboard gesture is five fingers.
    BOOL overlay = NO;
    NSUInteger keyboardFingers = native ? 4 : 3;
#if !TARGET_OS_TV
    if (keyOverlay != nil) {
        overlay = YES;
        keyboardFingers = 5;
        if ([[event allTouches] count] == keyboardFingers) {
            // The gesture is not game input: let go of everything held so far
            [keyOverlay releaseAll];
        }
        else {
            [keyOverlay fingersBegan:touches];
        }
    }
#endif

    if (native || overlay || ![onScreenControls handleTouchDownEvent:touches]) {
        // We still inform the touch handler even if we're going trigger the
        // keyboard activation gesture. This is important to ensure the touch
        // handler has a consistent view of touch events to correctly suppress
        // activation of one or two finger gestures when a three finger gesture
        // is triggered.
        if (!native && !overlay) {
            [touchHandler touchesBegan:touches withEvent:event];
        }

        if ([[event allTouches] count] == keyboardFingers) {
            [self mlToggleKeyboard];
        }
    }
}

// Opens the on-screen keyboard, or closes it when it is open. Used by the
// keyboard finger gesture and by the edge panel's keyboard button.
- (void)mlToggleKeyboard {
    if (isInputingText) {
        Log(LOG_D, @"Closing the keyboard");
        [keyInputField resignFirstResponder];
        isInputingText = false;
#if !TARGET_OS_TV
        [keyRow releaseAll];
#endif
    } else {
        Log(LOG_D, @"Opening the keyboard");
        // Prepare the textbox used to capture keyboard events.
        keyInputField.delegate = self;
        keyInputField.text = @"0";
#if !TARGET_OS_TV
        // Touch mod: the row above the keyboard is ours and can be edited
        if (keyRow == nil) {
            keyRow = [[MLXKeyRow alloc] initWithFrame:CGRectMake(0, 0, self.bounds.size.width, 44)];
            __weak StreamView* weakSelf = self;
            keyRow.closeKeyboard = ^{
                StreamView* strongSelf = weakSelf;
                if (strongSelf != nil && strongSelf->isInputingText) {
                    [strongSelf mlToggleKeyboard];
                }
                [strongSelf mlHideGlassKeyboard];
            };
            keyRow.editRow = ^{
                [weakSelf mlEditKeyRow];
            };
        }
        keyInputField.inputAccessoryView = keyRow;
#endif
        [keyInputField becomeFirstResponder];
        [keyInputField addTarget:self action:@selector(onKeyboardPressed:) forControlEvents:UIControlEventEditingChanged];
        
        // Undo causes issues for our state management, so turn it off
        [keyInputField.undoManager disableUndoRegistration];
        
        isInputingText = true;
    }
}

- (UIBarButtonItem *)createButtonWithImageNamed:(NSString *)imageName backgroundColor:(UIColor *)backgroundColor target:(id)target action:(SEL)action keyCode:(NSInteger)keyCode isToggleable:(BOOL)isToggleable {
    UIImage *image = [UIImage imageNamed:imageName];
    UIButton *button = [UIButton buttonWithType:UIButtonTypeCustom];
    [button setImage:image forState:UIControlStateNormal];
    button.frame = CGRectMake(0, 0, 30, 30);
    button.imageView.contentMode = UIViewContentModeScaleAspectFit;
    button.imageView.backgroundColor = backgroundColor;
    button.imageView.layer.cornerRadius = 10.0;
    button.imageEdgeInsets = UIEdgeInsetsMake(6, 6, 6, 6);
    [button addTarget:target action:action forControlEvents:UIControlEventTouchUpInside];
    objc_setAssociatedObject(button, "keyCode", @(keyCode), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(button, "isToggleable", @(isToggleable), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(button, "isOn", @(NO), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    UIBarButtonItem *barButton = [[UIBarButtonItem alloc] initWithCustomView:button];
    return barButton;
}

- (void)toolbarButtonClicked:(UIButton *)sender {
    BOOL isToggleable = [objc_getAssociatedObject(sender, "isToggleable") boolValue];
    BOOL isOn = [objc_getAssociatedObject(sender, "isOn") boolValue];
    if (isToggleable){
        isOn = !isOn;
        // Update the button's appearance based on its new state
        if (isOn) {
            sender.imageView.backgroundColor = [UIColor lightGrayColor];
        } else {
            sender.imageView.backgroundColor = [UIColor blackColor];
        }
    }
    // Update the new on/off state of the button
    objc_setAssociatedObject(sender, "isOn", @(isOn), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    // Get the keyCode parameter and convert to short for key press event
    short keyCode = [objc_getAssociatedObject(sender, "keyCode") shortValue];
    // Close keyboard if done button clicked
    if (!keyCode) {
        [keyInputField resignFirstResponder];
        isInputingText = false;
    }
    else {
        // Send key press event using keyCode parameter, toggle if necessary
        if (isToggleable){
            if (isOn){
                LiSendKeyboardEvent(keyCode, KEY_ACTION_DOWN, 0);
                [keysDown addObject:@(keyCode)];
            } else {
                LiSendKeyboardEvent(keyCode, KEY_ACTION_UP, 0);
                [keysDown removeObject:@(keyCode)];
            }
        }
        else {
            LiSendKeyboardEvent(keyCode, KEY_ACTION_DOWN, 0);
            usleep(50 * 1000);
            LiSendKeyboardEvent(keyCode, KEY_ACTION_UP, 0);
        }
    }
}

- (BOOL)handleMouseButtonEvent:(int)buttonAction forTouches:(NSSet *)touches withEvent:(UIEvent *)event {
#if !TARGET_OS_TV
    if (@available(iOS 13.4, *)) {
        UITouch* touch = [touches anyObject];
        if (touch.type == UITouchTypeIndirectPointer) {
            if (@available(iOS 14.0, *)) {
                if ([GCMouse current] != nil) {
                    // We'll handle this with GCMouse. Do nothing here.
                    return YES;
                }
            }
            
            UIEventButtonMask normalizedButtonMask;
            
            // iOS 14 includes the released button in the buttonMask for the release
            // event, while iOS 13 does not. Normalize that behavior here.
            if (@available(iOS 14.0, *)) {
                if (buttonAction == BUTTON_ACTION_RELEASE) {
                    normalizedButtonMask = lastMouseButtonMask & ~event.buttonMask;
                }
                else {
                    normalizedButtonMask = event.buttonMask;
                }
            }
            else {
                normalizedButtonMask = event.buttonMask;
            }
            
            UIEventButtonMask changedButtons = lastMouseButtonMask ^ normalizedButtonMask;
                        
            for (int i = BUTTON_LEFT; i <= BUTTON_X2; i++) {
                UIEventButtonMask buttonFlag;
                
                switch (i) {
                    // Right and Middle are reversed from what iOS uses
                    case BUTTON_RIGHT:
                        buttonFlag = UIEventButtonMaskForButtonNumber(2);
                        break;
                    case BUTTON_MIDDLE:
                        buttonFlag = UIEventButtonMaskForButtonNumber(3);
                        break;
                        
                    default:
                        buttonFlag = UIEventButtonMaskForButtonNumber(i);
                        break;
                }
                
                if (changedButtons & buttonFlag) {
                    LiSendMouseButtonEvent(buttonAction, i);
                }
            }
            
            lastMouseButtonMask = normalizedButtonMask;
            return YES;
        }
    }
#endif
    
    return NO;
}

- (void)touchesMoved:(NSSet *)touches withEvent:(UIEvent *)event {
#if !TARGET_OS_TV
    if (@available(iOS 13.4, *)) {
        for (UITouch* touch in touches) {
            if (touch.type == UITouchTypePencil) {
                if ([self sendStylusEvent:touch]) {
                    return;
                }
            }
        }
        
        UITouch *touch = [touches anyObject];
        if (touch.type == UITouchTypeIndirectPointer) {
            if (@available(iOS 14.0, *)) {
                if ([GCMouse current] != nil) {
                    // We'll handle this with GCMouse. Do nothing here.
                    return;
                }
            }
            
            // We must handle this event to properly support
            // drags while the middle, X1, or X2 mouse buttons are
            // held down. For some reason, left and right buttons
            // don't require this, but we do it anyway for them too.
            // Cursor movement without a button held down is handled
            // in pointerInteraction:regionForRequest:defaultRegion.
            [self updateCursorLocation:[touch locationInView:self] isMouse:YES];
            return;
        }
    }
#endif
    
    hasUserInteracted = YES;

    if ([self nativeTouchActive]) {
        [self sendNativeTouches:touches];
        return;
    }
#if !TARGET_OS_TV
    if (keyOverlay != nil) {
        [keyOverlay fingersMoved:touches];
        return;
    }
#endif

    if (![onScreenControls handleTouchMovedEvent:touches]) {
        [touchHandler touchesMoved:touches withEvent:event];
    }
}

- (void)pressesBegan:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
    BOOL handled = NO;
    
#if !TARGET_OS_TV
    if (!MLExtKeyboardOn()) {
        [super pressesBegan:presses withEvent:event];
        return;
    }
#endif
    if (@available(iOS 13.4, tvOS 13.4, *)) {
        for (UIPress* press in presses) {
            // For now, we'll treated it as handled if we handle at least one of the
            // UIPress events inside the set.
            if ([KeyboardSupport sendKeyEventForPress:press down:YES]) {
                // This will prevent the legacy UITextField from receiving the event
                handled = YES;
            }
        }
    }
    
    if (!handled) {
        [super pressesBegan:presses withEvent:event];
    }
}

- (void)pressesEnded:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
    BOOL handled = NO;
    
    if (@available(iOS 13.4, tvOS 13.4, *)) {
        for (UIPress* press in presses) {
            // For now, we'll treated it as handled if we handle at least one of the
            // UIPress events inside the set.
            if ([KeyboardSupport sendKeyEventForPress:press down:NO]) {
                // This will prevent the legacy UITextField from receiving the event
                handled = YES;
            }
        }
    }
    
    if (!handled) {
        [super pressesEnded:presses withEvent:event];
    }
}

- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event {
    if ([self handleMouseButtonEvent:BUTTON_ACTION_RELEASE
                          forTouches:touches
                           withEvent:event]) {
        // If it's a mouse event, we're done
        return;
    }
    
    Log(LOG_D, @"Touch up");
    
    hasUserInteracted = YES;
    
#if !TARGET_OS_TV
    if (@available(iOS 13.4, *)) {
        for (UITouch* touch in touches) {
            if (touch.type == UITouchTypePencil) {
                if ([self sendStylusEvent:touch]) {
                    return;
                }
            }
        }
    }
#endif
    
    if ([self nativeTouchActive]) {
        [self sendNativeTouches:touches];
        [self endNativeSuppressionIfIdle:event];
        return;
    }
#if !TARGET_OS_TV
    if (keyOverlay != nil) {
        [keyOverlay fingersEnded:touches];
        return;
    }
#endif

    if (![onScreenControls handleTouchUpEvent:touches]) {
        [touchHandler touchesEnded:touches withEvent:event];
    }
}

- (void)touchesCancelled:(NSSet *)touches withEvent:(UIEvent *)event {
    if ([self nativeTouchActive]) {
        [self sendNativeTouches:touches];
        [self endNativeSuppressionIfIdle:event];
    }
#if !TARGET_OS_TV
    if (keyOverlay != nil) {
        // Cancelled fingers must not leave keys or mouse buttons held on the PC
        [keyOverlay fingersEnded:touches];
    }
#endif
    [touchHandler touchesCancelled:touches withEvent:event];
    [self handleMouseButtonEvent:BUTTON_ACTION_RELEASE
                      forTouches:touches
                       withEvent:event];
#if !TARGET_OS_TV
    if (@available(iOS 13.4, *)) {
        for (UITouch* touch in touches) {
            if (touch.type == UITouchTypePencil) {
                [self sendStylusEvent:touch];
            }
        }
    }
#endif
}

#if !TARGET_OS_TV
- (void) updateCursorLocation:(CGPoint)location isMouse:(BOOL)isMouse {
    CGPoint normalizedLocation = [self adjustCoordinatesForVideoArea:location];
    CGSize videoSize = [self getVideoAreaSize];
    
    // Send the mouse position relative to the video region if it has changed
    // if we're receiving coordinates from a real mouse.
    //
    // NB: It is important for functionality (not just optimization) to only
    // send it if the value has changed. We will receive one of these events
    // any time the user presses a modifier key, which can result in errant
    // mouse motion when using a Citrix X1 mouse.
    if (normalizedLocation.x != lastMouseX || normalizedLocation.y != lastMouseY || !isMouse) {
        if (lastMouseX != 0 || lastMouseY != 0 || !isMouse) {
            LiSendMousePositionEvent(normalizedLocation.x, normalizedLocation.y, videoSize.width, videoSize.height);
        }
        
        if (isMouse) {
            lastMouseX = normalizedLocation.x;
            lastMouseY = normalizedLocation.y;
        }
    }
}

- (UIPointerRegion *)pointerInteraction:(UIPointerInteraction *)interaction
                       regionForRequest:(UIPointerRegionRequest *)request
                          defaultRegion:(UIPointerRegion *)defaultRegion API_AVAILABLE(ios(13.4)) {
    if (@available(iOS 14.0, *)) {
        if ([GCMouse current] != nil) {
            // We'll handle this with GCMouse. Do nothing here.
            return nil;
        }
    }
    
    // This logic mimics what iOS does with AVLayerVideoGravityResizeAspect
    CGSize videoSize;
    CGPoint videoOrigin;
    if (self.bounds.size.width > self.bounds.size.height * streamAspectRatio) {
        videoSize = CGSizeMake(self.bounds.size.height * streamAspectRatio, self.bounds.size.height);
    } else {
        videoSize = CGSizeMake(self.bounds.size.width, self.bounds.size.width / streamAspectRatio);
    }
    videoOrigin = CGPointMake(self.bounds.size.width / 2 - videoSize.width / 2,
                              self.bounds.size.height / 2 - videoSize.height / 2);
    
    // Move the cursor on the host if no buttons are pressed.
    // Motion with buttons pressed in handled in touchesMoved:
    if (lastMouseButtonMask == 0) {
        [self updateCursorLocation:request.location isMouse:YES];
    }
    
    // The pointer interaction should cover the video region only
    return [UIPointerRegion regionWithRect:CGRectMake(videoOrigin.x, videoOrigin.y, videoSize.width, videoSize.height) identifier:nil];
}

- (UIPointerStyle *)pointerInteraction:(UIPointerInteraction *)interaction styleForRegion:(UIPointerRegion *)region  API_AVAILABLE(ios(13.4)) {
    // Always hide the mouse cursor over our stream view
    return [UIPointerStyle hiddenPointerStyle];
}

- (void)mouseWheelMovedContinuous:(UIPanGestureRecognizer *)gesture {
    switch (gesture.state) {
        case UIGestureRecognizerStateBegan:
        case UIGestureRecognizerStateChanged:
            break;
        
        case UIGestureRecognizerStateEnded:
        default:
            // Ignore recognition failure and other states
            lastScrollTranslation = CGPointMake(0, 0);
            return;
    }
    
    CGPoint currentScrollTranslation = [gesture translationInView:self];
    const short translationMultiplier = 120 * 20; // WHEEL_DELTA * 20
    
    {
        short translationDeltaY = ((currentScrollTranslation.y - lastScrollTranslation.y) / self.bounds.size.height) * translationMultiplier;
        if (translationDeltaY != 0) {
            LiSendHighResScrollEvent(translationDeltaY);
            lastScrollTranslation = currentScrollTranslation;
        }
    }

    {
        short translationDeltaX = ((currentScrollTranslation.x - lastScrollTranslation.x) / self.bounds.size.width) * translationMultiplier;
        if (translationDeltaX != 0) {
            // Direction is reversed from vertical scrolling
            LiSendHighResHScrollEvent(-translationDeltaX);
            lastScrollTranslation = currentScrollTranslation;
        }
    }
}

- (void)mouseWheelMovedDiscrete:(UIPanGestureRecognizer *)gesture {
    switch (gesture.state) {
        case UIGestureRecognizerStateBegan:
        case UIGestureRecognizerStateChanged:
            break;
        
        case UIGestureRecognizerStateEnded:
        default:
            // Ignore recognition failure and other states
            lastScrollTranslation = CGPointMake(0, 0);
            return;
    }
    
    // Using velocityInView is 0 for discrete scroll events
    // when scrolling very slowly, but translationInView does work.
    CGPoint currentScrollTranslation = [gesture translationInView:self];
    
    {
        short translationDeltaY = currentScrollTranslation.y - lastScrollTranslation.y;
        if (translationDeltaY != 0) {
            LiSendScrollEvent(translationDeltaY > 0 ? 1 : -1);
        }
    }

    {
        short translationDeltaX = currentScrollTranslation.x - lastScrollTranslation.x;
        if (translationDeltaX != 0) {
            // Direction is reversed from vertical scrolling
            LiSendHScrollEvent(translationDeltaX < 0 ? 1 : -1);
        }
    }
    
    lastScrollTranslation = currentScrollTranslation;
}

#endif

- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)gestureRecognizer {
    if (@available(iOS 13.0, *)) {
        // Disable the 3 finger tap gestures that trigger the copy/paste/undo toolbar on iOS 13+
        return gestureRecognizer.name == nil || ![gestureRecognizer.name hasPrefix:@"kbProductivity."];
    }
    else {
        return YES;
    }
}

// Touch mod: everything typed on the system keyboard goes out one after the
// other, in order (a shared concurrent queue could reorder letters)
static dispatch_queue_t MLTypingQueue(void) {
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        queue = dispatch_queue_create("ML typing", DISPATCH_QUEUE_SERIAL);
    });
    return queue;
}

- (BOOL)textFieldShouldReturn:(UITextField *)textField {
    // This method is called when the "Return" key is pressed.
    dispatch_async(MLTypingQueue(), ^{
        LiSendKeyboardEvent(0x0d, KEY_ACTION_DOWN, 0);
        usleep(30 * 1000);
        LiSendKeyboardEvent(0x0d, KEY_ACTION_UP, 0);
    });
    return NO;
}

- (void)textFieldDidEndEditing:(UITextField *)textField {
    for (NSNumber* keyCode in keysDown) {
        LiSendKeyboardEvent([keyCode shortValue], KEY_ACTION_UP, 0);
    }
    [keysDown removeAllObjects];
}

- (void)onKeyboardPressed:(UITextField *)textField {
    // Touch mod: Chinese / Japanese keyboards first show the typed letters as
    // "marked" text (pinyin waiting for a character to be picked). Every letter
    // used to be sent, then the chosen characters again, so text came out many
    // times. Wait until the input method commits, then send the result once.
    if (textField.markedTextRange != nil) {
        return;
    }
    NSString* inputText = textField.text;
#if !TARGET_OS_TV
    if (keyRow != nil && [keyRow hasLatched] && [inputText length] == 2) {
        struct KeyEvent event = [KeyboardSupport translateKeyEvent:[inputText characterAtIndex:1] withModifierFlags:0];
        if (event.keycode != 0) {
            [keyRow sendWithLatched:event.keycode];
            textField.text = @"0";
            return;
        }
    }
#endif
    dispatch_async(MLTypingQueue(), ^{
        // If the text became empty, we know the user pressed the backspace key.
        if ([inputText isEqual:@""]) {
            LiSendKeyboardEvent(0x08, KEY_ACTION_DOWN, 0);
            usleep(30 * 1000);
            LiSendKeyboardEvent(0x08, KEY_ACTION_UP, 0);
        } else if ([inputText length] > 1) {
            // Character 0 is our known sentinel value; the rest is what was typed.
            // Touch mod: always sent as text. Letters used to go out as a key
            // press, then the key release 50 ms later in a second packet; when
            // Wi-Fi held that release back the PC took the key as held down and
            // repeated it ("one tap, many letters"). Text arrives in one piece,
            // exactly as typed (any language, symbols, capitals).
            NSString* typed = [inputText substringFromIndex:1];
            const char* utf8String = [typed UTF8String];
            LiSendUtf8TextEvent(utf8String, (int)strlen(utf8String));
        }
    });
    
    // Reset text field back to known state
    textField.text = @"0";
    
    // Move the insertion point back to the end of the text box
    UITextRange *textRange = [textField textRangeFromPosition:textField.endOfDocument toPosition:textField.endOfDocument];
    [textField setSelectedTextRange:textRange];
}

- (void)specialCharPressed:(UIKeyCommand *)cmd {
    struct KeyEvent event = [KeyboardSupport translateKeyEvent:0x20 withModifierFlags:[cmd modifierFlags]];
    event.keycode = [[dictCodes valueForKey:[cmd input]] intValue];
    [self sendLowLevelEvent:event];
}

- (void)keyPressed:(UIKeyCommand *)cmd {
    struct KeyEvent event = [KeyboardSupport translateKeyEvent:[[cmd input] characterAtIndex:0] withModifierFlags:[cmd modifierFlags]];
    [self sendLowLevelEvent:event];
}

- (void)sendLowLevelEvent:(struct KeyEvent)event {
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_HIGH, 0), ^{
        // When we want to send a modified key (like uppercase letters) we need to send the
        // modifier ("shift") seperately from the key itself.
        if (event.modifier != 0) {
            LiSendKeyboardEvent(event.modifierKeycode, KEY_ACTION_DOWN, event.modifier);
        }
        // Let the host know these are not (necessarily) normalized to US English scancodes
        LiSendKeyboardEvent2(event.keycode, KEY_ACTION_DOWN, event.modifier, SS_KBE_FLAG_NON_NORMALIZED);
        usleep(50 * 1000);
        LiSendKeyboardEvent2(event.keycode, KEY_ACTION_UP, event.modifier, SS_KBE_FLAG_NON_NORMALIZED);
        if (event.modifier != 0) {
            LiSendKeyboardEvent(event.modifierKeycode, KEY_ACTION_UP, event.modifier);
        }
    });
}

- (BOOL)canBecomeFirstResponder {
    return YES;
}

- (NSArray<UIKeyCommand *> *)keyCommands
{
#if !TARGET_OS_TV
    // Touch mod: external keyboard switched off, or the iOS 12 direct path
    // already sends every key (these commands would only double them)
    if (!MLExtKeyboardOn() || MLXHardwareKeysCapturing()) {
        return @[];
    }
#endif
    NSString *charset = @"qwertyuiopasdfghjklzxcvbnm1234567890\t§[]\\'\"/.,`<>-´ç+`¡'º;ñ= ";
    
    NSMutableArray<UIKeyCommand *> * commands = [NSMutableArray<UIKeyCommand *> array];
    dictCodes = [[NSDictionary alloc] initWithObjectsAndKeys: [NSNumber numberWithInt: 0x0d], @"\r", [NSNumber numberWithInt: 0x08], @"\b", [NSNumber numberWithInt: 0x1b], UIKeyInputEscape, [NSNumber numberWithInt: 0x28], UIKeyInputDownArrow, [NSNumber numberWithInt: 0x26], UIKeyInputUpArrow, [NSNumber numberWithInt: 0x25], UIKeyInputLeftArrow, [NSNumber numberWithInt: 0x27], UIKeyInputRightArrow, nil];
    
    [charset enumerateSubstringsInRange:NSMakeRange(0, charset.length)
                                options:NSStringEnumerationByComposedCharacterSequences
                             usingBlock:^(NSString *substring, NSRange substringRange, NSRange enclosingRange, BOOL *stop) {
                                 [commands addObject:[UIKeyCommand keyCommandWithInput:substring modifierFlags:0 action:@selector(keyPressed:)]];
                                 [commands addObject:[UIKeyCommand keyCommandWithInput:substring modifierFlags:UIKeyModifierShift action:@selector(keyPressed:)]];
                                 [commands addObject:[UIKeyCommand keyCommandWithInput:substring modifierFlags:UIKeyModifierControl action:@selector(keyPressed:)]];
                                 [commands addObject:[UIKeyCommand keyCommandWithInput:substring modifierFlags:UIKeyModifierAlternate action:@selector(keyPressed:)]];
                             }];
    
    for (NSString *c in [dictCodes keyEnumerator]) {
        [commands addObject:[UIKeyCommand keyCommandWithInput:c
                                                modifierFlags:0
                                                       action:@selector(specialCharPressed:)]];
        [commands addObject:[UIKeyCommand keyCommandWithInput:c
                                                modifierFlags:UIKeyModifierShift
                                                       action:@selector(specialCharPressed:)]];
        [commands addObject:[UIKeyCommand keyCommandWithInput:c
                                                modifierFlags:UIKeyModifierShift | UIKeyModifierAlternate
                                                       action:@selector(specialCharPressed:)]];
        [commands addObject:[UIKeyCommand keyCommandWithInput:c
                                                modifierFlags:UIKeyModifierShift | UIKeyModifierControl
                                                       action:@selector(specialCharPressed:)]];
        [commands addObject:[UIKeyCommand keyCommandWithInput:c
                                                modifierFlags:UIKeyModifierControl
                                                       action:@selector(specialCharPressed:)]];
        [commands addObject:[UIKeyCommand keyCommandWithInput:c
                                                modifierFlags:UIKeyModifierControl | UIKeyModifierAlternate
                                                       action:@selector(specialCharPressed:)]];
        [commands addObject:[UIKeyCommand keyCommandWithInput:c
                                                modifierFlags:UIKeyModifierAlternate
                                                       action:@selector(specialCharPressed:)]];
    }
    
    return commands;
}

- (void)connectedStateDidChangeWithIdentifier:(NSUUID * _Nonnull)identifier isConnected:(BOOL)isConnected {
    NSLog(@"Citrix X1 mouse state change: %@ -> %s",
          identifier, isConnected ? "connected" : "disconnected");
}

- (void)mouseDidMoveWithIdentifier:(NSUUID * _Nonnull)identifier deltaX:(int16_t)deltaX deltaY:(int16_t)deltaY {
    accumulatedMouseDeltaX += deltaX / X1_MOUSE_SPEED_DIVISOR;
    accumulatedMouseDeltaY += deltaY / X1_MOUSE_SPEED_DIVISOR;
    
    short shortX = (short)accumulatedMouseDeltaX;
    short shortY = (short)accumulatedMouseDeltaY;
    
    if (shortX == 0 && shortY == 0) {
        return;
    }
    
    LiSendMouseMoveEvent(shortX, shortY);
    
    accumulatedMouseDeltaX -= shortX;
    accumulatedMouseDeltaY -= shortY;
}

- (int) buttonFromX1ButtonCode:(enum X1MouseButton)button {
    switch (button) {
        case X1MouseButtonLeft:
            return BUTTON_LEFT;
        case X1MouseButtonRight:
            return BUTTON_RIGHT;
        case X1MouseButtonMiddle:
            return BUTTON_MIDDLE;
        default:
            return -1;
    }
}

- (void)mouseDownWithIdentifier:(NSUUID * _Nonnull)identifier button:(enum X1MouseButton)button {
    LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, [self buttonFromX1ButtonCode:button]);
}

- (void)mouseUpWithIdentifier:(NSUUID * _Nonnull)identifier button:(enum X1MouseButton)button {
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, [self buttonFromX1ButtonCode:button]);
}

- (void)wheelDidScrollWithIdentifier:(NSUUID * _Nonnull)identifier deltaZ:(int8_t)deltaZ {
    LiSendScrollEvent(deltaZ);
}

#if !TARGET_OS_TV
- (BOOL)isMultipleTouchEnabled {
    return YES;
}
#endif

@end
