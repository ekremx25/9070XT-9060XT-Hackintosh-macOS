// n48_panels.inc: the card's copies of n48_panels.h (included by Navi48CommandBuffer.m). Only with N48FX_PANELS is an N48Panel ever made.
// An N48Panel belongs to one IOSurface; every texture over the surface that can use it holds it. What is valid and dirty is decided while encoding, as the layouts are.
_Atomic int n48pan_any;   // there is one
static struct { os_unfair_lock mu; NSMapTable<NSNumber *, N48Panel *> *t; uint32_t made; } N48PAN = { .mu = OS_UNFAIR_LOCK_INIT };
@implementation N48Panel
- (N48Texture *)n48For:(MTLPixelFormat)pf of:(N48Texture *)r {   // with the lock held: the card's copy in this format, made at its first use
    if (!card) {
        if (tried) return nil; tried = YES;
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:[r pixelFormat] width:w height:h mipmapped:NO];
        d.storageMode = MTLStorageModePrivate; d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
        NSError *e = nil; card = [[N48Texture alloc] initWithDevice:[r device] descriptor:d error:&e];
        N48LOG("T1 panels: surface %u %ux%u pf %lu: %s%s", sid, w, h, (unsigned long)[r pixelFormat], card ? "drawn in video memory" : "stays on its pages: ", card ? "" : e.localizedDescription.UTF8String ?: "?");
        if (!card) return nil;
    }
    if ([card pixelFormat] == pf) return card;
    for (int i = 0; i < 4; i++) { if (!view[i]) view[i] = (N48Texture *)[(id<MTLTexture>)card newTextureViewWithPixelFormat:pf]; if (!view[i]) return nil; if ([view[i] pixelFormat] == pf) return view[i]; }
    return nil;
}
@end
// A texture over the surface is made. fits: that texture, if it covers the surface and its linear image lies on the surface's pages. One that does not fit keeps the surface on its pages for good.
N48Panel *n48pan_attach(IOSurfaceRef s, N48Texture *fits) {
    if (!(n48fx_on & N48FX_PANELS) || !n48pan_surface(IOSurfaceGetAllocSize(s), IOSurfaceGetPlaneCount(s), IOSurfaceGetBytesPerElement(s), IOSurfaceGetPixelFormat(s))) return nil;
    NSNumber *k = @(IOSurfaceGetID(s)); N48Panel *p; uint32_t n = 0; BOOL off = NO;
    os_unfair_lock_lock(&N48PAN.mu);
    if (!N48PAN.t) N48PAN.t = [NSMapTable strongToWeakObjectsMapTable];
    if (!(p = [N48PAN.t objectForKey:k])) {
        p = [N48Panel new]; p->mu = OS_UNFAIR_LOCK_INIT; p->sid = k.unsignedIntValue; p->w = (uint32_t)IOSurfaceGetWidth(s); p->h = (uint32_t)IOSurfaceGetHeight(s); p->s.turn = n = ++N48PAN.made; [N48PAN.t setObject:p forKey:k];
    }
    os_unfair_lock_unlock(&N48PAN.mu);
    os_unfair_lock_lock(&p->mu); if (fits) p->root = fits; else { off = !p->s.off; p->s.off = 1; } os_unfair_lock_unlock(&p->mu);   // what is only on the card comes back at its first use
    if (n && n <= 16) N48LOG("T1 panels: surface %u %ux%u, %zu KiB, is one of X-Plane's own (#%u)", p->sid, p->w, p->h, IOSurfaceGetAllocSize(s) >> 10, n);
    if (off) { static _Atomic int l; if (atomic_fetch_add(&l, 1) < 16) N48LOG("T1 panels: surface %u stays on its pages: one of its textures does not fit", p->sid); }
    atomic_store(&n48pan_any, 1); return p;
}
static void n48pan_copy(VkCommandBuffer cmd, N48Texture *a, N48Texture *b) {   // a whole picture; outside a render pass
    n48_tex_to(cmd, a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); n48_tex_to(cmd, b, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL); n48_full_barrier(cmd);   // after the clear of a texture's first use
    const VkImageSubresourceLayers l = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    const VkImageCopy ic = { .srcSubresource = l, .dstSubresource = l, .extent = { (uint32_t)[a width], (uint32_t)[a height], 1 } };
    vkCmdCopyImage(cmd, [a vkImage], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, [b vkImage], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic); n48_full_barrier(cmd);
}
// X-Plane's render pass or texture copy is about to use `t`: the texture it uses instead, or t. Outside a render pass. The caller then touches what it got, as always (n48_ios_use).
N48Texture *n48pan_use(N48CommandBuffer *cb, N48Texture *t, BOOL need, BOOL write) {
    if (!atomic_load_explicit(&n48pan_any, memory_order_relaxed)) return t;
    N48Texture *r = [t n48Base]; N48Panel *p = r->_pan; if (!p) return t;
    os_unfair_lock_lock(&p->mu);
    N48Texture *c = !p->s.off ? [p n48For:[t pixelFormat] of:r] : nil; if (c && !p->root) p->root = r;
    const n48pan_act a = n48pan_own(&p->s, c != nil, n48_now(), IOSurfaceGetSeed([r n48UCSurface]), need, write); N48Texture *card = p->card; const uint32_t gen = p->s.gen;
    os_unfair_lock_unlock(&p->mu);
    if (a.flush || a.load) { [cb n48PanOwn:r]; n48_ios_use(cb, r, a.load, a.flush); [cb n48Retain:card]; n48pan_copy([cb vk], a.load ? r : card, a.load ? card : r); N48CR_COPIES(cb, 1); }
    if (!a.card) { [cb n48PanPages:r]; [cb n48PanOwn:r]; return t; }
    (void)[cb n48IOFirstTouch:r]; [cb n48Retain:card]; if (c != card) [cb n48Retain:c];   // the surface counts as in use, as before
    if (write) [cb n48PanDrew:r gen:gen];
    return c;
}
// Any other use of the surface by the GPU, from n48_ios_touch. YES: something was recorded
BOOL n48pan_touch(N48CommandBuffer *cb, N48Texture *t, BOOL need, BOOL write, void (^endPass)(void)) {
    N48Panel *p = t->_pan;
    if (!p && t->_panKeep && (need || write)) {   // a texture that does not fit: what was drawn on the card before there was one goes to the pages first, through one that does
        p = t->_panKeep; os_unfair_lock_lock(&p->mu); N48Texture *r = p->s.dirty ? p->root : nil, *c = p->card; p->s.valid = p->s.dirty = 0; os_unfair_lock_unlock(&p->mu);
        if (!r) return NO;
        if (endPass) endPass();
        [cb n48PanPages:r]; [cb n48PanOwn:r]; n48_ios_use(cb, r, NO, YES); n48pan_copy([cb vk], c, r); N48CR_COPIES(cb, 1); return YES;
    }
    if (!p || [cb n48PanIsOwn:t]) return NO;
    os_unfair_lock_lock(&p->mu); const int flush = n48pan_other(&p->s, n48_now(), IOSurfaceGetSeed([t n48UCSurface]), need, write); N48Texture *card = p->card; os_unfair_lock_unlock(&p->mu);
    if (need || write) [cb n48PanPages:t];
    if (need || write) { static _Atomic int l; if (atomic_load_explicit(&l, memory_order_relaxed) < 12 && atomic_fetch_add(&l, 1) < 12) N48LOG("T1 panels: surface %u is also %s by something that is neither a render pass nor a texture copy", p->sid, write ? "written" : "read"); }
    if (!flush) return NO;
    if (endPass) endPass();
    [cb n48Retain:card]; n48pan_copy([cb vk], card, t); N48CR_COPIES(cb, 1); [cb n48IOWritten:t]; return YES;
}
void n48pan_cpu_use(N48Texture *t, BOOL write) {   // getBytes, replaceRegion: the pages are about to be read or written by the CPU
    N48Panel *p = t->_pan ?: t->_panKeep; if (!p) return;
    os_unfair_lock_lock(&p->mu); const int flush = n48pan_other(&p->s, n48_now(), IOSurfaceGetSeed([t n48UCSurface]), YES, write); N48Texture *card = p->card; if (!t->_pan) t = p->root; os_unfair_lock_unlock(&p->mu);
    if (!flush || !t) return;
    n48b_flush(N48B_WAIT); NSError *e = nil;
    if (!n48_oneshot(&e, ^(VkCommandBuffer cmd) {
        n48pan_copy(cmd, card, t); const VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT | VK_ACCESS_HOST_WRITE_BIT };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    })) N48LOG("T1 panels: surface %u could not be brought back for the CPU: %s", p->sid, e.localizedDescription.UTF8String ?: "?");
}
// A texture over the surface is being freed: the last one, or p->root, takes the picture back to the pages. No command buffer uses it any more
void n48pan_gone(N48Panel *p, IOSurfaceRef s, VkImage pages, VkImageLayout layout) {
    os_unfair_lock_lock(&p->mu); const int flush = !p->root && n48pan_other(&p->s, n48_now(), IOSurfaceGetSeed(s), YES, NO); N48Texture *card = p->card; os_unfair_lock_unlock(&p->mu);
    if (!flush) return;
    (void)n48_oneshot(NULL, ^(VkCommandBuffer cmd) {
        VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .oldLayout = layout, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = pages, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib); n48_tex_to(cmd, card, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        const VkImageSubresourceLayers l = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }; const VkImageCopy ic = { .srcSubresource = l, .dstSubresource = l, .extent = { p->w, p->h, 1 } };
        vkCmdCopyImage(cmd, [card vkImage], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pages, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic); n48_full_barrier(cmd);
    });
}
// The command buffer ends; it drew into the card's copy of r's surface, last as change number gen
void n48pan_end_cb(N48CommandBuffer *cb, N48Texture *r, uint32_t gen) {
    N48Panel *p = r->_pan;
    os_unfair_lock_lock(&p->mu); const int back = n48pan_end(&p->s, n48_now(), gen); N48Texture *card = p->card; os_unfair_lock_unlock(&p->mu);
    if (back) { [cb n48PanOwn:r]; n48_ios_use(cb, r, NO, YES); n48pan_copy([cb vk], card, r); N48CR_COPIES(cb, 1); }
    n48_tex_to([cb vk], card, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);   // as -n48Finish: leaves every other attachment
}
