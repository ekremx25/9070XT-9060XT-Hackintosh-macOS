#ifndef N48_GLBLIT_H
#define N48_GLBLIT_H
#import <Metal/Metal.h>

// GLD can recreate functions for every framebuffer blit. Compare their AIR bytes
// rather than object addresses, and let Metal compare the remaining state.
static inline NSArray *n48gl_blit_key(MTLRenderPipelineDescriptor *d, NSData *vs, NSData *fs) {
    if (!vs.length || !fs.length || d.supportIndirectCommandBuffers || d.binaryArchives.count) return nil;
    MTLRenderPipelineDescriptor *state = [d copy]; // GLD mutates the descriptor between blits.
    state.vertexFunction = nil;
    state.fragmentFunction = nil;
    return @[state, [vs copy], [fs copy]];
}
#endif
