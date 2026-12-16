//
//  MLStreamExtras.h
//  Moonlight (touch mod)
//
//  Things that work in every control mode during a stream:
//   - a thin see-through strip on the right edge; swipe it (or tap it) and a
//     shortcut panel slides out: keyboard, Windows key, Alt+F4, copy, paste,
//     Task Manager and more
//   - own on-screen keys (off by default): keyboard keys, mouse buttons or
//     gamepad buttons, added and moved wherever wanted
//   - a direct path for hardware keyboards on iOS 12 (off by default): every
//     key press and release goes to the PC the moment it happens, keys can be
//     held, and keyboard-mode Bluetooth pads work the same way
//
//  Like MLKeyOverlay.h, everything lives in this header and only StreamView.m
//  imports it, so the Xcode project needs no new file.
//

#import <UIKit/UIKit.h>
#import <GameController/GameController.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <Limelight.h>
#import "TemporarySettings.h"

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

#pragma mark - On-screen gamepad buttons

// The buttons of the own on-screen keys are one extra gamepad on the PC. It takes
// player 1 when no real pad is connected, otherwise the next free player.
static int mlxPadFlags;
static unsigned char mlxPadLT, mlxPadRT;

static inline void MLXSendPadState(void) {
    int physical = 0;
    for (GCController* controller in [GCController controllers]) {
        if (controller.extendedGamepad != nil) {
            physical++;
        }
    }
    short number = (short)MIN(physical, 3);
    short mask = (short)((1 << number) | ((1 << MIN(physical, 4)) - 1));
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

#pragma mark - Panel button

@interface MLXButton : UIButton
@property (nonatomic, copy) void (^tapped)(void);
@end

@implementation MLXButton

+ (MLXButton*)buttonTitled:(NSString*)title tapped:(void (^)(void))tapped {
    MLXButton* button = [MLXButton buttonWithType:UIButtonTypeCustom];
    [button setTitle:title forState:UIControlStateNormal];
    [button setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
    [button setTitleColor:[UIColor colorWithWhite:1.0 alpha:0.5] forState:UIControlStateHighlighted];
    button.titleLabel.font = [UIFont boldSystemFontOfSize:15];
    button.titleLabel.adjustsFontSizeToFitWidth = YES;
    button.titleLabel.minimumScaleFactor = 0.6;
    button.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.14];
    button.layer.cornerRadius = 10;
    button.tapped = tapped;
    [button addTarget:button action:@selector(fire) forControlEvents:UIControlEventTouchUpInside];
    return button;
}

- (void)fire {
    if (self.tapped != nil) {
        self.tapped();
    }
}

@end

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
        self.layer.zPosition = 1100;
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
    key.nx = 0.5 + 0.04 * (CGFloat)((_keys.count - 1) % 5) - 0.08;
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
        border = key == _selected ? [UIColor colorWithRed:0.3 green:0.85 blue:1.0 alpha:1.0]
                                  : [UIColor colorWithRed:1.0 green:0.85 blue:0.2 alpha:0.9];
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
    _bar.frame = CGRectMake((w - 640) / 2, 16, 640, 44);
    _hint.frame = CGRectMake(0, 70, w, 22);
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
    NSArray* titles = @[@"＋键盘/鼠标键", @"＋手柄键", @"变大", @"变小", @"删除", @"完成"];
    CGFloat x = 0;
    CGFloat widths[] = {130, 100, 80, 80, 90, 100};
    __weak MLXCustomKeysView* weakSelf = self;
    for (NSUInteger i = 0; i < titles.count; i++) {
        NSUInteger which = i;
        MLXButton* button = [MLXButton buttonTitled:titles[i] tapped:^{
            [weakSelf barTapped:which];
        }];
        button.frame = CGRectMake(x, 0, widths[i], 44);
        button.backgroundColor = which == 5 ? [UIColor colorWithRed:0.15 green:0.5 blue:0.9 alpha:0.9]
                                            : [UIColor colorWithWhite:0.15 alpha:0.9];
        [_bar addSubview:button];
        x += widths[i] + 10;
    }
    [self addSubview:_bar];

    _hint = [[UILabel alloc] init];
    _hint.text = @"拖动按键放到想要的位置 · 点一下选中（蓝框）再按变大/变小/删除";
    _hint.textAlignment = NSTextAlignmentCenter;
    _hint.textColor = [UIColor colorWithWhite:1.0 alpha:0.8];
    _hint.font = [UIFont systemFontOfSize:14];
    _hint.userInteractionEnabled = NO;
    [self addSubview:_hint];
}

- (void)barTapped:(NSUInteger)which {
    switch (which) {
        case 0: [self showPicker:MLX_TYPE_KEY]; break;
        case 1: [self showPicker:MLX_TYPE_PAD]; break;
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

#pragma mark Picker

- (void)showPicker:(NSInteger)type {
    NSArray* items;
    if (type == MLX_TYPE_PAD) {
        items = @[@[@"A", @(A_FLAG)], @[@"B", @(B_FLAG)], @[@"X", @(X_FLAG)], @[@"Y", @(Y_FLAG)],
                  @[@"LB", @(LB_FLAG)], @[@"RB", @(RB_FLAG)], @[@"LT", @(MLX_PAD_LT)], @[@"RT", @(MLX_PAD_RT)],
                  @[@"↑", @(UP_FLAG)], @[@"↓", @(DOWN_FLAG)], @[@"←", @(LEFT_FLAG)], @[@"→", @(RIGHT_FLAG)],
                  @[@"Start", @(PLAY_FLAG)], @[@"Back", @(BACK_FLAG)], @[@"L3", @(LS_CLK_FLAG)], @[@"R3", @(RS_CLK_FLAG)],
                  @[@"Home", @(SPECIAL_FLAG)]];
    }
    else {
        NSMutableArray* list = [[NSMutableArray alloc] init];
        [list addObjectsFromArray:@[@[@"左键", @(MLX_MOUSE_LEFT)], @[@"右键", @(MLX_MOUSE_RIGHT)], @[@"中键", @(MLX_MOUSE_MIDDLE)],
                                    @[@"空格", @0x20], @[@"Enter", @0x0D], @[@"Esc", @0x1B], @[@"Tab", @0x09],
                                    @[@"Shift", @0xA0], @[@"Ctrl", @0xA2], @[@"Alt", @0xA4], @[@"Win", @0x5B],
                                    @[@"⌫", @0x08], @[@"Del", @0x2E],
                                    @[@"↑", @0x26], @[@"↓", @0x28], @[@"←", @0x25], @[@"→", @0x27]]];
        for (unichar c = 'A'; c <= 'Z'; c++) {
            [list addObject:@[[NSString stringWithCharacters:&c length:1], @(c)]];
        }
        for (unichar c = '0'; c <= '9'; c++) {
            [list addObject:@[[NSString stringWithCharacters:&c length:1], @(c)]];
        }
        for (int f = 1; f <= 12; f++) {
            [list addObject:@[[NSString stringWithFormat:@"F%d", f], @(0x6F + f)]];
        }
        items = list;
    }

    UIView* shade = [[UIView alloc] initWithFrame:self.bounds];
    shade.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    shade.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.6];

    CGFloat boxW = MIN(self.bounds.size.width - 40, 680);
    CGFloat boxH = MIN(self.bounds.size.height - 60, 470);
    UIView* box = [[UIView alloc] initWithFrame:CGRectMake((self.bounds.size.width - boxW) / 2, (self.bounds.size.height - boxH) / 2, boxW, boxH)];
    box.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin | UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleBottomMargin;
    box.backgroundColor = [UIColor colorWithWhite:0.10 alpha:0.96];
    box.layer.cornerRadius = 14;
    [shade addSubview:box];

    UILabel* title = [[UILabel alloc] initWithFrame:CGRectMake(16, 10, boxW - 140, 34)];
    title.text = type == MLX_TYPE_PAD ? @"选一个手柄按键" : @"选一个键盘 / 鼠标按键";
    title.textColor = [UIColor whiteColor];
    title.font = [UIFont boldSystemFontOfSize:17];
    [box addSubview:title];

    __weak UIView* weakShade = shade;
    MLXButton* cancel = [MLXButton buttonTitled:@"取消" tapped:^{
        [weakShade removeFromSuperview];
    }];
    cancel.frame = CGRectMake(boxW - 106, 10, 90, 34);
    [box addSubview:cancel];

    UIScrollView* scroll = [[UIScrollView alloc] initWithFrame:CGRectMake(12, 54, boxW - 24, boxH - 66)];
    [box addSubview:scroll];
    CGFloat cell = 74, gap = 8;
    NSInteger perRow = MAX(1, (NSInteger)((scroll.bounds.size.width + gap) / (cell + gap)));
    __weak MLXCustomKeysView* weakSelf = self;
    for (NSUInteger i = 0; i < items.count; i++) {
        NSArray* item = items[i];
        NSString* name = item[0];
        NSInteger code = [item[1] integerValue];
        MLXButton* button = [MLXButton buttonTitled:name tapped:^{
            [weakSelf addKeyType:type code:code title:name];
            [weakShade removeFromSuperview];
        }];
        button.frame = CGRectMake((i % perRow) * (cell + gap), (i / perRow) * (48 + gap), cell, 48);
        [scroll addSubview:button];
    }
    NSInteger rows = (items.count + perRow - 1) / perRow;
    scroll.contentSize = CGSizeMake(scroll.bounds.size.width, rows * (48 + gap));
    [self addSubview:shade];
}

@end

#pragma mark - Right-edge strip and shortcut panel

@interface MLXEdgePanel : UIView
// Supplied by StreamView
@property (nonatomic, copy) void (^toggleKeyboard)(void);
@property (nonatomic, weak) MLXCustomKeysView* customKeys;
@property (nonatomic, copy) void (^customKeysSwitched)(BOOL on);
- (void)close;
@end

@implementation MLXEdgePanel {
    UIView* _strip;
    UIView* _grip;
    UIView* _shade;
    UIView* _panel;
    UIScrollView* _scroll;
    BOOL _open;
    CGFloat _startX;
    MLXButton* _customToggle;
}

static const CGFloat MLXStripWidth = 22;
static const CGFloat MLXPanelWidth = 300;

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [UIColor clearColor];
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        self.layer.zPosition = 1200;
        self.multipleTouchEnabled = NO;

        _strip = [[UIView alloc] init];
        _strip.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.06];
        _strip.userInteractionEnabled = NO;
        [self addSubview:_strip];
        _grip = [[UIView alloc] init];
        _grip.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.35];
        _grip.layer.cornerRadius = 2.5;
        _grip.userInteractionEnabled = NO;
        [self addSubview:_grip];

        _shade = [[UIView alloc] init];
        _shade.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.25];
        _shade.alpha = 0;
        _shade.userInteractionEnabled = NO;
        [self addSubview:_shade];

        _panel = [[UIView alloc] init];
        _panel.backgroundColor = [UIColor colorWithWhite:0.08 alpha:0.88];
        _panel.layer.cornerRadius = 16;
        [self addSubview:_panel];
        _scroll = [[UIScrollView alloc] init];
        [_panel addSubview:_scroll];
        [self buildButtons];
    }
    return self;
}

- (void)buildButtons {
    __weak MLXEdgePanel* weakSelf = self;
    NSMutableArray<MLXButton*>* buttons = [[NSMutableArray alloc] init];
    void (^add)(NSString*, void (^)(void)) = ^(NSString* title, void (^action)(void)) {
        [buttons addObject:[MLXButton buttonTitled:title tapped:action]];
    };
    void (^combo)(NSString*, NSArray<NSNumber*>*) = ^(NSString* title, NSArray<NSNumber*>* keys) {
        add(title, ^{ MLXSendCombo(keys); });
    };

    add(@"⌨ 键盘", ^{
        [weakSelf close];
        if (weakSelf.toggleKeyboard != nil) {
            weakSelf.toggleKeyboard();
        }
    });
    combo(@"⊞ Win", @[@0x5B]);
    combo(@"Esc", @[@0x1B]);
    combo(@"Tab", @[@0x09]);
    combo(@"Enter", @[@0x0D]);
    combo(@"Delete", @[@0x2E]);
    combo(@"Alt+Tab 切换", @[@0xA4, @0x09]);
    combo(@"Alt+F4 关闭", @[@0xA4, @0x73]);
    combo(@"复制 Ctrl+C", @[@0xA2, @0x43]);
    combo(@"粘贴 Ctrl+V", @[@0xA2, @0x56]);
    combo(@"剪切 Ctrl+X", @[@0xA2, @0x58]);
    combo(@"全选 Ctrl+A", @[@0xA2, @0x41]);
    combo(@"撤销 Ctrl+Z", @[@0xA2, @0x5A]);
    combo(@"任务管理器", @[@0xA2, @0xA0, @0x1B]);
    combo(@"显示桌面", @[@0x5B, @0x44]);
    combo(@"截图 Win+Shift+S", @[@0x5B, @0xA0, @0x53]);
    combo(@"全屏 Alt+Enter", @[@0xA4, @0x0D]);
    combo(@"F11", @[@0x7A]);

    _customToggle = [MLXButton buttonTitled:@"" tapped:^{
        [weakSelf toggleCustomKeys];
    }];
    [buttons addObject:_customToggle];
    add(@"编辑自定义按键", ^{
        [weakSelf close];
        [weakSelf editCustomKeys];
    });
    [self refreshCustomToggle];

    CGFloat x0 = 14, y = 14, gap = 10;
    CGFloat w = (MLXPanelWidth - x0 * 2 - gap) / 2;
    for (NSUInteger i = 0; i < buttons.count; i++) {
        MLXButton* button = buttons[i];
        button.frame = CGRectMake(x0 + (i % 2) * (w + gap), y + (i / 2) * (46 + gap), w, 46);
        [_scroll addSubview:button];
    }
    CGFloat bottom = y + ((buttons.count + 1) / 2) * (46 + gap);

    UILabel* note = [[UILabel alloc] initWithFrame:CGRectMake(x0, bottom, MLXPanelWidth - x0 * 2, 54)];
    note.numberOfLines = 0;
    note.font = [UIFont systemFontOfSize:12];
    note.textColor = [UIColor colorWithWhite:1.0 alpha:0.55];
    note.text = @"Ctrl+Alt+Del 是 Windows 的安全键，任何远程软件都发不过去；要结束程序请用「任务管理器」。";
    [_scroll addSubview:note];
    _scroll.contentSize = CGSizeMake(MLXPanelWidth, CGRectGetMaxY(note.frame) + 12);
}

- (void)refreshCustomToggle {
    BOOL on = MLCustomKeysOn();
    [_customToggle setTitle:on ? @"自定义按键：开" : @"自定义按键：关" forState:UIControlStateNormal];
    _customToggle.backgroundColor = on ? [UIColor colorWithRed:0.15 green:0.55 blue:0.30 alpha:0.9]
                                       : [UIColor colorWithWhite:1.0 alpha:0.14];
}

- (void)toggleCustomKeys {
    BOOL on = !MLCustomKeysOn();
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:ML_CUSTOM_KEYS_KEY];
    [self refreshCustomToggle];
    if (self.customKeysSwitched != nil) {
        self.customKeysSwitched(on);
    }
}

- (void)editCustomKeys {
    if (!MLCustomKeysOn()) {
        [self toggleCustomKeys];
    }
    self.customKeys.editing = YES;
}

- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat w = self.bounds.size.width;
    CGFloat h = self.bounds.size.height;
    _strip.frame = CGRectMake(w - MLXStripWidth, 0, MLXStripWidth, h);
    _grip.frame = CGRectMake(w - MLXStripWidth / 2 - 2.5, h / 2 - 30, 5, 60);
    _shade.frame = self.bounds;
    CGFloat ph = MIN(h - 40, 620);
    _panel.frame = CGRectMake(_open ? w - MLXPanelWidth - 12 : w + 10, (h - ph) / 2, MLXPanelWidth, ph);
    _scroll.frame = _panel.bounds;
}

// Closed: only the strip takes fingers. Open: the panel takes them, and a touch
// anywhere else closes it without reaching the game.
- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    if (self.hidden) {
        return nil;
    }
    if (_open) {
        UIView* hit = [super hitTest:point withEvent:event];
        return (hit != nil && [hit isDescendantOfView:_panel]) ? hit : self;
    }
    return point.x >= self.bounds.size.width - MLXStripWidth ? self : nil;
}

- (void)setOpen:(BOOL)open {
    _open = open;
    [UIView animateWithDuration:0.22 animations:^{
        self->_shade.alpha = open ? 1 : 0;
        self->_strip.alpha = open ? 0 : 1;
        self->_grip.alpha = open ? 0 : 1;
        [self setNeedsLayout];
        [self layoutIfNeeded];
    }];
}

- (void)close {
    if (_open) {
        [self setOpen:NO];
    }
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    _startX = [[touches anyObject] locationInView:self].x;
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    CGFloat x = [[touches anyObject] locationInView:self].x;
    if (!_open && _startX - x > 24) {
        [self setOpen:YES];
        _startX = -10000;  // one open per swipe
    }
    else if (_open && x - _startX > 40) {
        [self setOpen:NO];
        _startX = 10000;
    }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    CGFloat x = [[touches anyObject] locationInView:self].x;
    if (fabs(x - _startX) < 10) {
        // A plain tap: on the strip it opens, outside the open panel it closes
        [self setOpen:!_open];
    }
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
}

@end
