//
//  Connection.h
//  Moonlight
//
//  Created by Diego Waxemberg on 1/19/14.
//  Copyright (c) 2014 Moonlight Stream. All rights reserved.
//

#import "VideoDecoderRenderer.h"
#import "StreamConfiguration.h"

#define CONN_TEST_SERVER "ios.conntest.moonlight-stream.org"

typedef struct {
    CFTimeInterval startTime;
    CFTimeInterval endTime;
    int totalFrames;
    int receivedFrames;
    int networkDroppedFrames;
    int totalHostProcessingLatency;
    int framesWithHostProcessingLatency;
    int maxHostProcessingLatency;
    int minHostProcessingLatency;
} video_stats_t;

// Touch mod performance overlay: running totals since the stream started.
// The overlay samples these once a second and works out per-second values.
typedef struct {
    long long renderedFrames;      // frames handed to the decoder on this device
    long long deviceLatencySumMs;  // sum of (first packet received -> handed to decoder)
    long long deviceLatencyCount;
} ml_render_stats_t;

void MLPerfNoteRendered(int deviceLatencyMs);
BOOL MLPerfGet(video_stats_t* lastSecond, ml_render_stats_t* render);

@interface Connection : NSOperation <NSStreamDelegate>

-(id) initWithConfig:(StreamConfiguration*)config renderer:(VideoDecoderRenderer*)myRenderer connectionCallbacks:(id<ConnectionCallbacks>)callbacks;
-(void) terminate;
// Touch mod: blocks until every terminated connection is really closed (not on the main thread)
+(void) waitUntilClosed;
-(void) main;
-(BOOL) getVideoStats:(video_stats_t*)stats;
-(NSString*) getActiveCodecName;

@end
