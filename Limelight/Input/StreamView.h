//
//  StreamView.h
//  Moonlight
//
//  Created by Cameron Gutman on 10/19/14.
//  Copyright (c) 2014 Moonlight Stream. All rights reserved.
//

#import "ControllerSupport.h"
#import "OnScreenControls.h"
#import "Moonlight-Swift.h"
#import "StreamConfiguration.h"

@protocol UserInteractionDelegate <NSObject>

- (void) userInteractionBegan;
- (void) userInteractionEnded;

@end

// Touch mod: what the side bar asks of the stream screen
@protocol MLStreamControl <NSObject>
- (void) mlEndStream;
// Reconnect at once with new picture settings (also saved for later streams)
- (void) mlRestartWithWidth:(int)width height:(int)height fps:(int)fps bitrateKbps:(int)bitrate;
- (StreamConfiguration*) mlStreamConfig;
// The screen's root view: the side bar and keyboards sit there, above the
// stream, so moving the picture out of the keyboard's way does not move them
- (UIView*) mlOverlayHost;
@end

#if TARGET_OS_TV
@interface StreamView : UIView <X1KitMouseDelegate, UITextFieldDelegate>
#else
@interface StreamView : UIView <X1KitMouseDelegate, UITextFieldDelegate, UIPointerInteractionDelegate>
#endif

- (void) setupStreamView:(ControllerSupport*)controllerSupport
     interactionDelegate:(id<UserInteractionDelegate>)interactionDelegate
                  config:(StreamConfiguration*)streamConfig;
- (void) showOnScreenControls;
- (void) showTouchModeStatus;
#if !TARGET_OS_TV
- (void) mlConnected;   // touch mod: the stream is up
#endif
- (OnScreenControlsLevel) getCurrentOscState;

// Touch mod: set by StreamFrameViewController before setupStreamView
@property (nonatomic, weak) id<MLStreamControl> mlControl;

#if !TARGET_OS_TV
- (void) updateCursorLocation:(CGPoint)location isMouse:(BOOL)isMouse;
#endif

@end
