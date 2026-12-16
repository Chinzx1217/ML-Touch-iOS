//
//  MLKeyOverlay.h
//  Moonlight (touch mod)
//
//  An on-screen key layer for games that have no touch UI on the PC:
//  a left stick that presses WASD, buttons that press keyboard keys or mouse
//  buttons, and the rest of the screen moves the mouse (drag = look around,
//  quick tap = left click).
//
//  The whole class lives in this header on purpose: it is imported by
//  StreamView.m only, so no new file has to be registered in the Xcode project.
//  (Other files reach the layout editor at the end by name, see
//  SettingsViewController.m; importing this header twice would define the
//  classes twice.)
//
//  Nothing but the game keys is drawn over the stream: button positions are
//  edited from the settings page, and the keyboard opens with a five-finger tap.
//

#import <UIKit/UIKit.h>
#include <Limelight.h>

#define ML_LAYOUT_ACTION  0  // third-person action games (Genshin PC keys)
#define ML_LAYOUT_SHOOTER 1  // first/third-person shooters

// Button codes: positive = Windows virtual key, negative = the items below
#define ML_CODE_MOUSE_LEFT   (-1)
#define ML_CODE_MOUSE_RIGHT  (-2)
#define ML_CODE_MOUSE_MIDDLE (-3)

#import "TemporarySettings.h"  // sensitivity, size and opacity from the settings page

static const CGFloat ML_TAP_MAX_DISTANCE = 10.0;   // points
static const NSTimeInterval ML_TAP_MAX_TIME = 0.30; // seconds
static const NSTimeInterval ML_DRAG_HOLD_TIME = 0.50; // still press this long = hold the left button

#pragma mark - Button

@interface MLKeyButton : UILabel
@property (nonatomic, copy) NSString* ident;
@property (nonatomic) NSInteger code;
@property (nonatomic) CGFloat nx;  // centre, fraction of the view width
@property (nonatomic) CGFloat ny;  // centre, fraction of the view height
@property (nonatomic) CGFloat nr;  // radius, fraction of the view height
@property (nonatomic) BOOL held;
@end

@implementation MLKeyButton
@end

#pragma mark - A finger that is moving the mouse

@interface MLCamTouch : NSObject
@property (nonatomic) CGPoint start;
@property (nonatomic) CGPoint last;
@property (nonatomic) NSTimeInterval began;
@property (nonatomic) BOOL moved;
@property (nonatomic) BOOL direct;
@property (nonatomic) BOOL dragging;  // left button held (drag after a long press)
@property (nonatomic) BOOL armed;     // long press reached: move = drag, lift = right click
@property (nonatomic) BOOL rightHeld; // direct style: long press turned into a right click
@end

@implementation MLCamTouch
@end

#pragma mark - Overlay

@interface MLKeyOverlay : UIView

// Both are supplied by StreamView so mouse positions land on the video area
@property (nonatomic, copy) CGPoint (^videoPoint)(CGPoint viewPoint);
@property (nonatomic, copy) CGSize (^videoSize)(void);

- (instancetype)initWithFrame:(CGRect)frame layout:(NSInteger)layout storeKey:(NSString*)storeKey;

// While editing, fingers move the buttons and the stick and nothing is sent to the PC
@property (nonatomic) BOOL editing;

- (void)fingersBegan:(NSSet<UITouch*>*)touches;
- (void)fingersMoved:(NSSet<UITouch*>*)touches;
- (void)fingersEnded:(NSSet<UITouch*>*)touches;
- (void)releaseAll;
- (void)savePositions;

@end

@implementation MLKeyOverlay {
    NSMutableArray<MLKeyButton*>* _buttons;
    NSMapTable<UITouch*, id>* _owners;
    NSString* _storeKey;

    UIView* _stickBase;
    UIView* _stickKnob;
    CGFloat _stickNX, _stickNY, _stickNR;
    BOOL _sprintOnFullTilt;
    NSMutableSet<NSNumber*>* _stickKeys;

    BOOL _editing;
    BOOL _direct;
    CGFloat _carryX, _carryY;

    // From the settings page, read once per stream
    CGFloat _sensitivity;
    CGFloat _scale;
}

static NSString* const MLStickOwner = @"stick";
static NSString* const MLStickDragOwner = @"stickDrag";

- (instancetype)initWithFrame:(CGRect)frame layout:(NSInteger)layout storeKey:(NSString*)storeKey {
    self = [super initWithFrame:frame];
    if (self) {
        // StreamView keeps receiving the touches and forwards them to us
        self.userInteractionEnabled = NO;
        self.backgroundColor = [UIColor clearColor];
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        // The video layer is added to the same parent later, stay above it
        self.layer.zPosition = 1000;

        _sensitivity = MLKeySensitivity();
        _scale = MLKeyScale();
        _direct = MLDirectTap();
        self.alpha = MLKeyAlpha();

        _storeKey = [storeKey copy];
        _buttons = [[NSMutableArray alloc] init];
        _stickKeys = [[NSMutableSet alloc] init];
        _owners = [NSMapTable mapTableWithKeyOptions:(NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality)
                                        valueOptions:NSPointerFunctionsStrongMemory];

        [self buildLayout:layout];
        [self loadSavedPositions];
    }
    return self;
}

#pragma mark Layout

- (void)addButton:(NSString*)ident title:(NSString*)title code:(NSInteger)code x:(CGFloat)x y:(CGFloat)y r:(CGFloat)r {
    MLKeyButton* button = [[MLKeyButton alloc] initWithFrame:CGRectZero];
    button.ident = ident;
    button.code = code;
    button.nx = x;
    button.ny = y;
    button.nr = r;
    button.text = title;
    button.textAlignment = NSTextAlignmentCenter;
    button.textColor = [UIColor whiteColor];
    button.adjustsFontSizeToFitWidth = YES;
    button.minimumScaleFactor = 0.4;
    button.clipsToBounds = YES;
    button.layer.borderWidth = 1.5;
    [self styleButton:button];
    [_buttons addObject:button];
    [self addSubview:button];
}

- (void)buildLayout:(NSInteger)layout {
    _stickNX = 0.15;
    _stickNY = 0.72;
    _stickNR = 0.13;

    _stickBase = [[UIView alloc] initWithFrame:CGRectZero];
    _stickBase.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.25];
    _stickBase.layer.borderWidth = 1.5;
    _stickBase.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.5].CGColor;
    [self addSubview:_stickBase];

    _stickKnob = [[UIView alloc] initWithFrame:CGRectZero];
    _stickKnob.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.45];
    [self addSubview:_stickKnob];

    // Shared by every layout
    [self addButton:@"esc" title:@"Esc" code:0x1B x:0.04 y:0.06 r:0.04];
    [self addButton:@"tab" title:@"Tab" code:0x09 x:0.11 y:0.06 r:0.04];
    [self addButton:@"alt" title:@"Alt" code:0xA4 x:0.18 y:0.06 r:0.04];

    if (layout == ML_LAYOUT_SHOOTER) {
        _sprintOnFullTilt = YES;
        [self addButton:@"fire" title:@"开火" code:ML_CODE_MOUSE_LEFT x:0.87 y:0.72 r:0.09];
        [self addButton:@"aim" title:@"瞄准" code:ML_CODE_MOUSE_RIGHT x:0.75 y:0.86 r:0.065];
        [self addButton:@"jump" title:@"跳" code:0x20 x:0.95 y:0.52 r:0.06];
        [self addButton:@"crouch" title:@"蹲" code:0xA2 x:0.64 y:0.90 r:0.055];
        [self addButton:@"reload" title:@"R" code:0x52 x:0.76 y:0.66 r:0.055];
        [self addButton:@"use" title:@"E" code:0x45 x:0.65 y:0.52 r:0.05];
        [self addButton:@"f" title:@"F" code:0x46 x:0.65 y:0.40 r:0.05];
        [self addButton:@"q" title:@"Q" code:0x51 x:0.85 y:0.50 r:0.05];
        [self addButton:@"g" title:@"G" code:0x47 x:0.86 y:0.90 r:0.05];
        [self addButton:@"n1" title:@"1" code:0x31 x:0.95 y:0.14 r:0.04];
        [self addButton:@"n2" title:@"2" code:0x32 x:0.95 y:0.24 r:0.04];
        [self addButton:@"n3" title:@"3" code:0x33 x:0.95 y:0.34 r:0.04];
        [self addButton:@"map" title:@"M" code:0x4D x:0.25 y:0.06 r:0.04];
    }
    else {
        _sprintOnFullTilt = NO;
        [self addButton:@"attack" title:@"普攻" code:ML_CODE_MOUSE_LEFT x:0.87 y:0.74 r:0.09];
        [self addButton:@"skill" title:@"E" code:0x45 x:0.75 y:0.68 r:0.06];
        [self addButton:@"burst" title:@"Q" code:0x51 x:0.84 y:0.54 r:0.06];
        [self addButton:@"jump" title:@"跳" code:0x20 x:0.95 y:0.56 r:0.06];
        [self addButton:@"dash" title:@"冲刺" code:ML_CODE_MOUSE_RIGHT x:0.75 y:0.88 r:0.065];
        [self addButton:@"pick" title:@"F" code:0x46 x:0.64 y:0.50 r:0.05];
        [self addButton:@"aim" title:@"R" code:0x52 x:0.64 y:0.80 r:0.05];
        [self addButton:@"n1" title:@"1" code:0x31 x:0.95 y:0.12 r:0.04];
        [self addButton:@"n2" title:@"2" code:0x32 x:0.95 y:0.22 r:0.04];
        [self addButton:@"n3" title:@"3" code:0x33 x:0.95 y:0.32 r:0.04];
        [self addButton:@"n4" title:@"4" code:0x34 x:0.95 y:0.42 r:0.04];
        [self addButton:@"map" title:@"M" code:0x4D x:0.25 y:0.06 r:0.04];
        [self addButton:@"bag" title:@"B" code:0x42 x:0.32 y:0.06 r:0.04];
    }
}

- (void)loadSavedPositions {
    NSDictionary* saved = [[NSUserDefaults standardUserDefaults] dictionaryForKey:_storeKey];
    if (saved == nil) {
        return;
    }
    for (MLKeyButton* button in _buttons) {
        NSArray* pos = saved[button.ident];
        if ([pos isKindOfClass:[NSArray class]] && pos.count == 2) {
            button.nx = [pos[0] doubleValue];
            button.ny = [pos[1] doubleValue];
        }
    }
    NSArray* stick = saved[@"@stick"];
    if ([stick isKindOfClass:[NSArray class]] && stick.count == 2) {
        _stickNX = [stick[0] doubleValue];
        _stickNY = [stick[1] doubleValue];
    }
}

- (void)savePositions {
    NSMutableDictionary* saved = [[NSMutableDictionary alloc] init];
    for (MLKeyButton* button in _buttons) {
        saved[button.ident] = @[@(button.nx), @(button.ny)];
    }
    saved[@"@stick"] = @[@(_stickNX), @(_stickNY)];
    [[NSUserDefaults standardUserDefaults] setObject:saved forKey:_storeKey];
}

- (void)styleButton:(MLKeyButton*)button {
    BOOL lit = button.held;
    button.backgroundColor = lit ? [UIColor colorWithWhite:1.0 alpha:0.45] : [UIColor colorWithWhite:0.0 alpha:0.30];
    UIColor* border = _editing ? [UIColor colorWithRed:1.0 green:0.85 blue:0.2 alpha:0.9] : [UIColor colorWithWhite:1.0 alpha:0.55];
    button.layer.borderColor = border.CGColor;
}

- (void)restyleAll {
    for (MLKeyButton* button in _buttons) {
        [self styleButton:button];
    }
    UIColor* border = _editing ? [UIColor colorWithRed:1.0 green:0.85 blue:0.2 alpha:0.9] : [UIColor colorWithWhite:1.0 alpha:0.5];
    _stickBase.layer.borderColor = border.CGColor;
}

- (BOOL)editing {
    return _editing;
}

- (void)setEditing:(BOOL)editing {
    if (editing) {
        // Nothing may stay pressed on the PC while buttons are being moved
        [self releaseAll];
    }
    _editing = editing;
    [self restyleAll];
}

- (CGPoint)stickCenter {
    return CGPointMake(_stickNX * self.bounds.size.width, _stickNY * self.bounds.size.height);
}

- (CGFloat)stickRadius {
    return _stickNR * self.bounds.size.height * _scale;
}

- (void)placeKnobAt:(CGPoint)center {
    CGFloat r = [self stickRadius] * 0.45;
    _stickKnob.frame = CGRectMake(center.x - r, center.y - r, r * 2, r * 2);
    _stickKnob.layer.cornerRadius = r;
}

- (void)layoutSubviews {
    [super layoutSubviews];

    CGFloat w = self.bounds.size.width;
    CGFloat h = self.bounds.size.height;

    for (MLKeyButton* button in _buttons) {
        CGFloat r = button.nr * h * _scale;
        button.frame = CGRectMake(button.nx * w - r, button.ny * h - r, r * 2, r * 2);
        button.layer.cornerRadius = r;
        button.font = [UIFont boldSystemFontOfSize:MAX(10.0, r * 0.62)];
    }

    CGPoint c = [self stickCenter];
    CGFloat sr = [self stickRadius];
    _stickBase.frame = CGRectMake(c.x - sr, c.y - sr, sr * 2, sr * 2);
    _stickBase.layer.cornerRadius = sr;
    if (![[[_owners objectEnumerator] allObjects] containsObject:MLStickOwner]) {
        [self placeKnobAt:c];
    }
}

#pragma mark Sending

- (void)sendCode:(NSInteger)code down:(BOOL)down {
    if (code > 0) {
        LiSendKeyboardEvent((short)(0x8000 | code), down ? KEY_ACTION_DOWN : KEY_ACTION_UP, 0);
    }
    else if (code == ML_CODE_MOUSE_LEFT) {
        LiSendMouseButtonEvent(down ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, BUTTON_LEFT);
    }
    else if (code == ML_CODE_MOUSE_RIGHT) {
        LiSendMouseButtonEvent(down ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
    }
    else if (code == ML_CODE_MOUSE_MIDDLE) {
        LiSendMouseButtonEvent(down ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, BUTTON_MIDDLE);
    }
}

- (void)setStickKeys:(NSSet<NSNumber*>*)wanted {
    for (NSNumber* key in [_stickKeys copy]) {
        if (![wanted containsObject:key]) {
            [self sendCode:[key integerValue] down:NO];
            [_stickKeys removeObject:key];
        }
    }
    for (NSNumber* key in wanted) {
        if (![_stickKeys containsObject:key]) {
            [self sendCode:[key integerValue] down:YES];
            [_stickKeys addObject:key];
        }
    }
}

- (void)updateStickWithPoint:(CGPoint)point {
    CGPoint c = [self stickCenter];
    CGFloat radius = [self stickRadius];
    CGFloat dx = (point.x - c.x) / radius;
    CGFloat dy = (point.y - c.y) / radius;
    CGFloat len = sqrt(dx * dx + dy * dy);

    if (len > 1.0) {
        dx /= len;
        dy /= len;
    }
    [self placeKnobAt:CGPointMake(c.x + dx * radius, c.y + dy * radius)];

    NSMutableSet<NSNumber*>* wanted = [[NSMutableSet alloc] init];
    if (len >= 0.30) {
        // Eight directions: a key joins in once the push leans far enough its way
        CGFloat ux = dx / MIN(len, 1.0);
        CGFloat uy = dy / MIN(len, 1.0);
        if (uy < -0.38) [wanted addObject:@(0x57)]; // W
        if (uy > 0.38) [wanted addObject:@(0x53)];  // S
        if (ux < -0.38) [wanted addObject:@(0x41)]; // A
        if (ux > 0.38) [wanted addObject:@(0x44)];  // D
        if (_sprintOnFullTilt && len >= 0.95) [wanted addObject:@(0xA0)]; // Left Shift
    }
    [self setStickKeys:wanted];
}

- (void)releaseStick {
    [self setStickKeys:[NSSet set]];
    [self placeKnobAt:[self stickCenter]];
}

- (void)releaseAll {
    for (MLKeyButton* button in _buttons) {
        if (button.held) {
            button.held = NO;
            [self sendCode:button.code down:NO];
            [self styleButton:button];
        }
    }
    for (id owner in [[_owners objectEnumerator] allObjects]) {
        if ([owner isKindOfClass:[MLCamTouch class]] && ((MLCamTouch*)owner).rightHeld) {
            ((MLCamTouch*)owner).rightHeld = NO;
            LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
        }
        else if ([owner isKindOfClass:[MLCamTouch class]] && (((MLCamTouch*)owner).direct || ((MLCamTouch*)owner).dragging)) {
            ((MLCamTouch*)owner).dragging = NO;
            LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
        }
    }
    [_owners removeAllObjects];
    [self releaseStick];
}

- (void)sendMousePositionFor:(CGPoint)point {
    if (self.videoPoint == nil || self.videoSize == nil) {
        return;
    }
    CGPoint p = self.videoPoint(point);
    CGSize size = self.videoSize();
    LiSendMousePositionEvent((short)p.x, (short)p.y, (short)size.width, (short)size.height);
}

#pragma mark Touches

- (MLKeyButton*)buttonAt:(CGPoint)point {
    for (MLKeyButton* button in [_buttons reverseObjectEnumerator]) {
        CGFloat r = button.bounds.size.width / 2.0 * 1.15;
        CGFloat dx = point.x - button.center.x;
        CGFloat dy = point.y - button.center.y;
        if (dx * dx + dy * dy <= r * r) {
            return button;
        }
    }
    return nil;
}

- (BOOL)pointOnStick:(CGPoint)point {
    CGPoint c = [self stickCenter];
    CGFloat r = [self stickRadius] * 1.6;
    CGFloat dx = point.x - c.x;
    CGFloat dy = point.y - c.y;
    return dx * dx + dy * dy <= r * r;
}

- (BOOL)stickOwned {
    return [[[_owners objectEnumerator] allObjects] containsObject:MLStickOwner];
}

- (void)fingersBegan:(NSSet<UITouch*>*)touches {
    for (UITouch* touch in touches) {
        CGPoint point = [touch locationInView:self];
        MLKeyButton* button = [self buttonAt:point];

        if (_editing) {
            if (button != nil) {
                [_owners setObject:button forKey:touch];
            }
            else if ([self pointOnStick:point]) {
                [_owners setObject:MLStickDragOwner forKey:touch];
            }
            continue;
        }

        if (button != nil) {
            if (!button.held) {
                button.held = YES;
                [self sendCode:button.code down:YES];
                [self styleButton:button];
                [_owners setObject:button forKey:touch];
            }
            continue;
        }

        if ([self pointOnStick:point] && ![self stickOwned]) {
            [_owners setObject:MLStickOwner forKey:touch];
            [self updateStickWithPoint:point];
            continue;
        }

        // Anywhere else moves the mouse
        MLCamTouch* cam = [[MLCamTouch alloc] init];
        cam.start = point;
        cam.last = point;
        cam.began = touch.timestamp;
        cam.direct = _direct;
        [_owners setObject:cam forKey:touch];
        if (cam.direct) {
            [self sendMousePositionFor:point];
            LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_LEFT);
        }
        // Long press, the way Windows treats a finger: keep still, then
        // lift = right click; keep still, then move = drag with the left button.
        __weak MLKeyOverlay* weakSelf = self;
        __weak MLCamTouch* weakCam = cam;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(ML_DRAG_HOLD_TIME * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [weakSelf startDragFor:weakCam];
        });
    }
}

- (void)startDragFor:(MLCamTouch*)cam {
    if (cam == nil || cam.moved || cam.dragging || cam.armed || cam.rightHeld) {
        return;
    }
    if (![[[_owners objectEnumerator] allObjects] containsObject:cam]) {
        // The finger already left
        return;
    }
    if (cam.direct) {
        // Same as the original direct-click mode: the left button was already
        // down, a long press swaps it for the right button until the finger lifts
        cam.rightHeld = YES;
        LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
        LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_RIGHT);
    }
    else {
        cam.armed = YES;
    }
}

- (void)fingersMoved:(NSSet<UITouch*>*)touches {
    for (UITouch* touch in touches) {
        id owner = [_owners objectForKey:touch];
        if (owner == nil) {
            continue;
        }
        CGPoint point = [touch locationInView:self];

        if ([owner isKindOfClass:[MLKeyButton class]]) {
            if (_editing) {
                MLKeyButton* button = owner;
                button.nx = MIN(MAX(point.x / self.bounds.size.width, 0.02), 0.98);
                button.ny = MIN(MAX(point.y / self.bounds.size.height, 0.02), 0.98);
                [self setNeedsLayout];
            }
        }
        else if (owner == MLStickDragOwner) {
            _stickNX = MIN(MAX(point.x / self.bounds.size.width, 0.05), 0.95);
            _stickNY = MIN(MAX(point.y / self.bounds.size.height, 0.05), 0.95);
            [self setNeedsLayout];
        }
        else if (owner == MLStickOwner) {
            [self updateStickWithPoint:point];
        }
        else if ([owner isKindOfClass:[MLCamTouch class]]) {
            MLCamTouch* cam = owner;
            CGFloat fromStartX = point.x - cam.start.x;
            CGFloat fromStartY = point.y - cam.start.y;
            if (fromStartX * fromStartX + fromStartY * fromStartY > ML_TAP_MAX_DISTANCE * ML_TAP_MAX_DISTANCE) {
                cam.moved = YES;
            }

            if (cam.armed && cam.moved && !cam.dragging) {
                cam.dragging = YES;
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_LEFT);
            }

            if (cam.direct) {
                [self sendMousePositionFor:point];
            }
            else {
                // Keep the fractions so slow drags are not lost to rounding
                _carryX += (point.x - cam.last.x) * _sensitivity;
                _carryY += (point.y - cam.last.y) * _sensitivity;
                short moveX = (short)_carryX;
                short moveY = (short)_carryY;
                if (moveX != 0 || moveY != 0) {
                    LiSendMouseMoveEvent(moveX, moveY);
                    _carryX -= moveX;
                    _carryY -= moveY;
                }
            }
            cam.last = point;
        }
    }
}

- (void)fingersEnded:(NSSet<UITouch*>*)touches {
    for (UITouch* touch in touches) {
        id owner = [_owners objectForKey:touch];
        if (owner == nil) {
            continue;
        }
        [_owners removeObjectForKey:touch];

        if ([owner isKindOfClass:[MLKeyButton class]]) {
            MLKeyButton* button = owner;
            if (button.held) {
                button.held = NO;
                [self sendCode:button.code down:NO];
                [self styleButton:button];
            }
        }
        else if (owner == MLStickOwner) {
            [self releaseStick];
        }
        else if ([owner isKindOfClass:[MLCamTouch class]]) {
            MLCamTouch* cam = owner;
            if (cam.rightHeld) {
                cam.rightHeld = NO;
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
            }
            else if (cam.direct || cam.dragging) {
                cam.dragging = NO;
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
            }
            else if (cam.armed && !cam.moved && touch.phase == UITouchPhaseEnded) {
                // Long press without moving = right click
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_RIGHT);
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.06 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
                });
            }
            else if (!cam.moved && touch.timestamp - cam.began <= ML_TAP_MAX_TIME && touch.phase == UITouchPhaseEnded) {
                // A quick tap is a left click
                LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_LEFT);
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.06 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
                });
            }
        }
    }
}

@end

// One saved arrangement per layout, shared by the stream and the editor
static inline NSString* MLKeyLayoutStoreKey(NSInteger layout) {
    return [NSString stringWithFormat:@"mlKeyLayout.%d", (int)layout];
}

#pragma mark - Layout editor (opened from the settings page)

// Passes its touches to the overlay, as StreamView does during a stream
@interface MLKeyEditorView : UIView
@property (nonatomic, weak) MLKeyOverlay* overlay;
@end

@implementation MLKeyEditorView

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self.overlay fingersBegan:touches];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self.overlay fingersMoved:touches];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self.overlay fingersEnded:touches];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    [self.overlay fingersEnded:touches];
}

@end

// A plain screen that shows one layout so its buttons and stick can be dragged
// into place without a stream running. Set "layout" before presenting it.
@interface MLKeyLayoutEditorController : UIViewController
@property (nonatomic) NSInteger layout;
@end

@implementation MLKeyLayoutEditorController {
    MLKeyEditorView* _canvas;
    MLKeyOverlay* _overlay;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithWhite:0.12 alpha:1.0];

    _canvas = [[MLKeyEditorView alloc] initWithFrame:self.view.bounds];
    _canvas.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _canvas.multipleTouchEnabled = YES;
    [self.view addSubview:_canvas];

    UILabel* hint = [[UILabel alloc] initWithFrame:CGRectMake(0, 0, 420, 60)];
    hint.center = CGPointMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds));
    hint.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin | UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleBottomMargin;
    hint.text = self.layout == ML_LAYOUT_SHOOTER ? @"射击键位\n拖动按键和摇杆到顺手的位置" : @"动作键位\n拖动按键和摇杆到顺手的位置";
    hint.numberOfLines = 2;
    hint.textAlignment = NSTextAlignmentCenter;
    hint.textColor = [UIColor colorWithWhite:1.0 alpha:0.45];
    hint.font = [UIFont systemFontOfSize:17];
    [_canvas addSubview:hint];

    CGFloat midX = CGRectGetMidX(self.view.bounds);
    [self addBarButton:@"恢复默认" action:@selector(resetTapped) frame:CGRectMake(midX - 130, 28, 120, 40)];
    [self addBarButton:@"完成" action:@selector(doneTapped) frame:CGRectMake(midX + 10, 28, 120, 40)];

    [self rebuildOverlay];
}

- (void)addBarButton:(NSString*)title action:(SEL)action frame:(CGRect)frame {
    UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
    button.frame = frame;
    button.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin;
    [button setTitle:title forState:UIControlStateNormal];
    [button setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
    button.titleLabel.font = [UIFont boldSystemFontOfSize:17];
    button.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.18];
    button.layer.cornerRadius = 8;
    [button addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:button];
}

- (void)rebuildOverlay {
    [_overlay removeFromSuperview];
    _overlay = [[MLKeyOverlay alloc] initWithFrame:_canvas.bounds layout:self.layout storeKey:MLKeyLayoutStoreKey(self.layout)];
    // Fully visible here, whatever opacity is set for the stream
    _overlay.alpha = 1.0;
    _overlay.editing = YES;
    [_canvas addSubview:_overlay];
    _canvas.overlay = _overlay;
}

- (void)resetTapped {
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:MLKeyLayoutStoreKey(self.layout)];
    [self rebuildOverlay];
}

- (void)doneTapped {
    [_overlay savePositions];
    [self dismissViewControllerAnimated:YES completion:nil];
}

- (BOOL)prefersStatusBarHidden {
    return YES;
}

@end
