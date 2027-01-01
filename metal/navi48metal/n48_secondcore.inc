// n48_secondcore.inc: X-Plane's calls are noted down and carried out by a thread of the driver's own (n48_secondcore.h has the rules). Included by Navi48ComputeBlit.m,
// after the encoders. X-Plane only. It starts by itself when a frame is handed in (-n48FrameEnd:), for the queue and the thread that did it.
#include <objc/message.h>
#include <pthread/qos.h>
#define N48C2_BYTES (4u << 20)       // a frame is about half a MiB
#define N48C2_TELL 4096u             // the other thread is told of the notes at least so often, and at the end of every encoder and command buffer
#define N48C2_AWAKE_NS 150000ull     // so long it looks for more before it sleeps
#define N48C2_EACH 256u              // after so many notes that were waited for one by one, it is quicker without (n48c2_starts)
extern void *objc_autoreleasePoolPush(void); extern void objc_autoreleasePoolPop(void *);
struct n48c2_cb { n48sc2_held held; uint64_t last; _Atomic int state; BOOL frame, plain; };   // state: N48C2_*; last: its commit's note ends here; plain: see n48c2_order
enum { N48C2_OPEN, N48C2_NOTED, N48C2_BEGUN };                                        // commit has not been called, is noted down, is being carried out or over
static __thread int n48c2_direct;                                                     // this is the driver's own thread: everything is done at once
static struct {
    n48sc2_queue q; pthread_t owner; _Atomic uintptr_t queue;                         // whose command buffers are noted down, and the one thread that writes; queue is set last
    __unsafe_unretained id to; uint32_t each; BOOL hard;                              // the writer's: the encoder of the last note; how many notes were waited for one by one; a note holds something that could not be held
    _Atomic int plain, asleep, ends; _Atomic uint64_t want; dispatch_semaphore_t wake, ready;
    SEL names[16];                                                                    // written by one thread only
    _Atomic(uintptr_t *) spare[4][16];
} C2;
static inline void n48c2_rest(void) {
#if defined(__x86_64__)
    for (int i = 0; i < 8; i++) __builtin_ia32_pause();
#else
    for (int i = 0; i < 8; i++) __asm__ volatile("yield");
#endif
}
static inline BOOL n48c2_mine(void) { return pthread_equal(pthread_self(), C2.owner) != 0; }
static inline BOOL n48c2_done(uint64_t to) { return atomic_load_explicit(&C2.q.done, memory_order_acquire) >= to; }
static void n48c2_tell(void) {
    if (!n48sc2_untold(&C2.q)) return;
    n48sc2_tell(&C2.q); atomic_thread_fence(memory_order_seq_cst);
    if (atomic_load_explicit(&C2.asleep, memory_order_relaxed) && atomic_exchange(&C2.asleep, 0)) dispatch_semaphore_signal(C2.wake);
}
static void n48c2_wait(uint64_t to) {   // the writer waits until everything before `to` is carried out. It has told of it
    if (n48c2_done(to)) return;
    const uint64_t t0 = n48_now(); while (!n48c2_done(to) && n48_now() - t0 < 30000ull) n48c2_rest();
    while (!n48c2_done(to)) {
        atomic_store(&C2.want, to); if (atomic_load(&C2.q.done) >= to) break;
        dispatch_semaphore_wait(C2.ready, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_MSEC));
    }
    atomic_store(&C2.want, UINT64_MAX);
}
static void n48c2_all(void) { n48c2_tell(); n48c2_wait(C2.q.w); }
static void n48c2_theirs(uint64_t to) {   // another thread waits. At most 200 ms: what it waits for may be waiting for a command buffer that only this thread can finish
    if (n48c2_done(to) || n48bk_tl_completion) return;
    const uint64_t t0 = n48_now(); while (!n48c2_done(to) && n48_now() - t0 < 200000000ull) usleep(50);
}
// Something is about to be done the old way, by the thread that asks: the notes made before it come first. cb: a command buffer that is not noted down gets an encoder. While
// one of this thread's is open, nothing runs beside it: every note is waited for (n48c2_wrote).
static void n48c2_plain(__unsafe_unretained N48CommandBuffer *cb) { if (!cb->_c2 && (cb->_c2 = calloc(1, sizeof *cb->_c2))) { cb->_c2->plain = YES; atomic_fetch_add(&C2.plain, 1); } }
void n48c2_order(N48CommandBuffer *cb) {
    if (!atomic_load_explicit(&C2.queue, memory_order_acquire)) { if (n48fx_on & N48FX_CORE) n48c2_plain(cb); return; }   // it may still be open when the notes begin
    if (n48c2_direct) return;
    if (!n48c2_mine()) { n48c2_theirs(n48sc2_given(&C2.q)); return; }
    n48c2_all(); n48c2_plain(cb);
}
// X-Plane's thread copies to the card itself, or reads what the card wrote: that goes around the command buffers. Another thread's calls meet nothing new: they never were in order with the drawing
void n48c2_cpu(void) { if (atomic_load_explicit(&C2.queue, memory_order_acquire) && !n48c2_direct && n48c2_mine()) { n48c2_all(); } }
// ---- the driver's thread ----
typedef void (*n48c2_go)(const void *block, __unsafe_unretained id real, const void *args);
static void n48c2_turn(const void *b, __unsafe_unretained id r, const void *a) { (void)b; (void)r; (void)a; }   // the notes that follow are for another encoder; never called
static void n48c2_over(const void *, __unsafe_unretained id, const void *);
static void n48c2_ready(void) {
    n48sc2_done(&C2.q); atomic_thread_fence(memory_order_seq_cst); uint64_t w = atomic_load_explicit(&C2.want, memory_order_relaxed);
    if (C2.q.r >= w && atomic_compare_exchange_strong(&C2.want, &w, UINT64_MAX)) dispatch_semaphore_signal(C2.ready);
}
static int n48c2_open;   // its encoders between their begin and their end; its own number
static void *n48c2_thread(void *x) {
    (void)x; pthread_setname_np("navi48.second-core"); n48c2_direct = 1; n48sc2_queue *q = &C2.q; __unsafe_unretained id real = nil; void *pool = objc_autoreleasePoolPush();
    for (;;) {
        uint64_t end = n48sc2_given(q);
        if (end == q->r) {
            const uint64_t t1 = n48_now();
            while ((end = n48sc2_given(q)) == q->r) {
                if (n48_now() - t1 < N48C2_AWAKE_NS) { n48c2_rest(); continue; }
                if (!n48c2_open) { objc_autoreleasePoolPop(pool); pool = objc_autoreleasePoolPush(); }   // it may be long until the next commit
                atomic_store(&C2.asleep, 1); if (atomic_load(&q->given) != q->r) { atomic_store(&C2.asleep, 0); continue; }
                dispatch_semaphore_wait(C2.wake, DISPATCH_TIME_FOREVER);
            }
        }
        const n48sc2_head *h;
        while ((h = n48sc2_read(q, end))) {
            if (h->fn == (const void *)n48c2_turn) { real = *(__unsafe_unretained id *)(void *)(h + 1); real = real ? ((N48LateEncoder *)real)->_real : nil; continue; }
            const BOOL over = h->fn == (const void *)n48c2_over; ((n48c2_go)h->fn)(NULL, real, h + 1);
            if (over) { n48c2_ready(); objc_autoreleasePoolPop(pool); pool = objc_autoreleasePoolPush(); }   // nothing that lives for a command buffer goes before its commit
        }
        n48c2_ready();
    }
    return NULL;
}
// A frame was handed in on this queue, by this thread. The first time, the second thread starts; another queue takes over when the first is gone. Notes begin two frames later:
// n48c2_order has met every command buffer that is being encoded by then
void n48c2_frame(N48CommandQueue *nq) {
    if (n48c2_direct || !(n48fx_on & N48FX_CORE)) return;
    const uintptr_t was = atomic_load_explicit(&C2.queue, memory_order_acquire), now = (uintptr_t)(__bridge void *)nq; if (was == now) { if (n48c2_mine() && atomic_load_explicit(&C2.ends, memory_order_relaxed) < 2) atomic_fetch_add(&C2.ends, 1); return; }
    static _Atomic int state; if (was && !n48c2_mine()) { if (atomic_exchange(&state, 2) != 2) N48LOG("T1 second core: frames come from another thread now; their command buffers are encoded there"); return; }
    if (was) { n48c2_all(); atomic_store(&C2.queue, now); N48LOG("T1 second core: the frames come from queue %p now", (__bridge void *)nq); return; }
    int none = 0; if (!atomic_compare_exchange_strong(&state, &none, 1)) return;
    void *mem = mmap(NULL, N48C2_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); if (mem == MAP_FAILED) { N48LOG("T1 second core: UNAVAILABLE: no memory"); return; }
    n48sc2_init(&C2.q, mem, N48C2_BYTES); C2.owner = pthread_self(); C2.wake = dispatch_semaphore_create(0); C2.ready = dispatch_semaphore_create(0); atomic_store(&C2.want, UINT64_MAX);
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&a, 8u << 20); pthread_attr_set_qos_class_np(&a, QOS_CLASS_USER_INTERACTIVE, 0);
    pthread_t th; const int r = pthread_create(&th, &a, n48c2_thread, NULL); pthread_attr_destroy(&a); if (r) { N48LOG("T1 second core: UNAVAILABLE: no thread (%d)", r); return; }
    atomic_store_explicit(&C2.queue, now, memory_order_release);
    N48LOG("T1 second core: started: the calls of the thread that hands in the frames are noted down for queue %p and carried out by a second thread", (__bridge void *)nq);
}
// ---- the objects that notes hold ----
static _Atomic(uintptr_t *) *n48c2_shelf(uint32_t cap) { return cap == 512 ? C2.spare[0] : cap == 1024 ? C2.spare[1] : cap == 2048 ? C2.spare[2] : cap == 4096 ? C2.spare[3] : NULL; }
static uintptr_t *n48c2_grow(uint32_t cap) {
    _Atomic(uintptr_t *) *s = n48c2_shelf(cap); for (int i = 0; s && i < 16; i++) if (atomic_load_explicit(&s[i], memory_order_relaxed)) { uintptr_t *t = atomic_exchange(&s[i], NULL); if (t) return t; }
    return calloc(cap, sizeof(uintptr_t));
}
static void n48c2_drop(uintptr_t *t, uint32_t cap) {   // the table only, not what is in it
    if (!t) return;
    memset(t, 0, cap * sizeof *t); _Atomic(uintptr_t *) *s = n48c2_shelf(cap); for (int i = 0; s && i < 16; i++) { uintptr_t *none = NULL; if (atomic_compare_exchange_strong(&s[i], &none, t)) return; }
    free(t);
}
static void n48c2_let(n48sc2_held h) { for (uint32_t i = 0; i < h.cap; i++) if (h.t[i]) (void)(__bridge_transfer id)(void *)h.t[i]; n48c2_drop(h.t, h.cap); }
static inline void n48c2_keep(struct n48c2_cb *c, __unsafe_unretained id o) {
    if (!o) return;
    const int r = n48sc2_hold(&c->held, (uintptr_t)(__bridge void *)o, n48c2_grow, n48c2_drop); if (r > 0) (void)(__bridge_retained void *)o; else if (r < 0) C2.hard = YES;
}
// ---- writing a note ----
static void *n48c2_room(const void *fn, uint64_t args) {
    uint64_t until = 0; void *p = n48sc2_write(&C2.q, fn, args, &until); if (p) return p;
    n48c2_tell(); n48c2_wait(until); return n48sc2_write(&C2.q, fn, args, &until);
}
static inline void *n48c2_note(const void *fn, uint64_t args) { uint64_t until; void *p = n48sc2_write(&C2.q, fn, args, &until); return __builtin_expect(p != NULL, 1) ? p : n48c2_room(fn, args); }   // args: below N48SC2_MOST
static inline void n48c2_wrote(void) {
    n48sc2_wrote(&C2.q);
    if (__builtin_expect(n48sc2_untold(&C2.q) >= N48C2_TELL, 0)) n48c2_tell();
    if (__builtin_expect(C2.hard || atomic_load_explicit(&C2.plain, memory_order_relaxed), 0)) { C2.hard = NO; C2.each++; n48c2_all(); }
}
static void n48c2_name(SEL s) { for (int i = 0; i < 16; i++) { if (!C2.names[i]) { C2.names[i] = s; N48LOG("T1 second core: %s is not noted down, it waits for the notes before it", sel_getName(s)); } if (C2.names[i] == s) return; } }

// ---- the encoders that X-Plane gets ----
@interface N48RenderEncoder (Late) <MTLRenderCommandEncoder>   // declared only: what the notes call
- (void)n48SetBytes:(const void *)p length:(NSUInteger)n index:(NSUInteger)i frag:(BOOL)f;
@end
@interface N48ComputeEncoder (Late) <MTLComputeCommandEncoder> @end
@interface N48BlitEncoder (Late) <MTLBlitCommandEncoder> @end
@interface N48CommandBuffer (Late)
@property (readonly) MTLCommandBufferStatus status; @property (readonly) NSError *error; @property (readonly) CFTimeInterval GPUStartTime, GPUEndTime, kernelStartTime, kernelEndTime;
- (void)encodeSignalEvent:(id)e value:(uint64_t)v;
- (void)encodeWaitForEvent:(id)e value:(uint64_t)v timeout:(uint32_t)ms;
@end
#define N48C2_NONE(p) (const id __unsafe_unretained *)(const void *)(p)   // for a list that the real one does not look at
@interface N48LateRenderEncoder : N48LateEncoder @end
@interface N48LateComputeEncoder : N48LateEncoder @end
@interface N48LateBlitEncoder : N48LateEncoder @end
static inline void *n48c2_for(__unsafe_unretained N48LateEncoder *e, const void *fn, uint64_t args) {
    if (__builtin_expect(C2.to != e, 0)) { C2.to = e; *(__unsafe_unretained id *)n48c2_note((const void *)n48c2_turn, sizeof(id)) = e; n48sc2_wrote(&C2.q); }
    return n48c2_note(fn, args);
}
struct n48c2_block { void *isa; int flags, reserved; const void *invoke; };
#define N48C2_FN(b) (((const struct n48c2_block *)(__bridge const void *)(b))->invoke)   // of a block that captures nothing
// One method: its arguments, how they get into the note, and the call on the real encoder (r) with them (p)
#define N48C2_NOTE(METHOD, ARGS, FILL, CALL) \
- (void)METHOD { \
    if (_ended) return; \
    typedef struct { ARGS } A; static void (^const go)(RT * __unsafe_unretained, const A *) = ^(RT * __unsafe_unretained r, const A *p) { (void)p; CALL; }; \
    A *p = n48c2_for(self, N48C2_FN(go), sizeof(A)); (void)p; FILL; n48c2_wrote(); }
#define KEEP(o) n48c2_keep(_c, o)
@implementation N48LateEncoder
- (id)device { return [_cb device]; }
- (id)commandBuffer { return _cb; }
- (NSString *)label { return _lbl; }
- (void)pushDebugGroup:(NSString *)s { (void)s; }   // the real ones do nothing with these
- (void)popDebugGroup {}
- (void)insertDebugSignpost:(NSString *)s { (void)s; }
#define RT N48RenderEncoder   // all three have these
N48C2_NOTE(n48LateLabel, __unsafe_unretained NSString *l;, KEEP(_lbl); p->l = _lbl, [r setLabel:p->l])
#undef RT
- (void)setLabel:(NSString *)l { if (_ended) return; _lbl = [l copy]; [self n48LateLabel]; }
static void n48c2_ended(const void *b, __unsafe_unretained id r, const void *a) {
    (void)b; N48LateEncoder *e = (__bridge_transfer N48LateEncoder *)*(void *const *)a; [(N48RenderEncoder *)r endEncoding]; e->_real = nil; n48c2_open--;
}
- (void)endEncoding {
    if (_ended) return;
    if (n48ev_label && [_lbl isEqualToString:n48ev_label]) _c->frame = YES;
    *(void **)n48c2_for(self, (const void *)n48c2_ended, sizeof(void *)) = (void *)(__bridge void *)self;   // held since n48c2_begin
    _ended = YES; C2.to = nil; n48c2_wrote(); n48c2_tell();
}
// Everything else an encoder can do: the notes come first, then it is done by this thread on the real one
- (Class)n48Kind { return [N48RenderEncoder class]; }
- (id)forwardingTargetForSelector:(SEL)s { if (_ended) return nil; n48c2_name(s); n48c2_all(); return _real; }
- (BOOL)respondsToSelector:(SEL)s { return [super respondsToSelector:s] || [[self n48Kind] instancesRespondToSelector:s]; }
- (BOOL)conformsToProtocol:(Protocol *)p { return [super conformsToProtocol:p] || [[self n48Kind] conformsToProtocol:p]; }
- (NSMethodSignature *)methodSignatureForSelector:(SEL)s { return [super methodSignatureForSelector:s] ?: [[self n48Kind] instanceMethodSignatureForSelector:s]; }
- (void)forwardInvocation:(NSInvocation *)i { (void)i; }   // it has ended, or the pass was refused (the command buffer carries the error): nothing, and 0
@end

@implementation N48LateRenderEncoder
#define RT N48RenderEncoder
N48C2_NOTE(setRenderPipelineState:(__unsafe_unretained id)o, __unsafe_unretained id o;, KEEP(o); p->o = o, [r setRenderPipelineState:p->o])
N48C2_NOTE(setDepthStencilState:(__unsafe_unretained id)o, __unsafe_unretained id o;, KEEP(o); p->o = o, [r setDepthStencilState:p->o])
#define N48C2_STAGE(Stage, F) \
N48C2_NOTE(set##Stage##Buffer:(__unsafe_unretained id)o offset:(NSUInteger)off atIndex:(NSUInteger)i, __unsafe_unretained id o; NSUInteger off; NSUInteger i;, KEEP(o); p->o = o; p->off = off; p->i = i, [r n48SetBuffer:p->o offset:p->off index:p->i frag:F]) \
N48C2_NOTE(set##Stage##BufferOffset:(NSUInteger)off atIndex:(NSUInteger)i, NSUInteger off; NSUInteger i;, p->off = off; p->i = i, [r set##Stage##BufferOffset:p->off atIndex:p->i]) \
N48C2_NOTE(set##Stage##Texture:(__unsafe_unretained id)o atIndex:(NSUInteger)i, __unsafe_unretained id o; NSUInteger i;, KEEP(o); p->o = o; p->i = i, [r n48SetTexture:p->o index:p->i frag:F]) \
N48C2_NOTE(set##Stage##SamplerState:(__unsafe_unretained id)o atIndex:(NSUInteger)i, __unsafe_unretained id o; NSUInteger i;, KEEP(o); p->o = o; p->i = i, [r n48SetSampler:p->o index:p->i frag:F]) \
N48C2_NOTE(set##Stage##SamplerState:(__unsafe_unretained id)o lodMinClamp:(float)a lodMaxClamp:(float)b atIndex:(NSUInteger)i, __unsafe_unretained id o; float a; float b; NSUInteger i;, \
    KEEP(o); p->o = o; p->a = a; p->b = b; p->i = i, [r set##Stage##SamplerState:p->o lodMinClamp:p->a lodMaxClamp:p->b atIndex:p->i]) \
- (void)set##Stage##Buffers:(const id __unsafe_unretained *)b offsets:(const NSUInteger *)o withRange:(NSRange)g { for (NSUInteger k = 0; k < g.length; k++) [self set##Stage##Buffer:b[k] offset:o[k] atIndex:g.location + k]; } \
- (void)set##Stage##Textures:(const id __unsafe_unretained *)t withRange:(NSRange)g { for (NSUInteger k = 0; k < g.length; k++) [self set##Stage##Texture:t[k] atIndex:g.location + k]; } \
- (void)set##Stage##SamplerStates:(const id __unsafe_unretained *)t withRange:(NSRange)g { for (NSUInteger k = 0; k < g.length; k++) [self set##Stage##SamplerState:t[k] atIndex:g.location + k]; } \
- (void)set##Stage##Bytes:(const void *)d length:(NSUInteger)n atIndex:(NSUInteger)i { \
    if (_ended) return; \
    typedef struct { NSUInteger n, i; uint8_t d[]; } A; static void (^const go)(RT * __unsafe_unretained, const A *) = ^(RT * __unsafe_unretained r, const A *p) { [r n48SetBytes:p->d length:p->n index:p->i frag:F]; }; \
    if (!d || n > N48C2_BYTES / 8) { n48c2_all(); [(RT *)_real n48SetBytes:d length:n index:i frag:F]; return; } \
    A *p = n48c2_for(self, N48C2_FN(go), sizeof(A) + n); p->n = n; p->i = i; memcpy(p->d, d, n); n48c2_wrote(); }
N48C2_STAGE(Vertex, NO)
N48C2_STAGE(Fragment, YES)
N48C2_NOTE(setViewport:(MTLViewport)v, MTLViewport v;, p->v = v, [r setViewport:p->v])
N48C2_NOTE(setScissorRect:(MTLScissorRect)v, MTLScissorRect v;, p->v = v, [r setScissorRect:p->v])
- (void)setViewports:(const MTLViewport *)v count:(NSUInteger)n { if (n == 1 && v) [self n48LateViewports:v count:1]; else if (v) [self n48LateViewports:v count:MIN(n, (NSUInteger)16)]; }
N48C2_NOTE(n48LateViewports:(const MTLViewport *)v count:(NSUInteger)n, NSUInteger n; MTLViewport v[16];, p->n = n; memcpy(p->v, v, n * sizeof *v), [r setViewports:p->v count:p->n])
- (void)setScissorRects:(const MTLScissorRect *)v count:(NSUInteger)n { if (v) [self n48LateScissors:v count:MIN(n, (NSUInteger)16)]; }
N48C2_NOTE(n48LateScissors:(const MTLScissorRect *)v count:(NSUInteger)n, NSUInteger n; MTLScissorRect v[16];, p->n = n; memcpy(p->v, v, n * sizeof *v), [r setScissorRects:p->v count:p->n])
N48C2_NOTE(setCullMode:(MTLCullMode)m, MTLCullMode m;, p->m = m, [r setCullMode:p->m])
N48C2_NOTE(setFrontFacingWinding:(MTLWinding)m, MTLWinding m;, p->m = m, [r setFrontFacingWinding:p->m])
N48C2_NOTE(setTriangleFillMode:(MTLTriangleFillMode)m, MTLTriangleFillMode m;, p->m = m, [r setTriangleFillMode:p->m])
N48C2_NOTE(setDepthClipMode:(NSUInteger)m, NSUInteger m;, p->m = m, [r setDepthClipMode:p->m])
N48C2_NOTE(setDepthBias:(float)a slopeScale:(float)b clamp:(float)c, float a; float b; float c;, p->a = a; p->b = b; p->c = c, [r setDepthBias:p->a slopeScale:p->b clamp:p->c])
N48C2_NOTE(setBlendColorRed:(float)a green:(float)b blue:(float)c alpha:(float)d, float a; float b; float c; float d;, p->a = a; p->b = b; p->c = c; p->d = d, [r setBlendColorRed:p->a green:p->b blue:p->c alpha:p->d])
N48C2_NOTE(setStencilReferenceValue:(uint32_t)v, uint32_t v;, p->v = v, [r setStencilReferenceValue:p->v])
N48C2_NOTE(setStencilFrontReferenceValue:(uint32_t)f backReferenceValue:(uint32_t)b, uint32_t f; uint32_t b;, p->f = f; p->b = b, [r setStencilFrontReferenceValue:p->f backReferenceValue:p->b])
N48C2_NOTE(setVisibilityResultMode:(NSUInteger)m offset:(NSUInteger)o, NSUInteger m; NSUInteger o;, p->m = m; p->o = o, [r setVisibilityResultMode:p->m offset:p->o])
N48C2_NOTE(setColorStoreAction:(NSUInteger)a atIndex:(NSUInteger)i, NSUInteger a; NSUInteger i;, p->a = a; p->i = i, [r setColorStoreAction:p->a atIndex:p->i])
N48C2_NOTE(setDepthStoreAction:(NSUInteger)a, NSUInteger a;, p->a = a, [r setDepthStoreAction:p->a])
N48C2_NOTE(setStencilStoreAction:(NSUInteger)a, NSUInteger a;, p->a = a, [r setStencilStoreAction:p->a])
N48C2_NOTE(memoryBarrierWithScope:(NSUInteger)s afterStages:(NSUInteger)a beforeStages:(NSUInteger)b, NSUInteger s; NSUInteger a; NSUInteger b;, p->s = s; p->a = a; p->b = b, [r memoryBarrierWithScope:p->s afterStages:p->a beforeStages:p->b])
N48C2_NOTE(memoryBarrierWithResources:(const id __unsafe_unretained *)o count:(NSUInteger)n afterStages:(NSUInteger)a beforeStages:(NSUInteger)b, NSUInteger n; NSUInteger a; NSUInteger b;, (void)o; p->n = n; p->a = a; p->b = b,
    [r memoryBarrierWithResources:N48C2_NONE(p) count:p->n afterStages:p->a beforeStages:p->b])
N48C2_NOTE(textureBarrier, , (void)0, ((void (*)(id, SEL))objc_msgSend)(r, sel_getUid("textureBarrier")))   // an old name, still called
- (void)updateFence:(id)f afterStages:(NSUInteger)s { (void)f; (void)s; }    // the real ones do nothing: encoders are in order anyway
- (void)waitForFence:(id)f beforeStages:(NSUInteger)s { (void)f; (void)s; }
N48C2_NOTE(sampleCountersInBuffer:(__unsafe_unretained id)o atSampleIndex:(NSUInteger)i withBarrier:(BOOL)b, __unsafe_unretained id o; NSUInteger i; BOOL b;, KEEP(o); p->o = o; p->i = i; p->b = b, [r sampleCountersInBuffer:p->o atSampleIndex:p->i withBarrier:p->b])
N48C2_NOTE(drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)c instanceCount:(NSUInteger)ic baseInstance:(NSUInteger)bi, MTLPrimitiveType t; NSUInteger s; NSUInteger c; NSUInteger ic; NSUInteger bi;,
    p->t = t; p->s = s; p->c = c; p->ic = ic; p->bi = bi, [r drawPrimitives:p->t vertexStart:p->s vertexCount:p->c instanceCount:p->ic baseInstance:p->bi])
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)c { [self drawPrimitives:t vertexStart:s vertexCount:c instanceCount:1 baseInstance:0]; }
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)c instanceCount:(NSUInteger)ic { [self drawPrimitives:t vertexStart:s vertexCount:c instanceCount:ic baseInstance:0]; }
N48C2_NOTE(drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)c indexType:(MTLIndexType)it indexBuffer:(__unsafe_unretained id)o indexBufferOffset:(NSUInteger)off instanceCount:(NSUInteger)ic baseVertex:(NSInteger)bv baseInstance:(NSUInteger)bi,
    MTLPrimitiveType t; NSUInteger c; MTLIndexType it; __unsafe_unretained id o; NSUInteger off; NSUInteger ic; NSInteger bv; NSUInteger bi;, KEEP(o); p->t = t; p->c = c; p->it = it; p->o = o; p->off = off; p->ic = ic; p->bv = bv; p->bi = bi,
    [r drawIndexedPrimitives:p->t indexCount:p->c indexType:p->it indexBuffer:p->o indexBufferOffset:p->off instanceCount:p->ic baseVertex:p->bv baseInstance:p->bi])
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)c indexType:(MTLIndexType)it indexBuffer:(__unsafe_unretained id)ib indexBufferOffset:(NSUInteger)off instanceCount:(NSUInteger)ic {
    [self drawIndexedPrimitives:t indexCount:c indexType:it indexBuffer:ib indexBufferOffset:off instanceCount:ic baseVertex:0 baseInstance:0]; }
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)c indexType:(MTLIndexType)it indexBuffer:(__unsafe_unretained id)ib indexBufferOffset:(NSUInteger)off {
    [self drawIndexedPrimitives:t indexCount:c indexType:it indexBuffer:ib indexBufferOffset:off instanceCount:1 baseVertex:0 baseInstance:0]; }
N48C2_NOTE(drawPrimitives:(MTLPrimitiveType)t indirectBuffer:(__unsafe_unretained id)o indirectBufferOffset:(NSUInteger)off, MTLPrimitiveType t; __unsafe_unretained id o; NSUInteger off;, KEEP(o); p->t = t; p->o = o; p->off = off,
    [r drawPrimitives:p->t indirectBuffer:p->o indirectBufferOffset:p->off])
N48C2_NOTE(drawIndexedPrimitives:(MTLPrimitiveType)t indexType:(MTLIndexType)it indexBuffer:(__unsafe_unretained id)ib indexBufferOffset:(NSUInteger)io indirectBuffer:(__unsafe_unretained id)o indirectBufferOffset:(NSUInteger)off,
    MTLPrimitiveType t; MTLIndexType it; __unsafe_unretained id ib; NSUInteger io; __unsafe_unretained id o; NSUInteger off;, KEEP(ib); KEEP(o); p->t = t; p->it = it; p->ib = ib; p->io = io; p->o = o; p->off = off,
    [r drawIndexedPrimitives:p->t indexType:p->it indexBuffer:p->ib indexBufferOffset:p->io indirectBuffer:p->o indirectBufferOffset:p->off])
#undef RT
@end

@implementation N48LateComputeEncoder
#define RT N48ComputeEncoder
- (Class)n48Kind { return [RT class]; }
N48C2_NOTE(setComputePipelineState:(__unsafe_unretained id)o, __unsafe_unretained id o;, KEEP(o); p->o = o, [r setComputePipelineState:p->o])
N48C2_NOTE(setBuffer:(__unsafe_unretained id)o offset:(NSUInteger)off atIndex:(NSUInteger)i, __unsafe_unretained id o; NSUInteger off; NSUInteger i;, KEEP(o); p->o = o; p->off = off; p->i = i, [r setBuffer:p->o offset:p->off atIndex:p->i])
N48C2_NOTE(setBufferOffset:(NSUInteger)off atIndex:(NSUInteger)i, NSUInteger off; NSUInteger i;, p->off = off; p->i = i, [r setBufferOffset:p->off atIndex:p->i])
N48C2_NOTE(setTexture:(__unsafe_unretained id)o atIndex:(NSUInteger)i, __unsafe_unretained id o; NSUInteger i;, KEEP(o); p->o = o; p->i = i, [r setTexture:p->o atIndex:p->i])
N48C2_NOTE(setSamplerState:(__unsafe_unretained id)o atIndex:(NSUInteger)i, __unsafe_unretained id o; NSUInteger i;, KEEP(o); p->o = o; p->i = i, [r setSamplerState:p->o atIndex:p->i])
- (void)setBuffers:(const id __unsafe_unretained *)b offsets:(const NSUInteger *)o withRange:(NSRange)g { for (NSUInteger k = 0; k < g.length; k++) [self setBuffer:b[k] offset:o[k] atIndex:g.location + k]; }
- (void)setTextures:(const id __unsafe_unretained *)t withRange:(NSRange)g { for (NSUInteger k = 0; k < g.length; k++) [self setTexture:t[k] atIndex:g.location + k]; }
- (void)setSamplerStates:(const id __unsafe_unretained *)t withRange:(NSRange)g { for (NSUInteger k = 0; k < g.length; k++) [self setSamplerState:t[k] atIndex:g.location + k]; }
- (void)setBytes:(const void *)d length:(NSUInteger)n atIndex:(NSUInteger)i {
    if (_ended) return;
    typedef struct { NSUInteger n, i; uint8_t d[]; } A; static void (^const go)(RT * __unsafe_unretained, const A *) = ^(RT * __unsafe_unretained r, const A *p) { [r setBytes:p->d length:p->n atIndex:p->i]; };
    if (!d || n > N48C2_BYTES / 8) { n48c2_all(); [(RT *)_real setBytes:d length:n atIndex:i]; return; }
    A *p = n48c2_for(self, N48C2_FN(go), sizeof(A) + n); p->n = n; p->i = i; memcpy(p->d, d, n); n48c2_wrote();
}
N48C2_NOTE(setThreadgroupMemoryLength:(NSUInteger)n atIndex:(NSUInteger)i, NSUInteger n; NSUInteger i;, p->n = n; p->i = i, [r setThreadgroupMemoryLength:p->n atIndex:p->i])
N48C2_NOTE(memoryBarrierWithScope:(NSUInteger)s, NSUInteger s;, p->s = s, [r memoryBarrierWithScope:p->s])
N48C2_NOTE(memoryBarrierWithResources:(const id __unsafe_unretained *)o count:(NSUInteger)n, NSUInteger n;, (void)o; p->n = n, [r memoryBarrierWithResources:N48C2_NONE(p) count:p->n])
- (void)updateFence:(id)f { (void)f; }
- (void)waitForFence:(id)f { (void)f; }
N48C2_NOTE(sampleCountersInBuffer:(__unsafe_unretained id)o atSampleIndex:(NSUInteger)i withBarrier:(BOOL)b, __unsafe_unretained id o; NSUInteger i; BOOL b;, KEEP(o); p->o = o; p->i = i; p->b = b, [r sampleCountersInBuffer:p->o atSampleIndex:p->i withBarrier:p->b])
N48C2_NOTE(dispatchThreadgroups:(MTLSize)g threadsPerThreadgroup:(MTLSize)t, MTLSize g; MTLSize t;, p->g = g; p->t = t, [r dispatchThreadgroups:p->g threadsPerThreadgroup:p->t])
N48C2_NOTE(dispatchThreads:(MTLSize)g threadsPerThreadgroup:(MTLSize)t, MTLSize g; MTLSize t;, p->g = g; p->t = t, [r dispatchThreads:p->g threadsPerThreadgroup:p->t])
N48C2_NOTE(dispatchThreadgroupsWithIndirectBuffer:(__unsafe_unretained id)o indirectBufferOffset:(NSUInteger)off threadsPerThreadgroup:(MTLSize)t, __unsafe_unretained id o; NSUInteger off; MTLSize t;, KEEP(o); p->o = o; p->off = off; p->t = t,
    [r dispatchThreadgroupsWithIndirectBuffer:p->o indirectBufferOffset:p->off threadsPerThreadgroup:p->t])
#undef RT
@end

@implementation N48LateBlitEncoder
#define RT N48BlitEncoder
- (Class)n48Kind { return [RT class]; }
N48C2_NOTE(copyFromTexture:(__unsafe_unretained id)a sourceSlice:(NSUInteger)ss sourceLevel:(NSUInteger)sl sourceOrigin:(MTLOrigin)so sourceSize:(MTLSize)sz toTexture:(__unsafe_unretained id)b destinationSlice:(NSUInteger)ds destinationLevel:(NSUInteger)dl destinationOrigin:(MTLOrigin)dorg,
    __unsafe_unretained id a; __unsafe_unretained id b; NSUInteger ss; NSUInteger sl; NSUInteger ds; NSUInteger dl; MTLOrigin so; MTLOrigin dorg; MTLSize sz;,
    KEEP(a); KEEP(b); p->a = a; p->b = b; p->ss = ss; p->sl = sl; p->ds = ds; p->dl = dl; p->so = so; p->dorg = dorg; p->sz = sz,
    [r copyFromTexture:p->a sourceSlice:p->ss sourceLevel:p->sl sourceOrigin:p->so sourceSize:p->sz toTexture:p->b destinationSlice:p->ds destinationLevel:p->dl destinationOrigin:p->dorg])
N48C2_NOTE(copyFromBuffer:(__unsafe_unretained id)a sourceOffset:(NSUInteger)so sourceBytesPerRow:(NSUInteger)br sourceBytesPerImage:(NSUInteger)bi sourceSize:(MTLSize)sz toTexture:(__unsafe_unretained id)b destinationSlice:(NSUInteger)ds destinationLevel:(NSUInteger)dl destinationOrigin:(MTLOrigin)dorg,
    __unsafe_unretained id a; __unsafe_unretained id b; NSUInteger so; NSUInteger br; NSUInteger bi; NSUInteger ds; NSUInteger dl; MTLOrigin dorg; MTLSize sz;,
    KEEP(a); KEEP(b); p->a = a; p->b = b; p->so = so; p->br = br; p->bi = bi; p->ds = ds; p->dl = dl; p->dorg = dorg; p->sz = sz,
    [r copyFromBuffer:p->a sourceOffset:p->so sourceBytesPerRow:p->br sourceBytesPerImage:p->bi sourceSize:p->sz toTexture:p->b destinationSlice:p->ds destinationLevel:p->dl destinationOrigin:p->dorg])
N48C2_NOTE(copyFromTexture:(__unsafe_unretained id)a sourceSlice:(NSUInteger)ss sourceLevel:(NSUInteger)sl sourceOrigin:(MTLOrigin)so sourceSize:(MTLSize)sz toBuffer:(__unsafe_unretained id)b destinationOffset:(NSUInteger)off destinationBytesPerRow:(NSUInteger)br destinationBytesPerImage:(NSUInteger)bi,
    __unsafe_unretained id a; __unsafe_unretained id b; NSUInteger ss; NSUInteger sl; NSUInteger off; NSUInteger br; NSUInteger bi; MTLOrigin so; MTLSize sz;,
    KEEP(a); KEEP(b); p->a = a; p->b = b; p->ss = ss; p->sl = sl; p->off = off; p->br = br; p->bi = bi; p->so = so; p->sz = sz,
    [r copyFromTexture:p->a sourceSlice:p->ss sourceLevel:p->sl sourceOrigin:p->so sourceSize:p->sz toBuffer:p->b destinationOffset:p->off destinationBytesPerRow:p->br destinationBytesPerImage:p->bi])
N48C2_NOTE(copyFromBuffer:(__unsafe_unretained id)a sourceOffset:(NSUInteger)so sourceBytesPerRow:(NSUInteger)br sourceBytesPerImage:(NSUInteger)bi sourceSize:(MTLSize)sz toTexture:(__unsafe_unretained id)b destinationSlice:(NSUInteger)ds destinationLevel:(NSUInteger)dl destinationOrigin:(MTLOrigin)dorg options:(NSUInteger)o,
    __unsafe_unretained id a; __unsafe_unretained id b; NSUInteger so; NSUInteger br; NSUInteger bi; NSUInteger ds; NSUInteger dl; MTLOrigin dorg; MTLSize sz; NSUInteger o;,
    KEEP(a); KEEP(b); p->a = a; p->b = b; p->so = so; p->br = br; p->bi = bi; p->ds = ds; p->dl = dl; p->dorg = dorg; p->sz = sz; p->o = o,
    [r copyFromBuffer:p->a sourceOffset:p->so sourceBytesPerRow:p->br sourceBytesPerImage:p->bi sourceSize:p->sz toTexture:p->b destinationSlice:p->ds destinationLevel:p->dl destinationOrigin:p->dorg options:p->o])
N48C2_NOTE(copyFromTexture:(__unsafe_unretained id)a sourceSlice:(NSUInteger)ss sourceLevel:(NSUInteger)sl sourceOrigin:(MTLOrigin)so sourceSize:(MTLSize)sz toBuffer:(__unsafe_unretained id)b destinationOffset:(NSUInteger)off destinationBytesPerRow:(NSUInteger)br destinationBytesPerImage:(NSUInteger)bi options:(NSUInteger)o,
    __unsafe_unretained id a; __unsafe_unretained id b; NSUInteger ss; NSUInteger sl; NSUInteger off; NSUInteger br; NSUInteger bi; MTLOrigin so; MTLSize sz; NSUInteger o;,
    KEEP(a); KEEP(b); p->a = a; p->b = b; p->ss = ss; p->sl = sl; p->off = off; p->br = br; p->bi = bi; p->so = so; p->sz = sz; p->o = o,
    [r copyFromTexture:p->a sourceSlice:p->ss sourceLevel:p->sl sourceOrigin:p->so sourceSize:p->sz toBuffer:p->b destinationOffset:p->off destinationBytesPerRow:p->br destinationBytesPerImage:p->bi options:p->o])
N48C2_NOTE(copyFromBuffer:(__unsafe_unretained id)a sourceOffset:(NSUInteger)so toBuffer:(__unsafe_unretained id)b destinationOffset:(NSUInteger)off size:(NSUInteger)n, __unsafe_unretained id a; __unsafe_unretained id b; NSUInteger so; NSUInteger off; NSUInteger n;,
    KEEP(a); KEEP(b); p->a = a; p->b = b; p->so = so; p->off = off; p->n = n, [r copyFromBuffer:p->a sourceOffset:p->so toBuffer:p->b destinationOffset:p->off size:p->n])
N48C2_NOTE(copyFromTexture:(__unsafe_unretained id)a sourceSlice:(NSUInteger)ss sourceLevel:(NSUInteger)sl toTexture:(__unsafe_unretained id)b destinationSlice:(NSUInteger)ds destinationLevel:(NSUInteger)dl sliceCount:(NSUInteger)sc levelCount:(NSUInteger)lc,
    __unsafe_unretained id a; __unsafe_unretained id b; NSUInteger ss; NSUInteger sl; NSUInteger ds; NSUInteger dl; NSUInteger sc; NSUInteger lc;, KEEP(a); KEEP(b); p->a = a; p->b = b; p->ss = ss; p->sl = sl; p->ds = ds; p->dl = dl; p->sc = sc; p->lc = lc,
    [r copyFromTexture:p->a sourceSlice:p->ss sourceLevel:p->sl toTexture:p->b destinationSlice:p->ds destinationLevel:p->dl sliceCount:p->sc levelCount:p->lc])
N48C2_NOTE(copyFromTexture:(__unsafe_unretained id)a toTexture:(__unsafe_unretained id)b, __unsafe_unretained id a; __unsafe_unretained id b;, KEEP(a); KEEP(b); p->a = a; p->b = b, [r copyFromTexture:p->a toTexture:p->b])
N48C2_NOTE(fillBuffer:(__unsafe_unretained id)o range:(NSRange)g value:(uint8_t)v, __unsafe_unretained id o; NSRange g; uint8_t v;, KEEP(o); p->o = o; p->g = g; p->v = v, [r fillBuffer:p->o range:p->g value:p->v])
N48C2_NOTE(generateMipmapsForTexture:(__unsafe_unretained id)o, __unsafe_unretained id o;, KEEP(o); p->o = o, [r generateMipmapsForTexture:p->o])
N48C2_NOTE(synchronizeResource:(__unsafe_unretained id)o, __unsafe_unretained id o;, KEEP(o); p->o = o, [r synchronizeResource:p->o])
N48C2_NOTE(synchronizeTexture:(__unsafe_unretained id)o slice:(NSUInteger)s level:(NSUInteger)l, __unsafe_unretained id o; NSUInteger s; NSUInteger l;, KEEP(o); p->o = o; p->s = s; p->l = l, [r synchronizeTexture:p->o slice:p->s level:p->l])
N48C2_NOTE(sampleCountersInBuffer:(__unsafe_unretained id)o atSampleIndex:(NSUInteger)i withBarrier:(BOOL)b, __unsafe_unretained id o; NSUInteger i; BOOL b;, KEEP(o); p->o = o; p->i = i; p->b = b, [r sampleCountersInBuffer:p->o atSampleIndex:p->i withBarrier:p->b])
N48C2_NOTE(resolveCounters:(__unsafe_unretained id)a inRange:(NSRange)g destinationBuffer:(__unsafe_unretained id)b destinationOffset:(NSUInteger)off, __unsafe_unretained id a; __unsafe_unretained id b; NSRange g; NSUInteger off;,
    KEEP(a); KEEP(b); p->a = a; p->b = b; p->g = g; p->off = off, [(id<MTLBlitCommandEncoder>)r resolveCounters:p->a inRange:p->g destinationBuffer:p->b destinationOffset:p->off])
- (void)updateFence:(id)f { (void)f; }
- (void)waitForFence:(id)f { (void)f; }
#undef RT
@end
#undef KEEP

// ---- the command buffer that X-Plane gets: an ordinary one, whose calls are noted down ----
@interface N48LateCommandBuffer : N48CommandBuffer @end
// It becomes an ordinary one, for good: something was asked that is not noted down. Its own notes are carried out first
static void n48c2_ordinary(__unsafe_unretained N48CommandBuffer *cb, SEL why) {
    struct n48c2_cb *c = cb->_c2; const BOOL mine = n48c2_mine(); if (mine) { if (why) n48c2_name(why); n48c2_all(); } else n48c2_theirs(atomic_load(&c->state) ? c->last : n48sc2_given(&C2.q));
    if (!atomic_load(&c->state)) { c->plain = YES; atomic_fetch_add(&C2.plain, 1); }
    object_setClass(cb, [N48CommandBuffer class]);
}
static inline BOOL n48c2_noting(__unsafe_unretained N48CommandBuffer *cb, SEL s) {   // YES: note it down. NO: it is an ordinary command buffer now
    if (atomic_load_explicit(&cb->_c2->state, memory_order_relaxed) == N48C2_OPEN && n48c2_mine()) return YES;
    n48c2_ordinary(cb, s); return NO;
}
// As n48c2_noting, for an encoder. Another command buffer that is not noted down may stay open for long, say the uploads of a plugin that draws with OpenGL: every note is waited
// for meanwhile, and that costs more than the second thread saves. Then this thread does its work itself, until one of its encoders begins with no such command buffer open
static BOOL n48c2_starts(__unsafe_unretained N48CommandBuffer *cb, SEL s) {
    if (!n48c2_noting(cb, s)) return NO;
    if (!atomic_load_explicit(&C2.plain, memory_order_relaxed)) { C2.each = 0; return YES; }
    if (C2.each < N48C2_EACH) return YES;
    static BOOL told; if (!told) { told = YES; N48LOG("T1 second core: a command buffer that is not noted down stays open for long; the drawing calls are carried out by their own thread meanwhile"); }
    n48c2_ordinary(cb, NULL); return NO;
}
static void n48c2_until(__unsafe_unretained N48CommandBuffer *cb) {   // its commit has been carried out (or was never called)
    struct n48c2_cb *c = cb->_c2; if (n48c2_direct || !c || !atomic_load(&c->state)) return;
    if (n48c2_mine()) { n48c2_tell(); n48c2_wait(c->last); } else n48c2_theirs(c->last);
}
typedef struct { void *enc, *arg; NSUInteger type; int how; } n48c2_begun;
static void n48c2_begins(const void *b, __unsafe_unretained id r, const void *args) {
    (void)b; (void)r; const n48c2_begun *p = args; __unsafe_unretained N48LateEncoder *e = (__bridge N48LateEncoder *)p->enc; N48CommandBuffer *cb = e->_cb; const id d = (__bridge_transfer id)p->arg; n48c2_open++;
    e->_real = p->how == 0 ? [cb renderCommandEncoderWithDescriptor:d] : p->how == 1 ? [cb computeCommandEncoder] : p->how == 2 ? [cb computeCommandEncoderWithDescriptor:d] : p->how == 3 ? [cb computeCommandEncoderWithDispatchType:p->type]
        : p->how == 4 ? [cb blitCommandEncoder] : [cb blitCommandEncoderWithDescriptor:d];
}
static id n48c2_encoder(__unsafe_unretained N48CommandBuffer *cb, int how, __unsafe_unretained id descriptor, NSUInteger type) {
    N48LateEncoder *e = how == 0 ? [N48LateRenderEncoder alloc] : how < 4 ? (id)[N48LateComputeEncoder alloc] : (id)[N48LateBlitEncoder alloc]; if (!(e = [e init])) return nil;
    e->_cb = cb; e->_c = cb->_c2; n48c2_begun *p = n48c2_note((const void *)n48c2_begins, sizeof *p);
    *p = (n48c2_begun){ (__bridge_retained void *)e, (__bridge_retained void *)[descriptor copy], type, how }; n48c2_wrote(); return e;   // the descriptor is the caller's to change
}
typedef struct { void *cb, *o; double t; uint64_t v; uint32_t ms; int what; } n48c2_did;
static void n48c2_does(const void *b, __unsafe_unretained id r, const void *args) {
    (void)b; (void)r; const n48c2_did *p = args; N48CommandBuffer *cb = (__bridge_transfer id)p->cb; const id o = (__bridge_transfer id)p->o;
    switch (p->what) {
        case 0: [cb presentDrawable:o]; break; case 1: [cb presentDrawable:o atTime:p->t]; break; case 2: [cb presentDrawable:o afterMinimumDuration:p->t]; break;
        case 3: [cb encodeSignalEvent:o value:p->v]; break; default: [cb encodeWaitForEvent:o value:p->v timeout:p->ms]; break;
    }
}
static void n48c2_do(__unsafe_unretained N48CommandBuffer *cb, int what, __unsafe_unretained id o, double t, uint64_t v, uint32_t ms) {
    n48c2_did *p = n48c2_note((const void *)n48c2_does, sizeof *p); *p = (n48c2_did){ (void *)(__bridge_retained void *)cb, (__bridge_retained void *)o, t, v, ms, what }; n48c2_wrote();
}
typedef struct { void *cb; n48sc2_held held; } n48c2_commits;
static void n48c2_over(const void *b, __unsafe_unretained id r, const void *args) {
    (void)b; (void)r; const n48c2_commits *p = args; N48CommandBuffer *cb = (__bridge_transfer id)p->cb; atomic_store(&cb->_c2->state, N48C2_BEGUN); [cb commit]; n48c2_let(p->held);
}
// While it is made and freed there is no note of it, and it answers as an ordinary one
static inline int n48c2_state(__unsafe_unretained N48CommandBuffer *cb) { struct n48c2_cb *c = cb->_c2; return !c ? N48C2_BEGUN : n48c2_direct ? N48C2_OPEN : atomic_load_explicit(&c->state, memory_order_acquire); }
@implementation N48LateCommandBuffer
// What X-Plane does not need from here: the notes come first, then the command buffer is an ordinary one
+ (void)n48Prepare {
    static const char *const usual[] = { "device", "commandQueue", "retainedReferences", "label", "setLabel:", "addCompletedHandler:", "addScheduledHandler:", "errorOptions", "userDictionary", "globalTraceObjectID", "protectionOptions", "setProtectionOptions:",
        "isProfilingEnabled", "setProfilingEnabled:", "deadlineProfile", "privateData", "setPrivateData:", "privateDataOffset", "setPrivateDataOffset:", "privateLoggingBuffer", "setPrivateLoggingBuffer:", "getListIndex", "sharedIndirectionTable",
        "setSharedIndirectionTable:", "pushDebugGroup:", "popDebugGroup", "logs", "setLogs:", "setResponsibleTaskIDs:count:", "profilingResults", "configWithCommandBufferDescriptor:" };   // these do not meet anything that is noted down
    const char *const lists[] = { "MTLCommandBuffer", "MTLCommandBufferSPI" };
    for (unsigned l = 0; l < 2; l++) for (int req = 0; req < 2; req++) {
        Protocol *pr = objc_getProtocol(lists[l]); unsigned n = 0; struct objc_method_description *d = pr ? protocol_copyMethodDescriptionList(pr, req != 0, YES, &n) : NULL;
        for (unsigned i = 0; i < n; i++) {
            BOOL skip = ![N48CommandBuffer instancesRespondToSelector:d[i].name]; for (unsigned k = 0; k < sizeof usual / sizeof *usual; k++) skip |= !strcmp(usual[k], sel_getName(d[i].name));
            if (!skip) (void)class_addMethod(self, d[i].name, _objc_msgForward, d[i].types);   // NO: it has its own, below
        }
        free(d);
    }
}
- (id)forwardingTargetForSelector:(SEL)s { (void)s; return nil; }
- (void)forwardInvocation:(NSInvocation *)i {
    if (n48c2_direct) { object_setClass(self, [N48CommandBuffer class]); [i invoke]; object_setClass(self, [N48LateCommandBuffer class]); return; }
    n48c2_ordinary(self, i.selector); [i invoke];
}
- (id)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)d { return n48c2_direct ? [super renderCommandEncoderWithDescriptor:d] : n48c2_starts(self, _cmd) ? n48c2_encoder(self, 0, d, 0) : [self renderCommandEncoderWithDescriptor:d]; }
- (id)computeCommandEncoder { return n48c2_direct ? [super computeCommandEncoder] : n48c2_starts(self, _cmd) ? n48c2_encoder(self, 1, nil, 0) : [self computeCommandEncoder]; }
- (id)computeCommandEncoderWithDescriptor:(id)d { return n48c2_direct ? [super computeCommandEncoderWithDescriptor:d] : n48c2_starts(self, _cmd) ? n48c2_encoder(self, 2, d, 0) : [self computeCommandEncoderWithDescriptor:d]; }
- (id)computeCommandEncoderWithDispatchType:(NSUInteger)t { return n48c2_direct ? [super computeCommandEncoderWithDispatchType:t] : n48c2_starts(self, _cmd) ? n48c2_encoder(self, 3, nil, t) : [self computeCommandEncoderWithDispatchType:t]; }
- (id)blitCommandEncoder { return n48c2_direct ? [super blitCommandEncoder] : n48c2_starts(self, _cmd) ? n48c2_encoder(self, 4, nil, 0) : [self blitCommandEncoder]; }
- (id)blitCommandEncoderWithDescriptor:(id)d { return n48c2_direct ? [super blitCommandEncoderWithDescriptor:d] : n48c2_starts(self, _cmd) ? n48c2_encoder(self, 5, d, 0) : [self blitCommandEncoderWithDescriptor:d]; }
- (void)presentDrawable:(id)o { if (n48c2_direct) [super presentDrawable:o]; else if (n48c2_noting(self, _cmd)) n48c2_do(self, 0, o, 0, 0, 0); else [self presentDrawable:o]; }
- (void)presentDrawable:(id)o atTime:(CFTimeInterval)t { if (n48c2_direct) [super presentDrawable:o atTime:t]; else if (n48c2_noting(self, _cmd)) n48c2_do(self, 1, o, t, 0, 0); else [self presentDrawable:o atTime:t]; }
- (void)presentDrawable:(id)o afterMinimumDuration:(CFTimeInterval)t { if (n48c2_direct) [super presentDrawable:o afterMinimumDuration:t]; else if (n48c2_noting(self, _cmd)) n48c2_do(self, 2, o, t, 0, 0); else [self presentDrawable:o afterMinimumDuration:t]; }
- (void)encodeSignalEvent:(id)o value:(uint64_t)v { if (n48c2_direct) [super encodeSignalEvent:o value:v]; else if (n48c2_noting(self, _cmd)) n48c2_do(self, 3, o, 0, v, 0); else [self encodeSignalEvent:o value:v]; }
- (void)encodeWaitForEvent:(id)o value:(uint64_t)v { [self encodeWaitForEvent:o value:v timeout:60000]; }
- (void)encodeWaitForEvent:(id)o value:(uint64_t)v timeout:(uint32_t)ms { if (n48c2_direct) [super encodeWaitForEvent:o value:v timeout:ms]; else if (n48c2_noting(self, _cmd)) n48c2_do(self, 4, o, 0, v, ms); else [self encodeWaitForEvent:o value:v timeout:ms]; }
- (VkCommandBuffer)vk {   // a part of the driver that X-Plane called with this command buffer records into it itself
    if (!n48c2_direct && n48c2_state(self) == N48C2_OPEN) n48c2_ordinary(self, _cmd);
    return [super vk];
}
- (void)commit {
    if (n48c2_direct) { [super commit]; return; }
    if (!n48c2_noting(self, _cmd)) { [self commit]; return; }
    struct n48c2_cb *c = _c2; const BOOL frame = c->frame;
    n48c2_commits *p = n48c2_note((const void *)n48c2_over, sizeof *p); *p = (n48c2_commits){ (void *)(__bridge_retained void *)self, c->held }; c->held = (n48sc2_held){ NULL, 0, 0 };
    n48sc2_wrote(&C2.q); c->last = C2.q.w; atomic_store(&c->state, N48C2_NOTED); n48c2_tell();
    if (C2.hard || atomic_load(&C2.plain)) { C2.hard = NO; n48c2_wait(C2.q.w); }
    if (!frame) return;
    n48c2_wait(C2.q.w);
}
// Its answers. From -commit on they are those of a committed command buffer, also while the commit is only noted down
- (MTLCommandBufferStatus)status {
    const int s = n48c2_state(self); if (s == N48C2_OPEN || !_c2) return [super status];
    const MTLCommandBufferStatus r = s == N48C2_BEGUN ? [super status] : MTLCommandBufferStatusCommitted; return r < MTLCommandBufferStatusCommitted ? MTLCommandBufferStatusCommitted : r;
}
- (NSError *)error { return n48c2_state(self) == N48C2_NOTED ? nil : [super error]; }
- (CFTimeInterval)GPUStartTime { return n48c2_state(self) == N48C2_NOTED ? 0 : [super GPUStartTime]; }
- (CFTimeInterval)GPUEndTime { return n48c2_state(self) == N48C2_NOTED ? 0 : [super GPUEndTime]; }
- (CFTimeInterval)kernelStartTime { return n48c2_state(self) == N48C2_NOTED ? 0 : [super kernelStartTime]; }
- (CFTimeInterval)kernelEndTime { return n48c2_state(self) == N48C2_NOTED ? 0 : [super kernelEndTime]; }
- (void)waitUntilScheduled { n48c2_until(self); [super waitUntilScheduled]; }
- (void)waitUntilCompleted { n48c2_until(self); [super waitUntilCompleted]; }
@end
BOOL n48c2_usual(__unsafe_unretained id cb) { const Class c = object_getClass(cb); return c == [N48CommandBuffer class] || c == [N48LateCommandBuffer class]; }
N48CommandBuffer *n48c2_make(N48CommandQueue *q, BOOL refs) {   // -commandBuffer
    const BOOL note = atomic_load_explicit(&C2.queue, memory_order_acquire) == (uintptr_t)(__bridge void *)q && !n48c2_direct && (n48fx_on & N48FX_CORE) && n48c2_mine() && atomic_load_explicit(&C2.ends, memory_order_relaxed) == 2;
    if (!note) return [[N48CommandBuffer alloc] initWithQueue:q retainedReferences:refs];
    static dispatch_once_t once; dispatch_once(&once, ^{ [N48LateCommandBuffer n48Prepare]; }); struct n48c2_cb *c = calloc(1, sizeof *c); if (!c) return [[N48CommandBuffer alloc] initWithQueue:q retainedReferences:refs];
    N48CommandBuffer *cb = [[N48LateCommandBuffer alloc] initWithQueue:q retainedReferences:refs]; if (!cb) { free(c); return nil; }
    cb->_c2 = c; return cb;
}
void n48c2_gone(__unsafe_unretained N48CommandBuffer *cb, BOOL dead) {   // one that is not noted down is committed; or any of them is freed
    struct n48c2_cb *c = cb->_c2; if (!c) return;
    if (c->plain) { c->plain = NO; atomic_fetch_sub(&C2.plain, 1); }
    if (dead) { cb->_c2 = NULL; n48c2_let(c->held); free(c); }
}
