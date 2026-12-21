//
//  SettingsViewController.m
//  Moonlight
//
//  Created by Diego Waxemberg on 10/27/14.
//  Copyright (c) 2014 Moonlight Stream. All rights reserved.
//

#import "SettingsViewController.h"
#import "TemporarySettings.h"
#import "DataManager.h"

#import <VideoToolbox/VideoToolbox.h>
#import <AVFoundation/AVFoundation.h>

@implementation SettingsViewController {
    NSInteger _bitrate;
    NSInteger _lastSelectedResolutionIndex;
}

@dynamic overrideUserInterfaceStyle;

static NSString* bitrateFormat = @"Bitrate: %.1f Mbps";
static const int bitrateTable[] = {
    500,
    1000,
    1500,
    2000,
    2500,
    3000,
    4000,
    5000,
    6000,
    7000,
    8000,
    9000,
    10000,
    12000,
    15000,
    18000,
    20000,
    30000,
    40000,
    50000,
    60000,
    70000,
    80000,
    100000,
    120000,
    150000,
};

const int RESOLUTION_TABLE_SIZE = 7;
const int RESOLUTION_TABLE_CUSTOM_INDEX = RESOLUTION_TABLE_SIZE - 1;
CGSize resolutionTable[RESOLUTION_TABLE_SIZE];

-(int)getSliderValueForBitrate:(NSInteger)bitrate {
    int i;
    
    for (i = 0; i < (sizeof(bitrateTable) / sizeof(*bitrateTable)); i++) {
        if (bitrate <= bitrateTable[i]) {
            return i;
        }
    }
    
    // Return the last entry in the table
    return i - 1;
}

// This view is rooted at a ScrollView. To make it scrollable,
// we'll update content size here.
-(void)viewDidLayoutSubviews {
    CGFloat highestViewY = 0;
    
    // Enumerate the scroll view's subviews looking for the
    // highest view Y value to set our scroll view's content
    // size.
    for (UIView* view in self.scrollView.subviews) {
        // UIScrollViews have 2 default child views
        // which represent the horizontal and vertical scrolling
        // indicators. Ignore any views we don't recognize.
        if (![view isKindOfClass:[UILabel class]] &&
            ![view isKindOfClass:[UISegmentedControl class]] &&
            ![view isKindOfClass:[UISlider class]]) {
            continue;
        }
        
        CGFloat currentViewY = view.frame.origin.y + view.frame.size.height;
        if (currentViewY > highestViewY) {
            highestViewY = currentViewY;
        }
    }
    
    // Add a bit of padding so the view doesn't end right at the button of the display
    self.scrollView.contentSize = CGSizeMake(self.scrollView.contentSize.width,
                                             highestViewY + 20);
}

// Adjust the subviews for the safe area on the iPhone X.
- (void)viewSafeAreaInsetsDidChange {
    [super viewSafeAreaInsetsDidChange];
    
    if (@available(iOS 11.0, *)) {
        for (UIView* view in self.view.subviews) {
            // HACK: The official safe area is much too large for our purposes
            // so we'll just use the presence of any safe area to indicate we should
            // pad by 20.
            if (self.view.safeAreaInsets.left >= 20 || self.view.safeAreaInsets.right >= 20) {
                view.frame = CGRectMake(view.frame.origin.x + 20, view.frame.origin.y, view.frame.size.width, view.frame.size.height);
            }
        }
    }
}

BOOL isCustomResolution(CGSize res) {
    if (res.width == 0 && res.height == 0) {
        return NO;
    }
    
    for (int i = 0; i < RESOLUTION_TABLE_CUSTOM_INDEX; i++) {
        if (res.width == resolutionTable[i].width && res.height == resolutionTable[i].height) {
            return NO;
        }
    }
    
    return YES;
}

- (void)viewDidLoad {
    [super viewDidLoad];

    // Always run settings in dark mode because we want the light fonts
    if (@available(iOS 13.0, tvOS 13.0, *)) {
        self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    }
    
    DataManager* dataMan = [[DataManager alloc] init];
    TemporarySettings* currentSettings = [dataMan getSettings];
    
    // Ensure we pick a bitrate that falls exactly onto a slider notch
    _bitrate = bitrateTable[[self getSliderValueForBitrate:[currentSettings.bitrate intValue]]];

    // Get the size of the screen with and without safe area insets
    UIWindow *window = UIApplication.sharedApplication.windows.firstObject;
    CGFloat screenScale = window.screen.scale;
    CGFloat safeAreaWidth = (window.frame.size.width - window.safeAreaInsets.left - window.safeAreaInsets.right) * screenScale;
    CGFloat fullScreenWidth = window.frame.size.width * screenScale;
    CGFloat fullScreenHeight = window.frame.size.height * screenScale;
    
    self.resolutionDisplayView.layer.cornerRadius = 10;
    self.resolutionDisplayView.clipsToBounds = YES;
    UITapGestureRecognizer *resolutionDisplayViewTap = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(resolutionDisplayViewTapped:)];
    [self.resolutionDisplayView addGestureRecognizer:resolutionDisplayViewTap];
    
    resolutionTable[0] = CGSizeMake(640, 360);
    resolutionTable[1] = CGSizeMake(1280, 720);
    resolutionTable[2] = CGSizeMake(1920, 1080);
    resolutionTable[3] = CGSizeMake(3840, 2160);
    resolutionTable[4] = CGSizeMake(safeAreaWidth, fullScreenHeight);
    resolutionTable[5] = CGSizeMake(fullScreenWidth, fullScreenHeight);
    resolutionTable[6] = CGSizeMake([currentSettings.width integerValue], [currentSettings.height integerValue]); // custom initial value
    
    // Don't populate the custom entry unless we have a custom resolution
    if (!isCustomResolution(resolutionTable[6])) {
        resolutionTable[6] = CGSizeMake(0, 0);
    }
    
    NSInteger framerate;
    switch ([currentSettings.framerate integerValue]) {
        case 30:
            framerate = 0;
            break;
        default:
        case 60:
            framerate = 1;
            break;
        case 120:
            framerate = 2;
            break;
    }

    NSInteger resolution = 1;
    for (int i = 0; i < RESOLUTION_TABLE_SIZE; i++) {
        if ((int) resolutionTable[i].height == [currentSettings.height intValue]
            && (int) resolutionTable[i].width == [currentSettings.width intValue]) {
            resolution = i;
            break;
        }
    }

    // Only show the 120 FPS option if we have a > 60-ish Hz display
    bool enable120Fps = false;
    if (@available(iOS 10.3, tvOS 10.3, *)) {
        if ([UIScreen mainScreen].maximumFramesPerSecond > 62) {
            enable120Fps = true;
        }
    }
    if (!enable120Fps) {
        [self.framerateSelector removeSegmentAtIndex:2 animated:NO];
    }

    // Disable codec selector segments for unsupported codecs
#if defined(__IPHONE_16_0) || defined(__TVOS_16_0)
    if (!VTIsHardwareDecodeSupported(kCMVideoCodecType_AV1))
#endif
    {
        [self.codecSelector removeSegmentAtIndex:2 animated:NO];
    }
    if (!VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC)) {
        [self.codecSelector removeSegmentAtIndex:1 animated:NO];

        // Only enable the 4K option for "recent" devices. We'll judge that by whether
        // they support HEVC decoding (A9 or later).
        [self.resolutionSelector setEnabled:NO forSegmentAtIndex:3];
    }
    switch (currentSettings.preferredCodec) {
        case CODEC_PREF_AUTO:
            [self.codecSelector setSelectedSegmentIndex:self.codecSelector.numberOfSegments - 1];
            break;
            
        case CODEC_PREF_AV1:
            [self.codecSelector setSelectedSegmentIndex:2];
            break;
            
        case CODEC_PREF_HEVC:
            [self.codecSelector setSelectedSegmentIndex:1];
            break;
            
        case CODEC_PREF_H264:
            [self.codecSelector setSelectedSegmentIndex:0];
            break;
    }
    
    if (!VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC) || !(AVPlayer.availableHDRModes & AVPlayerHDRModeHDR10)) {
        [self.hdrSelector removeAllSegments];
        [self.hdrSelector insertSegmentWithTitle:@"Unsupported on this device" atIndex:0 animated:NO];
        [self.hdrSelector setEnabled:NO];
    }
    else {
        [self.hdrSelector setSelectedSegmentIndex:currentSettings.enableHdr ? 1 : 0];
    }
    
    [self.touchModeSelector setSelectedSegmentIndex:currentSettings.absoluteTouchMode ? 1 : 0];
    [self.touchModeSelector addTarget:self action:@selector(touchModeChanged) forControlEvents:UIControlEventValueChanged];
    [self.statsOverlaySelector setSelectedSegmentIndex:currentSettings.statsOverlay ? 1 : 0];
    [self.btMouseSelector setSelectedSegmentIndex:currentSettings.btMouseSupport ? 1 : 0];
    [self.optimizeSettingsSelector setSelectedSegmentIndex:currentSettings.optimizeGames ? 1 : 0];
    [self.framePacingSelector setSelectedSegmentIndex:currentSettings.useFramePacing ? 1 : 0];
    [self.multiControllerSelector setSelectedSegmentIndex:currentSettings.multiController ? 1 : 0];
    [self.swapABXYButtonsSelector setSelectedSegmentIndex:currentSettings.swapABXYButtons ? 1 : 0];
    [self.audioOnPCSelector setSelectedSegmentIndex:currentSettings.playAudioOnPC ? 1 : 0];
    NSInteger onscreenControls = [currentSettings.onscreenControls integerValue];
    _lastSelectedResolutionIndex = resolution;
    [self.resolutionSelector setSelectedSegmentIndex:resolution];
    [self.resolutionSelector addTarget:self action:@selector(newResolutionChosen) forControlEvents:UIControlEventValueChanged];
    [self.framerateSelector setSelectedSegmentIndex:framerate];
    [self.framerateSelector addTarget:self action:@selector(updateBitrate) forControlEvents:UIControlEventValueChanged];
    [self.onscreenControlSelector setSelectedSegmentIndex:onscreenControls];
    [self.onscreenControlSelector setEnabled:!currentSettings.absoluteTouchMode];
    [self.bitrateSlider setMinimumValue:0];
    [self.bitrateSlider setMaximumValue:(sizeof(bitrateTable) / sizeof(*bitrateTable)) - 1];
    [self.bitrateSlider setValue:[self getSliderValueForBitrate:_bitrate] animated:YES];
    [self.bitrateSlider addTarget:self action:@selector(bitrateSliderMoved) forControlEvents:UIControlEventValueChanged];
    [self updateBitrateText];
    [self updateResolutionDisplayViewText];

#if !TARGET_OS_TV
    [self addTouchModSettings];
#endif
}

#if !TARGET_OS_TV
#pragma mark - Touch mod settings

// Touch mod: one tidy block at the end of the settings page. The values live
// in NSUserDefaults and are saved the moment they change.
- (void) addTouchModSettings {
    // Line up with the existing rows and continue below the last one
    CGFloat x = self.touchModeSelector.frame.origin.x;
    CGFloat width = self.touchModeSelector.frame.size.width;
    CGFloat y = 0;
    UILabel* sampleLabel = nil;
    for (UIView* view in self.scrollView.subviews) {
        if ([view isKindOfClass:[UILabel class]] || [view isKindOfClass:[UISegmentedControl class]] || [view isKindOfClass:[UISlider class]]) {
            y = MAX(y, CGRectGetMaxY(view.frame));
            if (sampleLabel == nil && [view isKindOfClass:[UILabel class]]) {
                sampleLabel = (UILabel*)view;
            }
        }
    }
    y += 28;

    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];

    y = [self addTouchModLabel:@"触控操作（ML Touch）" at:y x:x width:width like:sampleLabel tag:0];

    y = [self addTouchModLabel:@"连接时的操作方式" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* modeSelector = [[UISegmentedControl alloc] initWithItems:@[@"每次询问", @"按键·动作", @"按键·射击", @"多点触控", @"跟随上方"]];
    modeSelector.frame = CGRectMake(x, y, width, 29);
    modeSelector.apportionsSegmentWidthsByContent = YES;
    modeSelector.selectedSegmentIndex = MLDefaultModeToIndex([defaults integerForKey:ML_DEFAULT_MODE_KEY]);
    [modeSelector addTarget:self action:@selector(touchModDefaultModeChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:modeSelector];
    y = CGRectGetMaxY(modeSelector.frame) + 16;

    y = [self addTouchModSliderTitled:@"按键层：视角灵敏度" key:ML_SENSITIVITY_KEY value:MLKeySensitivity() min:0.5 max:6.0 tag:9101 at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSliderTitled:@"按键层：按键大小" key:ML_KEY_SCALE_KEY value:MLKeyScale() min:0.6 max:1.6 tag:9102 at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSliderTitled:@"按键层：按键不透明度" key:ML_KEY_ALPHA_KEY value:MLKeyAlpha() min:0.2 max:1.0 tag:9103 at:y x:x width:width like:sampleLabel];

    y = [self addTouchModLabel:@"按键层：空白处点击" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* tapSelector = [[UISegmentedControl alloc] initWithItems:@[@"触控板式", @"点哪里就点哪里"]];
    tapSelector.frame = CGRectMake(x, y, width, 29);
    tapSelector.selectedSegmentIndex = MLDirectTap() ? 1 : 0;
    [tapSelector addTarget:self action:@selector(touchModDirectTapChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:tapSelector];
    y = CGRectGetMaxY(tapSelector.frame) + 16;

    // A momentary selector works as two buttons and matches the rows above
    y = [self addTouchModLabel:@"按键层：编辑按键位置" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* editSelector = [[UISegmentedControl alloc] initWithItems:@[@"动作键位", @"射击键位"]];
    editSelector.frame = CGRectMake(x, y, width, 29);
    editSelector.momentary = YES;
    [editSelector addTarget:self action:@selector(touchModEditLayout:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:editSelector];
    y = CGRectGetMaxY(editSelector.frame) + 8;

    y = [self addTouchModLabel:@"按键层中五指同时点屏幕可呼出键盘" at:y x:x width:width like:sampleLabel tag:0];
    y += 12;

    y = [self addTouchModSwitchTitled:@"侧边栏（屏幕边上的小把手，向内滑出；长按把手可移动）" key:ML_EDGE_PANEL_KEY on:MLEdgePanelOn() at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSwitchTitled:@"自定义屏幕按键（在侧边栏里长按「自定义按键」编辑）" key:ML_CUSTOM_KEYS_KEY on:MLCustomKeysOn() at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSwitchTitled:@"橙色键盘把手（往里滑 = 打开 / 收起透明键盘）" key:ML_KB_HANDLE_KEY on:MLKbHandleOn() at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSliderTitled:@"把手：长度" key:ML_HANDLE_LEN_KEY value:MLHandleLen() min:30 max:160 tag:9104 at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSliderTitled:@"把手：厚度" key:ML_HANDLE_THICK_KEY value:MLHandleThick() min:3 max:14 tag:9105 at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSliderTitled:@"把手：不透明度" key:ML_HANDLE_ALPHA_KEY value:MLHandleAlpha() min:0.2 max:1.0 tag:9106 at:y x:x width:width like:sampleLabel];

    y = [self addTouchModLabel:@"串流分辨率" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* follow = [[UISegmentedControl alloc] initWithItems:@[@"自定义（按上面的设置）", @"跟随客户端", @"跟随电脑"]];
    follow.frame = CGRectMake(x, y, width, 29);
    follow.selectedSegmentIndex = MLResFollow();
    follow.accessibilityIdentifier = ML_RES_FOLLOW_KEY;
    [follow addTarget:self action:@selector(touchModIndexChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:follow];
    y = CGRectGetMaxY(follow.frame) + 16;

    y = [self addTouchModLabel:@"电脑屏幕（串流时，电脑要装助手）" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* pcScreen = [[UISegmentedControl alloc] initWithItems:@[@"关掉（默认）", @"同时显示"]];
    pcScreen.frame = CGRectMake(x, y, width, 29);
    pcScreen.selectedSegmentIndex = MLPcScreenOn() ? 1 : 0;
    pcScreen.accessibilityIdentifier = ML_PC_SCREEN_KEY;
    [pcScreen addTarget:self action:@selector(touchModIndexChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:pcScreen];
    y = CGRectGetMaxY(pcScreen.frame) + 16;

    y = [self addTouchModLabel:@"声音播放在（下次连接生效）" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* audioOut = [[UISegmentedControl alloc] initWithItems:@[@"客户端（默认）", @"电脑", @"两边同时"]];
    audioOut.frame = CGRectMake(x, y, width, 29);
    audioOut.selectedSegmentIndex = MLAudioOut([self.audioOnPCSelector selectedSegmentIndex] == 1);
    audioOut.accessibilityIdentifier = ML_AUDIO_OUT_KEY;
    [audioOut addTarget:self action:@selector(touchModIndexChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:audioOut];
    y = CGRectGetMaxY(audioOut.frame) + 16;

    y = [self addTouchModLabel:@"手柄在电脑上是（屏幕手柄、自定义手柄键、MFi 手柄）" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* pad = [[UISegmentedControl alloc] initWithItems:@[@"Xbox · XInput（默认）", @"PlayStation · DirectInput"]];
    pad.frame = CGRectMake(x, y, width, 29);
    pad.selectedSegmentIndex = MLPadTypePS() ? 1 : 0;
    pad.accessibilityIdentifier = ML_PAD_TYPE_KEY;
    [pad addTarget:self action:@selector(touchModIndexChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:pad];
    y = CGRectGetMaxY(pad.frame) + 16;

    y = [self addTouchModSwitchTitled:@"超低延迟模式（音游：不等屏幕刷新、不留缓冲，固定 60 FPS）" key:ML_ULTRA_LOW_KEY on:MLUltraLowLatency() at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSwitchTitled:@"性能显示（左上角；显示哪些项在侧边栏「性能显示」里选）" key:ML_PERF_ON_KEY on:MLPerfOn() at:y x:x width:width like:sampleLabel];

    y = [self addTouchModLabel:@"陀螺仪（侧边栏里点一下开关，长按调灵敏度）" at:y x:x width:width like:sampleLabel tag:0];
    UISegmentedControl* gyroMode = [[UISegmentedControl alloc] initWithItems:@[@"关", @"瞄准（转动 = 鼠标）", @"体感手柄（PS）"]];
    gyroMode.frame = CGRectMake(x, y, width, 29);
    gyroMode.selectedSegmentIndex = MLGyroMode();
    gyroMode.accessibilityIdentifier = ML_GYRO_MODE_KEY;
    [gyroMode addTarget:self action:@selector(touchModIndexChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:gyroMode];
    y = CGRectGetMaxY(gyroMode.frame) + 16;

    y = [self addTouchModSwitchTitled:@"外接键盘 / 手柄" key:ML_EXT_KEYBOARD_KEY on:MLExtKeyboardOn() at:y x:x width:width like:sampleLabel];
    y = [self addTouchModSwitchTitled:@"iOS 12 键盘直连（按下立刻发送，可以按住不放）" key:ML_FAST_KEYBOARD_KEY on:MLFastKeyboardOn() at:y x:x width:width like:sampleLabel];
    [self addTouchModLabel:@"键盘直连也适用于键盘模式的蓝牙手柄；MFi 手柄一直照常支持" at:y x:x width:width like:sampleLabel tag:0];
}

- (CGFloat) addTouchModSwitchTitled:(NSString*)title key:(NSString*)key on:(BOOL)on at:(CGFloat)y x:(CGFloat)x width:(CGFloat)width like:(UILabel*)sample {
    y = [self addTouchModLabel:title at:y x:x width:width like:sample tag:0];
    UISegmentedControl* selector = [[UISegmentedControl alloc] initWithItems:@[@"关", @"开"]];
    selector.frame = CGRectMake(x, y, width, 29);
    selector.selectedSegmentIndex = on ? 1 : 0;
    selector.accessibilityIdentifier = key;
    [selector addTarget:self action:@selector(touchModSwitchChanged:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:selector];
    return CGRectGetMaxY(selector.frame) + 16;
}

- (void) touchModIndexChanged:(UISegmentedControl*)selector {
    [[NSUserDefaults standardUserDefaults] setInteger:selector.selectedSegmentIndex forKey:selector.accessibilityIdentifier];
}

- (void) touchModSwitchChanged:(UISegmentedControl*)selector {
    [[NSUserDefaults standardUserDefaults] setBool:selector.selectedSegmentIndex == 1 forKey:selector.accessibilityIdentifier];
}

- (void) touchModDirectTapChanged:(UISegmentedControl*)selector {
    [[NSUserDefaults standardUserDefaults] setBool:selector.selectedSegmentIndex == 1 forKey:ML_DIRECT_TAP_KEY];
}

// The editor class lives in MLKeyOverlay.h, which only StreamView.m may import
// (it holds the implementations), so it is looked up by name here.
- (void) touchModEditLayout:(UISegmentedControl*)selector {
    NSInteger layout = selector.selectedSegmentIndex;
    Class editorClass = NSClassFromString(@"MLKeyLayoutEditorController");
    if (editorClass == Nil || layout < 0) {
        return;
    }
    UIViewController* editor = [[editorClass alloc] init];
    [editor setValue:@(layout) forKey:@"layout"];
    editor.modalPresentationStyle = UIModalPresentationFullScreen;

    // Present from the top-most controller so the editor covers the whole screen
    UIViewController* presenter = self.view.window.rootViewController != nil ? self.view.window.rootViewController : self;
    while (presenter.presentedViewController != nil) {
        presenter = presenter.presentedViewController;
    }
    [presenter presentViewController:editor animated:YES completion:nil];
}

- (CGFloat) addTouchModLabel:(NSString*)text at:(CGFloat)y x:(CGFloat)x width:(CGFloat)width like:(UILabel*)sample tag:(NSInteger)tag {
    UILabel* label = [[UILabel alloc] initWithFrame:CGRectMake(x, y, width, 21)];
    label.text = text;
    label.font = sample != nil ? sample.font : [UIFont systemFontOfSize:17];
    label.textColor = sample != nil ? sample.textColor : [UIColor whiteColor];
    label.tag = tag;
    [self.scrollView addSubview:label];
    return CGRectGetMaxY(label.frame) + 8;
}

- (NSString*) touchModTitle:(NSString*)title value:(float)value {
    // Handle length and thickness are sizes, not percentages
    if ([title hasPrefix:@"把手："] && ![title hasSuffix:@"不透明度"]) {
        return [NSString stringWithFormat:@"%@：%.0f", title, value];
    }
    return [NSString stringWithFormat:@"%@：%.0f%%", title, value * 100.0f];
}

- (CGFloat) addTouchModSliderTitled:(NSString*)title key:(NSString*)key value:(float)value min:(float)min max:(float)max tag:(NSInteger)tag at:(CGFloat)y x:(CGFloat)x width:(CGFloat)width like:(UILabel*)sample {
    // The label above each slider carries the current value as a percentage
    y =[self addTouchModLabel:[self touchModTitle:title value:value] at:y x:x width:width like:sample tag:tag + 100];
    UISlider* slider = [[UISlider alloc] initWithFrame:CGRectMake(x, y, width, 31)];
    slider.minimumValue = min;
    slider.maximumValue = max;
    slider.value = value;
    slider.tag = tag;
    slider.accessibilityIdentifier = key;
    slider.accessibilityLabel = title;
    [slider addTarget:self action:@selector(touchModSliderMoved:) forControlEvents:UIControlEventValueChanged];
    [self.scrollView addSubview:slider];
    return CGRectGetMaxY(slider.frame) + 16;
}

- (void) touchModSliderMoved:(UISlider*)slider {
    [[NSUserDefaults standardUserDefaults] setFloat:slider.value forKey:slider.accessibilityIdentifier];
    UILabel* label = (UILabel*)[self.scrollView viewWithTag:slider.tag + 100];
    if ([label isKindOfClass:[UILabel class]]) {
        label.text = [self touchModTitle:slider.accessibilityLabel value:slider.value];
    }
}

- (void) touchModDefaultModeChanged:(UISegmentedControl*)selector {
    [[NSUserDefaults standardUserDefaults] setInteger:MLIndexToDefaultMode(selector.selectedSegmentIndex) forKey:ML_DEFAULT_MODE_KEY];
}
#endif

- (void) touchModeChanged {
    // Disable on-screen controls in absolute touch mode
    [self.onscreenControlSelector setEnabled:[self.touchModeSelector selectedSegmentIndex] == 0];
}

- (void) updateBitrate {
    NSInteger fps = [self getChosenFrameRate];
    NSInteger width = [self getChosenStreamWidth];
    NSInteger height = [self getChosenStreamHeight];
    NSInteger defaultBitrate;
    
    // This logic is shamelessly stolen from Moonlight Qt:
    // https://github.com/moonlight-stream/moonlight-qt/blob/master/app/settings/streamingpreferences.cpp
    
    // Don't scale bitrate linearly beyond 60 FPS. It's definitely not a linear
    // bitrate increase for frame rate once we get to values that high.
    float frameRateFactor = (fps <= 60 ? fps : (sqrtf(fps / 60.f) * 60.f)) / 30.f;

    // TODO: Collect some empirical data to see if these defaults make sense.
    // We're just using the values that the Shield used, as we have for years.
    struct {
        NSInteger pixels;
        int factor;
    } resTable[] = {
        { 640 * 360, 1 },
        { 854 * 480, 2 },
        { 1280 * 720, 5 },
        { 1920 * 1080, 10 },
        { 2560 * 1440, 20 },
        { 3840 * 2160, 40 },
        { -1, -1 }
    };

    // Calculate the resolution factor by linear interpolation of the resolution table
    float resolutionFactor;
    NSInteger pixels = width * height;
    for (int i = 0;; i++) {
        if (pixels == resTable[i].pixels) {
            // We can bail immediately for exact matches
            resolutionFactor = resTable[i].factor;
            break;
        }
        else if (pixels < resTable[i].pixels) {
            if (i == 0) {
                // Never go below the lowest resolution entry
                resolutionFactor = resTable[i].factor;
            }
            else {
                // Interpolate between the entry greater than the chosen resolution (i) and the entry less than the chosen resolution (i-1)
                resolutionFactor = ((float)(pixels - resTable[i-1].pixels) / (resTable[i].pixels - resTable[i-1].pixels)) * (resTable[i].factor - resTable[i-1].factor) + resTable[i-1].factor;
            }
            break;
        }
        else if (resTable[i].pixels == -1) {
            // Never go above the highest resolution entry
            resolutionFactor = resTable[i-1].factor;
            break;
        }
    }

    defaultBitrate = round(resolutionFactor * frameRateFactor) * 1000;
    _bitrate = MIN(defaultBitrate, 100000);
    [self.bitrateSlider setValue:[self getSliderValueForBitrate:_bitrate] animated:YES];
    
    [self updateBitrateText];
}

- (void) newResolutionChosen {
    BOOL lastSegmentSelected = [self.resolutionSelector selectedSegmentIndex] + 1 == [self.resolutionSelector numberOfSegments];
    if (lastSegmentSelected) {
        [self promptCustomResolutionDialog];
    }
    else {
        [self updateBitrate];
        [self updateResolutionDisplayViewText];
        _lastSelectedResolutionIndex = [self.resolutionSelector selectedSegmentIndex];
    }
}

- (void) promptCustomResolutionDialog {
    UIAlertController *alertController = [UIAlertController alertControllerWithTitle:@"Enter Custom Resolution" message:nil preferredStyle:UIAlertControllerStyleAlert];

    [alertController addTextFieldWithConfigurationHandler:^(UITextField *textField) {
        textField.placeholder = @"Video Width";
        textField.clearButtonMode = UITextFieldViewModeAlways;
        textField.borderStyle = UITextBorderStyleRoundedRect;
        textField.keyboardType = UIKeyboardTypeNumberPad;
        
        if (resolutionTable[RESOLUTION_TABLE_CUSTOM_INDEX].width == 0) {
            textField.text = @"";
        }
        else {
            textField.text = [NSString stringWithFormat:@"%d", (int) resolutionTable[RESOLUTION_TABLE_CUSTOM_INDEX].width];
        }
    }];

    [alertController addTextFieldWithConfigurationHandler:^(UITextField *textField) {
        textField.placeholder = @"Video Height";
        textField.clearButtonMode = UITextFieldViewModeAlways;
        textField.borderStyle = UITextBorderStyleRoundedRect;
        textField.keyboardType = UIKeyboardTypeNumberPad;
        
        if (resolutionTable[RESOLUTION_TABLE_CUSTOM_INDEX].height == 0) {
            textField.text = @"";
        }
        else {
            textField.text = [NSString stringWithFormat:@"%d", (int) resolutionTable[RESOLUTION_TABLE_CUSTOM_INDEX].height];
        }
    }];

    [alertController addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        NSArray * textfields = alertController.textFields;
        UITextField *widthField = textfields[0];
        UITextField *heightField = textfields[1];
        
        long width = [widthField.text integerValue];
        long height = [heightField.text integerValue];
        if (width <= 0 || height <= 0) {
            // Restore the previous selection
            [self.resolutionSelector setSelectedSegmentIndex:self->_lastSelectedResolutionIndex];
            return;
        }
        
        // H.264 maximum
        int maxResolutionDimension = 4096;
        if (@available(iOS 11.0, tvOS 11.0, *)) {
            if (VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC)) {
                // HEVC maximum
                maxResolutionDimension = 8192;
            }
        }
        
        // Cap to maximum valid dimensions
        width = MIN(width, maxResolutionDimension);
        height = MIN(height, maxResolutionDimension);
        
        // Cap to minimum valid dimensions
        width = MAX(width, 256);
        height = MAX(height, 256);

        resolutionTable[RESOLUTION_TABLE_CUSTOM_INDEX] = CGSizeMake(width, height);
        [self updateBitrate];
        [self updateResolutionDisplayViewText];
        self->_lastSelectedResolutionIndex = [self.resolutionSelector selectedSegmentIndex];
        
        UIAlertController *alertController = [UIAlertController alertControllerWithTitle:@"Custom Resolution Selected" message: @"Custom resolutions are not officially supported by GeForce Experience, so it will not set your host display resolution. You will need to set it manually while in game.\n\nResolutions that are not supported by your client or host PC may cause streaming errors." preferredStyle:UIAlertControllerStyleAlert];
        [alertController addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:alertController animated:YES completion:nil];
    }]];

    [alertController addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction *action) {
        // Restore the previous selection
        [self.resolutionSelector setSelectedSegmentIndex:self->_lastSelectedResolutionIndex];
    }]];

    [self presentViewController:alertController animated:YES completion:nil];
}

- (void)resolutionDisplayViewTapped:(UITapGestureRecognizer *)sender {
    NSURL *url = [NSURL URLWithString:@"https://moonlight-stream.org/custom-resolution"];
    if ([[UIApplication sharedApplication] canOpenURL:url]) {
        [[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
    }
}

- (void) updateResolutionDisplayViewText {
    NSInteger width = [self getChosenStreamWidth];
    NSInteger height = [self getChosenStreamHeight];
    CGFloat viewFrameWidth = self.resolutionDisplayView.frame.size.width;
    CGFloat viewFrameHeight = self.resolutionDisplayView.frame.size.height;
    CGFloat padding = 10;
    CGFloat fontSize = [UIFont smallSystemFontSize];
    
    for (UIView *subview in self.resolutionDisplayView.subviews) {
        [subview removeFromSuperview];
    }
    UILabel *label1 = [[UILabel alloc] init];
    label1.text = @"Set PC/Game resolution: ";
    label1.font = [UIFont systemFontOfSize:fontSize];
    [label1 sizeToFit];
    label1.frame = CGRectMake(padding, (viewFrameHeight - label1.frame.size.height) / 2, label1.frame.size.width, label1.frame.size.height);

    UILabel *label2 = [[UILabel alloc] init];
    label2.text = [NSString stringWithFormat:@"%ld x %ld", (long)width, (long)height];
    [label2 sizeToFit];
    label2.frame = CGRectMake(viewFrameWidth - label2.frame.size.width - padding, (viewFrameHeight - label2.frame.size.height) / 2, label2.frame.size.width, label2.frame.size.height);

    [self.resolutionDisplayView addSubview:label1];
    [self.resolutionDisplayView addSubview:label2];
}

- (void) bitrateSliderMoved {
    assert(self.bitrateSlider.value < (sizeof(bitrateTable) / sizeof(*bitrateTable)));
    _bitrate = bitrateTable[(int)self.bitrateSlider.value];
    [self updateBitrateText];
}

- (void) updateBitrateText {
    // Display bitrate in Mbps
    [self.bitrateLabel setText:[NSString stringWithFormat:bitrateFormat, _bitrate / 1000.]];
}

- (NSInteger) getChosenFrameRate {
    switch ([self.framerateSelector selectedSegmentIndex]) {
        case 0:
            return 30;
        case 1:
            return 60;
        case 2:
            return 120;
        default:
            abort();
    }
}

- (uint32_t) getChosenCodecPreference {
    // Auto is always the last segment
    if (self.codecSelector.selectedSegmentIndex == self.codecSelector.numberOfSegments - 1) {
        return CODEC_PREF_AUTO;
    }
    else {
        switch (self.codecSelector.selectedSegmentIndex) {
            case 0:
                return CODEC_PREF_H264;
                
            case 1:
                return CODEC_PREF_HEVC;
                
            case 2:
                return CODEC_PREF_AV1;
                
            default:
                abort();
        }
    }
}

- (NSInteger) getChosenStreamHeight {
    // because the 4k resolution can be removed
    BOOL lastSegmentSelected = [self.resolutionSelector selectedSegmentIndex] + 1 == [self.resolutionSelector numberOfSegments];
    if (lastSegmentSelected) {
        return resolutionTable[RESOLUTION_TABLE_CUSTOM_INDEX].height;
    }

    return resolutionTable[[self.resolutionSelector selectedSegmentIndex]].height;
}

- (NSInteger) getChosenStreamWidth {
    // because the 4k resolution can be removed
    BOOL lastSegmentSelected = [self.resolutionSelector selectedSegmentIndex] + 1 == [self.resolutionSelector numberOfSegments];
    if (lastSegmentSelected) {
        return resolutionTable[RESOLUTION_TABLE_CUSTOM_INDEX].width;
    }

    return resolutionTable[[self.resolutionSelector selectedSegmentIndex]].width;
}

- (void) saveSettings {
    DataManager* dataMan = [[DataManager alloc] init];
    NSInteger framerate = [self getChosenFrameRate];
    NSInteger height = [self getChosenStreamHeight];
    NSInteger width = [self getChosenStreamWidth];
    NSInteger onscreenControls = [self.onscreenControlSelector selectedSegmentIndex];
    BOOL optimizeGames = [self.optimizeSettingsSelector selectedSegmentIndex] == 1;
    BOOL multiController = [self.multiControllerSelector selectedSegmentIndex] == 1;
    BOOL swapABXYButtons = [self.swapABXYButtonsSelector selectedSegmentIndex] == 1;
    BOOL audioOnPC = [self.audioOnPCSelector selectedSegmentIndex] == 1;
    uint32_t preferredCodec = [self getChosenCodecPreference];
    BOOL btMouseSupport = [self.btMouseSelector selectedSegmentIndex] == 1;
    BOOL useFramePacing = [self.framePacingSelector selectedSegmentIndex] == 1;
    BOOL absoluteTouchMode = [self.touchModeSelector selectedSegmentIndex] == 1;
    BOOL statsOverlay = [self.statsOverlaySelector selectedSegmentIndex] == 1;
    BOOL enableHdr = [self.hdrSelector selectedSegmentIndex] == 1;
    [dataMan saveSettingsWithBitrate:_bitrate
                           framerate:framerate
                              height:height
                               width:width
                         audioConfig:2 // Stereo
                    onscreenControls:onscreenControls
                       optimizeGames:optimizeGames
                     multiController:multiController
                     swapABXYButtons:swapABXYButtons
                           audioOnPC:audioOnPC
                      preferredCodec:preferredCodec
                      useFramePacing:useFramePacing
                           enableHdr:enableHdr
                      btMouseSupport:btMouseSupport
                   absoluteTouchMode:absoluteTouchMode
                        statsOverlay:statsOverlay];
}

- (void)didReceiveMemoryWarning {
    [super didReceiveMemoryWarning];
    // Dispose of any resources that can be recreated.
}


#pragma mark - Navigation

- (void)prepareForSegue:(UIStoryboardSegue *)segue sender:(id)sender {
}


@end
