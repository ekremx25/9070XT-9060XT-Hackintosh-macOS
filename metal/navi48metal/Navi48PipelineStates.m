//
//  Navi48PipelineStates.m — render and compute pipeline states, fallback objects, the Metal 3 heap.
//  Part of the Navi48Metal bundle; shared declarations: Navi48Internal.h.
//
#include "Navi48Internal.h"
#include "n48_indexguard.h"
#include "n48_indexbatch_spv.h"
#include "n48_singather.h"

#include "n48_lolpipes.inc"
#include "n48_lolpair.inc"
@implementation N48RenderPipelineState
- (BOOL)n48IndirectReady { return n48i_render_contract(_m59PushSize,_fallback); }
- (instancetype)initWithDevice:(id)dev descriptor:(MTLRenderPipelineDescriptor *)d error:(NSError **)err { return [self initWithDevice:dev descriptor:d noFallback:NO error:err]; }
- (const char *)n48VName { return _vnm; }
- (const char *)n48FName { return _fnm; }
- (N48RenderPipelineState *)n48Real { uintptr_t p = n48hs_load(&_realp); return p ? (__bridge N48RenderPipelineState *)(void *)p : nil; }
// Runs on the watcher queue. Builds a complete NEW pipeline object from the recorded descriptor (no fallback allowed, no AIR dump) and publishes it.
- (BOOL)n48HotRebuild {
    if (!_hsDesc) return NO;
    NSError *e = nil;
    N48_LK_SCOPE; n48x_linkage_render(_hsDesc);   // build 18 (P3): the rebuild re-reads the descriptor's linkage on the watcher thread, so it looks under the same linked key
    N48RenderPipelineState *r = [[N48RenderPipelineState alloc] initWithDevice:_dev descriptor:_hsDesc noFallback:YES error:&e];
    if (!r) { N48LOG("HOT-SWAP rebuild failed: %s", e.localizedDescription.UTF8String); return NO; }
    r->_lbl = _lbl;
    uintptr_t v = (uintptr_t)CFBridgingRetain(r);
    if (!n48hs_install(&_realp, v)) { CFRelease((CFTypeRef)v); return NO; }   // lost a race (cannot happen: one watcher): keep the first
    return YES;
}
- (instancetype)initWithDevice:(id)dev descriptor:(MTLRenderPipelineDescriptor *)d noFallback:(BOOL)nofb error:(NSError **)err {
    N48_RSC_SCOPE((uint32_t)(d.rasterSampleCount ? d.rasterSampleCount : 1));   // The sample count every stage lookup / translation of this pipeline uses
    self = [super init];
    if (!self) return nil;
    _dev = dev; _noRaster = !d.isRasterizationEnabled; _lock = [NSLock new]; _variants = [NSMutableDictionary dictionary]; _owned = [NSMutableArray array];
    if (!n48_radv_open(err)) return nil;
    if (!n48v_render(self,dev,&d,err)) return nil;
    if(n48v_has(self))nofb=YES;
    if (d.supportIndirectCommandBuffers) nofb=YES; // M77: requested replay must have real stages
    if (!n48_tess_configure(self,dev,&d,err)) return nil;
    if (n48_tess_flags(self) != VK_SHADER_STAGE_VERTEX_BIT) nofb=YES;
    // 11e: SPIR-V from the cache; on a miss in WindowServer (or N48M_FORCE_FALLBACK with N48M_ALLOW) build BOTH stages
    // from the built-in magenta shaders instead of failing (the AIR is dumped by the caller-side n48_dump_pipeline).
    NSString *vname = nil, *fname = nil; NSError *e1 = nil, *e2 = nil; NSDictionary *mv_ = nil, *mf_ = nil;
    const BOOL plainStages = n48lol_on(N48LOL_MEM) && !n48v_has(self) && n48_tess_flags(self) == VK_SHADER_STAGE_VERTEX_BIT;
    N48LolPair *pair = plainStages ? n48lol_pair_find(n48lol_pair_key(d.vertexFunction, d.fragmentFunction, nil, nil)) : nil;   // n48_lolpair.inc
    if (pair) { vname = pair->vn; fname = pair->fn; mv_ = pair->mv; mf_ = pair->mf; }
    NSData *vsd = pair ? pair->vsd : n48_spv_lookup(d.vertexFunction, "vertex", &e1, &vname, &mv_);
    NSData *fsd = pair ? pair->fsp : n48_fs_lookup(d, &e2, &fname, &mf_);
    NSData *const fsd0 = fsd;
    n48_rt_pipeline(self,mv_,0); n48_rt_pipeline(self,mf_,1); // M72
    if(n48_rt_is_ray(d.vertexFunction) || n48_rt_is_ray(d.fragmentFunction)) nofb=YES;
    strlcpy(_vnm, vname.UTF8String ? vname.UTF8String : "?", sizeof _vnm); strlcpy(_fnm, fname.UTF8String ? fname.UTF8String : "?", sizeof _fnm);
    BOOL fb = NO;
    if (!vsd || !fsd) {
        NSError *e = e1 ? e1 : e2;
        const BOOL inproc = (e.code == 41 && (!nofb || n48v_has(self) || d.supportIndirectCommandBuffers || n48_rt_is_ray(d.vertexFunction) || n48_rt_is_ray(d.fragmentFunction)) && n48x_active()) ? YES : NO;   // The same for a pipeline with a ray stage (card: "spvcache miss" for the plain stage). Metal 76 (reviewer): M77 forbids the PLACEHOLDER for a pipeline that asks for indirect command buffers (engines set that on every pipeline); its shaders must still be translated in process on a cache miss. Metal 73 (reviewer): a table stage forbids the PLACEHOLDER, not the in-process translation of the pipeline's other, ordinary stage (card probe: "spvcache miss for vertex")
        if (inproc) {   // bundle 14: translate in this process first (the AIR dump and the daemon wait below are then skipped); a failure or a timeout falls through to today's fallback + hot-swap
            const uint64_t dl = n48_now() + (uint64_t)N48G_SYNC_WAIT_MS * 1000000ull;
            const BOOL tv = vsd ? YES : n48x_translate_fn(d.vertexFunction, "vertex", dl), tf = fsd ? YES : n48x_translate_fn(d.fragmentFunction, "fragment", dl);
            if (tv && tf) {
                e1 = nil; e2 = nil; mv_ = nil; mf_ = nil;
                vsd = n48_spv_lookup(d.vertexFunction, "vertex", &e1, &vname, &mv_);
                fsd = n48_fs_lookup(d, &e2, &fname, &mf_);
                strlcpy(_vnm, vname.UTF8String ? vname.UTF8String : "?", sizeof _vnm); strlcpy(_fnm, fname.UTF8String ? fname.UTF8String : "?", sizeof _fnm);
            }
        }
    }
    if (!vsd || !fsd) {
        if (atomic_load_explicit(&n48gl_live, memory_order_relaxed) && (n48glrefl_is_gl(d.vertexFunction) || n48glrefl_is_gl(d.fragmentFunction))) {
            if (err) *err=n48_err(194,@"GL pipeline translation failed; no placeholder reflection");
            N48_ONCE("GL pipeline refused: translation failed (renderer may use software processing)"); return nil;
        }
        NSError *e = e1 ? e1 : e2;
        const BOOL inproc = (e.code == 41 && !nofb && n48x_active()) ? YES : NO;
        if (e.code == 41 && n48_fallback_ok() && !nofb) {
            if (!inproc) (void)n48_dump_pipeline(d);   // C1: dump FIRST (the daemon translates what it is given), then (applications only) wait up to 3 s for it; bundle 14: not when this process translates in process
            if (!inproc && n48g_syncwait_applies(n48_is_ws(), atomic_load(&n48_app_admitted), n48_force_fallback(), n48_test_fb_as_ws())) {
                NSMutableArray<NSString *> *want = [NSMutableArray array];
                NSString *sv_ = n48_fn_sha(d.vertexFunction), *sf_ = n48_fn_sha(d.fragmentFunction);
                if (sv_) [want addObject:sv_];
                if (sf_) [want addObject:sf_];
                if (n48_sync_wait("render", want, NO)) {
                    e1 = nil; e2 = nil; mv_ = nil; mf_ = nil;
                    vsd = n48_spv_lookup(d.vertexFunction, "vertex", &e1, &vname, &mv_);
                    fsd = n48_fs_lookup(d, &e2, &fname, &mf_);
                    strlcpy(_vnm, vname.UTF8String ? vname.UTF8String : "?", sizeof _vnm); strlcpy(_fnm, fname.UTF8String ? fname.UTF8String : "?", sizeof _fnm);
                }
            }
            if (!vsd || !fsd) {
                fb = YES; _fallback = YES;
                if (!n48g_fallback_paints(n48_is_ws(), n48_force_fallback(), n48_test_fb_as_ws())) _noRaster = YES;   // An application: nothing is rasterized (n48_gate.h)
                N48LOG("FALLBACK %s / %s (%s)", vname.UTF8String, fname.UTF8String, e.localizedDescription.UTF8String);
            }
        } else { if (err) *err = e; return nil; }
    }
    _gl92 = atomic_load_explicit(&n48gl_live, memory_order_relaxed) && n48glrefl_is_gl(d.vertexFunction);
    if (_gl92) {
        n48gl108_descriptor(d,"pipeline");
        uint32_t *v=NULL,*f=NULL; size_t nv=0,nf=0;
        // Vulkan PointCoord appears lower-left after GL's viewport convention on this path.
        BOOL flip = !n48gl94_bool(d,@"isPointCoordLowerLeft");
        if (!n48gl94_spv(vsd.bytes,vsd.length/4,1,0,&v,&nv) || !n48gl94_spv(fsd.bytes,fsd.length/4,0,flip,&f,&nf)) {
            free(v);free(f);   // reviewer: a module the post-pass does not understand is used AS TRANSLATED (as until Metal 93), not refused
            N48_ONCE("GL builtin post-pass: unsupported SPIR-V interface; the pipeline keeps the translated modules (no default PointSize / PointCoord flip)");
        } else {
        if (nv*4 > vsd.length) N48_ONCE("GL vertex post-pass: added default PointSize = 1");
        if (nf*4 > fsd.length) N48_ONCE("GL fragment post-pass: inverted PointCoord.y for upper-left origin");
        vsd=[NSData dataWithBytesNoCopy:v length:nv*4 freeWhenDone:YES]; fsd=[NSData dataWithBytesNoCopy:f length:nf*4 freeWhenDone:YES];
        }
        if (!n48gl94_bool(d,@"isPointSizeOutputVS")) N48_ONCE("GL fixed point size: renderer profile does not send setPointSize; dynamic size override remains unavailable");
    }
    N48sRefl *rv = NULL, *rf = NULL; N48sMod mv = {0}, mf = {0}; char vep[128] = "main", fep[128] = "main";
    NSData *fsp = nil;
    if (!fb && !pair && d.fragmentFunction && n48x_active() && n48_tess_flags(self) == VK_SHADER_STAGE_VERTEX_BIT && !n48glrefl_is_gl(d.vertexFunction) && !n48glrefl_is_gl(d.fragmentFunction) &&
        !n48_rt_is_ray(d.vertexFunction) && !n48_rt_is_ray(d.fragmentFunction))
        fsd = n48m149_link(d.vertexFunction, d.fragmentFunction, vsd, fsd, _vnm, _fnm);   // Fragment inputs take the locations of the vertex outputs of the same names
    if (pair) {
        fsp = pair->fsp; rv = n48lol_unpack(pair->rv, 0); rf = n48lol_unpack(pair->rf, 1);
        if (!rv || !rf) { free(rv); free(rf); if (err) *err = n48_err(51, @"no memory for the SPIR-V reflection"); return nil; }
        strlcpy(vep, pair->vep, sizeof vep); strlcpy(fep, pair->fep, sizeof fep);
    } else if (!fb) {
        char why[256] = "";
        // Metal 52 BEGIN fs_set: step E. With the switch on the heap's set keeps its number (every other set still becomes set 1).
        if (n48_m3_status() == N48M3_ENABLED) fsp = n48_m3_spv_set(fsd, 1); else
        // Metal 52 END fs_set
        fsp = n48_spv_set(fsd, 1);   // fragment descriptors live in set 1 (binding-model comment above)
        rv = calloc(1, sizeof *rv); rf = calloc(1, sizeof *rf);
        if (!rv || !rf) { free(rv); free(rf); if (err) *err = n48_err(51, @"no memory for the SPIR-V reflection"); return nil; }
        BOOL bad = NO;
        if (n48s_parse(vsd.bytes, vsd.length / 4, &mv, why, sizeof why) || !mv.has_ep || mv.ep_model != 0 || n48s_reflect(&mv, 0, rv)) {
            if (err) *err = n48_err(51, [NSString stringWithFormat:@"vertex SPIR-V reflection: %s", why[0] ? why : rv->why[0] ? rv->why : "no/wrong entry point"]); bad = YES; }
        else if (n48s_parse(fsp.bytes, fsp.length / 4, &mf, why, sizeof why) || !mf.has_ep || mf.ep_model != 4 || n48s_reflect(&mf, 1, rf)) {
            if (err) *err = n48_err(52, [NSString stringWithFormat:@"fragment SPIR-V reflection: %s", why[0] ? why : rf->why[0] ? rf->why : "no/wrong entry point"]); bad = YES; }
        if (!bad) { strlcpy(vep, mv.ep_name, sizeof vep); strlcpy(fep, mf.ep_name, sizeof fep); }
        if (!bad && _gl92 && N48DO.glDynamic && n48_tess_flags(self) == VK_SHADER_STAGE_VERTEX_BIT) {
            uint32_t slots = N48R.lim.maxDescriptorSetStorageBuffersDynamic;
            n48s_gl_ranges(&mv, vsd.bytes, vsd.length / 4, 0, rv, &slots, N48R.lim.maxStorageBufferRange);
            if (n48glrefl_is_gl(d.fragmentFunction))
                n48s_gl_ranges(&mf, fsp.bytes, fsp.length / 4, 1, rf, &slots, N48R.lim.maxStorageBufferRange);
        }
        else if (!bad && !_gl92 && N48KS.on && n48_tess_flags(self) == VK_SHADER_STAGE_VERTEX_BIT && !n48_rt_is_ray(d.vertexFunction) && !n48_rt_is_ray(d.fragmentFunction)) {
            const uint32_t most = MIN(N48R.lim.maxDescriptorSetStorageBuffersDynamic, 8u);
            if (N48KS.sizes || N48KS.lol) { n48s_reach(&mv, vsd.bytes, vsd.length / 4, 0, rv); n48s_reach(&mf, fsp.bytes, fsp.length / 4, 1, rf); }
            if (N48KS.lol) n48s_moving_slots_lol(rv, rf, most, N48SC_TAIL); else n48s_moving_slots(rv, rf, most, N48KS.more);
        }
        n48s_free(&mv); n48s_free(&mf);
        if (bad) { free(rv); free(rf); return nil; }
    }
    if (!n48_tess_reflect(self,rv,err)) { free(rv); free(rf); return nil; }
    strlcpy(_vep, vep, sizeof _vep); strlcpy(_fep, fep, sizeof _fep);
    BOOL ok = NO;
    if (pair) { _lolPair = pair; _vs = pair->vs; _fs = pair->fs; ok = YES; }
    else do {
        _vs = fb ? n48_spv_module(n48_fb_vs_spv, sizeof n48_fb_vs_spv, "vertex", err) : n48_spv_module(vsd.bytes, vsd.length, "vertex", err); if (!_vs) break;
        _fs = fb ? n48_spv_module(n48_fb_fs_spv, sizeof n48_fb_fs_spv, "fragment", err) : n48_spv_module(fsp.bytes, fsp.length, "fragment", err); if (!_fs) break;
        ok = YES;
    } while (0);
    if (!ok) { free(rv); free(rf); return nil; }
    if (plainStages && !pair && !fb && !_gl92 && rv->maxset <= 0 && rf->maxset <= 1) {
        NSData *key = n48lol_pair_key(d.vertexFunction, d.fragmentFunction, vsd, fsd0);
        if (key) {
            N48LolPair *p = [N48LolPair new]; p->vsd = vsd; p->fsp = fsp; p->rv = n48lol_pack(rv, 0); p->rf = n48lol_pack(rf, 1); p->mv = mv_; p->mf = mf_; p->vn = vname; p->fn = fname;
            strlcpy(p->vep, vep, sizeof p->vep); strlcpy(p->fep, fep, sizeof p->fep); p->hash = n48lol_vs_hash(vsd, _vep, sizeof _vep);
            p->vs = _vs; p->fs = _fs;   // Before another thread can find it
            if (n48lol_pair_keep(key, p)) _lolPair = p; else p->vs = p->fs = VK_NULL_HANDLE;
        }
    }
    VkAttachmentDescription ads[9]; VkAttachmentReference refs[8]; uint32_t na = 0;
    {   // bundle 10: sample count, dynamic states, depth bias: n48pc_config (a colour-only single-sample pipeline gets exactly the old three dynamic states, one sample, no bias)
        const char *pcwhy = NULL;
        if (!n48pc_config(d.depthAttachmentPixelFormat != MTLPixelFormatInvalid, d.stencilAttachmentPixelFormat != MTLPixelFormatInvalid, (unsigned long)d.rasterSampleCount, d.alphaToCoverageEnabled ? 1 : 0, n48_ms_mask(), &_pc, &pcwhy)) {
            N48LOG("pipeline: rasterSampleCount %lu refused: %s (device mask 0x%x)", (unsigned long)d.rasterSampleCount, pcwhy, n48_ms_mask());
            if (err) *err = n48_err(44, [NSString stringWithFormat:@"rasterSampleCount %lu: %s", (unsigned long)d.rasterSampleCount, pcwhy]); free(rv); free(rf); return nil; }
    }
    for (NSUInteger i = 0; i < 8; i++) {
        MTLRenderPipelineColorAttachmentDescriptor *ca = d.colorAttachments[i];
        if (ca.pixelFormat == MTLPixelFormatInvalid) continue;
        const N48Fmt *f = n48_fmt(ca.pixelFormat);
        if (n48bc_bytes(ca.pixelFormat)) { if (err) *err=n48_err(159,@"BC render attachment formats are unsupported"); return nil; }
        if (!f) { N48LOG("pipeline: colour attachment %lu pixel format %lu has no Vulkan mapping in the format table", (unsigned long)i, (unsigned long)ca.pixelFormat);
                  if (err) *err = n48_err(43, [NSString stringWithFormat:@"unsupported colour attachment format %lu", (unsigned long)ca.pixelFormat]); free(rv); free(rf); return nil; }
        if ((f->flags & N48F_A8) && n48a8k_dev) f = &n48_fmt_a8k;   // The attachment is VK_FORMAT_A8_UNORM_KHR (the fragment's alpha is written)
        if (f->flags & N48F_A8) { N48LOG("pipeline: colour attachment %lu is A8Unorm: not supported (the fragment's alpha cannot be written into an R8 attachment)", (unsigned long)i);
                  if (err) *err = n48_err(43, @"unsupported colour attachment format 1 (A8Unorm render targets are not supported)"); free(rv); free(rf); return nil; }
        if (!n48_radv_open(err)) { free(rv); free(rf); return nil; }
        { VkFormatFeatureFlags ff = n48_fmt_feats(f), nd = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | (ca.isBlendingEnabled ? VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT : 0);
          if ((ff & nd) != nd) { N48LOG("pipeline: colour attachment %lu pixel format %lu (vk %d): RADV features 0x%x lack 0x%x", (unsigned long)i, (unsigned long)ca.pixelFormat, f->vk, ff, nd & ~ff);
              if (err) *err = n48_err(43, [NSString stringWithFormat:@"unsupported colour attachment format %lu (RADV lacks attachment%s support)", (unsigned long)ca.pixelFormat, ca.isBlendingEnabled ? "/blend" : ""]); free(rv); free(rf); return nil; } }
        N48LOG("pipeline: colour attachment %lu pixel format %lu (vk %d)", (unsigned long)i, (unsigned long)ca.pixelFormat, f->vk);
        ads[na] = (VkAttachmentDescription){ .format = f->vk, .samples = (VkSampleCountFlagBits)_pc.samples, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        refs[na] = (VkAttachmentReference){ na, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkColorComponentFlags wm = 0; MTLColorWriteMask m = ca.writeMask;
        if (m & MTLColorWriteMaskRed) wm |= VK_COLOR_COMPONENT_R_BIT; if (m & MTLColorWriteMaskGreen) wm |= VK_COLOR_COMPONENT_G_BIT;
        if (m & MTLColorWriteMaskBlue) wm |= VK_COLOR_COMPONENT_B_BIT; if (m & MTLColorWriteMaskAlpha) wm |= VK_COLOR_COMPONENT_A_BIT;
        wm = n48if_write_mask(fb, (f->flags & N48F_INT) != 0, wm);   // bundle 19: the float magenta fallback shader must not write into an integer attachment
        if (rf && !(rf->outmask & (1u << na))) { wm = 0; N48LOG("pipeline: fragment stage does not write output %u: attachment write mask forced to 0 (contents kept)", na); }
        _cba[na] = (VkPipelineColorBlendAttachmentState){ .colorWriteMask = wm };
        if (ca.isBlendingEnabled) {   // 11e: blending from the descriptor (enable, factors, ops, write mask)
            BOOL bad = NO;
            _cba[na].blendEnable = VK_TRUE;
            _cba[na].srcColorBlendFactor = n48_bf(ca.sourceRGBBlendFactor, &bad); _cba[na].dstColorBlendFactor = n48_bf(ca.destinationRGBBlendFactor, &bad);
            _cba[na].srcAlphaBlendFactor = n48_bf(ca.sourceAlphaBlendFactor, &bad); _cba[na].dstAlphaBlendFactor = n48_bf(ca.destinationAlphaBlendFactor, &bad);
            _cba[na].colorBlendOp = n48_bo(ca.rgbBlendOperation, &bad); _cba[na].alphaBlendOp = n48_bo(ca.alphaBlendOperation, &bad);
            if (bad) { if (err) *err = n48_err(56, N48R.dualSrc ? @"blend factor/operation not supported" : @"blend factor/operation not supported (dual-source Source1* factors: the device has no dualSrcBlend)"); free(rv); free(rf); return nil; }
            N48LOG("pipeline: attachment %lu blending rgb %lu/%lu/%lu alpha %lu/%lu/%lu writeMask 0x%lx", (unsigned long)i, (unsigned long)ca.rgbBlendOperation,
                   (unsigned long)ca.sourceRGBBlendFactor, (unsigned long)ca.destinationRGBBlendFactor, (unsigned long)ca.alphaBlendOperation,
                   (unsigned long)ca.sourceAlphaBlendFactor, (unsigned long)ca.destinationAlphaBlendFactor, (unsigned long)m);
        }
        na++;
    }
    _na = na;
    // bundle 10: the depth / stencil attachment.  One Vulkan attachment: the descriptor's depth format and stencil format are the same format (a combined one) or only one of them is set.
    uint32_t nd = 0; VkAttachmentReference dref = { 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    _dpf = d.depthAttachmentPixelFormat; _spf = d.stencilAttachmentPixelFormat; _dsVk = VK_FORMAT_UNDEFINED; _dsAsp = 0;
    if (_dpf != MTLPixelFormatInvalid || _spf != MTLPixelFormatInvalid) {
        MTLPixelFormat dsp = _dpf != MTLPixelFormatInvalid ? _dpf : _spf; n48dp_fmt_t df; const char *dwhy = NULL;
        if (_dpf != MTLPixelFormatInvalid && _spf != MTLPixelFormatInvalid && _dpf != _spf) dwhy = "separate depth and stencil attachment formats are not supported (use one combined format such as Depth32Float_Stencil8)";
        else if (!n48dp_fmt((unsigned long)dsp, &df)) dwhy = df.why;
        else if (_dpf != MTLPixelFormatInvalid && !(df.aspects & N48DP_ASP_DEPTH)) dwhy = "depthAttachmentPixelFormat is a stencil-only format";
        else if (_spf != MTLPixelFormatInvalid && !(df.aspects & N48DP_ASP_STENCIL)) dwhy = "stencilAttachmentPixelFormat has no stencil aspect";
        const N48Fmt *dsf = dwhy ? NULL : n48_fmt_ds(dsp);
        if (!dwhy && !dsf) dwhy = "no Vulkan mapping";
        if (!dwhy && !(n48_fmt_feats(dsf) & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) dwhy = "the device lacks depth/stencil attachment support for this format";
        if (dwhy) { N48LOG("pipeline: depth/stencil attachment (depth pf %lu stencil pf %lu): %s", (unsigned long)_dpf, (unsigned long)_spf, dwhy);
                    if (err) *err = n48_err(44, [NSString stringWithFormat:@"unsupported depth/stencil attachment (depth pf %lu, stencil pf %lu): %s", (unsigned long)_dpf, (unsigned long)_spf, dwhy]); free(rv); free(rf); return nil; }
        _dsVk = dsf->vk; _dsAsp = df.aspects; nd = 1; dref.attachment = na;
        ads[na] = (VkAttachmentDescription){ .format = dsf->vk, .samples = (VkSampleCountFlagBits)_pc.samples,
            .loadOp = (df.aspects & N48DP_ASP_DEPTH) ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = (df.aspects & N48DP_ASP_DEPTH) ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp = (df.aspects & N48DP_ASP_STENCIL) ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = (df.aspects & N48DP_ASP_STENCIL) ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        N48LOG("pipeline: depth/stencil attachment pixel format %lu (vk %d, aspects 0x%x), %u sample(s)", (unsigned long)dsp, dsf->vk, df.aspects, _pc.samples);
    }
    // 11e-2: a fragment stage with input attachments (ColorInput, binding 192+n, InputAttachmentIndex n) gets the "fetch" render-pass shape:
    // every colour attachment is also an input attachment (same index), layouts GENERAL; the encoder switches to a compatible pass.
    for (int b = 192; rf && b < 200; b++) if (rf->bind[1][b].used && rf->bind[1][b].type == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT) { _fetch = YES; _fetchMax = (uint32_t)(b - 192); }
    if (_fetch && _fetchMax >= na) { if (err) *err = n48_err(59, [NSString stringWithFormat:@"fragment reads [[color(%u)]] but the pipeline has %u colour attachment(s)", _fetchMax, na]); free(rv); free(rf); return nil; }
    if (_fetch && _pc.samples > 1) { if (err) *err = n48_err(59, @"framebuffer fetch ([[color(n)]]) on a multisample pipeline is not supported"); free(rv); free(rf); return nil; }
    VkResult r;
    if (_fetch) {
        for (uint32_t i = 0; i < na; i++) ads[i].initialLayout = ads[i].finalLayout = VK_IMAGE_LAYOUT_GENERAL;
        _rp = n48_mk_rp(ads, na, nd, YES);
        if (!_rp) { if (err) *err = n48_err(45, @"vkCreateRenderPass (framebuffer fetch)"); free(rv); free(rf); return nil; }
    } else {
    VkSubpassDescription sp = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = na, .pColorAttachments = refs, .pDepthStencilAttachment = nd ? &dref : NULL };
    VkRenderPassCreateInfo rpc = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = na + nd, .pAttachments = ads, .subpassCount = 1, .pSubpasses = &sp };
    r = vkCreateRenderPass(N48R.dev, &rpc, NULL, &_rp);
    if (r != VK_SUCCESS) { if (err) *err = n48_err(45, [NSString stringWithFormat:@"vkCreateRenderPass = %d", r]); free(rv); free(rf); return nil; }
    }
    // Layouts: vertex = set 0, fragment = set 1 (both always exist, possibly empty) + push constants when a stage declares a block.
    NSError *le = nil;
    if (!n48_stage_dsl(rv, 0, dev, n48_tess_flags(self), mv_, &_dsl[0], &_pbV, &_npbV, _owned, &le) ||
        !n48_stage_dsl(rf, 1, dev, VK_SHADER_STAGE_FRAGMENT_BIT, mf_, &_dsl[1], &_pbF, &_npbF, _owned, &le)) {
        if (err) *err = le; free(rv); free(rf); return nil; }
    if (atomic_load_explicit(&n48gl_live, memory_order_relaxed)) objc_setAssociatedObject(self, &n48glrefl_key, @[mv_ ?: @{}, mf_ ?: @{}], OBJC_ASSOCIATION_RETAIN_NONATOMIC);   // GL processes only
    if (_gl92) {
        objc_setAssociatedObject(self, &n48glclip_key, @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        _gl92LogicOn = n48gl94_bool(d, @"isLogicOperationEnabled") && n48gl92_features.logicOp;
        _gl92Logic = n48gl92_uint(d, @"logicOperation") & 15;
        _gl92WriteOff = n48gl94_bool(d, @"isDepthStencilWriteDisabled") != 0;
        SEL coverage = NSSelectorFromString(@"sampleCoverage");
        float cv = [d respondsToSelector:coverage] ? ((float (*)(id,SEL))objc_msgSend)(d,coverage) : 1.0f;
        uint32_t mask = [d respondsToSelector:NSSelectorFromString(@"sampleMask")] ? (uint32_t)n48gl92_uint(d,@"sampleMask") : UINT32_MAX;
        _gl92Mask = n48gl92_sample_mask(_pc.samples, cv, n48gl94_bool(d,@"sampleCoverageInvert"), mask);
        _gl92AlphaOne = d.alphaToOneEnabled && n48gl92_features.alphaToOne;
        if (d.alphaToOneEnabled && !n48gl92_features.alphaToOne) N48_ONCE("GL alpha-to-one unavailable on this device");
        if (n48gl92_uint(d,@"twoSideEnabled")) N48_ONCE("GL two-sided lighting: front/back color selection requires shader lowering");
        if (!n48gl92_features.logicOp && n48gl94_bool(d, @"isLogicOperationEnabled")) N48_ONCE("GL logic operations unavailable on this device");
    }
    uint32_t pcs = 0; VkShaderStageFlags pcf = 0;
    if (rv && rv->pc_size) { pcs = rv->pc_size; pcf |= VK_SHADER_STAGE_VERTEX_BIT; }
    if (rf && rf->pc_size) { if (rf->pc_size > pcs) pcs = rf->pc_size; pcf |= VK_SHADER_STAGE_FRAGMENT_BIT; }
    if (n48_tess_flags(self) != VK_SHADER_STAGE_VERTEX_BIT && pcs) { if (err) *err=n48_err(N48T_ERROR,@"Metal 67: patch pipeline push constants unsupported"); free(rv); free(rf); return nil; }
    if (pcs > 256) { if (err) *err = n48_err(48, [NSString stringWithFormat:@"push constant block %u B > 256", pcs]); free(rv); free(rf); return nil; }
    if (!n48_is_ws()) _m59PushSize=pcs;
    VkPushConstantRange pcr = { pcf, 0, pcs };
    VkPipelineLayoutCreateInfo plc = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2, .pSetLayouts = _dsl,
        .flags = n48lol_on(N48LOL_PIPES) && N48R.pipeLibs ? VK_PIPELINE_LAYOUT_CREATE_INDEPENDENT_SETS_BIT_EXT : 0,   // The sets are bound with this layout: it must be compatible with the linked pipelines' (n48_lolpipes.inc)
        .pushConstantRangeCount = pcs ? 1 : 0, .pPushConstantRanges = &pcr };
    // Metal 52 BEGIN rpso_layout: step E. A stage that reads the heap gets it as set 2 of the layout (sets 0 and 1 stay the stages' own).
    VkDescriptorSetLayout sl3_[3] = { _dsl[0], _dsl[1], VK_NULL_HANDLE };
    if (n48_m3_heap_stage(rv, 0, dev, NULL) == 1 || n48_m3_heap_stage(rf, 1, dev, NULL) == 1) {
        if (!n48_m3_heap_limits(rv, rf, err)) { free(rv); free(rf); return nil; }
        if (!n48_m3_heap_ensure(dev)) { if (err) *err = n48_err(49, @"a stage reads textures / samplers from argument buffers but the resource heap is unavailable on this device"); free(rv); free(rf); return nil; }
        sl3_[2] = N48M3H.layout; plc.setLayoutCount = 3; plc.pSetLayouts = sl3_; _m3Heap = YES;
    }
    // Metal 52 END rpso_layout
    r = vkCreatePipelineLayout(N48R.dev, &plc, NULL, &_pl);
    if (r != VK_SUCCESS) { if (err) *err = n48_err(46, [NSString stringWithFormat:@"vkCreatePipelineLayout = %d", r]); free(rv); free(rf); return nil; }
    // Vertex input: for every SPIR-V input Location, the descriptor's attribute of that index (format, offset, bufferIndex) and its
    // buffer layout (stride, step function). A Location without a descriptor attribute reads binding 31 (stride 0, a null buffer).
    MTLVertexDescriptor *vd = d.vertexDescriptor; BOOL dummy = NO;
    // LoL black scene. At draw time the game re-creates pipelines whose vertex function has [[stage_in]] inputs
    // WITHOUT a vertex descriptor (newRenderPipelineStateWithDescriptor:error:), after creating the same vertex function with a full descriptor
    // during loading. Those inputs were fed zeros = every vertex at the origin = nothing drawn. Remember the last complete descriptor per vertex
    // function (bitcode sha) and use it when a later pipeline of the same function has none. Kill: /private/tmp/n48m-novd282 (old behaviour).
    // Key by (vertex, fragment) function pair first (LoL builds up to ~200 pipelines per vertex function during loading; "last per
    // vertex function" picked a wrong layout = tangled geometry), vertex function second; log how many distinct layouts each vertex function had.
    if (rv && rv->nva > 0 && access("/private/tmp/n48m-novd282", F_OK) != 0) {
        BOOL complete = vd != nil;
        for (int i = 0; complete && i < rv->nva; i++) { MTLVertexAttributeDescriptor *a = vd.attributes[rv->va[i].location]; if (!a || a.format == MTLVertexFormatInvalid) complete = NO; }
        BOOL none = YES;
        for (int i = 0; vd && none && i < rv->nva; i++) { MTLVertexAttributeDescriptor *a = vd.attributes[rv->va[i].location]; if (a && a.format != MTLVertexFormatInvalid) none = NO; }
        NSString *vsha = n48_fn_sha(d.vertexFunction), *fsha = d.fragmentFunction ? n48_fn_sha(d.fragmentFunction) : @"-";
        static NSMutableDictionary<NSString *, MTLVertexDescriptor *> *vd282, *vdpair283; static NSMutableDictionary<NSString *, NSMutableSet<NSString *> *> *sig283;
        static NSLock *lk282; static dispatch_once_t o282;
        dispatch_once(&o282, ^{ vd282 = [NSMutableDictionary dictionary]; vdpair283 = [NSMutableDictionary dictionary]; sig283 = [NSMutableDictionary dictionary]; lk282 = [NSLock new]; });
        NSString *(^sigOf)(MTLVertexDescriptor *) = ^NSString *(MTLVertexDescriptor *x) {
            NSMutableString *g = [NSMutableString string]; uint32_t used = 0;
            for (int i = 0; i < rv->nva; i++) { MTLVertexAttributeDescriptor *a = x.attributes[rv->va[i].location];
                [g appendFormat:@"L%u:f%lu/b%lu/o%lu ", rv->va[i].location, (unsigned long)a.format, (unsigned long)a.bufferIndex, (unsigned long)a.offset]; if (a.bufferIndex < 31) used |= 1u << a.bufferIndex; }
            for (int q = 0; q < 31; q++) if (used & (1u << q)) [g appendFormat:@"B%d:s%lu/f%lu/r%lu ", q, (unsigned long)x.layouts[q].stride, (unsigned long)x.layouts[q].stepFunction, (unsigned long)x.layouts[q].stepRate];
            return g; };
        NSString *pk = vsha && fsha ? [vsha stringByAppendingFormat:@"|%@", fsha] : nil;
        if (vsha && complete) {
            MTLVertexDescriptor *c = [vd copy]; NSString *g = sigOf(vd);
            [lk282 lock];
            if (vd282.count < 8192) vd282[vsha] = c;
            if (pk && vdpair283.count < 16384) vdpair283[pk] = c;
            NSMutableSet *ss = sig283[vsha]; if (!ss && sig283.count < 8192) { ss = [NSMutableSet set]; sig283[vsha] = ss; } if (ss.count < 64) [ss addObject:g];
            [lk282 unlock];
        } else if (vsha && none) {   // only a pipeline with NO attribute at all borrows: a partial descriptor is the application's own choice
            [lk282 lock]; MTLVertexDescriptor *b = pk ? vdpair283[pk] : nil; const char *how = "pair"; if (!b) { b = vd282[vsha]; how = "vertex"; }
            NSSet *ss = [sig283[vsha] copy]; [lk282 unlock];
            static _Atomic int told282; const int nt = atomic_fetch_add(&told282, 1);
            if (nt < 60) {
                NSMutableString *all = [NSMutableString string]; for (NSString *x in ss) [all appendFormat:@"{%@} ", x];
                N48LOG("Metal 283: %s (%d inputs) no vertex descriptor (desc vd %s %s): %s; borrowed by %s: {%s}; this vertex fn had %lu layout(s): %s",
                       d.vertexFunction.name.UTF8String ?: "?", rv->nva, vd ? "set-empty" : "nil", vd ? object_getClassName(vd) : "-", b ? "BORROW" : "nothing to borrow", b ? how : "-",
                       b ? sigOf(b).UTF8String : "", (unsigned long)ss.count, all.UTF8String);
            }
            if (b) { vd = b; _b284 = YES; }
        }
    }
    for (int i = 0; rv && i < rv->nva; i++) {
        uint32_t loc = rv->va[i].location;
        MTLVertexAttributeDescriptor *a = vd ? vd.attributes[loc] : nil;
        if (a && a.format != MTLVertexFormatInvalid) {
            VkFormat vf = n48_vkvfmt(a.format); NSUInteger bi = a.bufferIndex;
            if (n48_vk_is_float(rv->va[i].format)) {   // Integer data into a float input = Metal's conversion (SCALED)
                const VkFormat sf = n48_vk_scaled233(vf);
                if (sf != vf) { static _Atomic int told233v; if (atomic_fetch_add(&told233v, 1) < 4) N48LOG("Metal 233: vertex attribute %u: integer format %d into a float input -> scaled format %d", loc, vf, sf); vf = sf; }
            }
            if (vf == VK_FORMAT_UNDEFINED || bi >= 31 || a.offset > 2047) {
                if (err) *err = n48_err(57, [NSString stringWithFormat:@"vertex attribute %u: format %lu / bufferIndex %lu / offset %lu not supported", loc, (unsigned long)a.format, (unsigned long)bi, (unsigned long)a.offset]);
                free(rv); free(rf); return nil; }
            MTLVertexBufferLayoutDescriptor *l = vd.layouts[bi]; VkVertexInputRate rate = VK_VERTEX_INPUT_RATE_VERTEX; uint32_t stride = (uint32_t)l.stride;
            if (l.stride == (NSUInteger)-1 || l.stride > 2048 || (l.stepFunction != MTLVertexStepFunctionConstant && l.stepFunction != MTLVertexStepFunctionPerVertex && l.stepFunction != MTLVertexStepFunctionPerInstance) ||
                (l.stepFunction == MTLVertexStepFunctionPerInstance && l.stepRate != 1)) {
                if (err) { *err = n48_err(58, [NSString stringWithFormat:@"vertex buffer layout %lu: stride %lu step function %lu rate %lu not supported (dynamic stride / step rate > 1 / patch)", (unsigned long)bi,
                                             (unsigned long)l.stride, (unsigned long)l.stepFunction, (unsigned long)l.stepRate]); }
                free(rv); free(rf); return nil; }
            if (l.stepFunction == MTLVertexStepFunctionConstant) stride = 0;
            else if (l.stepFunction == MTLVertexStepFunctionPerInstance) rate = VK_VERTEX_INPUT_RATE_INSTANCE;
            uint32_t k = 0; for (; k < _nvib; k++) if (_vib[k].binding == (uint32_t)bi) break;
            if (k == _nvib) { _vib[_nvib++] = (VkVertexInputBindingDescription){ (uint32_t)bi, stride, rate }; _need[_nneed++] = (uint32_t)bi; }
            _via[_nvia++] = (VkVertexInputAttributeDescription){ loc, (uint32_t)bi, vf, (uint32_t)a.offset };
        } else {
            N48LOG("pipeline: WARN shader input location %u has no vertex-descriptor attribute: reads a zero-stride null binding", loc);
            // (diagnostic only) LoL black scene. What the descriptor really holds when a shader input has no attribute.
            if (!dummy) {
                static _Atomic int told281; const int n281 = atomic_fetch_add(&told281, 1);
                if (n281 < 40) {
                    char s281[768]; int o281 = 0;
                    o281 += snprintf(s281 + o281, sizeof s281 - o281, "vd=%s(%s) vfn=%s", vd ? "set" : "nil", vd ? object_getClassName(vd) : "-", d.vertexFunction.name.UTF8String ?: "?");
                    for (int q = 0; vd && q < 31 && o281 < (int)sizeof s281 - 64; q++) {
                        MTLVertexAttributeDescriptor *aq = vd.attributes[q];
                        if (aq && aq.format != MTLVertexFormatInvalid) o281 += snprintf(s281 + o281, sizeof s281 - o281, " a%d=f%lu/b%lu/o%lu", q, (unsigned long)aq.format, (unsigned long)aq.bufferIndex, (unsigned long)aq.offset);
                    }
                    for (int q = 0; vd && q < 31 && o281 < (int)sizeof s281 - 64; q++) {
                        MTLVertexBufferLayoutDescriptor *lq = vd.layouts[q];
                        if (lq && lq.stride) o281 += snprintf(s281 + o281, sizeof s281 - o281, " l%d=s%lu/f%lu/r%lu", q, (unsigned long)lq.stride, (unsigned long)lq.stepFunction, (unsigned long)lq.stepRate);
                    }
                    o281 += snprintf(s281 + o281, sizeof s281 - o281, " inputs:");
                    for (int q = 0; q < rv->nva && o281 < (int)sizeof s281 - 24; q++) o281 += snprintf(s281 + o281, sizeof s281 - o281, " %u/vk%d", rv->va[q].location, rv->va[q].format);
                    N48LOG("Metal 281: missing vertex attribute: %s", s281);
                }
            }
            if (!dummy) { _vib[_nvib++] = (VkVertexInputBindingDescription){ 31, 0, VK_VERTEX_INPUT_RATE_VERTEX }; _need[_nneed++] = 31; dummy = YES; }
            _via[_nvia++] = (VkVertexInputAttributeDescription){ loc, 31, rv->va[i].format, 0 };
        }
    }
    free(rv); free(rf);
    uint32_t dk0 = [self n48DSKey:NULL];   // bundle 10: 0 for a colour-only pipeline (the key below is then exactly the old one)
    if (n48lol_on(N48LOL_PIPES) && N48R.pipeLibs && !fb && !_gl92 && !_fetch && !_m3Heap && !_b284 && !pcs && !n48v_has(self) && n48_tess_flags(self) == VK_SHADER_STAGE_VERTEX_BIT && !n48_rt_has_pipeline(self)) {
        for (uint32_t i = 0; i < na; i++) _lolFmt[i] = ads[i].format;
        _lolVS = _lolPair ? ((N48LolPair *)_lolPair)->hash : n48lol_vs_hash(vsd, _vep, sizeof _vep);
    }
    [_lock lock];   // The background compile of n48Lol stores into _variants under this lock
    NSError *ve = nil; VkPipeline p0 = [self n48Build:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST cull:VK_CULL_MODE_NONE front:VK_FRONT_FACE_CLOCKWISE ds:dk0 error:&ve];
    if (!p0) { [_lock unlock]; if (err) *err = ve; return nil; }
    _variants[@((uint64_t)VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST | ((uint64_t)VK_CULL_MODE_NONE << 8) | ((uint64_t)VK_FRONT_FACE_CLOCKWISE << 16) | ((uint64_t)dk0 << 24))] = [NSValue valueWithPointer:(void *)p0];
    [_lock unlock];
    N48LOG("N48RenderPipelineState %p: pipeline %p (%u colour attachment(s), set0 %u / set1 %u bindings, %u vertex input(s), %u vertex binding(s)%s%s)", (__bridge void *)self, (void *)p0, na,
           _npbV, _npbF, _nvia, _nvib, fb ? ", FALLBACK magenta" : "", _fetch ? ", FRAMEBUFFER FETCH (input attachments)" : "");
    if (fb) {   // hot-swap: remember how to rebuild (descriptor copy: the client may reuse its own) and watch for the .spv files
        NSString *sv = n48_fn_sha(d.vertexFunction), *sf = n48_fn_sha(d.fragmentFunction);
        if (sv && sf) {
            _hsDesc = [d copy];
            n48hs_register(self, @[ sv, sf ], NO, [NSString stringWithFormat:@"%@ / %@", vname, fname], ^BOOL(id o) { return [(N48RenderPipelineState *)o n48HotRebuild]; });
        }
    }
    // Metal 51 BEGIN render_pipeline_capture: opt-in metadata only; legacy GPU creation is unchanged.
    if (n48_m4_status() == N48M4_ENABLED) n48_m4_note_render_pipeline(self, d);
    // Metal 51 END render_pipeline_capture
    if (d.maxVertexAmplificationCount > 1 && n48amp263_on() && !n48_is_ws()) objc_setAssociatedObject(self, &n48amp263_key, [d copy], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    if (_gl92 && N48DO.glDrawFast && !fb && !_m3Heap && !_fetch && n48_tess_flags(self) == VK_SHADER_STAGE_VERTEX_BIT &&
        (!_npbV || !_pbV[0].embedded_head) && (!_npbF || !_pbF[0].embedded_head)) {
        _glDrawInfo = (N48GLDrawInfo){ .layout = _pl, .dsl = {_dsl[0], _dsl[1]}, .pb = {_pbV, _pbF},
            .n = {_npbV, _npbF}, .sample = {-1, -1}, .need = _need, .nneed = _nneed,
            .hasDS = _dsVk != VK_FORMAT_UNDEFINED, .hasDepth = _dpf != MTLPixelFormatInvalid };
        if (N48DO.glPacked && !_b284 && !_noRaster && _nvib >= 2 && _nvib <= N48_GL_SLOTS && _nvib == _nneed) {
            uint32_t stride = _vib[0].stride;
            for (unsigned i = 0; i < _nvib; i++)
                if (_need[i] >= 31 || _vib[i].inputRate != VK_VERTEX_INPUT_RATE_VERTEX || _vib[i].stride != stride) stride = 0;
            _glDrawInfo.packStride = stride;
            if (stride) _glDrawInfo.packed = &_glPacked;
        }
        for (unsigned s = 0; s < 2; ++s) {
            for (uint32_t i = 0; i < _glDrawInfo.n[s]; ++i) {
                const N48PB *p = &_glDrawInfo.pb[s][i];
                if (p->type != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && p->type != VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) continue;
                if (p->type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE || p->count != 1 || p->embedded.kind ||
                    p->binding < 32 || p->binding >= 160 || _glDrawInfo.sample[s] != -1) {
                    _glDrawInfo.sample[s] = -2; break;
                }
                _glDrawInfo.sample[s] = (int)p->binding - 32;
            }
            N48GLStagePlan *plan = &_glDrawInfo.stage[s];
            if (!N48DO.glStage || _glDrawInfo.sample[s] == -2) continue;
            plan->enabled = YES;
            plan->sampler = -1;
            for (uint32_t i = 0; i < _glDrawInfo.n[s]; i++) {
                const N48PB *p = &_glDrawInfo.pb[s][i];
                if (p->count != 1 || p->embedded.kind) { plan->enabled = NO; break; }
                if (p->type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) continue;
                if (p->type == VK_DESCRIPTOR_TYPE_SAMPLER && plan->sampler < 0 && p->binding >= 160 && p->binding < 176) {
                    plan->sampler = (int)p->binding - 160;
                    continue;
                }
                BOOL dyn = p->type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
                if (plan->count == N48_GL_SLOTS || p->binding >= 31 ||
                    (!dyn && p->type != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && p->type != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)) {
                    plan->enabled = NO; break;
                }
                plan->slots[plan->count] = p->binding;
                if (dyn) {
                    plan->dynamic |= 1u << plan->count;
                    plan->ranges[plan->count] = p->dynamicRange;
                }
                plan->count++;
            }
        }
    }
    return self;
}
- (uint32_t)n48DSKey:(const void *)dsinfo {
    N48DSInfo di = dsinfo ? *(const N48DSInfo *)dsinfo : n48_dsinfo_default();
    return n48ds_key(_dpf != MTLPixelFormatInvalid, _spf != MTLPixelFormatInvalid, di.cmp, di.write, &di.f, &di.b);
}
- (BOOL)n48GL92 { return _gl92; }
- (const N48PsoInfo *)n48Info {   // Everything read here is set before the application gets the pipeline
    if (atomic_load_explicit(&_info.ready, memory_order_acquire)) return &_info;
    @synchronized (self) {
        if (!atomic_load_explicit(&_info.ready, memory_order_relaxed)) {
            _info.pb[0] = _pbV; _info.pb[1] = _pbF; _info.n[0] = _npbV; _info.n[1] = _npbF; _info.need = _need; _info.nneed = _nneed;
            _info.hasDS = _dsVk != VK_FORMAT_UNDEFINED; _info.hasDepth = _dpf != MTLPixelFormatInvalid; _info.dsVk = _dsVk; _info.samples = _pc.samples;
            _info.layout = _pl; _info.dsl[0] = _dsl[0]; _info.dsl[1] = _dsl[1];
            for (int i = 0; i < 2; i++) _info.stage[i] = atomic_fetch_add(&n48_uid_ctr, 1) + 1;
            _info.hasStencil = _spf != MTLPixelFormatInvalid;
            for (int s = 0; s < 2; s++) {
                n48sd_use *u = &_info.use[s]; n48sd_use_begin(u);
                for (uint32_t i = 0; i < _info.n[s] && u->simple; i++) {
                    const N48PB *p = &_info.pb[s][i]; if (p->embedded.kind || p->dynamicRange) { u->simple = 0; break; }
                    switch (p->type) {
                    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: if (p->moving) n48sd_use_move(u, p->binding, p->count, p->tail); else u->simple = 0; break;
                    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER: case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: n48sd_use_buf(u, p->binding, p->count, 0); break;
                    case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE: if (p->binding >= 32) n48sd_use_tex(u, p->binding - 32, p->count); else u->simple = 0; break;
                    case VK_DESCRIPTOR_TYPE_SAMPLER: if (p->binding >= 160) n48sd_use_smp(u, p->binding - 160, p->count); else u->simple = 0; break;
                    default: u->simple = 0;
                    }
                }
            }
            _info.bytes = [self n48DrawBytes];
            _info.plain = !_gl92 && !_fallback && !_fetch && !_m3Heap && !_b284 && !(_npbV && _pbV[0].embedded_head) && !(_npbF && _pbF[0].embedded_head) &&
                n48_mesh_draw_allowed(nil, self) && n48_tess_flags(self) == VK_SHADER_STAGE_VERTEX_BIT && !n48_rt_has_pipeline(self);
            atomic_store_explicit(&_info.ready, 1, memory_order_release);
        }
    }
    return &_info;
}
- (const N48GLDrawInfo *)n48GLDrawInfo { return _glDrawInfo.layout ? &_glDrawInfo : NULL; }
- (BOOL)n48HasDS { return _dsVk != VK_FORMAT_UNDEFINED; }
- (BOOL)n48HasDepth { return _dpf != MTLPixelFormatInvalid; }
- (BOOL)n48HasStencil { return _spf != MTLPixelFormatInvalid; }
- (VkFormat)n48DSVk { return _dsVk; }
- (unsigned)n48SampleCount { return _pc.samples; }
- (BOOL)n48NoRaster { return _noRaster; }
- (VkPipeline)n48Build:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front ds:(uint32_t)dk error:(NSError **)err {
    return [self n48Build:topo cull:cull front:front ds:dk rp:VK_NULL_HANDLE samples:_pc.samples na:_na nd:(_pc.hasDS ? 1u : 0u) packed:NULL error:err];
}
- (VkPipeline)n48Build:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front ds:(uint32_t)dk rp:(VkRenderPass)rp samples:(unsigned)samples na:(uint32_t)pna nd:(uint32_t)pnd packed:(const uint32_t *)delta error:(NSError **)err {
    VkPipelineShaderStageCreateInfo st[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = _vs, .pName = _vep },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = _fs, .pName = _fep } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = _nvib, .pVertexBindingDescriptions = _vib, .vertexAttributeDescriptionCount = _nvia, .pVertexAttributeDescriptions = _via };
    // Same fetch address: (binding base + stride * vertex + attribute offset).
    // Move only the relative binding displacement into the attribute offset.
    VkVertexInputAttributeDescription attributes[32];
    if (delta) {
        for (uint32_t i = 0; i < _nvia; i++) {
            uint32_t j = 0;
            while (j < _nneed && _need[j] != _via[i].binding) j++;
            if (j == _nneed) return VK_NULL_HANDLE;
            attributes[i] = _via[i];
            attributes[i].binding = _need[0];
            attributes[i].offset += delta[j];
            if (attributes[i].offset >= _glDrawInfo.packStride || attributes[i].offset > N48R.lim.maxVertexInputAttributeOffset)
                return VK_NULL_HANDLE;
        }
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexAttributeDescriptions = attributes;
    }
    BOOL strip = topo == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP || topo == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;   // Metal restarts indexed strips at the max index value
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = topo, .primitiveRestartEnable = strip };
    VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
    VkPipelineViewportDepthClipControlCreateInfoEXT glClip = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT, .negativeOneToOne = VK_TRUE };
    if (n48gl_clipctl && atomic_load_explicit(&n48gl_live, memory_order_relaxed) && objc_getAssociatedObject(self, &n48glclip_key)) vps.pNext = &glClip;   // A GL pipeline (z in [-w, w])
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = cull, .frontFace = front, .lineWidth = 1.0f, .depthBiasEnable = _pc.depthBias ? VK_TRUE : VK_FALSE };   // bundle 10: the bias VALUES are dynamic (setDepthBias:), on for depth pipelines only
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = (VkSampleCountFlagBits)_pc.samples, .alphaToCoverageEnable = _pc.alphaToCoverage ? VK_TRUE : VK_FALSE };
    VkSampleLocationEXT spl[16]; VkPipelineSampleLocationsStateCreateInfoEXT spi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT };
    if (n48sp_buildn && n48sp_buildn == _pc.samples && n48sp_buildn <= 8) {   // The pass's programmable sample positions, static in this variant
        for (uint32_t i = 0; i < n48sp_buildn; i++) { spl[i].x = (float)((n48sp_build >> (8 * i)) & 15u) / 16.0f; spl[i].y = (float)((n48sp_build >> (8 * i + 4)) & 15u) / 16.0f; }
        spi.sampleLocationsEnable = VK_TRUE;
        spi.sampleLocationsInfo = (VkSampleLocationsInfoEXT){ .sType = VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT, .sampleLocationsPerPixel = (VkSampleCountFlagBits)n48sp_buildn,
            .sampleLocationGridSize = { 1, 1 }, .sampleLocationsCount = n48sp_buildn, .pSampleLocations = spl };
        spi.pNext = ms.pNext; ms.pNext = &spi;
    }
    n48ds_vk_t dv; n48ds_decode(dk, &dv);
    VkPipelineDepthStencilStateCreateInfo dss = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = dv.depthTest ? VK_TRUE : VK_FALSE, .depthWriteEnable = dv.depthWrite ? VK_TRUE : VK_FALSE, .depthCompareOp = (VkCompareOp)dv.depthCompareOp, .stencilTestEnable = dv.stencilTest ? VK_TRUE : VK_FALSE,
        .front = { (VkStencilOp)dv.front.failOp, (VkStencilOp)dv.front.passOp, (VkStencilOp)dv.front.depthFailOp, (VkCompareOp)dv.front.compareOp, 0, 0, 0 },
        .back = { (VkStencilOp)dv.back.failOp, (VkStencilOp)dv.back.passOp, (VkStencilOp)dv.back.depthFailOp, (VkCompareOp)dv.back.compareOp, 0, 0, 0 } };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = _na, .pAttachments = _cba };
    VkDynamicState dyn[9]; for (unsigned i = 0; i < _pc.ndyn && i < 8; i++) dyn[i] = (VkDynamicState)_pc.dyn[i];   // bundle 10: viewport, scissor, blend constants (+ stencil masks / reference and depth bias for a depth/stencil pipeline)
    VkPipelineDynamicStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = _pc.ndyn, .pDynamicStates = dyn };
    #include "n48_gl92_pipeline.inc"
    if (!_gl92 && (cull & ~3u)) {   // A plain Metal pipeline drawn with fill mode Lines and / or depth clip mode Clamp (the encoder's _m145Raster)
        rs.cullMode = cull & 3; rs.polygonMode = (VkPolygonMode)n48gl92_polygon(cull); rs.depthClampEnable = (cull & N48GL_CLAMP) != 0;
    }
    VkGraphicsPipelineCreateInfo gpc = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = st, .pVertexInputState = &vi,
        .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms, .pDepthStencilState = _pc.hasDS ? &dss : NULL, .pColorBlendState = &cb,
        .pDynamicState = &ds, .layout = _pl, .renderPass = _rp };
    VkPipelineColorBlendAttachmentState zcba[8] = { { 0 } };
    if (_noRaster) {   // Metal rasterizationEnabled == NO: discard primitives before rasterization, build compatible with the active pass
        rs.rasterizerDiscardEnable = VK_TRUE;
        gpc.stageCount = 1;
        if (samples) ms.rasterizationSamples = (VkSampleCountFlagBits)samples;
        if (rp) { cb.attachmentCount = pna; cb.pAttachments = zcba; gpc.pDepthStencilState = pnd ? &dss : NULL; gpc.renderPass = rp; }
    }
    VkPipelineShaderStageCreateInfo ts[4]; VkPipelineTessellationStateCreateInfo tess;
    if (n48_tess_graphics(self,&gpc,ts,&tess)) ia.topology=VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
    if (_noRaster && gpc.stageCount > 1 && gpc.pStages[gpc.stageCount - 1].stage == VK_SHADER_STAGE_FRAGMENT_BIT) gpc.stageCount--;
    if (_lolVS && n48lol_mode != 1 && !delta && !rp && !_noRaster && gpc.stageCount == 2 && !gpc.pNext && !ms.pNext && !vps.pNext && !rs.pNext && !gpc.flags) {
        VkPipeline q = [self n48Lol:&gpc topo:topo cull:cull front:front ds:dk]; if (q) return q;
    }
    if (n48lol_mode == 2) return VK_NULL_HANDLE;   // Only the vertex library was wanted
    VkPipeline p = VK_NULL_HANDLE; uint64_t t_ = n48_now(); VkResult r = vkCreateGraphicsPipelines(N48R.dev, N48R.pc, 1, &gpc, NULL, &p); n48t_add(&T1.gfx, n48_now() - t_); atomic_fetch_add(&n48_pipes_new, 1);
    if (r != VK_SUCCESS) { if (err) *err = n48_err(47, [NSString stringWithFormat:@"vkCreateGraphicsPipelines = %d", r]); return VK_NULL_HANDLE; }
    return p;
}
// n48_lolpipes.inc. NULL = compile here as before.
- (NSData *)n48LolKey:(const VkGraphicsPipelineCreateInfo *)g topo:(VkPrimitiveTopology)topo {   // Everything the vertex library is made from; nil = it can not be
    NSMutableData *k = [_lolVS mutableCopy];
#define PUT(x) [k appendBytes:&(x) length:sizeof(x)]
    for (uint32_t i = 0; i < _npbV; i++) { const uint32_t w[4] = { _pbV[i].binding, (uint32_t)_pbV[i].type, _pbV[i].count, _pbV[i].moving ? 1u : 0u }; PUT(w); if (_pbV[i].stat || _pbV[i].embedded.kind) return nil; }
    PUT(_npbV); PUT(_nvib); [k appendBytes:_vib length:_nvib * sizeof _vib[0]]; PUT(_nvia); [k appendBytes:_via length:_nvia * sizeof _via[0]];
    const VkPipelineRasterizationStateCreateInfo *rs = g->pRasterizationState; const uint32_t w[8] = { (uint32_t)topo, g->pInputAssemblyState->primitiveRestartEnable, (uint32_t)rs->polygonMode, (uint32_t)rs->cullMode, (uint32_t)rs->frontFace, rs->depthClampEnable, rs->depthBiasEnable, _pc.samples }; PUT(w);
    const uint32_t nd = g->pDynamicState->dynamicStateCount; PUT(nd); [k appendBytes:g->pDynamicState->pDynamicStates length:nd * sizeof(VkDynamicState)];
    PUT(_na); [k appendBytes:_lolFmt length:_na * sizeof _lolFmt[0]]; PUT(_dsVk);
#undef PUT
    return k;
}
- (VkPipeline)n48Lol:(const VkGraphicsPipelineCreateInfo *)g topo:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front ds:(uint32_t)dk {
    if (n48lol_mode == 2) { BOOL had = NO; NSData *w = [self n48LolKey:g topo:topo]; if (w) (void)n48lol_vertex(g, w, _dsl[0], &had); return VK_NULL_HANDLE; }
    VkGraphicsPipelineCreateInfo c = *g; c.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT_EXT;
    VkPipeline p = VK_NULL_HANDLE; const uint64_t t0 = n48_now(); const VkResult r = vkCreateGraphicsPipelines(N48R.dev, N48R.pc, 1, &c, NULL, &p);
    if (r == VK_SUCCESS && p) {
        NSData *w = [self n48LolKey:g topo:topo];
        if (w && n48lol_claim(w)) n48lol_later(^{ n48lol_mode = 2; (void)[self n48Build:topo cull:cull front:front ds:dk error:NULL]; n48lol_mode = 0; });
        n48t_add(&T1.gfx, n48_now() - t0); return p;
    }
    if (r != VK_PIPELINE_COMPILE_REQUIRED_EXT) return VK_NULL_HANDLE;
    NSData *k = [self n48LolKey:g topo:topo]; if (!k) return VK_NULL_HANDLE;
    BOOL known = NO; p = n48lol_link(g, k, _dsl[0], _dsl[1], &known);
    if (!p) { N48_ONCE("League of Legends: a linked pipeline could not be made; compiled as before"); return VK_NULL_HANDLE; }
    n48t_add(&T1.gfx, n48_now() - t0);
    static _Atomic uint64_t nLinked, nKnown, nFull; const uint64_t n = atomic_fetch_add(&nLinked, 1) + 1; if (known) atomic_fetch_add(&nKnown, 1);
    N48LOG("League of Legends: #%llu linked in %.2f ms (vertex stage %s; %llu of %llu known)", (unsigned long long)n, (double)(n48_now() - t0) / 1e6, known ? "known" : "compiled now", (unsigned long long)atomic_load(&nKnown), (unsigned long long)n);
    n48lol_later(^{
        n48lol_mode = 1; const uint64_t t1 = n48_now(); NSError *e = nil; VkPipeline full = [self n48Build:topo cull:cull front:front ds:dk error:&e]; n48lol_mode = 0;
        if (!full) { N48LOG("League of Legends: background compile failed: %s (the linked pipeline stays)", e.localizedDescription.UTF8String); return; }
        NSNumber *vk = @((uint64_t)topo | ((uint64_t)cull << 8) | ((uint64_t)front << 16) | ((uint64_t)dk << 24));
        [self->_lock lock];   // Held by whoever asked for the linked pipeline until it is in _variants
        if (!self->_lolOld) self->_lolOld = [NSMutableArray array];
        NSValue *old = self->_variants[vk]; if (old) [self->_lolOld addObject:old];
        self->_variants[vk] = [NSValue valueWithPointer:(void *)full];
        [self->_lock unlock];
        const uint64_t m = atomic_fetch_add(&nFull, 1) + 1; if (m <= 4 || m % 50 == 0) N48LOG("League of Legends: #%llu full pipeline ready behind the frame (%.2f ms)", (unsigned long long)m, (double)(n48_now() - t1) / 1e6);
    });
    return p;
}
- (VkPipeline)pipelineForTopology:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front { return [self pipelineForTopology:topo cull:cull front:front ds:[self n48DSKey:NULL]]; }
// A variant for a pass with programmable sample positions (sp = 8 bits per sample: x low nibble, y high nibble, in 1/16 pixel).
- (VkPipeline)pipelineForTopology:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front ds:(uint32_t)dk sp:(uint64_t)sp n:(uint32_t)n {
    if (!n) return [self pipelineForTopology:topo cull:cull front:front ds:dk];
    NSArray *k = @[ @((uint64_t)topo | ((uint64_t)cull << 8) | ((uint64_t)front << 16) | ((uint64_t)dk << 24)), @(sp), @(n) ];
    [_lock lock];
    NSValue *v = _variants[k];
    if (!v) {
        NSError *e = nil; n48sp_build = sp; n48sp_buildn = n;
        VkPipeline p = [self n48Build:topo cull:cull front:front ds:dk error:&e];
        n48sp_build = 0; n48sp_buildn = 0;
        if (!p) N48LOG("Metal 257: pipeline variant with %u sample positions failed: %s", n, e.localizedDescription.UTF8String);
        else { v = [NSValue valueWithPointer:(void *)p]; _variants[k] = v; N48LOG("Metal 257: pipeline variant topology %d with %u programmable sample positions 0x%016llx", topo, n, (unsigned long long)sp); }
    }
    [_lock unlock];
    return v ? (VkPipeline)v.pointerValue : VK_NULL_HANDLE;
}
- (VkPipeline)n48NoRasterPipeline:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front rp:(VkRenderPass)rp ads:(const VkAttachmentDescription *)ads na:(uint32_t)pna nd:(uint32_t)pnd samples:(unsigned)samples sp:(uint64_t)sp n:(uint32_t)spn {
    struct { uint32_t tag, topo, cull, front, pna, pnd, samples, spn; int32_t fmts[9]; uint32_t pad; uint64_t sp; } key = { 0x4e524153u, (uint32_t)topo, (uint32_t)cull, (uint32_t)front, pna, pnd, samples, spn, { 0 }, 0, sp };
    const uint32_t tot = pna + pnd <= 9u ? pna + pnd : 9u;
    for (uint32_t i = 0; ads && i < tot; i++) key.fmts[i] = (int32_t)ads[i].format;
    NSData *kd = [NSData dataWithBytes:&key length:sizeof key];
    [_lock lock];
    NSValue *v = _variants[kd];
    if (!v) {
        NSError *e = nil; n48sp_build = spn ? sp : 0; n48sp_buildn = spn;
        VkPipeline p = [self n48Build:topo cull:cull front:front ds:0 rp:rp samples:samples na:pna nd:pnd packed:NULL error:&e];
        n48sp_build = 0; n48sp_buildn = 0;
        if (!p) N48LOG("no-raster pipeline variant (topology %d samples %u na %u nd %u) failed: %s", topo, samples, pna, pnd, e.localizedDescription.UTF8String);
        else { v = [NSValue valueWithPointer:(void *)p]; _variants[kd] = v; N48LOG("no-raster pipeline variant (topology %d samples %u na %u nd %u) created", topo, samples, pna, pnd); }
    }
    [_lock unlock];
    return v ? (VkPipeline)v.pointerValue : VK_NULL_HANDLE;
}
// Bound the extra compilation and storage even for programs changing offsets
// on every draw. All other shapes and pipeline variants keep the ordinary PSO.
- (void)n48Pack:(const uint32_t *)delta original:(VkPipeline)pipe topo:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front ds:(uint32_t)dk {
    [_lock lock];
    if (!atomic_load_explicit(&_glPacked.ready, memory_order_relaxed)) {
        _glPacked.original = pipe;
        memcpy(_glPacked.delta, delta, _nneed * sizeof *delta);
        _glPacked.pipeline = [self n48Build:topo cull:cull front:front ds:dk rp:VK_NULL_HANDLE samples:_pc.samples
                                        na:_na nd:(_pc.hasDS ? 1u : 0u) packed:delta error:NULL];
        atomic_store_explicit(&_glPacked.ready, 1, memory_order_release);
    }
    [_lock unlock];
}
- (VkPipeline)pipelineForTopology:(VkPrimitiveTopology)topo cull:(VkCullModeFlags)cull front:(VkFrontFace)front ds:(uint32_t)dk {
    const uint64_t key = (uint64_t)topo | ((uint64_t)cull << 8) | ((uint64_t)front << 16) | ((uint64_t)dk << 24);
    const BOOL lean = !_lolVS && (n48fx_on & N48FX_LEAN);   // a linked pipeline of n48_lolpipes.inc is replaced later
    if (lean) for (int i = 0; i < 8; i++) { VkPipeline p = atomic_load_explicit(&_vc[i].p, memory_order_acquire); if (!p) break; if (_vc[i].key == key) return p; }
    NSNumber *k = @(key);
    [_lock lock];
    NSValue *v = _variants[k];
    if (!v) {
        NSError *e = nil; VkPipeline p = [self n48Build:topo cull:cull front:front ds:dk error:&e];
        if (!p) N48LOG("pipeline variant (topology %d cull %d front %d) failed: %s", topo, cull, front, e.localizedDescription.UTF8String);
        else { v = [NSValue valueWithPointer:(void *)p]; _variants[k] = v; N48LOG("pipeline variant topology %d cull %d front %d created", topo, cull, front); }
    }
    if (lean && v) for (int i = 0; i < 8; i++) {
        if (!atomic_load_explicit(&_vc[i].p, memory_order_relaxed)) { _vc[i].key = key; atomic_store_explicit(&_vc[i].p, (VkPipeline)v.pointerValue, memory_order_release); break; }
        if (_vc[i].key == key) break;
    }
    [_lock unlock];
    return v ? (VkPipeline)v.pointerValue : VK_NULL_HANDLE;
}
- (void)dealloc {
    if (!n48_is_ws()) {   // (n48_psodiag.h) who releases render pipelines
        static _Atomic uint64_t d193; const uint64_t k = atomic_fetch_add(&d193, 1);
        if (n48pd_take(k, 48, 256)) { char f[820]; n48pd_frames(f, sizeof f, 1, 7);
            N48LOG("Metal 193 PSO-DIAG dealloc #%llu N48RenderPipelineState %p label '%s'; callers: %s", (unsigned long long)k, (__bridge void *)self, _lbl ? _lbl.UTF8String : "", f); }
    }
    if (N48R.ok) {
        if (_glPacked.pipeline) vkDestroyPipeline(N48R.dev, _glPacked.pipeline, NULL);
        for (NSValue *v in _variants.allValues) vkDestroyPipeline(N48R.dev, (VkPipeline)v.pointerValue, NULL);
        for (NSValue *v in _lolOld) vkDestroyPipeline(N48R.dev, (VkPipeline)v.pointerValue, NULL);
        if (_pl) vkDestroyPipelineLayout(N48R.dev, _pl, NULL);
        for (int i = 0; i < 2; i++) if (_dsl[i]) vkDestroyDescriptorSetLayout(N48R.dev, _dsl[i], NULL);
        for (NSValue *v in _owned) vkDestroySampler(N48R.dev, (VkSampler)v.pointerValue, NULL);
        if (_rp) vkDestroyRenderPass(N48R.dev, _rp, NULL);
        if (_vs && !_lolPair) vkDestroyShaderModule(N48R.dev, _vs, NULL);
        if (_fs && !_lolPair) vkDestroyShaderModule(N48R.dev, _fs, NULL);
    }
    free(_pbV); free(_pbF);
    uintptr_t rp = n48hs_load(&_realp); if (rp) CFRelease((CFTypeRef)rp);   // the published real object
}
- (NSString *)n48DlBlend {
    NSMutableString *s = [NSMutableString string];
    for (uint32_t i = 0; i < _na && i < 8; i++) if (_cba[i].blendEnable) [s appendFormat:@"B%u:%u,%u,%u/%u,%u,%u:%x ", i, _cba[i].srcColorBlendFactor, _cba[i].dstColorBlendFactor, _cba[i].colorBlendOp, _cba[i].srcAlphaBlendFactor, _cba[i].dstAlphaBlendFactor, _cba[i].alphaBlendOp, _cba[i].colorWriteMask];
        else [s appendFormat:@"B%u:-:%x ", i, _cba[i].colorWriteMask];
    return s;
}
- (const char *)n48fdFrag { return _fnm; }   // Metal 148 (frame dump); Metal 149: the Metal function's name (the SPIR-V entry point is always "main")
N48_DNR(N48RenderPipelineState)
- (VkPipeline)vkPipeline { return [self pipelineForTopology:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST cull:VK_CULL_MODE_NONE front:VK_FRONT_FACE_CLOCKWISE]; }
- (VkPipelineLayout)layout { return _pl; }
- (VkDescriptorSetLayout)dsl:(int)i { return _dsl[i]; }
- (BOOL)fetch { return _fetch; } - (uint32_t)fetchMax { return _fetchMax; }
- (BOOL)n48Amp263Fallback { return _fallback; }
- (const N48PB *)pbV { return _pbV; } - (uint32_t)npbV { return _npbV; } - (const N48PB *)pbF { return _pbF; } - (uint32_t)npbF { return _npbF; }
// Metal 52 BEGIN rpso_impl: step E
- (BOOL)n48Heap { return _m3Heap; }
// Metal 52 END rpso_impl
// What RADV uploads for a draw at most: a descriptor for every dynamic buffer of the layout and one for every vertex attribute, and the push constants (n48_cbroom.h)
- (uint32_t)n48DrawBytes {
    uint32_t v = atomic_load_explicit(&_drawBytes, memory_order_relaxed); if (v) return v;
    uint32_t dyn = 0; for (uint32_t i = 0; i < _npbV; i++) if (_pbV[i].type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC || _pbV[i].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) dyn += _pbV[i].count;
    for (uint32_t i = 0; i < _npbF; i++) if (_pbF[i].type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC || _pbF[i].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) dyn += _pbF[i].count;
    v = n48cr_upload(16u * dyn) + n48cr_upload(16u * MAX(_nvia, _nvib)) + n48cr_upload(_m59PushSize) + N48CR_DRAWBYTES; atomic_store_explicit(&_drawBytes, v, memory_order_relaxed); return v;
}
- (const uint32_t *)needBindings { return _need; } - (uint32_t)nNeed { return _nneed; } - (BOOL)n48Borrowed284 { return _b284; }
- (id)device { return _dev; }
- (NSString *)label { return _lbl; }
- (void)setLabel:(NSString *)l { _lbl = [l copy]; }
- (NSUInteger)maxTotalThreadsPerThreadgroup { return 0; }
- (NSUInteger)threadgroupSizeMatchesTileSize { return 0; }
- (NSUInteger)imageblockSampleLength { return 0; }
- (BOOL)supportIndirectCommandBuffers { return n48m77_icb_pipeline(1,_fallback); }
@end
id n48eb_object(const N48StageState *st, const N48PB *p, uint32_t element) {
    return st->embedded[@(p->binding)][element];
}

// Fallbacks for slots a shader reads but the client never bound. Metal reads zeros / a black texel there; a garbage descriptor could
// fault the GPU, so a zero-filled buffer, a 1x1 texel and a default sampler stand in (each use is logged as a WARN).
N48Buffer *n48_dummy_buffer(id dev) {
    static N48Buffer *b;
    @synchronized ([Navi48Device class]) {
        if (!b) { NSError *e = nil; b = [[N48Buffer alloc] initWithDevice:dev length:65536 options:MTLResourceStorageModeShared error:&e];
                  if (b) memset([b contents], 0, 65536); else N48LOG("dummy buffer failed: %s", e.localizedDescription.UTF8String); }
    }
    return b;
}
// 16 MiB of zeros for a borrowed vertex layout whose buffer the application did not bind (strided reads stay in range for
// up to 1M vertices at 16 bytes).
N48Buffer *n48_zero284(id dev) {
    static N48Buffer *b; static dispatch_once_t o;
    dispatch_once(&o, ^{ b = (N48Buffer *)[dev newBufferWithLength:16u << 20 options:MTLResourceStorageModeShared]; if (b) memset([b contents], 0, 16u << 20); else N48LOG("Metal 284: zero buffer failed"); });
    return b;
}
N48Texture *n48_dummy_texture(id dev) {
    static N48Texture *t;
    @synchronized ([Navi48Device class]) {
        if (!t) {
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead; td.storageMode = MTLStorageModeShared;
            NSError *e = nil; t = [[N48Texture alloc] initWithDevice:dev descriptor:td error:&e];
            if (t) { uint32_t z = 0; [t replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&z bytesPerRow:4]; }
            else N48LOG("dummy texture failed: %s", e.localizedDescription.UTF8String);
        }
    }
    return t;
}
N48SamplerState *n48_dummy_sampler(id dev) {
    static N48SamplerState *s;
    @synchronized ([Navi48Device class]) {
        if (!s) { NSError *e = nil; s = [[N48SamplerState alloc] initWithDevice:dev descriptor:[MTLSamplerDescriptor new] error:&e];
                  if (!s) N48LOG("dummy sampler failed: %s", e.localizedDescription.UTF8String); }
    }
    return s;
}
// Metal 52 BEGIN heap_impl: M58 adds a third array when supported. Every slot has a descriptor.
// Dummy storage writes are NOT guaranteed discarded, nor is the dummy compatible with arbitrary shader image shapes/types.
// Accessing an unsuitable, null or stale storage handle is invalid application usage.
// Update-after-bind: a slot may be written while command buffers that bound the set are pending.
BOOL n48_m3_heap_ensure(id dev) {
    pthread_mutex_lock(&N48M3H.mu);
    if (N48M3H.state == 0) {
        N48M3H.state = -1;
        const struct n48m3_features *e = &N48R.m3.enable;
        static N48Texture *dt; static N48SamplerState *ds;   // kept for the life of the process: every unused slot points at them
        dt = n48_dummy_texture(dev); ds = n48_dummy_sampler(dev);
        if (n48_m3_status() != N48M3_ENABLED || !N48R.m3.bindless || !e->descriptorBindingSampledImageUpdateAfterBind || !dt || !ds || ![dt vkView] || ![ds vkSampler]) {
            N48LOG("Metal 3 heap: unavailable (switch %d, bindless %u, update-after-bind %u, dummies %d/%d)", n48_m3_status() == N48M3_ENABLED, N48R.m3.bindless,
                   e->descriptorBindingSampledImageUpdateAfterBind, dt != nil, ds != nil);
        } else {
            const VkPhysicalDeviceDescriptorIndexingProperties *lim = &N48R.m3Limits;
            N48M3H.storageReason = n48m3h_storage_reason(e->shaderStorageImageArrayNonUniformIndexing, e->descriptorBindingStorageImageUpdateAfterBind,
                N48R.m3ReadFormatless, N48R.m3WriteFormatless, N48R.m3VertexStores, N48R.m3FragmentStores, n48_m3_format_properties != NULL,
                lim->maxPerStageDescriptorUpdateAfterBindStorageImages, lim->maxDescriptorSetUpdateAfterBindStorageImages,
                lim->maxPerStageUpdateAfterBindResources, lim->maxUpdateAfterBindDescriptorsInAllPools);
            static N48Texture *dw;
            if (!N48M3H.storageReason) {
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 height:1 mipmapped:NO];
                d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
                dw = [[N48Texture alloc] initWithDevice:dev descriptor:d error:NULL];
                VkImageView v = [dw n48M3StorageView];
                if (!v || !vkCmdClearColorImage || !n48_oneshot(NULL, ^(VkCommandBuffer cmd) {
                    n48_tex_to(cmd, dw, VK_IMAGE_LAYOUT_GENERAL);
                    const VkClearColorValue zero = { .uint32 = {0, 0, 0, 0} };
                    const VkImageSubresourceRange rg = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                    vkCmdClearColorImage(cmd, [dw vkImage], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &rg);
                    VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT };
                    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
                })) N48M3H.storageReason = "heap binding 2 storage dummy could not be created/initialized";
                else N48M3H.dummyStorageView = v;
            }
            // Metal 295: heap binding 3, uniform texel buffers (MoltenVK's texel buffer views stored in argument buffers; Minecraft's terrain).
            // Its empty slots hold a 1-texel zero buffer view, as binding 0's hold the dummy texture.
            static id<MTLBuffer> dtb; static N48Texture *dtt;
            if (!e->descriptorBindingUniformTexelBufferUpdateAfterBind || !e->shaderUniformTexelBufferArrayNonUniformIndexing)
                N48M3H.texelReason = "heap binding 3 needs uniform-texel-buffer update-after-bind and non-uniform indexing";
            else if (lim->maxPerStageUpdateAfterBindResources < 3u * N48M3H_TEX_SLOTS + N48M3H_SMP_SLOTS || lim->maxUpdateAfterBindDescriptorsInAllPools < 3u * N48M3H_TEX_SLOTS + N48M3H_SMP_SLOTS)
                N48M3H.texelReason = "heap binding 3 exceeds update-after-bind descriptor limits";
            else {
                dtb = [dev newBufferWithLength:256 options:MTLResourceStorageModeShared];
                if (dtb.contents) memset(dtb.contents, 0, 256);
                MTLTextureDescriptor *td = [MTLTextureDescriptor textureBufferDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 resourceOptions:MTLResourceStorageModeShared usage:MTLTextureUsageShaderRead];
                id t = dtb ? [dtb newTextureWithDescriptor:td offset:0 bytesPerRow:256] : nil;
                dtt = [t isKindOfClass:[N48Texture class]] ? t : nil;
                if (!dtt || ![dtt n48GLBufferView]) N48M3H.texelReason = "heap binding 3 dummy texel buffer view could not be created";
                else N48M3H.dummyTexelView = [dtt n48GLBufferView];
            }
            // A failed allocation with more bindings must not take away the existing sampled/sampler heap: try (storage, texel), then fewer.
            const int tries[3][2] = { { !N48M3H.storageReason, !N48M3H.texelReason }, { !N48M3H.storageReason, 0 }, { 0, 0 } };
            for (int tr = 0; tr < 3; tr++) {
            const int wantS = tries[tr][0], wantT = tries[tr][1];
            if (tr && wantS == tries[tr - 1][0] && wantT == tries[tr - 1][1]) continue;   // the same combination as the attempt before
            const VkDescriptorBindingFlags bf = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                (e->descriptorBindingUpdateUnusedWhilePending ? VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT : 0);
            const VkDescriptorBindingFlags fl[4] = { bf, bf, bf, bf };
            const VkShaderStageFlags st = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
            VkDescriptorSetLayoutBinding b[4] = { { N48M3H_BIND_TEX, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, N48M3H_TEX_SLOTS, st, NULL },
                                                  { N48M3H_BIND_SMP, VK_DESCRIPTOR_TYPE_SAMPLER, N48M3H_SMP_SLOTS, st, NULL } };
            VkDescriptorPoolSize ps[4] = { { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, N48M3H_TEX_SLOTS }, { VK_DESCRIPTOR_TYPE_SAMPLER, N48M3H_SMP_SLOTS } };
            unsigned nb = 2;
            if (wantS) { ps[nb] = (VkDescriptorPoolSize){ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, N48M3H_TEX_SLOTS };
                         b[nb++] = (VkDescriptorSetLayoutBinding){ N48M3H_BIND_STORAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, N48M3H_TEX_SLOTS, st, NULL }; }
            if (wantT) { ps[nb] = (VkDescriptorPoolSize){ VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, N48M3H_TEX_SLOTS };
                         b[nb++] = (VkDescriptorSetLayoutBinding){ N48M3H_BIND_UTEXEL, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, N48M3H_TEX_SLOTS, st, NULL }; }
            const VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = nb, .pBindingFlags = fl };
            const VkDescriptorSetLayoutCreateInfo lc = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
                .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = nb, .pBindings = b };
            const VkDescriptorSetLayoutCreateInfo ec = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
            const VkDescriptorPoolCreateInfo pc = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
                .maxSets = 1, .poolSizeCount = nb, .pPoolSizes = ps };
            VkDescriptorImageInfo *ii = calloc(N48M3H_TEX_SLOTS, sizeof *ii);
            uint32_t *gt = calloc(N48M3H_TEX_SLOTS, sizeof *gt), *gs = calloc(N48M3H_SMP_SLOTS, sizeof *gs);
            VkDescriptorSetLayout lay = VK_NULL_HANDLE, emp = VK_NULL_HANDLE; VkDescriptorPool pool = VK_NULL_HANDLE; VkDescriptorSet set = VK_NULL_HANDLE;
            VkResult r = (ii && gt && gs) ? vkCreateDescriptorSetLayout(N48R.dev, &lc, NULL, &lay) : VK_ERROR_OUT_OF_HOST_MEMORY; const char *what = "layout";
            if (r == VK_SUCCESS) { r = vkCreateDescriptorSetLayout(N48R.dev, &ec, NULL, &emp); what = "empty layout"; }
            if (r == VK_SUCCESS) { r = vkCreateDescriptorPool(N48R.dev, &pc, NULL, &pool); what = "pool"; }
            if (r == VK_SUCCESS) { const VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &lay };
                                   r = vkAllocateDescriptorSets(N48R.dev, &ai, &set); what = "set"; }
            if (r == VK_SUCCESS) {
                const VkImageView dv = [dt vkView]; const VkSampler dsm = [ds vkSampler];
                for (uint32_t i = 0; i < N48M3H_TEX_SLOTS; i++) ii[i] = (VkDescriptorImageInfo){ VK_NULL_HANDLE, dv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = N48M3H_BIND_TEX, .descriptorCount = N48M3H_TEX_SLOTS,
                    .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = ii };
                vkUpdateDescriptorSets(N48R.dev, 1, &w, 0, NULL);
                if (wantT) {
                    VkBufferView *tv = calloc(N48M3H_TEX_SLOTS, sizeof *tv);
                    if (tv) {
                        for (uint32_t i = 0; i < N48M3H_TEX_SLOTS; i++) tv[i] = N48M3H.dummyTexelView;
                        const VkWriteDescriptorSet tw = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = N48M3H_BIND_UTEXEL,
                            .descriptorCount = N48M3H_TEX_SLOTS, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .pTexelBufferView = tv };
                        vkUpdateDescriptorSets(N48R.dev, 1, &tw, 0, NULL); free(tv);
                    }
                }
                if (wantS) {
                    for (uint32_t i = 0; i < N48M3H_TEX_SLOTS; i++) ii[i] = (VkDescriptorImageInfo){ VK_NULL_HANDLE, N48M3H.dummyStorageView, VK_IMAGE_LAYOUT_GENERAL };
                    w.dstBinding = N48M3H_BIND_STORAGE; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                    vkUpdateDescriptorSets(N48R.dev, 1, &w, 0, NULL);
                }
                for (uint32_t i = 0; i < N48M3H_SMP_SLOTS; i++) ii[i] = (VkDescriptorImageInfo){ dsm, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
                w.dstBinding = N48M3H_BIND_SMP; w.descriptorCount = N48M3H_SMP_SLOTS; w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
                vkUpdateDescriptorSets(N48R.dev, 1, &w, 0, NULL);
                N48M3H.layout = lay; N48M3H.empty = emp; N48M3H.pool = pool; N48M3H.set = set; N48M3H.dummyView = dv; N48M3H.dummySampler = dsm;
                N48M3H.tex = (n48m3h_pub){ gt, N48M3H_TEX_SLOTS, 0 }; N48M3H.smp = (n48m3h_pub){ gs, N48M3H_SMP_SLOTS, 1 };
                N48M3H.state = 1; N48M3H.storage = wantS ? YES : NO; N48M3H.texel = wantT ? YES : NO;
                if (!wantS && !N48M3H.storageReason) N48M3H.storageReason = "heap binding 2 layout/pool/set allocation failed; sampled heap retained";
                if (!wantT && !N48M3H.texelReason) N48M3H.texelReason = "heap binding 3 layout/pool/set allocation failed";
                N48LOG("Metal 3 heap binding 2: %s", N48M3H.storage ? "ready (storage images, GENERAL)" : N48M3H.storageReason);
                N48LOG("Metal 3 heap binding 3: %s", N48M3H.texel ? "ready (uniform texel buffers, Metal 295)" : N48M3H.texelReason);
                N48LOG("Metal 3 heap: ready (set %u: %u texture slots, %u sampler slots, update-unused-while-pending %u)", N48M3H_SET, N48M3H_TEX_SLOTS, N48M3H_SMP_SLOTS,
                       e->descriptorBindingUpdateUnusedWhilePending);
            } else {
                N48LOG("Metal 3 heap: unavailable (%s: VkResult %d)", what, r);
                if (pool) vkDestroyDescriptorPool(N48R.dev, pool, NULL);
                if (emp) vkDestroyDescriptorSetLayout(N48R.dev, emp, NULL);
                if (lay) vkDestroyDescriptorSetLayout(N48R.dev, lay, NULL);
                free(gt); free(gs);
            }
            free(ii);
            if (N48M3H.state == 1) break;
            } // try (storage, texel), (storage), (neither)
        }
    }
    const BOOL ok = N48M3H.state == 1;
    pthread_mutex_unlock(&N48M3H.mu);
    return ok;
}
// The resource ID an application may store in an argument buffer: the registry's value once the object's descriptor is in its slot.
// 0 (the dummy slot) when the value cannot live in the heap. Without a heap on this device the value is returned as it is (it still names
// the object for the API calls that take it back).
uint64_t n48_m3_heap_publish(id obj, uint64_t handle, int sampler) {
    if (!handle) return 0;
    if (!n48m3h_handle_ok(handle, sampler)) { N48_ONCE("Metal 3 heap: a resource ID does not fit the heap (more than 131071 textures or 2047 samplers alive); such objects answer 0"); return 0; }
    if (!n48_m3_heap_ensure([obj device])) return handle;
    VkImageView storageView = !sampler && N48M3H.storage ? [(N48Texture *)obj n48M3StorageView] : VK_NULL_HANDLE;
    pthread_mutex_lock(&N48M3H.mu);
    n48m3h_pub *p = sampler ? &N48M3H.smp : &N48M3H.tex;
    if (n48m3h_pub_need(p, handle) == 1) {
        const VkDescriptorImageInfo ii = sampler ? (VkDescriptorImageInfo){ [(N48SamplerState *)obj vkSampler], VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED }
                                                 : (VkDescriptorImageInfo){ VK_NULL_HANDLE, [(N48Texture *)obj vkView], n48_m3_sample_layout(obj) };
        if (ii.sampler || ii.imageView) {
            const VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = N48M3H.set, .dstBinding = sampler ? N48M3H_BIND_SMP : N48M3H_BIND_TEX,
                .dstArrayElement = n48m3h_slot(handle, sampler), .descriptorCount = 1, .descriptorType = sampler ? VK_DESCRIPTOR_TYPE_SAMPLER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ii };
            vkUpdateDescriptorSets(N48R.dev, 1, &w, 0, NULL);
            if (!sampler && N48M3H.storage) {
                const VkDescriptorImageInfo si = { VK_NULL_HANDLE, storageView ? storageView : N48M3H.dummyStorageView, VK_IMAGE_LAYOUT_GENERAL };
                VkWriteDescriptorSet sw = w; sw.dstBinding = N48M3H_BIND_STORAGE; sw.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; sw.pImageInfo = &si;
                vkUpdateDescriptorSets(N48R.dev, 1, &sw, 0, NULL);
            }
            if (!sampler) [(N48Texture *)obj n48M3Published:handle];
            n48m3h_pub_set(p, handle);
        } else if (!sampler && N48M3H.texel && [(N48Texture *)obj n48GLBufferView]) {
            // Metal 295: a texture buffer has no image view; its buffer view goes to heap binding 3 at the same slot (binding 0 keeps the dummy).
            const VkBufferView tv = [(N48Texture *)obj n48GLBufferView];
            const VkWriteDescriptorSet tw = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = N48M3H.set, .dstBinding = N48M3H_BIND_UTEXEL,
                .dstArrayElement = n48m3h_slot(handle, 0), .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .pTexelBufferView = &tv };
            vkUpdateDescriptorSets(N48R.dev, 1, &tw, 0, NULL);
            N48_ONCE("Metal 295: a texture buffer's resource ID is served from heap binding 3");
            [(N48Texture *)obj n48M3Published:handle];
            n48m3h_pub_set(p, handle);
        }
    }
    pthread_mutex_unlock(&N48M3H.mu);
    return handle;
}
// The object behind a resource ID is going away: its slot holds the dummy again before the view / sampler is destroyed.
void n48_m3_heap_retire(uint64_t handle, int sampler) {
    pthread_mutex_lock(&N48M3H.mu);
    if (N48M3H.state == 1 && n48m3h_pub_clear(sampler ? &N48M3H.smp : &N48M3H.tex, handle)) {
        const VkDescriptorImageInfo ii = sampler ? (VkDescriptorImageInfo){ N48M3H.dummySampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED }
                                                 : (VkDescriptorImageInfo){ VK_NULL_HANDLE, N48M3H.dummyView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        const VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = N48M3H.set, .dstBinding = sampler ? N48M3H_BIND_SMP : N48M3H_BIND_TEX,
            .dstArrayElement = n48m3h_slot(handle, sampler), .descriptorCount = 1, .descriptorType = sampler ? VK_DESCRIPTOR_TYPE_SAMPLER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ii };
        vkUpdateDescriptorSets(N48R.dev, 1, &w, 0, NULL);
        if (!sampler && N48M3H.storage) {
            const VkDescriptorImageInfo si = { VK_NULL_HANDLE, N48M3H.dummyStorageView, VK_IMAGE_LAYOUT_GENERAL };
            VkWriteDescriptorSet sw = w; sw.dstBinding = N48M3H_BIND_STORAGE; sw.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; sw.pImageInfo = &si;
            vkUpdateDescriptorSets(N48R.dev, 1, &sw, 0, NULL);
        }
        if (!sampler && N48M3H.texel) {   // Metal 295
            const VkBufferView tv = N48M3H.dummyTexelView;
            const VkWriteDescriptorSet tw = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = N48M3H.set, .dstBinding = N48M3H_BIND_UTEXEL,
                .dstArrayElement = n48m3h_slot(handle, 0), .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .pTexelBufferView = &tv };
            vkUpdateDescriptorSets(N48R.dev, 1, &tw, 0, NULL);
        }
    }
    pthread_mutex_unlock(&N48M3H.mu);
}
// Metal 52 END heap_impl

// Visits every image a stage's bindings will read or write, with the layout the descriptor needs (SHADER_READ_ONLY for sampled images,
// GENERAL for storage images), so the encoder can transition them BEFORE the draw/dispatch (never inside a render pass).
void n48_each_tex(const N48PB *pb, uint32_t n, const N48StageState *st, id dev, void (^fn)(N48Texture *t, VkImageLayout l)) {
    for (uint32_t i = 0; i < n; i++) {
        if (pb[i].type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && pb[i].binding >= 32 && pb[i].binding < 160) {
            for (uint32_t k = 0; k < pb[i].count; k++) { uint32_t ix = pb[i].binding - 32 + k; N48Texture *t = pb[i].embedded.kind ? n48eb_object(st, &pb[i], k) : (ix < 128 ? st->tex[ix] : nil);
                if (!t) t = n48_dummy_texture(dev); if (t) fn(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); }
        } else if (pb[i].type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE && pb[i].binding >= 480 && pb[i].binding < 608) {
            for (uint32_t k = 0; k < pb[i].count; k++) { uint32_t ix = pb[i].binding - 480 + k; N48Texture *t = pb[i].embedded.kind ? n48eb_object(st, &pb[i], k) : (ix < 128 ? st->tex[ix] : nil); if (t) fn(t, VK_IMAGE_LAYOUT_GENERAL); }
        }
    }
}
@implementation N48ComputePipelineState
- (instancetype)initPlaceholderWithDevice:(id)dev function:(id)fn {
    self = [super init]; if (!self) return nil;
    _dev = dev; _lock = [NSLock new]; _variants = [NSMutableDictionary dictionary]; _owned = [NSMutableArray array]; _noop = YES;
    NSString *sha = n48_fn_sha(fn);
    if (sha) {
        _hsFn = fn; _hsLk = n48_lk_for(fn);
        n48hs_register(self, @[ sha ], YES, [NSString stringWithFormat:@"kernel %@", [fn respondsToSelector:@selector(name)] ? [fn name] : @"?"], ^BOOL(id o) { return [(N48ComputePipelineState *)o n48HotRebuild]; });
    }
    return self;
}
- (N48ComputePipelineState *)n48Real { uintptr_t p = n48hs_load(&_realp); return p ? (__bridge N48ComputePipelineState *)(void *)p : nil; }
- (uint32_t)n48ArgKinds:(const uint8_t **)k idx:(const uint8_t **)i texArgs:(uint32_t *)nt { *k = _argKind; *i = _argIdx; *nt = _ntexArgs; return _nargs; }
- (BOOL)n48BufWritable:(uint32_t)i { return !_bufWrKnown || i >= 31 || ((_bufWr >> i) & 1u); }   // Unknown = may write
// Runs on the watcher queue: a NEW pipeline object through the normal init (a miss or an unusable .meta.json fails it, nothing is published).
- (BOOL)n48HotRebuild {
    if (!_hsFn) return NO;
    NSError *e = nil;
    N48_LK_SCOPE; if (_hsLk) n48_lk_install(2, _hsLk);   // build 18 (P3)
    N48ComputePipelineState *r = [[N48ComputePipelineState alloc] initWithDevice:_dev function:_hsFn error:&e];
    if (!r) { N48LOG("HOT-SWAP kernel rebuild failed: %s", e.localizedDescription.UTF8String); return NO; }
    r->_lbl = _lbl;
    uintptr_t v = (uintptr_t)CFBridgingRetain(r);
    if (!n48hs_install(&_realp, v)) { CFRelease((CFTypeRef)v); return NO; }
    return YES;
}
- (void)n48KernInfoMake {
    _ki = (N48KernInfo){ .pb = _pb, .n = _npb, .dsl = _dsl, .stage = atomic_fetch_add(&n48_uid_ctr, 1) + 1 };
    BOOL ok = !_m3Heap && !_noop && !_sinMask && _npb <= 64 && !n48_rt_has_pipeline(self); uint32_t imgs = 0;   // stage inputs: what they read is only known at the dispatch
    for (uint32_t i = 0; i < _npb && ok; i++) {
        const N48PB *p = &_pb[i]; const uint32_t end = p->binding + p->count;
        if (p->embedded.kind || p->embedded_head || p->dynamicRange) { ok = NO; break; }
        switch (p->type) {
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: ok = p->moving && p->count == 1 && end <= 31; break;
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER: case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: ok = end <= 31; break;
        case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE: ok = p->binding >= 32 && end <= 160; imgs += p->count; break;
        case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: ok = p->binding >= 480 && end <= 608; imgs += p->count; break;
        case VK_DESCRIPTOR_TYPE_SAMPLER: ok = p->binding >= 160 && end <= (p->stat ? 192 : 176); imgs += p->count; break;
        default: ok = NO;
        }
    }
    for (uint32_t b = 0; b < 31; b++) if ([self n48BufWritable:b]) _ki.hazard |= 1u << b;
    _ki.plain = ok && imgs <= N48CS_IMAGES;
}
- (BOOL)noop { return _noop; }
- (uint32_t)n48SinMask { return _sinMask; }
- (char)n48SinKind:(uint32_t)a { return a < 31 && _sinKind[a] ? _sinKind[a] : 'f'; }
- (uint8_t)n48SinLoc:(uint32_t)a { return a < 31 ? _sinLoc[a] : N48SIN_NONE; }
- (uint32_t)n48SinComps:(uint32_t)a bits:(uint32_t *)bits { const BOOL k = a < 31 && _sinComps[a]; *bits = k ? _sinBits[a] : 32u; return k ? _sinComps[a] : 4u; }
// Metal 320: the attribute number of every stage input, read from the kernel's AIR metadata by parameter (n48_singather.h). An application makes
// the same kernel many times (Shadow of the Tomb Raider: about 200 times each): the answer is kept per bitcode. A function without bitcode (the
// threadgroup specialisation of n48_m4tg104.inc) leaves them unknown; the encoder then asks the pipeline the application set.
- (void)n48SinLocate:(id)fn params:(const uint32_t *)params {
    SEL sel = NSSelectorFromString(@"bitcodeData");
    NSData *bc = [fn respondsToSelector:sel] ? ((NSData *(*)(id, SEL))objc_msgSend)(fn, sel) : nil;
    if (![bc isKindOfClass:[NSData class]] || !bc.length) return;
    NSMutableString *key = [NSMutableString stringWithString:n48_sha256hex(bc) ?: @""]; if (!key.length) return;
    for (uint32_t a = 0; a < 31; a++) if (_sinMask & (1u << a)) [key appendFormat:@"|%u:%u", a, params[a]];
    static NSMutableDictionary<NSString *, NSData *> *tab; NSData *hit;
    @synchronized ([N48ComputePipelineState class]) { if (!tab) tab = [NSMutableDictionary dictionary]; hit = tab[key]; }
    if (hit.length == sizeof _sinLoc) { memcpy(_sinLoc, hit.bytes, sizeof _sinLoc); return; }
    NSError *e = nil; NSString *ll = n48_mesh_air(fn, &e); const char *t = ll.UTF8String;
    if (!t) { static _Atomic int told; if (atomic_fetch_add(&told, 1) < 8) N48LOG("Metal 320: no AIR text of '%s' (%s): its stage inputs keep the slot numbers", [[fn name] UTF8String] ?: "?", e.localizedDescription.UTF8String ?: "?"); return; }
    const size_t n = strlen(t); NSMutableString *say = [NSMutableString string];
    for (uint32_t a = 0; a < 31; a++) if ((_sinMask & (1u << a)) && _sinLoc[a] == N48SIN_NONE) {
        _sinLoc[a] = n48sin_location(t, n, params[a]);
        if (_sinLoc[a] == N48SIN_NONE) [say appendFormat:@" slot %u = ?", a]; else [say appendFormat:@" slot %u = attribute %u", a, (unsigned)_sinLoc[a]];
    }
    N48LOG("Metal 320: stage inputs of '%s':%s", [[fn name] UTF8String] ?: "?", say.UTF8String);
    @synchronized ([N48ComputePipelineState class]) { if (tab.count >= 4096) [tab removeAllObjects]; tab[key] = [NSData dataWithBytes:_sinLoc length:sizeof _sinLoc]; }
}
- (instancetype)initWithDevice:(id)dev function:(id)fn error:(NSError **)err {
    self = [super init]; if (!self) return nil;
    _dev = dev; _lock = [NSLock new]; _variants = [NSMutableDictionary dictionary]; _owned = [NSMutableArray array];
    memset(_sinLoc, N48SIN_NONE, sizeof _sinLoc); id fn320 = fn;
    if (!n48v_compute(self,dev,&fn,err)) return nil;
    // #12 R1: the cache lookup comes first, so a miss (placeholder case) needs no Vulkan device.
    NSString *fname = nil; NSDictionary *meta = nil; NSError *e = nil;
    NSData *spv = n48_spv_lookup(fn, "kernel", &e, &fname, &meta);
    n48_rt_pipeline(self,meta,2); // M72
    if (!spv) { if (err) *err = e; return nil; }
    if (!n48_radv_open(err)) return nil;
    if (!meta || !meta[@"kernel_dispatch"] || ![meta[@"local_size"] isKindOfClass:[NSArray class]] || [meta[@"local_size"] count] != 3) {
        if (err) *err = n48_err(62, [NSString stringWithFormat:@"compute function '%@': spvcache has no .meta.json with kernel_dispatch/local_size (run add-air.py)", fname]); return nil; }
    id kd = meta[@"kernel_dispatch"];
    if ([kd isEqual:@"Workgroups"]) _mode = 0;
    else if ([kd isKindOfClass:[NSDictionary class]] && [kd[@"ThreadsDynamic"] isKindOfClass:[NSDictionary class]] && (kd[@"ThreadsDynamic"][@"offset"] == nil || [kd[@"ThreadsDynamic"][@"offset"] isKindOfClass:[NSNumber class]])) { _mode = 1; _pcOff = (uint32_t)[kd[@"ThreadsDynamic"][@"offset"] unsignedIntValue]; }
    else { if (err) *err = n48_err(63, [NSString stringWithFormat:@"compute function '%@': kernel_dispatch %@ not supported (ThreadsFixed)", fname, kd]); return nil; }
    for (int i = 0; i < 3; i++) { id ls_ = meta[@"local_size"][i]; _local[i] = [ls_ isKindOfClass:[NSNumber class]] ? (uint32_t)[ls_ unsignedIntValue] : 1u; }
    if ([meta[@"bindings"] isKindOfClass:[NSArray class]]) {   // Argument order (see n48_icb_impl.inc: positional kernel buffers of a compute ICB)
        BOOL ok212 = YES, ok213 = YES; uint32_t n212 = 0, t212 = 0, wr213 = 0;
        for (NSDictionary *b_ in meta[@"bindings"]) {
            if (![b_ isKindOfClass:[NSDictionary class]]) { ok212 = NO; break; }
            NSString *kd = [b_[@"kind"] isKindOfClass:[NSString class]] ? b_[@"kind"] : @""; const BOOL isb = [kd isEqualToString:@"Buffer"], ist = [kd isEqualToString:@"Texture"] || [kd isEqualToString:@"StorageImage"];
            if ([kd isEqualToString:@"StaticSampler"]) continue;
            if (!(isb || ist) || ![b_[@"metal_index"] isKindOfClass:[NSNumber class]] || n212 >= 48) { ok212 = NO; break; }
            const uint32_t mi = [b_[@"metal_index"] unsignedIntValue]; if (mi > 127) { ok212 = NO; break; }
            _argKind[n212] = isb ? 'b' : 't'; _argIdx[n212] = (uint8_t)mi; n212++; t212 += ist;
            if (isb && mi < 31) { NSString *ac = [b_[@"access"] isKindOfClass:[NSString class]] ? b_[@"access"] : nil; if (!ac) ok213 = NO; else if (!([ac isEqualToString:@"ReadOnly"] || [ac isEqualToString:@"Unused"])) wr213 |= 1u << mi; }
        }
        _nargs = ok212 ? n212 : 0; _ntexArgs = ok212 ? t212 : 0; _bufWr = wr213; _bufWrKnown = ok212 && ok213;
    }
    uint32_t sp320[31] = { 0 }; BOOL ask320 = NO;
    if ([meta[@"bindings"] isKindOfClass:[NSArray class]]) for (NSDictionary *b_ in meta[@"bindings"]) {
        if (![b_ isKindOfClass:[NSDictionary class]] || ![b_[@"kind"] isEqual:@"KernelStageInput"] || ![b_[@"metal_index"] isKindOfClass:[NSNumber class]]) continue;
        const uint32_t a_ = [b_[@"metal_index"] unsignedIntValue]; if (a_ >= 31) continue;
        NSString *tn = [b_[@"type_name"] isKindOfClass:[NSString class]] ? b_[@"type_name"] : @"float4";
        _sinMask |= 1u << a_; _sinKind[a_] = ([tn hasPrefix:@"uint"] || [tn hasPrefix:@"ushort"] || [tn hasPrefix:@"uchar"]) ? 'u' : ([tn hasPrefix:@"int"] || [tn hasPrefix:@"short"] || [tn hasPrefix:@"char"]) ? 'i' : 'f';
        (void)n48sin_type(tn.UTF8String, &_sinComps[a_], &_sinBits[a_]);
        id lo_ = b_[@"stage_input_location"], pa_ = b_[@"param_index"];   // the translator's answer when it gives one, else the AIR text by parameter
        if ([lo_ isKindOfClass:[NSNumber class]] && [lo_ unsignedIntValue] < 31) _sinLoc[a_] = (uint8_t)[lo_ unsignedIntValue];
        else if ([pa_ isKindOfClass:[NSNumber class]]) { sp320[a_] = [pa_ unsignedIntValue]; ask320 = YES; }
    }
    if (ask320 && !n48_is_ws()) [self n48SinLocate:fn320 params:sp320];
    N48sRefl *r = calloc(1, sizeof *r); N48sMod m = {0}; char why[256] = "";
    if (!r) { if (err) *err = n48_err(64, @"no memory for the SPIR-V reflection"); return nil; }
    if (n48s_parse(spv.bytes, spv.length / 4, &m, why, sizeof why) || !m.has_ep || m.ep_model != 5 || n48s_reflect(&m, 2, r)) {
        if (err) *err = n48_err(64, [NSString stringWithFormat:@"kernel SPIR-V reflection: %s", why[0] ? why : r->why[0] ? r->why : "no/wrong entry point"]); n48s_free(&m); free(r); return nil; }
    const BOOL glIndex = N48DO.glCompute && _mode && atomic_load_explicit(&n48gl_live, memory_order_relaxed) &&
                         [fname isEqualToString:@"fixIndexBuffer"];
    NSData *guarded = nil;
    if (glIndex && N48DO.glIndexGuard && _local[0] == 64 && _local[1] == 1 && _local[2] == 1) {
        size_t words = 0;
        uint32_t *code = n48_index_guard(spv.bytes, spv.length / 4, &m, &words);
        if (code) guarded = [NSData dataWithBytesNoCopy:code length:words * 4 freeWhenDone:YES];
    }
    uint32_t writes = 0;
    for (uint32_t b = 0; b < 31; b++) if (r->bind[0][b].used && r->bind[0][b].wr && [self n48BufWritable:b]) writes |= 1u << b;
    if (N48KS.kernels && !glIndex && n48s_kernel_slots(r, writes, MIN(N48R.lim.maxDescriptorSetStorageBuffersDynamic, 8u)) && N48KS.sizes) n48s_reach(&m, spv.bytes, spv.length / 4, 0, r);
    strlcpy(_ep, m.ep_name, sizeof _ep); n48s_free(&m);
    _pcSize = r->pc_size;
    // Metal 52 BEGIN cpso_heap: step E (asked before the reflection is freed)
    _m3Heap = n48_m3_heap_stage(r, 0, dev, NULL) == 1;
    // Metal 52 END cpso_heap
    BOOL ok = n48_stage_dsl(r, 0, dev, VK_SHADER_STAGE_COMPUTE_BIT, meta, &_dsl, &_pb, &_npb, _owned, &e);
    if (ok && _m3Heap) ok = n48_m3_heap_limits(r, NULL, &e);
    free(r);
    if (!ok) { if (err) *err = e; return nil; }
    _sm = n48_spv_module(spv.bytes, spv.length, "kernel", err); if (!_sm) return nil;
    VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, _pcSize };
    VkPipelineLayoutCreateInfo plc = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &_dsl,
        .pushConstantRangeCount = _pcSize ? 1 : 0, .pPushConstantRanges = &pcr };
    // Metal 52 BEGIN cpso_layout: step E. Kernel set 0, an empty set 1, the heap as set 2.
    VkDescriptorSetLayout sl3_[3] = { _dsl, VK_NULL_HANDLE, VK_NULL_HANDLE };
    if (_m3Heap) {
        if (!n48_m3_heap_ensure(dev)) { if (err) *err = n48_err(49, @"the kernel reads textures / samplers from argument buffers but the resource heap is unavailable on this device"); return nil; }
        sl3_[1] = N48M3H.empty; sl3_[2] = N48M3H.layout; plc.setLayoutCount = 3; plc.pSetLayouts = sl3_;
    }
    // Metal 52 END cpso_layout
    VkResult vr = vkCreatePipelineLayout(N48R.dev, &plc, NULL, &_pl);
    if (vr != VK_SUCCESS) { if (err) *err = n48_err(46, [NSString stringWithFormat:@"vkCreatePipelineLayout(compute) = %d", vr]); return nil; }
    if (glIndex) {
        _glLocalX = calloc(N48DO.glPush ? 128 : 64, sizeof *_glLocalX);
        if (_glLocalX && N48DO.glPush && !_m3Heap && !_sinMask && _pcOff == 0 && _pcSize == 48)
            [self n48MakeIndexPushLayout:&pcr];
        if (_glPushLayout && guarded) {
            VkShaderModule sm = n48_spv_module(guarded.bytes, guarded.length, "kernel", NULL);
            if (sm) {
                _glIndex64 = [self n48BuildKernel:sm local:_local layout:_glPushLayout];
                vkDestroyShaderModule(N48R.dev, sm, NULL);
                if (_glIndex64 && N48DO.glIndexBatch && _npb == 3 && _bufWrKnown && _bufWr == 2)
                    [self n48MakeIndexBatch:spv];
            }
        }
    }
    VkPipeline p = [self pipelineForLocal:_local];
    if (!p) { if (err) *err = n48_err(65, @"vkCreateComputePipelines failed"); return nil; }
    if (N48KS.kernels && !glIndex) [self n48KernInfoMake];
    strlcpy(_fdn, fname.UTF8String ?: "", sizeof _fdn);   // The frame dump names a kernel by its Metal function, not by the SPIR-V entry point ("main")
    N48LOG("N48ComputePipelineState %p '%s': local %u,%u,%u, %s, %u bindings, push constants %u B", (__bridge void *)self, fname.UTF8String, _local[0], _local[1], _local[2],
           _mode ? "ThreadsDynamic" : "Workgroups", _npb, _pcSize);
    return self;
}
// GLD's indexed and generated variants have slots 0..2 or 1..2. At most three
// descriptors (the KHR minimum limit is 32). Keep the ordinary layout on any miss.
- (void)n48MakeIndexPushLayout:(const VkPushConstantRange *)pc {
    if (_npb != 2 && _npb != 3) return;
    VkDescriptorSetLayoutBinding bindings[3];
    for (uint32_t i = 0; i < _npb; ++i) {
        const N48PB *b = &_pb[i];
        if (b->binding != 3 - _npb + i || b->type != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
            b->count != 1 || b->embedded.kind || b->embedded_head) return;
        bindings[i] = (VkDescriptorSetLayoutBinding){b->binding, b->type, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    }
    VkDescriptorSetLayoutCreateInfo dc = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, .bindingCount = _npb, .pBindings = bindings };
    VkDescriptorSetLayout dsl;
    if (vkCreateDescriptorSetLayout(N48R.dev, &dc, NULL, &dsl) != VK_SUCCESS) return;
    VkPipelineLayoutCreateInfo lc = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = pc };
    VkPipelineLayout layout;
    if (vkCreatePipelineLayout(N48R.dev, &lc, NULL, &layout) != VK_SUCCESS) {
        vkDestroyDescriptorSetLayout(N48R.dev, dsl, NULL);
        return;
    }
    _glPushDSL = dsl;
    _glPushLayout = layout;
}
- (VkPipeline)n48BuildKernel:(VkShaderModule)sm local:(const uint32_t *)l layout:(VkPipelineLayout)layout {
    VkSpecializationMapEntry me[3] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 } }; uint32_t data[3] = { l[0], l[1], l[2] };
    VkSpecializationInfo si = { 3, me, sizeof data, data };
    VkComputePipelineCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm, .pName = _ep, .pSpecializationInfo = _mode ? &si : NULL } };
    VkPipeline p = VK_NULL_HANDLE; uint64_t t_ = n48_now(); VkResult r = vkCreateComputePipelines(N48R.dev, N48R.pc, 1, &ci, NULL, &p); n48t_add(&T1.cmp, n48_now() - t_); atomic_fetch_add(&n48_pipes_new, 1);
    if (r != VK_SUCCESS) N48LOG("vkCreateComputePipelines(local %u,%u,%u) = %d", l[0], l[1], l[2], r);
    return r == VK_SUCCESS ? p : VK_NULL_HANDLE;
}
- (VkPipelineLayout)n48IndexPushLayout { return _glPushLayout; }
- (VkPipeline)n48Index64 { return _glIndex64; }
- (const N48IndexBatchPSO *)n48IndexBatch { return _glBatch.pipeline ? &_glBatch : NULL; }
// Exact translated modules only: these rotate independent triples, with source,
// destination and a single uint count at 0,1,2. Other GLD variants with the same
// entry name can generate a strip/fan, change index width, or have other inputs.
- (void)n48MakeIndexBatch:(NSData *)spv {
    NSString *key = n48_sha256hex(spv);
    if ([key isEqualToString:@"b2c73ae858d0e8f29959daa8aed4d91c5848f8b84f18f36e3eef9081e88342c2"]) _glBatch.width = 2;
    else if ([key isEqualToString:@"382362ccdb52b4bbd708ef74b405c3b0a25e8f266ea83224b8ffdea94687adfa"]) _glBatch.width = 4;
    else return;
    if (N48R.lim.maxPerStageDescriptorStorageBuffers < 9 || N48R.lim.maxDescriptorSetStorageBuffers < 9) return;
    const VkDescriptorSetLayoutBinding slots[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 8, VK_SHADER_STAGE_COMPUTE_BIT, NULL} };
    VkDescriptorSetLayoutCreateInfo dc = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, .bindingCount = 2, .pBindings = slots };
    VkDescriptorSetLayout dsl;
    if (vkCreateDescriptorSetLayout(N48R.dev, &dc, NULL, &dsl) != VK_SUCCESS) return;
    _glBatch.dsl = dsl;
    const VkPushConstantRange range = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 10 * sizeof(uint32_t) };
    VkPipelineLayoutCreateInfo lc = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &range };
    VkPipelineLayout layout;
    if (vkCreatePipelineLayout(N48R.dev, &lc, NULL, &layout) != VK_SUCCESS) return;
    _glBatch.layout = layout;
    VkShaderModule sm = n48_spv_module(n48_index_batch_spv, sizeof n48_index_batch_spv, "kernel", NULL);
    if (!sm) return;
    VkComputePipelineCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm, .pName = "main" } };
    VkPipeline pipeline;
    if (vkCreateComputePipelines(N48R.dev, N48R.pc, 1, &ci, NULL, &pipeline) == VK_SUCCESS) {
        _glBatch.bindings = _pb;
        _glBatch.pipeline = pipeline;
        atomic_fetch_add(&n48_pipes_new, 1);
    }
    vkDestroyShaderModule(N48R.dev, sm, NULL);
}
- (VkPipeline)pipelineForLocal:(const uint32_t *)l { return [self pipelineForLocal:l pushIndex:NO]; }
- (VkPipeline)pipelineForLocal:(const uint32_t *)l pushIndex:(BOOL)push {
    if (push && !_glPushLayout) return VK_NULL_HANDLE;
    // The full group and its tail are both common. Each published handle is
    // immutable and lives until this PSO is destroyed, even across encoders.
    const BOOL fast = _glLocalX && l[0] >= 1 && l[0] <= 64 && l[1] == 1 && l[2] == 1;
    const uint32_t slot = (push ? 64u : 0u) + l[0] - 1;
    if (fast) {
        VkPipeline p = atomic_load_explicit(&_glLocalX[slot], memory_order_acquire);
        if (p) return p;
    }
    uint64_t key = _mode ? ((uint64_t)l[0] | ((uint64_t)l[1] << 20) | ((uint64_t)l[2] << 40)) : 0;
    if (push) key |= UINT64_C(1) << 63;
    if (N48KS.kernels) for (int i = 0; i < 4; i++) {   // the key was written before the pipeline and never changes after it
        VkPipeline p = atomic_load_explicit(&_lv[i].p, memory_order_acquire); if (!p) break;
        if (_lv[i].key == key) return p;
    }
    NSNumber *k = @(key);
    [_lock lock];
    NSValue *v = _variants[k];
    if (!v) {
        VkPipeline p = [self n48BuildKernel:_sm local:l layout:push ? _glPushLayout : _pl];
        if (p) { v = [NSValue valueWithPointer:(void *)p]; _variants[k] = v; }
    }
    VkPipeline result = v ? (VkPipeline)v.pointerValue : VK_NULL_HANDLE;
    if (fast && result) atomic_store_explicit(&_glLocalX[slot], result, memory_order_release);
    if (result && N48KS.kernels) for (int i = 0; i < 4; i++) {
        if (atomic_load_explicit(&_lv[i].p, memory_order_relaxed)) { if (_lv[i].key == key) break; continue; }
        _lv[i].key = key; atomic_store_explicit(&_lv[i].p, result, memory_order_release); break;
    }
    [_lock unlock];
    return result;
}
- (void)dealloc {
    free(_glLocalX);
    if (N48R.ok) {
        for (NSValue *v in _variants.allValues) vkDestroyPipeline(N48R.dev, (VkPipeline)v.pointerValue, NULL);
        if (_glIndex64) vkDestroyPipeline(N48R.dev, _glIndex64, NULL);
        if (_glBatch.pipeline) vkDestroyPipeline(N48R.dev, _glBatch.pipeline, NULL);
        if (_glBatch.layout) vkDestroyPipelineLayout(N48R.dev, _glBatch.layout, NULL);
        if (_glBatch.dsl) vkDestroyDescriptorSetLayout(N48R.dev, _glBatch.dsl, NULL);
        if (_glPushLayout) vkDestroyPipelineLayout(N48R.dev, _glPushLayout, NULL);
        if (_glPushDSL) vkDestroyDescriptorSetLayout(N48R.dev, _glPushDSL, NULL);
        if (_pl) vkDestroyPipelineLayout(N48R.dev, _pl, NULL);
        if (_dsl) vkDestroyDescriptorSetLayout(N48R.dev, _dsl, NULL);
        for (NSValue *v in _owned) vkDestroySampler(N48R.dev, (VkSampler)v.pointerValue, NULL);
        if (_sm) vkDestroyShaderModule(N48R.dev, _sm, NULL);
    }
    free(_pb);
    uintptr_t rp = n48hs_load(&_realp); if (rp) CFRelease((CFTypeRef)rp);
}
// (census) answers instead of "unrecognized selector".
- (uint64_t)gpuResourceID { return 0; }   // MTLResourceID is one 64-bit word, returned in the same register (the type itself is macOS 13+)
- (MTLSize)requiredThreadsPerThreadgroup { return MTLSizeMake(0, 0, 0); }
- (id)reflection { return nil; }
- (NSInteger)shaderValidation { return 0; }
- (NSUInteger)allocatedSize { return 0; }
- (id)functionHandleWithFunction:(id)f { (void)f; return nil; }
- (id)functionHandleWithName:(NSString *)n { (void)n; return nil; }
- (id)functionHandleWithBinaryFunction:(id)f { (void)f; return nil; }
- (id)newComputePipelineStateWithAdditionalBinaryFunctions:(NSArray *)f error:(NSError **)e { (void)f; if (e) *e = n48_err(145, @"additional binary functions are not supported"); return nil; }
- (id)newComputePipelineStateWithBinaryFunctions:(NSArray *)f error:(NSError **)e { (void)f; if (e) *e = n48_err(145, @"binary functions are not supported"); return nil; }
- (const char *)n48fdKernel { return _fdn[0] ? _fdn : _ep; }   // (frame dump) the kernel entry point's name
N48_DNR(N48ComputePipelineState)
- (VkPipelineLayout)layout { return _pl; } - (VkDescriptorSetLayout)dsl { return _dsl; } - (const N48PB *)pb { return _pb; } - (uint32_t)npb { return _npb; }
// Metal 52 BEGIN cpso_impl: step E
- (BOOL)n48Heap { return _m3Heap; }
// Metal 52 END cpso_impl
- (const uint32_t *)nominalLocal { return _local; } - (int)mode { return _mode; } - (uint32_t)pcOffset { return _pcOff; } - (uint32_t)pcSize { return _pcSize; }
- (id)device { return _dev; }
- (NSString *)label { return _lbl; }
- (void)setLabel:(NSString *)l { _lbl = [l copy]; }
- (NSUInteger)maxTotalThreadsPerThreadgroup { return 1024; }
- (NSUInteger)threadExecutionWidth { return 32; }
- (NSUInteger)staticThreadgroupMemoryLength { return 0; }
- (NSUInteger)imageblockMemoryLengthForDimensions:(MTLSize)d { (void)d; return 0; }
- (BOOL)supportIndirectCommandBuffers { return n48m77_icb_pipeline(1,[self noop]); }
@end
