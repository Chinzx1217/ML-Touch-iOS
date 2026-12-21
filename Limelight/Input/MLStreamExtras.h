//
//  MLStreamExtras.h
//  Moonlight (touch mod)
//
//  Things that work in every control mode during a stream:
//   - a small handle on the screen edge. Swipe it inwards and a side bar slides
//     out (a tap does nothing, so it can't open by accident). Long-press the
//     handle to move it up/down or over to the other edge.
//   - the side bar: latency, keyboard (long press = see-through keyboard),
//     Windows key, Alt+Tab that can be tapped again and again, more shortcuts
//     behind one button, own on-screen keys, picture settings that apply with a
//     quick reconnect, gamepad type, and ending the stream
//   - own on-screen keys (off by default): keyboard keys, mouse buttons or
//     gamepad buttons, added and moved wherever wanted
//   - the row above the system keyboard can be edited
//   - a direct path for hardware keyboards on iOS 12 (off by default)
//
//  Like MLKeyOverlay.h, everything lives in this header and only StreamView.m
//  imports it, so the Xcode project needs no new file.
//

#import <UIKit/UIKit.h>
#import <GameController/GameController.h>
#import <objc/runtime.h>
#import <objc/message.h>
#import <CoreMotion/CoreMotion.h>
#include <mach/mach.h>
#include <Limelight.h>
#import "TemporarySettings.h"
#import "Connection.h"

#pragma mark - Sending

// Mouse buttons share the key code space with negative numbers (as in MLKeyOverlay.h)
#define MLX_MOUSE_LEFT   (-1)
#define MLX_MOUSE_RIGHT  (-2)
#define MLX_MOUSE_MIDDLE (-3)

// Gamepad triggers are not button flags; give them codes outside the flag range
#define MLX_PAD_LT 0x10000
#define MLX_PAD_RT 0x20000

#define MLX_TYPE_KEY 0
#define MLX_TYPE_PAD 1

static inline char MLXModifierFor(NSInteger vk) {
    switch (vk) {
        case 0xA0: case 0xA1: case 0x10: return MODIFIER_SHIFT;
        case 0xA2: case 0xA3: case 0x11: return MODIFIER_CTRL;
        case 0xA4: case 0xA5: case 0x12: return MODIFIER_ALT;
        case 0x5B: case 0x5C: return MODIFIER_META;
        default: return 0;
    }
}

static inline void MLXSendKey(NSInteger code, BOOL down, char modifiers) {
    if (code > 0) {
        LiSendKeyboardEvent((short)(0x8000 | code), down ? KEY_ACTION_DOWN : KEY_ACTION_UP, modifiers);
    }
    else if (code == MLX_MOUSE_LEFT) {
        LiSendMouseButtonEvent(down ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, BUTTON_LEFT);
    }
    else if (code == MLX_MOUSE_RIGHT) {
        LiSendMouseButtonEvent(down ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
    }
    else if (code == MLX_MOUSE_MIDDLE) {
        LiSendMouseButtonEvent(down ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, BUTTON_MIDDLE);
    }
}

// Press the keys in order, hold briefly, let go in reverse order: a shortcut
// such as Alt+F4 arrives on the PC exactly like it is typed.
static inline void MLXSendCombo(NSArray<NSNumber*>* keys) {
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_HIGH, 0), ^{
        char modifiers = 0;
        for (NSNumber* key in keys) {
            modifiers |= MLXModifierFor([key integerValue]);
            MLXSendKey([key integerValue], YES, modifiers);
            usleep(15 * 1000);
        }
        usleep(40 * 1000);
        for (NSNumber* key in [keys reverseObjectEnumerator]) {
            modifiers &= ~MLXModifierFor([key integerValue]);
            MLXSendKey([key integerValue], NO, modifiers);
            usleep(15 * 1000);
        }
    });
}

// The PC's own screen on or off. Only the ML Touch helper on the PC listens for
// these; other PCs ignore them. (Sunshine keeps Ctrl+Alt+Shift+F1..F13 for itself.)
static inline void MLXSendPcScreen(BOOL on) {
    NSNumber* key = !on ? @0x7D                    // F14: only this device
                  : MLResFollow() == 2 ? @0x7E     // F15: both, the PC's resolution
                                       : @0x7F;    // F16: both, this stream's resolution
    MLXSendCombo(@[@0xA2, @0xA4, @0xA0, key]);
}

// Every key the pickers offer: name and Windows key code
static NSArray<NSArray*>* MLXKeyboardKeyList(void) {
    NSMutableArray* list = [[NSMutableArray alloc] init];
    [list addObjectsFromArray:@[@[@"Esc", @0x1B], @[@"Tab", @0x09], @[@"Enter", @0x0D], @[@"空格", @0x20],
                                @[@"⌫", @0x08], @[@"Del", @0x2E], @[@"Shift", @0xA0], @[@"Ctrl", @0xA2],
                                @[@"Alt", @0xA4], @[@"Win", @0x5B], @[@"↑", @0x26], @[@"↓", @0x28],
                                @[@"←", @0x25], @[@"→", @0x27], @[@"Home", @0x24], @[@"End", @0x23],
                                @[@"PgUp", @0x21], @[@"PgDn", @0x22], @[@"Ins", @0x2D], @[@"PrtSc", @0x2C],
                                @[@"Caps", @0x14], @[@"`", @0xC0], @[@"-", @0xBD], @[@"=", @0xBB]]];
    for (unichar c = 'A'; c <= 'Z'; c++) {
        [list addObject:@[[NSString stringWithCharacters:&c length:1], @(c)]];
    }
    for (unichar c = '0'; c <= '9'; c++) {
        [list addObject:@[[NSString stringWithCharacters:&c length:1], @(c)]];
    }
    for (int f = 1; f <= 12; f++) {
        [list addObject:@[[NSString stringWithFormat:@"F%d", f], @(0x6F + f)]];
    }
    return list;
}

#pragma mark - Look

static inline UIColor* MLXAccent(void) { return [UIColor colorWithRed:0.20 green:0.62 blue:1.00 alpha:1.0]; }
static inline UIColor* MLXTileColor(void) { return [UIColor colorWithWhite:1.0 alpha:0.10]; }

#pragma mark - On-screen gamepad buttons

// The buttons of the own on-screen keys are one extra gamepad on the PC. It takes
// player 1 when no real pad is connected, otherwise the next free player.
static int mlxPadFlags;
static unsigned char mlxPadLT, mlxPadRT;
static BOOL mlxPadArrived;

static inline void MLXSendPadState(void) {
    int physical = 0;
    for (GCController* controller in [GCController controllers]) {
        if (controller.extendedGamepad != nil) {
            physical++;
        }
    }
    short number = (short)MIN(physical, 3);
    short mask = (short)((1 << number) | ((1 << MIN(physical, 4)) - 1));
    if (!mlxPadArrived) {
        // Tell the PC which kind of pad this is (Xbox or PlayStation). With gyro
        // set to gamepad motion it is always a PlayStation pad with motion sensors
        // (the PC only passes motion on for PlayStation pads).
        BOOL motion = MLGyroMode() == 2;
        // (fails while the connection is still starting; then it is tried again next time)
        if (LiSendControllerArrivalEvent((uint8_t)number, (uint16_t)mask, (MLPadTypePS() || motion) ? LI_CTYPE_PS : LI_CTYPE_XBOX,
                                         A_FLAG | B_FLAG | X_FLAG | Y_FLAG | UP_FLAG | DOWN_FLAG | LEFT_FLAG | RIGHT_FLAG |
                                         LB_FLAG | RB_FLAG | PLAY_FLAG | BACK_FLAG | LS_CLK_FLAG | RS_CLK_FLAG | SPECIAL_FLAG,
                                         LI_CCAP_ANALOG_TRIGGERS | (motion ? (LI_CCAP_GYRO | LI_CCAP_ACCEL) : 0)) == 0) {
            mlxPadArrived = YES;
        }
    }
    LiSendMultiControllerEvent(number, mask, mlxPadFlags, mlxPadLT, mlxPadRT, 0, 0, 0, 0);
}

static inline void MLXSendPad(NSInteger code, BOOL down) {
    if (code == MLX_PAD_LT) {
        mlxPadLT = down ? 0xFF : 0;
    }
    else if (code == MLX_PAD_RT) {
        mlxPadRT = down ? 0xFF : 0;
    }
    else if (down) {
        mlxPadFlags |= (int)code;
    }
    else {
        mlxPadFlags &= ~(int)code;
    }
    MLXSendPadState();
}

#pragma mark - Hardware keyboard, direct path for iOS 12

// iOS 12 hands hardware keys to apps only as UIKeyCommand callbacks: a key
// "press" arrives late, can't be held, and a key-up is faked 50 ms later.
// UIKit itself sees every press and release first in -[UIApplication
// handleKeyUIEvent:] (iOS 7-13; RetroArch uses the same entry). With the
// switch on, that entry is wrapped during a stream: the USB HID usage of each
// press/release is turned into a Windows key and sent at once, and UIKit does
// not also handle it (no double keys).

static BOOL mlxHWLive;                     // a stream is on screen and the switch is on
static BOOL mlxHWInstalled;
static IMP mlxHWOriginal;
static NSMutableSet<NSNumber*>* mlxHWHeld; // Windows keys currently held on the PC

static inline NSInteger MLXHidToVK(long long usage) {
    if (usage >= 0x04 && usage <= 0x1D) return 0x41 + (usage - 0x04);        // A-Z
    if (usage >= 0x1E && usage <= 0x26) return 0x31 + (usage - 0x1E);        // 1-9
    if (usage >= 0x3A && usage <= 0x45) return 0x70 + (usage - 0x3A);        // F1-F12
    if (usage >= 0x59 && usage <= 0x61) return 0x61 + (usage - 0x59);        // keypad 1-9
    if (usage >= 0x68 && usage <= 0x73) return 0x7C + (usage - 0x68);        // F13-F24
    switch (usage) {
        case 0x27: return 0x30;  // 0
        case 0x28: return 0x0D;  // Enter
        case 0x29: return 0x1B;  // Esc
        case 0x2A: return 0x08;  // Backspace
        case 0x2B: return 0x09;  // Tab
        case 0x2C: return 0x20;  // Space
        case 0x2D: return 0xBD;  // -
        case 0x2E: return 0xBB;  // =
        case 0x2F: return 0xDB;  // [
        case 0x30: return 0xDD;  // ]
        case 0x31: return 0xDC;  // backslash
        case 0x32: return 0xDC;  // non-US #
        case 0x33: return 0xBA;  // ;
        case 0x34: return 0xDE;  // '
        case 0x35: return 0xC0;  // `
        case 0x36: return 0xBC;  // ,
        case 0x37: return 0xBE;  // .
        case 0x38: return 0xBF;  // /
        case 0x39: return 0x14;  // Caps Lock
        case 0x46: return 0x2C;  // Print Screen
        case 0x47: return 0x91;  // Scroll Lock
        case 0x48: return 0x13;  // Pause
        case 0x49: return 0x2D;  // Insert
        case 0x4A: return 0x24;  // Home
        case 0x4B: return 0x21;  // Page Up
        case 0x4C: return 0x2E;  // Delete
        case 0x4D: return 0x23;  // End
        case 0x4E: return 0x22;  // Page Down
        case 0x4F: return 0x27;  // Right
        case 0x50: return 0x25;  // Left
        case 0x51: return 0x28;  // Down
        case 0x52: return 0x26;  // Up
        case 0x53: return 0x90;  // Num Lock
        case 0x54: return 0x6F;  // keypad /
        case 0x55: return 0x6A;  // keypad *
        case 0x56: return 0x6D;  // keypad -
        case 0x57: return 0x6B;  // keypad +
        case 0x58: return 0x0D;  // keypad Enter
        case 0x62: return 0x60;  // keypad 0
        case 0x63: return 0x6E;  // keypad .
        case 0x64: return 0xE2;  // non-US backslash
        case 0x65: return 0x5D;  // Menu
        case 0xE0: return 0xA2;  // left Ctrl
        case 0xE1: return 0xA0;  // left Shift
        case 0xE2: return 0xA4;  // left Alt (Option)
        case 0xE3: return 0x5B;  // left Windows (Command)
        case 0xE4: return 0xA3;  // right Ctrl
        case 0xE5: return 0xA1;  // right Shift
        case 0xE6: return 0xA5;  // right Alt
        case 0xE7: return 0x5C;  // right Windows
        default: return 0;
    }
}

static inline char MLXHeldModifiers(void) {
    char modifiers = 0;
    for (NSNumber* key in mlxHWHeld) {
        modifiers |= MLXModifierFor([key integerValue]);
    }
    return modifiers;
}

// YES = the event was a hardware key and has been sent to the PC
static BOOL MLXHandleHardwareKey(UIEvent* event) {
    SEL codeSel = NSSelectorFromString(@"_keyCode");
    SEL downSel = NSSelectorFromString(@"_isKeyDown");
    if (![event respondsToSelector:codeSel] || ![event respondsToSelector:downSel]) {
        return NO;
    }
    long long usage = ((long long (*)(id, SEL))objc_msgSend)(event, codeSel);
    BOOL down = ((BOOL (*)(id, SEL))objc_msgSend)(event, downSel);
    NSInteger vk = MLXHidToVK(usage);
    if (vk == 0) {
        // Unknown key: let UIKit have it as before
        return NO;
    }
    NSNumber* key = @(vk);
    if (down) {
        if ([mlxHWHeld containsObject:key]) {
            // iOS repeats held keys; the PC repeats them by itself
            return YES;
        }
        [mlxHWHeld addObject:key];
        MLXSendKey(vk, YES, MLXHeldModifiers());
    }
    else {
        [mlxHWHeld removeObject:key];
        MLXSendKey(vk, NO, MLXHeldModifiers());
    }
    return YES;
}

static void MLXHandleKeyUIEvent(id app, SEL cmd, UIEvent* event) {
    if (mlxHWLive && MLXHandleHardwareKey(event)) {
        return;
    }
    ((void (*)(id, SEL, UIEvent*))mlxHWOriginal)(app, cmd, event);
}

// Wrap the entry once per app run. NO when this iOS has no such entry.
static BOOL MLXInstallHardwareKeys(void) {
    if (mlxHWInstalled) {
        return YES;
    }
    Method method = class_getInstanceMethod([UIApplication class], NSSelectorFromString(@"handleKeyUIEvent:"));
    if (method == NULL) {
        method = class_getInstanceMethod([UIApplication class], NSSelectorFromString(@"_handleKeyUIEvent:"));
    }
    if (method == NULL) {
        return NO;
    }
    mlxHWHeld = [[NSMutableSet alloc] init];
    mlxHWOriginal = method_setImplementation(method, (IMP)MLXHandleKeyUIEvent);
    mlxHWInstalled = YES;
    return YES;
}

static void MLXSetHardwareKeysLive(BOOL live) {
    if (!live && mlxHWLive) {
        // Nothing may stay held on the PC once the stream is gone
        for (NSNumber* key in [mlxHWHeld copy]) {
            MLXSendKey([key integerValue], NO, 0);
        }
        [mlxHWHeld removeAllObjects];
    }
    mlxHWLive = live && mlxHWInstalled;
}

// StreamView asks this before offering UIKeyCommands: with the direct path
// running they would only duplicate keys.
static inline BOOL MLXHardwareKeysCapturing(void) {
    return mlxHWLive;
}

#pragma mark - Button

@interface MLXButton : UIButton
@property (nonatomic, copy) void (^tapped)(void);
@property (nonatomic, copy) void (^longPressed)(void);
@property (nonatomic) BOOL chosen;     // chips: the selected choice
@property (nonatomic) CGSize touchMargin; // small buttons: also take touches this far outside
@end

@implementation MLXButton {
    BOOL _longFired;
}

+ (MLXButton*)buttonTitled:(NSString*)title tapped:(void (^)(void))tapped {
    MLXButton* button = [MLXButton buttonWithType:UIButtonTypeCustom];
    [button setTitle:title forState:UIControlStateNormal];
    [button setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
    [button setTitleColor:[UIColor colorWithWhite:1.0 alpha:0.5] forState:UIControlStateHighlighted];
    button.titleLabel.font = [UIFont boldSystemFontOfSize:15];
    button.titleLabel.adjustsFontSizeToFitWidth = YES;
    button.titleLabel.minimumScaleFactor = 0.55;
    button.titleLabel.numberOfLines = 2;
    button.titleLabel.textAlignment = NSTextAlignmentCenter;
    button.backgroundColor = MLXTileColor();
    button.layer.cornerRadius = 12;
    button.tapped = tapped;
    [button addTarget:button action:@selector(fire) forControlEvents:UIControlEventTouchUpInside];
    [button addTarget:button action:@selector(startPress) forControlEvents:UIControlEventTouchDown];
    return button;
}

- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent*)event {
    return CGRectContainsPoint(CGRectInset(self.bounds, -_touchMargin.width, -_touchMargin.height), point);
}

- (void)startPress {
    _longFired = NO;
    if (self.longPressed != nil) {
        [self performSelector:@selector(fireLong) withObject:nil afterDelay:0.5];
    }
}

- (void)fireLong {
    if (self.isTracking && self.longPressed != nil) {
        _longFired = YES;
        self.longPressed();
    }
}

- (void)fire {
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(fireLong) object:nil];
    if (_longFired) {
        return;
    }
    if (self.tapped != nil) {
        self.tapped();
    }
}

- (void)setChosen:(BOOL)chosen {
    _chosen = chosen;
    self.backgroundColor = chosen ? MLXAccent() : MLXTileColor();
}

@end

#pragma mark - Key picker (shared)

// A sheet over the screen with a grid of keys. multi = several can be on/off
// (for the keyboard row), otherwise the first tap picks one and closes.
static void MLXShowKeyPicker(UIView* host, NSString* title, NSArray<NSArray*>* items, NSSet<NSNumber*>* chosen,
                             BOOL multi, void (^picked)(NSString* name, NSInteger code, BOOL on), void (^closed)(void)) {
    UIView* shade = [[UIView alloc] initWithFrame:host.bounds];
    shade.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    shade.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.55];
    shade.layer.zPosition = 3000;

    CGFloat boxW = MIN(host.bounds.size.width - 30, 680);
    CGFloat boxH = MIN(host.bounds.size.height - 50, 480);
    UIView* box = [[UIView alloc] initWithFrame:CGRectMake((host.bounds.size.width - boxW) / 2, (host.bounds.size.height - boxH) / 2, boxW, boxH)];
    box.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin | UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleBottomMargin;
    box.backgroundColor = [UIColor colorWithRed:0.07 green:0.08 blue:0.11 alpha:0.97];
    box.layer.cornerRadius = 18;
    [shade addSubview:box];

    UILabel* label = [[UILabel alloc] initWithFrame:CGRectMake(18, 12, boxW - 140, 34)];
    label.text = title;
    label.textColor = [UIColor whiteColor];
    label.font = [UIFont boldSystemFontOfSize:17];
    [box addSubview:label];

    __weak UIView* weakShade = shade;
    MLXButton* done = [MLXButton buttonTitled:multi ? @"完成" : @"取消" tapped:^{
        [weakShade removeFromSuperview];
        if (closed != nil) {
            closed();
        }
    }];
    done.frame = CGRectMake(boxW - 108, 12, 90, 34);
    done.backgroundColor = multi ? MLXAccent() : MLXTileColor();
    [box addSubview:done];

    UIScrollView* scroll = [[UIScrollView alloc] initWithFrame:CGRectMake(14, 58, boxW - 28, boxH - 70)];
    [box addSubview:scroll];
    CGFloat cell = 72, gap = 8;
    NSInteger perRow = MAX(1, (NSInteger)((scroll.bounds.size.width + gap) / (cell + gap)));
    for (NSUInteger i = 0; i < items.count; i++) {
        NSString* name = items[i][0];
        NSInteger code = [items[i][1] integerValue];
        MLXButton* button = [MLXButton buttonTitled:name tapped:nil];
        __weak MLXButton* weakButton = button;
        button.tapped = ^{
            if (multi) {
                weakButton.chosen = !weakButton.chosen;
                picked(name, code, weakButton.chosen);
            }
            else {
                picked(name, code, YES);
                [weakShade removeFromSuperview];
                if (closed != nil) {
                    closed();
                }
            }
        };
        button.chosen = [chosen containsObject:@(code)];
        button.frame = CGRectMake((i % perRow) * (cell + gap), (i / perRow) * (46 + gap), cell, 46);
        [scroll addSubview:button];
    }
    NSInteger rows = (items.count + perRow - 1) / perRow;
    scroll.contentSize = CGSizeMake(scroll.bounds.size.width, rows * (46 + gap));
    [host addSubview:shade];
}

#pragma mark - Own on-screen keys

@interface MLXCustomKey : UILabel
@property (nonatomic) NSInteger type;   // MLX_TYPE_KEY or MLX_TYPE_PAD
@property (nonatomic) NSInteger code;   // Windows key / mouse code, or pad flag
@property (nonatomic) CGFloat nx, ny;   // centre, fraction of the screen
@property (nonatomic) CGFloat size;     // diameter in points
@property (nonatomic) BOOL held;
@property (nonatomic, weak) UITouch* finger;
@property (nonatomic) CGPoint grab;     // editing: finger offset from the centre
@end

@implementation MLXCustomKey
@end

@interface MLXCustomKeysView : UIView
@property (nonatomic) BOOL editing;
@property (nonatomic, copy) void (^editingChanged)(BOOL editing);
- (void)addKeyType:(NSInteger)type code:(NSInteger)code title:(NSString*)title;
- (void)releaseAll;
@end

static NSString* const MLXCustomKeysStore = @"mlCustomKeys";

@implementation MLXCustomKeysView {
    NSMutableArray<MLXCustomKey*>* _keys;
    MLXCustomKey* _selected;
    UIView* _bar;
    UILabel* _hint;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [UIColor clearColor];
        self.multipleTouchEnabled = YES;
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        _keys = [[NSMutableArray alloc] init];
        [self load];
    }
    return self;
}

// Only the keys themselves take fingers; everything else goes on to the game.
// While editing, the whole screen belongs to the editor.
- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    if (self.hidden || self.alpha < 0.01) {
        return nil;
    }
    UIView* hit = [super hitTest:point withEvent:event];
    if (_editing) {
        return hit != nil ? hit : self;
    }
    return hit == self ? nil : hit;
}

- (void)load {
    NSArray* saved = [[NSUserDefaults standardUserDefaults] arrayForKey:MLXCustomKeysStore];
    for (NSDictionary* item in saved) {
        if (![item isKindOfClass:[NSDictionary class]]) {
            continue;
        }
        MLXCustomKey* key = [self makeKeyType:[item[@"t"] integerValue] code:[item[@"c"] integerValue] title:item[@"n"]];
        key.nx = [item[@"x"] doubleValue];
        key.ny = [item[@"y"] doubleValue];
        key.size = MAX(40, MIN(140, [item[@"s"] doubleValue]));
    }
    [self setNeedsLayout];
}

- (void)save {
    NSMutableArray* items = [[NSMutableArray alloc] init];
    for (MLXCustomKey* key in _keys) {
        [items addObject:@{ @"t": @(key.type), @"c": @(key.code), @"n": key.text ?: @"",
                            @"x": @(key.nx), @"y": @(key.ny), @"s": @(key.size) }];
    }
    [[NSUserDefaults standardUserDefaults] setObject:items forKey:MLXCustomKeysStore];
}

- (MLXCustomKey*)makeKeyType:(NSInteger)type code:(NSInteger)code title:(NSString*)title {
    MLXCustomKey* key = [[MLXCustomKey alloc] initWithFrame:CGRectZero];
    key.type = type;
    key.code = code;
    key.text = title;
    key.size = 64;
    key.nx = 0.5;
    key.ny = 0.5;
    key.textAlignment = NSTextAlignmentCenter;
    key.textColor = [UIColor whiteColor];
    key.adjustsFontSizeToFitWidth = YES;
    key.minimumScaleFactor = 0.4;
    key.clipsToBounds = YES;
    key.layer.borderWidth = 1.5;
    key.userInteractionEnabled = YES;
    key.multipleTouchEnabled = NO;
    [_keys addObject:key];
    [self insertSubview:key atIndex:0];
    [self styleKey:key];
    return key;
}

- (void)addKeyType:(NSInteger)type code:(NSInteger)code title:(NSString*)title {
    MLXCustomKey* key = [self makeKeyType:type code:code title:title];
    // New keys start in the middle, a little apart from the last one
    key.nx = 0.42 + 0.04 * (CGFloat)((_keys.count - 1) % 5);
    key.ny = 0.45;
    _selected = key;
    [self restyle];
    [self setNeedsLayout];
    [self save];
}

- (void)styleKey:(MLXCustomKey*)key {
    BOOL pad = key.type == MLX_TYPE_PAD;
    if (key.held) {
        key.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.45];
    }
    else {
        key.backgroundColor = pad ? [UIColor colorWithRed:0.05 green:0.15 blue:0.35 alpha:0.40]
                                  : [UIColor colorWithWhite:0.0 alpha:0.32];
    }
    UIColor* border;
    if (_editing) {
        border = key == _selected ? MLXAccent() : [UIColor colorWithRed:1.0 green:0.85 blue:0.2 alpha:0.9];
    }
    else {
        border = [UIColor colorWithWhite:1.0 alpha:0.55];
    }
    key.layer.borderColor = border.CGColor;
    key.layer.borderWidth = (_editing && key == _selected) ? 3.0 : 1.5;
}

- (void)restyle {
    for (MLXCustomKey* key in _keys) {
        [self styleKey:key];
    }
}

- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat w = self.bounds.size.width;
    CGFloat h = self.bounds.size.height;
    for (MLXCustomKey* key in _keys) {
        if (key.finger != nil && _editing) {
            continue;  // being dragged
        }
        CGFloat r = key.size / 2;
        key.frame = CGRectMake(key.nx * w - r, key.ny * h - r, r * 2, r * 2);
        key.layer.cornerRadius = r;
        key.font = [UIFont boldSystemFontOfSize:MAX(11.0, r * 0.55)];
    }
    CGFloat barW = MIN(w - 20, 600);
    _bar.frame = CGRectMake((w - barW) / 2, 16, barW, 44);
    CGFloat bw = (barW - 50) / 6;
    NSInteger i = 0;
    for (UIView* button in _bar.subviews) {
        button.frame = CGRectMake(i * (bw + 10), 0, bw, 44);
        i++;
    }
    _hint.frame = CGRectMake(10, 66, w - 20, 22);
}

#pragma mark Pressing

- (void)press:(MLXCustomKey*)key down:(BOOL)down {
    if (key.held == down) {
        return;
    }
    key.held = down;
    [self styleKey:key];
    if (key.type == MLX_TYPE_PAD) {
        MLXSendPad(key.code, down);
    }
    else {
        MLXSendKey(key.code, down, down ? MLXModifierFor(key.code) : 0);
    }
}

- (void)releaseAll {
    for (MLXCustomKey* key in _keys) {
        [self press:key down:NO];
        key.finger = nil;
    }
}

- (MLXCustomKey*)keyForTouch:(UITouch*)touch {
    for (MLXCustomKey* key in _keys) {
        if (key.finger == touch) {
            return key;
        }
    }
    return nil;
}

- (MLXCustomKey*)keyAt:(CGPoint)point {
    for (MLXCustomKey* key in [_keys reverseObjectEnumerator]) {
        if (CGRectContainsPoint(CGRectInset(key.frame, -6, -6), point)) {
            return key;
        }
    }
    return nil;
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    for (UITouch* touch in touches) {
        CGPoint p = [touch locationInView:self];
        MLXCustomKey* key = [self keyAt:p];
        if (key == nil || key.finger != nil) {
            continue;
        }
        key.finger = touch;
        if (_editing) {
            _selected = key;
            key.grab = CGPointMake(p.x - key.center.x, p.y - key.center.y);
            [self bringSubviewToFront:key];
            if (_bar != nil) {
                [self bringSubviewToFront:_bar];
            }
            [self restyle];
        }
        else {
            [self press:key down:YES];
        }
    }
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (!_editing) {
        return;
    }
    for (UITouch* touch in touches) {
        MLXCustomKey* key = [self keyForTouch:touch];
        if (key == nil) {
            continue;
        }
        CGPoint p = [touch locationInView:self];
        key.center = CGPointMake(p.x - key.grab.x, p.y - key.grab.y);
    }
}

- (void)fingersDone:(NSSet<UITouch*>*)touches {
    for (UITouch* touch in touches) {
        MLXCustomKey* key = [self keyForTouch:touch];
        if (key == nil) {
            continue;
        }
        key.finger = nil;
        if (_editing) {
            CGFloat w = MAX(self.bounds.size.width, 1);
            CGFloat h = MAX(self.bounds.size.height, 1);
            key.nx = MAX(0.0, MIN(1.0, key.center.x / w));
            key.ny = MAX(0.0, MIN(1.0, key.center.y / h));
            [self save];
            [self setNeedsLayout];
        }
        else {
            [self press:key down:NO];
        }
    }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingersDone:touches];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingersDone:touches];
}

#pragma mark Editing

- (void)setEditing:(BOOL)editing {
    if (editing == _editing) {
        return;
    }
    [self releaseAll];
    _editing = editing;
    if (editing) {
        [self buildBar];
    }
    else {
        [_bar removeFromSuperview];
        [_hint removeFromSuperview];
        _bar = nil;
        _hint = nil;
        _selected = nil;
        [self save];
    }
    self.backgroundColor = editing ? [UIColor colorWithWhite:0.0 alpha:0.35] : [UIColor clearColor];
    [self restyle];
    [self setNeedsLayout];
    if (self.editingChanged != nil) {
        self.editingChanged(editing);
    }
}

- (void)buildBar {
    _bar = [[UIView alloc] init];
    NSArray* titles = @[@"＋键盘/鼠标", @"＋手柄键", @"变大", @"变小", @"删除", @"完成"];
    __weak MLXCustomKeysView* weakSelf = self;
    for (NSUInteger i = 0; i < titles.count; i++) {
        NSUInteger which = i;
        MLXButton* button = [MLXButton buttonTitled:titles[i] tapped:^{
            [weakSelf barTapped:which];
        }];
        button.backgroundColor = which == 5 ? MLXAccent() : [UIColor colorWithWhite:0.15 alpha:0.92];
        [_bar addSubview:button];
    }
    [self addSubview:_bar];

    _hint = [[UILabel alloc] init];
    _hint.text = @"拖动按键放到想要的位置 · 点一下选中（蓝框）再按变大/变小/删除";
    _hint.textAlignment = NSTextAlignmentCenter;
    _hint.textColor = [UIColor colorWithWhite:1.0 alpha:0.85];
    _hint.font = [UIFont systemFontOfSize:14];
    _hint.adjustsFontSizeToFitWidth = YES;
    _hint.userInteractionEnabled = NO;
    [self addSubview:_hint];
}

- (void)barTapped:(NSUInteger)which {
    __weak MLXCustomKeysView* weakSelf = self;
    switch (which) {
        case 0: {
            NSMutableArray* items = [@[@[@"左键", @(MLX_MOUSE_LEFT)], @[@"右键", @(MLX_MOUSE_RIGHT)], @[@"中键", @(MLX_MOUSE_MIDDLE)]] mutableCopy];
            [items addObjectsFromArray:MLXKeyboardKeyList()];
            MLXShowKeyPicker(self, @"选一个键盘 / 鼠标按键", items, nil, NO, ^(NSString* name, NSInteger code, BOOL on) {
                [weakSelf addKeyType:MLX_TYPE_KEY code:code title:name];
            }, nil);
            break;
        }
        case 1: {
            NSArray* items = @[@[@"A", @(A_FLAG)], @[@"B", @(B_FLAG)], @[@"X", @(X_FLAG)], @[@"Y", @(Y_FLAG)],
                               @[@"LB", @(LB_FLAG)], @[@"RB", @(RB_FLAG)], @[@"LT", @(MLX_PAD_LT)], @[@"RT", @(MLX_PAD_RT)],
                               @[@"↑", @(UP_FLAG)], @[@"↓", @(DOWN_FLAG)], @[@"←", @(LEFT_FLAG)], @[@"→", @(RIGHT_FLAG)],
                               @[@"Start", @(PLAY_FLAG)], @[@"Back", @(BACK_FLAG)], @[@"L3", @(LS_CLK_FLAG)], @[@"R3", @(RS_CLK_FLAG)],
                               @[@"Home", @(SPECIAL_FLAG)]];
            MLXShowKeyPicker(self, @"选一个手柄按键", items, nil, NO, ^(NSString* name, NSInteger code, BOOL on) {
                [weakSelf addKeyType:MLX_TYPE_PAD code:code title:name];
            }, nil);
            break;
        }
        case 2: case 3:
            if (_selected != nil) {
                _selected.size = MAX(40, MIN(140, _selected.size + (which == 2 ? 12 : -12)));
                [self save];
                [self setNeedsLayout];
            }
            break;
        case 4:
            if (_selected != nil) {
                [_selected removeFromSuperview];
                [_keys removeObject:_selected];
                _selected = nil;
                [self save];
            }
            break;
        default:
            self.editing = NO;
            break;
    }
}

@end

#pragma mark - See-through keyboard

// A keyboard drawn over the stream. Keys are held for as long as the finger
// stays on them (games can use it), several at once.
// Shift / Ctrl / Alt / Win latch: tap one, then the next key gets it.
// Three layouts: a PC keyboard, a phone keyboard with big keys, and the phone
// keyboard split in two halves for typing with both thumbs.
@interface MLXGlassKeyboard : UIView
@property (nonatomic, copy) void (^closed)(void);
@property (nonatomic, copy) CGRect (^dockedFrame)(void);   // where it sits when docked at the bottom
@property (nonatomic, copy) void (^layoutChanged)(void);   // moved, resized, docked or undocked
@property (nonatomic) BOOL docked;
- (CGSize)floatingSizeIn:(CGSize)host;
- (void)releaseAll;
@end

// Where the keyboard was left when floating: fractions of the free space (absent = docked)
static NSString* const MLXGlassXStore = @"mlKbX";
static NSString* const MLXGlassYStore = @"mlKbY";
// Its size when floating, fractions of the screen (absent = standard size)
static NSString* const MLXGlassWStore = @"mlKbW";
static NSString* const MLXGlassHStore = @"mlKbH";
static NSString* const MLXGlassLayoutStore = @"mlKbLayout";
#define MLX_KB_FULL  0
#define MLX_KB_PHONE 1
#define MLX_KB_SPLIT 2
#define MLX_KEY_CLOSE 0
#define MLX_KEY_PAGE  (-100)   // letters <-> symbols
#define MLX_KEY_GAP   (-101)   // empty space, not a key
#define MLX_KEY_SHIFTED 0x1000 // this key together with Shift, e.g. ! = Shift+1
static const CGFloat MLXGlassBarH = 34;
static const CGFloat MLXGlassGripH = 24;

@implementation MLXGlassKeyboard {
    NSArray* _rows;                         // rows of the layout shown now
    NSInteger _layout;
    BOOL _symbols;
    NSMutableArray<UILabel*>* _keys;        // same order as the rows, gaps left out
    NSMapTable<UITouch*, UILabel*>* _fingers;
    NSMutableSet<NSNumber*>* _latched;
    UIView* _bar;
    UILabel* _gripLeft;
    UILabel* _gripRight;
    UILabel* _bubble;                       // the pressed character, large, above the finger
    __weak UILabel* _bubbleKey;
    NSMutableArray<NSNumber*>* _sentMods;   // latched modifiers really held on the PC right now
}

static NSArray* MLXGlassFullRows(void) {
    // name, Windows key, width units
    return @[
        @[@[@"Esc", @0x1B, @1], @[@"1", @0x31, @1], @[@"2", @0x32, @1], @[@"3", @0x33, @1], @[@"4", @0x34, @1], @[@"5", @0x35, @1], @[@"6", @0x36, @1], @[@"7", @0x37, @1], @[@"8", @0x38, @1], @[@"9", @0x39, @1], @[@"0", @0x30, @1], @[@"-", @0xBD, @1], @[@"=", @0xBB, @1], @[@"⌫", @0x08, @1.5]],
        @[@[@"Tab", @0x09, @1.5], @[@"Q", @0x51, @1], @[@"W", @0x57, @1], @[@"E", @0x45, @1], @[@"R", @0x52, @1], @[@"T", @0x54, @1], @[@"Y", @0x59, @1], @[@"U", @0x55, @1], @[@"I", @0x49, @1], @[@"O", @0x4F, @1], @[@"P", @0x50, @1], @[@"[", @0xDB, @1], @[@"]", @0xDD, @1], @[@"\\", @0xDC, @1]],
        @[@[@"Caps", @0x14, @1.75], @[@"A", @0x41, @1], @[@"S", @0x53, @1], @[@"D", @0x44, @1], @[@"F", @0x46, @1], @[@"G", @0x47, @1], @[@"H", @0x48, @1], @[@"J", @0x4A, @1], @[@"K", @0x4B, @1], @[@"L", @0x4C, @1], @[@";", @0xBA, @1], @[@"'", @0xDE, @1], @[@"Enter", @0x0D, @1.75]],
        @[@[@"Shift", @0xA0, @2.25], @[@"Z", @0x5A, @1], @[@"X", @0x58, @1], @[@"C", @0x43, @1], @[@"V", @0x56, @1], @[@"B", @0x42, @1], @[@"N", @0x4E, @1], @[@"M", @0x4D, @1], @[@",", @0xBC, @1], @[@".", @0xBE, @1], @[@"/", @0xBF, @1], @[@"↑", @0x26, @1], @[@"Del", @0x2E, @1.25]],
        @[@[@"Ctrl", @0xA2, @1.5], @[@"Win", @0x5B, @1.25], @[@"Alt", @0xA4, @1.25], @[@"空格", @0x20, @6.5], @[@"←", @0x25, @1], @[@"↓", @0x28, @1], @[@"→", @0x27, @1], @[@"收起", @(MLX_KEY_CLOSE), @1.25]],
    ];
}

// One key for each letter of the string (letters and digits: key code = capital letter)
static NSArray* MLXGlassLetters(NSString* letters) {
    NSMutableArray* row = [[NSMutableArray alloc] init];
    for (NSUInteger i = 0; i < letters.length; i++) {
        NSString* name = [letters substringWithRange:NSMakeRange(i, 1)];
        [row addObject:@[name, @([[name uppercaseString] characterAtIndex:0]), @1]];
    }
    return row;
}

static NSArray* MLXGlassPhoneRows(BOOL symbols) {
    NSArray* digits = MLXGlassLetters(@"1234567890");
    NSArray* bottom = @[@[symbols ? @"字母" : @"符号", @(MLX_KEY_PAGE), @1.5], @[@",", @0xBC, @1], @[@"空格", @0x20, @4.5], @[@".", @0xBE, @1], @[@"Enter", @0x0D, @2]];
    NSArray* shift = @[@[@"⇧", @0xA0, @1.5]];
    NSArray* back = @[@[@"⌫", @0x08, @1.5]];
    if (!symbols) {
        NSArray* inset = @[@[@"", @(MLX_KEY_GAP), @0.5]];
        return @[
            digits,
            MLXGlassLetters(@"qwertyuiop"),
            [[inset arrayByAddingObjectsFromArray:MLXGlassLetters(@"asdfghjkl")] arrayByAddingObjectsFromArray:inset],
            [[shift arrayByAddingObjectsFromArray:MLXGlassLetters(@"zxcvbnm")] arrayByAddingObjectsFromArray:back],
            bottom,
        ];
    }
    NSMutableArray* shifted = [[NSMutableArray alloc] init];
    NSString* signs = @"!@#$%^&*()";
    for (NSUInteger i = 0; i < signs.length; i++) {
        [shifted addObject:@[[signs substringWithRange:NSMakeRange(i, 1)], @([digits[i][1] integerValue] | MLX_KEY_SHIFTED), @1]];
    }
    return @[
        digits,
        @[@[@"-", @0xBD, @1], @[@"=", @0xBB, @1], @[@"[", @0xDB, @1], @[@"]", @0xDD, @1], @[@"\\", @0xDC, @1], @[@";", @0xBA, @1], @[@"'", @0xDE, @1], @[@"/", @0xBF, @1], @[@"`", @0xC0, @1], @[@"?", @(0xBF | MLX_KEY_SHIFTED), @1]],
        shifted,
        [[shift arrayByAddingObjectsFromArray:@[@[@"←", @0x25, @1], @[@"↑", @0x26, @1], @[@"↓", @0x28, @1], @[@"→", @0x27, @1], @[@"Tab", @0x09, @1.5], @[@"Esc", @0x1B, @1.5]]] arrayByAddingObjectsFromArray:back],
        bottom,
    ];
}

// The phone rows cut in the middle, with an empty gap between the halves
static NSArray* MLXGlassSplitRows(BOOL symbols) {
    NSMutableArray* rows = [[NSMutableArray alloc] init];
    NSArray* gap = @[@"", @(MLX_KEY_GAP), @3.5];
    for (NSArray* row in MLXGlassPhoneRows(symbols)) {
        double total = 0, sum = 0;
        for (NSArray* item in row) {
            total += [item[2] doubleValue];
        }
        NSMutableArray* cut = [[NSMutableArray alloc] init];
        BOOL done = NO;
        for (NSArray* item in row) {
            double w = [item[2] doubleValue];
            if (!done && [item[1] integerValue] == 0x20) {
                // A space key for each thumb
                [cut addObject:@[item[0], item[1], @(total / 2 - sum)]];
                [cut addObject:gap];
                [cut addObject:@[item[0], item[1], @(sum + w - total / 2)]];
                done = YES;
            }
            else {
                [cut addObject:item];
                if (!done && sum + w >= total / 2 - 0.01) {
                    [cut addObject:gap];
                    done = YES;
                }
            }
            sum += w;
        }
        [rows addObject:cut];
    }
    return rows;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        // See-through, but dark enough behind white letters to read on any picture
        self.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.30];
        self.layer.cornerRadius = 12;
        self.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.25].CGColor;
        self.layer.borderWidth = 1;
        self.multipleTouchEnabled = YES;
        self.docked = YES;
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleTopMargin;
        _keys = [[NSMutableArray alloc] init];
        _latched = [[NSMutableSet alloc] init];
        _sentMods = [[NSMutableArray alloc] init];
        _fingers = [NSMapTable mapTableWithKeyOptions:(NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality)
                                         valueOptions:NSPointerFunctionsStrongMemory];
        NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
        _layout = [d objectForKey:MLXGlassLayoutStore] != nil ? MAX(0, MIN(2, [d integerForKey:MLXGlassLayoutStore])) : MLX_KB_PHONE;
        [self buildBar];
        [self buildGrips];
        [self buildKeys];

        _bubble = [[UILabel alloc] init];
        _bubble.hidden = YES;
        _bubble.userInteractionEnabled = NO;
        _bubble.textAlignment = NSTextAlignmentCenter;
        _bubble.textColor = [UIColor whiteColor];
        _bubble.backgroundColor = [UIColor colorWithRed:0.20 green:0.62 blue:1.00 alpha:0.95];
        _bubble.layer.cornerRadius = 10;
        _bubble.clipsToBounds = YES;
        [self addSubview:_bubble];
    }
    return self;
}

- (void)buildKeys {
    for (UILabel* key in _keys) {
        [key removeFromSuperview];
    }
    [_keys removeAllObjects];
    _rows = _layout == MLX_KB_FULL ? MLXGlassFullRows() : _layout == MLX_KB_PHONE ? MLXGlassPhoneRows(_symbols) : MLXGlassSplitRows(_symbols);
    for (NSArray* row in _rows) {
        for (NSArray* item in row) {
            if ([item[1] integerValue] == MLX_KEY_GAP) {
                continue;
            }
            UILabel* key = [[UILabel alloc] init];
            key.text = item[0];
            key.tag = [item[1] integerValue];
            key.textAlignment = NSTextAlignmentCenter;
            key.textColor = [UIColor whiteColor];
            key.shadowColor = [UIColor colorWithWhite:0.0 alpha:0.9];
            key.shadowOffset = CGSizeMake(0, 1);
            key.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.28];
            key.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.5].CGColor;
            key.layer.borderWidth = 1;
            key.layer.cornerRadius = 7;
            key.clipsToBounds = YES;
            key.adjustsFontSizeToFitWidth = YES;
            key.minimumScaleFactor = 0.5;
            [_keys addObject:key];
            [self insertSubview:key atIndex:0];
        }
    }
    [self showCase];
    [self setNeedsLayout];
}

- (BOOL)isLetter:(UILabel*)key {
    return key.tag >= 0x41 && key.tag <= 0x5A;
}

// Phone layouts show the letters the way they will be typed
- (void)showCase {
    if (_layout == MLX_KB_FULL) {
        return;
    }
    BOOL upper = [_latched containsObject:@0xA0];
    for (UILabel* key in _keys) {
        if ([self isLetter:key]) {
            key.text = upper ? [key.text uppercaseString] : [key.text lowercaseString];
        }
    }
}

- (void)nextLayout {
    [self releaseAll];
    _layout = (_layout + 1) % 3;
    _symbols = NO;
    [[NSUserDefaults standardUserDefaults] setInteger:_layout forKey:MLXGlassLayoutStore];
    [self showLayoutName];
    [self buildKeys];
}

- (void)showLayoutName {
    NSString* name = _layout == MLX_KB_FULL ? @"布局：完整" : _layout == MLX_KB_PHONE ? @"布局：手机" : @"布局：分离";
    [(MLXButton*)[_bar viewWithTag:4] setTitle:name forState:UIControlStateNormal];
}

// Top bar: drag it to move the keyboard anywhere; 贴底 puts it back at the bottom, 收起 hides it
- (void)buildBar {
    _bar = [[UIView alloc] init];
    _bar.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.25];
    [self addSubview:_bar];
    UILabel* grip = [[UILabel alloc] init];
    grip.tag = 1;
    grip.text = @"═══  拖动这里移动键盘  ═══";
    grip.font = [UIFont boldSystemFontOfSize:12];
    grip.textAlignment = NSTextAlignmentCenter;
    grip.textColor = [UIColor whiteColor];
    grip.shadowColor = [UIColor blackColor];
    grip.shadowOffset = CGSizeMake(0, 1);
    grip.adjustsFontSizeToFitWidth = YES;
    grip.minimumScaleFactor = 0.6;
    [_bar addSubview:grip];
    __weak MLXGlassKeyboard* weakSelf = self;
    MLXButton* dock = [MLXButton buttonTitled:@"⤓ 贴底" tapped:^{ [weakSelf dockAnimated]; }];
    dock.tag = 2;
    MLXButton* hide = [MLXButton buttonTitled:@"▾ 收起" tapped:^{
        MLXGlassKeyboard* strongSelf = weakSelf;
        [strongSelf releaseAll];
        if (strongSelf.closed != nil) {
            strongSelf.closed();
        }
    }];
    hide.tag = 3;
    MLXButton* layout = [MLXButton buttonTitled:@"" tapped:^{ [weakSelf nextLayout]; }];
    layout.tag = 4;
    for (MLXButton* button in @[dock, hide, layout]) {
        button.titleLabel.font = [UIFont boldSystemFontOfSize:13];
        button.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.18];
        button.layer.cornerRadius = 8;
        [_bar addSubview:button];
    }
    [self showLayoutName];
    UIPanGestureRecognizer* pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(dragged:)];
    pan.maximumNumberOfTouches = 1;
    [_bar addGestureRecognizer:pan];
}

// Both bottom corners of a floating keyboard: drag to resize
- (void)buildGrips {
    _gripLeft = [[UILabel alloc] init];
    _gripRight = [[UILabel alloc] init];
    _gripLeft.text = @"◣ 大小";
    _gripRight.text = @"大小 ◢";
    _gripLeft.textAlignment = NSTextAlignmentLeft;
    _gripRight.textAlignment = NSTextAlignmentRight;
    for (UILabel* grip in @[_gripLeft, _gripRight]) {
        grip.font = [UIFont boldSystemFontOfSize:13];
        grip.textColor = [UIColor colorWithWhite:1.0 alpha:0.85];
        grip.shadowColor = [UIColor blackColor];
        grip.shadowOffset = CGSizeMake(0, 1);
        grip.userInteractionEnabled = YES;
        UIPanGestureRecognizer* pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(resized:)];
        pan.maximumNumberOfTouches = 1;
        [grip addGestureRecognizer:pan];
        [self addSubview:grip];
    }
}

- (CGSize)floatingSizeIn:(CGSize)host {
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    if ([d objectForKey:MLXGlassWStore] != nil && [d objectForKey:MLXGlassHStore] != nil) {
        return CGSizeMake(round(MAX(MIN(300, host.width), MIN(host.width, [d doubleForKey:MLXGlassWStore] * host.width))),
                          round(MAX(170, MIN(host.height, [d doubleForKey:MLXGlassHStore] * host.height))));
    }
    // Smaller than docked so it can really be moved around
    if (host.width > host.height) {
        return CGSizeMake(round(host.width * 0.72), round(host.height * 0.40));
    }
    return CGSizeMake(host.width, round(host.height * 0.30));
}

- (void)resized:(UIPanGestureRecognizer*)pan {
    UIView* host = self.superview;
    if (host == nil || self.docked) {
        return;
    }
    if (pan.state == UIGestureRecognizerStateBegan) {
        [self releaseAll];
    }
    CGPoint move = [pan translationInView:host];
    [pan setTranslation:CGPointZero inView:host];
    CGRect f = self.frame;
    CGFloat minW = MIN(300, host.bounds.size.width);
    CGFloat right = CGRectGetMaxX(f);
    if (pan.view == _gripRight) {
        f.size.width = MAX(minW, MIN(host.bounds.size.width - f.origin.x, f.size.width + move.x));
    }
    else {
        // The right edge stays where it is
        f.size.width = MAX(minW, MIN(right, f.size.width - move.x));
        f.origin.x = right - f.size.width;
    }
    f.size.height = MAX(170, MIN(host.bounds.size.height - f.origin.y, f.size.height + move.y));
    self.frame = f;
    [self clampInside];
    [self setNeedsLayout];
    if (pan.state == UIGestureRecognizerStateEnded || pan.state == UIGestureRecognizerStateCancelled) {
        NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
        [d setDouble:self.frame.size.width / host.bounds.size.width forKey:MLXGlassWStore];
        [d setDouble:self.frame.size.height / host.bounds.size.height forKey:MLXGlassHStore];
        [self savePlace];
    }
}

- (void)savePlace {
    UIView* host = self.superview;
    CGFloat freeW = MAX(1, host.bounds.size.width - self.frame.size.width);
    CGFloat freeH = MAX(1, host.bounds.size.height - self.frame.size.height);
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    [d setDouble:self.frame.origin.x / freeW forKey:MLXGlassXStore];
    [d setDouble:self.frame.origin.y / freeH forKey:MLXGlassYStore];
    if (self.layoutChanged != nil) {
        self.layoutChanged();
    }
}

- (void)dragged:(UIPanGestureRecognizer*)pan {
    UIView* host = self.superview;
    if (host == nil) {
        return;
    }
    if (pan.state == UIGestureRecognizerStateBegan && self.docked) {
        // Leave the bottom: shrink to the floating size under the finger
        CGPoint finger = [pan locationInView:host];
        self.docked = NO;
        self.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin |
                                UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleBottomMargin;
        CGSize size = [self floatingSizeIn:host.bounds.size];
        self.frame = CGRectMake(finger.x - size.width / 2, finger.y - MLXGlassBarH / 2, size.width, size.height);
        [self clampInside];
        [self setNeedsLayout];
        [pan setTranslation:CGPointZero inView:host];
        if (self.layoutChanged != nil) {
            self.layoutChanged();
        }
        return;
    }
    CGPoint move = [pan translationInView:host];
    [pan setTranslation:CGPointZero inView:host];
    CGRect f = self.frame;
    f.origin.x += move.x;
    f.origin.y += move.y;
    self.frame = f;
    [self clampInside];
    if (pan.state == UIGestureRecognizerStateEnded || pan.state == UIGestureRecognizerStateCancelled) {
        [self savePlace];
    }
}

- (void)clampInside {
    UIView* host = self.superview;
    if (host == nil) {
        return;
    }
    CGRect f = self.frame;
    f.origin.x = MAX(0, MIN(host.bounds.size.width - f.size.width, f.origin.x));
    f.origin.y = MAX(0, MIN(host.bounds.size.height - f.size.height, f.origin.y));
    self.frame = f;
}

- (void)dockAnimated {
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    [d removeObjectForKey:MLXGlassXStore];
    [d removeObjectForKey:MLXGlassYStore];
    self.docked = YES;
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleTopMargin;
    if (self.dockedFrame != nil) {
        [UIView animateWithDuration:0.2 animations:^{
            self.frame = self.dockedFrame();
            [self layoutIfNeeded];
        }];
    }
    [self setNeedsLayout];
    if (self.layoutChanged != nil) {
        self.layoutChanged();
    }
}

- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat pad = 6, gap = 5;
    CGFloat bw = self.bounds.size.width, bh = self.bounds.size.height;
    _bar.frame = CGRectMake(0, 0, bw, MLXGlassBarH);
    CGFloat small = MIN(86, (bw - 24) / 3 - 4);   // three buttons always fit
    [_bar viewWithTag:2].frame = CGRectMake(6, 4, small, MLXGlassBarH - 8);
    [_bar viewWithTag:3].frame = CGRectMake(bw - small - 6, 4, small, MLXGlassBarH - 8);
    [_bar viewWithTag:4].frame = CGRectMake(bw - small * 2 - 14, 4, small, MLXGlassBarH - 8);
    CGFloat gripX = small + 14;
    [_bar viewWithTag:1].frame = CGRectMake(gripX, 0, MAX(0, bw - small * 2 - 22 - gripX), MLXGlassBarH);
    [_bar viewWithTag:2].hidden = self.docked;
    _gripLeft.hidden = _gripRight.hidden = self.docked;
    CGFloat bottom = self.docked ? 0 : MLXGlassGripH;
    _gripLeft.frame = CGRectMake(8, bh - MLXGlassGripH, 90, MLXGlassGripH);
    _gripRight.frame = CGRectMake(bw - 98, bh - MLXGlassGripH, 90, MLXGlassGripH);

    CGFloat top = MLXGlassBarH;
    CGFloat rowH = (bh - top - bottom - pad * 2 - gap * (_rows.count - 1)) / _rows.count;
    NSUInteger index = 0;
    for (NSUInteger r = 0; r < _rows.count; r++) {
        NSArray* row = _rows[r];
        CGFloat units = 0;
        for (NSArray* item in row) {
            units += [item[2] doubleValue];
        }
        CGFloat unitW = (bw - pad * 2 - gap * (row.count - 1)) / units;
        CGFloat x = pad;
        for (NSArray* item in row) {
            CGFloat w = unitW * [item[2] doubleValue];
            if ([item[1] integerValue] != MLX_KEY_GAP) {
                UILabel* key = _keys[index++];
                key.frame = CGRectMake(x, top + pad + r * (rowH + gap), w, rowH);
                key.font = [UIFont systemFontOfSize:MIN(_layout == MLX_KB_FULL ? 20 : 24, rowH * (_layout == MLX_KB_FULL ? 0.42 : 0.5))];
            }
            x += w + gap;
        }
    }
}

// The key under the finger, or the nearest one: a touch between two keys is never lost.
// (Far from every key, such as the middle of the split layout, is no key.)
- (UILabel*)keyAt:(CGPoint)p {
    UILabel* best = nil;
    CGFloat bestDistance = 14 * 14;
    for (UILabel* key in _keys) {
        CGRect f = key.frame;
        CGFloat dx = MAX(0, MAX(CGRectGetMinX(f) - p.x, p.x - CGRectGetMaxX(f)));
        CGFloat dy = MAX(0, MAX(CGRectGetMinY(f) - p.y, p.y - CGRectGetMaxY(f)));
        CGFloat distance = dx * dx + dy * dy;
        if (distance < bestDistance) {
            bestDistance = distance;
            best = key;
        }
    }
    return best;
}

- (BOOL)isModifier:(NSInteger)vk {
    return MLXModifierFor(vk) != 0;
}

- (char)latchedModifiers {
    char m = 0;
    for (NSNumber* vk in _latched) {
        m |= MLXModifierFor([vk integerValue]);
    }
    return m;
}

- (void)light:(UILabel*)key on:(BOOL)on {
    key.backgroundColor = on ? [UIColor colorWithRed:0.20 green:0.62 blue:1.00 alpha:0.65] : [UIColor colorWithWhite:0.0 alpha:0.28];
}

- (void)showBubbleFor:(UILabel*)key {
    if (_layout == MLX_KB_FULL || key.text.length != 1 || key.tag <= 0 || key.tag == 0x08) {
        return;
    }
    CGFloat w = MAX(key.frame.size.width * 1.3, 44), h = MAX(key.frame.size.height * 1.15, 46);
    _bubble.text = key.text;
    _bubble.font = [UIFont boldSystemFontOfSize:MIN(34, h * 0.6)];
    CGFloat x = MAX(0, MIN(self.bounds.size.width - w, CGRectGetMidX(key.frame) - w / 2));
    _bubble.frame = CGRectMake(x, CGRectGetMinY(key.frame) - h - 4, w, h);
    _bubble.hidden = NO;
    _bubbleKey = key;
}

// Latched modifiers are only sent while a real key is down, so nothing is
// left held on the PC while the keyboard waits (or after it is closed)
- (void)pressLatched {
    char mods = 0;
    for (NSNumber* vk in _latched) {
        if (![_sentMods containsObject:vk]) {
            mods |= MLXModifierFor([vk integerValue]);
            MLXSendKey([vk integerValue], YES, mods);
            [_sentMods addObject:vk];
        }
    }
}

- (void)releaseSentMods {
    for (NSNumber* vk in [_sentMods reverseObjectEnumerator]) {
        MLXSendKey([vk integerValue], NO, 0);
    }
    [_sentMods removeAllObjects];
}

- (void)unlatchAll {
    [self releaseSentMods];
    [_latched removeAllObjects];
    for (UILabel* key in _keys) {
        if ([self isModifier:key.tag]) {
            [self light:key on:NO];
        }
    }
    [self showCase];
}

- (void)keyDown:(NSInteger)tag {
    [self pressLatched];
    if (tag & MLX_KEY_SHIFTED) {
        // ! @ # and so on: Shift for just this key
        MLXSendKey(0xA0, YES, MODIFIER_SHIFT);
        MLXSendKey(tag & 0xFFF, YES, [self latchedModifiers] | MODIFIER_SHIFT);
        return;
    }
    MLXSendKey(tag, YES, [self latchedModifiers]);
}

- (void)keyUp:(NSInteger)tag {
    if (tag & MLX_KEY_SHIFTED) {
        MLXSendKey(tag & 0xFFF, NO, [self latchedModifiers] | MODIFIER_SHIFT);
        if (![_sentMods containsObject:@0xA0]) {
            MLXSendKey(0xA0, NO, [self latchedModifiers]);
        }
        return;
    }
    MLXSendKey(tag, NO, [self latchedModifiers]);
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    for (UITouch* touch in touches) {
        UILabel* key = [self keyAt:[touch locationInView:self]];
        if (key == nil) {
            continue;
        }
        NSInteger vk = key.tag;
        if (vk == MLX_KEY_CLOSE) {
            [self releaseAll];
            if (self.closed != nil) {
                self.closed();
            }
            return;
        }
        if (vk == MLX_KEY_PAGE) {
            [self releaseAll];
            _symbols = !_symbols;
            [self buildKeys];
            return;
        }
        if ([self isModifier:vk]) {
            // Latch on, or off again with a second tap (kept on this device only)
            if ([_latched containsObject:@(vk)]) {
                [_latched removeObject:@(vk)];
                [self light:key on:NO];
            }
            else {
                [_latched addObject:@(vk)];
                [self light:key on:YES];
            }
            [self showCase];
            continue;
        }
        [_fingers setObject:key forKey:touch];
        [self light:key on:YES];
        [self showBubbleFor:key];
        [self keyDown:vk];
    }
}

- (void)fingersUp:(NSSet<UITouch*>*)touches {
    for (UITouch* touch in touches) {
        UILabel* key = [_fingers objectForKey:touch];
        if (key == nil) {
            continue;
        }
        [_fingers removeObjectForKey:touch];
        [self light:key on:NO];
        if (key == _bubbleKey) {
            _bubble.hidden = YES;
        }
        [self keyUp:key.tag];
        // A latched modifier lasts for one key
        if (_fingers.count == 0 && _latched.count > 0) {
            [self unlatchAll];
        }
    }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingersUp:touches];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingersUp:touches];
}

- (void)releaseAll {
    for (UITouch* touch in [[_fingers keyEnumerator] allObjects]) {
        UILabel* key = [_fingers objectForKey:touch];
        [self keyUp:key.tag];
        [self light:key on:NO];
    }
    [_fingers removeAllObjects];
    _bubble.hidden = YES;
    [self unlatchAll];
}

@end

#pragma mark - Row above the system keyboard (editable)

static NSString* const MLXKeyRowStore = @"mlKeyRow";

static NSArray<NSArray*>* MLXKeyRowItems(void) {
    NSArray* saved = [[NSUserDefaults standardUserDefaults] arrayForKey:MLXKeyRowStore];
    NSArray* all = MLXKeyboardKeyList();
    NSMutableArray* items = [[NSMutableArray alloc] init];
    NSArray* codes = saved.count > 0 ? saved : @[@0x5B, @0x1B, @0x09, @0xA0, @0xA2, @0xA4, @0x2E, @0x26, @0x28, @0x25, @0x27];
    for (NSNumber* code in codes) {
        for (NSArray* item in all) {
            if ([item[1] isEqual:code]) {
                [items addObject:item];
                break;
            }
        }
    }
    return items;
}

@interface MLXKeyRow : UIView
- (BOOL)hasLatched;
- (void)sendWithLatched:(NSInteger)vk;
@property (nonatomic, copy) void (^closeKeyboard)(void);
@property (nonatomic, copy) void (^editRow)(void);
- (void)rebuild;
- (void)releaseAll;
@end

@implementation MLXKeyRow {
    UIScrollView* _scroll;
    NSMutableSet<NSNumber*>* _held;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [UIColor colorWithRed:0.07 green:0.08 blue:0.11 alpha:0.96];
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth;
        _held = [[NSMutableSet alloc] init];
        _scroll = [[UIScrollView alloc] init];
        _scroll.showsHorizontalScrollIndicator = NO;
        [self addSubview:_scroll];
        [self rebuild];
    }
    return self;
}

- (void)rebuild {
    for (UIView* view in [_scroll.subviews copy]) {
        [view removeFromSuperview];
    }
    __weak MLXKeyRow* weakSelf = self;
    NSMutableArray* buttons = [[NSMutableArray alloc] init];
    MLXButton* done = [MLXButton buttonTitled:@"收起" tapped:^{
        [weakSelf releaseAll];
        if (weakSelf.closeKeyboard != nil) {
            weakSelf.closeKeyboard();
        }
    }];
    done.backgroundColor = MLXAccent();
    [buttons addObject:done];
    for (NSArray* item in MLXKeyRowItems()) {
        NSInteger vk = [item[1] integerValue];
        MLXButton* button = [MLXButton buttonTitled:item[0] tapped:nil];
        __weak MLXButton* weakButton = button;
        button.tapped = ^{
            [weakSelf keyTapped:vk button:weakButton];
        };
        [buttons addObject:button];
    }
    MLXButton* edit = [MLXButton buttonTitled:@"✎ 编辑" tapped:^{
        [weakSelf releaseAll];
        if (weakSelf.editRow != nil) {
            weakSelf.editRow();
        }
    }];
    [buttons addObject:edit];

    CGFloat x = 6;
    for (MLXButton* button in buttons) {
        CGFloat w = MAX(48, [button.titleLabel.text sizeWithAttributes:@{NSFontAttributeName: button.titleLabel.font}].width + 22);
        button.frame = CGRectMake(x, 5, w, 34);
        button.layer.cornerRadius = 8;
        [_scroll addSubview:button];
        x += w + 6;
    }
    _scroll.contentSize = CGSizeMake(x, 44);
}

- (void)layoutSubviews {
    [super layoutSubviews];
    _scroll.frame = self.bounds;
}

// Modifiers latch for the next key (from this row or the system keyboard);
// they are only pressed on the PC together with that key, never left held
- (void)keyTapped:(NSInteger)vk button:(MLXButton*)button {
    if (MLXModifierFor(vk) != 0) {
        if ([_held containsObject:@(vk)]) {
            [_held removeObject:@(vk)];
            button.chosen = NO;
        }
        else {
            [_held addObject:@(vk)];
            button.chosen = YES;
        }
        return;
    }
    [self sendWithLatched:vk];
}

- (BOOL)hasLatched {
    return _held.count > 0;
}

- (void)sendWithLatched:(NSInteger)vk {
    NSMutableArray* keys = [[NSMutableArray alloc] init];
    for (NSNumber* mod in _held) {
        [keys addObject:mod];
    }
    [keys addObject:@(vk)];
    MLXSendCombo(keys);
    [self releaseAll];   // one shot
}

- (void)releaseAll {
    // Nothing is held on the PC (see keyTapped:): just clear the lit buttons
    [_held removeAllObjects];
    for (UIView* view in _scroll.subviews) {
        if ([view isKindOfClass:[MLXButton class]] && ((MLXButton*)view).chosen) {
            ((MLXButton*)view).chosen = NO;
        }
    }
}

@end

#pragma mark - Clock and battery

static inline NSString* MLXClockText(void) {
    static NSDateFormatter* formatter;
    if (formatter == nil) {
        formatter = [[NSDateFormatter alloc] init];
        formatter.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        formatter.dateFormat = @"HH:mm";
    }
    formatter.timeZone = [NSTimeZone localTimeZone];
    return [formatter stringFromDate:[NSDate date]];
}

// This device's battery (needs batteryMonitoringEnabled, on during a stream)
static inline NSString* MLXBatteryText(void) {
    UIDevice* device = [UIDevice currentDevice];
    float level = device.batteryLevel;
    if (level < 0) {
        return @"电量 --";
    }
    BOOL charging = device.batteryState == UIDeviceBatteryStateCharging || device.batteryState == UIDeviceBatteryStateFull;
    return [NSString stringWithFormat:@"%@ %d%%", charging ? @"充电" : @"电量", (int)lroundf(level * 100)];
}

static const CGFloat MLXStatusHeight = 22;

// One small line at the top left, each part switched by tapping it in the side
// bar. The text only changes once a minute, so it is redrawn only then.
@interface MLXStatusOverlay : UIView
- (void)refreshSettings;
- (void)stop;
@end

@implementation MLXStatusOverlay {
    UILabel* _label;
    NSTimer* _timer;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.userInteractionEnabled = NO;   // fingers go straight through to the game
        self.backgroundColor = [UIColor colorWithWhite:0 alpha:0.45];
        self.layer.cornerRadius = 8;
        _label = [[UILabel alloc] init];
        _label.textColor = [UIColor whiteColor];
        _label.textAlignment = NSTextAlignmentCenter;
        _label.font = [UIFont monospacedDigitSystemFontOfSize:13 weight:UIFontWeightSemibold];
        [self addSubview:_label];
        self.hidden = YES;
    }
    return self;
}

- (void)refreshSettings {
    [self stop];
    BOOL on = MLClockOn() || MLBatteryOn();
    self.hidden = !on;
    if (on) {
        [self tick];
        _timer = [NSTimer scheduledTimerWithTimeInterval:2.0 target:self selector:@selector(tick) userInfo:nil repeats:YES];
        _timer.tolerance = 0.5;
    }
}

- (void)stop {
    [_timer invalidate];
    _timer = nil;
}

- (void)tick {
    NSMutableArray<NSString*>* parts = [[NSMutableArray alloc] init];
    if (MLClockOn()) {
        [parts addObject:MLXClockText()];
    }
    if (MLBatteryOn()) {
        [parts addObject:MLXBatteryText()];
    }
    NSString* text = [parts componentsJoinedByString:@"  "];
    if (![text isEqualToString:_label.text]) {
        _label.text = text;
        [self setNeedsLayout];
    }
}

- (void)layoutSubviews {
    [super layoutSubviews];
    UIView* host = self.superview;
    if (host == nil) {
        return;
    }
    CGFloat w = ceil([_label sizeThatFits:CGSizeMake(CGFLOAT_MAX, MLXStatusHeight)].width);
    CGRect frame = CGRectMake(10, 10, w + 16, MLXStatusHeight);
    if (@available(iOS 11.0, *)) {
        frame.origin.x += host.safeAreaInsets.left;
        frame.origin.y += host.safeAreaInsets.top;
    }
    if (!CGRectEqualToRect(self.frame, frame)) {
        self.frame = frame;
    }
    _label.frame = CGRectMake(8, 0, w, MLXStatusHeight);
}

@end

#pragma mark - Performance overlay

// A small box in a corner, off by default. It reads a few counters once a
// second and redraws one label, so it costs about nothing while playing.
@interface MLXPerfOverlay : UIView
@property (nonatomic, copy) NSString* (^streamInfo)(void);
- (void)refreshSettings;   // switch on/off and pick lines (settings changed)
- (void)stop;
@end

@implementation MLXPerfOverlay {
    UILabel* _label;
    NSTimer* _timer;
    BOOL _ultra;
    BOOL _haveLast;
    ml_render_stats_t _lastRender;
    CFTimeInterval _lastTime;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.userInteractionEnabled = NO;   // fingers go straight through to the game
        self.backgroundColor = [UIColor colorWithWhite:0 alpha:0.45];
        self.layer.cornerRadius = 8;
        _label = [[UILabel alloc] init];
        _label.numberOfLines = 0;
        _label.textColor = [UIColor whiteColor];
        if (@available(iOS 9.0, *)) {
            _label.font = [UIFont monospacedDigitSystemFontOfSize:11 weight:UIFontWeightMedium];
        }
        [self addSubview:_label];
        _ultra = MLUltraLowLatency();
        self.hidden = YES;
    }
    return self;
}

- (void)refreshSettings {
    BOOL on = MLPerfOn() && (MLPerfItems() & 0x1FF) != 0;
    self.hidden = !on;
    [_timer invalidate];
    _timer = nil;
    if (on) {
        _haveLast = NO;
        [self tick];
        _timer = [NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    }
}

- (void)stop {
    [_timer invalidate];
    _timer = nil;
}

// This app's share of the CPU (100% = one core)
static float MLXAppCpuPercent(void) {
    thread_array_t threads;
    mach_msg_type_number_t count;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) {
        return -1;
    }
    float total = 0;
    for (mach_msg_type_number_t i = 0; i < count; i++) {
        thread_basic_info_data_t info;
        mach_msg_type_number_t infoCount = THREAD_BASIC_INFO_COUNT;
        if (thread_info(threads[i], THREAD_BASIC_INFO, (thread_info_t)&info, &infoCount) == KERN_SUCCESS &&
            !(info.flags & TH_FLAGS_IDLE)) {
            total += info.cpu_usage / (float)TH_USAGE_SCALE * 100.0f;
        }
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)threads, count * sizeof(thread_t));
    return total;
}

- (void)tick {
    NSInteger items = MLPerfItems();
    video_stats_t sec;
    ml_render_stats_t render;
    BOOL haveSec = MLPerfGet(&sec, &render);
    CFTimeInterval now = CACurrentMediaTime();

    double deviceFps = -1, deviceLatency = -1;
    if (_haveLast && now > _lastTime) {
        deviceFps = (render.renderedFrames - _lastRender.renderedFrames) / (now - _lastTime);
        long long n = render.deviceLatencyCount - _lastRender.deviceLatencyCount;
        if (n > 0) {
            deviceLatency = (double)(render.deviceLatencySumMs - _lastRender.deviceLatencySumMs) / n;
        }
    }
    _lastRender = render;
    _lastTime = now;
    _haveLast = YES;

    double hostFps = -1, hostLatency = -1, drops = -1;
    if (haveSec && sec.endTime > sec.startTime) {
        hostFps = sec.receivedFrames / (sec.endTime - sec.startTime);
        drops = sec.totalFrames > 0 ? 100.0 * sec.networkDroppedFrames / sec.totalFrames : 0;
        if (sec.framesWithHostProcessingLatency > 0) {
            hostLatency = sec.totalHostProcessingLatency / 10.0 / sec.framesWithHostProcessingLatency;
        }
    }
    uint32_t rtt = 0, variance = 0;
    BOOL haveRtt = LiGetEstimatedRttInfo(&rtt, &variance);

    NSMutableArray<NSString*>* lines = [[NSMutableArray alloc] init];
    NSString* (^ms)(double) = ^NSString*(double v) {
        return v < 0 ? @"--" : [NSString stringWithFormat:@"%.1f ms", v];
    };
    if (items & ML_PERF_NET) {
        [lines addObject:haveRtt ? [NSString stringWithFormat:@"网络延迟   %u ms (±%u)", rtt, variance] : @"网络延迟   --"];
    }
    if (items & ML_PERF_HOST) {
        [lines addObject:[NSString stringWithFormat:@"电脑处理   %@", ms(hostLatency)]];
    }
    if (items & ML_PERF_DEVICE) {
        [lines addObject:[NSString stringWithFormat:@"设备接收   %@", ms(deviceLatency)]];
    }
    if (items & ML_PERF_TOTAL) {
        if (haveRtt && deviceLatency >= 0) {
            // PC + half the round trip + this device + waiting for the screen
            // (on average half a frame in ultra-low-latency mode, one otherwise)
            double display = _ultra ? 8.3 : 16.7;
            double total = MAX(hostLatency, 0) + rtt / 2.0 + deviceLatency + display;
            [lines addObject:[NSString stringWithFormat:@"总延迟约   %.0f ms", total]];
        }
        else {
            [lines addObject:@"总延迟约   --"];
        }
    }
    if (items & ML_PERF_HOST_FPS) {
        [lines addObject:hostFps < 0 ? @"电脑 FPS   --" : [NSString stringWithFormat:@"电脑 FPS   %.0f", hostFps]];
    }
    if (items & ML_PERF_DEV_FPS) {
        [lines addObject:deviceFps < 0 ? @"本机 FPS   --" : [NSString stringWithFormat:@"本机 FPS   %.0f", deviceFps]];
    }
    if (items & ML_PERF_DROPS) {
        [lines addObject:drops < 0 ? @"网络丢帧   --" : [NSString stringWithFormat:@"网络丢帧   %.1f%%", drops]];
    }
    if (items & ML_PERF_CPU) {
        float cpu = MLXAppCpuPercent();
        [lines addObject:cpu < 0 ? @"本机 CPU   --" : [NSString stringWithFormat:@"本机 CPU   %.0f%%", cpu]];
    }
    if (items & ML_PERF_VIDEO) {
        NSString* info = self.streamInfo != nil ? self.streamInfo() : @"";
        [lines addObject:_ultra ? [info stringByAppendingString:@" · 超低延迟"] : info];
    }
    _label.text = [lines componentsJoinedByString:@"\n"];
    [self setNeedsLayout];
}

- (void)layoutSubviews {
    [super layoutSubviews];
    UIView* host = self.superview;
    if (host == nil) {
        return;
    }
    CGSize size = [_label sizeThatFits:CGSizeMake(host.bounds.size.width / 2, CGFLOAT_MAX)];
    // Below the clock / battery line when that is on
    CGFloat top = (MLClockOn() || MLBatteryOn()) ? 10 + MLXStatusHeight + 4 : 10;
    CGRect frame = CGRectMake(10, top, ceil(size.width) + 16, ceil(size.height) + 10);
    if (@available(iOS 11.0, *)) {
        frame.origin.x += host.safeAreaInsets.left;
        frame.origin.y += host.safeAreaInsets.top;
    }
    if (!CGRectEqualToRect(self.frame, frame)) {
        self.frame = frame;
    }
    _label.frame = CGRectMake(8, 5, ceil(size.width), ceil(size.height));
}

@end

#pragma mark - Gyro

// The host asks for motion data of a gamepad: StreamFrameViewController posts
// this with @"controller", @"type" and @"rate" (0 = stop).
static NSString* const MLXMotionStateNotification = @"MLXMotionStateNotification";

// Gyro aim: turning the iPad moves the mouse, so it works in every PC game that
// aims with the mouse (Genshin and others). Gamepad motion: the PlayStation pad
// the PC sees reports the iPad's real gyro and accelerometer.
@interface MLXGyro : NSObject
- (void)refresh;   // start or stop as the settings say
- (void)stop;
@end

@implementation MLXGyro {
    CMMotionManager* _motion;
    NSOperationQueue* _queue;
    volatile NSInteger _orientation;
    NSInteger _mode;
    float _scale;
    BOOL _invert;
    double _remX, _remY;
    volatile int _motionController;
    volatile BOOL _wantGyro, _wantAccel;
    int _retryTicks;
    id _orientationObserver, _motionObserver;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _motionController = -1;
        __weak MLXGyro* weakSelf = self;
        _orientationObserver = [[NSNotificationCenter defaultCenter]
            addObserverForName:UIApplicationDidChangeStatusBarOrientationNotification object:nil
                         queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification* note) {
            [weakSelf readOrientation];
        }];
        _motionObserver = [[NSNotificationCenter defaultCenter]
            addObserverForName:MLXMotionStateNotification object:nil queue:nil usingBlock:^(NSNotification* note) {
            [weakSelf hostWantsMotion:note.userInfo];
        }];
    }
    return self;
}

- (void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:_orientationObserver];
    [[NSNotificationCenter defaultCenter] removeObserver:_motionObserver];
    [_motion stopDeviceMotionUpdates];
}

- (void)readOrientation {
    _orientation = [UIApplication sharedApplication].statusBarOrientation;
}

- (void)hostWantsMotion:(NSDictionary*)info {
    int controller = [info[@"controller"] intValue];
    int type = [info[@"type"] intValue];
    BOOL on = [info[@"rate"] intValue] > 0;
    _motionController = controller;
    if (type == LI_MOTION_TYPE_GYRO) {
        _wantGyro = on;
    }
    else if (type == LI_MOTION_TYPE_ACCEL) {
        _wantAccel = on;
    }
}

- (void)refresh {
    _mode = MLGyroMode();
    _scale = 10.0f * MLGyroSensitivity();     // mouse counts per degree turned
    _invert = MLBoolSetting(ML_GYRO_INVERT_KEY, NO);
    [self readOrientation];
    if (_mode == 0) {
        [_motion stopDeviceMotionUpdates];
        return;
    }
    if (_motion == nil) {
        _motion = [[CMMotionManager alloc] init];
        _queue = [[NSOperationQueue alloc] init];
        _queue.maxConcurrentOperationCount = 1;
        _queue.qualityOfService = NSQualityOfServiceUserInteractive;
    }
    if (!_motion.deviceMotionAvailable) {
        Log(LOG_W, @"Touch mod: this device has no gyro");
        return;
    }
    if (_mode == 2) {
        // Make sure the PC has the PlayStation pad with motion sensors
        MLXSendPadState();
    }
    if (_motion.deviceMotionActive) {
        return;
    }
    _remX = _remY = 0;
    _motion.deviceMotionUpdateInterval = 1.0 / 100.0;
    __weak MLXGyro* weakSelf = self;
    [_motion startDeviceMotionUpdatesToQueue:_queue withHandler:^(CMDeviceMotion* data, NSError* error) {
        if (data != nil) {
            [weakSelf handle:data];
        }
    }];
}

- (void)stop {
    [_motion stopDeviceMotionUpdates];
    _motionController = -1;
    _wantGyro = _wantAccel = NO;
}

- (void)handle:(CMDeviceMotion*)data {
    // The screen's right and up directions in the device's own axes
    // (device: x to the right, y to the top, z out of the glass, held upright)
    double rx, ry, ux, uy;
    switch (_orientation) {
        case UIInterfaceOrientationLandscapeLeft:      rx = 0;  ry = 1;  ux = -1; uy = 0;  break;
        case UIInterfaceOrientationLandscapeRight:     rx = 0;  ry = -1; ux = 1;  uy = 0;  break;
        case UIInterfaceOrientationPortraitUpsideDown: rx = -1; ry = 0;  ux = 0;  uy = -1; break;
        default:                                       rx = 1;  ry = 0;  ux = 0;  uy = 1;  break;
    }
    const double deg = 180.0 / M_PI;
    CMRotationRate r = data.rotationRate;                // rad/s, drift-corrected
    double pitch = (r.x * rx + r.y * ry) * deg;          // about the screen's left-right line
    double yaw = (r.x * ux + r.y * uy) * deg;            // about the screen's up-down line
    double roll = r.z * deg;

    if (_mode == 1) {
        // Small shakes of the hand are ignored
        if (fabs(yaw) < 0.8) yaw = 0;
        if (fabs(pitch) < 0.8) pitch = 0;
        double dt = 1.0 / 100.0;
        _remX += -yaw * dt * _scale;                     // turn right -> look right
        _remY += -pitch * dt * _scale * (_invert ? -1 : 1); // tilt top back -> look up
        int dx = (int)_remX, dy = (int)_remY;
        if (dx != 0 || dy != 0) {
            _remX -= dx;
            _remY -= dy;
            LiSendMouseMoveEvent((short)dx, (short)dy);
        }
    }
    else if (_mode == 2 && _motionController < 0) {
        // The PC hasn't asked for motion yet: once a second make sure the
        // PlayStation pad is there (the first try can come before the
        // connection is up)
        if (++_retryTicks >= 100) {
            _retryTicks = 0;
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!mlxPadArrived) {
                    MLXSendPadState();
                }
            });
        }
    }
    else if (_mode == 2) {
        // SDL's gamepad axes: x right, y up, z towards the player
        uint8_t pad = (uint8_t)_motionController;
        if (_wantGyro) {
            LiSendControllerMotionEvent(pad, LI_MOTION_TYPE_GYRO, (float)pitch, (float)yaw, (float)roll);
        }
        if (_wantAccel) {
            // iOS reports gravity pointing down in g; SDL wants m/s² pointing up
            const double g = -9.80665;
            double ax = data.gravity.x + data.userAcceleration.x;
            double ay = data.gravity.y + data.userAcceleration.y;
            double az = data.gravity.z + data.userAcceleration.z;
            LiSendControllerMotionEvent(pad, LI_MOTION_TYPE_ACCEL,
                                        (float)((ax * rx + ay * ry) * g),
                                        (float)((ax * ux + ay * uy) * g),
                                        (float)(az * g));
        }
    }
}

@end

#pragma mark - Edge handle and side bar

@interface MLXSideBar : UIView
// Supplied by StreamView
@property (nonatomic, copy) void (^toggleKeyboard)(void);
@property (nonatomic, copy) void (^glassKeyboard)(void);
@property (nonatomic, copy) void (^endStream)(void);
@property (nonatomic, copy) void (^reconnect)(int width, int height, int fps, int kbps);
@property (nonatomic, copy) NSString* (^streamInfo)(void);
@property (nonatomic, copy) CGSize (^currentSize)(void);
@property (nonatomic, copy) int (^currentFps)(void);
@property (nonatomic, copy) int (^currentKbps)(void);
@property (nonatomic, weak) MLXCustomKeysView* customKeys;
@property (nonatomic, copy) void (^customKeysSwitched)(BOOL on);
@property (nonatomic, copy) void (^perfChanged)(void);
@property (nonatomic, copy) void (^fetchPcScreen)(void (^done)(NSInteger screens));  // real monitors on the PC, -1 = no helper
@property (nonatomic, copy) void (^statusChanged)(void);   // clock / battery at the top left switched
@property (nonatomic, copy) void (^gyroChanged)(void);
@property (nonatomic, copy) void (^handleLookChanged)(void);
// Control mode switched live from the side bar (ML_TOUCH_* value), and the mode in use now
@property (nonatomic, copy) void (^touchModeSwitched)(NSInteger mode);
@property (nonatomic, copy) NSInteger (^touchModeNow)(void);
- (void)applyHandleLook;
- (void)close;
- (void)stop;
@end

static NSString* const MLXHandleSideStore = @"mlHandleSide"; // 0 right, 1 left
static NSString* const MLXHandleYStore = @"mlHandleY";       // centre, fraction of the height

@implementation MLXSideBar {
    UIView* _handle;        // what is drawn
    UIView* _handleBar;
    BOOL _left;
    CGFloat _handleY;

    UIView* _panel;
    UIScrollView* _scroll;
    UILabel* _latency;
    UILabel* _info;
    MLXButton* _clock;
    MLXButton* _battery;
    MLXButton* _pcTile;
    NSInteger _pcScreens;      // -2 = not known yet
    BOOL _pcAsking;
    BOOL _open;
    NSTimer* _timer;

    // handle finger
    CGPoint _start;
    BOOL _moving;
    BOOL _swiped;
    NSTimer* _holdTimer;

    // Alt+Tab
    BOOL _altHeld;
    MLXButton* _altTab;
    MLXButton* _endButton;
    BOOL _endArmed;

    // picture page
    int _pickW, _pickH, _pickFps, _pickKbps, _pickFollow;
    BOOL _pickPS, _pickUltra;

    // gyro page: the mode the stream started with (gamepad motion needs a reconnect)
    NSInteger _gyroStartMode;
}

// Handle size follows the settings (line length / thickness); the touch area
// is always a bit larger than the line so it stays easy to catch
static inline CGFloat MLXHandleTouchWidth(void) { return MAX(34, MLHandleThick() + 28); }
static inline CGFloat MLXHandleTouchHeight(void) { return MAX(96, MLHandleLen() + 32); }

// Light fill with a dark outline and shadow: easy to see on bright and dark pictures
static inline void MLXStyleHandleBar(UIView* bar, UIColor* color) {
    bar.backgroundColor = [color colorWithAlphaComponent:MLHandleAlpha()];
    bar.layer.borderColor = [UIColor colorWithWhite:0.0 alpha:0.55].CGColor;
    bar.layer.borderWidth = 1;
    bar.layer.shadowColor = [UIColor blackColor].CGColor;
    bar.layer.shadowOpacity = 0.7;
    bar.layer.shadowRadius = 2.5;
    bar.layer.shadowOffset = CGSizeZero;
}

// Lays out the drawn line inside a handle's touch area
static inline void MLXLayoutHandleBar(UIView* bar, BOOL left) {
    CGFloat len = MLHandleLen(), thick = MLHandleThick();
    CGFloat tw = MLXHandleTouchWidth(), th = MLXHandleTouchHeight();
    // The line sits a little inside the edge, away from iOS's own edge swipe
    CGFloat x = left ? 9 : tw - 9 - thick;
    bar.frame = CGRectMake(x, (th - len) / 2, thick, len);
    bar.layer.cornerRadius = thick / 2;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [UIColor clearColor];
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        self.multipleTouchEnabled = NO;

        NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
        _gyroStartMode = MLGyroMode();
        _pcScreens = -2;
        _left = [d integerForKey:MLXHandleSideStore] == 1;
        _handleY = [d objectForKey:MLXHandleYStore] != nil ? [d doubleForKey:MLXHandleYStore] : 0.5;

        _handle = [[UIView alloc] init];
        _handle.userInteractionEnabled = NO;
        [self addSubview:_handle];
        _handleBar = [[UIView alloc] init];
        MLXStyleHandleBar(_handleBar, [UIColor whiteColor]);
        [_handle addSubview:_handleBar];

        _panel = [[UIView alloc] init];
        _panel.backgroundColor = [UIColor colorWithRed:0.06 green:0.07 blue:0.10 alpha:0.93];
        _panel.layer.cornerRadius = 20;
        _panel.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.08].CGColor;
        _panel.layer.borderWidth = 1;
        _panel.hidden = YES;
        [self addSubview:_panel];
        _scroll = [[UIScrollView alloc] init];
        _scroll.alwaysBounceVertical = YES;
        [_panel addSubview:_scroll];
    }
    return self;
}

#pragma mark Layout

- (CGFloat)panelWidth {
    return MIN(310, self.bounds.size.width - 70);
}

- (CGRect)handleRect {
    CGFloat w = self.bounds.size.width, h = self.bounds.size.height;
    CGFloat tw = MLXHandleTouchWidth(), th = MLXHandleTouchHeight();
    CGFloat cy = MAX(th / 2, MIN(h - th / 2, _handleY * h));
    CGFloat x = _left ? 0 : w - tw;
    return CGRectMake(x, cy - th / 2, tw, th);
}

- (CGRect)panelRectOpen:(BOOL)open {
    CGFloat w = self.bounds.size.width, h = self.bounds.size.height;
    CGFloat pw = [self panelWidth];
    CGFloat ph = MIN(h - 24, 700);
    CGFloat y = (h - ph) / 2;
    if (_left) {
        return CGRectMake(open ? 12 : -pw - 20, y, pw, ph);
    }
    return CGRectMake(open ? w - pw - 12 : w + 20, y, pw, ph);
}

- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_moving) {
        _handle.frame = [self handleRect];
    }
    MLXLayoutHandleBar(_handleBar, _left);
    _panel.frame = [self panelRectOpen:_open];
    _scroll.frame = _panel.bounds;
    if (_scroll.subviews.count == 0 || fabs(_scroll.contentSize.width - _panel.bounds.size.width) > 1) {
        [self showMainPage];
    }
}

// Closed: only the handle takes fingers, everything else goes to the game.
// Open: the bar takes them, and a touch anywhere else just closes it.
- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    if (self.hidden) {
        return nil;
    }
    if (_open) {
        UIView* hit = [super hitTest:point withEvent:event];
        return (hit != nil && [hit isDescendantOfView:_panel]) ? hit : self;
    }
    return CGRectContainsPoint(_handle.frame, point) ? self : nil;
}

#pragma mark Pages

- (void)clearPage {
    for (UIView* view in [_scroll.subviews copy]) {
        [view removeFromSuperview];
    }
    _altTab = nil;
    _pcTile = nil;
    _endButton = nil;
    _endArmed = NO;
}

- (UILabel*)addLabel:(NSString*)text y:(CGFloat)y size:(CGFloat)size bold:(BOOL)bold alpha:(CGFloat)alpha {
    UILabel* label = [[UILabel alloc] initWithFrame:CGRectMake(18, y, _panel.bounds.size.width - 36, size + 8)];
    label.text = text;
    label.textColor = [UIColor colorWithWhite:1.0 alpha:alpha];
    label.font = bold ? [UIFont boldSystemFontOfSize:size] : [UIFont systemFontOfSize:size];
    label.adjustsFontSizeToFitWidth = YES;
    label.minimumScaleFactor = 0.6;
    [_scroll addSubview:label];
    return label;
}

// Tiles in a grid of three; returns the y below them
- (CGFloat)addTiles:(NSArray<MLXButton*>*)tiles y:(CGFloat)y height:(CGFloat)tileH {
    CGFloat x0 = 14, gap = 10;
    CGFloat w = (_panel.bounds.size.width - x0 * 2 - gap * 2) / 3;
    for (NSUInteger i = 0; i < tiles.count; i++) {
        tiles[i].frame = CGRectMake(x0 + (i % 3) * (w + gap), y + (i / 3) * (tileH + gap), w, tileH);
        [_scroll addSubview:tiles[i]];
    }
    return y + ((tiles.count + 2) / 3) * (tileH + gap);
}

- (void)showMainPage {
    [self clearPage];
    __weak MLXSideBar* weakSelf = self;
    CGFloat pw = _panel.bounds.size.width;

    // Status
    [self addLabel:@"ML Touch" y:16 size:20 bold:YES alpha:1.0];
    _latency = [[UILabel alloc] initWithFrame:CGRectMake(pw - 128, 18, 110, 26)];
    _latency.textAlignment = NSTextAlignmentCenter;
    _latency.font = [UIFont boldSystemFontOfSize:13];
    _latency.textColor = [UIColor whiteColor];
    _latency.layer.cornerRadius = 13;
    _latency.clipsToBounds = YES;
    [_scroll addSubview:_latency];
    _info = [self addLabel:@"" y:46 size:12 bold:NO alpha:0.6];

    // Time and battery; a tap keeps that one at the top left of the picture (lit = kept)
    CGFloat clockW = 46, batteryW = 70;
    _battery = [MLXButton buttonTitled:@"" tapped:^{ [weakSelf toggleStatusKey:ML_BATTERY_ON_KEY]; }];
    _battery.frame = CGRectMake(pw - 18 - batteryW, 47, batteryW, 23);
    _battery.chosen = MLBatteryOn();
    _clock = [MLXButton buttonTitled:@"" tapped:^{ [weakSelf toggleStatusKey:ML_CLOCK_ON_KEY]; }];
    _clock.frame = CGRectMake(CGRectGetMinX(_battery.frame) - 6 - clockW, 47, clockW, 23);
    _clock.chosen = MLClockOn();
    for (MLXButton* chip in @[_clock, _battery]) {
        chip.titleLabel.font = [UIFont boldSystemFontOfSize:12];
        chip.titleLabel.numberOfLines = 1;
        chip.layer.cornerRadius = 11.5;
        chip.touchMargin = CGSizeMake(3, 11);
        [_scroll addSubview:chip];
    }
    CGRect infoFrame = _info.frame;
    infoFrame.size.width = CGRectGetMinX(_clock.frame) - 6 - infoFrame.origin.x;
    _info.frame = infoFrame;
    [self refreshStatus];

    // Control mode: real touch, mouse (click where touched), trackpad mouse or key layer.
    // Switches at once, no reconnect.
    [self addLabel:@"操作方式（随时切换，不用重连）" y:72 size:12 bold:NO alpha:0.6];
    NSInteger now = self.touchModeNow != nil ? self.touchModeNow() : MLSessionTouchMode();
    NSInteger keyMode = now == ML_TOUCH_KEYS_SHOOTER ? ML_TOUCH_KEYS_SHOOTER : ML_TOUCH_KEYS_ACTION;
    NSArray* modes = @[@[@"多点触控", @(ML_TOUCH_NATIVE)],
                       @[@"鼠标·点击", @(ML_TOUCH_ABSOLUTE)],
                       @[@"触控板", @(ML_TOUCH_TRACKPAD)],
                       @[@"触控板\n＋手柄", @(ML_TOUCH_TRACKPAD_PAD)],
                       @[@"按键层", @(keyMode)]];
    CGFloat mx0 = 14, mgap = 6;
    CGFloat mw = (pw - mx0 * 2 - mgap * (modes.count - 1)) / modes.count;
    for (NSUInteger i = 0; i < modes.count; i++) {
        NSInteger mode = [modes[i][1] integerValue];
        MLXButton* chip = [MLXButton buttonTitled:modes[i][0] tapped:^{
            if (weakSelf.touchModeSwitched != nil) {
                weakSelf.touchModeSwitched(mode);
            }
            [weakSelf showMainPage];
        }];
        chip.frame = CGRectMake(mx0 + i * (mw + mgap), 96, mw, 38);
        chip.titleLabel.font = [UIFont boldSystemFontOfSize:12];
        chip.chosen = (mode == now);
        [_scroll addSubview:chip];
    }

    CGFloat y = 146;
    MLXButton* keyboard = [MLXButton buttonTitled:@"⌨\n键盘" tapped:^{
        [weakSelf close];
        if (weakSelf.toggleKeyboard != nil) {
            weakSelf.toggleKeyboard();
        }
    }];
    keyboard.longPressed = ^{
        [weakSelf close];
        if (weakSelf.glassKeyboard != nil) {
            weakSelf.glassKeyboard();
        }
    };
    MLXButton* win = [MLXButton buttonTitled:@"⊞\nWin" tapped:^{ MLXSendCombo(@[@0x5B]); }];
    _altTab = [MLXButton buttonTitled:@"⇄\nAlt+Tab" tapped:^{ [weakSelf altTabTapped]; }];
    if (_altHeld) {
        _altTab.chosen = YES;
    }
    MLXButton* more = [MLXButton buttonTitled:@"⚡\n快捷键" tapped:^{ [weakSelf showShortcutPage]; }];
    MLXButton* picture = [MLXButton buttonTitled:@"▣\n画质" tapped:^{ [weakSelf showPicturePage]; }];
    MLXButton* custom = [MLXButton buttonTitled:@"✚\n自定义按键" tapped:nil];
    __weak MLXButton* weakCustom = custom;
    custom.tapped = ^{ [weakSelf toggleCustomKeys:weakCustom]; };
    custom.longPressed = ^{ [weakSelf editCustomKeys]; };
    custom.chosen = MLCustomKeysOn();
    MLXButton* gyro = [MLXButton buttonTitled:@"◎\n陀螺仪" tapped:nil];
    __weak MLXButton* weakGyro = gyro;
    gyro.tapped = ^{ [weakSelf toggleGyroAim:weakGyro]; };
    gyro.longPressed = ^{ [weakSelf showGyroPage]; };
    gyro.chosen = MLGyroMode() != 0;
    MLXButton* perf = [MLXButton buttonTitled:@"▤\n性能显示" tapped:^{ [weakSelf showPerfPage]; }];
    perf.chosen = MLPerfOn();
    MLXButton* handles = [MLXButton buttonTitled:@"⚙\n把手" tapped:^{ [weakSelf showHandlePage]; }];
    _pcTile = [MLXButton buttonTitled:@"" tapped:^{ [weakSelf togglePcScreen]; }];
    [self showPcTile];
    MLXButton* follow = [MLXButton buttonTitled:@"⛶ 跟随\n客户端分辨率" tapped:^{ [weakSelf toggleFollow]; }];
    follow.chosen = MLResFollow() == 1;
    y = [self addTiles:@[keyboard, win, _altTab, more, picture, custom, gyro, perf, handles, _pcTile, follow] y:y height:72];

    [self addLabel:@"键盘：长按 = 透明键盘 · 自定义按键：长按 = 编辑" y:y size:11 bold:NO alpha:0.45];
    y += 26;
    [self addLabel:@"Alt+Tab：连点切换窗口，停手 1 秒后松开" y:y size:11 bold:NO alpha:0.45];
    y += 26;
    [self addLabel:@"陀螺仪：点 = 开/关瞄准 · 长按 = 设置" y:y size:11 bold:NO alpha:0.45];
    y += 34;

    _endButton = [MLXButton buttonTitled:@"结束串流" tapped:^{ [weakSelf endTapped]; }];
    _endButton.backgroundColor = [UIColor colorWithRed:0.75 green:0.18 blue:0.16 alpha:0.9];
    _endButton.frame = CGRectMake(14, y, pw - 28, 48);
    [_scroll addSubview:_endButton];
    y += 64;

    _scroll.contentSize = CGSizeMake(pw, y);
}

- (void)addBackButton {
    __weak MLXSideBar* weakSelf = self;
    MLXButton* back = [MLXButton buttonTitled:@"‹ 返回" tapped:^{ [weakSelf showMainPage]; }];
    back.frame = CGRectMake(14, 14, 90, 36);
    back.layer.cornerRadius = 10;
    [_scroll addSubview:back];
}

- (void)showShortcutPage {
    [self clearPage];
    [self addBackButton];
    [self addLabel:@"快捷键" y:60 size:18 bold:YES alpha:1.0];
    NSArray* items = @[
        @[@"Esc", @[@0x1B]], @[@"Tab", @[@0x09]], @[@"Enter", @[@0x0D]],
        @[@"Delete", @[@0x2E]], @[@"Alt+F4\n关闭", @[@0xA4, @0x73]], @[@"Alt+Enter\n全屏", @[@0xA4, @0x0D]],
        @[@"复制\nCtrl+C", @[@0xA2, @0x43]], @[@"粘贴\nCtrl+V", @[@0xA2, @0x56]], @[@"剪切\nCtrl+X", @[@0xA2, @0x58]],
        @[@"全选\nCtrl+A", @[@0xA2, @0x41]], @[@"撤销\nCtrl+Z", @[@0xA2, @0x5A]], @[@"任务\n管理器", @[@0xA2, @0xA0, @0x1B]],
        @[@"显示\n桌面", @[@0x5B, @0x44]], @[@"截图", @[@0x5B, @0xA0, @0x53]], @[@"F11", @[@0x7A]],
    ];
    NSMutableArray* tiles = [[NSMutableArray alloc] init];
    for (NSArray* item in items) {
        NSArray* keys = item[1];
        [tiles addObject:[MLXButton buttonTitled:item[0] tapped:^{ MLXSendCombo(keys); }]];
    }
    CGFloat y = [self addTiles:tiles y:94 height:58];
    UILabel* note = [self addLabel:@"" y:y size:11 bold:NO alpha:0.45];
    note.numberOfLines = 0;
    note.text = @"Ctrl+Alt+Del 是 Windows 的安全键，任何远程软件都发不过去；要结束程序请用「任务管理器」。";
    note.frame = CGRectMake(18, y, _panel.bounds.size.width - 36, 44);
    _scroll.contentSize = CGSizeMake(_panel.bounds.size.width, y + 60);
    [_scroll setContentOffset:CGPointZero animated:NO];
}

#pragma mark Picture page

- (void)showPicturePage {
    CGSize size = self.currentSize != nil ? self.currentSize() : CGSizeMake(1920, 1080);
    _pickW = (int)size.width;
    _pickH = (int)size.height;
    _pickFps = self.currentFps != nil ? self.currentFps() : 60;
    _pickKbps = self.currentKbps != nil ? self.currentKbps() : 20000;
    _pickFollow = (int)MLResFollow();
    _pickPS = MLPadTypePS();
    _pickUltra = MLUltraLowLatency();
    [self buildPicturePage];
}

- (void)buildPicturePage {
    [self clearPage];
    [self addBackButton];
    __weak MLXSideBar* weakSelf = self;
    CGFloat pw = _panel.bounds.size.width;
    [self addLabel:@"画质（改完点「应用」，几秒内重新连上）" y:60 size:15 bold:YES alpha:1.0];

    CGSize device = MLDeviceStreamSize(), pc = MLPcStreamSize();
    NSArray* resolutions = @[
        @[[NSString stringWithFormat:@"跟随本机\n%d×%d", (int)device.width, (int)device.height], @(device.width), @(device.height), @1],
        @[[NSString stringWithFormat:@"跟随电脑\n%d×%d", (int)pc.width, (int)pc.height], @(pc.width), @(pc.height), @2],
        @[@"省电 4:3\n1440×1080", @1440, @1080, @0],
        @[@"1024×768", @1024, @768, @0],
        @[@"1280×720", @1280, @720, @0],
        @[@"2560×1440", @2560, @1440, @0],
    ];
    CGFloat y = 96;
    [self addLabel:@"分辨率" y:y size:13 bold:NO alpha:0.6];
    y += 24;
    NSMutableArray* chips = [[NSMutableArray alloc] init];
    for (NSArray* r in resolutions) {
        int w = [r[1] intValue], h = [r[2] intValue], follow = [r[3] intValue];
        MLXButton* chip = [MLXButton buttonTitled:r[0] tapped:^{
            [weakSelf pickWidth:w height:h follow:follow];
        }];
        chip.titleLabel.font = [UIFont boldSystemFontOfSize:12];
        chip.chosen = (w == _pickW && h == _pickH && (follow == 0 || follow == _pickFollow));
        [chips addObject:chip];
    }
    y = [self addTiles:chips y:y height:50];

    [self addLabel:@"帧率" y:y size:13 bold:NO alpha:0.6];
    y += 24;
    NSMutableArray* fpsChips = [[NSMutableArray alloc] init];
    for (NSNumber* fps in @[@30, @60]) {
        MLXButton* chip = [MLXButton buttonTitled:[NSString stringWithFormat:@"%@ FPS", fps] tapped:^{
            [weakSelf pickFps:[fps intValue]];
        }];
        chip.chosen = [fps intValue] == _pickFps;
        [fpsChips addObject:chip];
    }
    y = [self addTiles:fpsChips y:y height:40];

    UILabel* rateLabel = [self addLabel:[NSString stringWithFormat:@"码率：%.1f Mbps", _pickKbps / 1000.0] y:y size:13 bold:NO alpha:0.6];
    y += 26;
    UISlider* slider = [[UISlider alloc] initWithFrame:CGRectMake(18, y, pw - 36, 30)];
    slider.minimumValue = 2;
    slider.maximumValue = 80;
    slider.value = _pickKbps / 1000.0f;
    slider.minimumTrackTintColor = MLXAccent();
    __weak UILabel* weakRate = rateLabel;
    objc_setAssociatedObject(slider, "mlxRate", weakRate, OBJC_ASSOCIATION_ASSIGN);
    [slider addTarget:self action:@selector(rateMoved:) forControlEvents:UIControlEventValueChanged];
    [_scroll addSubview:slider];
    y += 40;
    [self addLabel:@"局域网玩音游：60 FPS、20–40 Mbps 比较稳" y:y size:11 bold:NO alpha:0.45];
    y += 30;

    CGFloat half = (pw - 38) / 2;
    [self addLabel:@"超低延迟模式（音游）" y:y size:13 bold:NO alpha:0.6];
    y += 24;
    MLXButton* ultraOff = [MLXButton buttonTitled:@"普通\n画面最顺" tapped:^{ [weakSelf pickUltra:NO]; }];
    MLXButton* ultraOn = [MLXButton buttonTitled:@"超低延迟\n画面一到就显示" tapped:^{ [weakSelf pickUltra:YES]; }];
    ultraOff.titleLabel.font = ultraOn.titleLabel.font = [UIFont boldSystemFontOfSize:12];
    ultraOff.chosen = !_pickUltra;
    ultraOn.chosen = _pickUltra;
    ultraOff.frame = CGRectMake(14, y, half, 50);
    ultraOn.frame = CGRectMake(24 + half, y, half, 50);
    [_scroll addSubview:ultraOff];
    [_scroll addSubview:ultraOn];
    y += 56;
    UILabel* ultraNote = [self addLabel:@"" y:y size:11 bold:NO alpha:0.45];
    ultraNote.numberOfLines = 0;
    ultraNote.text = @"超低延迟：不等屏幕刷新、不留缓冲帧、声音缓冲更短，固定 60 FPS。网络不稳时画面可能偶尔抖一下，清晰度不变。";
    ultraNote.frame = CGRectMake(18, y, pw - 36, 44);
    y += 52;

    [self addLabel:@"屏幕手柄 / 自定义手柄键在电脑上是" y:y size:13 bold:NO alpha:0.6];
    y += 24;
    MLXButton* xbox = [MLXButton buttonTitled:@"Xbox\nXInput（默认）" tapped:^{ [weakSelf pickPS:NO]; }];
    MLXButton* ps = [MLXButton buttonTitled:@"PlayStation\nDirectInput" tapped:^{ [weakSelf pickPS:YES]; }];
    xbox.titleLabel.font = ps.titleLabel.font = [UIFont boldSystemFontOfSize:12];
    xbox.chosen = !_pickPS;
    ps.chosen = _pickPS;
    xbox.frame = CGRectMake(14, y, half, 50);
    ps.frame = CGRectMake(24 + half, y, half, 50);
    [_scroll addSubview:xbox];
    [_scroll addSubview:ps];
    y += 64;

    MLXButton* apply = [MLXButton buttonTitled:@"应用并重新连接" tapped:^{ [weakSelf applyPicture]; }];
    apply.backgroundColor = MLXAccent();
    apply.frame = CGRectMake(14, y, pw - 28, 48);
    [_scroll addSubview:apply];
    y += 64;
    _scroll.contentSize = CGSizeMake(pw, y);
}

- (void)rateMoved:(UISlider*)slider {
    _pickKbps = (int)(roundf(slider.value * 2) / 2 * 1000);
    UILabel* label = objc_getAssociatedObject(slider, "mlxRate");
    label.text = [NSString stringWithFormat:@"码率：%.1f Mbps", _pickKbps / 1000.0];
}

- (void)pickWidth:(int)w height:(int)h follow:(int)follow {
    _pickW = w;
    _pickH = h;
    _pickFollow = follow;
    CGPoint offset = _scroll.contentOffset;
    [self buildPicturePage];
    _scroll.contentOffset = offset;
}

- (void)pickFps:(int)fps {
    _pickFps = fps;
    if (fps < 60) {
        _pickUltra = NO;   // ultra-low latency always runs at 60
    }
    CGPoint offset = _scroll.contentOffset;
    [self buildPicturePage];
    _scroll.contentOffset = offset;
}

- (void)pickPS:(BOOL)ps {
    _pickPS = ps;
    CGPoint offset = _scroll.contentOffset;
    [self buildPicturePage];
    _scroll.contentOffset = offset;
}

- (void)pickUltra:(BOOL)ultra {
    _pickUltra = ultra;
    if (ultra) {
        _pickFps = 60;   // more frames = less waiting for the next one
    }
    CGPoint offset = _scroll.contentOffset;
    [self buildPicturePage];
    _scroll.contentOffset = offset;
}

- (void)applyPicture {
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    [d setInteger:_pickFollow forKey:ML_RES_FOLLOW_KEY];
    [d setInteger:_pickPS ? 1 : 0 forKey:ML_PAD_TYPE_KEY];
    [d setBool:_pickUltra forKey:ML_ULTRA_LOW_KEY];
    if (_pickUltra && _pickFps < 60) {
        _pickFps = 60;
    }
    [self close];
    if (self.reconnect != nil) {
        self.reconnect(_pickW, _pickH, _pickFps, _pickKbps);
    }
}

#pragma mark Gyro page

- (void)toggleGyroAim:(MLXButton*)tile {
    NSInteger mode = MLGyroMode() != 0 ? 0 : 1;
    [[NSUserDefaults standardUserDefaults] setInteger:mode forKey:ML_GYRO_MODE_KEY];
    tile.chosen = mode != 0;
    if (self.gyroChanged != nil) {
        self.gyroChanged();
    }
}

- (void)showGyroPage {
    [self clearPage];
    [self addBackButton];
    __weak MLXSideBar* weakSelf = self;
    CGFloat pw = _panel.bounds.size.width;
    CGFloat half = (pw - 38) / 2;
    [self addLabel:@"陀螺仪" y:60 size:18 bold:YES alpha:1.0];

    NSInteger mode = MLGyroMode();
    NSArray* modes = @[@[@"关", @0], @[@"瞄准\n转动 = 鼠标", @1], @[@"体感手柄\nPS 陀螺仪", @2]];
    NSMutableArray* chips = [[NSMutableArray alloc] init];
    for (NSArray* m in modes) {
        NSInteger value = [m[1] integerValue];
        MLXButton* chip = [MLXButton buttonTitled:m[0] tapped:^{ [weakSelf pickGyroMode:value]; }];
        chip.titleLabel.font = [UIFont boldSystemFontOfSize:12];
        chip.chosen = value == mode;
        [chips addObject:chip];
    }
    CGFloat y = [self addTiles:chips y:94 height:54];

    UILabel* sensLabel = [self addLabel:[NSString stringWithFormat:@"灵敏度：%.1f", MLGyroSensitivity()] y:y size:13 bold:NO alpha:0.6];
    y += 26;
    UISlider* slider = [[UISlider alloc] initWithFrame:CGRectMake(18, y, pw - 36, 30)];
    slider.minimumValue = 0.2;
    slider.maximumValue = 4.0;
    slider.value = MLGyroSensitivity();
    slider.minimumTrackTintColor = MLXAccent();
    objc_setAssociatedObject(slider, "mlxSens", sensLabel, OBJC_ASSOCIATION_ASSIGN);
    [slider addTarget:self action:@selector(gyroSensMoved:) forControlEvents:UIControlEventValueChanged];
    [_scroll addSubview:slider];
    y += 44;

    BOOL invert = MLBoolSetting(ML_GYRO_INVERT_KEY, NO);
    MLXButton* normal = [MLXButton buttonTitled:@"上下正常" tapped:^{ [weakSelf pickGyroInvert:NO]; }];
    MLXButton* inverted = [MLXButton buttonTitled:@"上下反转" tapped:^{ [weakSelf pickGyroInvert:YES]; }];
    normal.titleLabel.font = inverted.titleLabel.font = [UIFont boldSystemFontOfSize:13];
    normal.chosen = !invert;
    inverted.chosen = invert;
    normal.frame = CGRectMake(14, y, half, 40);
    inverted.frame = CGRectMake(24 + half, y, half, 40);
    [_scroll addSubview:normal];
    [_scroll addSubview:inverted];
    y += 54;

    UILabel* note = [self addLabel:@"" y:y size:11 bold:NO alpha:0.5];
    note.numberOfLines = 0;
    note.text = @"瞄准：转动 iPad 就像移动鼠标，原神、鸣潮这类用鼠标转视角/瞄准的游戏都能用（原神拉弓瞄准最好用）。\n"
                @"体感手柄：电脑上会出现带陀螺仪的 PlayStation 手柄，只有本身支持手柄陀螺仪的游戏（或 Steam 输入）才会用到。";
    CGSize fit = [note sizeThatFits:CGSizeMake(pw - 36, CGFLOAT_MAX)];
    note.frame = CGRectMake(18, y, pw - 36, ceil(fit.height));
    y += ceil(fit.height) + 12;

    BOOL padChanged = (mode == 2) != (_gyroStartMode == 2);
    if (padChanged) {
        MLXButton* apply = [MLXButton buttonTitled:@"重新连接，让体感手柄生效" tapped:^{ [weakSelf reconnectSame]; }];
        apply.backgroundColor = MLXAccent();
        apply.frame = CGRectMake(14, y, pw - 28, 48);
        [_scroll addSubview:apply];
        y += 64;
    }
    _scroll.contentSize = CGSizeMake(pw, y);
    [_scroll setContentOffset:CGPointZero animated:NO];
}

- (void)pickGyroMode:(NSInteger)mode {
    [[NSUserDefaults standardUserDefaults] setInteger:mode forKey:ML_GYRO_MODE_KEY];
    if (self.gyroChanged != nil) {
        self.gyroChanged();
    }
    [self showGyroPage];
}

- (void)pickGyroInvert:(BOOL)invert {
    [[NSUserDefaults standardUserDefaults] setBool:invert forKey:ML_GYRO_INVERT_KEY];
    if (self.gyroChanged != nil) {
        self.gyroChanged();
    }
    CGPoint offset = _scroll.contentOffset;
    [self showGyroPage];
    _scroll.contentOffset = offset;
}

- (void)gyroSensMoved:(UISlider*)slider {
    float value = roundf(slider.value * 10) / 10;
    [[NSUserDefaults standardUserDefaults] setFloat:value forKey:ML_GYRO_SENS_KEY];
    UILabel* label = objc_getAssociatedObject(slider, "mlxSens");
    label.text = [NSString stringWithFormat:@"灵敏度：%.1f", value];
    if (self.gyroChanged != nil) {
        self.gyroChanged();
    }
}

- (void)reconnectSame {
    CGSize size = self.currentSize != nil ? self.currentSize() : CGSizeMake(1920, 1080);
    int fps = self.currentFps != nil ? self.currentFps() : 60;
    int kbps = self.currentKbps != nil ? self.currentKbps() : 20000;
    [self close];
    if (self.reconnect != nil) {
        self.reconnect((int)size.width, (int)size.height, fps, kbps);
    }
}

#pragma mark Handle page

- (void)applyHandleLook {
    MLXStyleHandleBar(_handleBar, [UIColor whiteColor]);
    if (!_moving) {
        _handle.frame = [self handleRect];
    }
    MLXLayoutHandleBar(_handleBar, _left);
}

- (UISlider*)addHandleSlider:(NSString*)title key:(NSString*)key value:(float)value min:(float)min max:(float)max
                      format:(NSString*)format y:(CGFloat*)y {
    CGFloat pw = _panel.bounds.size.width;
    UILabel* label = [self addLabel:[NSString stringWithFormat:format, title, value] y:*y size:13 bold:NO alpha:0.6];
    *y += 26;
    UISlider* slider = [[UISlider alloc] initWithFrame:CGRectMake(18, *y, pw - 36, 30)];
    slider.minimumValue = min;
    slider.maximumValue = max;
    slider.value = value;
    slider.minimumTrackTintColor = MLXAccent();
    slider.accessibilityIdentifier = key;
    objc_setAssociatedObject(slider, "mlxLabel", label, OBJC_ASSOCIATION_ASSIGN);
    objc_setAssociatedObject(slider, "mlxTitle", title, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(slider, "mlxFormat", format, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [slider addTarget:self action:@selector(handleSliderMoved:) forControlEvents:UIControlEventValueChanged];
    [_scroll addSubview:slider];
    *y += 42;
    return slider;
}

- (void)showHandlePage {
    [self clearPage];
    [self addBackButton];
    __weak MLXSideBar* weakSelf = self;
    CGFloat pw = _panel.bounds.size.width;
    CGFloat half = (pw - 38) / 2;
    [self addLabel:@"把手（白色 = 侧边栏，橙色 = 透明键盘）" y:60 size:15 bold:YES alpha:1.0];
    CGFloat y = 96;
    [self addHandleSlider:@"长度" key:ML_HANDLE_LEN_KEY value:MLHandleLen() min:30 max:160 format:@"%@：%.0f" y:&y];
    [self addHandleSlider:@"厚度" key:ML_HANDLE_THICK_KEY value:MLHandleThick() min:3 max:14 format:@"%@：%.0f" y:&y];
    [self addHandleSlider:@"不透明度" key:ML_HANDLE_ALPHA_KEY value:MLHandleAlpha() * 100 min:20 max:100 format:@"%@：%.0f%%" y:&y];

    [self addLabel:@"橙色键盘把手" y:y size:13 bold:NO alpha:0.6];
    y += 24;
    BOOL on = MLKbHandleOn();
    MLXButton* show = [MLXButton buttonTitled:@"显示" tapped:^{ [weakSelf setKbHandle:YES]; }];
    MLXButton* hide = [MLXButton buttonTitled:@"不显示" tapped:^{ [weakSelf setKbHandle:NO]; }];
    show.titleLabel.font = hide.titleLabel.font = [UIFont boldSystemFontOfSize:13];
    show.chosen = on;
    hide.chosen = !on;
    show.frame = CGRectMake(14, y, half, 40);
    hide.frame = CGRectMake(24 + half, y, half, 40);
    [_scroll addSubview:show];
    [_scroll addSubview:hide];
    y += 54;

    UILabel* note = [self addLabel:@"" y:y size:11 bold:NO alpha:0.5];
    note.numberOfLines = 0;
    note.text = @"两个把手用法一样：往屏幕里面滑 = 打开 / 收起，点一下不会触发；长按可以拖到任何高度，也能拖到另一边。\n"
                @"透明键盘：拖顶上的横条可以移到任何位置，「贴底」放回下面，「收起」或橙色把手可以快速隐藏。";
    CGSize fit = [note sizeThatFits:CGSizeMake(pw - 36, CGFLOAT_MAX)];
    note.frame = CGRectMake(18, y, pw - 36, ceil(fit.height));
    y += ceil(fit.height) + 16;
    _scroll.contentSize = CGSizeMake(pw, y);
    [_scroll setContentOffset:CGPointZero animated:NO];
}

- (void)handleSliderMoved:(UISlider*)slider {
    NSString* key = slider.accessibilityIdentifier;
    float value = roundf(slider.value);
    float stored = [key isEqualToString:ML_HANDLE_ALPHA_KEY] ? value / 100.0f : value;
    [[NSUserDefaults standardUserDefaults] setFloat:stored forKey:key];
    UILabel* label = objc_getAssociatedObject(slider, "mlxLabel");
    label.text = [NSString stringWithFormat:objc_getAssociatedObject(slider, "mlxFormat"),
                  objc_getAssociatedObject(slider, "mlxTitle"), value];
    [self applyHandleLook];
    if (self.handleLookChanged != nil) {
        self.handleLookChanged();
    }
}

- (void)setKbHandle:(BOOL)on {
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:ML_KB_HANDLE_KEY];
    if (self.handleLookChanged != nil) {
        self.handleLookChanged();
    }
    CGPoint offset = _scroll.contentOffset;
    [self showHandlePage];
    _scroll.contentOffset = offset;
}

#pragma mark Performance page

- (void)showPerfPage {
    [self clearPage];
    [self addBackButton];
    __weak MLXSideBar* weakSelf = self;
    CGFloat pw = _panel.bounds.size.width;
    CGFloat half = (pw - 38) / 2;
    [self addLabel:@"性能显示" y:60 size:18 bold:YES alpha:1.0];

    BOOL on = MLPerfOn();
    MLXButton* off = [MLXButton buttonTitled:@"关" tapped:^{ [weakSelf setPerfOn:NO]; }];
    MLXButton* show = [MLXButton buttonTitled:@"显示在左上角" tapped:^{ [weakSelf setPerfOn:YES]; }];
    off.titleLabel.font = show.titleLabel.font = [UIFont boldSystemFontOfSize:13];
    off.chosen = !on;
    show.chosen = on;
    off.frame = CGRectMake(14, 94, half, 44);
    show.frame = CGRectMake(24 + half, 94, half, 44);
    [_scroll addSubview:off];
    [_scroll addSubview:show];
    CGFloat y = 152;

    [self addLabel:@"要显示哪些（可以单独开关）" y:y size:13 bold:NO alpha:0.6];
    y += 24;
    NSInteger items = MLPerfItems();
    NSArray* list = @[
        @[@"网络延迟", @(ML_PERF_NET)], @[@"电脑处理", @(ML_PERF_HOST)], @[@"设备接收", @(ML_PERF_DEVICE)],
        @[@"总延迟", @(ML_PERF_TOTAL)], @[@"电脑 FPS", @(ML_PERF_HOST_FPS)], @[@"本机 FPS", @(ML_PERF_DEV_FPS)],
        @[@"网络丢帧", @(ML_PERF_DROPS)], @[@"本机 CPU", @(ML_PERF_CPU)], @[@"画质信息", @(ML_PERF_VIDEO)],
    ];
    NSMutableArray* chips = [[NSMutableArray alloc] init];
    for (NSArray* item in list) {
        NSInteger bit = [item[1] integerValue];
        MLXButton* chip = [MLXButton buttonTitled:item[0] tapped:^{ [weakSelf togglePerfItem:bit]; }];
        chip.titleLabel.font = [UIFont boldSystemFontOfSize:13];
        chip.chosen = (items & bit) != 0;
        [chips addObject:chip];
    }
    y = [self addTiles:chips y:y height:42];

    UILabel* note = [self addLabel:@"" y:y size:11 bold:NO alpha:0.5];
    note.numberOfLines = 0;
    note.text = @"网络延迟：iPad 和电脑之间来回一趟。\n电脑处理：电脑截屏 + 编码这一帧用的时间（电脑性能够不够就看它）。\n"
                @"设备接收：这一帧从开始收到交给解码器的时间。\n总延迟：以上加起来再加等屏幕刷新的时间，是估算。\n"
                @"电脑 FPS：电脑每秒送来多少帧；本机 FPS：iPad 每秒显示多少帧。\n"
                @"电脑的 CPU/显卡占用 Sunshine 不会传过来，所以没有。\n每秒只更新一次文字，几乎不占性能。";
    CGSize fit = [note sizeThatFits:CGSizeMake(pw - 36, CGFLOAT_MAX)];
    note.frame = CGRectMake(18, y, pw - 36, ceil(fit.height));
    y += ceil(fit.height) + 16;
    _scroll.contentSize = CGSizeMake(pw, y);
}

- (void)setPerfOn:(BOOL)on {
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:ML_PERF_ON_KEY];
    if (self.perfChanged != nil) {
        self.perfChanged();
    }
    [self showPerfPage];
}

- (void)togglePerfItem:(NSInteger)bit {
    NSInteger items = MLPerfItems() ^ bit;
    [[NSUserDefaults standardUserDefaults] setInteger:items forKey:ML_PERF_ITEMS_KEY];
    if (self.perfChanged != nil) {
        self.perfChanged();
    }
    CGPoint offset = _scroll.contentOffset;
    [self showPerfPage];
    _scroll.contentOffset = offset;
}

#pragma mark Buttons

- (void)refreshStatus {
    uint32_t rtt = 0, variance = 0;
    if (LiGetEstimatedRttInfo(&rtt, &variance)) {
        _latency.text = [NSString stringWithFormat:@"延迟 %u ms", rtt];
        _latency.backgroundColor = rtt < 30 ? [UIColor colorWithRed:0.12 green:0.55 blue:0.28 alpha:0.9]
                                 : rtt < 70 ? [UIColor colorWithRed:0.75 green:0.55 blue:0.10 alpha:0.9]
                                            : [UIColor colorWithRed:0.75 green:0.18 blue:0.16 alpha:0.9];
    }
    else {
        _latency.text = @"延迟 --";
        _latency.backgroundColor = MLXTileColor();
    }
    _info.text = self.streamInfo != nil ? self.streamInfo() : @"";
    NSString* clock = MLXClockText();
    if (![clock isEqualToString:[_clock titleForState:UIControlStateNormal]]) {
        [_clock setTitle:clock forState:UIControlStateNormal];
    }
    NSString* battery = MLXBatteryText();
    if (![battery isEqualToString:[_battery titleForState:UIControlStateNormal]]) {
        [_battery setTitle:battery forState:UIControlStateNormal];
    }
}

// Ask the PC how many real monitors it has; the tile stays grey until it answers
- (void)askPcScreen {
    if (_pcAsking || self.fetchPcScreen == nil) {
        return;
    }
    _pcAsking = YES;
    __weak MLXSideBar* weakSelf = self;
    self.fetchPcScreen(^(NSInteger screens) {
        MLXSideBar* strongSelf = weakSelf;
        if (strongSelf != nil) {
            strongSelf->_pcAsking = NO;
            strongSelf->_pcScreens = screens;
            [strongSelf showPcTile];
        }
    });
}

- (void)showPcTile {
    BOOL usable = _pcScreens > 0, on = MLPcScreenOn();
    NSString* state = _pcScreens == -2 ? @"检查中" : _pcScreens < 0 ? @"电脑没装助手" : _pcScreens == 0 ? @"没接屏幕" : on ? @"开" : @"关";
    [_pcTile setTitle:[@"电脑屏幕\n" stringByAppendingString:state] forState:UIControlStateNormal];
    _pcTile.enabled = usable;
    _pcTile.alpha = usable ? 1.0 : 0.4;
    _pcTile.chosen = usable && on;
}

- (void)togglePcScreen {
    BOOL on = !MLPcScreenOn();
    [[NSUserDefaults standardUserDefaults] setInteger:on ? 1 : 0 forKey:ML_PC_SCREEN_KEY];
    MLXSendPcScreen(on);
    [self showPcTile];
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(askPcScreen) object:nil];
    [self performSelector:@selector(askPcScreen) withObject:nil afterDelay:3.0];
}

// This device's resolution, or the PC's again. The stream reconnects by itself.
- (void)toggleFollow {
    BOOL client = MLResFollow() != 1;
    [[NSUserDefaults standardUserDefaults] setInteger:client ? 1 : 2 forKey:ML_RES_FOLLOW_KEY];
    CGSize size = client ? MLDeviceStreamSize() : MLPcStreamSize();
    int fps = self.currentFps != nil ? self.currentFps() : 60, kbps = self.currentKbps != nil ? self.currentKbps() : 20000;
    [self close];
    if (self.reconnect != nil) {
        self.reconnect((int)size.width, (int)size.height, fps, kbps);
    }
}

- (void)toggleStatusKey:(NSString*)key {
    [[NSUserDefaults standardUserDefaults] setBool:!MLBoolSetting(key, NO) forKey:key];
    _clock.chosen = MLClockOn();
    _battery.chosen = MLBatteryOn();
    if (self.statusChanged != nil) {
        self.statusChanged();
    }
}

- (void)altTabTapped {
    // First tap holds Alt and presses Tab; more taps move through the windows;
    // one second without a tap lets go of Alt and the picked window opens.
    if (!_altHeld) {
        _altHeld = YES;
        MLXSendKey(0xA4, YES, MODIFIER_ALT);
        _altTab.chosen = YES;
    }
    MLXSendKey(0x09, YES, MODIFIER_ALT);
    MLXSendKey(0x09, NO, MODIFIER_ALT);
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(altTabRelease) object:nil];
    [self performSelector:@selector(altTabRelease) withObject:nil afterDelay:1.0];
}

- (void)altTabRelease {
    if (_altHeld) {
        _altHeld = NO;
        MLXSendKey(0xA4, NO, 0);
        _altTab.chosen = NO;
    }
}

- (void)endTapped {
    // Two taps, so a stray finger can't end the stream
    if (!_endArmed) {
        _endArmed = YES;
        [_endButton setTitle:@"再点一次结束串流" forState:UIControlStateNormal];
        [self performSelector:@selector(disarmEnd) withObject:nil afterDelay:3.0];
        return;
    }
    [self close];
    if (self.endStream != nil) {
        self.endStream();
    }
}

- (void)disarmEnd {
    _endArmed = NO;
    [_endButton setTitle:@"结束串流" forState:UIControlStateNormal];
}

- (void)toggleCustomKeys:(MLXButton*)tile {
    BOOL on = !MLCustomKeysOn();
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:ML_CUSTOM_KEYS_KEY];
    tile.chosen = on;
    if (self.customKeysSwitched != nil) {
        self.customKeysSwitched(on);
    }
}

- (void)editCustomKeys {
    if (!MLCustomKeysOn()) {
        [[NSUserDefaults standardUserDefaults] setBool:YES forKey:ML_CUSTOM_KEYS_KEY];
        if (self.customKeysSwitched != nil) {
            self.customKeysSwitched(YES);
        }
    }
    [self close];
    self.customKeys.editing = YES;
}

#pragma mark Open / close

- (void)setOpen:(BOOL)open {
    if (open == _open) {
        return;
    }
    _open = open;
    if (open) {
        [self showMainPage];
        [self refreshStatus];
        [self askPcScreen];
        [_timer invalidate];
        _timer = [NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(refreshStatus) userInfo:nil repeats:YES];
        _panel.frame = [self panelRectOpen:NO];
        _panel.hidden = NO;
    }
    else {
        [_timer invalidate];
        _timer = nil;
    }
    // Only the panel moves (no fading over the video), which keeps the
    // picture from flickering on older iPads
    [UIView animateWithDuration:0.22 delay:0 options:UIViewAnimationOptionCurveEaseOut | UIViewAnimationOptionBeginFromCurrentState animations:^{
        self->_panel.frame = [self panelRectOpen:open];
        self->_handle.alpha = open ? 0 : 1;
    } completion:^(BOOL finished) {
        if (!self->_open) {
            self->_panel.hidden = YES;
        }
    }];
}

- (void)close {
    [self setOpen:NO];
}

- (void)stop {
    [_timer invalidate];
    _timer = nil;
    [_holdTimer invalidate];
    _holdTimer = nil;
    [NSObject cancelPreviousPerformRequestsWithTarget:self];
    [self altTabRelease];
}

#pragma mark Handle fingers

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    _start = [[touches anyObject] locationInView:self];
    _swiped = NO;
    _moving = NO;
    if (!_open) {
        [_holdTimer invalidate];
        _holdTimer = [NSTimer scheduledTimerWithTimeInterval:0.45 target:self selector:@selector(startMoving) userInfo:nil repeats:NO];
    }
}

- (void)startMoving {
    _holdTimer = nil;
    _moving = YES;
    // Show that the handle is picked up
    [UIView animateWithDuration:0.15 animations:^{
        self->_handleBar.backgroundColor = MLXAccent();
        self->_handle.transform = CGAffineTransformMakeScale(1.25, 1.25);
    }];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    CGPoint p = [[touches anyObject] locationInView:self];
    CGFloat dx = p.x - _start.x, dy = p.y - _start.y;
    if (_moving) {
        _handle.center = p;
        return;
    }
    if (!_open) {
        if (hypot(dx, dy) > 10) {
            [_holdTimer invalidate];
            _holdTimer = nil;
        }
        // Inwards = away from the handle's edge
        CGFloat inward = _left ? dx : -dx;
        if (!_swiped && inward > 28 && fabs(dy) < inward * 1.2) {
            _swiped = YES;
            [self setOpen:YES];
        }
    }
    else {
        CGFloat outward = _left ? -dx : dx;
        if (!_swiped && outward > 40) {
            _swiped = YES;
            [self setOpen:NO];
        }
    }
}

- (void)fingerDone:(CGPoint)p {
    [_holdTimer invalidate];
    _holdTimer = nil;
    if (_moving) {
        _moving = NO;
        _left = p.x < self.bounds.size.width / 2;
        _handleY = MAX(0.05, MIN(0.95, p.y / MAX(self.bounds.size.height, 1)));
        NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
        [d setInteger:_left ? 1 : 0 forKey:MLXHandleSideStore];
        [d setDouble:_handleY forKey:MLXHandleYStore];
        [UIView animateWithDuration:0.2 animations:^{
            MLXStyleHandleBar(self->_handleBar, [UIColor whiteColor]);
            self->_handle.transform = CGAffineTransformIdentity;
            self->_handle.frame = [self handleRect];
            [self setNeedsLayout];
            [self layoutIfNeeded];
        }];
        return;
    }
    // Open: a plain tap outside the bar closes it (and reaches nothing else)
    if (_open && !_swiped && hypot(p.x - _start.x, p.y - _start.y) < 12) {
        [self setOpen:NO];
    }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingerDone:[[touches anyObject] locationInView:self]];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingerDone:[[touches anyObject] locationInView:self]];
}

@end

#pragma mark - Keyboard handle (orange)

// Second edge handle, orange so it is never mistaken for the side bar's white
// one. Same gestures: swipe inwards = show / hide the see-through keyboard,
// a tap does nothing, long-press = drag it anywhere along either edge.
@interface MLXKbHandle : UIView
@property (nonatomic, copy) void (^toggled)(void);
- (void)applyLook;
- (void)stop;
@end

static NSString* const MLXKbHandleSideStore = @"mlKbHandleSide";
static NSString* const MLXKbHandleYStore = @"mlKbHandleY";

@implementation MLXKbHandle {
    UIView* _handle;
    UIView* _bar;
    UILabel* _icon;
    BOOL _left;
    CGFloat _y;
    CGPoint _start;
    BOOL _moving, _swiped;
    NSTimer* _holdTimer;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [UIColor clearColor];
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        self.multipleTouchEnabled = NO;
        NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
        // First time: same edge as the side bar's handle, lower down
        _left = [d objectForKey:MLXKbHandleSideStore] != nil ? [d integerForKey:MLXKbHandleSideStore] == 1
                                                              : [d integerForKey:MLXHandleSideStore] == 1;
        _y = [d objectForKey:MLXKbHandleYStore] != nil ? [d doubleForKey:MLXKbHandleYStore] : 0.78;
        _handle = [[UIView alloc] init];
        _handle.userInteractionEnabled = NO;
        [self addSubview:_handle];
        _bar = [[UIView alloc] init];
        [_handle addSubview:_bar];
        // A small keyboard mark next to the line says what this handle is for
        _icon = [[UILabel alloc] init];
        _icon.text = @"⌨";
        _icon.font = [UIFont systemFontOfSize:13];
        _icon.textAlignment = NSTextAlignmentCenter;
        _icon.textColor = [UIColor colorWithRed:1.0 green:0.62 blue:0.04 alpha:1.0];
        _icon.shadowColor = [UIColor blackColor];
        _icon.shadowOffset = CGSizeMake(0, 1);
        [_handle addSubview:_icon];
        [self applyLook];
    }
    return self;
}

- (CGRect)handleRect {
    CGFloat w = self.bounds.size.width, h = self.bounds.size.height;
    CGFloat tw = MLXHandleTouchWidth(), th = MLXHandleTouchHeight() + 18;
    CGFloat cy = MAX(th / 2, MIN(h - th / 2, _y * h));
    return CGRectMake(_left ? 0 : w - tw, cy - th / 2, tw, th);
}

- (void)applyLook {
    MLXStyleHandleBar(_bar, [UIColor colorWithRed:1.0 green:0.62 blue:0.04 alpha:1.0]);
    _icon.alpha = MAX(0.6, MLHandleAlpha());
    [self setNeedsLayout];
}

- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_moving) {
        _handle.transform = CGAffineTransformIdentity;
        _handle.frame = [self handleRect];
    }
    MLXLayoutHandleBar(_bar, _left);
    CGRect f = _bar.frame;
    f.origin.y += 9;
    _bar.frame = f;
    _icon.frame = CGRectMake(CGRectGetMidX(_bar.frame) - 10, CGRectGetMinY(_bar.frame) - 19, 20, 16);
}

- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    if (self.hidden) {
        return nil;
    }
    return CGRectContainsPoint(_handle.frame, point) ? self : nil;
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    _start = [[touches anyObject] locationInView:self];
    _swiped = NO;
    _moving = NO;
    [_holdTimer invalidate];
    _holdTimer = [NSTimer scheduledTimerWithTimeInterval:0.45 target:self selector:@selector(startMoving) userInfo:nil repeats:NO];
}

- (void)startMoving {
    _holdTimer = nil;
    _moving = YES;
    [UIView animateWithDuration:0.15 animations:^{
        self->_handle.transform = CGAffineTransformMakeScale(1.25, 1.25);
    }];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    CGPoint p = [[touches anyObject] locationInView:self];
    CGFloat dx = p.x - _start.x, dy = p.y - _start.y;
    if (_moving) {
        _handle.center = p;
        return;
    }
    if (hypot(dx, dy) > 10) {
        [_holdTimer invalidate];
        _holdTimer = nil;
    }
    CGFloat inward = _left ? dx : -dx;
    if (!_swiped && inward > 28 && fabs(dy) < inward * 1.2) {
        _swiped = YES;
        if (self.toggled != nil) {
            self.toggled();
        }
    }
}

- (void)fingerDone:(CGPoint)p {
    [_holdTimer invalidate];
    _holdTimer = nil;
    if (!_moving) {
        return;
    }
    _moving = NO;
    _left = p.x < self.bounds.size.width / 2;
    _y = MAX(0.05, MIN(0.95, p.y / MAX(self.bounds.size.height, 1)));
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    [d setInteger:_left ? 1 : 0 forKey:MLXKbHandleSideStore];
    [d setDouble:_y forKey:MLXKbHandleYStore];
    [UIView animateWithDuration:0.2 animations:^{
        self->_handle.transform = CGAffineTransformIdentity;
        self->_handle.frame = [self handleRect];
        [self setNeedsLayout];
        [self layoutIfNeeded];
    }];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingerDone:[[touches anyObject] locationInView:self]];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self fingerDone:[[touches anyObject] locationInView:self]];
}

- (void)stop {
    [_holdTimer invalidate];
    _holdTimer = nil;
}

@end
