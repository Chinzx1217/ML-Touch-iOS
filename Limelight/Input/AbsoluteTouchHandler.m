//
//  AbsoluteTouchHandler.m
//  Moonlight
//
//  Created by Cameron Gutman on 11/1/20.
//  Copyright © 2020 Moonlight Game Streaming Project. All rights reserved.
//

#import "AbsoluteTouchHandler.h"

#include <Limelight.h>

// Touch mod: a long press no longer turns into a right click. One finger is
// the left button the whole time it touches (tap = click, hold and drag =
// select text / drag), and a quick two-finger tap is the right click.

// How long the left button waits for a possible second finger (two-finger tap)
#define LEFT_PRESS_DELAY 0.070f

// A two-finger tap must be shorter than this to count as a right click
#define TWO_FINGER_TAP_MAX_TIME 0.500f

// How far (fraction of the screen) the finger may move before the left button goes down at once
#define PRESS_NOW_DELTA 0.006f

// How long the double tap deadzone stays in effect between touch up and touch down
#define DOUBLE_TAP_DEAD_ZONE_DELAY 0.250f

// How far the finger can move before it can override the double tap deadzone
#define DOUBLE_TAP_DEAD_ZONE_DELTA 0.025f

@implementation AbsoluteTouchHandler {
    StreamView* view;

    NSTimer* pressTimer;      // left button waits for a second finger
    BOOL leftDown;            // left button is down on the PC
    BOOL twoFinger;           // this gesture became a two-finger tap
    NSTimeInterval twoFingerStart;

    UITouch* lastTouchDown;
    CGPoint lastTouchDownLocation;
    UITouch* lastTouchUp;
    CGPoint lastTouchUpLocation;
}

- (id)initWithView:(StreamView*)view {
    self = [self init];
    self->view = view;
    return self;
}

- (void)pressLeftNow {
    [pressTimer invalidate];
    pressTimer = nil;
    if (!leftDown && !twoFinger) {
        leftDown = YES;
        LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_LEFT);
    }
}

- (void)onPressTimer:(NSTimer*)timer {
    pressTimer = nil;
    [self pressLeftNow];
}

- (CGFloat)distanceFrom:(CGPoint)a to:(CGPoint)b {
    return sqrt(pow((a.x - b.x) / view.bounds.size.width, 2) + pow((a.y - b.y) / view.bounds.size.height, 2));
}

- (void)touchesBegan:(NSSet *)touches withEvent:(UIEvent *)event {
    NSUInteger fingers = [[event allTouches] count];
    if (fingers == 2) {
        // A second finger: this is a right click, not a left one
        [pressTimer invalidate];
        pressTimer = nil;
        if (leftDown) {
            leftDown = NO;
            LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
        }
        twoFinger = YES;
        twoFingerStart = ((UITouch*)[touches anyObject]).timestamp;
        return;
    }
    if (fingers > 2) {
        return;
    }

    UITouch* touch = [touches anyObject];
    CGPoint touchLocation = [touch locationInView:view];
    twoFinger = NO;

    // Don't reposition for finger down events within the deadzone. This makes double-clicking easier.
    if (touch.timestamp - lastTouchUp.timestamp > DOUBLE_TAP_DEAD_ZONE_DELAY ||
        [self distanceFrom:touchLocation to:lastTouchUpLocation] > DOUBLE_TAP_DEAD_ZONE_DELTA) {
        [view updateCursorLocation:touchLocation isMouse:NO];
    }

    // The left button goes down a moment later (or at once if the finger moves)
    [pressTimer invalidate];
    pressTimer = [NSTimer scheduledTimerWithTimeInterval:LEFT_PRESS_DELAY
                                                  target:self
                                                selector:@selector(onPressTimer:)
                                                userInfo:nil
                                                 repeats:NO];

    lastTouchDown = touch;
    lastTouchDownLocation = touchLocation;
}

- (void)touchesMoved:(NSSet *)touches withEvent:(UIEvent *)event {
    // Two fingers: no dragging, no cursor jumps
    if (twoFinger || [[event allTouches] count] > 1) {
        return;
    }

    UITouch* touch = [touches anyObject];
    CGPoint touchLocation = [touch locationInView:view];

    if (pressTimer != nil && [self distanceFrom:touchLocation to:lastTouchDownLocation] > PRESS_NOW_DELTA) {
        // Dragging started: hold the left button from where the finger went down
        [self pressLeftNow];
    }

    [view updateCursorLocation:touchLocation isMouse:NO];
}

- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event {
    // Only fire this logic if all touches have ended
    if ([[event allTouches] count] != [touches count]) {
        return;
    }

    if (twoFinger) {
        twoFinger = NO;
        if (((UITouch*)[touches anyObject]).timestamp - twoFingerStart <= TWO_FINGER_TAP_MAX_TIME &&
            [[touches anyObject] phase] == UITouchPhaseEnded) {
            // Two-finger tap = right click where the first finger went down
            LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_RIGHT);
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.05 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_RIGHT);
            });
        }
    }
    else if (pressTimer != nil) {
        // Lifted before the button went down: a plain click
        [pressTimer invalidate];
        pressTimer = nil;
        LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_LEFT);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.04 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
        });
    }
    else if (leftDown) {
        // Left button up on finger up (end of a hold / drag selection)
        leftDown = NO;
        LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
    }

    // Remember this last touch for touch-down deadzoning
    lastTouchUp = [touches anyObject];
    lastTouchUpLocation = [lastTouchUp locationInView:view];
}

- (void)touchesCancelled:(NSSet *)touches withEvent:(UIEvent *)event {
    // Never leave a button held on the PC
    [pressTimer invalidate];
    pressTimer = nil;
    twoFinger = NO;
    if (leftDown) {
        leftDown = NO;
        LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
    }
    lastTouchUp = [touches anyObject];
    lastTouchUpLocation = [lastTouchUp locationInView:view];
}

@end
