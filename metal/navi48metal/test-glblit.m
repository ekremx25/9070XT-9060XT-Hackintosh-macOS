// Host regression: the GL renderer can recreate functions and mutate its descriptor between blits.
#import <Metal/Metal.h>
#include <assert.h>
#include "n48_glblit.h"

int main(void) {
    @autoreleasepool {
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
        d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        NSData *v = [@"vertex" dataUsingEncoding:NSUTF8StringEncoding];
        NSMutableData *f = [[@"fragment" dataUsingEncoding:NSUTF8StringEncoding] mutableCopy];
        NSArray *key = n48gl_blit_key(d, v, f);
        assert(key && [key isEqual:n48gl_blit_key([d copy], [v mutableCopy], [f mutableCopy])]);
        assert(!n48gl_blit_key(d, nil, f));
        assert(![key isEqual:n48gl_blit_key(d, f, v)]);
        d.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
        assert(![key isEqual:n48gl_blit_key(d, v, f)]);
        d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        d.colorAttachments[0].blendingEnabled = YES;
        assert(![key isEqual:n48gl_blit_key(d, v, f)]);
        d.colorAttachments[0].blendingEnabled = NO;
        assert([key isEqual:n48gl_blit_key(d, v, f)]);
        [f appendData:v];
        assert(![key isEqual:n48gl_blit_key(d, v, f)]);
    }
    return 0;
}
